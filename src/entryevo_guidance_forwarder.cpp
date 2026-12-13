// Independent guidance forwarder from the EntryNav2 process architecture.
// CARPLAY sends loopback UDP; this process exclusively owns vmostclient.

#include "entryevo_guidance_udp.h"
#include "entryevo_vmost.h"
#include "f54_most_sink.h"
#include "rgd_guidance_adapter.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace {

volatile sig_atomic_t stop_requested = 0;
const std::uint64_t kGuidanceStaleMs = 25000;

void request_stop(int) { stop_requested = 1; }

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

void log_line(const std::string& line) {
  const int fd = open("/tmp/entryevo-guidance-forwarder.log",
                      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  if (fd < 0) return;
  struct stat st;  // keep /tmp (RAM) small on long drives
  if (fstat(fd, &st) == 0 && st.st_size > 256 * 1024) (void)ftruncate(fd, 0);
  char bounded[1200];
  const int count = snprintf(bounded, sizeof(bounded), "%s\n", line.c_str());
  if (count > 0) {
    const std::size_t size = static_cast<std::size_t>(count) < sizeof(bounded)
                                 ? static_cast<std::size_t>(count)
                                 : sizeof(bounded) - 1;
    (void)write(fd, bounded, size);
  }
  close(fd);
}

// entry-carplay (our own iAP2 host) sends the raw iAP2 guidance messages here:
// [u16 big-endian message id 0x5201/0x5202/0x5204][parameter payload].
const std::uint16_t kRawIap2Port = 42043;

int open_receiver(std::uint16_t port = entryevo::kEntryEvoGuidanceUdpPort) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

entryevo::SessionToken ready_session(entryevo::AcquisitionSession* session) {
  const entryevo::SessionToken token = session->begin_identify();
  session->mark_declaration_patched(token);
  session->mark_identify_accepted(token);
  session->mark_authentication_succeeded(token);
  return token;
}

}  // namespace

