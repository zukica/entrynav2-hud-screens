// Gear screen against a HUD that answers like the car: every call of a batch
// is answered 260 ms after the flush, a few answers per tick, then F1/06 0x005.
// The rule under test: whatever the gear screen runs into, the controller must
// not fail (a failed controller ends the forwarder and the turn arrows).
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "f54_most_controller.h"

using namespace entryevo;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}

struct Car : VmostTransport {
  std::uint64_t now = 0;
  int gear = 3;                  // GearBox answer, -1 = Vehicle silent
  int rpm = 800;                 // EngineSpeed2 answer, -1 = silent
  int mode = 3;                  // VehicleDynamic answer, -1 = silent
  int indicate = 0;              // Indicate answer
  unsigned rev_asked = 0;
  bool hud_answers = true;
  bool refuse_gear_polygons = false;  // ErrorAck for AddPolygon in batches without SetText
  unsigned per_tick = 2;         // answers handed over per pump
  struct Later { std::uint64_t at; VmostMessage m; };
  std::deque<Later> later;
  std::deque<VmostMessage> inbox;
  std::vector<VmostMessage> hud_sent, batch;
  std::string err;

  bool open() override { return true; }
  int shadow(std::uint8_t, std::uint8_t, bool) override { return 0; }
  int send(const VmostMessage& m) override {
    if (m.fblock == 0x05 && m.function == 0x0cd0) {
      ++rev_asked;
      if (rpm >= 0) {
        VmostMessage r; r.address = m.address; r.fblock = 5; r.function = 0x0cd0;
        r.operation = kMostOpStatus;
        r.data = {static_cast<std::uint8_t>((rpm * 4) >> 8), static_cast<std::uint8_t>(rpm * 4)};
        inbox.push_back(r);
      }
    } else if (m.fblock == 0x05 && m.function == 0x0cca) {
      VmostMessage r; r.address = m.address; r.fblock = 5; r.function = 0x0cca;
      r.operation = kMostOpStatus;
      r.data = {static_cast<std::uint8_t>(indicate)};
      inbox.push_back(r);
    } else if (m.fblock == 0x05 && m.function == 0x0c73) {
      if (mode >= 0) {
        VmostMessage r; r.address = m.address; r.fblock = 5; r.function = 0x0c73;
        r.operation = kMostOpStatus;
        r.data = {static_cast<std::uint8_t>(mode), 0, 0, 0};
        inbox.push_back(r);
      }
    } else if (m.fblock == 0x05) {
      if (gear >= 0) {
        VmostMessage r; r.address = m.address; r.fblock = 5; r.function = 0x228;
        r.operation = kMostOpStatus; r.data = {static_cast<std::uint8_t>(gear)};
        inbox.push_back(r);
      }
    } else if (m.fblock == 0x02) {
      VmostMessage r; r.address = 0x100; r.fblock = 2; r.function = 0x0a01;
      r.operation = kMostOpStatus; r.data = {1, 1, 0x82, 0, 1, 0, 5, 0};
      inbox.push_back(r);
    } else {
      hud_sent.push_back(m);
      batch.push_back(m);
    }
    return 0;
  }
  int flush_packetizer(std::uint16_t, std::uint8_t, std::uint8_t, std::uint16_t, std::uint32_t) override {
    bool text = false;
    for (const VmostMessage& m : batch) if (m.function == kHudSetText) text = true;
    if (hud_answers) {
      for (const VmostMessage& m : batch) {
        VmostMessage r = m;
        if (m.function == kHudImageGetSize) { r.operation = kMostOpResultAck; r.data = {0, 5, 0, 0x7e, 0, 0x4d}; }
        else r.operation = (refuse_gear_polygons && !text && m.function == kHudAddPolygon)
                               ? kMostOpErrorAck : kMostOpResultAck;
        later.push_back({now + 260, r});
      }
      VmostMessage done; done.fblock = 0xf1; done.instance = 6; done.function = 5; done.operation = kMostOpStatus;
      later.push_back({now + 260, done});
    }
    batch.clear();
    return 0;
  }
  int pump(int) override {
    for (unsigned n = 0; !later.empty() && later.front().at <= now && n < per_tick; ++n) {
      inbox.push_back(later.front().m);
      later.pop_front();
    }
    return 0;
  }
  bool next(VmostMessage* m) override {
    if (inbox.empty()) return false;
    *m = inbox.front(); inbox.pop_front();
    return true;
  }
  void close() override {}
  const std::string& error() const override { return err; }

