// Runs from the installer's temporary directory, never from the runtime being replaced.
#include <windows.h>
#include <RestartManager.h>
#include <psapi.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};
std::ofstream logFile;
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}
void log(const std::string& message) { if (logFile) { logFile << message << '\n'; logFile.flush(); } }
std::wstring lower(std::wstring text) {
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}
std::wstring imageName(HANDLE process) {
    std::wstring name(32768, L'\0'); DWORD size = static_cast<DWORD>(name.size());
    if (!QueryFullProcessImageNameW(process, 0, name.data(), &size)) return {};
    name.resize(size); return name;
}
FILETIME startTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) throw std::runtime_error("Cannot verify process creation time");
    return created;
}
bool sameTime(const FILETIME& a, const FILETIME& b) {
    return a.dwHighDateTime == b.dwHighDateTime && a.dwLowDateTime == b.dwLowDateTime;
}
std::wstring canonicalPath(const fs::path& path) {
    return fs::weakly_canonical(fs::absolute(path)).wstring();
}
std::wstring targetPrefix;
bool inside(const std::wstring& path) {
    const auto normalized = lower(path);
    return normalized.size() > targetPrefix.size() && normalized.compare(0, targetPrefix.size(), targetPrefix) == 0;
}
std::set<DWORD> protectedPids;
std::set<std::wstring> protectedImages;
void protectInstallerTree() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) throw std::runtime_error("Cannot inspect installer process ancestry");
    std::map<DWORD, DWORD> parents;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.value, &entry)) throw std::runtime_error("Cannot inspect installer process ancestry");
    do { parents[entry.th32ProcessID] = entry.th32ParentProcessID; } while (Process32NextW(snapshot.value, &entry));
    DWORD pid = GetCurrentProcessId();
    while (pid && protectedPids.insert(pid).second) {
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (process) protectedImages.insert(lower(imageName(process.value)));
        auto it = parents.find(pid); if (it == parents.end()) break;
        pid = it->second;
    }
}

