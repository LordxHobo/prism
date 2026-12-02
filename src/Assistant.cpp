// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Assistant.h"

#include "Http.h"
#include "Json.h"
#include "Settings.h"
#include "Util.h"

#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace assistant {

namespace {

// Models Settings suggests, by graphics card memory. The user picks; any
// model Ollama has works.
struct Suggestion {
    const char* name;
    const char* size;
    const char* fits;
    const char* note;
};
const Suggestion kSuggestions[] = {
    { "gemma4:e2b-it-qat", "4.3 GB", "8 GB graphics cards", "Quick summaries; basic general knowledge." },
    { "qwen3.5:9b", "6.6 GB", "12 GB graphics cards", "Good summaries and general knowledge; thinks before answering." },
    { "gemma4:12b", "7.6 GB", "12 GB graphics cards", "Good summaries and general knowledge." },
    { "gpt-oss:20b", "14 GB", "16 GB graphics cards (or 16 GB of memory, slower)", "The best general knowledge of these; thinks before answering." },
};

std::wstring endpoint()
{
    std::wstring value = util::readSetting(L"AssistantEndpoint", L"http://127.0.0.1:11434");
    while (!value.empty() && value.back() == L'/')
        value.pop_back();
    return value.empty() ? L"http://127.0.0.1:11434" : value;
}

struct Handle {
    HINTERNET value { nullptr };
    ~Handle()
    {
        if (value)
            WinHttpCloseHandle(value);
    }
};

// One request to Ollama. onLine gets each line of a streamed answer (it
// returns false to stop); without it, the body is collected.
bool requestOllama(const wchar_t* method, const std::wstring& path, const std::string& body, std::function<bool(const std::string&)> onLine,
    std::string* collected, int* status, std::string& error, DWORD receiveTimeout = 600000)
{
    std::wstring url = endpoint() + path;
    URL_COMPONENTS parts = { sizeof(parts) };
    wchar_t host[256] = { }, urlPath[2048] = { };
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = urlPath;
    parts.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        error = "The Ollama address in Settings isn't valid.";
        return false;
    }
    Handle session;
    // Ollama is on this computer (or the address set): no proxy.
    session.value = WinHttpOpen(L"Prism", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.value) {
        error = "Couldn't start a connection.";
        return false;
    }
    WinHttpSetTimeouts(session.value, 3000, 3000, 30000, static_cast<int>(receiveTimeout));
    Handle connection;
    connection.value = WinHttpConnect(session.value, host, parts.nPort, 0);
    Handle request;
    if (connection.value)
        request.value = WinHttpOpenRequest(connection.value, method, urlPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    const wchar_t* headers = L"Content-Type: application/json\r\n";
    if (!request.value
        || !WinHttpSendRequest(request.value, body.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers, body.empty() ? 0 : static_cast<DWORD>(-1L),
            body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0)
        || !WinHttpReceiveResponse(request.value, nullptr)) {
        error = "Ollama isn't running (nothing answered at " + util::toUTF8(endpoint()) + ").";
        return false;
    }
    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (status)
        *status = static_cast<int>(code);
    std::string pending;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.value, &available)) {
            error = "The connection to Ollama broke off.";
            return false;
        }
        if (!available)
            break;
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request.value, chunk.data(), available, &read)) {
            error = "The connection to Ollama broke off.";
            return false;
        }
        chunk.resize(read);
        if (!onLine) {
            collected->append(chunk);
            if (collected->size() > 16 * 1024 * 1024)
                break;
            continue;
        }
        pending += chunk;
        size_t newline;
        while ((newline = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            if (!line.empty() && !onLine(line))
                return true;
        }
    }
    if (onLine && !pending.empty())
        onLine(pending);
    return true;
}

// ---- Chats ------------------------------------------------------------------------------

std::mutex g_chatLock;
std::map<int, std::shared_ptr<std::atomic<bool>>> g_cancelled;
int g_nextChat = 1;

// ---- Downloading a model ----------------------------------------------------------------

struct Pull {
    bool active { false };
    std::string name, status, error;
    uint64_t completed { 0 }, total { 0 };
};
std::mutex g_pullLock;
Pull g_pull;