  // The factory navigation asks the HUD for something (seen through the shadow).
  void factory_show_frame(bool on) {
    VmostMessage m; m.address = 0x101; m.fblock = 0x82; m.function = kHudSetVisibility;
    m.operation = kMostOpStartResultAck; m.data = {0, 1, static_cast<std::uint8_t>(on ? 1 : 0)};
    inbox.push_back(m);
  }
  unsigned frame_shows(bool on) const {
    unsigned n = 0;
    for (const VmostMessage& m : hud_sent)
      if (m.function == kHudSetVisibility && m.data.size() == 3 && m.data[1] == 1 && m.data[2] == (on ? 1 : 0)) ++n;
    return n;
  }
};

struct Rig {
  Car car;
  F54MostController ctrl;
  Rig() : ctrl(car) {
    ctrl.enable_gear(true);
    F54DisplayFrame probe;  // the forwarder's startup clear
    probe.kind = F54FrameKind::kClear;
    ctrl.submit(probe);
  }
  void run(int ms) { for (int i = 0; i < ms / 20; ++i) { ctrl.tick(car.now); car.now += 20; } }
  F54DisplayFrame guidance() {
    F54DisplayFrame f; f.kind = F54FrameKind::kGuidance;
    f.guidance.state = RouteState::kActive; f.guidance.has_maneuver = true;
    f.guidance.maneuver_type = 6; f.guidance.distance_text = "200"; f.guidance.road = "MAIN ST";
    return f;
  }
  F54DisplayFrame clear() { F54DisplayFrame f; f.kind = F54FrameKind::kClear; return f; }
  bool arrows_still_work() {
    car.hud_answers = true; car.refuse_gear_polygons = false;
    ctrl.submit(guidance());
    run(3000);
    return !ctrl.failed() && ctrl.drawn() && ctrl.gear_shown() == 0;
  }
};

void test_normal_cycle() {
  Rig r;
  r.run(2000);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.drawn(), "P is up shortly after start");
  const std::string ready = r.ctrl.layout().reason;
  r.car.gear = 5; r.run(1000);
  check(r.ctrl.gear_shown() == '1', "gear change redraws");
  r.ctrl.submit(r.guidance()); r.run(1000);
  check(r.ctrl.drawn() && r.ctrl.gear_shown() == 0, "guidance takes the HUD");
  r.car.gear = 6; r.run(2000);
  check(r.ctrl.gear_shown() == 0, "no gear glyph while guidance is up");
  r.ctrl.submit(r.clear()); r.run(1500);
  check(r.ctrl.gear_shown() == '2', "gear screen returns after guidance");
  check(r.ctrl.layout().reason == ready, "layout reason never changes at runtime (it would clear arrows)");
}

void test_refused_gear_batch_with_guidance_arriving() {
  Rig r;
  r.car.refuse_gear_polygons = true;
  r.run(400);                      // first gear batch is in flight
  r.ctrl.submit(r.guidance());     // a turn arrives while its answers trickle in
  r.run(8000);
  check(!r.ctrl.failed(), "late refusals of a gear batch are not charged to the guidance batch");
  check(r.ctrl.drawn() && r.ctrl.gear_shown() == 0, "the arrow got drawn");
}

