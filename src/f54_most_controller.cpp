// Deterministic MOST HUD + 6WB controller for MINI F54 EntryNav2.
// Car-verified on 2022 MINI F54 EntryNav2 (vmostd + apnl6 protocol):
//   - Registry lookup (0x02/00 0x0a01): channel = 0 (Control)
//   - HUDTerminal (0x82/00, optional 0x82/02): channel = 2 (MOST Packetizer),
//     op = 6 (StartResultAck), flushed atomically via
//     vmostMostPacketizerFlush(host, 0x82, inst, 0x0300, 0).

#include "f54_most_controller.h"

#include <cstring>

namespace entryevo {
namespace {

const std::uint64_t kProbeTimeoutMs = 400;
const std::uint64_t kBatchAckTimeoutMs = 1500;
const std::uint64_t kLookupTimeoutMs = 1500;
const unsigned kLookupMaxTries = 3;
const std::uint64_t kMinBatchGapMs = 80;
const std::uint64_t kOemHoldMs = 15000;
const std::uint64_t kEchoWindowMs = 3000;
const unsigned kMissedLimit = 5;
const std::uint64_t kGearPollMs = 250;    // the HUD redraws about 4 times a second
const std::uint64_t kRevPollMs = 100;     // EngineSpeed2 changes about every 100 ms
const std::uint64_t kRevStaleMs = 1000;
const std::uint64_t kModePollMs = 1000;
const std::uint64_t kTurnPollMs = 200;
// The arrow stays this long after the last "indicating" answer: steady through
// the lamp's off phase if the car reports each blink, and through a lost answer.
const std::uint64_t kTurnHoldMs = 900;
const std::uint64_t kTurnBlinkMs = 400;  // one redraw per half period: within the HUD's ~4 a second
const std::uint64_t kModeStaleMs = 5000;
const int kRevHysteresisRpm = 60;         // no redraw while the revs only wobble
const std::uint64_t kGearStaleMs = 3000;  // no GearBox answer this long: gear unknown
const unsigned kGearFailureLimit = 3;
const std::uint64_t kGearPauseMs = 30000;  // after 3 failed gear batches
const std::uint64_t kGearOwedMs = 3000;    // how long late gear answers are waited for
const std::uint64_t kGearSettleMs = 200;   // last answer in, Packetizer RxComplete not seen

bool drawing_function(std::uint16_t function) {
  return (function >= 0x0200 && function <= 0x022b) ||
         (function >= 0x0c03 && function <= 0x0c09);
}

VmostMessage make_packetizer_message(std::uint16_t host, std::uint8_t instance,
                                     const F54MostCall& call) {
  VmostMessage message;
  message.address = host;
  message.fblock = kHudFblock;
  message.instance = instance;
  message.function = call.function;
  message.operation = call.operation;
  message.data = call.data;
  message.channel = kMostPacketizerChannel;
  return message;
}

}  // namespace

bool f54_same_guidance(const F54DisplayFrame& a, const F54DisplayFrame& b) {
  return a.kind == b.kind && a.terminal == b.terminal &&
         a.instance == b.instance &&
         a.guidance.maneuver_type == b.guidance.maneuver_type &&
         a.guidance.distance_text == b.guidance.distance_text &&
         a.guidance.display_distance_unit == b.guidance.display_distance_unit &&
         a.guidance.road == b.guidance.road &&
         a.guidance.lanes == b.guidance.lanes &&
         a.guidance.junction_type == b.guidance.junction_type &&
         a.guidance.exit_angle == b.guidance.exit_angle &&
         a.guidance.junction_angles == b.guidance.junction_angles &&
         f54_approach_level(a.guidance) == f54_approach_level(b.guidance);
}

F54MostController::F54MostController(VmostTransport& transport)
    : transport_(transport) {
  terminals_[0].instance = kHudInstanceHud;
  terminals_[0].handles = f54_default_handles();
  terminals_[0].picture_box = f54_default_picture_box();

  terminals_[1].instance = kHudInstanceKombi;
  terminals_[1].handles = f54_default_handles();
  terminals_[1].picture_box = f54_default_picture_box();
}

int F54MostController::terminal_slot(std::uint8_t instance) const {
  if (instance == kHudInstanceHud) return 0;
  if (instance == kHudInstanceKombi) return 1;
  return -1;
}

bool F54MostController::submit(const F54DisplayFrame& frame) {
  if (stopped_ || frame.terminal != kHudFblock ||
      (frame.kind != F54FrameKind::kGuidance &&
       frame.kind != F54FrameKind::kClear)) {
    return false;
  }
  if (frame.kind == F54FrameKind::kClear) {
    // Allow a startup kClear probe in kIdle to kick off Registry + 0xC04
    // discovery so layout_.output_enabled becomes true without drawing.
    if (phase_ != F54MostPhase::kIdle && !drawn_ && !gear_dirty_ &&
        !have_pending_ && batch_ != Batch::kDraw && batch_ != Batch::kGear) {
      return true;
    }
  } else if (drawn_ && !have_pending_ && batch_ == Batch::kNone &&
             f54_same_guidance(last_frame_, frame)) {
    return true;
  }
  pending_ = frame;
  have_pending_ = true;
  return true;
}

void F54MostController::start_lookup(std::uint64_t now_ms) {
  if (!transport_.open()) {
    layout_.reason = "MOST open failed: " + transport_.error();
    stop();
    return;
  }
  if (!shadowed_) {
    int rc = transport_.shadow(kRegistryFblock, 0, true);
    if (rc != 0) {
      layout_.reason = "registry shadow rc=" + std::to_string(rc);
      stop();
      return;
    }
    rc = transport_.shadow(kHudFblock, kHudInstanceHud, true);
    if (rc != 0) {
      layout_.reason = "HUDTerminal 82/00 shadow rc=" + std::to_string(rc);
      stop();
      return;
    }
    // Best-effort shadows for 6WB cluster (82/02) and Packetizer status (0xF1/0x06).
    (void)transport_.shadow(kHudFblock, kHudInstanceKombi, true);
    (void)transport_.shadow(0xf1, 0x06, true);
    shadowed_ = true;
  }
  const int rc = transport_.send(f54_registry_request());
  if (rc != 0) {
    layout_.reason = "registry request rc=" + std::to_string(rc);
    stop();
    return;
  }
  registry_received_ = false;
  lookup_at_ = now_ms;
  ++lookup_tries_;
  phase_ = F54MostPhase::kLookup;
  layout_.reason = "waiting for HUDTerminal 82/00 & 82/02 registry answer";
}

bool F54MostController::send_packetizer_batch(
    const TerminalState& term, const std::vector<F54MostCall>& calls,
    std::uint64_t now_ms) {
  if (calls.empty()) return true;
  for (const F54MostCall& c : calls) {
    const int rc = transport_.send(
        make_packetizer_message(term.host, term.instance, c));
    if (rc != 0) {
      layout_.reason = "vmostMostMsgSend(ch=2) rc=" + std::to_string(rc);
      return false;
    }
    ++outstanding_;
    if (recent_.size() >= 64) recent_.pop_front();
    recent_.push_back(RecentCall(term.instance, c, now_ms));
  }
  const int frc = transport_.flush_packetizer(
      term.host, kHudFblock, term.instance, 0x0300, 0);
  if (frc != 0) {
    layout_.reason = "vmostMostPacketizerFlush rc=" + std::to_string(frc);
    return false;
  }
  return true;
}

void F54MostController::start_probe(std::uint64_t now_ms) {
  batch_ = Batch::kProbe;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  gear_done_at_ = 0;
  gear_rxc_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;

  for (int i = 0; i < 2; ++i) {
    const TerminalState& t = terminals_[i];
    if (!t.present) continue;
    std::vector<F54MostCall> probe_calls;
    probe_calls.push_back(f54_image_get_size_call(t.handles.picture_a, false));
    if (!send_packetizer_batch(t, probe_calls, now_ms)) {
      stop();
      return;
    }
  }
  phase_ = F54MostPhase::kProbe;
  layout_.reason = "probing HUDTerminal buffer size via Packetizer 0xC04";
}

void F54MostController::finish_probe() {
  const TerminalState& primary =
      terminals_[0].present ? terminals_[0] : terminals_[1];
  layout_.profile = (primary.canvas_width <= 140 && primary.canvas_height <= 90)
                        ? F54HudProfile::kMiniF54
                        : F54HudProfile::kGenericFseries;
  layout_.handles = primary.handles;
  layout_.picture_box = primary.picture_box;
  layout_.output_enabled = true;
  layout_.reason =
      std::string("MOST Packetizer HUDTerminal ready (") +
      (terminals_[0].present ? "82/00" : "") +
      (terminals_[0].present && terminals_[1].present ? " + " : "") +
      (terminals_[1].present ? "82/02" : "") + ", " +
      std::to_string(primary.canvas_width) + "x" +
      std::to_string(primary.canvas_height) + ")";
  batch_ = Batch::kNone;
  phase_ = F54MostPhase::kReady;
}

void F54MostController::start_draw(const F54DisplayFrame& frame,
                                   std::uint64_t now_ms) {
  batch_ = Batch::kDraw;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  gear_done_at_ = 0;
  gear_rxc_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;
  active_frame_ = frame;

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    F54DisplayFrame per_term = frame;
    per_term.instance = t.instance;
    per_term.handles = t.handles;
    per_term.picture_box = t.picture_box;
    std::uint16_t next_buf = t.visible_buffer;
    const std::vector<F54MostCall> calls = f54_draw_frame_calls(
        per_term, t.visible_buffer, &next_buf, t.canvas_width, t.canvas_height);
    t.next_visible_buffer = next_buf;
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

void F54MostController::start_clear(std::uint64_t now_ms) {
  batch_ = Batch::kClear;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  gear_done_at_ = 0;
  gear_rxc_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;
  active_frame_ = pending_;

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    t.next_visible_buffer = 0;
    const std::vector<F54MostCall> calls =
        f54_clear_frame_calls(t.handles, t.visible_buffer);
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

void F54MostController::on_message(const VmostMessage& message,
                                   std::uint64_t now_ms) {
  if (message.fblock == kRegistryFblock && message.function == kRegistryFkt &&
      message.operation == kMostOpStatus && phase_ == F54MostPhase::kLookup) {
    std::uint16_t host0 = 0;
    std::uint16_t host2 = 0;
    terminals_[0].present = f54_registry_find_fblock(
        message.data.data(), message.data.size(), kHudFblock, kHudInstanceHud,
        &host0);
    terminals_[0].host = host0;
    terminals_[1].present = f54_registry_find_fblock(
        message.data.data(), message.data.size(), kHudFblock, kHudInstanceKombi,
        &host2);
    terminals_[1].host = host2;
    vehicle_host_ = 0;
    (void)f54_registry_find_fblock(message.data.data(), message.data.size(),
                                   kVehicleFblock, 0, &vehicle_host_);
    registry_received_ = true;
    return;
  }

  if (message.fblock == kVehicleFblock) {
    if (vehicle_host_ != 0 && message.function == kVehicleGearBox &&
        message.operation == kMostOpStatus && !message.data.empty()) {
      gear_now_ = f54_gear_glyph(message.data[0]);
      gear_heard_at_ = now_ms;
    } else if (vehicle_host_ != 0 && rev_max_ != 0 &&
               message.function == kVehicleEngineSpeed &&
               message.operation == kMostOpStatus && message.data.size() >= 2) {
      const int rpm = ((message.data[0] << 8) | message.data[1]) / 4;
      const int step = static_cast<int>(rev_max_) / kRevCells;
      if (step > 0) {
        // A cell lights when the revs are 60 over its start and goes out when
        // they are 60 under it.
        const int up = (rpm - kRevHysteresisRpm) / step;
        const int down = (rpm + kRevHysteresisRpm) / step;
        if (up > rev_now_) rev_now_ = up;
        else if (down < rev_now_) rev_now_ = down;
        if (rev_now_ > kRevCells) rev_now_ = kRevCells;
        if (rev_now_ < 0) rev_now_ = 0;
      }
      if (rev_shift_ != 0) {
        const int shift = static_cast<int>(rev_shift_);
        if (rpm >= shift) rev_alert_ = true;
        else if (rpm < shift - 2 * kRevHysteresisRpm) rev_alert_ = false;
      }
      rev_heard_at_ = now_ms;
    } else if (vehicle_host_ != 0 && !mode_names_.empty() &&
               message.function == kVehicleDynamic &&
               message.operation == kMostOpStatus && !message.data.empty()) {
      const unsigned v = message.data[0];
      mode_value_ = static_cast<int>(v);
      mode_now_ = v < mode_names_.size() ? mode_names_[v] : std::string();
      mode_heard_at_ = now_ms;
    } else if (vehicle_host_ != 0 && turn_on_ &&
               message.function == kVehicleIndicate &&
               message.operation == kMostOpStatus && !message.data.empty()) {
      const int v = message.data[0];
      turn_value_ = v;
      const int arrows = v == turn_both_ ? 3 : v == turn_left_ ? 1 : v == turn_right_ ? 2 : 0;
      if (arrows != 0) {
        if (turn_now_ == 0) turn_since_ = now_ms;
        turn_now_ = arrows;
        turn_seen_at_ = now_ms;
      }
    }
    return;
  }

  // Packetizer status events on 0xF1/0x06:
  //   fkt=0x001: TxStatusSts (data[0]==1 => delivered)
  //   fkt=0x005: RxCompleteSts (all responses in this burst received)
  if (message.fblock == 0xf1 && message.instance == 0x06 && gear_batch()) {
    // Not a completion signal here: it may belong to the batch before.
    if (message.function == 0x005) gear_rxc_ = true;
    return;
  }
  if (message.fblock == 0xf1 && message.instance == 0x06 &&
      batch_ != Batch::kNone) {
    if (message.function == 0x001 && !message.data.empty() &&
        message.data[0] == 0x01) {
      batch_ack_ = true;
      if (batch_ == Batch::kClear) {
        batch_complete_ = true;
      }
    } else if (message.function == 0x005) {
      batch_ack_ = true;
      batch_complete_ = true;
    }
    return;
  }

  if (message.fblock != kHudFblock) return;
  const int slot = terminal_slot(message.instance);
  if (slot < 0) return;
  TerminalState& term = terminals_[slot];

  // Passive OEM handle learning on CreateInstance (0x200) & FrameAddItem (0x22B).
  if (message.operation == kMostOpResultAck) {
    if (message.function == kHudCreateInstance) {
      term.learner.on_create_instance(message.data.data(), message.data.size());
    } else if (message.function == kHudFrameAddItem) {
      if (term.learner.on_frame_add_item(message.data.data(),
                                         message.data.size())) {
        term.handles = term.learner.handles();
      }
    }
  }

  // ImageGetSize (0xC04) answer.
  if (message.function == kHudImageGetSize &&
      (message.operation == kMostOpResultAck ||
       message.operation == kMostOpStatus)) {
    F54ImageSize sz;
    if (f54_parse_image_size(message.data.data(), message.data.size(), &sz) &&
        sz.width >= 60 && sz.height >= 40) {
      term.canvas_width = sz.width;
      term.canvas_height = sz.height;
      term.picture_box = f54_fit_picture_box(sz.width, sz.height);
      term.size_measured = true;
    }
  }

  // Detect OEM navigation drawing so CarPlay yields politely.
  if (message.operation <= 8) {
    if (drawing_function(message.function) && !ours(message, now_ms)) {
      foreign_until_ = now_ms + kOemHoldMs;
      if (message.function == kHudSetVisibility && message.data.size() >= 3 &&
          message.data[0] == (term.handles.frame >> 8) &&
          message.data[1] == (term.handles.frame & 0xff)) {
        oem_frame_up_ = message.data[2] != 0;
      }
      // The factory side now owns the picture: our glyph is gone or painted
      // over, and must be neither cleared nor assumed to be still there.
      if (gear_dirty_) gear_forget(false);
    }
    return;
  }

  // From here on: one of the HUD's answers (op > 8).
  if (outstanding_ != 0) --outstanding_;
  if (!gear_batch() && gear_swallow_ != 0) {
    if (now_ms < gear_swallow_until_) {
      --gear_swallow_;  // a late answer to a timed-out gear batch: nobody else's
      return;
    }
    gear_swallow_ = 0;
  }
  if (batch_ == Batch::kNone) return;
  if (gear_batch()) {
    if (message.operation == kMostOpErrorAck || message.operation == kMostOpError) {
      batch_refused_ = true;
    }
    if (outstanding_ == 0 && gear_done_at_ == 0) gear_done_at_ = now_ms;
    return;
  }

  if (message.operation == kMostOpResultAck ||
      message.operation == kMostOpStatus ||
      message.operation == kMostOpProcessingAck) {
    batch_ack_ = true;
    // The final call of a draw/clear batch is 0x204 SetVisibility on frame.
    if (message.function == kHudSetVisibility && message.data.size() >= 2) {
      const std::uint16_t h = static_cast<std::uint16_t>(
          (static_cast<std::uint16_t>(message.data[0]) << 8U) |
          message.data[1]);
      if (h == term.handles.frame) {
        batch_complete_ = true;
      }
    } else if (batch_ == Batch::kProbe && message.function == kHudImageGetSize) {
      batch_complete_ = true;
    }
  } else if (message.operation == kMostOpErrorAck ||
             message.operation == kMostOpError) {
    if (batch_ != Batch::kProbe) {
      batch_refused_ = true;
    }
  }
}

bool F54MostController::ours(const VmostMessage& message,
                             std::uint64_t now_ms) const {
  for (const RecentCall& recent : recent_) {
    if (now_ms >= recent.at && now_ms - recent.at <= kEchoWindowMs &&
        recent.instance == message.instance &&
        recent.call.function == message.function &&
        recent.call.data.size() == message.data.size() &&
        (message.data.empty() ||
         std::memcmp(recent.call.data.data(), message.data.data(),
                     message.data.size()) == 0)) {
      return true;
    }
  }
  return false;
}

void F54MostController::finish_batch() {
  const Batch completed = batch_;
  batch_ = Batch::kNone;

  if (completed == Batch::kProbe) {
    finish_probe();
    return;
  }

  if (completed == Batch::kGear || completed == Batch::kGearClear) {
    // Never stop() and never count toward missed_: a gear screen problem must
    // not take the turn arrows down.
    const bool ok = outstanding_ == 0 && !batch_refused_;
    batch_refused_ = false;
    gear_swallow_ = outstanding_;
    gear_swallow_until_ = now_ + kGearOwedMs;
    if (!ok) {
      gear_failed(now_, completed == Batch::kGearClear);
    } else if (completed == Batch::kGearClear) {
      gear_forget(true);
    } else {
      gear_failures_ = 0;
      gear_shown_ = gear_sending_;
      rev_shown_ = rev_sending_;
      mode_shown_ = mode_sending_;
      turn_shown_ = turn_sending_;
      gear_dirty_ = true;
      for (int i = 0; i < 2; ++i) {
        if (terminals_[i].present) {
          terminals_[i].visible_buffer = terminals_[i].next_visible_buffer;
        }
      }
    }
    return;
  }

  if (batch_refused_) {
    batch_refused_ = false;
    layout_.reason = "MOST HUDTerminal refused Packetizer batch";
    stop();
    return;
  }

  if (!batch_ack_) {
    if (++missed_ >= kMissedLimit) {
      layout_.reason = "MOST HUDTerminal did not answer 5 consecutive batches";
      stop();
    }
    return;
  }

  missed_ = 0;
  if (completed == Batch::kDraw) {
    drawn_ = true;
    gear_shown_ = 0;
    rev_shown_ = -1;
    gear_dirty_ = false;  // guidance painted over it
    last_frame_ = active_frame_;
    for (int i = 0; i < 2; ++i) {
      if (terminals_[i].present) {
        terminals_[i].visible_buffer = terminals_[i].next_visible_buffer;
      }
    }
  } else if (completed == Batch::kClear) {
    drawn_ = false;
    gear_shown_ = 0;
    rev_shown_ = -1;
    gear_dirty_ = false;
    oem_frame_up_ = false;  // the frame is hidden now, whoever asked for it
    for (int i = 0; i < 2; ++i) {
      if (terminals_[i].present) {
        terminals_[i].visible_buffer = 0;
      }
    }
  }
}

void F54MostController::tick(std::uint64_t now_ms) {
  now_ = now_ms;
  if (stopped_) return;

  if (phase_ != F54MostPhase::kIdle) {
    if (transport_.pump(0) != 0) {
      layout_.reason = "MOST pump failed: " + transport_.error();
      stop();
      return;
    }
    VmostMessage incoming;
    while (transport_.next(&incoming)) {
      on_message(incoming, now_ms);
    }
  }

  if (batch_ != Batch::kNone) {
    const std::uint64_t timeout =
        (batch_ == Batch::kProbe) ? kProbeTimeoutMs : kBatchAckTimeoutMs;
    // A gear batch survives a refusal, so it stays the current batch until
    // every one of its answers is in (see the accounting in on_message).
    const bool done =
        gear_batch()
            ? gear_done_at_ != 0 &&
                  (gear_rxc_ || now_ms - gear_done_at_ >= kGearSettleMs)
            : batch_complete_ || batch_refused_;
    if (done || (now_ms - batch_sent_at_ >= timeout)) {
      finish_batch();
    }
    if (stopped_ || batch_ != Batch::kNone) return;
  }

  switch (phase_) {
    case F54MostPhase::kIdle:
      if (have_pending_) {
        if (pending_.kind == F54FrameKind::kClear) {
          have_pending_ = false;
        }
        start_lookup(now_ms);
      }
      break;

    case F54MostPhase::kLookup:
      if (registry_received_) {
        if (!terminals_[0].present && !terminals_[1].present) {
          layout_.reason = "HUDTerminal 82/00 and 82/02 absent from MOST registry";
          stop();
        } else {
          start_probe(now_ms);
        }
      } else if (now_ms - lookup_at_ >= kLookupTimeoutMs) {
        if (lookup_tries_ >= kLookupMaxTries) {
          layout_.reason = "MOST registry did not answer after 3 attempts";
          stop();
        } else {
          start_lookup(now_ms);
        }
      }
      break;

    case F54MostPhase::kProbe:
      break;

    case F54MostPhase::kReady:
      poll_gear(now_ms);
      if (last_send_at_ != 0 && now_ms - last_send_at_ < kMinBatchGapMs) break;
      if (!have_pending_) {
        // Idle: the gear screen, unless guidance is on the HUD.
        if (drawn_ || (!gear_enabled_ && !gear_dirty_)) break;
        // Not while answers to an earlier batch are still on their way.
        if (outstanding_ != 0) {
          if (now_ms - last_send_at_ < kBatchAckTimeoutMs + kGearOwedMs) break;
          outstanding_ = 0;  // those answers are not coming any more
        }
        // No glyph while the gear is unknown, the gear screen is paused, or
        // the factory side is drawing / has its own frame on show.
        // Switched off with a glyph still up: it is taken down below.
        const bool allowed = gear_enabled_ && now_ms >= gear_pause_until_ &&
                             now_ms >= foreign_until_ && !oem_frame_up_;
        if (allowed && gear_now_ != 0 && something_to_show()) {
          if (glyph_wanted() != gear_shown_ || rev_wanted() != rev_shown_ ||
              mode_now_ != mode_shown_ || turn_wanted(now_ms) != turn_shown_) {
            start_gear(glyph_wanted(), now_ms);
          }
        } else if (gear_dirty_ && now_ms >= foreign_until_) {
          start_gear_clear(now_ms);  // take the old glyph down
        }
        break;
      }
      if (now_ms < foreign_until_ && pending_.kind == F54FrameKind::kGuidance) {
        break;
      }
      have_pending_ = false;
      if (pending_.kind == F54FrameKind::kClear) {
        if (drawn_ || last_send_at_ != 0) start_clear(now_ms);
      } else {
        start_draw(pending_, now_ms);
      }
      break;

    case F54MostPhase::kStopped:
      break;
  }
}

void F54MostController::start_gear(char glyph, std::uint64_t now_ms) {
  batch_ = Batch::kGear;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  gear_done_at_ = 0;
  gear_rxc_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;
  gear_sending_ = glyph;
  rev_sending_ = rev_wanted();
  mode_sending_ = mode_now_;
  turn_sending_ = turn_wanted(now_ms);
  gear_dirty_ = true;  // from here on something of the glyph may be on the HUD

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    std::uint16_t next_buf = t.visible_buffer;
    const std::vector<F54MostCall> calls = f54_gear_frame_calls(
        t.handles, t.visible_buffer, &next_buf, glyph,
        visible_w_ != 0 && visible_w_ < t.canvas_width
            ? static_cast<std::uint16_t>(visible_w_) : t.canvas_width,
        visible_h_ != 0 && visible_h_ < t.canvas_height
            ? static_cast<std::uint16_t>(visible_h_) : t.canvas_height,
        rev_sending_ < 0 ? -1 : rev_sending_ % 100,
        rev_sending_ >= 100 ? 0
        : rev_max_ != 0 ? static_cast<int>(rev_warn_ * kRevCells / rev_max_)
                        : kRevCells,
        mode_sending_, turn_sending_);
    t.next_visible_buffer = next_buf;
    if (!send_packetizer_batch(t, calls, now_ms)) {
      // A send failure here is the transport itself: same as for guidance.
      stop();
      return;
    }
  }
}

void F54MostController::start_gear_clear(std::uint64_t now_ms) {
  batch_ = Batch::kGearClear;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  gear_done_at_ = 0;
  gear_rxc_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    const std::vector<F54MostCall> calls =
        f54_clear_frame_calls(t.handles, t.visible_buffer);
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

int F54MostController::turn_wanted(std::uint64_t now_ms) const {
  if (turn_now_ == 0) return 0;
  return ((now_ms - turn_since_) / kTurnBlinkMs) % 2 == 0 ? turn_now_ : 0;
}

// Asks Vehicle 05/00 for GearBox and, with the rev band on, EngineSpeed2
// (Get = read; the car does not notify them). A Get that cannot be sent is just
// a missed poll: the stale rules cover it.
void F54MostController::poll_gear(std::uint64_t now_ms) {
  if (!gear_enabled_ || vehicle_host_ == 0) return;
  if (gear_now_ != 0 && now_ms - gear_heard_at_ >= kGearStaleMs) gear_now_ = 0;
  if (now_ms - rev_heard_at_ >= kRevStaleMs) {
    rev_now_ = 0;
    rev_alert_ = false;
  }
  if (mode_value_ >= 0 && now_ms - mode_heard_at_ >= kModeStaleMs) {
    mode_now_.clear();
    mode_value_ = -1;
  }
  const bool gear_due = gear_asked_at_ == 0 || now_ms - gear_asked_at_ >= kGearPollMs;
  const bool rev_due = rev_max_ != 0 &&
                       (rev_asked_at_ == 0 || now_ms - rev_asked_at_ >= kRevPollMs);
  if (turn_now_ != 0 && now_ms - turn_seen_at_ >= kTurnHoldMs) turn_now_ = 0;
  const bool turn_due = turn_on_ &&
                        (turn_asked_at_ == 0 || now_ms - turn_asked_at_ >= kTurnPollMs);
  const bool mode_due = !mode_names_.empty() &&
                        (mode_asked_at_ == 0 || now_ms - mode_asked_at_ >= kModePollMs);
  if (!gear_due && !rev_due && !mode_due && !turn_due) return;
  if (!vehicle_shadowed_) {
    if (transport_.shadow(kVehicleFblock, 0, true) != 0) {
      gear_asked_at_ = now_ms;  // try again at the gear pace
      return;
    }
    vehicle_shadowed_ = true;
  }
  if (gear_due) {
    gear_asked_at_ = now_ms;
    ask_vehicle(kVehicleGearBox);
  }
  if (rev_due) {
    rev_asked_at_ = now_ms;
    ask_vehicle(kVehicleEngineSpeed);
  }
  if (mode_due) {
    mode_asked_at_ = now_ms;
    ask_vehicle(kVehicleDynamic);
  }
  if (turn_due) {
    turn_asked_at_ = now_ms;
    ask_vehicle(kVehicleIndicate);
  }
}

void F54MostController::ask_vehicle(std::uint16_t function) {
  VmostMessage get;
  get.address = vehicle_host_;
  get.fblock = kVehicleFblock;
  get.instance = 0;
  get.function = function;
  get.operation = kMostOpGet;
  get.channel = kMostControlChannel;
  (void)transport_.send(get);
}

// A gear batch or gear clear was refused or not answered. Three in a row: no
// gear screen for 30 s; if it was the clear that failed, also stop tracking a
// glyph the HUD will not let us take down.
void F54MostController::gear_failed(std::uint64_t now_ms, bool was_clear) {
  if (++gear_failures_ < kGearFailureLimit) return;
  gear_failures_ = 0;
  gear_pause_until_ = now_ms + kGearPauseMs;
  if (was_clear) gear_forget(false);
}

// Stop tracking the glyph: it was cleared, the factory side took the picture
// over, or the HUD will not let us clear it. visible_buffer is only reset after
// an acknowledged clear; otherwise the next draw must still swap the old buffer
// away.
void F54MostController::gear_forget(bool cleared) {
  gear_shown_ = 0;
  rev_shown_ = -1;
  mode_shown_.clear();
  turn_shown_ = 0;
  gear_dirty_ = false;
  if (cleared) {
    oem_frame_up_ = false;
    for (int i = 0; i < 2; ++i) terminals_[i].visible_buffer = 0;
  }
}

void F54MostController::shutdown() {
  if (stopped_) return;
  if (vehicle_shadowed_) {
    (void)transport_.shadow(kVehicleFblock, 0, false);
    vehicle_shadowed_ = false;
  }
  if (shadowed_) {
    (void)transport_.shadow(0xf1, 0x06, false);
    (void)transport_.shadow(kHudFblock, kHudInstanceKombi, false);
    (void)transport_.shadow(kHudFblock, kHudInstanceHud, false);
    (void)transport_.shadow(kRegistryFblock, 0, false);
    shadowed_ = false;
  }
  transport_.close();
  batch_ = Batch::kNone;
  stopped_ = true;
  phase_ = F54MostPhase::kStopped;
}

void F54MostController::stop() {
  shutdown();
}

}  // namespace entryevo
