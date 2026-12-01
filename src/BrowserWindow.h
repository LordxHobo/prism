// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "WebKitApi.h"

#include <memory>
#include <string>
#include <vector>

class BrowserWindow;
namespace tabs { struct Info; }

// A site's question waiting for an answer in the bar under the address bar.
struct PermissionPrompt {
    std::wstring kind;   // "location" or "notifications"
    std::wstring origin; // "https://example.com"
    wk::Ref<WKTypeRef> request;
};

// A named, colored group of tabs. A group's tabs are always next to each
// other in the window's tab list.
struct TabGroup {
    int id { 0 };
    std::wstring name;
    std::wstring color; // #rrggbb
    bool collapsed { false };
};

struct Tab {
    BrowserWindow* window { };
    int id { };
    wk::Ref<WKViewRef> view;
    WKPageRef page { };
    HWND hwnd { };
    std::wstring title;
    std::wstring url;
    bool loading { false };
    double progress { 0 };
    bool crashed { false };
    // A background tab whose page crashed reloads this when it's shown.
    std::wstring reloadWhenShown;
    bool extensionPages { false }; // made with engine::extensionPageConfiguration()
    std::wstring savedURL; // what the session file has for this tab

    // Find in page (Ctrl+F)
    bool findOpen { false };
    std::wstring findQuery;
    long long findMatches { -1 }; // -1 = not searched yet
    long long findIndex { 0 };    // which match is selected, from 1
    int findStep { 0 };           // what the search in progress does: 0 new, 1 next, -1 previous

    std::vector<PermissionPrompt> prompts;

    // HTTPS upgrades: the http address we turned into https (until the page
    // commits or fails), and when, to notice sites that send us back.
    std::wstring upgradedFrom;
    std::wstring upgradedTo;
    unsigned long long upgradedAt { 0 };

    int groupId { 0 };          // 0 = not in a group
    unsigned long long lastActive { 0 }; // when it was last the selected tab
};

class BrowserWindow {
public:
    // Opens a new window. `startURLs` are opened as tabs (empty = new tab page);
    // `activeIndex` picks the selected one (-1 = the last).
    static BrowserWindow* open(const std::vector<std::wstring>& startURLs, int activeIndex = -1);
    // The same, with tab groups: `tabGroups[i]` is the index into `groups`
    // (plus one; 0 = no group) of tab i.
    static BrowserWindow* open(const std::vector<std::wstring>& startURLs, int activeIndex,
        const std::vector<TabGroup>& groups, const std::vector<int>& tabGroups, bool isPrivate = false);
    // A private window: its cookies, storage and cache live in memory until
    // the last private window closes; no history, no saved session, no site
    // icons; extensions don't run in it or see it.
    static BrowserWindow* openPrivate(const std::vector<std::wstring>& startURLs = { });

    // Reopens the windows and tabs from last time. `extraURLs` are added to
    // the first window. Returns false if there was nothing to restore.
    // Reopens saved tabs (session.txt, or another session file such as the
    // one crash recovery keeps).
    static bool restoreSession(const std::vector<std::wstring>& extraURLs, const std::wstring& file = { });
    // The last run crashed: offer to reopen its tabs (Recovery.h).
    static void offerRecovery(int tabs);

    // Re-applies settings (theme, accent, tab size, ...) to every window.
    static void settingsChanged();
    static void refreshToolbars();
    // A tab's "Save password?" offer appeared or went away (Passwords.h).
    static void passwordOfferChanged(int tabId);
    // Remembers maximized or the size and place, for the next window (prism.ini WindowPlacement).
    void savePlacement();
    // Sends your interface CSS (usercss::interfaceCSS) to every toolbar.
    static void applyInterfaceCSS();

    // Runs `script` in every open tab showing prism://<name>.
    static void evaluateInInternalPages(const std::wstring& name, const std::string& script);
    static bool registerWindowClass(HINSTANCE);
    static BrowserWindow* fromHWND(HWND);

    // The assistant panel on the right (ui/assistant.html): summaries, and a
    // chat unless that's turned off in Settings.
    void summarizePage(Tab*, const std::string& selection);
    void toggleAssistant();
    static void assistantSettingsChanged();