void startPull(const std::string& name)
{
    {
        std::lock_guard<std::mutex> lock(g_pullLock);
        if (g_pull.active)
            return;
        g_pull = Pull();
        g_pull.active = true;
        g_pull.name = name;
        g_pull.status = "Starting";
    }
    std::thread([name] {
        std::string error;
        int status = 0;
        bool ok = requestOllama(L"POST", L"/api/pull", "{\"model\":" + json::quote(name) + ",\"stream\":true}", [](const std::string& line) {
            json::Value value;
            if (!json::parse(line, value))
                return true;
            std::lock_guard<std::mutex> lock(g_pullLock);
            if (value.has("error")) {
                g_pull.error = value["error"].asString();
                return false;
            }
            g_pull.status = value["status"].asString();
            if (value.has("total")) {
                g_pull.total = static_cast<uint64_t>(value["total"].asNumber());
                g_pull.completed = static_cast<uint64_t>(value["completed"].asNumber());
            }
            return true;
        }, nullptr, &status, error, 3600000);
        std::lock_guard<std::mutex> lock(g_pullLock);
        g_pull.active = false;
        if (!ok)
            g_pull.error = error;
        else if (status >= 400 && g_pull.error.empty())
            g_pull.error = "Ollama couldn't download it (" + std::to_string(status) + ").";
        if (g_pull.error.empty())
            g_pull.status = "success";
    }).detach();
}

std::string pullJSON()
{
    std::lock_guard<std::mutex> lock(g_pullLock);
    if (g_pull.name.empty())
        return "null";
    return "{\"name\":" + json::quote(g_pull.name) + ",\"active\":" + (g_pull.active ? "true" : "false") + ",\"status\":" + json::quote(g_pull.status)
        + ",\"error\":" + json::quote(g_pull.error) + ",\"completed\":" + std::to_string(g_pull.completed) + ",\"total\":" + std::to_string(g_pull.total) + "}";
}

// The models Ollama has, or why there aren't any.
std::string modelsJSON()
{
    std::string body, error;
    int status = 0;
    if (!requestOllama(L"GET", L"/api/tags", { }, nullptr, &body, &status, error, 5000))
        return "{\"running\":false,\"error\":" + json::quote(error) + ",\"models\":[]}";
    json::Value root;
    std::string list = "[";
    if (json::parse(body, root)) {
        for (auto& model : root["models"].items()) {
            std::string name = model["name"].asString();
            if (name.empty())
                continue;
            list += std::string(list.size() > 1 ? "," : "") + "{\"name\":" + json::quote(name) + ",\"size\":" + std::to_string(static_cast<uint64_t>(model["size"].asNumber())) + "}";
        }
    }
    return "{\"running\":true,\"error\":\"\",\"models\":" + list + "]}";
}

// ---- Starting Ollama -------------------------------------------------------------------

std::atomic<int> g_ollamaState { 0 }; // 0 not tried, 1 already running, 2 started by Prism, 3 not found, 4 couldn't start
HANDLE g_ollamaJob = nullptr;

bool startsWithPrism()
{
    return util::readSetting(L"AssistantStartOllama", L"1") == L"1";
}

bool localEndpoint()
{
    std::wstring value = endpoint();
    for (auto* host : { L"http://127.0.0.1", L"http://localhost", L"http://[::1]" }) {
        size_t length = wcslen(host);
        if (value.compare(0, length, host) == 0 && (value.size() == length || value[length] == L':' || value[length] == L'/'))
            return true;
    }
    return false;
}

bool ollamaAnswers()
{
    std::string body, error;
    int status = 0;
    return requestOllama(L"GET", L"/api/version", { }, nullptr, &body, &status, error, 2000) && status == 200;
}

// Where Ollama's installer puts it, or on PATH.
std::wstring findOllama()
{
    wchar_t buffer[MAX_PATH] = { };
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    if (length && length < MAX_PATH) {
        std::wstring path = std::wstring(buffer) + L"\\Programs\\Ollama\\ollama.exe";
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
            return path;
    }
    if (SearchPathW(nullptr, L"ollama.exe", nullptr, MAX_PATH, buffer, nullptr))
        return buffer;
    return { };
}