void test_refused_gear_is_cleaned_up_and_paused() {
  Rig r;
  r.car.refuse_gear_polygons = true;
  r.run(8000);
  check(!r.ctrl.failed() && r.ctrl.gear_shown() == 0, "refused gear screen: controller alive, no glyph claimed");
  check(r.car.frame_shows(false) >= 1 && !r.ctrl.drawn(), "what the HUD did take of it is taken down");
  const std::size_t sent = r.car.hud_sent.size();
  r.run(15000);
  check(r.car.hud_sent.size() == sent, "paused: nothing is sent for a while");
  r.car.refuse_gear_polygons = false;
  r.run(30000);
  check(r.ctrl.gear_shown() == 'P', "after the pause the gear screen tries again");
  check(r.arrows_still_work(), "turn arrows still work");
}

void test_hud_goes_silent_with_glyph_up() {
  for (int vehicle_silent = 0; vehicle_silent < 2; ++vehicle_silent) {
    Rig r;
    r.run(2000);
    check(r.ctrl.gear_shown() == 'P', "P is up");
    r.car.hud_answers = false;
    r.car.gear = vehicle_silent ? -1 : 5;
    r.run(60000);
    check(!r.ctrl.failed(), "HUD silent with a glyph up: controller does not fail");
    check(r.arrows_still_work(), "turn arrows work once the HUD answers again");
  }
}

void test_factory_navigation() {
  Rig r;
  r.run(6000);  // past the 3 s window in which a call like ours counts as our own echo
  check(r.ctrl.gear_shown() == 'P', "P is up");
  std::size_t sent = r.car.hud_sent.size();
  r.car.factory_show_frame(true);  // factory guidance starts
  r.car.gear = 5;
  r.run(40000);
  check(r.car.hud_sent.size() == sent && !r.ctrl.drawn(),
        "factory frame on show: we draw nothing over it and claim nothing");
  r.car.factory_show_frame(false); // factory guidance ends
  r.run(14000);
  check(r.car.hud_sent.size() == sent, "15 s hold after the factory's last call");
  r.run(3000);
  check(r.ctrl.gear_shown() == '1', "then the gear screen comes back with the current gear");
}

void test_stop_while_first_gear_batch_in_flight() {
  Rig r;
  r.run(400);  // lookup + probe done, the first gear batch just went out
  check(r.ctrl.gear_shown() == 0 && r.ctrl.drawn(), "an unanswered gear batch already counts as drawn");
  r.ctrl.enable_gear(false);       // what the sink does at shutdown
  r.ctrl.submit(r.clear());
  for (int i = 0; i < 90 && r.ctrl.drawn(); ++i) { r.ctrl.tick(r.car.now); r.car.now += 20; }
  check(!r.ctrl.drawn() && r.car.frame_shows(false) >= 1, "shutdown clears a glyph that was still on its way");
}

void test_gear_unknown_takes_glyph_down() {
  Rig r;
  r.run(2000);
  r.car.gear = 4;                  // a value with no glyph
  r.run(1500);
  check(r.ctrl.gear_shown() == 0 && !r.ctrl.drawn() && !r.ctrl.failed(), "unknown gear value: glyph taken down");
  r.car.gear = -1; r.run(5000);
  check(!r.ctrl.failed() && !r.ctrl.drawn(), "Vehicle silent: nothing up, nothing failed");
}