bool sameUser(HANDLE process) {
    Handle ownToken, otherToken;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &ownToken.value) ||
        !OpenProcessToken(process, TOKEN_QUERY, &otherToken.value)) return false;
    DWORD a = 0, b = 0;
    GetTokenInformation(ownToken.value, TokenUser, nullptr, 0, &a);
    GetTokenInformation(otherToken.value, TokenUser, nullptr, 0, &b);
    std::vector<BYTE> first(a), second(b);
    return a && b && GetTokenInformation(ownToken.value, TokenUser, first.data(), a, &a) &&
        GetTokenInformation(otherToken.value, TokenUser, second.data(), b, &b) &&
        EqualSid(reinterpret_cast<TOKEN_USER*>(first.data())->User.Sid, reinterpret_cast<TOKEN_USER*>(second.data())->User.Sid);
}
bool safeProcess(DWORD pid, HANDLE process) {
    if (pid <= 4 || protectedPids.count(pid)) return false;
    DWORD ownSession = 0, session = 0; BOOL critical = TRUE;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &ownSession) || !ProcessIdToSessionId(pid, &session) || session != ownSession)
        return false;
    if (!IsProcessCritical(process, &critical) || critical || !sameUser(process)) return false;
    const auto name = lower(fs::path(imageName(process)).filename().wstring());
    static const std::set<std::wstring> system = {L"csrss.exe", L"wininit.exe", L"smss.exe", L"services.exe", L"lsass.exe",
        L"svchost.exe", L"winlogon.exe", L"dwm.exe", L"explorer.exe", L"msmpeng.exe", L"registry"};
    return !name.empty() && !system.count(name);
}
struct Process { DWORD pid; FILETIME created; std::wstring image; };
using Processes = std::map<DWORD, Process>;
void addProcess(Processes& result, DWORD pid, const FILETIME* expected = nullptr) {
    if (protectedPids.count(pid)) return;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!process) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) return;
        throw std::runtime_error("Cannot inspect a process holding installation files: " + std::to_string(pid));
    }
    if (WaitForSingleObject(process.value, 0) == WAIT_OBJECT_0) return;
    const auto created = startTime(process.value);
    if (expected && !sameTime(created, *expected)) return;
    result[pid] = {pid, created, imageName(process.value)};
}
bool pythonModuleInside(DWORD pid, const std::wstring& image) {
    const auto name = lower(fs::path(image).filename().wstring());
    if (name != L"python.exe" && name != L"pythonw.exe") return false;
    Handle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!process) return false; // Restart Manager also finds inaccessible file users.
    std::vector<HMODULE> modules(1024); DWORD needed = 0;
    if (!EnumProcessModulesEx(process.value, modules.data(), static_cast<DWORD>(modules.size() * sizeof(HMODULE)), &needed, LIST_MODULES_ALL)) return false;
    if (needed > modules.size() * sizeof(HMODULE)) {
        modules.resize(needed / sizeof(HMODULE));
        if (!EnumProcessModulesEx(process.value, modules.data(), needed, &needed, LIST_MODULES_ALL)) return false;
    }
    const auto count = std::min(modules.size(), static_cast<size_t>(needed / sizeof(HMODULE)));
    for (size_t i = 0; i < count; ++i) {
        std::wstring file(32768, L'\0');
        const auto size = GetModuleFileNameExW(process.value, modules[i], file.data(), static_cast<DWORD>(file.size()));
        if (size) { file.resize(size); if (inside(file)) return true; }
    }
    return false;
}
std::vector<std::wstring> filesIn(const fs::path& directory) {
    std::vector<std::wstring> files;
    if (!fs::exists(directory)) return files;
    for (fs::recursive_directory_iterator it(directory), end; it != end; ++it) {
        const auto attributes = GetFileAttributesW(it->path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) continue;
            throw std::runtime_error("Cannot inspect installation files");
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            if (attributes & FILE_ATTRIBUTE_DIRECTORY) it.disable_recursion_pending();
            continue; // Never register resources outside the selected directory through a link.
        }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) && !protectedImages.count(lower(it->path().wstring())))
            files.push_back(it->path().wstring());
    }
    return files;
}
struct Resources {
    DWORD session = 0; bool active = false;
    explicit Resources(const std::vector<std::wstring>& files) {
        WCHAR key[CCH_RM_SESSION_KEY + 1]{};
        if (RmStartSession(&session, 0, key) != ERROR_SUCCESS) throw std::runtime_error("Cannot start Windows file-lock detection");
        active = true;
        try {
            for (size_t i = 0; i < files.size(); i += 128) {
                std::vector<LPCWSTR> names;
                for (size_t j = i; j < std::min(files.size(), i + 128); ++j) names.push_back(files[j].c_str());
                if (RmRegisterResources(session, static_cast<UINT>(names.size()), names.data(), 0, nullptr, 0, nullptr) != ERROR_SUCCESS)
                    throw std::runtime_error("Cannot register installation files for lock detection");
            }
        } catch (...) { RmEndSession(session); active = false; throw; }
    }
    ~Resources() { if (active) RmEndSession(session); }
    void collect(Processes& result) const {
        UINT needed = 0, count = 0; DWORD reason = 0;
        std::vector<RM_PROCESS_INFO> entries;
        for (int attempt = 0; attempt < 8; ++attempt) {
            count = static_cast<UINT>(entries.size());
            const auto status = RmGetList(session, &needed, &count, entries.empty() ? nullptr : entries.data(), &reason);
            if (status == ERROR_SUCCESS) {
                for (UINT i = 0; i < count; ++i) addProcess(result, entries[i].Process.dwProcessId, &entries[i].Process.ProcessStartTime);
                return;
            }
            if (status != ERROR_MORE_DATA || needed > 16384) throw std::runtime_error("Cannot enumerate installation file locks");
            entries.resize(needed);
        }
        throw std::runtime_error("Installation file users keep changing");
    }
};
Processes collect(const Resources& resources) {
    Processes result;
    std::vector<DWORD> ids(16384); DWORD bytes = 0;
    if (!EnumProcesses(ids.data(), static_cast<DWORD>(ids.size() * sizeof(DWORD)), &bytes) || bytes >= ids.size() * sizeof(DWORD))
        throw std::runtime_error("Cannot enumerate running installation processes");
    for (size_t i = 0; i < bytes / sizeof(DWORD); ++i) {
        if (!ids[i] || protectedPids.count(ids[i])) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ids[i]));
        if (!process) continue;
        const auto image = imageName(process.value);
        if (inside(image) || pythonModuleInside(ids[i], image)) addProcess(result, ids[i]);
    }
    resources.collect(result);
    for (const auto& [pid, process] : result) log("blocker pid=" + std::to_string(pid) + " image=" + utf8(process.image));
    return result;
}
std::wstring env(const WCHAR* name) {
    DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0'); GetEnvironmentVariableW(name, value.data(), size); value.resize(size - 1); return value;
}
std::wstring channelFor(const fs::path& data) {
    const auto input = utf8(lower(canonicalPath(data)));
    BCRYPT_ALG_HANDLE algorithm = nullptr; BYTE digest[32]{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    const auto status = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
        static_cast<ULONG>(input.size()), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) return {};
    std::wstring channel = L"\\\\.\\pipe\\Foldera-";
    const WCHAR hex[] = L"0123456789abcdef";
    for (size_t i = 0; i < 10; ++i) { channel += hex[digest[i] >> 4]; channel += hex[digest[i] & 15]; }
    return channel;
}
std::wstring commandLine(HANDLE process) {
    using NtQuery = LONG (NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    auto query = reinterpret_cast<NtQuery>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    ULONG bytes = 0;
    if (!query) return {};
    query(process, static_cast<PROCESSINFOCLASS>(60), nullptr, 0, &bytes);
    if (!bytes || bytes > 1024 * 1024) return {};
    std::vector<BYTE> buffer(bytes);
    if (query(process, static_cast<PROCESSINFOCLASS>(60), buffer.data(), bytes, &bytes) < 0) return {};
    const auto text = reinterpret_cast<UNICODE_STRING*>(buffer.data());
    return text->Buffer ? std::wstring(text->Buffer, text->Length / sizeof(WCHAR)) : std::wstring();
}
bool requestExit(const Process& expected) {
    const auto name = lower(fs::path(expected.image).filename().wstring());
    if (!inside(expected.image) || (name != L"ripo.exe" && name != L"foldera_cpp.exe")) return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, expected.pid));
    if (!process || !sameTime(startTime(process.value), expected.created)) return false;
    std::vector<fs::path> directories;
    if (!env(L"APPDATA").empty()) directories.emplace_back(fs::path(env(L"APPDATA")) / L"Foldera");
    if (!env(L"FOLDERA_DATA_DIR").empty()) directories.emplace_back(env(L"FOLDERA_DATA_DIR"));
    const auto command = commandLine(process.value); int count = 0;
    auto args = CommandLineToArgvW(command.c_str(), &count);
    if (args) {
        for (int i = 1; i + 1 < count; ++i) if (std::wstring(args[i]) == L"--data-dir") directories.emplace_back(args[i + 1]);
        for (int i = 1; i < count; ++i) {
            const std::wstring arg(args[i]);
            if (arg.rfind(L"--data-dir=", 0) == 0) directories.emplace_back(arg.substr(11));
        }
        LocalFree(args);
    }
    for (const auto& directory : directories) {
        const auto channel = channelFor(directory);
        if (channel.empty()) continue;
        Handle pipe(CreateFileW(channel.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
        ULONG server = 0;
        if (!pipe || !GetNamedPipeServerProcessId(pipe.value, &server) || server != expected.pid) continue;
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr)); OVERLAPPED operation{}; operation.hEvent = event.value;
        const char message[] = "{\"action\":\"restart\"}\n"; DWORD written = 0;
        bool sent = WriteFile(pipe.value, message, sizeof(message) - 1, &written, &operation) != FALSE;
        if (!sent && GetLastError() == ERROR_IO_PENDING) {
            sent = WaitForSingleObject(event.value, 2000) == WAIT_OBJECT_0 && GetOverlappedResult(pipe.value, &operation, &written, FALSE);
            if (!sent) { CancelIoEx(pipe.value, &operation); GetOverlappedResult(pipe.value, &operation, &written, TRUE); }
        }
        if (sent && written == sizeof(message) - 1) {
            // Keep the client connected until the server reads the shutdown request.
            // Closing immediately after WriteFile can discard a request in asynchronous IPC servers.
            ResetEvent(event.value); OVERLAPPED reply{}; reply.hEvent = event.value;
            char response[256]{}; DWORD received = 0;
            if (!ReadFile(pipe.value, response, sizeof(response), &received, &reply) && GetLastError() == ERROR_IO_PENDING) {
                if (WaitForSingleObject(event.value, 2000) != WAIT_OBJECT_0) CancelIoEx(pipe.value, &reply);
                GetOverlappedResult(pipe.value, &reply, &received, TRUE);
            }
            log("graceful-exit-request pid=" + std::to_string(expected.pid)); return true;
        }
    }
    return false;
}
bool terminate(const Process& expected) {
    // Request terminate access only AFTER the PID, image and creation time have been positively selected.
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, expected.pid));
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    if (WaitForSingleObject(process.value, 0) == WAIT_OBJECT_0 || !sameTime(startTime(process.value), expected.created)) return true;
    if (lower(imageName(process.value)) != lower(expected.image) || !safeProcess(expected.pid, process.value)) {
        log("refused-unsafe-process pid=" + std::to_string(expected.pid)); return false;
    }
    // Prevent the child from being marked critical between inspection and termination.
    BOOL critical = TRUE;
    if (!IsProcessCritical(process.value, &critical) || critical) return false;
    log("terminate-confirmed-blocker pid=" + std::to_string(expected.pid));
    if (!TerminateProcess(process.value, 0))
        log("terminate-race-or-error pid=" + std::to_string(expected.pid) + " error=" + std::to_string(GetLastError()));
    const auto ended = WaitForSingleObject(process.value, 10000) == WAIT_OBJECT_0;
    log(std::string(ended ? "process-exited pid=" : "process-exit-timeout pid=") + std::to_string(expected.pid));
    return ended;
}
bool writable(const std::vector<std::wstring>& files) {
    bool ready = true;
    for (const auto& file : files) {
        if (!fs::exists(file)) continue;
        Handle handle(CreateFileW(file.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!handle) {
            log("file-not-replaceable error=" + std::to_string(GetLastError()) + " path=" + utf8(file)); ready = false;
        }
    }
    return ready;
}
void validateTarget(const fs::path& target) {
    if (!target.is_absolute() || target == target.root_path() || !fs::is_directory(target))
        throw std::runtime_error("Unsafe installation directory");
    for (const auto& forbidden : {env(L"WINDIR"), env(L"USERPROFILE"), env(L"LOCALAPPDATA"), env(L"APPDATA")})
        if (!forbidden.empty() && lower(canonicalPath(target)) == lower(canonicalPath(forbidden))) throw std::runtime_error("Unsafe installation directory");
    for (auto directory = target; directory != directory.root_path(); directory = directory.parent_path()) {
        const auto attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) throw std::runtime_error("Linked installation directory");
    }
    if (fs::exists(target / L".git") || fs::exists(target / L"cpp/CMakeLists.txt")) throw std::runtime_error("Refusing to update a development checkout");
}
int wmain(int argc, WCHAR** argv) {
    if (argc != 4 || (std::wstring(argv[1]) != L"--check" && std::wstring(argv[1]) != L"--close")) return 20;
    logFile.open(fs::path(argv[3]), std::ios::binary | std::ios::trunc);
    try {
        auto target = fs::absolute(argv[2]).lexically_normal();
        // A new installation has no files or processes to release.
        if (!fs::exists(target)) { log("ready-new-directory"); return 0; }
        validateTarget(target); targetPrefix = lower(canonicalPath(target));
        if (targetPrefix.back() != L'\\') targetPrefix += L'\\';
        protectInstallerTree();
        auto files = filesIn(target); auto resources = std::make_unique<Resources>(files);
        auto blockers = collect(*resources);
        if (std::wstring(argv[1]) == L"--check") {
            // Inspection is also used by the uninstaller, which owns an exclusive lock on its .dat file.
            // Replacement probes belong to --close (installation), not the running-process check.
            const auto ready = blockers.empty(); log(ready ? "ready" : "blocked"); return ready ? 0 : 10;
        }
        std::vector<Process> requested;
        for (const auto& [pid, process] : blockers) if (requestExit(process)) requested.push_back(process);
        if (!requested.empty()) {
            const auto deadline = GetTickCount64() + 30000;
            while (GetTickCount64() < deadline) {
                bool alive = false;
                for (const auto& expected : requested) {
                    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, expected.pid));
                    if (process && sameTime(startTime(process.value), expected.created) && WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT) alive = true;
                }
                if (!alive) break;
                Sleep(100);
            }
        }
        // Re-scan after graceful shutdown and after termination, catching Python workers and venv redirectors.
        for (int attempt = 0; attempt < 6; ++attempt) {
            const auto currentFiles = filesIn(target);
            if (currentFiles != files) {
                files = currentFiles; resources = std::make_unique<Resources>(files);
            }
            blockers = collect(*resources);
            if (blockers.empty() && writable(files)) { log("ready"); return 0; }
            bool closed = true;
            for (const auto& [pid, process] : blockers) if (!terminate(process)) closed = false;
            if (!closed) { log("blocked-unreleased-process"); return 10; }
            Sleep(250);
        }
        log("blocked-unreleased-files"); return 10;
    } catch (const std::exception& error) { log(std::string("guard-error: ") + error.what()); return 20; }
}
