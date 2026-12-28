#include "CurrentReachModule.hpp"
#include "CurrentAirjumpModule.hpp"
#include "CurrentMovementModule.hpp"
#include "CurrentPlayerEspModule.hpp"
#include "HideChatModule.hpp"
#include "FreecamModule.hpp"
#include "CurrentTriggerbotModule.hpp"
#include "CurrentCriticalsModule.hpp"
#include "CurrentXrayModule.hpp"
#include "../framework/Logger.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/CurrentReachLayout.hpp"
#include "../integration/WorldHud.hpp"
#include "../integration/ArmorReader.hpp"
#include "../integration/NativePatchSet.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace utility::modules {
namespace {
using Ray = float(__fastcall*)(void*);
using Final = void(__fastcall*)(void*, void*, float, bool);
struct State {
    std::mutex mutex;
    std::atomic_bool installed{}, entity_on{}, block_on{};
    std::atomic<float> entity_distance{7}, block_distance{7};
    Ray ray{}, maximum{};
    Final final{};
    // Separate RW page: never change the executable relay page after publication.
    volatile LONG* caps{};
};
// Callbacks retain no Module* or dereferenceable player/resource ownership.
// Published relay code and this state stay alive until process exit.
State& state() { static auto* value = new State; return *value; }
struct Frame {
    void* player{};
    float vanilla{}, block{}, entity{};
    bool block_on{}, entity_on{}, valid{};
};
thread_local Frame frame;

float __fastcall ray_hook(void* player) {
    auto& s = state();
    frame = {};
    const float vanilla = s.ray(player);
    integration::WorldHud::instance().observe(player);
    integration::armor::Monitor::instance().observe(player,integration::WorldHud::instance().generation(),GetTickCount64());
    CurrentAirjumpModule::observe_player(player);
    frame = {player, vanilla, vanilla, s.entity_distance.load(), s.block_on.load(), s.entity_on.load(), std::isfinite(vanilla)};
    if (!frame.valid) return vanilla;
    if (frame.block_on) frame.block = s.block_distance.load();
    return (std::max)(vanilla, (std::max)(frame.block, frame.entity_on ? frame.entity : 0.0F));
}
void __fastcall final_hook(void* hit, void* player, float distance, bool adjust) {
    const auto selected = frame;
    frame = {};
    CurrentPlayerEspModule::capture(selected.valid && selected.player == player ? player : nullptr, hit);
    // Called only at the checked crosshair call site. Preserve other native
    // callers and VR's vanilla range when neither reach module is enabled.
    if (hit && selected.valid && (selected.block_on || selected.entity_on)) {
        int type{};
        std::memcpy(&type, static_cast<unsigned char*>(hit) + 0x18, sizeof(type));
        // The temporary search radius includes both toggles. Never carry
        // that larger radius into a disabled category or a spectator camera.
        const bool local = selected.player == player;
        if (type == 0) distance = local && selected.block_on ? selected.block : selected.vanilla;
        if (type == 1) distance = local && selected.entity_on ? selected.entity :
            (std::min)(distance, local ? selected.vanilla : (std::min)(selected.vanilla, 3.0F));
    }
    if (selected.valid && selected.player == player) CurrentMovementModule::apply(player, hit);
    state().final(hit, player, distance, adjust);
    CurrentTriggerbotModule::observe(selected.valid && selected.player==player && player ? hit : nullptr);
    CurrentCriticalsModule::observe(selected.valid && selected.player == player ? player : nullptr, hit);
}
float __fastcall maximum_hook(void* mode) {
    auto& s = state();
    const auto vanilla = s.maximum(mode);
    return s.block_on.load() ? (std::max)(vanilla, s.block_distance.load()) : vanilla;
}
void store_float(volatile LONG* target, float value) noexcept {
    LONG bits{}; std::memcpy(&bits, &value, sizeof(bits));
    InterlockedExchange(target, bits);
}
void update_caps() noexcept {
    auto& s = state();
    if (!s.caps) return;
    const bool enabled = s.entity_on.load();
    const auto distance = s.entity_distance.load();
    store_float(s.caps, enabled ? distance : 3.0F);
    store_float(s.caps + 1, enabled ? distance : 7.0F);
}

template<std::size_t N>
bool matches(const unsigned char* image, std::uintptr_t rva, const std::array<unsigned char, N>& bytes) {
    return !std::memcmp(image + rva, bytes.data(), N);
}
// Reserve two pages near all rel32 sites; one RX for tail-jump relays and one
// RW for aligned cap floats. Only whole direct CALL instructions are replaced.
unsigned char* allocate_near(unsigned char* site) noexcept {
    const auto origin = reinterpret_cast<std::uintptr_t>(site) & ~std::uintptr_t{0xFFFF};
    for (std::uintptr_t delta = 0x10000; delta < 0x60000000; delta += 0x10000) {
        for (const auto address : {origin + delta, origin > delta ? origin - delta : std::uintptr_t{0}}) {
            if (!address) continue;
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)) || region.State != MEM_FREE) continue;
            if (auto* result = VirtualAlloc(reinterpret_cast<void*>(address), 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))
                return static_cast<unsigned char*>(result);
        }
    }
    return nullptr;
}
bool relative(unsigned char* operand, const void* destination, const void* instruction_end) {
    const auto distance = reinterpret_cast<std::intptr_t>(destination) - reinterpret_cast<std::intptr_t>(instruction_end);
    if (distance < INT32_MIN || distance > INT32_MAX) return false;
    const auto displacement = static_cast<std::int32_t>(distance);
    std::memcpy(operand, &displacement, sizeof(displacement));
    return true;
}
template<class Callback>
void relay(unsigned char* code, Callback callback) {
    code[0] = 0xFF; code[1] = 0x25;
    std::memset(code + 2, 0, 4);
    std::memcpy(code + 6, &callback, sizeof(callback));
}
template<class layout>
bool install_layout() {
    auto& s = state();
    std::lock_guard guard(s.mutex);
    if (s.installed) return true;
    auto* image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != layout::timestamp || nt->OptionalHeader.SizeOfImage != layout::image_size) return false;