void startOllama()
{
    if (!enabled() || !startsWithPrism() || !localEndpoint())
        return;
    if (ollamaAnswers()) {
        g_ollamaState = 1; // the user's own Ollama (its tray app, a service, ...): left alone
        return;
    }
    std::wstring exe = findOllama();
    if (exe.empty()) {
        g_ollamaState = 3;
        return;
    }
    // Everything Ollama starts (its model runners too) is in the job, and
    // the job ends when Prism's last handle to it closes.
    g_ollamaJob = CreateJobObjectW(nullptr, nullptr);
    if (g_ollamaJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { };
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_ollamaJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    std::wstring command = L"\"" + exe + L"\" serve";
    // The address in Settings, when it isn't Ollama's usual one.
    std::wstring host = endpoint().substr(7);
    if (host != L"127.0.0.1:11434" && host != L"localhost:11434")
        SetEnvironmentVariableW(L"OLLAMA_HOST", host.c_str());
    STARTUPINFOW startup = { sizeof(startup) };
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process = { };
    std::wstring folder = exe.substr(0, exe.find_last_of(L'\\'));
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.c_str(), &startup, &process)) {
        g_ollamaState = 4;
        return;
    }
    if (g_ollamaJob)
        AssignProcessToJobObject(g_ollamaJob, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    g_ollamaState = 2;
}

std::string suggestionsJSON()
{
    std::string json = "[";
    for (auto& s : kSuggestions) {
        json += std::string(json.size() > 1 ? "," : "") + "{\"name\":" + json::quote(s.name) + ",\"size\":" + json::quote(s.size) + ",\"fits\":" + json::quote(s.fits)
            + ",\"note\":" + json::quote(s.note) + "}";
    }
    return json + "]";
}

} // namespace

void initialize()
{
    std::thread(startOllama).detach();
}

bool enabled()
{
    return util::readSetting(L"AssistantEnabled", L"1") == L"1";
}

bool chatEnabled()
{
    return enabled() && util::readSetting(L"AssistantChat", L"1") == L"1";
}

std::string model()
{
    return util::toUTF8(util::readSetting(L"AssistantModel", L""));
}

// ---- Web search -------------------------------------------------------------------------

namespace {

const wchar_t kBrowserAgent[] = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15";

struct ReadableEngine {
    const char* id;
    const wchar_t* name;
    const wchar_t* url; // %s = the query
};
// Engines whose results pages Prism can read without running them.
const ReadableEngine kReadableEngines[] = {
    { "duckduckgo", L"DuckDuckGo", L"https://html.duckduckgo.com/html/?q=%s" },
    { "brave", L"Brave Search", L"https://search.brave.com/search?q=%s" },
    { "startpage", L"Startpage", L"https://www.startpage.com/do/search?q=%s" },
    { "bing", L"Bing", L"https://www.bing.com/search?q=%s" },
};

const ReadableEngine& engineFor(const std::string& requested)
{
    std::string id = requested.empty() ? util::toUTF8(settings::searchEngine()) : requested;
    for (auto& engine : kReadableEngines) {
        if (id == engine.id)
            return engine;
    }
    return kReadableEngines[0];
}

std::wstring encodeQuery(const std::string& query)
{
    static const char hex[] = "0123456789ABCDEF";
    std::wstring out;
    for (unsigned char c : query) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            out += static_cast<wchar_t>(c);
        else if (c == ' ')
            out += L'+';
        else {
            out += L'%';
            out += static_cast<wchar_t>(hex[c >> 4]);
            out += static_cast<wchar_t>(hex[c & 15]);
        }
    }
    return out;
}

// Only pages on the public web: never this computer or the local network,
// whatever a search result links to.
bool isPublicWebAddress(const std::wstring& url)
{
    URL_COMPONENTS parts = { sizeof(parts) };
    wchar_t host[256] = { };
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return false;
    if (parts.nScheme != INTERNET_SCHEME_HTTPS && parts.nScheme != INTERNET_SCHEME_HTTP)
        return false;
    std::wstring name = host;
    for (auto& c : name)
        c = towlower(c);
    if (name.empty() || name.find(L'.') == std::wstring::npos || name.front() == L'[')
        return false;
    auto endsWith = [&](const wchar_t* suffix) {
        size_t length = wcslen(suffix);
        return name.size() >= length && name.compare(name.size() - length, length, suffix) == 0;
    };
    if (name == L"localhost" || endsWith(L".localhost") || endsWith(L".local") || endsWith(L".lan") || endsWith(L".internal") || endsWith(L".home.arpa"))
        return false;
    // Addresses written as numbers: only public ones.
    unsigned a, b, c, d;
    wchar_t rest;
    if (swscanf_s(name.c_str(), L"%u.%u.%u.%u%c", &a, &b, &c, &d, &rest, 1) == 4) {
        if (a == 0 || a == 10 || a == 127 || a >= 224 || (a == 169 && b == 254) || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 100 && b >= 64 && b <= 127))
            return false;
    }
    return true;
}

