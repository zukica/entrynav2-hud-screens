// Standalone MINI F54 / EntryNav2 MOST HUD & 6WB Cluster diagnostic/light-up tool.
// Usage on head unit (SSH):
//   ./f54-most-probe scan          # Query MOST Registry, FktIDs (0x000), 0x0201 GetInstance, and 0xC04 sizes
//   ./f54-most-probe draw [secs]   # Draw a test turn-right + 3-lane guidance frame, hold, then clear

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "entryevo_vmost.h"
#include "f54_most.h"
#include "f54_most_controller.h"

namespace {

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

void print_hex(const std::vector<std::uint8_t>& data) {
  for (std::size_t i = 0; i < data.size(); ++i) {
    if (i > 0) std::printf(" ");
    std::printf("%02x", data[i]);
  }
}

std::vector<std::uint8_t> build_get_instance_payload(const char* ascii_name) {
  // Exact OEM apnnavc template (21 bytes for "TopFrame"):
  // [0..1]=0x1000 (SenderHandle), [2]=0x00 (UTF-16BE charset), [3..]=UTF-16BE + 00 00
  std::vector<std::uint8_t> p = {0x10, 0x00, 0x00};
  for (const char* s = ascii_name; *s != '\0'; ++s) {
    p.push_back(0x00);
    p.push_back(static_cast<std::uint8_t>(*s));
  }
  p.push_back(0x00);
  p.push_back(0x00);
  return p;
}

int run_scan() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  std::printf("Connected to vmostd (/var/run/vmost_sockstream).\n");

  const int r1 = transport.shadow(entryevo::kRegistryFblock, 0, true);
  const int r2 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int r3 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, true);
  std::printf("Shadows: 02/00=%d, 82/00=%d, 82/02=%d\n", r1, r2, r3);

  const int s = transport.send(entryevo::f54_registry_request());
  std::printf("Registry 0x0a01 Get (channel=0) send rc=%d\n", s);
  if (s != 0) {
    transport.close();
    return 1;
  }

  std::uint16_t host_hud = 0;
  std::uint16_t host_kombi = 0;
  bool got_registry = false;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && !got_registry) {
    if (transport.pump(50) != 0) {
      std::fprintf(stderr, "ERROR: pump failed: %s\n", transport.error().c_str());
      break;
    }
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        got_registry = true;
        std::printf("Registry Status received (%u bytes):\n",
                    static_cast<unsigned>(msg.data.size()));
        const std::size_t start = (msg.data.size() % 4 == 2) ? 2 : 0;
        for (std::size_t i = start; i + 4 <= msg.data.size(); i += 4) {
          const std::uint16_t addr = static_cast<std::uint16_t>(
              (static_cast<std::uint16_t>(msg.data[i]) << 8U) | msg.data[i + 1]);
          const std::uint8_t fb = msg.data[i + 2];
          const std::uint8_t inst = msg.data[i + 3];
          if (fb == entryevo::kHudFblock || fb == 0x52 || fb == 0x02) {
            std::printf("  Addr=0x%04x  FBlock=0x%02x  Inst=0x%02x%s\n",
                        addr, fb, inst,
                        (fb == 0x82 && inst == 0x00) ? "  <-- HUD (82/00)"
                        : (fb == 0x82 && inst == 0x02) ? "  <-- KOMBI (82/02)"
                                                       : "");
          }
        }
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceKombi, &host_kombi);
      }
    }
  }

  if (!got_registry || host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto send_and_wait = [&](std::uint16_t host, std::uint8_t inst,
                           std::uint16_t fkt, std::uint32_t op,
                           const std::vector<std::uint8_t>& payload,
                           const char* label) {
    entryevo::VmostMessage m;
    m.address = host;
    m.fblock = entryevo::kHudFblock;
    m.instance = inst;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = entryevo::kMostControlChannel;
    const int rc = transport.send(m);
    if (rc != 0) {
      std::printf("  [TX-ERR] %s fkt=0x%03x op=0x%x rc=%d\n", label, fkt, op, rc);
      return;
    }
    const std::uint64_t end = monotonic_ms() + 300;
    bool got = false;
    while (monotonic_ms() < end && !got) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock && rx.instance == inst &&
            rx.function == fkt && rx.operation > 8) {
          std::printf("  [RX] %-20s fkt=0x%03x op=0x%x len=%u data=",
                      label, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          got = true;
        }
      }
    }
    if (!got) {
      std::printf("  [TIMEOUT] %-15s fkt=0x%03x op=0x%x\n", label, fkt, op);
    }
  };

  std::printf("\n--- 1. Querying FktIDs (0x000 Get) on 82/00 @ 0x%04x ---\n", host_hud);
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x000, entryevo::kMostOpGet, {}, "FktIDs");

  std::printf("\n--- 2. Querying 0x0201 GetInstance (op=6, channel=0) ---\n");
  const char* names[] = {
      "TopFrame", "ComingStreet", "Distance", "DistanceToJunction", "Unit",
      "GuidingIcon", "1.GuidingIcon", "2.GuidingIcon",
      "1.LaneGuidance", "2.LaneGuidance",
      "Top_Frame_11", "Coming_Road_11_1",
  };
  for (const char* name : names) {
    send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x201,
                  entryevo::kMostOpStartResultAck,
                  build_get_instance_payload(name), name);
  }

  std::printf("\n--- 3. Probing 0xC04 ImageGetSize (handles 1..48 + SenderHandle test) ---\n");
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x0c04,
                entryevo::kMostOpStartResultAck, {0x10, 0x00, 0x00, 0x05}, "C04 SH+h=5 (4B)");
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x0c04,
                entryevo::kMostOpStartResultAck, {0x10, 0x00, 0x00, 0x1f}, "C04 SH+h=1F (4B)");
  int found_images = 0;
  for (std::uint16_t h = 1; h <= 48; ++h) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = 0x0c04;
    m.operation = entryevo::kMostOpStartResultAck;
    m.data = {static_cast<std::uint8_t>(h >> 8), static_cast<std::uint8_t>(h)};
    m.channel = entryevo::kMostControlChannel;
    if (transport.send(m) != 0) continue;
    const std::uint64_t end = monotonic_ms() + 80;
    while (monotonic_ms() < end) {
      (void)transport.pump(15);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock && rx.instance == entryevo::kHudInstanceHud &&
            rx.function == 0x0c04 && rx.operation > 8) {
          if (rx.operation != 0x9) {
            std::printf("  [IMG] handle=0x%04x op=0x%x len=%u data=", h, rx.operation,
                        static_cast<unsigned>(rx.data.size()));
            print_hex(rx.data);
            std::printf("\n");
            ++found_images;
          }
          goto next_h;
        }
      }
    }
  next_h:;
  }
  std::printf("  (0xC04 scan 1..48 complete, valid image handles found: %d)\n", found_images);

  std::printf("\n--- 4. Testing 0x210 SetText with SenderHandle prefix on handle 2 ---\n");
  entryevo::F54MostCall t6 = entryevo::f54_text_call(2, "HI");
  std::vector<std::uint8_t> with_sh = {0x10, 0x00};
  with_sh.insert(with_sh.end(), t6.data.begin(), t6.data.end());
  send_and_wait(host_hud, entryevo::kHudInstanceHud, t6.function, 6, with_sh, "SetText SH+h=2");

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_draw(int hold_seconds) {
  entryevo::EntryEvoVmostTransport transport;
  entryevo::F54MostController controller(transport);

  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.terminal = entryevo::kHudFblock;
  frame.instance = entryevo::kHudInstanceHud;
  frame.guidance.state = entryevo::RouteState::kActive;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;  // NORMAL_RIGHT
  frame.guidance.distance_m = 200;
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;  // "m"
  frame.guidance.road = "MINI F54 HUD TEST";
  frame.guidance.lanes = "0/1000/0;1/90/0,90;2/90/90";

  (void)controller.submit(frame);

  const std::uint64_t start = monotonic_ms();
  const std::uint64_t draw_deadline = start + 8000;
  while (!controller.failed() && !controller.drawn() &&
         monotonic_ms() < draw_deadline) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }

  std::printf("Phase=%d drawn=%d failed=%d HUD=0x%04x KOMBI=0x%04x reason=%s\n",
              static_cast<int>(controller.phase()), controller.drawn() ? 1 : 0,
              controller.failed() ? 1 : 0, controller.hud_host(),
              controller.kombi_host(), controller.layout().reason.c_str());

  if (controller.failed() || !controller.drawn()) {
    controller.shutdown();
    return 1;
  }

  std::printf("Holding test guidance + lane display for %d seconds...\n", hold_seconds);
  const std::uint64_t hold_until = monotonic_ms() + static_cast<std::uint64_t>(hold_seconds) * 1000;
  while (!controller.failed() && monotonic_ms() < hold_until) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }

  std::printf("Clearing HUD & KOMBI...\n");
  frame.kind = entryevo::F54FrameKind::kClear;
  (void)controller.submit(frame);
  const std::uint64_t clear_deadline = monotonic_ms() + 3000;
  while (!controller.failed() && controller.drawn() &&
         monotonic_ms() < clear_deadline) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  controller.shutdown();
  std::printf("Done.\n");
  return 0;
}

