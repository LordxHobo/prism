// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <functional>
#include <string>

// Prism's assistant: summaries of pages and a chat in a panel on the right
// (ui/assistant.html), answered by a model running on this computer in
// Ollama (http://127.0.0.1:11434 unless set otherwise). Nothing goes
// anywhere else.
namespace assistant {

// At start: if the assistant is on and Ollama isn't running on this
// computer, start it (hidden). Ollama started this way stops with Prism, as
// its processes are in a job that closes when Prism does, crashes included.
void initialize();

// Settings (Settings > Assistant).
bool enabled();     // "Summarize page" in the right-click menu, the panel
bool chatEnabled(); // the toolbar button and the chat box
std::string model();

// Answers for prism://settings and the panel: assistant.<command>.
std::string handleCommand(const std::wstring& command, const std::wstring& argument);

// A streamed answer from the model. `messages` is the JSON array of
// {role, content}. onText gets each piece of the answer as it comes,
// onThinking that the model is reasoning first; onDone gets "" or an error.
// All on the main thread. Returns an id for cancel().
struct Callbacks {
    std::function<void(const std::string&)> onText;
    std::function<void()> onThinking;
    std::function<void(const std::string& error)> onDone;
};
int chat(const std::string& messagesJSON, Callbacks);

// Web search for the assistant ("Search the web" in the panel), with the
// search engine in Settings > Search when Prism can read its results
// (DuckDuckGo, Brave Search, Startpage, Bing), else DuckDuckGo.
bool webSearchEnabled();  // Settings > Assistant
bool webSearchOn();       // the panel's globe button
void setWebSearchOn(bool);
std::wstring searchEngineName();
// A search results page (engine "" = the one in Settings), or a page from
// them. Only public web addresses; the HTML (at most 1 MB) arrives on the
// main thread. status 0 = no answer (error says why).
struct WebPage {
    std::string engine; // for searches: whose results these are
    int status { 0 };
    std::string url;
    std::string html;
    std::string error;
};
void webSearch(const std::string& query, const std::string& engine, std::function<void(WebPage)>);
void webFetch(const std::string& url, std::function<void(WebPage)>);
void cancel(int id);

} // namespace assistant
