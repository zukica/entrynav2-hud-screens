#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "f54_most_controller.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
  }
}

class FakeVmostTransport : public entryevo::VmostTransport {
 public:
  bool open_ok = true;
  bool answer_registry = true;
  bool include_kombi = true;
  bool answer_sizes = true;
  bool answer_draws = true;
  bool include_vehicle = false;
  int gear = -1;                 // GearBox answer, -1 = Vehicle stays silent
  bool refuse_polygons = false;  // ErrorAck for AddPolygon

  std::vector<entryevo::VmostMessage> sent;
  int flush_count = 0;
  std::deque<entryevo::VmostMessage> inbox;

  bool open() override {
    if (!open_ok) {
      err_ = "open refused";
      return false;
    }
    return true;
  }

  int shadow(std::uint8_t, std::uint8_t, bool) override { return 0; }

  int send(const entryevo::VmostMessage& message) override {
    sent.push_back(message);
    if (message.fblock == 0x02 && message.function == 0x0a01 && answer_registry) {
      entryevo::VmostMessage reply;
      reply.address = 0x0100;
      reply.fblock = 0x02;
      reply.instance = 0x00;
      reply.function = 0x0a01;
      reply.operation = entryevo::kMostOpStatus;
      reply.data = {0x01, 0x01, 0x82, 0x00};
      if (include_kombi) {
        reply.data.insert(reply.data.end(), {0x01, 0x02, 0x82, 0x02});
      }
      if (include_vehicle) {
        reply.data.insert(reply.data.end(), {0x01, 0x00, 0x05, 0x00});
      }
      inbox.push_back(reply);
    } else if (message.fblock == 0x05) {
      check(message.function == 0x0228 && message.operation == entryevo::kMostOpGet &&
            message.channel == 0, "Vehicle is only ever asked: Get GearBox on the control channel");
      if (gear >= 0) {
        entryevo::VmostMessage reply;
        reply.address = message.address;
        reply.fblock = 0x05;
        reply.function = 0x0228;
        reply.operation = entryevo::kMostOpStatus;
        reply.data = {static_cast<std::uint8_t>(gear)};
        inbox.push_back(reply);
      }
    } else if (message.fblock == 0x82 && message.function == 0x0c04 &&
               answer_sizes) {
      entryevo::VmostMessage reply;
      reply.address = message.address;
      reply.fblock = 0x82;
      reply.instance = message.instance;
      reply.function = 0x0c04;
      reply.operation = entryevo::kMostOpResultAck;
      reply.data = {0x00, 0x05, 0x00, 0x78, 0x00, 0x48};  // 120x72
      inbox.push_back(reply);
    } else if (message.fblock == 0x82 && answer_draws) {
      entryevo::VmostMessage reply;
      reply.address = message.address;
      reply.fblock = 0x82;
      reply.instance = message.instance;
      reply.function = message.function;
      reply.operation = (refuse_polygons && message.function == 0x021d)
                            ? entryevo::kMostOpErrorAck
                            : entryevo::kMostOpResultAck;
      reply.data = message.data;
      inbox.push_back(reply);
    }
    return 0;
  }

  int flush_packetizer(std::uint16_t addr, std::uint8_t fb, std::uint8_t inst,
                       std::uint16_t fkt, std::uint32_t op) override {
    ++flush_count;
    check(fb == 0x82 && fkt == 0x0300 && op == 0,
          "flush_packetizer targets 0x82 0x0300 op=0");
    if (answer_draws) {
      entryevo::VmostMessage tx_ok;
      tx_ok.address = 0x0100;
      tx_ok.fblock = 0xf1;
      tx_ok.instance = 0x06;
      tx_ok.function = 0x001;
      tx_ok.operation = entryevo::kMostOpStatus;
      tx_ok.data = {0x01, static_cast<std::uint8_t>(addr >> 8),
                    static_cast<std::uint8_t>(addr), fb, inst, 0x03, 0x00, 0x00};
      inbox.push_back(tx_ok);
    }
    return 0;
  }

  int pump(int) override { return 0; }

  bool next(entryevo::VmostMessage* message) override {
    if (inbox.empty()) return false;
    *message = inbox.front();
    inbox.pop_front();
    return true;
  }

  void close() override {}
  const std::string& error() const override { return err_; }

 private:
  std::string err_;
};

entryevo::F54DisplayFrame sample_frame() {
  entryevo::F54DisplayFrame f;
  f.kind = entryevo::F54FrameKind::kGuidance;
  f.terminal = 0x82;
  f.instance = 0;
  f.guidance.state = entryevo::RouteState::kActive;
  f.guidance.has_maneuver = true;
  f.guidance.maneuver_type = 6;
  f.guidance.distance_m = 200;
  f.guidance.distance_text = "200";
  f.guidance.display_distance_unit = 1;
  f.guidance.road = "MAIN ST";
  f.guidance.lanes = "0/1000/0;2/90/90";
  return f;
}

