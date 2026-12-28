#include "HideChatModule.hpp"
#include "../framework/Logger.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/NativePatchSet.hpp"
#include "../integration/WorldHud.hpp"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace utility::modules {
namespace {
namespace ecs = integration::players;
using integration::WorldHud;
using Visible = bool(__fastcall*)(void*);
using TargetId = void*(__fastcall*)(void*, void*);

enum class Mode { off, always, combat };
struct Visibility {
    Mode mode{};
    unsigned session{};
    ULONGLONG until{};
    unsigned seconds{10};
    constexpr void hit(unsigned player, ULONGLONG now) noexcept {
        if (mode == Mode::combat && player) {
            session = player;
            until = now + 1000ULL * seconds;
        }
    }
    constexpr bool hidden(unsigned player, ULONGLONG now) const noexcept {
        return mode == Mode::always ||
            (mode == Mode::combat && player && session == player && now < until);
    }
};
static_assert([] {
    Visibility v{Mode::combat};
    if (v.hidden(1, 100)) return false;
    v.hit(1, 100);
    if (!v.hidden(1, 10099) || v.hidden(1, 10100)) return false;
    v.hit(1, 5100);
    return v.hidden(1, 10100) && !v.hidden(1, 15100) && !v.hidden(2, 6000) &&
        !Visibility{}.hidden(1, 0) && Visibility{Mode::always}.hidden(1, 0);
}());

struct State {
    Visible visible{};
    TargetId target_id{};
    unsigned char* dispatch{};
    bool installed{};
    std::mutex mutex;
    Visibility chat{};
    unsigned settings_revision{};
};
State& state() { static auto* value = new State; return *value; }
void configure(Mode mode, unsigned seconds=10) noexcept {
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    ++s.settings_revision;
    s.chat = {mode,0,0,seconds};
}

// Only the HUD chat panel binds #editor_chat_visible. Preserve Bedrock's
// own visibility rules, including custom screens that already hide chat.
bool __fastcall chat_visible(void* context) {
    auto& s = state();
    if (!s.visible(context)) return false;
    const std::lock_guard lock(s.mutex);
    return !s.chat.hidden(WorldHud::instance().player_session(), GetTickCount64());
}

// Observe the target ID lookup specific to the local attack action. A pick,
// a held mouse button and an empty swing are not attacks against a player.
// The original result and the game's message history are never modified.
void* __fastcall attack_target(void* target, void* output) {
    auto& s = state();
    void* result = s.target_id(target, output);
    unsigned revision{};
    {
        const std::lock_guard lock(s.mutex);
        if (s.chat.mode != Mode::combat) return result;
        revision = s.settings_revision;
    }
    const auto actor = ecs::load<ecs::Entity>(reinterpret_cast<ecs::Address>(target) + 0x10);
    if (!actor) return result;
    const auto session = WorldHud::instance().other_actor_session(*actor);
    ecs::Pools pools;
    if (session && pools.collect(actor->registry, true) && ecs::slot(pools.players, actor->id)) {
        const std::lock_guard lock(s.mutex);
        if (revision == s.settings_revision) s.chat.hit(session, GetTickCount64());
    }
    return result;
}

struct Layout {
    std::uintptr_t binding, visibility_call, visibility, target_call, target;
};
constexpr Layout layout65{0x4b6938b, 0x4b6ab30, 0x268a850, 0x377110c, 0xb9d640};
constexpr Layout layout71{0x6794855, 0x6795a0f, 0x161a4d0, 0x3aa202c, 0x1bd74f0};

bool install() {
    auto& s = state();
    if (s.installed) return true;
    if (!s.dispatch || !integration::running_under_wine()) return false;
    const auto host = integration::current_layout();
    const bool newer = host == integration::HostLayout::bedrock71;
    if (!newer && host != integration::HostLayout::bedrock65) return false;
    const auto& l = newer ? layout71 : layout65;
    auto* image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    const auto points_to = [&](std::uintptr_t end, std::uintptr_t destination) {
        std::int32_t displacement{};
        std::memcpy(&displacement, image + end - 4, 4);
        return static_cast<std::intptr_t>(end) + displacement == static_cast<std::intptr_t>(destination);
    };
    constexpr unsigned char binding[]{0x41,0x81,0xf8,0xdb,0xc3,0xd9,0x01,0x0f,0x84};
    constexpr unsigned char context[]{0x48,0x8b,0x8b,0x48,0x0d,0,0,0xe8};
    constexpr unsigned char attack[]{
        0xc7,0x40,0x70,1,0,0,0,0x48,0x8b,0x46,8,0x48,0x8b,0x4e,0x10,
        0x48,0x8b,0x38,0x48,0x8d,0x54,0x24,0x60,0xe8};
    constexpr unsigned char store[]{0x48,0x8b,0x44,0x24,0x60,0x48,0x89,0x47,0x68};
    constexpr unsigned char identity[]{0x48,0x83,0xec,0x28,0x4c,0x8b,0x41,0x10,0x8b,0x41,0x18};
    if (std::memcmp(image + l.binding, binding, sizeof(binding)) ||
        !points_to(l.binding + 13, l.visibility_call - 7) ||
        std::memcmp(image + l.visibility_call - 7, context, sizeof(context)) ||
        !points_to(l.visibility_call + 5, l.visibility) ||
        image[l.visibility_call + 5] != 0x88 || image[l.visibility_call + 6] != 0x85 ||
        std::memcmp(image + l.target_call - 23, attack, sizeof(attack)) ||
        !points_to(l.target_call + 5, l.target) ||
        std::memcmp(image + l.target_call + 5, store, sizeof(store)) ||
        std::memcmp(image + l.target, identity, sizeof(identity))) return false;

    const std::array sites{l.visibility_call, l.target_call};
    std::vector<integration::NativePatchSet::Patch> patches(sites.size());
    for (std::size_t i = 0; i < sites.size(); ++i) {
        auto* call = image + sites[i];
        const auto delta = reinterpret_cast<std::intptr_t>(s.dispatch + 16*i) -
                           reinterpret_cast<std::intptr_t>(call + 5);
        if (delta < INT32_MIN || delta > INT32_MAX) return false;
        auto& patch = patches[i];
        patch.address = call;
        patch.size = 5;
        std::memcpy(patch.before.data(), call, 5);
        patch.after = patch.before;
        const auto displacement = static_cast<std::int32_t>(delta);
        std::memcpy(patch.after.data() + 1, &displacement, 4);
    }
    s.visible = reinterpret_cast<Visible>(image + l.visibility);
    s.target_id = reinterpret_cast<TargetId>(image + l.target);
    s.installed = integration::NativePatchSet::apply(patches);
    return s.installed;
}
}
std::array<void*, 2> HideChatModule::callbacks() noexcept {
    return {reinterpret_cast<void*>(&chat_visible), reinterpret_cast<void*>(&attack_target)};
}
void HideChatModule::set_dispatch(unsigned char* dispatch) noexcept { state().dispatch = dispatch; }
void HideChatModule::on_register(EventBus&) {
    Logger::instance().info(install() ? "HideChat HUD visibility and player attack tracking ready."
                                     : "HideChat unavailable. HUD or player attack checks failed.");
}
bool HideChatModule::available() const noexcept { return state().installed; }
void HideChatModule::on_enable() { configure(combat_ ? Mode::combat : Mode::always,seconds_); }
void HideChatModule::set_value(float value) noexcept {
    if (!std::isfinite(value)) return;
    const auto seconds=static_cast<unsigned>(std::round(std::clamp(value,1.f,30.f)));
    if (seconds_==seconds) return;
    seconds_=seconds;
    if (enabled() && combat_) {
        auto& s=state();
        const std::lock_guard lock(s.mutex);
        // Preserve the last hit time when adjusting a running countdown.
        if (s.chat.until>GetTickCount64())
            s.chat.until=s.chat.until-1000ULL*s.chat.seconds+1000ULL*seconds;
        s.chat.seconds=seconds;
    }
}
void HideChatModule::on_disable() { configure(Mode::off); }
void HideChatModule::set_boolean_setting(bool value) noexcept {
    if (combat_ == value) return;
    combat_ = value;
    if (enabled()) on_enable();
}
}
