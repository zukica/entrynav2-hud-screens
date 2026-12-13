// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The HUD plugin's files. Named cp_contract.hpp, with the CarPlay plugin's constant names, so that app_log.cpp and the
// other files taken unchanged from entry-carplay's hmiapp/ (Jiraiya43's framework) compile as they are.
#ifndef ENTRY_HUD_HMIAPP_CONTRACT_HPP
#define ENTRY_HUD_HMIAPP_CONTRACT_HPP

namespace entrycp {
namespace contract {

const char* const kDataDir = "/var/local/data/EntryHud";
const char* const kMaintenance = "/var/local/data/EntryHud/maintenance";  // present: the app keeps its log
const char* const kAppLog = "/var/local/data/EntryHud/app.log";
const char* const kAppLogOld = "/var/local/data/EntryHud/app.old.log";
const char* const kAppDisable = "/var/local/data/EntryHud/app.disable";  // present: the plugin stays off
const char* const kAppGuard = "/var/local/data/EntryHud/app-guard";      // crash guard (guard_file.hpp)
// The switches entryevo-guidance-forwarder reads once a second: a file present = that part off.
const char* const kNoGear = "/var/local/data/EntryHud/no-gear";      // gear digit
const char* const kNoRevs = "/var/local/data/EntryHud/no-revs";      // rev band on that screen
const char* const kNoMode = "/var/local/data/EntryHud/no-mode";      // drive mode word on that screen
const char* const kNoTurn = "/var/local/data/EntryHud/no-turn";      // turn indicator arrows on that screen
const char* const kNoArrows = "/var/local/data/EntryHud/no-arrows";  // CarPlay turn arrows

}  // namespace contract
}  // namespace entrycp

#endif