int run_probe_create() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }
  std::printf("HUD 82/00 @ 0x%04x\n", host_hud);

  auto call_hud = [&](std::uint16_t fkt, std::uint32_t op, std::uint32_t ch,
                      const std::vector<std::uint8_t>& payload,
                      const char* label, entryevo::VmostMessage* out_rx) -> bool {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = ch;
    const int rc = transport.send(m);
    if (rc != 0) {
      std::printf("  [TX-ERR] %-22s fkt=0x%03x op=0x%x ch=%u rc=%d\n", label, fkt, op, ch, rc);
      return false;
    }
    const std::uint64_t end = monotonic_ms() + 500;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock &&
            rx.instance == entryevo::kHudInstanceHud &&
            rx.function == fkt && rx.operation > 8) {
          std::printf("  [RX] %-22s fkt=0x%03x op=0x%x ch=%u len=%u data=",
                      label, rx.function, rx.operation, ch,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          if (out_rx != nullptr) *out_rx = rx;
          return rx.operation == entryevo::kMostOpResultAck ||
                 rx.operation == entryevo::kMostOpStatus;
        }
      }
    }
    std::printf("  [TIMEOUT] %-19s fkt=0x%03x op=0x%x ch=%u\n", label, fkt, op, ch);
    return false;
  };

  auto make_create = [](std::uint16_t wire_kind, const char* name) {
    std::vector<std::uint8_t> p = {
        0x10, 0x00,
        static_cast<std::uint8_t>(wire_kind >> 8),
        static_cast<std::uint8_t>(wire_kind & 0xff),
        0x00,
    };
    for (const char* s = name; *s != '\0'; ++s) {
      p.push_back(0x00);
      p.push_back(static_cast<std::uint8_t>(*s));
    }
    p.push_back(0x00);
    p.push_back(0x00);
    return p;
  };

  std::printf("\n--- A. Test 0x200 CreateInstance (op=6, channel=0) ---\n");
  entryevo::VmostMessage rx_top, rx_street, rx_dist, rx_unit, rx_icon;
  bool ok_top = call_hud(0x200, 6, 0, make_create(0x0800, "TopFrame"), "Create TopFrame", &rx_top);

  if (!ok_top) {
    std::printf("\n--- B. Test 0x300 across ch=0/1/2 & retry 0x200 ---\n");
    call_hud(0x300, 0, 0, {}, "0x300 op=0 ch=0", nullptr);
    call_hud(0x300, 2, 0, {}, "0x300 op=2 ch=0", nullptr);
    call_hud(0x300, 6, 0, {0x10, 0x00}, "0x300 op=6 ch=0", nullptr);
    call_hud(0x300, 0, 1, {}, "0x300 op=0 ch=1", nullptr);
    call_hud(0x300, 0, 2, {}, "0x300 op=0 ch=2", nullptr);
    ok_top = call_hud(0x200, 6, 0, make_create(0x0800, "TopFrame"), "Retry Create TopFrame", &rx_top);
  }

  if (ok_top && rx_top.data.size() >= 4) {
    const std::uint16_t h_top = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(rx_top.data[2]) << 8) | rx_top.data[3]);
    std::printf("  => Got TopFrame handle = 0x%04x!\n", h_top);
    call_hud(0x200, 6, 0, make_create(0x0100, "ComingStreet"), "Create ComingStreet", &rx_street);
    call_hud(0x200, 6, 0, make_create(0x0100, "Distance"), "Create Distance", &rx_dist);
    call_hud(0x200, 6, 0, make_create(0x0100, "Unit"), "Create Unit", &rx_unit);
    call_hud(0x200, 6, 0, make_create(0x0400, "1.GuidingIcon"), "Create 1.GuidingIcon", &rx_icon);

    auto get_h = [](const entryevo::VmostMessage& r) -> std::uint16_t {
      if (r.data.size() >= 4 && r.operation == entryevo::kMostOpResultAck) {
        return static_cast<std::uint16_t>((static_cast<std::uint16_t>(r.data[2]) << 8) | r.data[3]);
      }
      return 0;
    };
    const std::uint16_t h_street = get_h(rx_street);
    const std::uint16_t h_dist = get_h(rx_dist);
    const std::uint16_t h_unit = get_h(rx_unit);
    const std::uint16_t h_icon = get_h(rx_icon);

    if (h_street != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_street >> 8), static_cast<std::uint8_t>(h_street),
          0x00, 0x00, 0x03};
      call_hud(0x22b, 6, 0, add, "FrameAdd Street", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_street, "MINI F54 OK");
      call_hud(0x210, 6, 0, t.data, "SetText Street", nullptr);
    }
    if (h_dist != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_dist >> 8), static_cast<std::uint8_t>(h_dist),
          0x00, 0x00, 0x05};
      call_hud(0x22b, 6, 0, add, "FrameAdd Dist", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_dist, "200");
      call_hud(0x210, 6, 0, t.data, "SetText Dist", nullptr);
    }
    if (h_unit != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_unit >> 8), static_cast<std::uint8_t>(h_unit),
          0x00, 0x00, 0x02};
      call_hud(0x22b, 6, 0, add, "FrameAdd Unit", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_unit, "m");
      call_hud(0x210, 6, 0, t.data, "SetText Unit", nullptr);
    }
    if (h_icon != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_icon >> 8), static_cast<std::uint8_t>(h_icon),
          0x00, 0x00, 0x04};
      call_hud(0x22b, 6, 0, add, "FrameAdd Icon", nullptr);
      call_hud(0x0c04, 6, 0, {static_cast<std::uint8_t>(h_icon >> 8), static_cast<std::uint8_t>(h_icon)},
               "ImageGetSize Icon", nullptr);
    }
    entryevo::F54MostCall show = entryevo::f54_show_call(h_top, true);
    call_hud(0x204, 6, 0, show.data, "Show TopFrame", nullptr);
    std::printf("Holding 8s — CHECK HUD NOW!\n");
    std::this_thread::sleep_for(std::chrono::seconds(8));
    entryevo::F54MostCall hide = entryevo::f54_show_call(h_top, false);
    call_hud(0x204, 6, 0, hide.data, "Hide TopFrame", nullptr);
  }

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_sniff(int seconds) {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  const int r1 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int r2 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, true);
  std::printf("Sniffing 82/00 (rc=%d) & 82/02 (rc=%d) for %d seconds...\n", r1, r2, seconds);
  std::printf("Now start or stop OEM navigation in iDrive!\n");
  std::fflush(stdout);

  const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(seconds) * 1000;
  int count = 0;
  while (monotonic_ms() < end) {
    if (transport.pump(50) != 0) break;
    entryevo::VmostMessage rx;
    while (transport.next(&rx)) {
      if (rx.fblock == entryevo::kHudFblock) {
        std::printf("[%3d] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                    ++count, rx.address, rx.fblock, rx.instance,
                    rx.function, rx.operation,
                    static_cast<unsigned>(rx.data.size()));
        const std::size_t show = rx.data.size() > 64 ? 64 : rx.data.size();
        for (std::size_t i = 0; i < show; ++i) {
          if (i > 0) std::printf(" ");
          std::printf("%02x", rx.data[i]);
        }
        if (rx.data.size() > show) std::printf(" ...");
        std::printf("\n");
        std::fflush(stdout);
      }
    }
  }
  std::printf("Sniff done. Total 0x82 messages captured: %d\n", count);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.close();
  return 0;
}

