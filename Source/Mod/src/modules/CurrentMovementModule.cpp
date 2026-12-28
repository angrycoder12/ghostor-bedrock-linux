#include "CurrentMovementModule.hpp"
#include "MovementPolicy.hpp"
#include "FreecamModule.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/WorldHud.hpp"
#include "../framework/Logger.hpp"
#include <cstring>
#include <mutex>

namespace utility::modules {
namespace {
namespace ecs = integration::players;
using namespace movement;
struct State {
    std::atomic<unsigned> offset{};
    std::atomic<float> speed{jetpack::default_speed};
    std::mutex mutex;
    Controller controller;
    ULONGLONG walking{}, flying{};
};
State& state() { static auto* s = new State; return *s; }

bool moving() noexcept {
    const auto held=[](int key){return (GetAsyncKeyState(key)&0x8000)!=0;};
    return !held(VK_MENU) && !held(VK_LWIN) && !held(VK_RWIN) &&
        (held('W')!=held('S') || held('A')!=held('D'));
}
bool writable(ecs::Address address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (address % alignof(Motion) || !VirtualQuery(reinterpret_cast<void*>(address),&info,sizeof(info)) ||
        info.State!=MEM_COMMIT || info.Protect!=PAGE_READWRITE) return false;
    const auto end=reinterpret_cast<ecs::Address>(info.BaseAddress)+info.RegionSize;
    return end>=address && end-address>=sizeof(Motion);
}
}

void CurrentMovementModule::configure(bool newer) noexcept {
    // Verify the same state pointer in horizontal speed calculation and
    // XYZ velocity assignment. These instructions are only read, never changed.
    if (!integration::running_under_wine()) return;
    const auto* image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    const unsigned char field = newer ? 0x48 : 0x40;
    const unsigned char horizontal[]{0x48,0x8b,0x86,field,2,0,0,0xf3,0x0f,0x10,0x50,0x18,0xf3,0x0f,0x10,0x58,0x20,
        0xf3,0x0f,0x59,0xd2,0xf3,0x0f,0x59,0xdb,0xf3,0x0f,0x58,0xda};
    const unsigned char assign[]{0x48,0x8b,0x83,field,2,0,0,0x0f,0x28,0xc1,0x0f,0xc6,0xc1,0x55,
        0xf3,0x0f,0x11,0x40,0x18,0xf3,0x0f,0x11,0x78,0x1c,0xf3,0x0f,0x11,0x48,0x20};
    if (!image || std::memcmp(image+(newer?0x1bdf083:0xba4c33),horizontal,sizeof(horizontal)) ||
        std::memcmp(image+(newer?0x1c0eeb4:0xbd4974),assign,sizeof(assign))) {
        Logger::instance().info("Speed and Jetpack unavailable. Movement layout mismatch.");
        return;
    }
    state().offset.store(0x200u+field);
    Logger::instance().info("Speed and Jetpack local movement layout verified.");
}

bool CurrentMovementModule::available() const noexcept { return state().offset.load()!=0; }
float CurrentMovementModule::value() const noexcept { return has_value() ? state().speed.load() : 0; }
void CurrentMovementModule::set_value(float speed) noexcept {
    if (has_value() && std::isfinite(speed))
        state().speed.store(std::clamp(speed,minimum_value(),maximum_value()));
}
void CurrentMovementModule::adjust_value(int direction) noexcept {
    if (!direction) return;
    // After wrapping to 4.3, make integer settings (including 10) reachable.
    set_value(direction>0 ? std::floor(value())+1 : std::ceil(value())-1);
}
void CurrentMovementModule::on_disable() { on_input_frame(false); }
void CurrentMovementModule::on_input_frame(bool gameplay) noexcept {
    auto& s=state();
    const bool run=gameplay && enabled() && !FreecamModule::active() && (has_value() || moving());
    const std::lock_guard lock(s.mutex);
    auto& stamp=has_value() ? s.flying : s.walking;
    if (stamp && !run && (has_value() || !s.flying)) s.controller.reset();
    stamp=run ? GetTickCount64() : 0;
}

void CurrentMovementModule::apply(void* player, const void* hit) noexcept {
    auto& s=state();
    const auto offset=s.offset.load();
    if (!offset || !player || !hit || FreecamModule::active()) return;
    const std::lock_guard lock(s.mutex);
    const auto now=GetTickCount64();
    const bool flying=s.flying && now-s.flying<150;
    if (!flying && (!s.walking || now-s.walking>=150)) { s.controller.reset(); return; }

    // Only use the local actor during its paired game callback. Never keep
    // an actor, hit or movement pointer for a later overlay frame.
    const auto slot=reinterpret_cast<ecs::Address>(player)+offset;
    const auto address=ecs::load<ecs::Address>(slot);
    if (!address || !*address) { s.controller.reset(); return; }
    const auto motion=ecs::load<Motion>(*address);
    const auto ray=ecs::load<Ray>(reinterpret_cast<ecs::Address>(hit));
    if (!motion || !ray) { s.controller.reset(); return; }
    Velocity next{};
    const auto generation=integration::WorldHud::instance().generation();
    if (!s.controller.update(*motion,*ray,flying,s.speed.load(),generation,now,next)) return;
    if (!writable(*address) || ecs::load<ecs::Address>(slot)!=address ||
        generation!=integration::WorldHud::instance().generation() || FreecamModule::active()) {
        s.controller.reset();
        return;
    }
    auto* live=reinterpret_cast<unsigned char*>(*address);
    if (std::memcmp(live,&*motion,sizeof(Motion))!=0) { s.controller.reset(); return; }
    auto* velocity=live+offsetof(Motion,velocity);
    if (flying) std::memcpy(velocity,&next,sizeof(next));
    else {
        std::memcpy(velocity,&next.x,sizeof(float));
        std::memcpy(velocity+offsetof(Velocity,z),&next.z,sizeof(float));
    }
}
}
