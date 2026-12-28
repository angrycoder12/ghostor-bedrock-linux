#include "CurrentAirjumpModule.hpp"
#include "FreecamModule.hpp"
#include "../framework/Logger.hpp"
#include "../integration/GameContext.hpp"
#include "../integration/CurrentPlayerComponents.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/NativePatchSet.hpp"
#include <cstring>
#include <mutex>

namespace utility::modules {
namespace {
using Byte = unsigned char;
namespace ecs = integration::players;
using Jump = void(__fastcall*)(void*,void*,void*,void*,void*,void*,void*,void*,void*,void*,
                               void*,void*,void*,void*,void*,void*,void*,void*,void*);
struct Layout {
    std::uintptr_t dispatch, jump, ground, arguments, loads, cooldown, movement_offset;
    Byte stack_size;
};
constexpr Layout build65{0xAD6A098,0xAD36B90,0xAD69DC9,0xAD69F92,0xAD36BE9,0xAD37066,0x240,0xC8};
constexpr Layout build71{0xC35B058,0xC33E070,0xC35AD7A,0xC35AF43,0xC33E0C4,0xC33E5A4,0x248,0xD8};
struct JumpState {
    std::atomic_bool installed{}, enabled{};
    std::atomic_bool replica_jump{};
    std::atomic_bool replica_matched{};
    bool replica_reported{};
    bool match_reported{};
    Jump original{};
    Byte* dispatch{};
    std::uintptr_t movement_offset{};
    std::mutex mutex;
    // Identity tokens only. No access to a movement component outside its
    // native callback, including when a dimension or server is unloaded.
    std::uintptr_t local{}, registry{};
    std::uint32_t entity{};
    ecs::Identity identity{};
    bool client_pending{}, integrated_pending{};
    ULONGLONG observed{}, pressed{}, identified{};
    unsigned generation{};
    void clear() noexcept {
        client_pending = integrated_pending = false;
        ++generation;
    }
};
JumpState& state() { static auto* s = new JumpState; return *s; }
constexpr ULONGLONG max_age = 250;

template<class T> T read(const void* address, std::size_t offset) noexcept {
    T result{};
    std::memcpy(&result, static_cast<const Byte*>(address) + offset, sizeof(result));
    return result;
}
enum class Presence { invalid, absent, present };
Presence presence(const void* proxy, std::uint32_t entity) noexcept {
    if (!integration::readable_game_memory(proxy, 12) || read<std::uint32_t>(proxy, 8) != entity)
        return Presence::invalid;
    const auto pool = read<const Byte*>(proxy, 0);
    if (!integration::readable_game_memory(pool, 24)) return Presence::invalid;
    const auto begin = read<std::uintptr_t>(pool, 8), end = read<std::uintptr_t>(pool, 16);
    const auto index = entity & 0x3FFFFu;
    if (end < begin || end - begin > 8192 || (end - begin) % 8) return Presence::invalid;
    if ((index >> 11) >= (end - begin) / 8) return Presence::absent;
    const auto pages = reinterpret_cast<const Byte*>(begin);
    if (!integration::readable_game_memory(pages, end - begin)) return Presence::invalid;
    const auto page = read<const Byte*>(pages, (index >> 11) * 8);
    if (!page) return Presence::absent;
    if (!integration::readable_game_memory(page, 8192)) return Presence::invalid;
    const auto packed = read<std::uint32_t>(page, (index & 2047) * 4);
    return (packed ^ (entity & 0xFFFC0000u)) < 0x3FFFFu ? Presence::present : Presence::absent;
}
bool consume(void* movement, void* context, void* player, std::uint32_t entity, bool& replica) noexcept {
    auto& s = state();
    if (!movement || !context || !player || !s.enabled.load()) return false;
    ecs::Identity expected;
    unsigned generation{};
    ecs::Address local_registry{};
    {
        const std::lock_guard lock(s.mutex);
        const auto now = GetTickCount64();
        if (!s.enabled.load() || now - s.pressed > max_age || now - s.observed > max_age) return false;
        if (s.local == reinterpret_cast<std::uintptr_t>(movement)) {
            if (!s.client_pending) return false;
            s.client_pending = false;
            return true;
        }
        if (!s.integrated_pending) return false;
        generation = s.generation;
        expected = s.identity;
        local_registry = s.registry;
    }
    // The iterator forwards its fifth argument (system + 0x28) in slot 18.
    // The registry view starts at system + 0x30, immediately after the
    // request pool. The earlier code followed a different iterator argument.
    struct Context { ecs::Address requests, owner; };
    const auto view = ecs::load<Context>(reinterpret_cast<ecs::Address>(context));
    if (!view || !view->requests || !view->owner || view->owner + 0x30 == local_registry) return false;
    ecs::Pools pools;
    if (!pools.collect(view->owner + 0x30, false) || pools.players != read<ecs::Address>(player, 0) ||
        !ecs::slot(pools.servers, entity) || !expected.matches(ecs::identity(pools, entity))) return false;
    const std::lock_guard lock(s.mutex);
    if (!s.enabled.load() || generation != s.generation || !s.integrated_pending ||
        GetTickCount64() - s.pressed > max_age) return false;
    s.integrated_pending = false;
    s.replica_matched.store(true);
    replica = true;
    return true;
}
void __fastcall jump_callback(void* id, void* control, void* ground, void* player, void* squid,
    void* was_water, void* head_water, void* snow, void* lightweight, void* lava, void* shape,
    void* swim, void* effects, void* boxes, void* flags, void* jump, void* movement, void* context, void* region) {
    int delay{};
    bool extra = false, replica = false;
    // Consume normal takeoff as well. A held key cannot turn into a second
    // jump. Each local simulation consumes its own copy of this press.
    if (id && jump && context && state().enabled.load()) {
        const auto entity = read<std::uint32_t>(id, 0);
        if (consume(movement, context, player, entity, replica) && presence(player, entity) == Presence::present &&
            presence(ground, entity) == Presence::absent) {
            delay = read<int>(jump, 0x10);
            const int zero{};
            std::memcpy(static_cast<Byte*>(jump) + 0x10, &zero, sizeof(zero));
            ground = player;
            extra = true;
        }
    }
    state().original(id, control, ground, player, squid, was_water, head_water, snow, lightweight,
                     lava, shape, swim, effects, boxes, flags, jump, movement, context, region);
    if (extra && !read<int>(jump, 0x10))
        std::memcpy(static_cast<Byte*>(jump) + 0x10, &delay, sizeof(delay));
    else if (extra && replica) state().replica_jump.store(true);
}
bool install() {
    auto& s = state();
    if (s.installed.load()) return true;
    const auto host = integration::current_layout();
    if (!s.dispatch || !integration::running_under_wine() ||
        (host != integration::HostLayout::bedrock65 && host != integration::HostLayout::bedrock71)) return false;
    const bool newer = host == integration::HostLayout::bedrock71;
    const auto& layout = newer ? build71 : build65;
    auto* image = reinterpret_cast<Byte*>(GetModuleHandleW(nullptr));
    const Byte prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,layout.stack_size,0,0,0};
    constexpr Byte args[]{0x48,0x8D,0x8D,0x1C,1,0,0,0x48,0x8D,0x95,0x88,0,0,0,0x4C,0x8D,0x45,0x78,0x4C,0x8D,0x4D,0x68,0x41,0xFF,0xD2};
    constexpr Byte loads65[]{0x4C,0x8B,0xA4,0x24,0x90,1,0,0,0x48,0x8B,0xB4,0x24,0x88,1,0,0};
    constexpr Byte loads71[]{0x48,0x8B,0x84,0x24,0xA0,1,0,0,0x48,0x89,0x44,0x24,0x28,0x48,0x8B,0xB4,0x24,0x98,1,0,0};
    constexpr Byte ground[]{0xBA,0xA0,0x78,0x90,0xC2};
    constexpr Byte player[]{0xBA,0x8F,0x25,0x5D,0xF9};
    constexpr Byte cooldown[]{0x83,0x7E,0x10,0,0x0F,0x85};
    auto* site = image + layout.dispatch;
    constexpr Byte context[]{0x4C,0x8D,0x49,8,0x4C,0x8D,0x41,0x10,0x48,0x8D,0x41,0x28,0x48,0x83,0xC1,0x30};
    constexpr Byte forward_context[]{0x48,0x89,0x54,0x24,0x30,0x48,0x89,0x44,0x24,0x20,0x48,0x8D,0x54,0x24,0x30,0xE8};
    constexpr Byte request_store[]{0x48,0x89,0x5E,0x28};
    constexpr Byte registry_store[]{0x0F,0x11,0x46,0x30};
    constexpr Byte capture_context[]{0x4C,0x8B,0x66,0x10,0x48,0x8B,0x56,0x18,0x48,0x89,0x95,0xC8,0,0,0};
    constexpr Byte argument18[]{0x48,0x8B,0x8D,0xC8,0,0,0,0x48,0x89,0x8C,0x24,0x88,0,0,0};
    if (std::memcmp(image + layout.jump, prologue, sizeof(prologue)) ||
        std::memcmp(image + layout.arguments, args, sizeof(args)) ||
        std::memcmp(image + layout.ground, ground, sizeof(ground)) ||
        std::memcmp(image + layout.ground - 28, player, sizeof(player)) ||
        std::memcmp(image + layout.loads, newer ? loads71 : loads65, newer ? sizeof(loads71) : sizeof(loads65)) ||
        std::memcmp(image + layout.cooldown, cooldown, sizeof(cooldown)) ||
        std::memcmp(site - sizeof(context), context, sizeof(context)) ||
        std::memcmp(site + 7, forward_context, sizeof(forward_context)) ||
        std::memcmp(site + 0x2B1, request_store, sizeof(request_store)) ||
        std::memcmp(site + 0x2C9, registry_store, sizeof(registry_store)) ||
        std::memcmp(image + layout.arguments - 0x2D6, capture_context, sizeof(capture_context)) ||
        std::memcmp(image + layout.arguments - 124, argument18, sizeof(argument18)) ||
        std::memcmp(site, "\x48\x8D\x15", 3) ||
        static_cast<std::intptr_t>(layout.dispatch + 7) + read<std::int32_t>(site, 3) != static_cast<std::intptr_t>(layout.jump))
        return false;
    // Change only the callback supplied by MobJumpSystem. Leave the native
    // entry point, stack unwind metadata and all other callers intact.
    const auto delta = reinterpret_cast<std::intptr_t>(s.dispatch) - reinterpret_cast<std::intptr_t>(site + 7);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    const auto relative = static_cast<std::int32_t>(delta);
    integration::NativePatchSet::Patch patch{};
    patch.address = site;
    patch.size = 7;
    std::memcpy(patch.before.data(), site, patch.size);
    patch.after = patch.before;
    std::memcpy(patch.after.data() + 3, &relative, sizeof(relative));
    s.original = reinterpret_cast<Jump>(image + layout.jump);
    s.movement_offset = layout.movement_offset;
    if (!integration::NativePatchSet::apply({patch})) return false;
    s.installed.store(true);
    return true;
}
}
void* CurrentAirjumpModule::callback() noexcept { return reinterpret_cast<void*>(&jump_callback); }
void CurrentAirjumpModule::set_dispatch(Byte* dispatch) noexcept { state().dispatch = dispatch; }
void CurrentAirjumpModule::observe_player(const void* player) noexcept {
    auto& s = state();
    if (!s.enabled.load()) return;
    const auto token = player ? read<std::uintptr_t>(player, s.movement_offset) : 0;
    const auto registry = player ? read<ecs::Address>(player, 0x10) : 0;
    const auto entity = player ? read<std::uint32_t>(player, 0x18) : 0;
    const auto now = GetTickCount64();
    unsigned generation{};
    {
        const std::lock_guard lock(s.mutex);
        if (token != s.local || registry != s.registry || entity != s.entity || now - s.observed > max_age) {
            s.clear();
            s.identity = {};
            s.identified = 0;
        }
        s.local = token;
        s.registry = registry;
        s.entity = entity;
        s.observed = now;
        if (!token || !registry || (s.identified && now - s.identified < 1000)) return;
        generation = s.generation;
    }
    ecs::Pools pools;
    const auto identity = pools.collect(registry, false) ? ecs::identity(pools, entity) : ecs::Identity{};
    const std::lock_guard lock(s.mutex);
    if (generation == s.generation) {
        s.identity = identity;
        s.identified = now;
    }
}
bool CurrentAirjumpModule::available() const noexcept { return state().installed.load(); }
void CurrentAirjumpModule::on_register(EventBus&) {
    Logger::instance().info(install() ? "Airjump ready for local Space presses."
        : "Airjump unavailable. Local player observation or jump layout check failed.");
}
void CurrentAirjumpModule::on_enable() {
    on_input_frame(false);
    state().enabled.store(true);
}
void CurrentAirjumpModule::on_disable() {
    state().enabled.store(false);
    on_input_frame(false);
}
void CurrentAirjumpModule::on_input_frame(bool gameplay) noexcept {
    if (!state().match_reported && state().replica_matched.load()) {
        state().match_reported = true;
        Logger::instance().info("Airjump: matched the integrated player by identity and registry.");
    }
    if (!state().replica_reported && state().replica_jump.load()) {
        state().replica_reported = true;
        Logger::instance().info("Airjump: integrated player matched and native extra jump cooldown observed.");
    }
    if (gameplay && !FreecamModule::active()) return;
    fresh_ = false;
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    s.local = 0;
    s.clear();
}
void CurrentAirjumpModule::on_physical_key(unsigned key, bool down) noexcept {
    if (key != VK_SPACE) return;
    fresh_ = down && !held_;
    held_ = down;
}
void CurrentAirjumpModule::on_key_down(unsigned key) noexcept {
    if (key != VK_SPACE || !fresh_ || FreecamModule::active()) return;
    fresh_ = false;
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    const auto now = GetTickCount64();
    if (!s.local || now - s.observed > max_age) return;
    ++s.generation;
    s.client_pending = true;
    s.integrated_pending = s.identity.persistent || s.identity.session;
    s.pressed = now;
}
}