    // Mouse shortcuts from web pages (ui/mouse-page.js): links opened with
    // the middle button, Ctrl or Shift.
    static void pageMouseMessage(WKPageRef, const std::string& message);
    // Prism's items in a page's right-click menu (0 translate, 1 save page,
    // 2 view source, 3-5 open link in a tab / window / private window,
    // 6 inspect), and the source prism://source shows.
    static void pageMenuCommand(Tab*, int which, const std::wstring& linkURL);
    static std::string pageSourceJSON(int id);
    static void watchDevTools(WKPageRef page);
    static size_t windowCount();

    HWND hwnd() const { return m_hwnd; }
    bool isPrivate() const { return m_private; }
    // A page shows something in full screen (a video): the window covers
    // the monitor with only that tab.
    bool isFullScreen() const { return m_fullScreenTabId != 0; }
    // Extensions run in (and see) this window: a normal one, or a private one
    // with "Extensions in private windows" on.
    bool extensionsHere() const;
    int id() const { return m_id; }

    // Keyboard shortcuts work no matter which part of the window has focus.
    // Returns true when the key was used by Prism.
    bool handleShortcut(const MSG&);
    bool handleBrowserShortcut(const MSG&); // Prism's own shortcuts (handleShortcut adds extensions')

    Tab* newTab(const std::wstring& url, bool select, WKPageConfigurationRef = nullptr);
    void closeTab(int id);
    void selectTab(int id);
    void navigate(Tab*, const std::wstring& url);
    Tab* activeTab() const;

    void showToast(const std::wstring& text);

    // Opens prism://<name>, or switches to it if a tab already shows it.
    void openInternalPage(const std::wstring& name, const std::wstring& section = L"");

    // For the extension tab APIs (Tabs.h).
    static const std::vector<BrowserWindow*>& all();
    const std::vector<std::unique_ptr<Tab>>& tabList() const { return m_tabs; }
    int activeTabId() const { return m_activeTabId; }
    void moveTab(int id, int index);
    void anchorForExtension(int buttonRight, int buttonBottom, POINT& screen) const;
    double scale() const { return scaleFactor(); }

private:
    BrowserWindow() = default;
    static LRESULT CALLBACK windowProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handleMessage(UINT, WPARAM, LPARAM);

    void createToolbar();
    void createSidebar();
    void destroySidebar();
    int sidebarWidth() const; // device pixels, 0 without vertical tabs
    void openAssistant();
    void closeAssistant();
    int assistantWidth() const; // device pixels, 0 when closed
    std::string handleAssistantCommand(const std::wstring& command, const std::wstring& argument);
    void sendToAssistant(const std::string& messageJSON);
    std::string assistantStateJSON() const;
    void layout();

    // Split view: up to four tabs side by side. Selecting one of them shows
    // them all (the selected one has the address bar); another tab shows
    // alone, and the split comes back when you select one of its tabs.
    static constexpr size_t kMaxSplit = 4;
    std::vector<Tab*> shownTabs() const;
    bool inSplit(int tabId) const;
    // Adds `other` (or a new tab, if null) to `tab`'s split view, starting
    // one with just the two if `tab` isn't in it.
    void splitWith(Tab* tab, Tab* other);
    void removeFromSplit(int tabId);
    void closeSplit();
    RECT contentRect() const;
    std::vector<RECT> splitRects(const RECT& content, size_t count) const;
    // 1 = the line between columns, 2 = between rows, 0 = neither.
    int splitDividerAt(POINT client) const;
    int splitGap() const;
    double scaleFactor() const;
    int toolbarHeight() const;
    int toolbarCSSHeight() const;
    void applyScaleFactor();
    void updateTheme();
    void updateIcon(); // the window and taskbar icon

    Tab* findTab(int id) const;
    Tab* findTab(WKPageRef) const;
    int indexOf(const Tab*) const;
    void selectAdjacentTab(int delta);
    void reopenClosedTab();
    void focusAddressBar();
    void focusContent();
    void showMenu(int x, int y);
    void zoom(double factor);
    void showDevTools(bool pickElement = false);
    void handleToolbarCommand(const std::wstring& command, const std::wstring& argument);
    void tabChanged(Tab*);
    void pushState();
    void runToolbarScript(const std::string& script);
    void updateTitle();
    void onDestroy();
    std::string handleSettingsCommand(const std::wstring& command, const std::wstring& argument);
    static void scheduleSessionSave();
    static void saveSession();
    static std::wstring sessionURL(const Tab*);

