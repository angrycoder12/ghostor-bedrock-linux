#pragma once
#include <Windows.h>
#include <TlHelp32.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace utility::integration {
// Prepare every allocation and protection change before pausing game threads.
// Never log, allocate, or take a C++ mutex while another thread is suspended.
class NativePatchSet final {
public:
    struct Patch {
        void* address{};
        std::size_t size{};
        std::array<unsigned char, 16> before{}, after{};
    };
    struct Range { const void* address; std::size_t size; };
    static bool apply(const std::vector<Patch>& patches, const std::vector<Range>& quiescent = {}) noexcept {
        if (patches.empty()) return false;
        for (const auto& patch : patches)
            if (!patch.address || !patch.size || patch.size > patch.before.size() ||
                std::memcmp(patch.address, patch.before.data(), patch.size)) return false;
        // All protected ranges must remain writable until the transaction ends,
        // even when two patches share a page. Restore in reverse order.
        std::vector<DWORD> protections(patches.size());
        std::size_t writable{};
        for (const auto& patch : patches) {
            if (!VirtualProtect(patch.address, patch.size, PAGE_EXECUTE_READWRITE, &protections[writable])) break;
            ++writable;
        }
        bool success = false;
        if (writable == patches.size()) {
            FrozenThreads frozen;
            if (frozen.valid()) {
                success = true;
                for (const auto& patch : patches)
                    if (!frozen.outside(patch.address, patch.size) ||
                        std::memcmp(patch.address, patch.before.data(), patch.size)) { success = false; break; }
                for (const auto& range : quiescent)
                    if (!frozen.outside(range.address, range.size)) { success = false; break; }
                if (success) {
                    for (const auto& patch : patches) std::memcpy(patch.address, patch.after.data(), patch.size);
                    if (!FlushInstructionCache(GetCurrentProcess(), nullptr, 0)) {
                        for (const auto& patch : patches) std::memcpy(patch.address, patch.before.data(), patch.size);
                        FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
                        success = false;
                    }
                }
            }
        }
        while (writable) {
            const auto index = --writable;
            DWORD ignored{};
            VirtualProtect(patches[index].address, patches[index].size, protections[index], &ignored);
        }
        return success;
    }
private:
    class FrozenThreads {
    public:
        FrozenThreads() {
            const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snapshot == INVALID_HANDLE_VALUE) return;
            THREADENTRY32 entry{}; entry.dwSize = sizeof(entry);
            bool complete = Thread32First(snapshot, &entry) != FALSE;
            if (complete) {
                do {
                    if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == GetCurrentThreadId()) continue;
                    const auto thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                        FALSE, entry.th32ThreadID);
                    if (!thread) { complete = false; break; }
                    threads_.push_back(thread);
                } while (Thread32Next(snapshot, &entry));
                if (GetLastError() != ERROR_NO_MORE_FILES) complete = false;
            }
            CloseHandle(snapshot);
            if (!complete) return;
            for (auto thread : threads_) {
                if (SuspendThread(thread) == DWORD(-1)) return;
                ++suspended_;
            }
            valid_ = true;
        }
        ~FrozenThreads() {
            while (suspended_) ResumeThread(threads_[--suspended_]);
            for (auto thread : threads_) CloseHandle(thread);
        }
        bool valid() const noexcept { return valid_; }
        bool outside(const void* address, std::size_t size) const noexcept {
            const auto begin = reinterpret_cast<std::uintptr_t>(address);
            for (auto thread : threads_) {
                CONTEXT context{}; context.ContextFlags = CONTEXT_CONTROL;
                if (!GetThreadContext(thread, &context) || (context.Rip >= begin && context.Rip < begin + size)) return false;
            }
            return true;
        }
    private:
        std::vector<HANDLE> threads_;
        std::size_t suspended_{};
        bool valid_{};
    };
};
}
