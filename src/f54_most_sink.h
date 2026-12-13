#ifndef ENTRYEVO_F54_MOST_SINK_H
#define ENTRYEVO_F54_MOST_SINK_H

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "f54_most_controller.h"

namespace entryevo {

// Thread boundary between Cinemo and vmostd. emit() only stores the newest
// frame and returns whether it was queued; it never means that HUD drawing was
// acknowledged. The worker exclusively owns transport and controller.
class F54MostSink : public F54FrameSink {
 public:
  // rev_max_rpm != 0: rev band on the gear screen, amber from rev_warn_rpm.
  explicit F54MostSink(std::unique_ptr<VmostTransport> transport,
                       bool gear_screen = false, unsigned rev_max_rpm = 0,
                       unsigned rev_warn_rpm = 0, unsigned rev_shift_rpm = 0,
                       std::vector<std::string> mode_names = std::vector<std::string>(),
                       bool turn = false, int turn_left = 1, int turn_right = 2,
                       int turn_both = 3);
  ~F54MostSink() override;

  F54MostSink(const F54MostSink&) = delete;
  F54MostSink& operator=(const F54MostSink&) = delete;

  bool emit(const F54DisplayFrame& frame) override;
  F54LayoutDecision layout() const;
  bool worker_running() const;
  bool drawn() const;
  // Gear screen state for the log: the glyph on the HUD, 0 = none, '!' = paused
  // after failures.
  // Switches the parts of the gear screen on or off while running (the iDrive
  // menu); gear = the gear glyph. A part the constructor did not get stays off.
  void set_options(bool gear, bool revs, bool mode, bool turn);
  // Before the first emit(): see F54MostController::set_visible.
  void set_visible(unsigned width, unsigned height) { visible_w_ = width; visible_h_ = height; }
  int indicator() const;  // the car's last indicator value, -1 = none
  char gear() const;
  int mode() const;  // the car's drive mode value, -1 = unknown
  bool failed() const;
  void stop();

 private:
  void run();

  std::unique_ptr<VmostTransport> transport_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::thread worker_;
  bool gear_screen_ = false;
  unsigned rev_max_rpm_ = 0, rev_warn_rpm_ = 0, rev_shift_rpm_ = 0;
  bool started_ = false;
  bool running_ = false;
  bool stop_requested_ = false;
  bool failed_ = false;
  bool drawn_ = false;
  char gear_ = 0;
  bool opt_gear_ = true, opt_revs_ = true, opt_mode_ = true, opt_turn_ = true, opt_changed_ = false;
  unsigned visible_w_ = 0, visible_h_ = 0;
  bool turn_ = false;
  int turn_left_ = 1, turn_right_ = 2, turn_both_ = 3, indicator_ = -1;
  int mode_ = -1;
  std::vector<std::string> mode_names_;
  bool have_pending_ = false;
  F54DisplayFrame pending_;
  F54LayoutDecision layout_;
};

}  // namespace entryevo

#endif
