#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <wincrypt.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include <stdexcept>
#include "bundle_hash.hpp"
#include "../Mod/src/integration/HostCompatibility.hpp"
#pragma comment(lib, "advapi32.lib")

namespace {
struct Handle {
    HANDLE h{};
    explicit Handle(HANDLE value = nullptr) : h(value) {}
    ~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    Handle(const Handle&) = delete;
    operator HANDLE() const { return h; }
    bool valid() const { return h && h != INVALID_HANDLE_VALUE; }
};
[[noreturn]] void fail(const char* message) { throw std::runtime_error(message); }
void read(HANDLE process, const void* address, void* out, SIZE_T size) {
    SIZE_T got{};
    if (!ReadProcessMemory(process, address, out, size, &got) || got != size)
        fail("Cannot read the target process.");
}
struct Identity { std::wstring path; std::uintptr_t base{}; };
Identity identity(HANDLE process) {
    using Query = NTSTATUS(WINAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    PROCESS_BASIC_INFORMATION basic{};
    if (!query || query(process, ProcessBasicInformation, &basic, sizeof(basic), nullptr))
        fail("Cannot query the process PEB.");
    PEB peb{}; read(process, basic.PebBaseAddress, &peb, sizeof(peb));
    RTL_USER_PROCESS_PARAMETERS parameters{};
    read(process, peb.ProcessParameters, &parameters, sizeof(parameters));
    const auto length = parameters.ImagePathName.Length;
    if (!length || length % sizeof(wchar_t) || length > 65532) fail("Invalid process image path.");
    Identity result;
    result.path.resize(length / sizeof(wchar_t));
    read(process, parameters.ImagePathName.Buffer, result.path.data(), length);
    // Windows x64 PEB ImageBaseAddress, independent of the Minecraft layout.
    read(process, reinterpret_cast<const char*>(basic.PebBaseAddress) + 0x10, &result.base, sizeof(result.base));
    return result;
}
const wchar_t* basename(const std::wstring& path) {
    const auto pos = path.find_last_of(L"\\/");
    return path.c_str() + (pos == std::wstring::npos ? 0 : pos + 1);
}
std::vector<DWORD> game_processes() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.valid()) fail("Cannot enumerate Wine processes.");
    PROCESSENTRY32W entry{sizeof(entry)};
    std::vector<DWORD> result;
    if (Process32FirstW(snapshot, &entry)) do {
        // GDK can leave the snapshot name empty; the PEB still has the name.
        if (entry.szExeFile[0] && _wcsicmp(entry.szExeFile, L"Minecraft.Windows.exe")) continue;
        Handle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, entry.th32ProcessID));
        if (!process.valid()) continue;
        try { if (!_wcsicmp(basename(identity(process).path), L"Minecraft.Windows.exe")) result.push_back(entry.th32ProcessID); }
        catch (const std::exception&) { }
    } while (Process32NextW(snapshot, &entry));
    return result;
}
void validate_game(HANDLE process) {
    const auto image = identity(process);
    if (_wcsicmp(basename(image.path), L"Minecraft.Windows.exe")) fail("Target is not Minecraft.Windows.exe.");
    IMAGE_DOS_HEADER dos{}; read(process, reinterpret_cast<void*>(image.base), &dos, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 64 || dos.e_lfanew > 0x100000) fail("Invalid target DOS header.");
    IMAGE_NT_HEADERS64 nt{}; read(process, reinterpret_cast<void*>(image.base + dos.e_lfanew), &nt, sizeof(nt));
    if (!utility::integration::menu_host_headers(dos, nt)) fail("Unsupported Minecraft executable; run ghostor doctor.");
    std::printf("Target layout: %08lx / %08lx (%s)\n", nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage,
        utility::integration::supported_host_headers(dos, nt) ? "legacy native hooks, unverified on Linux" :
        "experimental reach, Ghost Hand, night-vision Fullbright, Criticals, AutoSprint and ArrayList");
}
std::uintptr_t module_base(DWORD pid, const wchar_t* name) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
    if (!snapshot.valid()) fail("Cannot enumerate target modules; refusing to inject.");
    MODULEENTRY32W entry{sizeof(entry)};
    if (!Module32FirstW(snapshot, &entry)) fail("Cannot read target module list; refusing to inject.");
    do {
        if (!_wcsicmp(entry.szModule, name)) return reinterpret_cast<std::uintptr_t>(entry.modBaseAddr);
    } while (Module32NextW(snapshot, &entry));
    return 0;
}
void verify_hash(HANDLE file, const char* expected) {
    HCRYPTPROV provider{}; HCRYPTHASH hash{};
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) fail("Cannot initialize hash provider.");
    if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) { CryptReleaseContext(provider, 0); fail("Cannot initialize SHA-256."); }
    BYTE buffer[65536]; DWORD count{}; bool valid = true;
    for (;;) {
        if (!ReadFile(file, buffer, sizeof(buffer), &count, nullptr)) { valid = false; break; }
        if (!count) break;
        if (!CryptHashData(hash, buffer, count, 0)) { valid = false; break; }
    }
    BYTE digest[32]; DWORD size = sizeof(digest);
    valid = valid && CryptGetHashParam(hash, HP_HASHVAL, digest, &size, 0) && size == 32;
    CryptDestroyHash(hash); CryptReleaseContext(provider, 0);
    char hex[65]{};
    if (valid) for (int i=0; i<32; ++i) std::snprintf(hex+i*2, 3, "%02x", digest[i]);
    if (!valid || std::string(hex) != expected) fail("Bundle SHA-256 mismatch. Rebuild or restore the matching package.");
}
std::wstring own_directory() {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) fail("Cannot resolve helper path.");
    path.resize(size); return path.substr(0, path.find_last_of(L"\\/"));
}
class InjectionLock {
    Handle mutex_;
public:
    explicit InjectionLock(DWORD pid) : mutex_(CreateMutexW(nullptr,FALSE,
        (L"Local\\GhostorInjection_"+std::to_wstring(pid)).c_str())) {
        if (!mutex_.valid()) fail("Cannot create the injection lock.");
        const auto wait=WaitForSingleObject(mutex_,0);
        if(wait!=WAIT_OBJECT_0 && wait!=WAIT_ABANDONED) fail("Another Ghostor injection is already in progress.");
    }
    ~InjectionLock() { ReleaseMutex(mutex_); }
};
void test_injection_lock(DWORD pid) {
    Handle ready(CreateEventW(nullptr,TRUE,FALSE,nullptr)),release(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    if(!ready.valid() || !release.valid())fail("Cannot create lock-test events.");
    struct Context { DWORD pid; HANDLE ready,release; bool acquired{}; } context{pid,ready,release};
    Handle worker(CreateThread(nullptr,0,[](void* argument)->DWORD {
        auto& probe=*static_cast<Context*>(argument);
        try { InjectionLock held(probe.pid);probe.acquired=true;SetEvent(probe.ready);WaitForSingleObject(probe.release,5000); }
        catch(...) { SetEvent(probe.ready); }
        return 0;
    },&context,0,nullptr));
    if(!worker.valid())fail("Cannot start the lock-test thread.");
    const bool ready_now=WaitForSingleObject(ready,5000)==WAIT_OBJECT_0;
    bool rejected=false;
    if(ready_now && context.acquired) {
        try { InjectionLock competing(pid); }
        catch(const std::exception& error){rejected=std::string(error.what()).find("already in progress")!=std::string::npos;}
    }
    SetEvent(release);WaitForSingleObject(worker,INFINITE);
    if(!rejected)fail("Concurrent injection was not rejected.");
}
DWORD inject(DWORD pid, const std::wstring& dll, bool test) {
    InjectionLock lock(pid);
    Handle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!process.valid()) fail("Cannot open the target process.");
    if (!test) validate_game(process);
    if (module_base(pid, L"GhostorClient.dll")) fail("Ghostor is already loaded. Restart Minecraft before reinjection.");
    Handle file(CreateFileW(dll.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) fail("Cannot lock the bundled GhostorClient.dll.");
    verify_hash(file, ghostor_dll_sha256);
    const auto local = LoadLibraryExW(dll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!local) fail("Cannot inspect the bundled DLL exports.");
    const auto state = GetProcAddress(local, "GhostorStartupState");
    const auto state_rva = reinterpret_cast<std::uintptr_t>(state) - reinterpret_cast<std::uintptr_t>(local);
    FreeLibrary(local);
    if (!state) fail("DLL does not export startup status.");
    // Resolve the module that actually owns LoadLibraryW (it can be forwarded).
    const auto loader = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HMODULE owner{};
    if (!loader || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(loader), &owner)) fail("Cannot locate LoadLibraryW.");
    wchar_t owner_path[32768]{};
    if (!GetModuleFileNameW(owner, owner_path, 32768)) fail("Cannot resolve loader owner.");
    const auto remote_owner = module_base(pid, basename(owner_path));
    if (!remote_owner) fail("Loader owner is missing from the target.");
    const auto remote_loader = remote_owner + reinterpret_cast<std::uintptr_t>(loader) - reinterpret_cast<std::uintptr_t>(owner);
    const auto bytes = (dll.size()+1)*sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) fail("Cannot allocate the DLL path in the target.");
    SIZE_T written{};
    if (!WriteProcessMemory(process, remote, dll.c_str(), bytes, &written) || written != bytes) {
        VirtualFreeEx(process, remote, 0, MEM_RELEASE); fail("Cannot write DLL path.");
    }
    Handle thread(CreateRemoteThread(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(remote_loader), remote, 0, nullptr));
    if (!thread.valid()) { VirtualFreeEx(process, remote, 0, MEM_RELEASE); fail("Cannot start the Wine loader thread."); }
    if (WaitForSingleObject(thread, 15000) != WAIT_OBJECT_0)
        fail("Loader timed out; path retained until game exits. Restart before retrying.");
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    // Module enumeration avoids truncating a 64-bit HMODULE to a thread exit code.
    const auto base = module_base(pid, L"GhostorClient.dll");
    if (!base) fail("LoadLibrary failed: GhostorClient.dll is not mapped.");
    const auto deadline = GetTickCount64()+15000;
    LONG status{};
    do {
        read(process, reinterpret_cast<void*>(base+state_rva), &status, sizeof(status));
        if (status) break;
        Sleep(25);
    } while (GetTickCount64() < deadline && WaitForSingleObject(process, 0) == WAIT_TIMEOUT);
    if (test) {
        if (status != 2) fail("Self-test host was not rejected by the DLL.");
    } else if (status != 1) {
        fail(status == 2 ? "DLL rejected this host." : status == 3 ? "Ghostor initialization failed; inspect framework.log." : "DLL loaded but readiness timed out. Restart before retrying.");
    }
    return static_cast<DWORD>(status);
}
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (!utility::integration::running_under_wine()) fail("This helper requires BedrockOnLinux's Wine runtime.");
        const bool test = argc == 2 && !wcscmp(argv[1], L"--self-test");
        const bool list = argc == 2 && !wcscmp(argv[1], L"--list");
        if (argc != 1 && !test && !list) fail("Usage: GhostorWineInjector.exe [--list|--self-test]");
        const auto directory = own_directory();
        if (test) {
            const auto host = directory + L"\\GhostorInjectionHost.exe";
            Handle file(CreateFileW(host.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!file.valid()) fail("Missing self-test host.");
            verify_hash(file, ghostor_host_sha256);
            SetFilePointerEx(file,{},nullptr,FILE_BEGIN);
            auto incorrect=std::string(ghostor_host_sha256);incorrect[0]=incorrect[0]=='0'?'1':'0';
            bool rejected=false;
            try { verify_hash(file,incorrect.c_str()); }
            catch(const std::exception& error){rejected=std::string(error.what()).find("SHA-256 mismatch")!=std::string::npos;}
            if(!rejected)fail("Incorrect pinned hash was accepted.");
            STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION child{};
            if (!CreateProcessW(host.c_str(), nullptr, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &startup, &child)) fail("Cannot start disposable self-test host.");
            Handle process(child.hProcess), thread(child.hThread);
            try {
                Sleep(300);
                test_injection_lock(child.dwProcessId);
                inject(child.dwProcessId, directory+L"\\GhostorClient.dll", true);
                bool duplicate_rejected = false;
                try { inject(child.dwProcessId, directory+L"\\GhostorClient.dll", true); }
                catch (const std::exception& e) { duplicate_rejected = std::string(e.what()).find("already loaded") != std::string::npos; }
                if (!duplicate_rejected) fail("Duplicate injection was not rejected.");
                std::puts("PASS: concurrent injection rejection, hash mismatch rejection, remote DLL load, startup status, unsupported-host rejection, duplicate rejection.");
            } catch (...) { TerminateProcess(process, 1); WaitForSingleObject(process, 5000); throw; }
            TerminateProcess(process, 0); WaitForSingleObject(process, 5000); return 0;
        }
        const auto targets = game_processes();
        if (list) { for (auto pid : targets) std::printf("Minecraft.Windows.exe Wine PID %lu\n", pid); return targets.empty() ? 3 : 0; }
        if (targets.empty()) fail("Minecraft is not running in this prefix. Start it through BedrockOnLinux and reach the main menu.");
        if (targets.size() != 1) fail("Multiple Minecraft processes found; close extra sessions before injecting.");
        inject(targets[0], directory+L"\\GhostorClient.dll", false);
        std::puts("Ghostor is ready. Enter a world and use the arrow keys to navigate.");
        return 0;
    } catch (const std::exception& e) { std::fprintf(stderr, "Ghostor: %s\n", e.what()); return 1; }
}
