#ifndef ENTRYEVO_F54_MOST_CONTROLLER_H
#define ENTRYEVO_F54_MOST_CONTROLLER_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "f54_most.h"

namespace entryevo {

enum class F54MostPhase {
  kIdle,
  kLookup,
  kProbe,
  kReady,
  kStopped,
};

// Single-threaded deterministic MOST HUD + 6WB dual-terminal protocol engine.
// Car-verified on 2022 MINI F54 EntryNav2:
//   - Registry lookup (0x02/00 0x0a01) uses Control Channel (channel = 0).
//   - HUDTerminal (0x82/00, and 0x82/02 if present) batches use MOST Packetizer
//     (channel = 2) with op = 6 (StartResultAck) followed by
//     vmostMostPacketizerFlush(host, 0x82, inst, 0x0300, 0).
class F54MostController {
 public:
  explicit F54MostController(VmostTransport& transport);

  bool submit(const F54DisplayFrame& frame);
  // Gear screen: while no guidance is on the HUD, show the current gear (polled
  // from Vehicle 05/00 GearBox). Off by default. Gear batches are never fatal:
  // refused or unanswered ones pause the gear screen, guidance keeps working.
  void enable_gear(bool on) { gear_enabled_ = on; }
  // The part of the picture the windscreen really shows, from its top left
  // corner (measured with the probe's ruler card); the gear screen is laid out
  // inside it. 0 = the whole picture.
  void set_visible(unsigned width, unsigned height) {
    visible_w_ = width;
    visible_h_ = height;
  }
  // The gear glyph itself; off = the screen's other parts without it (and no
  // screen at all when none of them has anything to show).
  void show_gear(bool on) { show_gear_ = on; }
  // Rev band on the gear screen (EngineSpeed2, polled). max_rpm = the band's
  // full length, warn_rpm = where it turns amber; 0 = no band.
  // shift_rpm = from there every lit cell and the gear are amber; 0 = never.
  void enable_revs(unsigned max_rpm, unsigned warn_rpm, unsigned shift_rpm = 0) {
    rev_max_ = max_rpm;
    rev_warn_ = warn_rpm;
    rev_shift_ = shift_rpm;
  }
  int revs_shown() const { return rev_shown_; }  // lit cells, +100 in shift alert
  int mode_value() const { return mode_value_; } // last VehicleDynamic mode, -1 = none
  // Drive mode as a text line on the gear screen (VehicleDynamic, polled).
  // names[value] = the text for that mode value; a value without a name shows
  // nothing (mode_value() still reports it). Empty = off.
  void enable_mode(const std::vector<std::string>& names) {
    mode_names_ = names;
    if (names.empty()) {
      mode_now_.clear();
      mode_value_ = -1;
    }
  }
  const std::string& mode_shown() const { return mode_shown_; }
  // Turn indicators as arrows beside the gear (Indicate, polled). left / right /
  // both = the values of StatusIndicateDirection that mean it; on = false: off.
  void enable_turn(bool on, int left = 1, int right = 2, int both = 3) {
    turn_on_ = on;
    turn_left_ = left; turn_right_ = right; turn_both_ = both;
    if (!on) { turn_now_ = 0; turn_value_ = -1; }
  }
  int turn_shown() const { return turn_shown_; }  // bit 0 left, bit 1 right
  int turn_value() const { return turn_value_; }  // last raw value, -1 = none
  char gear_shown() const { return gear_shown_; }
  bool gear_paused(std::uint64_t now_ms) const { return now_ms < gear_pause_until_; }
  void tick(std::uint64_t now_ms);
  void shutdown();

  F54MostPhase phase() const { return phase_; }
  // Something of ours may be on the HUD: guidance, or a gear glyph.
  bool drawn() const { return drawn_ || gear_dirty_; }
  bool failed() const { return phase_ == F54MostPhase::kStopped; }
  const F54LayoutDecision& layout() const { return layout_; }
  const F54DisplayFrame& last_frame() const { return last_frame_; }

  bool has_hud() const { return terminals_[0].present; }
  bool has_kombi() const { return terminals_[1].present; }
  std::uint16_t hud_host() const { return terminals_[0].host; }
  std::uint16_t kombi_host() const { return terminals_[1].host; }

 private:
  enum class Batch { kNone, kProbe, kDraw, kClear, kGear, kGearClear };

  struct TerminalState {
    std::uint8_t instance = 0;  // 0x00 = HUD, 0x02 = 6WB KOMBI
    bool present = false;
    std::uint16_t host = 0;
    F54HandleMap handles;
    F54HandleLearner learner;
    F54PictureBox picture_box;
    std::uint16_t canvas_width = 120;
    std::uint16_t canvas_height = 72;
    bool size_measured = false;
    std::uint16_t visible_buffer = 0;
    std::uint16_t next_visible_buffer = 0;
  };

  struct RecentCall {
    RecentCall() = default;
    RecentCall(std::uint8_t inst, const F54MostCall& c, std::uint64_t t)
        : instance(inst), call(c), at(t) {}
    std::uint8_t instance = 0;
    F54MostCall call;
    std::uint64_t at = 0;
  };

