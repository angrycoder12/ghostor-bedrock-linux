#pragma once
#include "JetpackPolicy.hpp"
#include <cstdint>

namespace utility::modules::movement {
using jetpack::Velocity;
struct Motion { Velocity position, previous, velocity; };
struct Ray { Velocity origin, direction; };
static_assert(sizeof(Motion)==36 && sizeof(Ray)==24);

inline float squared(Velocity v) noexcept { return v.x*v.x + v.y*v.y + v.z*v.z; }
inline float distance2(Velocity a, Velocity b) noexcept {
    return squared({a.x-b.x, a.y-b.y, a.z-b.z});
}
inline bool valid(const Motion& motion, const Ray& ray) noexcept {
    const auto p = motion.position;
    const auto len = squared(ray.direction);
    return std::abs(p.x)<32000000 && std::abs(p.z)<32000000 && std::abs(p.y)<100000 &&
        jetpack::finite(motion.velocity) && distance2(p, motion.previous)<100 &&
        distance2(ray.origin,p)<9 && len>.0001F && len<4096;
}

// Original Speed limits horizontal velocity to 0.22 blocks per simulation
// step. Leave falling, jumping and larger impulses entirely alone.
inline bool accelerate(Velocity current, Velocity& out) noexcept {
    const float magnitude = std::hypot(current.x, current.z);
    if (!jetpack::finite(current) || magnitude < .005F || magnitude >= .22F) return false;
    const float scale = (std::min)(1.35F, .22F/magnitude);
    out = {current.x*scale, current.y, current.z*scale};
    return true;
}

class Controller {
    jetpack::Controller thrust_;
    Velocity position_{}, previous_{};
    std::uint64_t last_{};
    unsigned generation_{};
    bool initialized_{}, flying_{};
public:
    void reset() noexcept { initialized_=false; thrust_.reset(); }
    bool update(const Motion& motion, const Ray& ray, bool flying, float speed,
                unsigned generation, std::uint64_t now, Velocity& out) noexcept {
        if (!valid(motion,ray)) { reset(); return false; }
        if (!initialized_ || generation != generation_ || flying != flying_ ||
            now-last_>250 || distance2(position_,motion.position)>100) reset();
        // Several display frames can refer to one native movement step.
        // Accept a stationary Jetpack start without waiting for a jump.
        if (initialized_ && distance2(position_,motion.position)==0 &&
            distance2(previous_,motion.previous)==0 && (!flying || now-last_<50)) return false;
        position_=motion.position;
        previous_=motion.previous;
        last_=now;
        initialized_=true;
        generation_=generation;
        flying_=flying;
        if (!flying) return accelerate(motion.velocity,out);

        // The checked local pick already supplies the player's aim in world
        // space. Feed its angles into Ghostor's original 20 Hz controller.
        constexpr float degrees=57.295779513F;
        const auto d=ray.direction;
        return thrust_.update(std::atan2(-d.y,std::hypot(d.x,d.z))*degrees,
                              std::atan2(-d.x,d.z)*degrees, speed, motion.velocity,out);
    }
};
}