void test_packetizer_dual_terminal() {
  FakeVmostTransport transport;
  entryevo::F54MostController ctrl(transport);

  check(ctrl.submit(sample_frame()), "guidance frame accepted");
  std::uint64_t t = 100;
  for (int i = 0; i < 60 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(), "Packetizer dual-terminal draw succeeds");
  check(ctrl.has_hud() && ctrl.hud_host() == 0x0101, "HUD 82/00 discovered");
  check(ctrl.has_kombi() && ctrl.kombi_host() == 0x0102, "KOMBI 82/02 discovered");
  check(transport.flush_count >= 4, "vmostMostPacketizerFlush invoked for probe & draw");

  bool channels_valid = true;
  bool all_hud_op6 = true;
  bool drew_hud = false;
  bool drew_kombi = false;

  for (const entryevo::VmostMessage& m : transport.sent) {
    if (m.fblock == 0x02) {
      if (m.channel != 0) channels_valid = false;
    } else if (m.fblock == 0x82) {
      if (m.channel != 2) channels_valid = false;
      if (m.operation != entryevo::kMostOpStartResultAck) all_hud_op6 = false;
      if (m.function == 0x021d && m.instance == 0x00) drew_hud = true;
      if (m.function == 0x021d && m.instance == 0x02) drew_kombi = true;
    }
  }
  check(channels_valid, "Registry uses channel 0 and HUDTerminal uses Packetizer channel 2");
  check(all_hud_op6, "every HUDTerminal call uses op 6 (StartResultAck)");
  check(drew_hud && drew_kombi, "polygons drawn to both 82/00 HUD and 82/02 KOMBI");

  entryevo::F54DisplayFrame clr = sample_frame();
  clr.kind = entryevo::F54FrameKind::kClear;
  check(ctrl.submit(clr), "clear submitted");
  for (int i = 0; i < 40 && ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && !ctrl.drawn(), "clear completed cleanly");
}

void test_fallback_when_c04_unanswered() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  transport.answer_sizes = false;
  entryevo::F54MostController ctrl(transport);

  check(ctrl.submit(sample_frame()), "frame submitted");
  std::uint64_t t = 100;
  for (int i = 0; i < 80 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(),
        "controller falls back to MINI F54 defaults when 0xC04 times out");
}

void test_startup_clear_probe_enables_layout() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  entryevo::F54MostController ctrl(transport);

  // Mirrors entryevo_guidance_forwarder startup: submit kClear before any
  // guidance frame arrives so layout().output_enabled becomes true.
  entryevo::F54DisplayFrame probe;
  probe.kind = entryevo::F54FrameKind::kClear;
  check(ctrl.submit(probe), "startup clear probe accepted");

  std::uint64_t t = 100;
  for (int i = 0; i < 40 && !ctrl.layout().output_enabled && !ctrl.failed();
       ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.layout().output_enabled,
        "startup clear probe discovers 82/00 and enables layout output");
  check(!ctrl.drawn(), "startup clear probe does not draw on HUD");

  // Once layout is ready, a guidance frame draws immediately.
  check(ctrl.submit(sample_frame()), "guidance frame accepted after probe");
  for (int i = 0; i < 40 && !ctrl.drawn() && !ctrl.failed(); ++i) {
    ctrl.tick(t);
    t += 50;
  }
  check(!ctrl.failed() && ctrl.drawn(),
        "guidance draws after startup probe enables layout");
}

}  // namespace

std::uint64_t run(entryevo::F54MostController& ctrl, std::uint64_t t, int ms) {
  for (int i = 0; i < ms / 20; ++i) { ctrl.tick(t); t += 20; }
  return t;
}

unsigned vehicle_messages(const FakeVmostTransport& transport) {
  unsigned n = 0;
  for (const entryevo::VmostMessage& m : transport.sent) if (m.fblock == 0x05) ++n;
  return n;
}

entryevo::F54DisplayFrame clear_frame() {
  entryevo::F54DisplayFrame f;
  f.kind = entryevo::F54FrameKind::kClear;
  return f;
}

