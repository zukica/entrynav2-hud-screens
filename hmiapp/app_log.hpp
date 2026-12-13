// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The CarPlay plugin's log, /var/local/data/EntryCarPlay/app.log: written only while the file "maintenance" is there
// (as Jiraiya43's app.log, hmiapp/app_log.hpp of EntryNav2 Android Auto). Bounded: past 256 KiB it becomes app.old.log.
#ifndef ENTRY_CP_HMIAPP_APP_LOG_HPP
#define ENTRY_CP_HMIAPP_APP_LOG_HPP

#define ENTRY_CP_APP_VERSION "entryhud-app-3"

namespace entrycp {
namespace app {

void alog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace app
}  // namespace entrycp

#endif
