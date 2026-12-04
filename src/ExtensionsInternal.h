// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// Shared between Extensions.cpp (installing, the registry, storage, content
// scripts) and ExtensionHost.cpp (background pages, popups, options pages,
// messaging and the chrome.* APIs they use). Not for other files.

#include "Json.h"
#include "WebKitApi.h"

#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace extensions {

// Where an answer to an extension script goes: a WebKit script message's
// completion listener (pages, and content scripts in the page's world), or a
// message back to PrismBundle (content scripts in their own world). Copies
// share one answer; only the first send() counts.
class Reply {
public:
    Reply() = default;
    Reply(WKCompletionListenerRef listener) // NOLINT: implicit on purpose
        : m_state(listener ? std::make_shared<State>() : nullptr)
    {
        if (m_state)
            m_state->listener = wk::Ref<WKCompletionListenerRef>::retain(listener);
    }
    explicit Reply(std::function<void(const std::string&)> send)
        : m_state(std::make_shared<State>())
    {
        m_state->send = std::move(send);
    }
    explicit operator bool() const { return m_state && !m_state->done; }
    void send(const std::string& json) const
    {
        if (!m_state || m_state->done)
            return;
        m_state->done = true;
        if (m_state->listener)
            wk::WKCompletionListenerComplete(m_state->listener.get(), wk::stringUTF8(json).get());
        else if (m_state->send)
            m_state->send(json);
    }
    const Reply& get() const { return *this; } // reads like the Ref it replaced

private:
    struct State {
        wk::Ref<WKCompletionListenerRef> listener;
        std::function<void(const std::string&)> send;
        bool done { false };
    };
    std::shared_ptr<State> m_state;
};

struct ContentScript {
    std::vector<std::string> matches, excludeMatches, includeGlobs, excludeGlobs, js, css;
    std::string runAt { "document_idle" };
    bool allFrames { false };
    bool mainWorld { false }; // "world": "MAIN": runs in the page's own JavaScript world
};

struct Ruleset {
    std::string id, name, path;
    bool enabledByDefault { false };
};

// A keyboard shortcut from the manifest's "commands".
struct Command {
    std::string name;        // "_execute_action" opens the toolbar popup
    std::string description;
    std::string shortcut;    // as shown, e.g. "Ctrl+Shift+Y" ("" = none)
    unsigned key { 0 };      // virtual-key code
    bool ctrl { false };
    bool alt { false };
    bool shift { false };
};

struct Extension {
    std::string id;          // folder name and the ID scripts see
    std::string name, version, description, homepage;
    int manifestVersion { 2 };
    std::vector<Command> commands;
    std::string source;      // chrome, firefox, file, folder
    std::string sourceURL;
    bool enabled { true };
    std::map<std::string, bool> rulesetChoices; // user's on/off per ruleset
    std::vector<ContentScript> contentScripts;
    std::vector<Ruleset> rulesets;
    std::vector<std::string> permissions, hosts;
    std::vector<std::string> optionalPermissions, optionalHosts;
    std::vector<std::string> granted; // optional permissions/hosts the user allowed
    bool hasBackground { false }, hasPopup { false }, hasOptions { false };
    bool unlimitedStorage { false };
    std::string iconDataURL;
    std::string geckoId;
    std::string manifestJSON;  // re-serialized, safe to embed in scripts
    std::string messagesJSON;  // the chosen locale's messages, re-serialized
    std::string uiLanguage;
    std::string token;         // proves messages come from this extension
    size_t blockingDomains { 0 };
    size_t blockingRules { 0 }; // rules applied to every request (RequestFilter)
    std::filesystem::path dir;

    // Background: an HTML page (MV2 "page"), a list of scripts (MV2
    // "scripts") or a service worker (MV3), which Prism runs as a page.
    std::string backgroundPage;
    std::vector<std::string> backgroundScripts;
    std::string serviceWorker;
    bool serviceWorkerModule { false };