// --gear           with no route on the HUD, show the current gear (see F54MostController)
// --revs=MAX,WARN[,SHIFT]  and a rev band over it: full at MAX rpm, amber from WARN rpm,
//                  band and gear all amber from SHIFT rpm (the HUD has no red).
//                  CALIBRATION: this car's redline; e.g. --revs=6000,5000,5600. Needs --gear.
// --mode[=N:NAME,...]  and the drive mode as a text line. Vehicle 05/00 0xC73 gives a
//                  number (3 = COMFORT on this car, not shown); default names 4 SPORT,
//                  5 SPORT+, 7 ECO PRO are the ones nbtevo-hud-sport measured on an F80.
//                  CALIBRATION: the log has "drive mode value: n"; name a number with
//                  --mode=2:SPORT. Drawn letters: S P O R T E C + only.
// --visible=W,H    the gear screen is laid out in the top left W x H of the picture.
//                  CALIBRATION: what the windscreen shows of it (this car: 117 x 73 of
//                  126 x 77, read off the probe's ruler card).
// --turn[=L,R,B]   and amber arrows beside the gear while a turn indicator is on, from
//                  Vehicle 05/00 0xCCA. CALIBRATION: L, R, B = its values for left, right,
//                  both (default 1,2,3, a guess); the log has "indicator value: n".
int main(int argc, char** argv) {
  bool gear_screen = false;
  unsigned rev_max = 0, rev_warn = 0, rev_shift = 0;
  std::vector<std::string> modes;
  bool turn = false;
  unsigned visible_w = 0, visible_h = 0;
  int turn_l = 1, turn_r = 2, turn_b = 3;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--gear") == 0) gear_screen = true;
    else if (std::sscanf(argv[i], "--visible=%u,%u", &visible_w, &visible_h) == 2) {
      if (visible_w < 60 || visible_h < 40) visible_w = visible_h = 0;
    } else if (std::strncmp(argv[i], "--turn", 6) == 0) {
      turn = true;
      (void)std::sscanf(argv[i], "--turn=%d,%d,%d", &turn_l, &turn_r, &turn_b);
    } else if (std::strncmp(argv[i], "--mode", 6) == 0) {
      modes.assign(16, "");
      modes[4] = "SPORT"; modes[5] = "SPORT+"; modes[7] = "ECO PRO";
      const char* p = argv[i][6] == '=' ? argv[i] + 7 : "";
      while (*p != 0) {  // N:NAME,N:NAME
        char* end = nullptr;
        const unsigned long n = std::strtoul(p, &end, 10);
        if (end == p || *end != ':') break;
        const char* name = end + 1;
        const char* stop = std::strchr(name, ',');
        if (stop == nullptr) stop = name + std::strlen(name);
        if (n < 16) modes[n].assign(name, stop);
        p = *stop == ',' ? stop + 1 : stop;
      }
    } else if (std::sscanf(argv[i], "--revs=%u,%u,%u", &rev_max, &rev_warn, &rev_shift) < 2 ||
               rev_max < 2000 || rev_max > 12000 || rev_warn > rev_max) {
      rev_max = rev_warn = rev_shift = 0;  // unknown or implausible argument: no band
    }
  }
  struct sigaction action;
  std::memset(&action, 0, sizeof(action));
  action.sa_handler = request_stop;
  sigemptyset(&action.sa_mask);
  sigaction(SIGINT, &action, nullptr);
  sigaction(SIGTERM, &action, nullptr);
  signal(SIGHUP, SIG_IGN);

  const int receiver = open_receiver();
  const int raw_receiver = open_receiver(kRawIap2Port);
  if (receiver < 0 || raw_receiver < 0) {
    log_line("forwarder UDP bind failed errno=" + std::to_string(errno));
    return 1;
  }

  entryevo::F54MostSink sink(std::unique_ptr<entryevo::VmostTransport>(
      new entryevo::EntryEvoVmostTransport()), gear_screen, rev_max, rev_warn, rev_shift, modes, turn, turn_l, turn_r, turn_b);
  entryevo::AcquisitionSession session;
  const entryevo::SessionToken token = ready_session(&session);
  entryevo::F54GuidanceOutput output(sink);
  entryevo::RgdGuidanceAdapter adapter;
  const entryevo::SessionToken raw_token = ready_session(&adapter.session());

  // Registry and C04 discovery only. With no owned output this cannot erase OEM
  // content, and it prevents the layout/first-navigation-frame deadlock.
  entryevo::F54DisplayFrame probe;
  probe.kind = entryevo::F54FrameKind::kClear;
  if (!sink.emit(probe)) {
    log_line("forwarder could not start its MOST worker");
    close(receiver);
    return 1;
  }

  bool guidance_active = false;
  std::uint64_t last_guidance_at = 0;
  std::string last_reason;
  bool last_drawn = false;
  char last_gear = 0;
  int result = 0;
  log_line(!gear_screen ? std::string("forwarder ready; loopback UDP receiver active")
           : rev_max == 0 ? std::string("forwarder ready; loopback UDP receiver active; gear screen on")
           : "forwarder ready; loopback UDP receiver active; gear screen on, revs " +
                 std::to_string(rev_max) + "/" + std::to_string(rev_warn));
  sink.set_visible(visible_w, visible_h);
  if (!modes.empty()) log_line("drive mode line on");
  int last_mode = -1, last_indicator = -1;
  // The iDrive app "HUD" (hmiapp/) switches parts off by leaving a file here; no
  // file = on. Read once a second.
  const char* const kSwitchDir = "/var/local/data/EntryHud/";
  std::uint64_t switches_at = 0;
  bool arrows_on = true;
  std::string last_switches;

  while (!stop_requested) {
    pollfd inputs[2];
    inputs[0].fd = receiver;
    inputs[1].fd = raw_receiver;
    inputs[0].events = inputs[1].events = POLLIN;
    inputs[0].revents = inputs[1].revents = 0;
    const int ready = poll(inputs, 2, 100);
    const pollfd& input = inputs[0];
    if (ready < 0 && errno != EINTR) {
      log_line("forwarder UDP poll failed errno=" + std::to_string(errno));
      result = 1;
      break;
    }

    if (ready > 0 && (input.revents & POLLIN) != 0) {
      char bytes[1401];
      sockaddr_in source;
      socklen_t source_size = sizeof(source);
      std::memset(&source, 0, sizeof(source));
      const ssize_t count = recvfrom(
          receiver, bytes, sizeof(bytes), 0,
          reinterpret_cast<sockaddr*>(&source), &source_size);
      if (count > 0 && count <= 1400 && source.sin_family == AF_INET &&
          source.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
        entryevo::GuidanceDatagram datagram;
        std::string error;
        entryevo::GuidanceView view;
        const std::uint64_t now = monotonic_ms();
        if (entryevo::decode_guidance_datagram(
                std::string(bytes, static_cast<std::size_t>(count)), &datagram,
                &error) &&
            entryevo::guidance_view_from_datagram(datagram, now, &view)) {
          if (!arrows_on) view = entryevo::GuidanceView();
          output.set_layout(sink.layout());
          const bool accepted = output.update(token, session, view);
          guidance_active = datagram.guiding;
          if (guidance_active) last_guidance_at = now;
          char line[192];
          snprintf(line, sizeof(line),
                   "datagram guiding=%u output=%d drawn=%d",
                   datagram.guiding ? 1U : 0U, accepted ? 1 : 0,
                   sink.drawn() ? 1 : 0);
          log_line(line);
        }
      }
    }

    if (ready > 0 && (inputs[1].revents & POLLIN) != 0) {
      unsigned char bytes[4096];
      sockaddr_in source;
      socklen_t source_size = sizeof(source);
      std::memset(&source, 0, sizeof(source));
      const ssize_t count = recvfrom(
          raw_receiver, bytes, sizeof(bytes), 0,
          reinterpret_cast<sockaddr*>(&source), &source_size);
      if (count > 2 && source.sin_family == AF_INET &&
          source.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
        const unsigned id = (bytes[0] << 8) | bytes[1];
        const std::uint8_t* payload = bytes + 2;
        const std::size_t size = static_cast<std::size_t>(count) - 2;
        const std::uint64_t now = monotonic_ms();
        entryevo::RgdAdapterOutcome result;
        if (id == 0x5201) result = adapter.handle_update(raw_token, payload, size, now);
        else if (id == 0x5202) result = adapter.handle_maneuver(raw_token, payload, size, now);
        else if (id == 0x5204) result = adapter.handle_lane(raw_token, payload, size, now);
        if (result.applied()) {
          const entryevo::GuidanceView view =
              arrows_on ? adapter.view(now) : entryevo::GuidanceView();
          output.set_layout(sink.layout());
          const bool accepted = output.update(token, session, view);
          guidance_active = view.visible;
          if (guidance_active) last_guidance_at = now;
          char line[256];
          snprintf(line, sizeof(line), "iap2 %04x visible=%d type=%u dist=%u output=%d drawn=%d",
                   id, view.visible ? 1 : 0, view.maneuver.maneuver_type,
                   view.maneuver.distance_m, accepted ? 1 : 0, sink.drawn() ? 1 : 0);
          log_line(line);
        } else if (id == 0x5201 || id == 0x5202 || id == 0x5204) {
          log_line("iap2 " + std::to_string(id) + " not applied: " + result.reason);
        }
      }
    }

    const std::uint64_t now = monotonic_ms();
    if (switches_at == 0 || now - switches_at >= 1000) {
      switches_at = now;
      auto on = [&](const char* name) {
        struct stat st;
        return stat((std::string(kSwitchDir) + name).c_str(), &st) != 0;
      };
      const bool screen = on("no-gear"), revs = on("no-revs"), mode = on("no-mode");
      const bool arrows = on("no-arrows"), turns = on("no-turn");
      sink.set_options(screen, revs, mode, turns);
      if (arrows_on && !arrows) {  // a route on the HUD goes now, not at its next update
        (void)output.update(token, session, entryevo::GuidanceView());
        guidance_active = false;
      }
      arrows_on = arrows;
      const std::string s = std::string("switches: gear=") + (screen ? "1" : "0") +
                            " revs=" + (revs ? "1" : "0") + " mode=" + (mode ? "1" : "0") +
                            " arrows=" + (arrows ? "1" : "0") + " turn=" + (turns ? "1" : "0");
      if (s != last_switches) {
        log_line(s);
        last_switches = s;
      }
    }
    if (guidance_active && now >= last_guidance_at &&
        now - last_guidance_at >= kGuidanceStaleMs) {
      entryevo::GuidanceView ended;
      (void)output.update(token, session, ended);
      guidance_active = false;
      log_line("guidance datagrams stale; owned output cleared");
    }

    output.set_layout(sink.layout());
    const entryevo::F54LayoutDecision layout = sink.layout();
    const bool drawn = sink.drawn();
    if (layout.reason != last_reason || drawn != last_drawn) {
      char line[1024];
      snprintf(line, sizeof(line), "most drawn=%d failed=%d %s",
               drawn ? 1 : 0, sink.failed() ? 1 : 0,
               layout.reason.c_str());
      log_line(line);
      last_reason = layout.reason;
      last_drawn = drawn;
    }
    const char gear = sink.gear();
    if (gear != last_gear) {  // a few lines per gear change; the log is bounded
      log_line(gear == 0 ? std::string("gear screen: nothing up")
               : gear == ' ' ? std::string("gear screen: up, gear hidden")
               : gear == '!' ? std::string("gear screen: paused 30 s (HUD refused or did not answer)")
               : std::string("gear screen: ") + gear);
      last_gear = gear;
    }
    const int indicator = sink.indicator();
    if (indicator != last_indicator) {  // a few lines per use of the stalk
      log_line("indicator value: " + std::to_string(indicator));
      last_indicator = indicator;
    }
    const int mode = sink.mode();
    if (mode != last_mode) {
      log_line("drive mode value: " + std::to_string(mode));
      last_mode = mode;
    }
    if (sink.failed()) {
      result = 1;
      break;
    }
  }

  (void)output.clear(token);
  sink.stop();
  close(receiver);
  close(raw_receiver);
  log_line("forwarder stopped");
  return result;
}
