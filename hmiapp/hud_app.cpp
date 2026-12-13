// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libEntryHud.so: the "HUD" row of iDrive's Media menu on the EntryNav2, the switches of entryevo-guidance-forwarder's
// head-up display screens. Built on Jiraiya43's iDrive app framework of EntryNav2 Android Auto (bmw_framework.*, the
// creation of the app, its crash guard; PolyForm Noncommercial 1.0.0), in the shape of entry-carplay's hmiapp/cp_app.cpp.
//
// Five checkboxes; each is a file in /var/local/data/EntryHud (cp_contract.hpp): present = off. The forwarder reads
// them once a second. Nothing else: no car data, no MOST, nothing waited for. Every entry point catches everything.
#include <cxxabi.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "app_log.hpp"
#include "bmw_framework.hpp"
#include "cp_contract.hpp"
#include "guard_file.hpp"
#include "mono_clock.hpp"

namespace entrycp {
namespace app {

namespace {

// ---- the ids of EntryHud.xml
const unsigned kActEntry = 2;
const unsigned kEvOpenMenu = 51;
struct Switch {
    unsigned action, model;
    const char* file;
    const char* name;
    int shown;  // what the checkbox shows: -1 unknown
};
Switch g_switches[] = {
    {21, 31, contract::kNoGear, "gear", -1},
    {22, 32, contract::kNoRevs, "rev counter", -1},
    {23, 33, contract::kNoMode, "drive mode", -1},
    {25, 35, contract::kNoTurn, "turn indicators", -1},
    {24, 34, contract::kNoArrows, "CarPlay turn arrows", -1},
};
const unsigned kSwitches = sizeof(g_switches) / sizeof(g_switches[0]);

const unsigned kStatusPollMs = 1000;
const int kCrashGuardMax = 3;  // loads not followed by 30 s of running, within 15 minutes: app off
const long kCrashGuardWindowS = 15 * 60;
const long kLoadLivedAfterS = 30;
const long kStableAfterS = 120;

bmw::PluginApp* g_app = nullptr;
bmw::PluginApp* g_runApp = nullptr;
long g_initTime = 0;
bool g_lived = false, g_stable = false;

const char* bootId() {
    static char id[kBootIdMax] = "";
    static bool read = false;
    if (!read) {
        read = true;
        FILE* f = fopen("/proc/sys/kernel/random/boot_id", "re");
        if (f) {
            if (fgets(id, sizeof(id), f)) {
                id[strcspn(id, "\n")] = '\0';
            }
            fclose(f);
        }
        if (!validBootId(id)) {
            id[0] = '\0';
        }
    }
    return id;
}

bool fileExists(const char* p) {
    struct stat st;
    return stat(p, &st) == 0;
}

// The checkboxes as the files are now.
void showMenu(bmw::PluginApp* app) {
    for (unsigned i = 0; i < kSwitches; ++i) {
        Switch& s = g_switches[i];
        const int on = fileExists(s.file) ? 0 : 1;
        if (on != s.shown) {
            app->updateModel(s.model, on != 0);
            s.shown = on;
        }
    }
}

void toggle(unsigned i) {
    try {
        if (!g_runApp) {
            return;
        }
        Switch& s = g_switches[i];
        if (fileExists(s.file)) {
            if (unlink(s.file) != 0 && errno != ENOENT) {
                alog("cannot remove %s (errno %d)", s.file, errno);
            }
        } else {
            mkdir(contract::kDataDir, 0755);
            int fd = open(s.file, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
            if (fd < 0) {
                alog("cannot write %s (errno %d)", s.file, errno);
            } else {
                close(fd);
            }
        }
        alog("%s: %s", s.name, fileExists(s.file) ? "off" : "on");
        showMenu(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in toggle");
    }
}

// ---- handlers (iDrive's thread)
bool onEntry(void* self, const bmw::Parcel&) {
    try {
        if (g_runApp && self) {
            static_cast<bmw::PluginApp*>(self)->triggerEvent(kEvOpenMenu);
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onEntry");
    }
    return true;
}
bool onToggle0(void*, const bmw::Parcel&) { toggle(0); return true; }
bool onToggle1(void*, const bmw::Parcel&) { toggle(1); return true; }
bool onToggle2(void*, const bmw::Parcel&) { toggle(2); return true; }
bool onToggle3(void*, const bmw::Parcel&) { toggle(3); return true; }
bool onToggle4(void*, const bmw::Parcel&) { toggle(4); return true; }

// ---- the status poll (a posted task: no iDrive lookups inside)
AppRunnable g_statusRunnable;
void statusRun(void*) {
    bmw::PluginApp* app = g_runApp;
    if (!app) {
        return;
    }
    try {
        const long now = monoSeconds();
        if (!g_lived && now - g_initTime >= kLoadLivedAfterS) {
            g_lived = true;
            markGuardLived(contract::kAppGuard, bootId());
        }
        if (!g_stable && now - g_initTime >= kStableAfterS) {
            g_stable = true;
            unlink(contract::kAppGuard);  // the HMI has been up 2 minutes with the app: not a crash loop
        }
        showMenu(app);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in statusRun");
    }
    if (g_runApp == app) {
        try {
            postRunnable(app, g_statusRunnable, kStatusPollMs);
        } catch (abi::__forced_unwind&) {
            throw;
        } catch (...) {
            alog("exception re-posting statusRun");
        }
    }
}

// ---- the app object
bool appOnInit(bmw::PluginApp* self) {
    try {
        alog("onInit");
        addAction(self, kActEntry, &onEntry);
        addAction(self, g_switches[0].action, &onToggle0);
        addAction(self, g_switches[1].action, &onToggle1);
        addAction(self, g_switches[2].action, &onToggle2);
        addAction(self, g_switches[3].action, &onToggle3);
        addAction(self, g_switches[4].action, &onToggle4);
        g_initTime = monoSeconds();
        bool ok = self->onInit();
        g_runApp = self;
        makeRunnable(g_statusRunnable, &statusRun);
        postRunnable(self, g_statusRunnable, 2000);
        alog("onInit: base onInit -> %d", static_cast<int>(ok));
        return ok;
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in appOnInit");
        return false;
    }
}

void appOnError(bmw::PluginApp*, unsigned code, const bmw::BasicString<char>& text) {
    try {
        const char* s = text.raw();
        alog("onError %u: %s", code, s ? s : "(null)");
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
    }
}

void appOnFinalize(bmw::PluginApp* self) {
    try {
        alog("onFinalize");
        g_runApp = nullptr;
        self->onFinalize();
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in appOnFinalize");
    }
}

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                          const bmw::Bundle& config) {
    try {
        mkdir(contract::kDataDir, 0755);
        alog("create(name=%s) %s, HMI pid %d", name ? name : "(null)", ENTRY_CP_APP_VERSION, static_cast<int>(getpid()));
        if (fileExists(contract::kAppDisable)) {
            alog("disabled by %s", contract::kAppDisable);
            return nullptr;
        }
        int n = 0;
        if (!guardTurn(contract::kAppGuard, static_cast<long>(time(nullptr)), kCrashGuardWindowS, kCrashGuardMax,
                       bootId(), &n)) {
            alog("crash guard: %d loads of the app without the HMI staying up: the app stays off for now", n);
            return nullptr;
        }
        if (g_app) {
            return nullptr;
        }
        const PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
        void* base = nullptr;
        bmw::PluginApp* app = newPluginApp(dispatcher, name, params, config, hooks, &base);
        if (!app) {
            alog("create: bmw::PluginApp is not as this app expects it (vtable %p): not created", base);
            return nullptr;
        }
        g_app = app;
        return app;
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in createApp");
        return nullptr;
    }
}

void destroyApp(void* app) {
    try {
        alog("destroy(%p)", app);
        if (!app) {
            return;
        }
        if (app == g_app) {
            g_runApp = nullptr;
            g_app = nullptr;
            for (unsigned i = 0; i < kSwitches; ++i) {
                g_switches[i].shown = -1;
            }
        }
        deletePluginApp(app);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in destroyApp");
    }
}

}  // namespace
}  // namespace app
}  // namespace entrycp

// What ManagedPluginApp::init reads with dlsym (Jiraiya43's notes): create at +0x10, destroy at +0x14. The library's
// only exported symbol.
extern "C" {
struct EntryHudPluginAppInfo {
    uint16_t versionMajor;
    uint16_t versionMinor;
    const char* name;
    const char* vendor;
    uint32_t rhmiInterfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
__attribute__((visibility("default"))) EntryHudPluginAppInfo pluginAppInfo = {
    1, 0, "HUD", "EntryHud", 1, &entrycp::app::createApp, &entrycp::app::destroyApp};
}
