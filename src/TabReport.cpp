// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "TabReport.h"

#include "Json.h"
#include "Util.h"
#include "Version.h"

#include <dbghelp.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <urlmon.h>

#include <algorithm>
#include <filesystem>
#include <thread>
#include <vector>

using namespace wk;
namespace fs = std::filesystem;

namespace tabreport {

namespace {

struct BuildInfo {
    std::string tag;  // the release this WebKit came from ("" for older builds)
    std::string repo; // "owner/name"
    std::string webkit;
};

BuildInfo buildInfo()
{
    BuildInfo info;
    json::Value root;
    if (json::parse(util::readFile(util::exeDirectory() + L"\\prism-webkit.json", 1024 * 1024), root) && root.isObject()) {
        info.tag = root["tag"].asString();
        info.repo = root["repo"].asString();
        info.webkit = root["webkit"].asString();
    }
    // Only plain names go into a URL and a folder name.
    auto safe = [](const std::string& text, bool slash) {
        return text.find_first_not_of(slash ? "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_./" : "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == std::string::npos
            && text.find("..") == std::string::npos;
    };
    if (!safe(info.tag, false) || !safe(info.repo, true) || std::count(info.repo.begin(), info.repo.end(), '/') != 1)
        info.tag.clear();
    return info;
}

std::wstring symbolsDir(const BuildInfo& info)
{
    return util::dataDirectory() + L"\\symbols\\" + util::fromUTF8(info.tag);
}

bool haveSymbols(const BuildInfo& info)
{
    std::error_code error;
    return !info.tag.empty() && fs::exists(symbolsDir(info) + L"\\WebKit2.pdb", error);
}

// The release's webkit-win64-symbols.zip into <data>\symbols\<tag>. On a
// background thread.
std::wstring downloadSymbols(const BuildInfo& info)
{
    std::wstring dir = symbolsDir(info);
    util::ensureDirectory(dir);
    std::wstring url = L"https://github.com/" + util::fromUTF8(info.repo) + L"/releases/download/" + util::fromUTF8(info.tag) + L"/webkit-win64-symbols.zip";
    std::wstring zip = dir + L"\\symbols.zip";
    HRESULT result = URLDownloadToFileW(nullptr, url.c_str(), zip.c_str(), 0, nullptr);
    if (FAILED(result))
        return L"WebKit's symbols couldn't be downloaded (this WebKit build may not have them).";
    wchar_t system[MAX_PATH] = { };
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(system) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + dir + L"\"";
    STARTUPINFOW startup = { sizeof(startup) };
    PROCESS_INFORMATION process = { };
    bool ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (ok) {
        WaitForSingleObject(process.hProcess, 10 * 60 * 1000);
        DWORD code = 1;
        GetExitCodeProcess(process.hProcess, &code);
        ok = code == 0;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    DeleteFileW(zip.c_str());
    return ok ? std::wstring() : L"WebKit's symbols couldn't be unpacked.";
}

using GetThreadDescriptionFunction = HRESULT(WINAPI*)(HANDLE, PWSTR*);

std::wstring threadName(HANDLE thread)
{
    static auto get = reinterpret_cast<GetThreadDescriptionFunction>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    if (!get)
        return { };
    PWSTR name = nullptr;
    if (FAILED(get(thread, &name)) || !name)
        return { };
    std::wstring result = name;
    LocalFree(name);
    return result;
}

struct Thread {
    DWORD id { 0 };
    std::wstring name;
    std::vector<DWORD64> frames;
    std::wstring error;
};

std::string hex(DWORD64 value)
{
    char text[32];
    snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

// Every thread's call stack. Each thread is stopped only while its stack is
// read; names are looked up afterwards.
std::string describeProcess(DWORD pid, const char* label, const std::wstring& searchPath)
{
    std::string text = std::string("==== ") + label + " (process " + std::to_string(pid) + ") ====\n";
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process)
        return text + "Couldn't open it (error " + std::to_string(GetLastError()) + ").\n\n";
    if (!SymInitializeW(process, searchPath.c_str(), TRUE)) {
        CloseHandle(process);
        return text + "Couldn't read its modules.\n\n";
    }

    std::vector<Thread> threads;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry = { sizeof(entry) };
    if (snapshot != INVALID_HANDLE_VALUE && Thread32First(snapshot, &entry)) {
        do {
            if (entry.th32OwnerProcessID != pid)
                continue;
            Thread info;
            info.id = entry.th32ThreadID;
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
            if (!thread) {
                info.error = L"couldn't open it";
                threads.push_back(std::move(info));
                continue;
            }
            info.name = threadName(thread);
            if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
                CONTEXT context = { };
                context.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(thread, &context)) {
                    STACKFRAME64 frame = { };
                    frame.AddrPC.Offset = context.Rip;
                    frame.AddrPC.Mode = AddrModeFlat;
                    frame.AddrFrame.Offset = context.Rbp;
                    frame.AddrFrame.Mode = AddrModeFlat;
                    frame.AddrStack.Offset = context.Rsp;
                    frame.AddrStack.Mode = AddrModeFlat;
                    for (int i = 0; i < 80; i++) {
                        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !frame.AddrPC.Offset)
                            break;
                        info.frames.push_back(frame.AddrPC.Offset);
                    }
                } else {
                    info.error = L"couldn't read its registers";
                }
                ResumeThread(thread);
            } else {
                info.error = L"couldn't stop it";
            }
            CloseHandle(thread);
            threads.push_back(std::move(info));
        } while (Thread32Next(snapshot, &entry));
    }
    if (snapshot != INVALID_HANDLE_VALUE)
        CloseHandle(snapshot);

    alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)];
    for (auto& thread : threads) {
        text += "Thread " + std::to_string(thread.id);
        if (!thread.name.empty())
            text += " \"" + util::toUTF8(thread.name) + "\"";
        if (!thread.error.empty())
            text += ": " + util::toUTF8(thread.error);
        text += "\n";
        for (size_t i = 0; i < thread.frames.size(); i++) {
            DWORD64 address = thread.frames[i];
            // Return addresses point after the call; look up the call itself.
            DWORD64 lookup = i ? address - 1 : address;
            std::string line = "  #" + std::to_string(i) + " ";
            IMAGEHLP_MODULEW64 module = { };
            module.SizeOfStruct = sizeof(module);
            if (SymGetModuleInfoW64(process, lookup, &module))
                line += util::toUTF8(module.ModuleName) + "+" + hex(address - module.BaseOfImage);
            else
                line += hex(address);
            auto* symbol = reinterpret_cast<SYMBOL_INFOW*>(buffer);
            memset(buffer, 0, sizeof(buffer));
            symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
            symbol->MaxNameLen = 512;
            DWORD64 displacement = 0;
            if (SymFromAddrW(process, lookup, &displacement, symbol)) {
                line += "  " + util::toUTF8(symbol->Name) + "+" + hex(displacement);
                IMAGEHLP_LINEW64 source = { };
                source.SizeOfStruct = sizeof(source);
                DWORD column = 0;
                if (SymGetLineFromAddrW64(process, lookup, &column, &source) && source.FileName)
                    line += "  (" + util::toUTF8(fs::path(source.FileName).filename().wstring()) + ":" + std::to_string(source.LineNumber) + ")";
            }
            text += line + "\n";
        }
    }

    // Which symbols each WebKit module got.
    text += "Modules:\n";
    std::pair<HANDLE, std::string*> modules(process, &text);
    SymEnumerateModulesW64(process, [](PCWSTR name, DWORD64 base, PVOID context) -> BOOL {
        auto* out = static_cast<std::pair<HANDLE, std::string*>*>(context);
        IMAGEHLP_MODULEW64 module = { };
        module.SizeOfStruct = sizeof(module);
        std::wstring lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
        if (lower.find(L"webkit") == std::wstring::npos && lower.find(L"javascriptcore") == std::wstring::npos && lower.find(L"gst") == std::wstring::npos)
            return TRUE;
        if (SymGetModuleInfoW64(out->first, base, &module)) {
            const char* kind = module.SymType == SymPdb ? "symbols" : module.SymType == SymExport ? "exports only" : module.SymType == SymDeferred ? "not loaded" : "none";
            *out->second += "  " + util::toUTF8(name) + " at " + hex(base) + ": " + kind + "\n";
        }
        return TRUE;
    }, &modules);
    text += "\n";

    SymCleanup(process);
    CloseHandle(process);
    return text;
}

