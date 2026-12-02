// Prism — a private, independent web browser built on WebKit.
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "BrowserWindow.h"
#include "Bookmarks.h"
#include "Engine.h"
#include "Extensions.h"
#include "History.h"
#include "Icons.h"
#include "Permissions.h"
#include "Passwords.h"
#include "Aci.h"
#include "Assistant.h"
#include "Translate.h"
#include "Perf.h"
#include "Privacy.h"
#include "Recovery.h"
#include "Settings.h"
#include "Shields.h"
#include "Tabs.h"
#include "UserCSS.h"
#include "Util.h"
#include "Version.h"

#include <ole2.h>
#include <shellapi.h>
#include <windows.h>
#include <mmsystem.h>

#pragma comment(lib, "winmm.lib")

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // 1 ms timer ticks instead of Windows' 15.6 ms, so WebKit's timers here
    // fire when they should (its web and GPU processes do the same).
    timeBeginPeriod(1);
    // Only load DLLs from Prism's own folder and System32, never from the
    // current directory (protects against DLL planting).
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    OleInitialize(nullptr);
    util::initMainThread();
    recovery::installCrashHandler();

    engine::deleteProfileIfRequested();

    // WebKit's GStreamer media backend (in the page processes, which inherit
    // this) tells sites it can't play video above this size, so YouTube and
    // the like pick a quality the processor can decode smoothly. Square, so
    // vertical videos get the same quality. Unless it's set already.
    if (!GetEnvironmentVariableW(L"WEBKIT_GST_VIDEO_DECODING_LIMIT", nullptr, 0)) {
        std::wstring limit = settings::videoQualityLimit();
        const wchar_t* value = limit == L"1440" ? L"2560x2560@60" : limit == L"2160" ? L"3840x3840@60" : limit == L"max" ? nullptr : L"1920x1920@60";
        if (value)
            SetEnvironmentVariableW(L"WEBKIT_GST_VIDEO_DECODING_LIMIT", value);
    }
    // Video frames straight to the compositor, unless turned off.
    if (!settings::videoCompositor() && !GetEnvironmentVariableW(L"WEBKIT_WC_VIDEO_LAYER", nullptr, 0))
        SetEnvironmentVariableW(L"WEBKIT_WC_VIDEO_LAYER", L"0");
    // Which decoders GStreamer picks: the DirectX 12 ones sometimes never
    // deliver a first frame, which froze YouTube; DirectX 11 doesn't.
    if (!GetEnvironmentVariableW(L"GST_PLUGIN_FEATURE_RANK", nullptr, 0)) {
        std::wstring decoder = settings::videoDecoder();
        std::wstring ranks;
        auto none = [&ranks](const wchar_t* api) {
            for (const wchar_t* codec : { L"h264", L"h265", L"vp8", L"vp9", L"av1", L"mpeg2" })
                ranks += std::wstring(ranks.empty() ? L"" : L",") + api + codec + L"dec:NONE";
        };
        if (decoder != L"auto")
            none(L"d3d12");
        if (decoder == L"cpu")
            none(L"d3d11");
        if (!ranks.empty())
            SetEnvironmentVariableW(L"GST_PLUGIN_FEATURE_RANK", ranks.c_str());
    }

    std::wstring error;
    if (!engine::initialize(error)) {
        MessageBoxW(nullptr, error.c_str(), L"Prism can't start", MB_OK | MB_ICONERROR);
        OleUninitialize();
        return 1;
    }

    // Extensions: content scripts and filter lists. Events for the
    // Extensions page are forwarded to any tab showing it.
    extensions::initialize([](const std::string& event) {
        BrowserWindow::evaluateInInternalPages(L"extensions", "window.prismExtensionsEvent && prismExtensionsEvent(" + event + ");");
    });
    // Prism Shields loads its filter lists in the background; pages opened
    // before it's ready simply aren't filtered yet.
    shields::initialize([](const std::string& event) {
        BrowserWindow::evaluateInInternalPages(L"settings", "window.prismShieldsEvent && prismShieldsEvent(" + event + ");");
        BrowserWindow::refreshToolbars();
    });

    // History, bookmarks, and what sites may do (location, notifications).
    history::load();
    bookmarks::load();
    bookmarks::setChangeListener([] {
        BrowserWindow::refreshToolbars();
        BrowserWindow::evaluateInInternalPages(L"bookmarks", "window.prismBookmarksChanged && prismBookmarksChanged();");
    });
    // HTTPS, tracking parameters and fingerprinting protection.
    privacy::initialize();
    // Prism Passwords: opens the vault with Windows if that's on.
    passwords::initialize();
    perf::start(); // notes when Prism's main thread keeps pages waiting
    aci::initialize(); // reading views
    translate::initialize(); // translating pages (Bergamot, on this PC)
    assistant::initialize(); // starts Ollama if it's set to start with Prism
        icons::setChangeListener([] { BrowserWindow::refreshToolbars(); });
    // Your own CSS for Prism's interface and for websites.
    usercss::initialize([] { BrowserWindow::applyInterfaceCSS(); });
    permissions::initialize(engine::context(), [](WKPageRef page) {
        // A notification was clicked: show the tab it came from.
        tabs::Info info;
        if (tabs::findByPageAnyWindow(page, info)) {
            tabs::activate(info.id);
            tabs::focusWindow(info.windowId);
        }
    });

    if (!BrowserWindow::registerWindowClass(instance)) {
        MessageBoxW(nullptr, L"Couldn't create Prism's window.", L"Prism can't start", MB_OK | MB_ICONERROR);
        OleUninitialize();
        return 1;
    }

    // Pages to open: last time's tabs (if "continue where you left off" is
    // on), plus anything passed on the command line, otherwise a new tab.
    // After an update, the "What's new" page opens once.
    std::vector<std::wstring> urls;
    int argc = 0;
    if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (arg.empty() || arg[0] == L'-')
                continue;
            if (GetFileAttributesW(arg.c_str()) != INVALID_FILE_ATTRIBUTES)
                arg = util::fileURLFromPath(arg); // a local file, e.g. C:\page.html
            else if (arg.find(L':') == std::wstring::npos)
                arg = L"https://" + arg; // "example.com"
            urls.push_back(arg);
        }
        LocalFree(argv);
    }
    if (util::readSetting(L"LastVersion") != PRISM_VERSION_WSTRING) {
        urls.push_back(L"prism://whatsnew");
        util::writeSetting(L"LastVersion", PRISM_VERSION_WSTRING);
    }

    // Did the last run crash (or get killed)? Its tabs are kept aside before
    // this run saves its own; they're offered on an info bar below unless
    // last time's tabs reopen anyway.
    recovery::start();
    bool restoring = settings::restoreSession();
    bool opened = restoring && BrowserWindow::restoreSession(urls);
    if (restoring)
        recovery::discard();
    if (!opened) {
        if (urls.empty() || urls.front() == L"prism://whatsnew")
            urls.insert(urls.begin(), L"prism://newtab");
        opened = BrowserWindow::open(urls) != nullptr;
    }
    if (!opened) {
        MessageBoxW(nullptr, L"Couldn't open a browser window.", L"Prism can't start", MB_OK | MB_ICONERROR);
        recovery::finish();
        OleUninitialize();
        return 1;
    }
    if (int tabs = recovery::recoverableTabs())
        BrowserWindow::offerRecovery(tabs);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (auto* window = BrowserWindow::fromHWND(msg.hwnd)) {
            if (window->handleShortcut(msg))
                continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Closed normally (from here on, a crash isn't one worth recovering from).
    recovery::finish();
    extensions::flushStorage();
    permissions::shutdown();
    translate::shutdown();

    if (settings::clearOnExit()) {
        // Delete cookies, site data and caches now. Give WebKit up to five
        // seconds; anything left over is wiped at the next start.
        bool done = false;
        engine::clearBrowsingData(true, true, [&done] { done = true; });
        ULONGLONG deadline = GetTickCount64() + 5000;
        while (!done && GetTickCount64() < deadline) {
            MSG pending;
            if (PeekMessageW(&pending, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&pending);
                DispatchMessageW(&pending);
            } else
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        }
    }

    OleUninitialize();
    return static_cast<int>(msg.wParam);
}
