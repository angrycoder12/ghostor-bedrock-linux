#include "CurrentGhostHandModule.hpp"
#include "../integration/CurrentReachLayout.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../framework/Logger.hpp"
#include <intrin.h>
#include <cstring>

namespace utility::modules {
namespace {
constexpr std::size_t opcode_index = 13;
constexpr unsigned char vanilla = 0x77, through_blocks = 0xEB;
}
CurrentGhostHandModule::~CurrentGhostHandModule() { on_disable(); }
void CurrentGhostHandModule::on_register(EventBus&) {
    if (!integration::running_under_wine()) return;
    const auto host=integration::current_layout();
    const bool newer=host==integration::HostLayout::bedrock71;
    if (!newer && host!=integration::HostLayout::bedrock65) return;
    using A=integration::Reach65;
    using B=integration::Reach71;
    auto* image=reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    branch_=image+(newer ? B::occlusion_branch : A::occlusion_branch);
    original_=newer ? B::occlusion_branch_bytes : A::occlusion_branch_bytes;
    const auto& destination=newer ? B::occlusion_target_bytes : A::occlusion_target_bytes;
    ready_=!std::memcmp(branch_,original_.data(),original_.size()) &&
        !std::memcmp(image+(newer ? B::occlusion_target : A::occlusion_target),destination.data(),destination.size());
    Logger::instance().info(ready_ ? "Ghost Hand ready for all entities."
        : "Ghost Hand unavailable: picker signatures do not match.");
}
bool CurrentGhostHandModule::change(bool enable) noexcept {
    if (!ready_) return false;
    auto expected = original_;
    expected[opcode_index] = enable ? vanilla : through_blocks;
    if (std::memcmp(branch_, expected.data(), expected.size())) return false;
    auto* target = branch_ + opcode_index;
    DWORD protection{};
    if (!VirtualProtect(target, 1, PAGE_EXECUTE_READWRITE, &protection)) return false;
    // Both instructions have identical length and branch destination. Only the
    // opcode changes atomically; there is no relay or retained module pointer.
    const bool changed = static_cast<unsigned char>(_InterlockedCompareExchange8(
        reinterpret_cast<volatile char*>(target), static_cast<char>(enable ? through_blocks : vanilla),
        static_cast<char>(expected[opcode_index]))) == expected[opcode_index];
    FlushInstructionCache(GetCurrentProcess(), target, 1);
    DWORD ignored{}; VirtualProtect(target, 1, protection, &ignored);
    return changed;
}
void CurrentGhostHandModule::on_enable() {
    if (patched_) return;
    if (change(true)) patched_ = true;
    else {
        Logger::instance().info("Ghost Hand could not enable: picker branch changed or write refused.");
        set_enabled(false);
    }
}
void CurrentGhostHandModule::on_disable() {
    if (!patched_) return;
    if (change(false)) patched_ = false;
    else {
        Logger::instance().info("Ghost Hand restoration failed. Still active. Retry disabling or restart Minecraft.");
        set_enabled(true);
    }
}
}