  int terminal_slot(std::uint8_t instance) const;
  void on_message(const VmostMessage& message, std::uint64_t now_ms);
  void start_lookup(std::uint64_t now_ms);
  void start_probe(std::uint64_t now_ms);
  void finish_probe();
  bool send_packetizer_batch(const TerminalState& term,
                             const std::vector<F54MostCall>& calls,
                             std::uint64_t now_ms);
  void start_draw(const F54DisplayFrame& frame, std::uint64_t now_ms);
  void start_clear(std::uint64_t now_ms);
  void start_gear(char glyph, std::uint64_t now_ms);
  void start_gear_clear(std::uint64_t now_ms);
  void poll_gear(std::uint64_t now_ms);
  void ask_vehicle(std::uint16_t function);
  // The arrows blink on the HUD's own clock: on first, then off and on every
  // kTurnBlinkMs (the car's value says which side, not when the lamp is lit).
  int turn_wanted(std::uint64_t now_ms) const;
  char glyph_wanted() const { return show_gear_ ? gear_now_ : ' '; }
  bool something_to_show() const {
    return show_gear_ || rev_wanted() >= 0 || !mode_now_.empty() || turn_now_ != 0;
  }
  int rev_wanted() const {
    return rev_max_ == 0 ? -1 : rev_now_ + (rev_alert_ ? 100 : 0);
  }
  void gear_failed(std::uint64_t now_ms, bool was_clear);
  void gear_forget(bool cleared);
  bool gear_batch() const { return batch_ == Batch::kGear || batch_ == Batch::kGearClear; }
  void finish_batch();
  bool ours(const VmostMessage& message, std::uint64_t now_ms) const;
  void stop();

  VmostTransport& transport_;
  F54MostPhase phase_ = F54MostPhase::kIdle;
  std::uint64_t now_ = 0;
  std::uint64_t lookup_at_ = 0;
  unsigned lookup_tries_ = 0;
  std::uint64_t foreign_until_ = 0;
  std::uint64_t batch_sent_at_ = 0;
  std::uint64_t last_send_at_ = 0;
  bool registry_received_ = false;
  bool shadowed_ = false;
  bool stopped_ = false;

  TerminalState terminals_[2];
  F54LayoutDecision layout_;

  bool have_pending_ = false;
  F54DisplayFrame pending_;
  F54DisplayFrame last_frame_;
  bool drawn_ = false;

  bool gear_enabled_ = false;
  std::uint16_t vehicle_host_ = 0;   // 0 = no Vehicle FBlock in the registry
  bool vehicle_shadowed_ = false;
  std::uint64_t gear_asked_at_ = 0;
  std::uint64_t gear_heard_at_ = 0;
  char gear_now_ = 0;                // glyph for the last GearBox value, 0 = unknown
  char gear_shown_ = 0;              // glyph the HUD acknowledged, 0 = none
  bool gear_dirty_ = false;          // a gear batch went out and was not cleared since
  char gear_sending_ = 0;
  unsigned rev_max_ = 0, rev_warn_ = 0, rev_shift_ = 0;
  bool rev_alert_ = false;
  int mode_value_ = -1;
  std::uint64_t rev_asked_at_ = 0, rev_heard_at_ = 0;
  int rev_now_ = 0;       // lit cells for the last EngineSpeed2 value
  int rev_shown_ = -1;    // lit cells on the HUD, -1 = no band drawn
  int rev_sending_ = -1;
  std::vector<std::string> mode_names_;
  std::uint64_t mode_asked_at_ = 0, mode_heard_at_ = 0;
  std::string mode_now_, mode_shown_, mode_sending_;
  bool show_gear_ = true;
  unsigned visible_w_ = 0, visible_h_ = 0;
  bool turn_on_ = false;
  int turn_left_ = 1, turn_right_ = 2, turn_both_ = 3;
  std::uint64_t turn_asked_at_ = 0, turn_seen_at_ = 0, turn_since_ = 0;
  int turn_value_ = -1, turn_now_ = 0, turn_shown_ = 0, turn_sending_ = 0;
  unsigned gear_failures_ = 0;
  std::uint64_t gear_pause_until_ = 0;  // after failures: no gear screen until then
  bool oem_frame_up_ = false;           // the factory side has its HUD frame on show

  // Answer accounting. The HUD answers every call, in order, ~260 ms after the
  // flush. Guidance batches complete early (first frame ack / Packetizer status)
  // as they always did, so their answers may still be arriving when the next
  // batch starts. A gear batch survives a refusal, and a stray ErrorAck would
  // stop a later guidance batch, so it is only sent when nothing is owed and it
  // is only done when nothing is owed again.
  unsigned outstanding_ = 0;      // calls sent to the HUD minus answers received
  unsigned gear_swallow_ = 0;     // answers a timed-out gear batch still has coming
  std::uint64_t gear_swallow_until_ = 0;
  std::uint64_t gear_done_at_ = 0;  // when the gear batch's last answer came in
  bool gear_rxc_ = false;

  Batch batch_ = Batch::kNone;
  bool batch_ack_ = false;
  bool batch_complete_ = false;
  bool batch_refused_ = false;
  F54DisplayFrame active_frame_;
  unsigned missed_ = 0;
  std::deque<RecentCall> recent_;
};

bool f54_same_guidance(const F54DisplayFrame& a, const F54DisplayFrame& b);

}  // namespace entryevo

#endif
