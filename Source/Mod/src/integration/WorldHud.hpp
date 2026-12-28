#pragma once
#include "CurrentPlayerComponents.hpp"
#include <atomic>
#include <cmath>
#include <mutex>

namespace utility::integration {
// The game callback publishes a world generation and sampled speeds. Only
// numeric identity tokens survive the callback, never a usable actor pointer.
class WorldHud final {
    struct Position { float x, y, z; };
    std::mutex mutex_;
    std::atomic<std::size_t> offset_{};
    std::atomic<unsigned> generation_{}, player_session_{};
    std::uintptr_t registry_{}, actor_{};
    std::uint32_t entity_{};
    ULONGLONG last_seen_{}, sampled_{};
    Position previous_{};
    bool measuring_{}, valid_{};
    float horizontal_{}, vertical_{};
public:
    static WorldHud& instance() noexcept {
        static auto* value = new WorldHud;
        return *value;
    }
    void configure(bool newer) noexcept { offset_.store(newer ? 0x248 : 0x240); }
    bool ready() const noexcept { return offset_.load() != 0; }
    unsigned generation() const noexcept { return generation_.load(); }
    // Unlike the display generation, a combat timer survives a short pause
    // with the same local player. Never carry it across a change of player.
    unsigned player_session() const noexcept { return player_session_.load(); }
    unsigned other_actor_session(const players::Entity& target) noexcept {
        const std::lock_guard lock(mutex_);
        return registry_ && target.registry == registry_ && target.id != entity_ ? player_session() : 0;
    }
    void measure(bool enabled) noexcept {
        const std::lock_guard lock(mutex_);
        if (enabled == measuring_) return;
        measuring_ = enabled;
        sampled_ = 0;
        valid_ = false;
    }
    void observe(const void* player) noexcept {
        const auto offset = offset_.load();
        if (!player || !offset) return;
        const auto address = reinterpret_cast<players::Address>(player);
        const auto* bytes = static_cast<const unsigned char*>(player);
        players::Address registry{};
        std::uint32_t entity{};
        std::memcpy(&registry, bytes+0x10, sizeof(registry));
        std::memcpy(&entity, bytes+0x18, sizeof(entity));
        if (!registry) return;
        const std::lock_guard lock(mutex_);
        const auto now = GetTickCount64();
        const bool changed = registry_ != registry || actor_ != address || entity_ != entity;
        if (changed) ++player_session_;
        if (changed || now-last_seen_ > 1250) {
            registry_ = registry;
            actor_ = address;
            entity_ = entity;
            sampled_ = 0;
            valid_ = false;
            ++generation_;
        }
        last_seen_ = now;
        if (!measuring_ || (sampled_ && now-sampled_ < 150)) return;
        players::Address movement{};
        std::memcpy(&movement, bytes+offset, sizeof(movement));
        const auto position = players::load<Position>(movement);
        if (!position || !std::isfinite(position->x) || !std::isfinite(position->y) || !std::isfinite(position->z)) {
            sampled_ = 0;
            valid_ = false;
            return;
        }
        const auto elapsed = now - sampled_;
        valid_ = sampled_ && elapsed <= 500;
        if (valid_) {
            const float rate = 1000.0F / static_cast<float>(elapsed);
            horizontal_ = std::hypot(position->x-previous_.x, position->z-previous_.z) * rate;
            vertical_ = (position->y-previous_.y) * rate;
            // Drop large discontinuities such as respawns and teleports.
            valid_ = horizontal_ < 120 && std::abs(vertical_) < 120;
        }
        previous_ = *position;
        sampled_ = now;
    }
    bool speed(float& horizontal, float& vertical) noexcept {
        const std::lock_guard lock(mutex_);
        if (!valid_ || GetTickCount64()-sampled_ > 500) return false;
        horizontal = horizontal_;
        vertical = vertical_;
        return true;
    }
};
}
