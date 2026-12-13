// Same random scenario against pre-gear and current controller; prints a trace.
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>
#include "f54_most_controller.h"
using namespace entryevo;
static unsigned long long rs;
static unsigned rnd(unsigned n) { rs = rs * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)((rs >> 33) % n); }
struct T : VmostTransport {
  std::uint64_t now = 0; int mode = 0; bool kombi = false; unsigned delay = 260;
  struct L { std::uint64_t at; VmostMessage m; };
  std::deque<L> later; std::deque<VmostMessage> inbox; std::vector<VmostMessage> batch; std::string err;
  unsigned long long h = 1469598103934665603ULL; unsigned long sends = 0;
  void mix(unsigned v) { h = (h ^ v) * 1099511628211ULL; }
  bool open() override { mix(1); return true; }
  int shadow(std::uint8_t f, std::uint8_t i, bool on) override { mix(2); mix(f); mix(i); mix(on); return 0; }
  int send(const VmostMessage& m) override {
    ++sends; mix(3); mix(m.fblock); mix(m.instance); mix(m.function); mix(m.operation); mix(m.address); mix(m.channel); mix((unsigned)now);
    for (auto b : m.data) mix(b);
    if (m.fblock == 2) { VmostMessage r; r.address = 0x100; r.fblock = 2; r.function = 0x0a01; r.operation = kMostOpStatus;
      r.data = {1, 1, 0x82, 0, 1, 0, 5, 0}; if (kombi) { r.data.insert(r.data.end(), {1, 2, 0x82, 2}); } inbox.push_back(r); }
    else batch.push_back(m);
    return 0; }
  int flush_packetizer(std::uint16_t, std::uint8_t, std::uint8_t i, std::uint16_t, std::uint32_t) override {
    mix(4); mix(i);
    if (mode != 3) for (const VmostMessage& m : batch) { VmostMessage r = m;
      if (m.function == kHudImageGetSize) { r.operation = kMostOpResultAck; r.data = {0, 5, 0, 0x7e, 0, 0x4d}; }
      else r.operation = (mode == 2 && rnd(40) == 0) ? kMostOpErrorAck : kMostOpResultAck;
      if (mode == 1 && rnd(3) == 0) { VmostMessage e = m; later.push_back({now + 5, e}); } // echo of our own call
      later.push_back({now + delay, r}); }
    if (mode != 3) { VmostMessage d; d.fblock = 0xf1; d.instance = 6; d.function = rnd(4) == 0 ? 1 : 5; d.operation = kMostOpStatus; d.data = {1}; later.push_back({now + (d.function == 1 ? 10 : delay), d}); }
    batch.clear(); return 0; }
  int pump(int) override { for (unsigned n = 0; !later.empty() && later.front().at <= now && n < 3; ++n) { inbox.push_back(later.front().m); later.pop_front(); } return 0; }
  bool next(VmostMessage* m) override { if (inbox.empty()) return false; *m = inbox.front(); inbox.pop_front(); return true; }
  void close() override { mix(5); }
  const std::string& error() const override { return err; }
};
int main(int argc, char** argv) {
  unsigned seeds = argc > 1 ? atoi(argv[1]) : 200;
  for (unsigned seed = 1; seed <= seeds; ++seed) {
    rs = seed * 7919ULL; T t; t.kombi = rnd(3) == 0; t.mode = 0; t.delay = 100 + rnd(400);
    F54MostController c(t);
    F54DisplayFrame p; p.kind = F54FrameKind::kClear; c.submit(p);
    unsigned long long h = 0;
    for (int i = 0; i < 6000; ++i) {
      if (rnd(500) == 0) t.mode = (seed % 4) ? rnd(2) : rnd(4);
      unsigned e = rnd(100);
      if (e < 3) { F54DisplayFrame f; f.kind = F54FrameKind::kGuidance; f.guidance.state = RouteState::kActive; f.guidance.has_maneuver = true;
        f.guidance.maneuver_type = 1 + rnd(8); f.guidance.distance_text = std::to_string(rnd(5) * 100); f.guidance.road = rnd(2) ? "MAIN" : "SIDE"; c.submit(f); }
      else if (e < 5) { F54DisplayFrame f; f.kind = F54FrameKind::kClear; c.submit(f); }
      else if (e == 5 && rnd(8) == 0) { VmostMessage m; m.address = 0x101; m.fblock = 0x82; m.instance = rnd(2) ? 0 : 2; m.function = rnd(2) ? kHudSetVisibility : kHudAddPolygon;
        m.operation = kMostOpStartResultAck; m.data = {0, 1, (std::uint8_t)rnd(2)}; t.inbox.push_back(m); }
      else if (e == 6) { VmostMessage m; m.address = 0x100; m.fblock = 5; m.function = rnd(2) ? 0x228 : 0x100; m.operation = rnd(2) ? kMostOpStatus : kMostOpError; m.data = {(std::uint8_t)rnd(14)}; t.inbox.push_back(m); }
      c.tick(t.now); t.now += 20;
      h = (h ^ ((unsigned)c.phase() * 8 + c.drawn() * 4 + c.failed() * 2 + c.layout().output_enabled)) * 1099511628211ULL;
      for (char ch : c.layout().reason) h = (h ^ (unsigned char)ch) * 1099511628211ULL;
    }
    std::printf("%u %llx %llx sends=%lu failed=%d drawn=%d\n", seed, t.h, h, t.sends, c.failed(), c.drawn());
  }
}
