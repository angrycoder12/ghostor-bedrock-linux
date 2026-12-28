#include "CurrentFullbrightModule.hpp"
#include "CurrentXrayModule.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/CurrentNightVisionLayout.hpp"
#include "../integration/NativePatchSet.hpp"
#include "../framework/Logger.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

namespace utility::modules {
namespace {
namespace layout = integration::night_vision;
using GetEffect = const void*(__fastcall*)(void*, unsigned);
struct State {
    std::atomic_bool installed{}, enabled{};
    GetEffect original{};
    std::mutex mutex;
};
State& state() { static auto* s = new State; return *s; }
// These eight renderer queries only test presence and read duration at +4.
// They never copy, destroy or call methods on this read-only view. It is not
// inserted into an actor's effects component or sent to a server.
struct EffectView {
    std::uint32_t id{16};
    std::int32_t duration{-1}; // native infinite-duration branch, no flashing
    std::array<unsigned char, 0xA0> unused{};
};
static_assert(sizeof(EffectView) == 0xA8);
constexpr EffectView night_vision;
const void* __fastcall effect_hook(void* actor, unsigned id) {
    auto& s = state();
    if (actor && id == 16 && (s.enabled.load() || CurrentXrayModule::showing())) return &night_vision;
    return s.original(actor, id);
}
unsigned char* allocate_near(unsigned char* site) noexcept {
    const auto origin = reinterpret_cast<std::uintptr_t>(site) & ~std::uintptr_t{0xFFFF};
    for (std::uintptr_t delta = 0x10000; delta < 0x60000000; delta += 0x10000) {
        for (const auto address : {origin + delta, origin > delta ? origin - delta : std::uintptr_t{0}}) {
            if (!address) continue;
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)) || region.State != MEM_FREE) continue;
            if (auto* result = VirtualAlloc(reinterpret_cast<void*>(address), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                return static_cast<unsigned char*>(result);
        }
    }
    return nullptr;
}
bool install() noexcept {
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    if (s.installed.load()) return true;
    if (!integration::running_under_wine()) return false;
    const auto host=integration::current_layout();
    const bool newer=host==integration::HostLayout::bedrock71;
    if (!newer && host!=integration::HostLayout::bedrock65) return false;
    const auto& calls=newer ? layout::calls71 : layout::calls65;
    auto* image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    for (const auto& call : calls)
        if (std::memcmp(image + call.rva - 5, call.before.data(), call.before.size())) return false;
    auto* relay = allocate_near(image + calls[4].rva);
    if (!relay) return false;
    relay[0] = 0xFF; relay[1] = 0x25; std::memset(relay + 2, 0, 4);
    const auto callback = &effect_hook;
    std::memcpy(relay + 6, &callback, sizeof(callback));
    std::vector<integration::NativePatchSet::Patch> patches;
    for (const auto& call : calls) {
        const auto distance = reinterpret_cast<std::intptr_t>(relay) - reinterpret_cast<std::intptr_t>(image + call.rva + 5);
        if (distance < INT32_MIN || distance > INT32_MAX) { VirtualFree(relay, 0, MEM_RELEASE); return false; }
        integration::NativePatchSet::Patch patch{};
        patch.address = image + call.rva; patch.size = 5;
        std::copy(call.before.begin() + 5, call.before.end(), patch.before.begin());
        patch.after = patch.before;
        const auto relative = static_cast<std::int32_t>(distance);
        std::memcpy(patch.after.data() + 1, &relative, sizeof(relative));
        patches.push_back(patch);
    }
    DWORD protection{}; HMODULE pinned{};
    if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &protection) ||
        !FlushInstructionCache(GetCurrentProcess(), relay, 14) ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&effect_hook), &pinned)) {
        VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    s.original = reinterpret_cast<GetEffect>(image + (newer ? layout::getter71 : layout::getter65));
    if (!integration::NativePatchSet::apply(patches)) { VirtualFree(relay, 0, MEM_RELEASE); return false; }
    // Published relay and state live until exit. Disabling is an atomic flag,
    // so no code restoration can fail while a rendering callback is active.
    s.installed.store(true);
    return true;
}
}
CurrentFullbrightModule::~CurrentFullbrightModule() { on_disable(); }
bool CurrentFullbrightModule::available() const noexcept { return state().installed.load(); }
void CurrentFullbrightModule::on_register(EventBus&) {
    Logger::instance().info(install() ? "Fullbright night-vision renderer adapter ready for manual testing; gamma and real potion effects unchanged."
        : "Fullbright unavailable: night-vision renderer signatures did not match or hook installation was refused.");
}
void CurrentFullbrightModule::on_enable() { state().enabled.store(available()); }
void CurrentFullbrightModule::on_disable() { state().enabled.store(false); }
}