    // Toolbar button: "action" (MV3), "browser_action" or "page_action".
    bool hasAction { false };
    std::string actionTitle, actionPopup, actionIcon; // icon: path in the extension

    std::string optionsPage;
    std::vector<std::string> webAccessible; // "web_accessible_resources" paths
    std::vector<std::string> unsupported; // features Prism can't do yet, in plain words
    struct LoggedError { std::string where, message, source; long long time { 0 }; int count { 1 }; };
    std::vector<LoggedError> errors;      // this session only
    std::deque<std::string> consoleLog;   // its pages' console and Prism's notes on them, this session only

    bool rulesetEnabled(const Ruleset& ruleset) const
    {
        auto found = rulesetChoices.find(ruleset.id);
        return found != rulesetChoices.end() ? found->second : ruleset.enabledByDefault;
    }
    bool hasPermission(const std::string& permission) const;
};

namespace internal {

// Enabled extensions only.
std::vector<Extension*> enabledExtensions();
Extension* find(const std::string& id); // enabled or not
Extension* findEnabled(const std::string& id);
// The extension's data folder (ExtensionData\<id>).
std::wstring extensionDataDirectory(const std::string& id);

// The extension's own address, http://<id>.localhost:<port>/ (with the
// trailing slash; see ExtensionServer.h).
std::string baseURL(const Extension&);
// A file of the extension as a file:// URL (for Prism's own pages, like the
// toolbar's button icons).
std::string fileURL(const Extension&, const std::string& path);
// The extension an extension-page URL belongs to (or null), and the path
// inside it. Accepts its http://<id>.localhost:<port>/ address, file URLs
// and chrome-extension:// / moz-extension://.
Extension* extensionForURL(const std::string& url, std::string* path = nullptr);
// A file inside the extension, or empty if `relative` escapes its folder.
std::filesystem::path resolve(const Extension&, const std::string& relative);

// chrome.storage. `op` is storage.get/set/remove/clear/bytes.
std::string storage(Extension&, const std::string& op, const std::string& text, const json::Value& message, std::string& error);

// declarativeNetRequest rulesets.
void setRulesetEnabled(Extension&, const std::string& rulesetId, bool enabled);

// Optional permissions the user approved (permissions.request).
void grant(Extension&, const std::vector<std::string>& items);
void revoke(Extension&, const std::vector<std::string>& items);

// A script that runs `code` in a page like a content script (with the
// chrome.* API), for tabs.executeScript / scripting.executeScript files.
std::string injectionScript(const Extension&, const std::string& code);

// Errors from the extension's pages, for the Extensions page (the last 30).
void logError(Extension&, const std::string& where, const std::string& message, const std::string& source);

// Re-reads every extension page script and the content scripts.
void contentScriptsChanged();

} // namespace internal

// ExtensionHost.cpp
namespace host {

// After extensions were installed, removed, turned on or off.
void extensionsChanged();
void installed(const std::string& id, bool update, const std::string& previousVersion);
void removed(const std::string& id);
// Closes the extension's background page and popups (before its files change).
void stop(const std::string& id);
// Content scripts' messages that aren't storage (messaging, ports, polling).
void handleContentMessage(Extension&, WKScriptMessageRef, const std::string& text, const json::Value& message, const Reply& reply);
// The frame a content script message came from.
struct ContentFrame {
    WKPageRef page { nullptr };
    bool mainFrame { false };
};
void handleContentMessage(Extension&, const ContentFrame&, const std::string& text, const json::Value& message, const Reply& reply);
// Storage changes go to every part of the extension.
void storageChanged(Extension&, const std::string& area, const std::string& changesJSON, int fromContext);
// The background page's state for the Extensions page: {"state": "none" |
// "loading" | "running" | "silent" | "stopped", "restarts", "selfReloads",
// "offscreen"}.
std::string backgroundStatusJSON(const std::string& id);

} // namespace host

} // namespace extensions