// A small dump (threads and stacks) for when the text isn't enough.
void writeDump(DWORD pid, const std::wstring& path)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process)
        return;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MiniDumpWriteDump(process, pid, file, static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules), nullptr, nullptr, nullptr);
        CloseHandle(file);
    }
    CloseHandle(process);
}

std::wstring timestamp()
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t text[32];
    swprintf(text, 32, L"%04u%02u%02u-%02u%02u%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    return text;
}

bool g_busy = false;

} // namespace

void save(WKPageRef page, const std::wstring& title, const std::wstring& url, HWND owner)
{
    if (g_busy) {
        MessageBoxW(owner, L"Prism is still writing the previous report.", L"Report about this tab", MB_OK | MB_ICONINFORMATION);
        return;
    }
    DWORD web = WKPageGetProcessIdentifier ? static_cast<DWORD>(WKPageGetProcessIdentifier(page)) : 0;
    DWORD gpu = WKPageGetGPUProcessIdentifier ? static_cast<DWORD>(WKPageGetGPUProcessIdentifier(page)) : 0;
    if (!web) {
        MessageBoxW(owner, L"This WebKit build can't say which process shows the tab.", L"Report about this tab", MB_OK | MB_ICONINFORMATION);
        return;
    }

    BuildInfo info = buildInfo();
    bool download = false;
    if (!info.tag.empty() && !haveSymbols(info)) {
        int answer = MessageBoxW(owner,
            L"Prism can download WebKit's debugging symbols for this WebKit build from GitHub, so the report names the functions "
            L"instead of only giving addresses. That's a few hundred MB, once per WebKit build.\n\nDownload them?",
            L"Report about this tab", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDCANCEL)
            return;
        download = answer == IDYES;
    }

    g_busy = true;
    std::string header = "Prism " PRISM_VERSION_STRING " tab report\n";
    header += "WebKit: " + (info.webkit.empty() ? std::string("unknown") : info.webkit) + (info.tag.empty() ? "" : " (" + info.tag + ")") + "\n";
    header += "Tab: " + util::toUTF8(title) + "\n" + "Address: " + util::toUTF8(url) + "\n";
    for (const wchar_t* name : { L"GST_PLUGIN_FEATURE_RANK", L"WEBKIT_GST_VIDEO_DECODING_LIMIT", L"WEBKIT_WC_VIDEO_LAYER" }) {
        wchar_t value[1024] = { };
        if (GetEnvironmentVariableW(name, value, 1024))
            header += util::toUTF8(name) + "=" + util::toUTF8(value) + "\n";
    }
    if (download)
        MessageBoxW(owner, L"Downloading WebKit's symbols. The report opens in Explorer when it's ready (this can take a few minutes).", L"Report about this tab", MB_OK | MB_ICONINFORMATION);

    std::thread([web, gpu, info, download, header] {
        std::string text = header;
        if (download) {
            std::wstring error = downloadSymbols(info);
            if (!error.empty())
                text += util::toUTF8(error) + "\n";
        }
        // The page is captured as it is now (after a download, as it is then).
        text += "Captured: " + util::toUTF8(timestamp()) + "\n\n";
        std::wstring searchPath = (haveSymbols(info) ? symbolsDir(info) + L";" : std::wstring()) + util::exeDirectory();
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
        std::wstring dir = util::dataDirectory() + L"\\reports";
        util::ensureDirectory(dir);
        std::wstring stamp = timestamp();
        writeDump(web, dir + L"\\page-" + stamp + L".dmp");
        text += describeProcess(web, "Page process", searchPath);
        if (gpu)
            text += describeProcess(gpu, "GPU process", searchPath);
        std::wstring path = dir + L"\\tab-report-" + stamp + L".txt";
        util::writeFileAtomically(path, text);
        util::postToMainThread([path] {
            g_busy = false;
            std::wstring arguments = L"/select,\"" + path + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
        });
    }).detach();
}

} // namespace tabreport