void test_rev_band() {
  Rig r;
  r.ctrl.enable_revs(7200, 6000);  // 600 rpm a cell, amber from cell 10
  r.run(2000);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.revs_shown() == 1, "idle 800 rpm: one cell lit");
  check(r.car.rev_asked > 10, "EngineSpeed2 is polled");
  std::size_t sent = r.car.hud_sent.size();
  r.car.rpm = 1150; r.run(1000);   // still inside cell 1 (600..1199)
  r.car.rpm = 1230; r.run(1000);   // over the edge, but inside the 60 rpm hysteresis
  check(r.car.hud_sent.size() == sent && r.ctrl.revs_shown() == 1, "wobbling revs do not redraw");
  r.car.rpm = 1270; r.run(1000);
  check(r.ctrl.revs_shown() == 2, "a new cell lights 60 rpm past its start");
  r.car.rpm = 6500; r.run(1500);
  check(r.ctrl.revs_shown() == 10, "6500 rpm: ten cells");
  unsigned amber = 0, grey = 0;    // the last batch: fill colours of the band
  for (std::size_t i = r.car.hud_sent.size(); i-- > 0;) {
    const VmostMessage& m = r.car.hud_sent[i];
    if (m.function == kHudRemoveAll) break;
    if (m.function == kHudSetFillColor && m.data[2] == kHudColorAccent) ++amber;
    if (m.function == kHudSetFillColor && m.data[2] == kHudColorDim) ++grey;
  }
  check(amber == 0 && grey == 1, "ten lit cells are white (amber starts at cell 10), two are grey");
  r.car.rpm = 7400; r.run(1500);
  check(r.ctrl.revs_shown() == 12, "past the top: the band is full, not more");
  r.car.rpm = -1; r.run(2500);
  check(r.ctrl.revs_shown() == 0 && r.ctrl.gear_shown() == 'P', "revs silent: empty band, gear stays");
  r.ctrl.submit(r.guidance()); r.run(1500);
  check(r.ctrl.revs_shown() == -1 && r.ctrl.gear_shown() == 0 && r.ctrl.drawn(), "guidance takes the HUD");
  r.car.rpm = 3100; r.ctrl.submit(r.clear()); r.run(1500);
  check(r.ctrl.revs_shown() == 5 && r.ctrl.gear_shown() == 'P', "band and gear return after guidance");
  check(!r.ctrl.failed(), "never failed");
}

std::size_t last_batch_polygons(const Car& car) {
  std::size_t n = 0;
  for (std::size_t i = car.hud_sent.size(); i-- > 0;) {
    if (car.hud_sent[i].function == kHudRemoveAll) break;
    if (car.hud_sent[i].function == kHudAddPolygon) ++n;
  }
  return n;
}

void test_drive_mode() {
  Rig r;
  std::vector<std::string> names(16);
  names[4] = "SPORT";
  r.ctrl.enable_mode(names);
  r.run(2500);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.mode_shown().empty() && r.ctrl.mode_value() == 3,
        "mode 3 has no name: nothing drawn, value known");
  const std::size_t plain = last_batch_polygons(r.car);
  r.car.mode = 4; r.run(2500);
  check(r.ctrl.mode_shown() == "SPORT", "mode change redraws");
  check(last_batch_polygons(r.car) == plain + 22, "SPORT is 22 strokes in the picture");
  for (const VmostMessage& m : r.car.hud_sent) check(m.function != kHudSetText, "no SetText in gear batches");
  r.car.mode = 3; r.run(2500);
  check(r.ctrl.mode_shown().empty() && last_batch_polygons(r.car) == plain, "back to COMFORT: the word goes");
  r.car.mode = -1; r.run(7000);
  check(r.ctrl.mode_value() == -1 && r.ctrl.gear_shown() == 'P', "mode silent: value unknown, the gear stays");
  check(!r.ctrl.failed(), "never failed");
}

void test_switched_off_while_shown() {
  Rig r;
  r.ctrl.enable_revs(6000, 5000, 5600);
  r.run(2000);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.drawn(), "gear screen up");
  r.ctrl.enable_gear(false); r.run(2000);
  check(r.ctrl.gear_shown() == 0 && !r.ctrl.drawn(), "switched off: the glyph is taken down");
  std::size_t sent = r.car.hud_sent.size();
  r.run(3000);
  check(r.car.hud_sent.size() == sent, "and nothing more is drawn");
  r.ctrl.submit(r.guidance()); r.run(1500);
  check(r.ctrl.drawn(), "guidance still draws with the gear screen off");
  r.ctrl.submit(r.clear()); r.run(1500);
  check(!r.ctrl.drawn(), "and clears");
  r.ctrl.enable_gear(true); r.run(2000);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.revs_shown() == 1, "switched on again: back");
  r.ctrl.enable_revs(0, 0); r.run(2000);
  check(r.ctrl.revs_shown() == -1 && r.ctrl.gear_shown() == 'P', "revs off: plain gear screen");
  check(!r.ctrl.failed(), "never failed");
}