    // WebKit callbacks
    static void tabStateChanged(const void*);
    static WKPageRef createNewPage(WKPageRef, WKPageConfigurationRef, WKNavigationActionRef, WKWindowFeaturesRef, const void*);
    static void closePage(WKPageRef, const void*);
    static void runJavaScriptAlert(WKPageRef, WKStringRef, WKFrameRef, WKSecurityOriginRef, WKPageRunJavaScriptAlertResultListenerRef, const void*);
    static void runJavaScriptConfirm(WKPageRef, WKStringRef, WKFrameRef, WKSecurityOriginRef, WKPageRunJavaScriptConfirmResultListenerRef, const void*);
    static void runJavaScriptPrompt(WKPageRef, WKStringRef, WKStringRef, WKFrameRef, WKSecurityOriginRef, WKPageRunJavaScriptPromptResultListenerRef, const void*);
    static void decidePolicyForNavigationAction(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef, WKTypeRef, const void*);
    static void decidePolicyForNavigationResponse(WKPageRef, WKNavigationResponseRef, WKFramePolicyListenerRef, WKTypeRef, const void*);
    static void didFailProvisionalNavigation(WKPageRef, WKNavigationRef, WKErrorRef, WKTypeRef, const void*);
    static void webProcessDidTerminate(WKPageRef, uint32_t, const void*);
    static void navigationActionDidBecomeDownload(WKPageRef, WKNavigationActionRef, WKDownloadRef, const void*);
    static void navigationResponseDidBecomeDownload(WKPageRef, WKNavigationResponseRef, WKDownloadRef, const void*);
    static void contextMenuDidCreateDownload(WKPageRef, WKDownloadRef, const void*);
    static void toolbarDecidePolicyForNavigationAction(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef, WKTypeRef, const void*);
    static void toolbarPrompt(WKPageRef, WKStringRef, WKStringRef, WKFrameRef, WKSecurityOriginRef, WKPageRunJavaScriptPromptResultListenerRef, const void*);
    static void interfaceProcessDidTerminate(WKPageRef, uint32_t reason, const void*);
    static void assistantPrompt(WKPageRef, WKStringRef, WKStringRef, WKFrameRef, WKSecurityOriginRef, WKPageRunJavaScriptPromptResultListenerRef, const void*);
    static void assistantDecidePolicyForNavigationAction(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef, WKTypeRef, const void*);
    static void didCommitNavigation(WKPageRef, WKNavigationRef, WKTypeRef, const void*);
    static void didSameDocumentNavigation(WKPageRef, WKNavigationRef, WKSameDocumentNavigationType, WKTypeRef, const void*);
    static void decidePolicyForGeolocation(WKPageRef, WKFrameRef, WKSecurityOriginRef, WKGeolocationPermissionRequestRef, const void*);
    static void decidePolicyForNotifications(WKPageRef, WKSecurityOriginRef, WKNotificationPermissionRequestRef, const void*);
    static void printFrame(WKPageRef, WKFrameRef, const void*);
    static void didFindString(WKPageRef, WKStringRef, unsigned, const void*);
    static void didFailToFindString(WKPageRef, WKStringRef, const void*);
    void attachClients(Tab*);
    static void sidebarDecidePolicyForNavigationAction(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef, WKTypeRef, const void*);
    void requestIcon(Tab*);
    static void showLoadError(Tab*, const std::wstring& failingURL, const std::wstring& description, int code);