int run_packetizer_test() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        std::printf("--- All FBlocks on non-0x0100 nodes ---\n");
        const std::size_t start = (msg.data.size() % 4 == 2) ? 2 : 0;
        for (std::size_t i = start; i + 4 <= msg.data.size(); i += 4) {
          const std::uint16_t addr = static_cast<std::uint16_t>(
              (static_cast<std::uint16_t>(msg.data[i]) << 8U) | msg.data[i + 1]);
          const std::uint8_t fb = msg.data[i + 2];
          const std::uint8_t inst = msg.data[i + 3];
          if (addr != 0x0100) {
            std::printf("  Addr=0x%04x  FBlock=0x%02x  Inst=0x%02x\n", addr, fb, inst);
          }
        }
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto wrap_pkt = [](std::uint16_t inner_fkt, std::uint8_t inner_op,
                     const std::vector<std::uint8_t>& inner_payload) {
    const std::uint16_t inner_len = static_cast<std::uint16_t>(inner_payload.size());
    const std::uint16_t total_len = static_cast<std::uint16_t>(4 + inner_len);
    std::vector<std::uint8_t> out;
    out.push_back(static_cast<std::uint8_t>(total_len >> 8));
    out.push_back(static_cast<std::uint8_t>(total_len & 0xff));
    const std::uint16_t fkt_op =
        static_cast<std::uint16_t>((inner_fkt << 4) | (inner_op & 0x0f));
    out.push_back(static_cast<std::uint8_t>(fkt_op >> 8));
    out.push_back(static_cast<std::uint8_t>(fkt_op & 0xff));
    out.push_back(static_cast<std::uint8_t>(inner_len >> 8));
    out.push_back(static_cast<std::uint8_t>(inner_len & 0xff));
    out.insert(out.end(), inner_payload.begin(), inner_payload.end());
    return out;
  };

  auto send_raw = [&](std::uint16_t fkt, std::uint32_t op,
                      const std::vector<std::uint8_t>& payload,
                      const char* label) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = entryevo::kMostControlChannel;
    const int rc = transport.send(m);
    std::printf("  [TX] %-26s fkt=0x%03x op=0x%x len=%u rc=%d\n",
                label, fkt, op, static_cast<unsigned>(payload.size()), rc);
    const std::uint64_t end = monotonic_ms() + 600;
    int got = 0;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock) {
          // Print EVERY 0x82 message (including op=1 Packetizer reply!)
          if (rx.function == fkt && rx.operation == op && rx.data == payload) {
            continue;  // skip exact echo of our own TX
          }
          std::printf("    [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          ++got;
        }
      }
    }
    if (got == 0) std::printf("    [NO REPLY]\n");
  };

  std::printf("\n--- Testing 0x300 op=0 & op=1 Packetizer on 82/00 @ 0x%04x ---\n", host_hud);
  send_raw(0x300, 1, {}, "0x300 op=1 (Get)");
  send_raw(0x300, 0, wrap_pkt(0x201, 6, build_get_instance_payload("TopFrame")),
           "Pkt(0x201 Get TopFrame)");
  send_raw(0x300, 0, wrap_pkt(0x0c04, 6, {0x00, 0x05}),
           "Pkt(0xC04 h=5)");
  send_raw(0x300, 0, wrap_pkt(0x210, 6, entryevo::f54_text_call(2, "MINI OK").data),
           "Pkt(0x210 Text h=2)");
  send_raw(0x300, 0, wrap_pkt(0x204, 6, {0x00, 0x01, 0x01}),
           "Pkt(0x204 Show h=1)");
  send_raw(0x300, 1, wrap_pkt(0x201, 6, build_get_instance_payload("TopFrame")),
           "0x300 op=1 Pkt(TopFrame)");

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_pack_test() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int rf1 = transport.shadow(0xf1, 0x06, true);
  std::printf("Shadow 0xF1/0x06 (Packetizer Status) rc=%d\n", rf1);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }
  std::printf("HUD 82/00 @ 0x%04x — testing Packetizer (channel=2 + vmostMostPacketizerFlush)\n",
              host_hud);

  auto dump_rx = [&](int wait_ms) {
    const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(wait_ms);
    int got = 0;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock || rx.fblock == 0xf1) {
          std::printf("  [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          if (rx.fblock == entryevo::kHudFblock && rx.function == 0x300 &&
              rx.data.size() >= 6) {
            const std::uint16_t total = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(rx.data[0]) << 8) | rx.data[1]);
            if (total + 2 == rx.data.size()) {
              std::size_t off = 2;
              while (off + 4 <= rx.data.size()) {
                const std::uint16_t fkt_op = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(rx.data[off]) << 8) | rx.data[off + 1]);
                const std::uint16_t ilen = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(rx.data[off + 2]) << 8) | rx.data[off + 3]);
                off += 4;
                if (off + ilen > rx.data.size()) break;
                std::printf("    -> inner fkt=0x%03x op=0x%x len=%u data=",
                            (fkt_op >> 4) & 0xfff, fkt_op & 0xf, ilen);
                std::vector<std::uint8_t> sub(
                    rx.data.begin() + static_cast<std::ptrdiff_t>(off),
                    rx.data.begin() + static_cast<std::ptrdiff_t>(off + ilen));
                print_hex(sub);
                std::printf("\n");
                off += ilen;
              }
            }
          }
          ++got;
        }
      }
    }
    if (got == 0) std::printf("  [NO REPLY within %dms]\n", wait_ms);
  };

  auto send_pack_item = [&](std::uint16_t fkt, std::uint32_t op,
                            const std::vector<std::uint8_t>& payload,
                            const char* label) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = 2;
    const int rc = transport.send(m);
    std::printf("  [TX ch=2] %-22s fkt=0x%03x op=0x%x len=%u rc=%d\n",
                label, fkt, op, static_cast<unsigned>(payload.size()), rc);
  };

  std::printf("\n--- 1. Single 0x201 TopFrame on ch=2 + Flush (NO empty 0x300) ---\n");
  send_pack_item(0x201, 6, build_get_instance_payload("TopFrame"), "TopFrame");
  int frc = transport.flush_packetizer(
      host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
  std::printf("  [FLUSH] rc=%d\n", frc);
  dump_rx(1500);

  std::printf("\n--- 2. Packed 0x300 op=0 payload on ch=2 + Flush ---\n");
  // Wrap 0x201 TopFrame inside 0x300 op=0 AND send on ch=2 + flush
  std::vector<std::uint8_t> inner = build_get_instance_payload("TopFrame");
  const std::uint16_t ilen = static_cast<std::uint16_t>(inner.size());
  const std::uint16_t tlen = static_cast<std::uint16_t>(4 + ilen);
  std::vector<std::uint8_t> pkt = {
      static_cast<std::uint8_t>(tlen >> 8), static_cast<std::uint8_t>(tlen & 0xff),
      0x20, 0x16,  // (0x201 << 4) | 0x6
      static_cast<std::uint8_t>(ilen >> 8), static_cast<std::uint8_t>(ilen & 0xff),
  };
  pkt.insert(pkt.end(), inner.begin(), inner.end());
  send_pack_item(0x300, 0, pkt, "0x300(0x201 TopFrame)");
  frc = transport.flush_packetizer(
      host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
  std::printf("  [FLUSH] rc=%d\n", frc);
  dump_rx(1500);

  transport.shadow(0xf1, 0x06, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_pack_draw(int hold_seconds) {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.shadow(0xf1, 0x06, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto send_batch = [&](const std::vector<entryevo::F54MostCall>& calls,
                        const char* tag) {
    std::printf("Sending %u calls (%s) on ch=2 -> 82/00 @ 0x%04x...\n",
                static_cast<unsigned>(calls.size()), tag, host_hud);
    for (const entryevo::F54MostCall& c : calls) {
      entryevo::VmostMessage m;
      m.address = host_hud;
      m.fblock = entryevo::kHudFblock;
      m.instance = entryevo::kHudInstanceHud;
      m.function = c.function;
      m.operation = c.operation;
      m.data = c.data;
      m.channel = 2;
      const int rc = transport.send(m);
      if (rc != 0) {
        std::printf("  [TX-ERR] fkt=0x%03x op=0x%x rc=%d\n", c.function, c.operation, rc);
      }
    }
    const int frc = transport.flush_packetizer(
        host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
    std::printf("  [FLUSH] vmostMostPacketizerFlush rc=%d\n", frc);
  };

  auto pump_print = [&](int ms) {
    const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(ms);
    while (monotonic_ms() < end) {
      (void)transport.pump(40);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock || rx.fblock == 0xf1) {
          std::printf("  [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
        }
      }
    }
  };

  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.terminal = entryevo::kHudFblock;
  frame.instance = entryevo::kHudInstanceHud;
  frame.handles = entryevo::f54_default_handles();
  frame.picture_box = entryevo::f54_default_picture_box();
  frame.guidance.state = entryevo::RouteState::kActive;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;
  frame.guidance.distance_m = 200;
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "MINI F54 OK";
  frame.guidance.lanes = "0/1000/0;1/90/0,90;2/90/90";

  std::uint16_t next_buf = 0;
  const std::vector<entryevo::F54MostCall> draw_calls =
      entryevo::f54_draw_frame_calls(frame, 0, &next_buf, 120, 72);
  send_batch(draw_calls, "DRAW right-turn + 3-lane");
  std::printf("Holding for %d seconds — CHECK HUD NOW!\n", hold_seconds);
  std::fflush(stdout);
  pump_print(hold_seconds * 1000);

  const std::vector<entryevo::F54MostCall> clear_calls =
      entryevo::f54_clear_frame_calls(frame.handles, next_buf);
  send_batch(clear_calls, "CLEAR");
  pump_print(600);

  transport.shadow(0xf1, 0x06, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  std::printf("Done.\n");
  return 0;
}


// ---------------------------------------------------------------------------
// Round 14 measurements (custom HUD screens: can we do gear / mode / shift bar?)
//   registry          every FBlock in the MOST registry + Get HUDSelection
//   vehicle [secs]    listen to Vehicle FBlock 0x05 (RPM, gear, drive mode), rates
//   timing [n]        n small picture batches + n text batches, ms to the HUD's answer
//   palette [secs]    colour indices 0..15, four squares per page
// Only the proven calls (SetText, polygons, swap, show) on the proven handles 1..6.
// ---------------------------------------------------------------------------

// A dropped SSH link or Ctrl-C must not leave our drawing on the windscreen:
// the loops stop and Hud::close() clears.
volatile std::sig_atomic_t g_stop = 0;
void on_stop(int) { g_stop = 1; }
void catch_stop() {
  std::signal(SIGPIPE, SIG_IGN);
  std::signal(SIGHUP, on_stop);
  std::signal(SIGINT, on_stop);
  std::signal(SIGTERM, on_stop);
}

struct Entry {
  std::uint16_t addr;
  std::uint8_t fblock;
  std::uint8_t inst;
};

// The car's vmostd by default; the host test points these at a fake HUD.
const char* env_or(const char* name, const char* fallback) {
  const char* const v = std::getenv(name);
  return v != nullptr ? v : fallback;
}
struct ProbeTransport : entryevo::EntryEvoVmostTransport {
  ProbeTransport()
      : entryevo::EntryEvoVmostTransport(
            env_or("ENTRYEVO_VMOST_SOCK", "/var/run/vmost_sockstream"),
            env_or("ENTRYEVO_VMOST_LIB", "libvmostclient.so.1")) {}
};

bool open_with_registry(entryevo::EntryEvoVmostTransport* t,
                        std::vector<Entry>* entries) {
  if (!t->open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n", t->error().c_str());
    return false;
  }
  (void)t->shadow(entryevo::kRegistryFblock, 0, true);
  (void)t->send(entryevo::f54_registry_request());
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && entries->empty()) {
    (void)t->pump(50);
    entryevo::VmostMessage msg;
    while (t->next(&msg)) {
      if (msg.fblock != entryevo::kRegistryFblock ||
          msg.function != entryevo::kRegistryFkt ||
          msg.operation != entryevo::kMostOpStatus) continue;
      const std::size_t start = (msg.data.size() % 4 == 2) ? 2 : 0;
      for (std::size_t i = start; i + 4 <= msg.data.size(); i += 4) {
        entries->push_back(Entry{
            static_cast<std::uint16_t>((msg.data[i] << 8) | msg.data[i + 1]),
            msg.data[i + 2], msg.data[i + 3]});
      }
    }
  }
  (void)t->shadow(entryevo::kRegistryFblock, 0, false);
  if (entries->empty()) std::printf("No registry answer.\n");
  return !entries->empty();
}

const Entry* find_entry(const std::vector<Entry>& entries, std::uint8_t fblock,
                        std::uint8_t inst, bool any_inst) {
  for (const Entry& e : entries) {
    if (e.fblock == fblock && (any_inst || e.inst == inst)) return &e;
  }
  return nullptr;
}

void print_rx(const entryevo::VmostMessage& rx, std::uint64_t t0) {
  std::printf("  +%5llu ms %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
              static_cast<unsigned long long>(monotonic_ms() - t0), rx.fblock,
              rx.instance, rx.function, rx.operation,
              static_cast<unsigned>(rx.data.size()));
  print_hex(rx.data);
  std::printf("\n");
}

int run_registry(bool hud_gets) {
  ProbeTransport t;
  std::vector<Entry> entries;
  if (!open_with_registry(&t, &entries)) { t.close(); return 1; }
  std::printf("MOST registry, %u entries:\n", static_cast<unsigned>(entries.size()));
  for (const Entry& e : entries) {
    const char* note = e.fblock == 0x82 ? "  HUDTerminal"
                     : e.fblock == 0x05 ? "  Vehicle (RPM, gear, mode?)"
                     : e.fblock == 0xe0 ? "  KombiInterface"
                     : e.fblock == 0xe1 ? "  HUDInterface" : "";
    std::printf("  Addr=0x%04x FBlock=0x%02x Inst=0x%02x%s\n", e.addr, e.fblock,
                e.inst, note);
  }
  // Function lists (Get 0x000) of the blocks we care about, and the HUD's own
  // selection / adjust values. Get only: nothing is changed.
  const std::uint8_t blocks[] = {0x82, 0x05, 0xe0, 0xe1};
  for (std::uint8_t fb : blocks) {
    const Entry* e = find_entry(entries, fb, 0, true);
    if (e == nullptr) continue;
    (void)t.shadow(e->fblock, e->inst, true);
    std::vector<std::uint16_t> fkts = {0x000};
    if (fb == 0x82 && hud_gets) { fkts.push_back(0xc01); fkts.push_back(0xc02); }
    for (std::uint16_t fkt : fkts) {
      entryevo::VmostMessage m;
      m.address = e->addr; m.fblock = e->fblock; m.instance = e->inst;
      m.function = fkt; m.operation = entryevo::kMostOpGet;
      m.channel = entryevo::kMostControlChannel;
      std::printf("Get %02x/%02x fkt=0x%03x rc=%d\n", e->fblock, e->inst, fkt, t.send(m));
      const std::uint64_t t0 = monotonic_ms();
      bool got = false;
      while (monotonic_ms() < t0 + 500 && !got) {
        (void)t.pump(30);
        entryevo::VmostMessage rx;
        while (t.next(&rx)) {
          if (rx.fblock == e->fblock && rx.function == fkt && rx.operation > 8) {
            print_rx(rx, t0);
            got = true;
          }
        }
      }
      if (!got) std::printf("  no answer\n");
    }
    (void)t.shadow(e->fblock, e->inst, false);
  }
  t.close();
  return 0;
}

// Vehicle FBlock 0x05, function IDs recovered from libhmil6services.so.
struct VehicleFkt { std::uint16_t fkt; const char* name; };
const VehicleFkt kVehicleFkts[] = {
    {0xcd0, "EngineSpeed2"}, {0x228, "GearBox"}, {0xcc2, "GearIndicator"},
    {0xcf0, "FESVehicleDynamicSwitchHMI"}, {0xc7c, "VehicleDynamicSwitchHMI"},
    {0xc73, "VehicleDynamic"},
    {0x621, "CarSpeed2"}, {0xcd3, "AngleAcceleratorPedal2"},
};

int run_vehicle(int seconds) {
  ProbeTransport t;
  std::vector<Entry> entries;
  if (!open_with_registry(&t, &entries)) { t.close(); return 1; }
  const Entry* v = find_entry(entries, 0x05, 0, true);
  if (v == nullptr) {
    std::printf("No Vehicle FBlock 0x05 in the registry: RPM/gear/mode must come from CDS.\n");
    t.close();
    return 2;
  }
  std::printf("Vehicle 05/%02x @ 0x%04x. Listening %d s: REV THE ENGINE, change gear and drive mode.\n",
              v->inst, v->addr, seconds);
  std::fflush(stdout);
  (void)t.shadow(v->fblock, v->inst, true);

  // Rates count Status messages only (not our own Get echoes or errors). A value
  // line is printed when the data changes, at most 150 per function.
  struct Stat {
    std::uint16_t fkt; unsigned status, error, other, lines;
    std::uint64_t first, last; std::vector<std::uint8_t> value; bool notified;
  };
  std::vector<Stat> stats;
  const std::uint64_t t0 = monotonic_ms();
  const std::uint64_t half = t0 + static_cast<std::uint64_t>(seconds) * 500;
  const std::uint64_t end = t0 + static_cast<std::uint64_t>(seconds) * 1000;
  std::uint64_t next_get = half;
  unsigned gets = 0;
  while (monotonic_ms() < end && !g_stop) {
    (void)t.pump(20);
    const std::uint64_t now = monotonic_ms();
    entryevo::VmostMessage rx;
    while (t.next(&rx)) {
      if (rx.fblock != v->fblock) continue;
      Stat* s = nullptr;
      for (Stat& x : stats) if (x.fkt == rx.function) s = &x;
      if (s == nullptr) {
        stats.push_back(Stat{rx.function, 0, 0, 0, 0, 0, 0, {}, false});
        s = &stats.back();
      }
      if (rx.operation == entryevo::kMostOpError || rx.operation == entryevo::kMostOpErrorAck) {
        if (s->error++ == 0) print_rx(rx, t0);
        continue;
      }
      if (rx.operation != entryevo::kMostOpStatus) { ++s->other; continue; }
      if (s->status++ == 0) s->first = now;
      s->last = now;
      if (now < half) s->notified = true;
      bool wanted = false;
      for (const VehicleFkt& k : kVehicleFkts) if (k.fkt == rx.function) wanted = true;
      const bool changed = rx.data != s->value;
      s->value = rx.data;
      if ((wanted && changed && s->lines < 150) || s->lines < 3) { print_rx(rx, t0); ++s->lines; }
    }
    // Wanted functions nobody has on notification: from half-time on, ask five
    // times a second (Get = read) so the values are seen changing.
    if (now >= next_get) {
      next_get = now + 200;
      for (const VehicleFkt& k : kVehicleFkts) {
        bool skip = false;
        for (const Stat& x : stats) if (x.fkt == k.fkt && (x.notified || x.error > 0)) skip = true;
        if (skip) continue;
        entryevo::VmostMessage m;
        m.address = v->addr; m.fblock = v->fblock; m.instance = v->inst;
        m.function = k.fkt; m.operation = entryevo::kMostOpGet;
        m.channel = entryevo::kMostControlChannel;
        const int rc = t.send(m);
        if (gets++ < 7) std::printf("  +%5llu ms not notified, polling with Get 0x%03x %s rc=%d\n",
                                    static_cast<unsigned long long>(now - t0), k.fkt, k.name, rc);
      }
    }
  }
  std::printf("Summary (notified = sent by the car unasked; polled = answers to our 5/s Get):\n");
  for (const Stat& s : stats) {
    const char* name = "";
    for (const VehicleFkt& k : kVehicleFkts) if (k.fkt == s.fkt) name = k.name;
    const double span = (s.last - s.first) / 1000.0;
    std::printf("  0x%03x %-28s %s status=%u rate=%.1f/s error=%u other=%u\n", s.fkt, name,
                s.notified ? "notified" : "polled  ", s.status,
                span > 0 ? (s.status - 1) / span : 0.0, s.error, s.other);
  }
  if (stats.empty()) std::printf("  nothing received from 0x05\n");
  (void)t.shadow(v->fblock, v->inst, false);
  t.close();
  return 0;
}

// HUD 82/00 session on the Packetizer channel, as the forwarder draws.
struct Hud {
  ProbeTransport t;
  std::uint16_t host = 0;
  entryevo::F54HandleMap h = entryevo::f54_default_handles();
  std::uint16_t visible = 0;  // picture buffer on show

  bool open() {
    std::vector<Entry> entries;
    if (!open_with_registry(&t, &entries)) { t.close(); return false; }
    const Entry* e = find_entry(entries, entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
    if (e == nullptr) { std::printf("No HUD 82/00 found.\n"); t.close(); return false; }
    host = e->addr;
    (void)t.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
    (void)t.shadow(0xf1, 0x06, true);
    return true;
  }

  // Times from the flush, -1 = not seen: tx = Packetizer says delivered (F1/06
  // 0x001), rxc = Packetizer RxComplete (F1/06 0x005), first = first HUD answer,
  // ack = ResultAck for the LAST call (function and handle), done = ack, else rxc.
  struct Result {
    int tx_ms = -1, rxc_ms = -1, first_ms = -1, ack_ms = -1;
    unsigned answers = 0, bytes = 0;
    bool refused = false;
    int done_ms() const { return ack_ms >= 0 ? ack_ms : rxc_ms; }
  };

  // Sends one batch and waits for the answer to its last call, 150 ms past
  // RxComplete, or wait_ms. whole: always wait wait_ms (the clear).
  Result batch(const std::vector<entryevo::F54MostCall>& calls, int wait_ms,
               bool verbose, bool whole = false) {
    Result r;
    if (calls.empty()) return r;
    entryevo::VmostMessage rx;
    (void)t.pump(0);
    while (t.next(&rx)) {}  // late answers to an earlier batch are not ours
    for (const entryevo::F54MostCall& c : calls) {
      entryevo::VmostMessage m;
      m.address = host; m.fblock = entryevo::kHudFblock;
      m.instance = entryevo::kHudInstanceHud;
      m.function = c.function; m.operation = c.operation; m.data = c.data;
      m.channel = entryevo::kMostPacketizerChannel;
      r.bytes += static_cast<unsigned>(c.data.size());
      if (t.send(m) != 0) { r.refused = true; return r; }
    }
    const std::uint64_t t0 = monotonic_ms();
    if (t.flush_packetizer(host, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0) != 0) {
      r.refused = true;
      return r;
    }
    const entryevo::F54MostCall& last = calls.back();
    for (;;) {
      const int now = static_cast<int>(monotonic_ms() - t0);
      if (now >= wait_ms || g_stop) break;
      if (!whole && (r.refused || r.ack_ms >= 0 || (r.rxc_ms >= 0 && now > r.rxc_ms + 150))) break;
      (void)t.pump(5);
      while (t.next(&rx)) {
        if (rx.fblock != entryevo::kHudFblock && rx.fblock != 0xf1) continue;
        const int ms = static_cast<int>(monotonic_ms() - t0);
        if (verbose) print_rx(rx, t0);
        if (rx.fblock == 0xf1) {
          if (rx.function == 0x001 && !rx.data.empty() && rx.data[0] == 1 && r.tx_ms < 0) r.tx_ms = ms;
          if (rx.function == 0x005 && r.rxc_ms < 0) r.rxc_ms = ms;
          continue;
        }
        if (rx.operation <= 8) continue;  // the shadow's copy of our own calls
        ++r.answers;
        if (r.first_ms < 0) r.first_ms = ms;
        if (rx.operation == entryevo::kMostOpErrorAck || rx.operation == entryevo::kMostOpError) {
          if (!verbose) print_rx(rx, t0);
          r.refused = true;
        } else if (rx.function == last.function && rx.operation == entryevo::kMostOpResultAck &&
                   rx.data.size() >= 2 && last.data.size() >= 2 &&
                   rx.data[0] == last.data[0] && rx.data[1] == last.data[1]) {
          r.ack_ms = ms;
        }
      }
    }
    return r;
  }

  // One picture into the hidden buffer, then swap. rects: x0,y0,x1,y1,colour.
  struct Rect { std::uint16_t x0, y0, x1, y1; std::uint8_t colour; };
  std::vector<entryevo::F54MostCall> picture(const std::vector<Rect>& rects) {
    const std::uint16_t target = (visible == h.picture_a) ? h.picture_b : h.picture_a;
    std::vector<entryevo::F54MostCall> c;
    c.push_back(entryevo::f54_empty_call(target));
    c.push_back(entryevo::f54_line_call(target, 0));
    int colour = -1;
    for (const Rect& r : rects) {
      if (r.colour != colour) { c.push_back(entryevo::f54_fill_call(target, r.colour)); colour = r.colour; }
      std::vector<entryevo::F54Point> p(4);
      p[0].x = r.x0; p[0].y = r.y0; p[1].x = r.x1; p[1].y = r.y0;
      p[2].x = r.x1; p[2].y = r.y1; p[3].x = r.x0; p[3].y = r.y1;
      c.push_back(entryevo::f54_polygon_call(target, p));
    }
    if (visible != 0) {
      c.push_back(entryevo::f54_swap_call(visible, target));
    } else {
      c.push_back(entryevo::f54_show_call(target, true));
    }
    c.push_back(entryevo::f54_show_call(h.frame, true));  // as f54_draw_frame_calls ends
    visible = target;
    return c;
  }

  std::vector<entryevo::F54MostCall> text(std::uint16_t handle, const std::string& s) {
    std::vector<entryevo::F54MostCall> c;
    c.push_back(entryevo::f54_show_call(handle, true));
    c.push_back(entryevo::f54_text_call(handle, s));
    return c;
  }

  void close() {
    std::printf("Clearing the HUD...\n");
    const Result r = batch(entryevo::f54_clear_frame_calls(h, visible), 600, false, true);
    std::printf("  clear: %u answers%s\n", r.answers, r.refused ? ", REFUSED" : "");
    (void)t.shadow(0xf1, 0x06, false);
    (void)t.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
    t.close();
  }
};

// A 10-segment bar, `lit` segments on: the shape a shift light would have.
std::vector<Hud::Rect> bar_rects(int lit) {
  std::vector<Hud::Rect> r;
  for (int i = 0; i < lit && i < 10; ++i) {
    const std::uint16_t x = static_cast<std::uint16_t>(8 + i * 11);
    r.push_back(Hud::Rect{x, 28, static_cast<std::uint16_t>(x + 8), 52,
                          i < 7 ? entryevo::kHudColorAccent : entryevo::kHudColorMain});
  }
  return r;
}

void print_stats(const char* what, std::vector<int> ack, unsigned sent, std::uint64_t span_ms) {
  std::sort(ack.begin(), ack.end());
  if (ack.empty()) {
    std::printf("%s: %u sent, NO batch answered\n", what, sent);
    return;
  }
  std::printf("%s: %u sent, %u answered, done ms min/median/max = %d/%d/%d, %.1f batches/s overall\n",
              what, sent, static_cast<unsigned>(ack.size()), ack.front(),
              ack[ack.size() / 2], ack.back(),
              span_ms > 0 ? sent * 1000.0 / span_ms : 0.0);
}

void print_batch(const char* what, int i, unsigned calls, const Hud::Result& r) {
  std::printf("  %s #%02d calls=%2u bytes=%3u tx=%4d rxc=%4d first=%4d ack=%4d ms answers=%u\n",
              what, i, calls, r.bytes, r.tx_ms, r.rxc_ms, r.first_ms, r.ack_ms, r.answers);
}

// One pass of n batches made by make(i). Gives up after 5 unanswered in a row,
// so a HUD that answers differently costs seconds, not minutes.
int timing_pass(Hud* hud, const char* what, int n, int gap_ms,
                std::vector<entryevo::F54MostCall> (*make)(Hud*, int)) {
  std::vector<int> done;
  const std::uint64_t start = monotonic_ms();
  unsigned sent = 0;
  int silent = 0;
  for (int i = 0; i < n && !g_stop; ++i) {
    const std::vector<entryevo::F54MostCall> calls = make(hud, i);
    const Hud::Result r = hud->batch(calls, 1500, i < 2);
    ++sent;
    print_batch(what, i, static_cast<unsigned>(calls.size()), r);
    if (r.refused) { std::printf("  REFUSED: stopping\n"); return 3; }
    if (r.done_ms() >= 0) { done.push_back(r.done_ms()); silent = 0; }
    else if (++silent >= 5) { std::printf("  5 batches in a row unanswered: pass ended\n"); break; }
    if (gap_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(gap_ms));
  }
  print_stats(what, done, sent, monotonic_ms() - start);
  return 0;
}

std::vector<entryevo::F54MostCall> make_bar(Hud* hud, int i) {
  return hud->picture(bar_rects(1 + (i % 18 < 10 ? i % 18 : 18 - i % 18)));  // 1..10..2
}

std::vector<entryevo::F54MostCall> make_digit(Hud* hud, int i) {
  std::vector<entryevo::F54MostCall> calls;
  if (i == 0) calls.push_back(entryevo::f54_show_call(hud->h.distance, true));
  calls.push_back(entryevo::f54_text_call(hud->h.distance, std::string(1, static_cast<char>('1' + i % 8))));
  return calls;
}

int run_timing(int n) {
  Hud hud;
  if (!hud.open()) return 1;
  std::printf("HUD 82/00 @ 0x%04x. WATCH/FILM THE WINDSCREEN: a bar sweeps twice, then digits count.\n", hud.host);
  (void)hud.batch(hud.text(hud.h.street, "RPM TEST"), 1500, true);
  // 100 ms gap = the forwarder's pace; no gap = as fast as the HUD answers.
  int rc = timing_pass(&hud, "PICTURE 100 ms gap", n, 100, make_bar);
  if (rc == 0) rc = timing_pass(&hud, "PICTURE no gap", n, 0, make_bar);
  if (rc == 0) rc = timing_pass(&hud, "TEXT (gear digit) no gap", n, 0, make_digit);
  hud.close();
  return rc;
}

int run_clear() {
  Hud hud;
  if (!hud.open()) return 1;
  hud.close();
  return 0;
}

int run_palette(int seconds) {
  Hud hud;
  if (!hud.open()) return 1;
  std::printf("HUD 82/00 @ 0x%04x. FILM THE WINDSCREEN: 4 pages, 4 colour squares each, %d s per page.\n",
              hud.host, seconds);
  int rc = 0;
  for (int page = 0; page < 4 && rc == 0 && !g_stop; ++page) {
    char label[32];
    std::snprintf(label, sizeof label, "COL %d %d %d %d", page * 4, page * 4 + 1, page * 4 + 2, page * 4 + 3);
    std::vector<Hud::Rect> rects;
    for (int j = 0; j < 4; ++j) {
      const std::uint16_t x = static_cast<std::uint16_t>(6 + j * 30);
      rects.push_back(Hud::Rect{x, 22, static_cast<std::uint16_t>(x + 24), 56,
                                static_cast<std::uint8_t>(page * 4 + j)});
    }
    std::vector<entryevo::F54MostCall> calls = hud.text(hud.h.street, label);
    const std::vector<entryevo::F54MostCall> pic = hud.picture(rects);
    calls.insert(calls.end(), pic.begin(), pic.end());
    const Hud::Result r = hud.batch(calls, 1500, false);
    std::printf("  page %d \"%s\" left to right: calls=%u answers=%u done=%d ms%s\n", page, label,
                static_cast<unsigned>(calls.size()), r.answers, r.done_ms(), r.refused ? " REFUSED" : "");
    std::fflush(stdout);
    if (r.refused) rc = 3;
    for (int i = 0; i < seconds * 10 && !g_stop; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  hud.close();
  return rc;
}

// Colours 16..255: 15 pages of 16 squares (two rows of eight, numbers run left
// to right, top row first). Only 0..15 are known to exist; this looks for more.
int run_palette_wide(int seconds) {
  Hud hud;
  if (!hud.open()) return 1;
  std::printf("HUD 82/00 @ 0x%04x. FILM THE WINDSCREEN: 15 pages, 16 squares each, %d s per page.\n",
              hud.host, seconds);
  int refused = 0;  // an unknown number may be refused: go on, give up after 3 pages
  for (int first = 16; first < 256 && refused < 3 && !g_stop; first += 16) {
    char label[32];
    std::snprintf(label, sizeof label, "COL %d-%d", first, first + 15);
    std::vector<Hud::Rect> rects;
    for (int j = 0; j < 16; ++j) {
      const std::uint16_t x = static_cast<std::uint16_t>(4 + (j % 8) * 15);
      const std::uint16_t y = static_cast<std::uint16_t>(j < 8 ? 12 : 42);
      rects.push_back(Hud::Rect{x, y, static_cast<std::uint16_t>(x + 12),
                                static_cast<std::uint16_t>(y + 24),
                                static_cast<std::uint8_t>(first + j)});
    }
    std::vector<entryevo::F54MostCall> calls = hud.text(hud.h.street, label);
    const std::vector<entryevo::F54MostCall> pic = hud.picture(rects);
    calls.insert(calls.end(), pic.begin(), pic.end());
    const Hud::Result r = hud.batch(calls, 1500, false);
    std::printf("  \"%s\": calls=%u answers=%u done=%d ms%s\n", label,
                static_cast<unsigned>(calls.size()), r.answers, r.done_ms(), r.refused ? " REFUSED" : "");
    std::fflush(stdout);
    if (r.refused) ++refused;
    for (int i = 0; i < seconds * 10 && !g_stop; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  hud.close();
  return refused > 0 ? 3 : 0;
}

// Which drawing surfaces does this cluster have besides the six of the navigation
// panel (frame 1, texts 2-4, pictures 5/6)? Asks ImageGetSize for handles 1..40
// (a read), then, with draw, puts a framed test card on every picture surface
// that answered, one after the other: each card shows its handle number.
int run_surfaces(bool draw, int seconds) {
  Hud hud;
  if (!hud.open()) return 1;
  std::printf("HUD 82/00 @ 0x%04x. ImageGetSize for handles 1..40:\n", hud.host);
  struct Found { std::uint16_t handle, w, h; };
  std::vector<Found> found;
  for (std::uint16_t handle = 1; handle <= 40 && !g_stop; ++handle) {
    entryevo::VmostMessage rx;
    (void)hud.t.pump(0);
    while (hud.t.next(&rx)) {}
    const entryevo::F54MostCall call = entryevo::f54_image_get_size_call(handle, false);
    entryevo::VmostMessage m;
    m.address = hud.host; m.fblock = entryevo::kHudFblock; m.instance = entryevo::kHudInstanceHud;
    m.function = call.function; m.operation = call.operation; m.data = call.data;
    m.channel = entryevo::kMostPacketizerChannel;
    if (hud.t.send(m) != 0 ||
        hud.t.flush_packetizer(hud.host, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0) != 0) {
      std::printf("  handle %2u: send failed\n", handle);
      continue;
    }
    const std::uint64_t t0 = monotonic_ms();
    bool answered = false;
    while (!answered && monotonic_ms() - t0 < 700 && !g_stop) {
      (void)hud.t.pump(5);
      while (hud.t.next(&rx)) {
        if (rx.fblock != entryevo::kHudFblock || rx.function != entryevo::kHudImageGetSize ||
            rx.operation <= 8) continue;
        answered = true;
        std::printf("  handle %2u: op=%u data=", handle, static_cast<unsigned>(rx.operation));
        for (std::uint8_t b : rx.data) std::printf("%02x ", b);
        entryevo::F54ImageSize sz;
        if ((rx.operation == entryevo::kMostOpResultAck || rx.operation == entryevo::kMostOpStatus) &&
            entryevo::f54_parse_image_size(rx.data.data(), rx.data.size(), &sz) &&
            sz.width >= 10 && sz.height >= 10 && sz.width <= 2000 && sz.height <= 2000) {
          std::printf(" => %u x %u", sz.width, sz.height);
          found.push_back(Found{handle, sz.width, sz.height});
        }
        std::printf("\n");
      }
    }
    if (!answered) std::printf("  handle %2u: no answer\n", handle);
    std::fflush(stdout);
  }
  std::printf("Picture surfaces: %u\n", static_cast<unsigned>(found.size()));
  if (draw && !g_stop) {
    std::printf("WATCH THE WHOLE WINDSCREEN: one test card per surface, %d s each.\n", seconds);
    unsigned k = 0;
    for (const Found& f : found) {
      if (g_stop) break;
      ++k;
      std::vector<entryevo::F54MostCall> c;
      // a surface of an unknown group may need its frame shown: the 4 handles below it
      for (int below = 4; below >= 1; --below) {
        if (f.handle > 6 && f.handle - below > 6) {
          c.push_back(entryevo::f54_show_call(static_cast<std::uint16_t>(f.handle - below), true));
        }
      }
      c.push_back(entryevo::f54_empty_call(f.handle));
      c.push_back(entryevo::f54_line_call(f.handle, 0));
      c.push_back(entryevo::f54_fill_call(f.handle, entryevo::kHudColorMain));
      auto rect = [&](int x0, int y0, int x1, int y1) {
        std::vector<entryevo::F54Point> p(4);
        p[0].x = static_cast<std::uint16_t>(x0); p[0].y = static_cast<std::uint16_t>(y0);
        p[1].x = static_cast<std::uint16_t>(x1); p[1].y = static_cast<std::uint16_t>(y0);
        p[2].x = static_cast<std::uint16_t>(x1); p[2].y = static_cast<std::uint16_t>(y1);
        p[3].x = static_cast<std::uint16_t>(x0); p[3].y = static_cast<std::uint16_t>(y1);
        c.push_back(entryevo::f54_polygon_call(f.handle, p));
      };
      const int w = f.w, h = f.h, b = h / 16 > 2 ? h / 16 : 2;
      rect(0, 0, w, b); rect(0, h - b, w, h); rect(0, 0, b, h); rect(w - b, 0, w, h);  // the frame
      // the handle's number in seven-segment digits, centred
      static const unsigned char segs[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
      const int dh = h - 4 * b, dw = dh / 2 > 4 ? dh / 2 : 4, st = dh / 6 > 2 ? dh / 6 : 2;
      const int digits = f.handle >= 10 ? 2 : 1;
      int x = (w - digits * dw - (digits - 1) * st * 2) / 2;
      const int y0 = 2 * b, y1 = y0 + dh, ym = (y0 + y1) / 2;
      for (int d = digits - 1; d >= 0; --d) {
        const unsigned sg = segs[d == 1 ? f.handle / 10 : f.handle % 10];
        const int x1 = x + dw;
        if (sg & 0x01) rect(x, y0, x1, y0 + st);
        if (sg & 0x02) rect(x1 - st, y0, x1, ym);
        if (sg & 0x04) rect(x1 - st, ym, x1, y1);
        if (sg & 0x08) rect(x, y1 - st, x1, y1);
        if (sg & 0x10) rect(x, ym, x + st, y1);
        if (sg & 0x20) rect(x, y0, x + st, ym);
        if (sg & 0x40) rect(x, ym - st / 2, x1, ym - st / 2 + st);
        x = x1 + st * 2;
      }
      c.push_back(entryevo::f54_show_call(f.handle, true));
      if (f.handle <= 6) c.push_back(entryevo::f54_show_call(hud.h.frame, true));
      const Hud::Result r = hud.batch(c, 1500, false);
      std::printf("  card %u shows the number %u (%u x %u): answers=%u%s\n", k, f.handle, f.w, f.h,
                  r.answers, r.refused ? " REFUSED" : "");
      std::fflush(stdout);
      for (int i = 0; i < seconds * 10 && !g_stop; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      std::vector<entryevo::F54MostCall> off;
      off.push_back(entryevo::f54_show_call(f.handle, false));
      off.push_back(entryevo::f54_empty_call(f.handle));
      for (int below = 1; below <= 4; ++below) {
        if (f.handle > 6 && f.handle - below > 6) {
          off.push_back(entryevo::f54_show_call(static_cast<std::uint16_t>(f.handle - below), false));
        }
      }
      (void)hud.batch(off, 800, false, true);
    }
  }
  hud.close();
  return 0;
}

// A grid on the navigation picture (126 x 77): a 2 px line every 10 px, white,
// the lines at 50 and 100 (across) and 50 (down) amber, and amber lines on the
// last two columns and rows. Counting the lines on a photo gives the part of the
// picture the windscreen really shows.
int run_ruler(int seconds) {
  Hud hud;
  if (!hud.open()) return 1;
  std::vector<Hud::Rect> rects;
  for (int x = 0; x <= 120; x += 10) {
    if (x % 50 != 0 || x == 0) rects.push_back(Hud::Rect{static_cast<std::uint16_t>(x), 0, static_cast<std::uint16_t>(x + 2), 77, entryevo::kHudColorMain});
  }
  for (int y = 0; y <= 70; y += 10) {
    if (y % 50 != 0 || y == 0) rects.push_back(Hud::Rect{0, static_cast<std::uint16_t>(y), 126, static_cast<std::uint16_t>(y + 2), entryevo::kHudColorMain});
  }
  rects.push_back(Hud::Rect{50, 0, 52, 77, entryevo::kHudColorAccent});
  rects.push_back(Hud::Rect{100, 0, 102, 77, entryevo::kHudColorAccent});
  rects.push_back(Hud::Rect{0, 50, 126, 52, entryevo::kHudColorAccent});
  rects.push_back(Hud::Rect{124, 0, 126, 77, entryevo::kHudColorAccent});
  rects.push_back(Hud::Rect{0, 75, 126, 77, entryevo::kHudColorAccent});
  const std::vector<entryevo::F54MostCall> calls = hud.picture(rects);
  const Hud::Result r = hud.batch(calls, 1500, false);
  std::printf("Ruler grid on the HUD for %d s: calls=%u answers=%u%s. PHOTOGRAPH IT.\n", seconds,
              static_cast<unsigned>(calls.size()), r.answers, r.refused ? " REFUSED" : "");
  std::fflush(stdout);
  for (int i = 0; i < seconds * 10 && !g_stop; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  hud.close();
  return r.refused ? 3 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "scan") == 0) {
    return run_scan();
  }
  if (argc >= 2 && std::strcmp(argv[1], "create") == 0) {
    return run_probe_create();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pkt") == 0) {
    return run_packetizer_test();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pack") == 0) {
    return run_pack_test();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pack-draw") == 0) {
    int seconds = 10;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 60) seconds = parsed;
    }
    return run_pack_draw(seconds);
  }
  if (argc >= 2 && std::strcmp(argv[1], "sniff") == 0) {
    int seconds = 25;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 120) seconds = parsed;
    }
    return run_sniff(seconds);
  }
  if (argc >= 2 && std::strcmp(argv[1], "draw") == 0) {
    int seconds = 8;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 60) seconds = parsed;
    }
    return run_draw(seconds);
  }
  catch_stop();
  if (argc >= 2) {
    const int arg = argc >= 3 ? std::atoi(argv[2]) : 0;
    if (std::strcmp(argv[1], "registry") == 0) return run_registry(argc >= 3 && std::strcmp(argv[2], "hud") == 0);
    if (std::strcmp(argv[1], "clear") == 0) return run_clear();
    if (std::strcmp(argv[1], "ruler") == 0) return run_ruler(arg > 0 && arg <= 120 ? arg : 30);
    if (std::strcmp(argv[1], "surfaces") == 0) {
      const bool draw = argc >= 3 && std::strcmp(argv[2], "draw") == 0;
      const int secs = argc >= 4 ? std::atoi(argv[3]) : 0;
      return run_surfaces(draw, secs > 0 && secs <= 30 ? secs : 6);
    }
    if (std::strcmp(argv[1], "palette-wide") == 0) return run_palette_wide(arg > 0 && arg <= 30 ? arg : 4);
    if (std::strcmp(argv[1], "vehicle") == 0) return run_vehicle(arg > 0 && arg <= 120 ? arg : 30);
    if (std::strcmp(argv[1], "timing") == 0) return run_timing(arg > 0 && arg <= 200 ? arg : 40);
    if (std::strcmp(argv[1], "palette") == 0) return run_palette(arg > 0 && arg <= 30 ? arg : 6);
  }
  std::printf("Usage:\n");
  std::printf("  %s registry [hud] | vehicle [secs] | timing [n] | palette [secs] | clear   # round 14 measurements\n", argv[0]);
  std::printf("  %s scan              # Query MOST Registry, FktIDs, 0x0201 handles, 0xC04 sizes\n", argv[0]);
  std::printf("  %s create            # Test 0x200 CreateInstance + light up HUD directly\n", argv[0]);
  std::printf("  %s pkt               # List all 0x0101 FBlocks & test 0x300 op=0 Packetizer\n", argv[0]);
  std::printf("  %s pack              # Test apnl6 channel=2 + vmostMostPacketizerFlush\n", argv[0]);
  std::printf("  %s pack-draw [secs]  # Draw right-turn + 3-lane via ch=2 + Flush!\n", argv[0]);
  std::printf("  %s sniff [secs]      # Capture live OEM navigation 0x82 traffic\n", argv[0]);
  std::printf("  %s draw [secs]       # Draw test turn-right + 3-lane guidance, hold, clear\n", argv[0]);
  return 0;
}
