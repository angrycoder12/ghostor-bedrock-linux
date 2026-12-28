#include <Windows.h>

#include "framework/Framework.hpp"
#include "integration/HostCompatibility.hpp"

// Read by the Wine injector; LoadLibrary success alone is not readiness.
extern "C" { __declspec(dllexport) volatile LONG GhostorStartupState = 0; }

namespace {

DWORD WINAPI initialization_thread(void* module_handle) noexcept {
    auto& framework = utility::Framework::instance();
    if (!utility::integration::supported_current_host(true)) {
        InterlockedExchange(&GhostorStartupState, 2); // rejected host
        return 0;
    }
    InterlockedExchange(&GhostorStartupState,
        framework.initialize(static_cast<HMODULE>(module_handle)) ? 1 : 3);
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);

        const HANDLE thread = CreateThread(
            nullptr,
            0,
            initialization_thread,
            module,
            0,
            nullptr);

        if (thread != nullptr) {
            CloseHandle(thread);
        } else { InterlockedExchange(&GhostorStartupState, 3); }
    }

    return TRUE;
}

