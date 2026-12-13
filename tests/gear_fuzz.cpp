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
  std::uint64_t now = 0; bool kombi = false, echo = false, txs = false, refuse = false, silent = false; int gear = 3; unsigned delay = 260;
  struct L { std::uint64_t at; VmostMessage m; };
  std::deque<L> later; std::deque<VmostMessage> inbox; std::vector<VmostMessage> batch, sent; std::string err;
  bool open() override { return true; }
  int shadow(std::uint8_t, std::uint8_t, bool) override { return 0; }
  int send(const VmostMessage& m) override {
    if (m.fblock == 5) { if (gear >= 0) { VmostMessage r; r.address = m.address; r.fblock = 5; r.function = 0x228; r.operation = kMostOpStatus; r.data = {(std::uint8_t)gear}; inbox.push_back(r); } }
    else if (m.fblock == 2) { VmostMessage r; r.address = 0x100; r.fblock = 2; r.function = 0x0a01; r.operation = kMostOpStatus;
      r.data = {1, 1, 0x82, 0, 1, 0, 5, 0}; if (kombi) { r.data.insert(r.data.end(), {1, 2, 0x82, 2}); } inbox.push_back(r); }
    else { batch.push_back(m); sent.push_back(m); }
    return 0; }
  int flush_packetizer(std::uint16_t, std::uint8_t, std::uint8_t, std::uint16_t, std::uint32_t) override {
    bool text = false; for (const VmostMessage& m : batch) if (m.function == kHudSetText) text = true;
    if (!silent) {
      if (txs) { VmostMessage d; d.fblock = 0xf1; d.instance = 6; d.function = 1; d.operation = kMostOpStatus; d.data = {1}; later.push_back({now, d}); }
      for (const VmostMessage& m : batch) { VmostMessage r = m;
        if (echo) later.push_back({now, m});
        if (m.function == kHudImageGetSize) { r.operation = kMostOpResultAck; r.data = {0, 5, 0, 0x7e, 0, 0x4d}; }
        else r.operation = (refuse && !text && m.function == kHudAddPolygon) ? kMostOpErrorAck : kMostOpResultAck;
        later.push_back({now + delay, r}); }
      VmostMessage d; d.fblock = 0xf1; d.instance = 6; d.function = 5; d.operation = kMostOpStatus; later.push_back({now + delay, d}); }
    batch.clear(); return 0; }
  int pump(int) override { // deliver due messages in time order, a few per tick
    for (unsigned n = 0; n < 4; ++n) { std::size_t best = later.size();
      for (std::size_t i = 0; i < later.size(); ++i) if (later[i].at <= now && (best == later.size() || later[i].at < later[best].at)) best = i;
      if (best == later.size()) break; inbox.push_back(later[best].m); later.erase(later.begin() + best); }
    return 0; }
  bool next(VmostMessage* m) override { if (inbox.empty()) return false; *m = inbox.front(); inbox.pop_front(); return true; }
  void close() override {}
  const std::string& error() const override { return err; }
};
int main(int argc, char** argv) {
  unsigned seeds = atoi(argv[1]); int allow_refuse = atoi(argv[2]); int allow_foreign = atoi(argv[3]); int allow_silent = atoi(argv[4]);
  unsigned nfail = 0, nstuck = 0, nshut = 0, shown = 0;
  for (unsigned seed = 1; seed <= seeds; ++seed) {
    rs = seed * 104729ULL; T t; t.kombi = rnd(4) == 0; t.echo = rnd(2); t.txs = rnd(2);
    F54MostController c(t); c.enable_gear(true);
    F54DisplayFrame p; p.kind = F54FrameKind::kClear; c.submit(p);
    bool out_drawn = false, oem = false; int steps = 2000 + rnd(6000);
    for (int i = 0; i < steps && !c.failed(); ++i) {
      unsigned e = rnd(1000);
      if (e < 15 && !t.silent) { F54DisplayFrame f; f.kind = F54FrameKind::kGuidance; f.guidance.state = RouteState::kActive; f.guidance.has_maneuver = true;
        f.guidance.maneuver_type = 1 + rnd(8); f.guidance.distance_text = std::to_string(rnd(5) * 100); f.guidance.road = "MAIN"; c.submit(f); out_drawn = true; }
      else if (e < 22 && out_drawn) { F54DisplayFrame f; f.kind = F54FrameKind::kClear; c.submit(f); out_drawn = false; }
      else if (e < 40) { static const int g[] = {1, 2, 3, 5, 6, 7, 4, -1, 3, 5}; t.gear = g[rnd(10)]; }
      else if (e < 42 && allow_foreign) { VmostMessage m; m.address = 0x101; m.fblock = 0x82; m.operation = kMostOpStartResultAck;
        unsigned k = rnd(3); if (k == 0) { m.function = kHudSetVisibility; oem = !oem; m.data = {0, 1, (std::uint8_t)oem}; } else { m.function = kHudAddPolygon; m.data = {0, 5, 9, 9}; } t.inbox.push_back(m); }
      else if (e < 44 && allow_refuse) t.refuse = !t.refuse;
      else if (e < 45 && allow_silent && !out_drawn) t.silent = true;
      else if (e < 50) t.silent = false;
      c.tick(t.now); t.now += 20;
    }
    if (c.failed()) { ++nfail; if (nfail <= 5) std::printf("seed %u FAILED at %llu: %s (kombi=%d echo=%d txs=%d)\n", seed, (unsigned long long)t.now, c.layout().reason.c_str(), t.kombi, t.echo, t.txs); continue; }
    // settle: healthy HUD, gear P, factory frame hidden (if it was up), no guidance
    t.refuse = false; t.silent = false; t.gear = 3;
    if (out_drawn) { F54DisplayFrame f; f.kind = F54FrameKind::kClear; c.submit(f); }
    for (int i = 0; i < 250; ++i) { c.tick(t.now); t.now += 20; }   // 5 s later the factory hides its frame
    if (oem) { VmostMessage m; m.address = 0x101; m.fblock = 0x82; m.operation = kMostOpStartResultAck; m.function = kHudSetVisibility; m.data = {0, 1, 0}; t.inbox.push_back(m); }
    for (int i = 0; i < 4000; ++i) { c.tick(t.now); t.now += 20; }  // 80 s: beyond hold + pause
    if (c.failed()) { ++nfail; std::printf("seed %u FAILED in settle\n", seed); continue; }
    if (c.gear_shown() != 'P') { ++nstuck; if (nstuck <= 5) std::printf("seed %u: gear screen did not come back (shown=%d drawn=%d kombi=%d echo=%d txs=%d oem=%d)\n", seed, c.gear_shown(), c.drawn(), t.kombi, t.echo, t.txs, oem); } else ++shown;
    // sink shutdown sequence at a random point of a fresh change
    t.gear = rnd(2) ? 5 : 4; for (unsigned i = 0, n = rnd(60); i < n; ++i) { c.tick(t.now); t.now += 20; }
    c.enable_gear(false); std::uint64_t dl = t.now + 1800;
    if (!c.failed() && c.drawn()) { F54DisplayFrame f = c.last_frame(); f.kind = F54FrameKind::kClear; c.submit(f); while (!c.failed() && c.drawn() && t.now < dl) { c.tick(t.now); t.now += 20; } }
    // truth: last visibility command for the frame must be "hide" if we ever showed it
    int vis = -1; for (const VmostMessage& m : t.sent) if (m.instance == 0 && m.function == kHudSetVisibility && m.data.size() == 3 && m.data[1] == 1) vis = m.data[2];
    if (c.drawn() || c.failed() || vis == 1) { ++nshut; if (nshut <= 5) std::printf("seed %u: shutdown left drawn=%d failed=%d last frame vis=%d\n", seed, c.drawn(), c.failed(), vis); }
  }
  std::printf("seeds=%u failed=%u not_back=%u back=%u shutdown_bad=%u\n", seeds, nfail, nstuck, shown, nshut);
}