// Runs for ms and counts in how many 20 ms steps the arrows were up, and the
// changes between up and down.
struct Blink { int up, changes, sides; };
Blink watch(Rig& r, int ms) {
  Blink b = {0, 0, 0};
  int last = r.ctrl.turn_shown();
  for (int t = 0; t < ms; t += 20) {
    r.run(20);
    const int now = r.ctrl.turn_shown();
    if (now != 0) { ++b.up; b.sides |= now; }
    if ((now != 0) != (last != 0)) ++b.changes;
    last = now;
  }
  return b;
}

void test_turn_arrows() {
  Rig r;
  r.ctrl.enable_turn(true);
  r.run(2000);
  check(r.ctrl.gear_shown() == 'P' && r.ctrl.turn_shown() == 0, "no indicator: no arrow");
  r.car.indicate = 1;
  Blink b = watch(r, 4000);
  check(b.sides == 1, "left: only the left arrow");
  check(b.changes >= 6 && b.changes <= 11, "it blinks: on and off about every 400 ms");
  check(b.up > 60 && b.up < 140, "and is up about half the time");
  check(r.ctrl.gear_shown() == 'P', "the gear stays through the blinking");
  r.car.indicate = 3; r.run(600);
  b = watch(r, 3000);
  check(b.sides == 3 && b.changes >= 4, "hazards: both arrows, blinking");
  r.car.indicate = 7; r.run(2500);
  check(r.ctrl.turn_shown() == 0 && r.ctrl.turn_value() == 7, "an unknown value shows nothing, and is reported");
  std::size_t sent = r.car.hud_sent.size();
  r.run(2000);
  check(r.car.hud_sent.size() == sent, "no indicator: no redraws");
  r.car.indicate = 2; r.run(300);
  b = watch(r, 2000);
  check(b.sides == 2, "right");
  r.ctrl.enable_turn(false); r.run(1500);
  check(r.ctrl.turn_shown() == 0 && r.ctrl.gear_shown() == 'P', "switched off: arrow gone, gear stays");
  r.ctrl.enable_turn(true); r.car.indicate = 1; r.run(600);
  r.ctrl.submit(r.guidance()); r.run(1500);
  check(r.ctrl.drawn() && r.ctrl.gear_shown() == 0, "guidance takes the HUD from a blinking arrow");
  check(!r.ctrl.failed(), "never failed");
}

void test_gear_hidden() {
  Rig r;
  r.ctrl.enable_revs(6000, 5000, 5600);
  r.run(2000);
  const std::size_t with_gear = last_batch_polygons(r.car);
  r.ctrl.show_gear(false); r.run(1500);
  check(r.ctrl.gear_shown() == ' ' && r.ctrl.revs_shown() == 1 && r.ctrl.drawn(), "gear hidden: the band stays");
  check(last_batch_polygons(r.car) == 12 && with_gear > 12, "only the twelve cells are drawn");
  std::size_t sent = r.car.hud_sent.size();
  r.car.gear = 6; r.run(1500);
  check(r.car.hud_sent.size() == sent, "a gear change redraws nothing while the gear is hidden");
  r.ctrl.enable_revs(0, 0); r.run(2000);
  check(r.ctrl.gear_shown() == 0 && !r.ctrl.drawn(), "gear and revs both off: no screen at all");
  r.ctrl.show_gear(true); r.run(2000);
  check(r.ctrl.gear_shown() == '2' && r.ctrl.revs_shown() == -1, "gear back on without the band");
  check(!r.ctrl.failed(), "never failed");
}