void fetchOnThread(std::wstring url, std::string engine, std::function<void(WebPage)> done)
{
    auto shared = std::make_shared<std::function<void(WebPage)>>(std::move(done));
    std::thread([url, engine, shared] {
        WebPage page;
        page.engine = engine;
        page.url = util::toUTF8(url);
        if (!isPublicWebAddress(url)) {
            page.error = "Not a public web address.";
        } else {
            http::Request request;
            request.url = url;
            request.userAgent = kBrowserAgent;
            request.headers.push_back({ L"Accept", L"text/html,application/xhtml+xml" });
            request.headers.push_back({ L"Accept-Language", L"en;q=0.8, *;q=0.5" });
            http::Response response;
            std::wstring error;
            if (http::request(request, response, error, 3 * 1024 * 1024)) {
                page.status = response.status;
                page.url = util::toUTF8(response.url.empty() ? url : response.url);
                page.html = std::move(response.body);
                if (page.html.size() > 1024 * 1024)
                    page.html.resize(1024 * 1024);
                // Valid UTF-8 only (bad bytes become U+FFFD), or the panel
                // couldn't be handed the page at all.
                int wide = MultiByteToWideChar(CP_UTF8, 0, page.html.data(), static_cast<int>(page.html.size()), nullptr, 0);
                std::wstring text(wide, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, page.html.data(), static_cast<int>(page.html.size()), text.data(), wide);
                page.html = util::toUTF8(text);
            } else {
                page.error = util::toUTF8(error);
            }
        }
        util::postToMainThread([shared, page = std::move(page)]() mutable { (*shared)(std::move(page)); });
    }).detach();
}

} // namespace

bool webSearchEnabled()
{
    return util::readSetting(L"AssistantWebSearch", L"1") == L"1";
}

bool webSearchOn()
{
    return webSearchEnabled() && util::readSetting(L"AssistantWebSearchOn", L"0") == L"1";
}

void setWebSearchOn(bool on)
{
    util::writeSetting(L"AssistantWebSearchOn", on ? L"1" : L"0");
}

std::wstring searchEngineName()
{
    return engineFor({ }).name;
}

void webSearch(const std::string& query, const std::string& engine, std::function<void(WebPage)> done)
{
    const ReadableEngine& chosen = engineFor(engine);
    std::wstring url = chosen.url;
    url.replace(url.find(L"%s"), 2, encodeQuery(query.substr(0, 300)));
    fetchOnThread(url, chosen.id, std::move(done));
}

void webFetch(const std::string& url, std::function<void(WebPage)> done)
{
    fetchOnThread(util::fromUTF8(url.substr(0, 4000)), { }, std::move(done));
}

