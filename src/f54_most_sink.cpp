// EntryEvo MOST worker lifecycle; no MOST operation runs on a Cinemo thread.

#include "f54_most_sink.h"

#include <chrono>
#include <utility>

namespace entryevo {
namespace {

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

}  // namespace

F54MostSink::F54MostSink(std::unique_ptr<VmostTransport> transport,
                         bool gear_screen, unsigned rev_max_rpm,
                         unsigned rev_warn_rpm, unsigned rev_shift_rpm,
                         std::vector<std::string> mode_names, bool turn,
                         int turn_left, int turn_right, int turn_both)
    : transport_(std::move(transport)), gear_screen_(gear_screen),
      rev_max_rpm_(rev_max_rpm), rev_warn_rpm_(rev_warn_rpm),
      rev_shift_rpm_(rev_shift_rpm),
      turn_(turn), turn_left_(turn_left), turn_right_(turn_right),
      turn_both_(turn_both), mode_names_(std::move(mode_names)) {}

F54MostSink::~F54MostSink() { stop(); }

bool F54MostSink::emit(const F54DisplayFrame& frame) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (stop_requested_ || failed_ || !transport_) return false;
  pending_ = frame;
  have_pending_ = true;  // Coalesce distance updates; a clear replaces them all.
  if (!started_) {
    try {
      worker_ = std::thread([this] { run(); });
      started_ = true;
    } catch (...) {
      have_pending_ = false;
      failed_ = true;
      return false;
    }
  }
  wake_.notify_one();
  return true;
}

F54LayoutDecision F54MostSink::layout() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return layout_;
}

bool F54MostSink::worker_running() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return running_;
}

bool F54MostSink::drawn() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return drawn_;
}

int F54MostSink::mode() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return mode_;
}

int F54MostSink::indicator() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return indicator_;
}

void F54MostSink::set_options(bool gear_screen, bool revs, bool mode, bool turn) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (gear_screen == opt_gear_ && revs == opt_revs_ && mode == opt_mode_ &&
      turn == opt_turn_) {
    return;
  }
  opt_turn_ = turn;
  opt_gear_ = gear_screen;
  opt_revs_ = revs;
  opt_mode_ = mode;
  opt_changed_ = true;
}

char F54MostSink::gear() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return gear_;
}

bool F54MostSink::failed() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return failed_;
}

void F54MostSink::run() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = true;
  }
  F54MostController controller(*transport_);
  controller.enable_gear(gear_screen_);
  controller.set_visible(visible_w_, visible_h_);
  controller.enable_revs(rev_max_rpm_, rev_warn_rpm_, rev_shift_rpm_);
  controller.enable_mode(mode_names_);
  controller.enable_turn(turn_, turn_left_, turn_right_, turn_both_);
  bool stopping = false;
  while (!stopping) {
    bool have_frame = false;
    F54DisplayFrame frame;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait_for(lock, std::chrono::milliseconds(20), [this] {
        return stop_requested_ || have_pending_ || failed_;
      });
      stopping = stop_requested_ || failed_;
      if (opt_changed_) {
        opt_changed_ = false;
        controller.show_gear(opt_gear_);
        controller.enable_revs(opt_revs_ ? rev_max_rpm_ : 0, rev_warn_rpm_, rev_shift_rpm_);
        controller.enable_mode(opt_mode_ ? mode_names_ : std::vector<std::string>());
        controller.enable_turn(turn_ && opt_turn_, turn_left_, turn_right_, turn_both_);
      }
      if (!stopping && have_pending_) {
        frame = pending_;
        have_pending_ = false;
        have_frame = true;
      }
    }
    if (stopping) break;
    if (have_frame) (void)controller.submit(frame);
    controller.tick(monotonic_ms());
    {
      std::lock_guard<std::mutex> lock(mutex_);
      layout_ = controller.layout();
    drawn_ = controller.drawn();
      gear_ = controller.gear_paused(monotonic_ms()) ? '!' : controller.gear_shown();
      mode_ = controller.mode_value();
      indicator_ = controller.turn_value();
      failed_ = controller.failed();
    }
  }

  // Best-effort owned clear, bounded even if every ACK disappears. Pending
  // navigation frames are discarded so they cannot overwrite this clear.
  controller.enable_gear(false);  // or the gear screen would come back after the clear
  const std::uint64_t deadline = monotonic_ms() + 1800;
  if (!controller.failed() && controller.drawn()) {
    F54DisplayFrame clear = controller.last_frame();
    clear.kind = F54FrameKind::kClear;
    (void)controller.submit(clear);
    while (!controller.failed() && controller.drawn() &&
           monotonic_ms() < deadline) {
      controller.tick(monotonic_ms());
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  }
  controller.shutdown();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    layout_ = controller.layout();
    drawn_ = controller.drawn();
    running_ = false;
    have_pending_ = false;
  }
}

void F54MostSink::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_requested_ = true;
    have_pending_ = false;
    wake_.notify_all();
  }
  if (worker_.joinable()) {
    if (worker_.get_id() != std::this_thread::get_id()) worker_.join();
  }
  started_ = false;
}

}  // namespace entryevo