void test_gear_glyphs_and_calls() {
  check(entryevo::f54_gear_glyph(1) == 'N' && entryevo::f54_gear_glyph(2) == 'R' &&
        entryevo::f54_gear_glyph(3) == 'P' && entryevo::f54_gear_glyph(5) == '1' &&
        entryevo::f54_gear_glyph(12) == '8', "GearBox values map to P R N and gears");
  check(entryevo::f54_gear_glyph(0) == 0 && entryevo::f54_gear_glyph(4) == 0 &&
        entryevo::f54_gear_glyph(14) == 0, "unknown GearBox values show nothing");
  std::uint16_t next = 0;
  const std::vector<entryevo::F54MostCall> calls = entryevo::f54_gear_frame_calls(
      entryevo::f54_default_handles(), 5, &next, 'R', 126, 77);
  unsigned polygons = 0;
  for (const entryevo::F54MostCall& c : calls) {
    if (c.function != entryevo::kHudAddPolygon) continue;
    ++polygons;
    check((c.data.size() == 22 || c.data.size() == 26) && c.data[0] == 0 && c.data[1] == 6,
          "glyph goes into the hidden buffer, as 4- and 5-point pieces");
    for (std::size_t i = 6; i + 3 < c.data.size(); i += 4) {
      const unsigned x = (c.data[i] << 8) | c.data[i + 1], y = (c.data[i + 2] << 8) | c.data[i + 3];
      check(x <= 126 && y <= 77, "glyph stays inside the 126x77 picture");
    }
  }
  check(polygons == 11 && next == 6,
        "R = five strokes, two round corners of two pieces, one square corner and a leg, into buffer B");
  check(calls.size() >= 2 && calls[calls.size() - 2].function == entryevo::kHudSwitchVisibility &&
        calls.back().function == entryevo::kHudSetVisibility && calls.back().data[1] == 1,
        "gear batch ends with swap then show frame, as guidance does");
  check(entryevo::f54_gear_frame_calls(entryevo::f54_default_handles(), 0, &next, 0, 126, 77).empty(),
        "no glyph, no calls");
}

void test_gear_screen_yields_to_guidance() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  transport.include_vehicle = true;
  transport.gear = 3;
  entryevo::F54MostController ctrl(transport);
  ctrl.enable_gear(true);
  check(ctrl.submit(clear_frame()), "startup clear accepted");
  std::uint64_t t = run(ctrl, 100, 2000);
  check(!ctrl.failed() && ctrl.gear_shown() == 'P' && ctrl.drawn(), "idle: P on the HUD");
  transport.gear = 5;
  t = run(ctrl, t, 1000);
  check(ctrl.gear_shown() == '1', "gear change redraws");

  transport.gear = 6;
  check(ctrl.submit(sample_frame()), "guidance accepted over the gear screen");
  t = run(ctrl, t, 2000);
  check(ctrl.drawn() && ctrl.gear_shown() == 0, "guidance replaces the gear screen and keeps the HUD");

  check(ctrl.submit(clear_frame()), "guidance end accepted");
  t = run(ctrl, t, 2000);
  check(ctrl.gear_shown() == '2', "after guidance the gear screen comes back");

  transport.gear = -1;  // Vehicle falls silent
  t = run(ctrl, t, 5000);
  check(ctrl.gear_shown() == 0 && !ctrl.drawn() && !ctrl.failed(), "gear unknown: screen taken down");
}

void test_gear_screen_off_by_default() {
  FakeVmostTransport transport;
  transport.include_vehicle = true;
  transport.gear = 3;
  entryevo::F54MostController ctrl(transport);
  check(ctrl.submit(clear_frame()), "startup clear accepted");
  (void)run(ctrl, 100, 3000);
  check(vehicle_messages(transport) == 0 && ctrl.gear_shown() == 0 && !ctrl.drawn(),
        "without enable_gear nothing is asked or drawn");
}

void test_gear_failure_keeps_guidance() {
  FakeVmostTransport transport;
  transport.include_kombi = false;
  transport.include_vehicle = true;
  transport.gear = 7;
  transport.refuse_polygons = true;
  entryevo::F54MostController ctrl(transport);
  ctrl.enable_gear(true);
  check(ctrl.submit(clear_frame()), "startup clear accepted");
  std::uint64_t t = run(ctrl, 100, 6000);
  check(!ctrl.failed() && ctrl.gear_shown() == 0, "refused gear screen does not stop the controller");
  t = run(ctrl, t, 2000);
  transport.refuse_polygons = false;
  check(ctrl.submit(sample_frame()), "guidance accepted");
  (void)run(ctrl, t, 2000);
  check(!ctrl.failed() && ctrl.drawn(), "turn arrows still draw");
}

int main() {
  test_gear_glyphs_and_calls();
  test_gear_screen_yields_to_guidance();
  test_gear_screen_off_by_default();
  test_gear_failure_keeps_guidance();
  test_packetizer_dual_terminal();
  test_fallback_when_c04_unanswered();
  test_startup_clear_probe_enables_layout();
  if (failures != 0) {
    std::fprintf(stderr, "%d F54 MOST controller tests failed\n", failures);
    return 1;
  }
  std::printf("All F54 MOST controller tests passed\n");
  return 0;
}