    // Tab groups
    TabGroup* findGroup(int id);
    void normalizeGroups();
    int createGroup(Tab*);
    void addTabToGroup(Tab*, int groupId);
    void removeTabFromGroup(Tab*);
    void closeGroup(int id);
    void ungroup(int id);
    void setGroupCollapsed(int id, bool collapsed);
    void moveTabTo(int tabId, int index, int groupId);
    // Groups and ungrouped tabs, in order ("units" of the Vivaldi-style
    // strip): a group id (> 0) or minus a tab id.
    std::vector<int> units() const;
    int unitOf(const Tab*) const;
    std::vector<int> displayedUnits() const;
    void selectUnit(int unit, bool cycle);
    void moveUnit(int unit, int index);
    void showTabMenu(int tabId, POINT screen);
    void showGroupMenu(int groupId, POINT screen);
    void showExtensionsMenu(POINT screen);
    void showExtensionsPanel(const std::wstring& coordinates); // the puzzle button
    void showHiddenActionMenu(const std::string& extensionId, int x, int y);
    void closeTabs(const std::vector<int>& ids);

    // Find in page
    void openFind();
    void closeFind(Tab*);
    void findInPage(Tab*, int step);

    // Permission prompts
    void queuePrompt(Tab*, const std::wstring& kind, const std::wstring& origin, WKTypeRef request);
    void answerPrompt(Tab*, const std::wstring& answer);
    void answerRecovery(const std::wstring& answer);
    // Something to show on the info bar for this tab (a permission, a
    // password to save, or crash recovery's offer).
    bool hasInfobar(Tab*) const;
    void denyPrompts(Tab*);

    // Address-bar suggestions
    std::string suggest(const std::wstring& argument);

    // Bookmarks
    POINT toolbarPoint(const std::wstring& coordinates) const;
    void bookmarkButton(const std::wstring& coordinates);
    void openBookmarkURL(const std::wstring& url, const std::wstring& mode);
    void showBookmarkFolder(long long folderId, POINT screen);
    void showBookmarkMenu(long long id, POINT screen);
    void showBookmarkOverflow(const std::vector<long long>& ids, POINT screen);
    void toggleBookmarksBar();
    void startDownload(WKDownloadRef);

    HWND m_hwnd { };
    int m_id { 0 };
    bool m_private { false };
    int m_fullScreenTabId { 0 };
    std::vector<int> m_split;
    double m_splitX { 0.5 };
    double m_splitY { 0.5 };
    int m_splitDrag { 0 };
    LONG_PTR m_savedStyle { 0 };
    WINDOWPLACEMENT m_savedPlacement { sizeof(WINDOWPLACEMENT) };
    static void fullScreenChanged(WKViewRef, bool enter, const void* clientInfo);
    void setFullScreen(Tab*, bool enter);
    void exitFullScreen();
    wk::Ref<WKViewRef> m_toolbarView;
    WKPageRef m_toolbarPage { };
    HWND m_toolbarHwnd { };
    bool m_toolbarReady { false };
    wk::Ref<WKViewRef> m_sidebarView;
    WKPageRef m_sidebarPage { };
    HWND m_sidebarHwnd { };
    bool m_sidebarReady { false };
    wk::Ref<WKViewRef> m_assistantView;
    WKPageRef m_assistantPage { };
    HWND m_assistantHwnd { };
    bool m_assistantReady { false };
    std::vector<std::string> m_assistantQueue; // messages for the panel before it has loaded
    std::vector<int> m_assistantChats;          // answers still coming
    int m_wheelZoom { 0 };
    int m_lastToolbarHeight { 0 };  // device pixels, to notice the toolbar growing or shrinking
    WKPageRef m_devToolsPage { };  // developer tools waiting to be docked
    int m_devToolsTries { 0 };
    static inline bool m_devToolsDocked { false }; // once per run; WebKit remembers the side after
    ULONGLONG m_interfaceRestartsSince { 0 }; // toolbar/sidebar/panel reloads after a crash
    int m_interfaceRestarts { 0 };                      // Ctrl+wheel not yet a zoom step
    std::vector<TabGroup> m_groups;
    std::vector<TabGroup> m_pendingGroups;
    std::vector<int> m_pendingTabGroups;
    std::vector<std::unique_ptr<Tab>> m_tabs;
    std::vector<std::wstring> m_closedURLs;
    int m_activeTabId { 0 };
    // Tabs crash recovery offers to reopen, on this window's info bar.
    int m_recoveryTabs { 0 };
    bool m_darkTheme { true };
    std::vector<std::wstring> m_pendingStartURLs;
    int m_pendingActiveIndex { -1 };
    uint64_t m_lastBlockedCount { 0 };
    uint32_t m_lastBlockedHere { 0 };
};
