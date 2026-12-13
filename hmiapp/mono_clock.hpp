// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Derived from Jiraiya43's EntryNav2 Android Auto (hmiapp/mono_clock.hpp, PolyForm Noncommercial 1.0.0): the namespace renamed
// for the CarPlay plugin (DeathWalkeR, 2026); otherwise unchanged.
// Time since the head unit started, for delays: the car's date can be set at any moment (GPS), this clock cannot.
#ifndef ENTRY_CP_HMIAPP_MONO_CLOCK_HPP
#define ENTRY_CP_HMIAPP_MONO_CLOCK_HPP

#include <stdint.h>
#include <time.h>

namespace entrycp {
namespace app {

// 64 bits: long is 32 bits on the car, and its milliseconds went past 2^31 after 24.8 days of this clock.
inline int64_t monoMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}
inline long monoSeconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<long>(ts.tv_sec);
}

}  // namespace app
}  // namespace entrycp

#endif