int chat(const std::string& messagesJSON, Callbacks callbacks)
{
    int id;
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard<std::mutex> lock(g_chatLock);
        id = g_nextChat++;
        g_cancelled[id] = cancelled;
    }
    std::string name = model();
    auto shared = std::make_shared<Callbacks>(std::move(callbacks));
    if (name.empty()) {
        {
            std::lock_guard<std::mutex> lock(g_chatLock);
            g_cancelled.erase(id);
        }
        util::postToMainThread([shared] { shared->onDone("Choose a model in Settings > Assistant first."); });
        return id;
    }
    // A long page needs more than Ollama's default context.
    std::string body = "{\"model\":" + json::quote(name) + ",\"messages\":" + messagesJSON + ",\"stream\":true,\"keep_alive\":\"10m\",\"options\":{\"num_ctx\":8192}}";
    std::thread([id, body, shared, cancelled] {
        std::string error, serverError;
        int status = 0;
        bool thinkingShown = false;
        bool ok = requestOllama(L"POST", L"/api/chat", body, [&](const std::string& line) {
            if (cancelled->load())
                return false;
            json::Value value;
            if (!json::parse(line, value))
                return true;
            if (value.has("error")) {
                serverError = value["error"].asString();
                return false;
            }
            std::string text = value["message"]["content"].asString();
            if (!text.empty()) {
                util::postToMainThread([shared, text] { shared->onText(text); });
            } else if (!thinkingShown && !value["message"]["thinking"].asString().empty()) {
                thinkingShown = true;
                util::postToMainThread([shared] {
                    if (shared->onThinking)
                        shared->onThinking();
                });
            }
            return !value["done"].asBool();
        }, nullptr, &status, error);
        std::string result;
        if (!ok)
            result = error;
        else if (!serverError.empty())
            result = status == 404 ? "Ollama doesn't have this model. Download it in Settings > Assistant." : "Ollama: " + serverError;
        if (cancelled->load())
            result.clear();
        {
            std::lock_guard<std::mutex> lock(g_chatLock);
            g_cancelled.erase(id);
        }
        util::postToMainThread([shared, result] { shared->onDone(result); });
    }).detach();
    return id;
}

void cancel(int id)
{
    std::lock_guard<std::mutex> lock(g_chatLock);
    auto found = g_cancelled.find(id);
    if (found != g_cancelled.end())
        found->second->store(true);
}

std::string handleCommand(const std::wstring& command, const std::wstring& argument)
{
    std::string arg = util::toUTF8(argument);
    if (command == L"get") {
        return "{\"enabled\":" + std::string(enabled() ? "true" : "false") + ",\"chat\":" + (chatEnabled() ? "true" : "false")
            + ",\"startOllama\":" + (startsWithPrism() ? "true" : "false")
            + ",\"webSearch\":" + (webSearchEnabled() ? "true" : "false") + ",\"searchEngine\":" + json::quote(util::toUTF8(searchEngineName()))
            + ",\"searchEngineChosen\":" + json::quote(util::toUTF8(settings::searchEngine())) + ",\"ollamaState\":" + std::to_string(g_ollamaState.load())
            + ",\"endpoint\":" + json::quote(util::toUTF8(endpoint())) + ",\"model\":" + json::quote(model())
            + ",\"suggestions\":" + suggestionsJSON() + ",\"pull\":" + pullJSON() + "}";
    }
    if (command == L"models")
        return modelsJSON();
    if (command == L"pullStatus")
        return pullJSON();
    if (command == L"pull") {
        if (!arg.empty() && arg.size() < 200 && arg.find_first_of(" \"\\\n") == std::string::npos)
            startPull(arg);
        return pullJSON();
    }
    if (command == L"set") {
        size_t newline = arg.find('\n');
        std::string key = arg.substr(0, newline), value = newline == std::string::npos ? std::string() : arg.substr(newline + 1);
        if (key == "enabled" && (value == "0" || value == "1"))
            util::writeSetting(L"AssistantEnabled", util::fromUTF8(value));
        else if (key == "chat" && (value == "0" || value == "1"))
            util::writeSetting(L"AssistantChat", util::fromUTF8(value));
        else if (key == "webSearch" && (value == "0" || value == "1"))
            util::writeSetting(L"AssistantWebSearch", util::fromUTF8(value));
        else if (key == "startOllama" && (value == "0" || value == "1")) {
            util::writeSetting(L"AssistantStartOllama", util::fromUTF8(value));
            if (value == "1" && g_ollamaState != 2)
                std::thread(startOllama).detach();
        }
        else if (key == "model" && value.size() < 200)
            util::writeSetting(L"AssistantModel", util::fromUTF8(value));
        else if (key == "endpoint" && value.size() < 300 && (value.rfind("http://", 0) == 0 || value.rfind("https://", 0) == 0))
            util::writeSetting(L"AssistantEndpoint", util::fromUTF8(value));
        else if (key == "endpoint" && value.empty())
            util::writeSetting(L"AssistantEndpoint", L"http://127.0.0.1:11434");
        return handleCommand(L"get", L"");
    }
    return "null";
}

} // namespace assistant