#define VERIFY(name) if (!matches(image, layout::name, layout::name##_bytes)) return false
    VERIFY(ray_function); VERIFY(pick_function); VERIFY(max_function); VERIFY(final_function);
    VERIFY(final_distance); VERIFY(cap_branch); VERIFY(occlusion_branch); VERIFY(ray_dispatch);
    VERIFY(ray_call); VERIFY(final_call); VERIFY(server_call_1); VERIFY(server_call_2); VERIFY(server_call_3);
    VERIFY(survival_cap); VERIFY(creative_cap);
#undef VERIFY
    auto* allocation = allocate_near(image + layout::ray_call);
    if (!allocation) return false;
    relay(allocation, &ray_hook);
    relay(allocation + 16, &final_hook);
    relay(allocation + 32, &maximum_hook);
    relay(allocation + 48, CurrentAirjumpModule::callback());
    const auto camera = FreecamModule::callbacks();
    for (std::size_t i=0; i<camera.size(); ++i) relay(allocation + 64 + 16*i, camera[i]);
    constexpr auto xray_offset = 64 + 16 * std::tuple_size_v<decltype(camera)>;
    relay(allocation + xray_offset, CurrentXrayModule::callback());
    constexpr auto chat_offset = xray_offset + 16;
    const auto chat = HideChatModule::callbacks();
    constexpr auto used = chat_offset + 16 * std::tuple_size_v<decltype(chat)>;
    static_assert(used <= 4096);
    for (std::size_t i=0; i<chat.size(); ++i) relay(allocation + chat_offset + 16*i, chat[i]);
    auto* caps = reinterpret_cast<volatile LONG*>(allocation + 4096);
    store_float(caps, 3.0F); store_float(caps + 1, 7.0F);
    std::vector<integration::NativePatchSet::Patch> patches;
    const auto add = [&](std::uintptr_t rva, const auto& before, const void* destination) {
        integration::NativePatchSet::Patch patch{};
        patch.address = image + rva; patch.size = before.size();
        std::copy(before.begin(), before.end(), patch.before.begin());
        patch.after = patch.before;
        if (!relative(patch.after.data() + patch.size - 4, destination, image + rva + patch.size)) return false;
        patches.push_back(patch); return true;
    };
    const bool prepared = add(layout::ray_call, layout::ray_call_bytes, allocation) &&
        add(layout::final_call, layout::final_call_bytes, allocation + 16) &&
        add(layout::server_call_1, layout::server_call_1_bytes, allocation + 32) &&
        add(layout::server_call_2, layout::server_call_2_bytes, allocation + 32) &&
        add(layout::server_call_3, layout::server_call_3_bytes, allocation + 32) &&
        add(layout::survival_cap, layout::survival_cap_bytes, allocation + 4096) &&
        add(layout::creative_cap, layout::creative_cap_bytes, allocation + 4100);
    DWORD old{};
    if (!prepared || !VirtualProtect(allocation, 4096, PAGE_EXECUTE_READ, &old) ||
        !FlushInstructionCache(GetCurrentProcess(), allocation, used)) {
        VirtualFree(allocation, 0, MEM_RELEASE); return false;
    }
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&ray_hook), &pinned)) {
        VirtualFree(allocation, 0, MEM_RELEASE); return false;
    }
    s.ray = reinterpret_cast<Ray>(image + layout::ray_function);
    s.maximum = reinterpret_cast<Ray>(image + layout::max_function);
    s.final = reinterpret_cast<Final>(image + layout::final_function);
    s.caps = caps;
    if (!integration::NativePatchSet::apply(patches)) {
        s.caps = nullptr;
        VirtualFree(allocation, 0, MEM_RELEASE); return false;
    }
    CurrentAirjumpModule::set_dispatch(allocation + 48);
    FreecamModule::set_dispatch(allocation + 64);
    CurrentXrayModule::set_dispatch(allocation + xray_offset);
    HideChatModule::set_dispatch(allocation + chat_offset);
    integration::WorldHud::instance().configure(layout::timestamp == integration::Reach71::timestamp);
    CurrentPlayerEspModule::set_layout(layout::timestamp == integration::Reach71::timestamp);
    CurrentMovementModule::configure(layout::timestamp == integration::Reach71::timestamp);
    integration::armor::Monitor::instance().configure(image,layout::timestamp == integration::Reach71::timestamp);
    s.installed = true;
    return true;
}
}
CurrentReachModule::~CurrentReachModule() { on_disable(); }
bool CurrentReachModule::available() const noexcept { return state().installed.load(); }
float CurrentReachModule::value() const noexcept {
    return (block_ ? state().block_distance : state().entity_distance).load();
}
void CurrentReachModule::set_value(float distance) noexcept {
    if (!std::isfinite(distance)) return;
    (block_ ? state().block_distance : state().entity_distance).store(std::clamp(std::round(distance * 2) / 2, 3.0F, 7.0F));
    if (!block_) update_caps();
}
void CurrentReachModule::adjust_value(int direction) noexcept {
    if (direction) set_value(value() + (direction < 0 ? -0.5F : 0.5F));
}
void CurrentReachModule::on_register(EventBus&) {
    if (state().installed.load() || !integration::running_under_wine()) return;
    const auto host=integration::current_layout();
    const bool ready = host==integration::HostLayout::bedrock65 ? install_layout<integration::Reach65>() :
        host==integration::HostLayout::bedrock71 && install_layout<integration::Reach71>();
    Logger::instance().info(ready ? "Reach adapter installed for both distance settings."
        : "Reach unavailable: host/signature mismatch or patch transaction refused.");
}
void CurrentReachModule::on_enable() {
    (block_ ? state().block_on : state().entity_on).store(true);
    if (!block_) update_caps();
}
void CurrentReachModule::on_disable() {
    (block_ ? state().block_on : state().entity_on).store(false);
    if (!block_) update_caps();
}
}
