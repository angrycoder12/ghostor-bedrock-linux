#include "CurrentCriticalsModule.hpp"
#include "FreecamModule.hpp"
#include "../integration/WorldHud.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/NativePatchSet.hpp"
#include "../framework/Logger.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace utility::modules {
namespace {
// Local movement is a timing hint only. It cannot confirm server-side damage.
struct Timing {
    std::atomic_bool watching{};
    std::atomic<unsigned> generation{}, stage{};
    std::atomic<ULONGLONG> observed{};
    std::size_t movement{};
};
Timing& timing() { static auto* t = new Timing; return *t; }

// Relocated from the original Ghostor Criticals adapter. All eight branches
// are in the current Player attack routine, not at the old build's addresses.
struct Site { std::uintptr_t rva; std::size_t size; std::array<unsigned char, 6> before, after; };
constexpr std::array<Site, 8> sites65{{
    {0x2D2FC6,6,{0x0F,0x85,0x92,0x01,0,0},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x2D2FDA,6,{0x0F,0x86,0x7E,0x01,0,0},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x2D307D,6,{0x0F,0x82,0xDB,0,0,0},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x2D308E,6,{0x0F,0x85,0xCA,0,0,0},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x2D312D,2,{0x72,0x2F},{0x90,0x90}},
    {0x2D3140,2,{0x75,0x1C},{0x90,0x90}},
    {0x2D314E,2,{0x75,0x0E},{0x90,0x90}},
    {0x2D3158,6,{0x0F,0x85,0xAE,0x08,0,0},{0xE9,0xAF,0x08,0,0,0x90}}
}};
constexpr std::array<Site, 8> sites71{{
    {0x33AD927,6,{0x0F,0x85,0x91,0x01,0x00,0x00},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x33AD93B,6,{0x0F,0x86,0x7D,0x01,0x00,0x00},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x33AD9DD,6,{0x0F,0x82,0xDB,0x00,0x00,0x00},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x33AD9EE,6,{0x0F,0x85,0xCA,0x00,0x00,0x00},{0x90,0x90,0x90,0x90,0x90,0x90}},
    {0x33ADA8D,2,{0x72,0x2F},{0x90,0x90}},
    {0x33ADAA0,2,{0x75,0x1C},{0x90,0x90}},
    {0x33ADAAE,2,{0x75,0x0E},{0x90,0x90}},
    {0x33ADAB8,6,{0x0F,0x85,0xB0,0x08,0x00,0x00},{0xE9,0xB1,0x08,0x00,0x00,0x90}}
}};
}
CurrentCriticalsModule::~CurrentCriticalsModule() { on_disable(); }
void CurrentCriticalsModule::on_register(EventBus&) {
    if (!integration::running_under_wine()) return;
    const auto host=integration::current_layout();
    newer_=host==integration::HostLayout::bedrock71;
    if (!newer_ && host!=integration::HostLayout::bedrock65) return;
    timing().movement = newer_ ? 0x248 : 0x240;
    const auto& sites=newer_ ? sites71 : sites65;
    image_ = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    ready_ = true;
    for (const auto& site : sites)
        if (std::memcmp(image_ + site.rva, site.before.data(), site.size)) ready_ = false;
    // Preserve the positive-damage guard and verify the native critical event
    // target plus the 1.5x multiplier reached after that event.
    constexpr unsigned char damage[]{0x0F,0x57,0xC0,0x0F,0x2E,0xF0,0x0F,0x86,0xF5,0x05,0,0};
    constexpr unsigned char event[]{0x48,0x8D,0x55,0xB8,0x48,0x89,0xF9,0xE8,0x98,0x25,0xFF,0xFF};
    constexpr unsigned char multiply[]{0xF3,0x0F,0x59,0x35,0xDF,0x08,0xD0,0x0E};
    constexpr unsigned char damage71[]{0x0F,0x57,0xC0,0x0F,0x2E,0xF0,0x48,0x89,0xB5,0x08,0x01,0x00,0x00,0x0F,0x86,0x5C,0x07,0x00,0x00};
    constexpr unsigned char event71[]{0x48,0x8B,0x07,0x48,0x8B,0x80,0x68,0x02,0x00,0x00,0x48,0x89,0xF9,0xFF,0x15,0xBF,0x19,0x94,0x0D};
    constexpr unsigned char multiply71[]{0xF3,0x0F,0x59,0x35,0x50,0x30,0xEF,0x0C};
    if (newer_) ready_ = ready_ &&
        !std::memcmp(image_ + 0x33AD90F, damage71, sizeof(damage71)) &&
        !std::memcmp(image_ + 0x33AE36E, event71, sizeof(event71)) &&
        !std::memcmp(image_ + 0x33AE49C, multiply71, sizeof(multiply71));
    else ready_ = ready_ && !std::memcmp(image_ + 0x2D2FB5, damage, sizeof(damage)) &&
        !std::memcmp(image_ + 0x2D3A0C, event, sizeof(event)) &&
        !std::memcmp(image_ + 0x2D3A79, multiply, sizeof(multiply));
    Logger::instance().info(ready_ ? "Criticals timing ready. Local damage is optional and cannot set remote damage."
        : "Criticals local damage unavailable. Timing remains independent of attack signatures.");
}
bool CurrentCriticalsModule::change(bool enable) noexcept {
    if (!ready_) return false;
    if (enable == patched_) return true;
    const auto& sites=newer_ ? sites71 : sites65;
    const std::size_t attack_begin=newer_ ? 0x33AD750 : 0x2D2CF0;
    const std::size_t attack_end=newer_ ? 0x33AE4D0 : 0x2D3AB2;
    std::vector<integration::NativePatchSet::Patch> patches;
    for (const auto& site : sites) {
        integration::NativePatchSet::Patch patch{};
        patch.address = image_ + site.rva; patch.size = site.size;
        const auto& before = enable ? site.before : site.after;
        const auto& after = enable ? site.after : site.before;
        std::copy_n(before.begin(), site.size, patch.before.begin());
        std::copy_n(after.begin(), site.size, patch.after.begin());
        patches.push_back(patch);
    }
    // Reject an instruction pointer inside the attack routine, as the original
    // adapter does. This does not inspect callers suspended inside a helper.
    const std::vector<integration::NativePatchSet::Range> idle{{image_ + attack_begin, attack_end - attack_begin}};
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (integration::NativePatchSet::apply(patches, idle)) { patched_ = enable; return true; }
        if (attempt < 2) Sleep(1);
    }
    return false;
}
bool CurrentCriticalsModule::available() const noexcept {
    return timing().movement && integration::WorldHud::instance().ready();
}
void CurrentCriticalsModule::set_boolean_setting(bool value) noexcept {
    if (value == local_ || (value && !ready_)) return;
    const std::lock_guard lock(mutex_);
    if (!enabled() || change(value)) local_ = value;
    else Logger::instance().info("Criticals could not change local damage. Previous setting retained.");
}
void CurrentCriticalsModule::on_enable() {
    if (!local_) return;
    const std::lock_guard lock(mutex_);
    if (!change(true)) {
        local_ = false;
        Logger::instance().info("Criticals could not enable local damage. Jump timing remains enabled.");
    }
}
void CurrentCriticalsModule::on_disable() {
    on_input_frame(false);
    {
        const std::lock_guard lock(mutex_);
        if (!patched_ || change(false)) return;
    }
    Logger::instance().info("Criticals restoration failed. Still active. Retry disabling or restart Minecraft.");
    set_enabled(true);
}
void CurrentCriticalsModule::on_input_frame(bool gameplay) noexcept {
    auto& t = timing();
    const bool watch = enabled() && gameplay && !FreecamModule::active();
    t.watching.store(watch);
    if (!watch) t.observed.store(0);
}
void CurrentCriticalsModule::observe(const void* player, const void* hit) noexcept {
    namespace ecs = integration::players;
    auto& t = timing();
    if (!t.watching.load() || !player || !hit) { t.observed.store(0); return; }
    const auto address = ecs::load<ecs::Address>(reinterpret_cast<ecs::Address>(player)+t.movement);
    if (!address || !*address) { t.observed.store(0); return; }
    using Motion = std::array<float,9>;
    const auto motion = ecs::load<Motion>(*address);
    if (!motion) { t.observed.store(0); return; }
    const auto step = (*motion)[1]-(*motion)[4];
    const auto velocity = (*motion)[7];
    int type{};
    std::memcpy(&type, static_cast<const unsigned char*>(hit)+0x18, sizeof(type));
    unsigned stage{};
    // Require actual descent. Gravity may already have made next tick's
    // velocity negative while the current tick is still rising or grounded.
    if (step > .001f && step < 1.5f) stage = 1;
    else if (step < -.001f && step > -3.f && velocity < 0) stage = type == 1 ? 3 : 2;
    t.stage.store(stage);
    t.generation.store(integration::WorldHud::instance().generation());
    t.observed.store(GetTickCount64());
}
std::wstring CurrentCriticalsModule::hud_line() const {
    auto& t = timing();
    const auto observed = t.observed.load();
    if (!t.watching.load() || !observed || GetTickCount64()-observed > 125 ||
        t.generation.load() != integration::WorldHud::instance().generation()) return {};
    switch (t.stage.load()) {
    case 1: return L"Crit  Rising";
    case 2: return L"Crit  Falling";
    case 3: return L"Crit  Hit now";
    default: return {};
    }
}
}