void test_visible_window() {
  Rig r;
  r.ctrl.set_visible(117, 73);
  r.ctrl.enable_revs(6000, 5000, 5600);
  r.ctrl.enable_turn(true);
  std::vector<std::string> names(16);
  names[3] = "ECO PRO";
  r.ctrl.enable_mode(names);
  r.car.rpm = 5900; r.car.indicate = 3; r.car.gear = 12;
  r.run(2600);
  check(r.ctrl.gear_shown() == '8' && r.ctrl.mode_shown() == "ECO PRO", "the full screen is up");
  unsigned polygons = 0;
  for (const VmostMessage& m : r.car.hud_sent) {
    if (m.function != kHudAddPolygon) continue;
    ++polygons;
    for (std::size_t i = 6; i + 3 < m.data.size(); i += 4) {
      const unsigned x = (m.data[i] << 8) | m.data[i + 1], y = (m.data[i + 2] << 8) | m.data[i + 3];
      check(x <= 117 && y <= 73, "everything stays inside the visible 117 x 73");
    }
  }
  check(polygons > 40, "band, gear, mode word and arrows were all drawn");
}

void test_shift_alert() {
  Rig r;
  r.ctrl.enable_revs(6000, 5000, 5600);  // 500 rpm a cell
  r.car.rpm = 5300; r.run(2500);
  check(r.ctrl.revs_shown() == 10, "5300 rpm: ten cells, no alert");
  unsigned amber = 0, white = 0;
  auto fills = [&]() {
    amber = white = 0;
    for (std::size_t i = r.car.hud_sent.size(); i-- > 0;) {
      const VmostMessage& m = r.car.hud_sent[i];
      if (m.function == kHudRemoveAll) break;
      if (m.function == kHudSetFillColor && m.data[2] == kHudColorAccent) ++amber;
      if (m.function == kHudSetFillColor && m.data[2] == kHudColorMain) ++white;
    }
  };
  fills();
  check(amber == 0 && white == 2, "below 5000's cell edge everything lit is white, the gear too");
  r.car.rpm = 5560; r.run(1500); fills();
  check(r.ctrl.revs_shown() == 11 && amber == 1 && white == 2, "cell 10 (5000..5500) lit: amber cell, white gear");
  r.car.rpm = 5650; r.run(1500); fills();
  check(r.ctrl.revs_shown() == 111 && white == 0 && amber >= 1, "5600: band and gear all amber");
  r.car.rpm = 5550; r.run(1500);
  check(r.ctrl.revs_shown() == 111, "the alert holds through a 120 rpm wobble");
  r.car.rpm = 5400; r.run(1500);
  check(r.ctrl.revs_shown() == 10, "and goes below it");
  check(!r.ctrl.failed(), "never failed");
}

void test_no_rev_polling_without_band() {
  Rig r;
  r.run(3000);
  check(r.car.rev_asked == 0 && r.ctrl.revs_shown() == -1, "no --revs: EngineSpeed2 is never asked");
}

}  // namespace

int main() {
  test_rev_band();
  test_drive_mode();
  test_shift_alert();
  test_visible_window();
  test_gear_hidden();
  test_turn_arrows();
  test_switched_off_while_shown();
  test_no_rev_polling_without_band();
  test_normal_cycle();
  test_refused_gear_batch_with_guidance_arriving();
  test_refused_gear_is_cleaned_up_and_paused();
  test_hud_goes_silent_with_glyph_up();
  test_factory_navigation();
  test_stop_while_first_gear_batch_in_flight();
  test_gear_unknown_takes_glyph_down();
  if (failures != 0) { std::fprintf(stderr, "%d gear screen tests failed\n", failures); return 1; }
  std::puts("All gear screen tests passed");
  return 0;
}
