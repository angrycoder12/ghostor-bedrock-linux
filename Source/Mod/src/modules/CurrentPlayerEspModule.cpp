#include "CurrentPlayerEspModule.hpp"
#include "FreecamModule.hpp"
#include "EspProjection.hpp"
#include "EspWireframe.hpp"
#include "../integration/WorldHud.hpp"
#include "../integration/CurrentPlayerComponents.hpp"
#include "../framework/Logger.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <memory>

namespace utility::modules {
namespace {
namespace ecs = integration::players;
using namespace esp_projection;
static_assert(ecs::index_mask + 1 == integration::esp::entity_slots);
struct Shape { Vec lower, upper; float width, height; };
struct Motion { Vec position, previous; };
struct Ray { Vec origin, direction; };
static_assert(sizeof(Shape) == 32);
bool sane(Vec p) { return std::abs(p.x)<32000000 && std::abs(p.z)<32000000 && std::abs(p.y)<100000; }
struct Box {
    std::uint32_t id;
    Vec lower, upper, movement{};
    ULONGLONG changed{};
};
using Boxes = std::vector<Box>;
struct Snapshot {
    Camera camera{};
    Vec position{};
    unsigned refresh{};
    std::shared_ptr<const Boxes> boxes;
    ULONGLONG when{}, sampled{};
    unsigned generation{};
};
struct State {
    std::atomic_bool ready{}, active{}, gameplay{};
    unsigned revision{}; // guarded by mutex
    std::size_t client_offset{}, movement_offset{};
    std::mutex mutex;
    Snapshot frame{};
    bool logged{}, logged_camera{}, logged_players{};
};
State& state() { static auto* data = new State; return *data; }
void reset() {
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    ++s.revision;
    s.frame = {};
}
bool relocated(Vec last, const Motion& motion) noexcept {
    // Use local tick positions, never ray interpolation or the Freecam eye.
    // A short teleport can reset both tick endpoints to the destination.
    const auto delta = motion.position - last;
    const auto step = motion.position - motion.previous;
    const float moved = dot(delta, delta);
    return moved >= 16.f || (moved >= .0625f && dot(step, step) < .000001f);
}
bool camera_for(ecs::Address actor, ecs::Address hit, Camera& cam, Motion& motion) {
    const auto& s = state();
    const auto movement = ecs::load<ecs::Address>(actor + s.movement_offset);
    const auto client = ecs::load<ecs::Address>(actor + s.client_offset);
    if (!movement || !*movement || !client || !*client) return false;
    const auto sample = ecs::load<Motion>(*movement);
    if (!sample || !sane(sample->position)) return false;
    motion = *sample;
    cam.origin = motion.position;
    const auto ray = ecs::load<Ray>(hit);
    bool has_ray = false;
    if (ray && sane(ray->origin) && sane(ray->direction)) {
        const auto delta = ray->origin - motion.position;
        const auto n = dot(ray->direction, ray->direction);
        if (dot(delta, delta) < 9 && n > 0.0001F && n < 4096) {
            cam.origin = ray->origin;
            cam.forward = ray->direction * (1.0F/std::sqrt(n));
            has_ray = true;
        }
    }
    // Different builds move the camera block within ClientInstance. Inspect
    // only the camera fields in a single local copy. A rotation must have
    // three unit orthogonal axes and matching opposing frustum plane pairs.
    std::array<float, 256> fields{};
    if (ecs::copy(*client + 0x300, fields.data(), sizeof(fields))) {
        for (std::size_t i = 0; i + 48 <= fields.size(); i += 2) {
            const Vec right{fields[i], fields[i+1], fields[i+2]};
            const Vec up{fields[i+4], fields[i+5], fields[i+6]};
            const Vec forward{-fields[i+8], -fields[i+9], -fields[i+10]};
            if (!(std::abs(dot(right,right)-1)<0.02F && std::abs(dot(up,up)-1)<0.02F &&
                  std::abs(dot(forward,forward)-1)<0.02F && std::abs(dot(right,up))<0.02F &&
                  std::abs(dot(right,forward))<0.02F && std::abs(dot(up,forward))<0.02F)) continue;
            esp_projection::Frustum planes{};
            std::memcpy(planes.planes, fields.data()+i+32, sizeof(planes));
            float x{}, y{};
            if (!esp_projection::scales(planes,x,y)) continue;
            if (has_ray && dot(forward, cam.forward) < 0.85F) continue;
            cam.right = right; cam.up = up; cam.forward = forward;
            cam.sx = x; cam.sy = y;
            return true;
        }
    }
    // A torn native sample should not change the FOV for a single frame.
    // The previous complete snapshot has a short expiry on the HUD thread.
    return false;
}

// Copy each page table once per player sample. A busy world otherwise needs
// nine Wine memory reads per player just to fetch a validated bounding box.
// The tables and their addresses live only for this game callback.
class Pages {
    std::vector<ecs::Address> pages_;
public:
    bool read(ecs::Address address, std::size_t entries_per_page) {
        const auto range = ecs::load<ecs::Range>(address);
        if (!range || !range->begin || range->end <= range->begin) return false;
        const auto bytes = range->end - range->begin;
        if (bytes % sizeof(ecs::Address)) return false;
        const auto count = (std::min)(bytes / sizeof(ecs::Address),
                                     integration::esp::entity_slots / entries_per_page);
        pages_.resize(count);
        return ecs::copy(range->begin, pages_.data(), count * sizeof(ecs::Address));
    }
    std::optional<std::uint32_t> slot(std::uint32_t id) const {
        const auto page = (id & ecs::index_mask) >> 11;
        if (page >= pages_.size() || !pages_[page]) return {};
        const auto packed = ecs::load<std::uint32_t>(pages_[page] + (id & 2047u)*4);
        if (!packed) return {};
        return ecs::checked_slot(id, *packed);
    }
    std::optional<Shape> shape(std::uint32_t index) const {
        const auto page = index >> 7;
        if (page >= pages_.size() || !pages_[page]) return {};
        return ecs::load<Shape>(pages_[page] + (index & 127u)*sizeof(Shape));
    }
};

std::shared_ptr<const Boxes> collect(const ecs::Entity& local, const Snapshot& previous, ULONGLONG now) {
    ecs::Pools pools;
    Pages players, shapes, bounds;
    if (!pools.collect(local.registry, true) || !players.read(pools.players+8, 2048) ||
        !players.slot(local.id) || !shapes.read(pools.shapes+8, 2048) ||
        !bounds.read(pools.shapes+0x50, 128)) return {};
    const auto list = ecs::load<ecs::Range>(pools.players + 0x20);
    if (!list || !list->begin || list->end <= list->begin) return {};
    const auto bytes = list->end - list->begin;
    if (bytes % sizeof(std::uint32_t) || bytes / sizeof(std::uint32_t) > integration::esp::entity_slots)
        return {};
    std::vector<std::uint32_t> ids(bytes / sizeof(std::uint32_t));
    if (!ecs::copy(list->begin, ids.data(), bytes)) return {};
    auto boxes = std::make_shared<Boxes>();
    boxes->reserve(ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto id = ids[i];
        if (id == local.id || players.slot(id) != i) continue;
        const auto index = shapes.slot(id);
        if (!index) continue;
        const auto box = bounds.shape(*index);
        if (!box || !sane(box->lower) || !sane(box->upper)) continue;
        const auto size = box->upper - box->lower;
        if (!(size.x>0.05F && size.x<4 && size.z>0.05F && size.z<4 && size.y>0.05F && size.y<5)) continue;
        Box item{id, box->lower, box->upper, {}, now};
        // Match the full generation-bearing ID. The shape is already in world
        // space. Repeated samples of one tick must not restart interpolation.
        if (previous.boxes && now - previous.sampled <= 100) {
            const auto& old = *previous.boxes;
            const auto it = std::lower_bound(old.begin(), old.end(), id,
                [](const Box& b, std::uint32_t key) { return b.id < key; });
            if (it != old.end() && it->id == id) {
                const Vec step = item.lower - it->lower;
                const float distance2 = dot(step, step);
                if (distance2 == 0) {
                    item.movement = it->movement;
                    item.changed = it->changed;
                } else if (distance2 < 16) {
                    item.movement = step;
                }
            }
        }
        boxes->push_back(item);
    }
    std::sort(boxes->begin(), boxes->end(), [](const Box& a, const Box& b) { return a.id < b.id; });
    return boxes;
}
}
void CurrentPlayerEspModule::set_layout(bool newer) noexcept {
    auto& s = state();
    s.client_offset = newer ? 0xDB0 : 0xD98;
    s.movement_offset = newer ? 0x248 : 0x240;
    s.ready.store(true);
}
bool CurrentPlayerEspModule::available() const noexcept { return state().ready.load(); }
void CurrentPlayerEspModule::on_enable() { reset(); state().active.store(true); }
void CurrentPlayerEspModule::on_disable() { state().active.store(false); reset(); }
void CurrentPlayerEspModule::on_input_frame(bool gameplay) noexcept {
    if (state().gameplay.exchange(gameplay) && !gameplay) reset();
}
void CurrentPlayerEspModule::capture(const void* actor, const void* hit) noexcept {
    auto& s = state();
    const bool tracking = s.active.load() && s.gameplay.load();
    const bool flying = FreecamModule::active();
    if ((!tracking && !flying) || !s.ready.load()) return;
    if (!actor || !hit) { reset(); return; }
    unsigned revision{};
    const auto generation = integration::WorldHud::instance().generation();
    const auto now = GetTickCount64();
    Snapshot next{};
    {
        const std::lock_guard lock(s.mutex);
        revision = s.revision;
        if (s.frame.generation == generation) {
            if (s.frame.when && now - s.frame.when < 12) return;
            next = s.frame;
        }
    }
    const auto address = reinterpret_cast<ecs::Address>(actor);
    Camera camera{};
    Motion motion{};
    if (!camera_for(address, reinterpret_cast<ecs::Address>(hit), camera, motion)) return;
    // Camera movement works even if the optional X11 ESP canvas is absent.
    if (flying) FreecamModule::camera(camera);
    if (!tracking) return;
    if (!next.when || now - next.when > 175 || relocated(next.position, motion)) {
        // Invalidate old geometry before a potentially unsuccessful scan.
        // Do not toggle the module or change the saved preference.
        const std::lock_guard lock(s.mutex);
        if (s.revision != revision || generation != integration::WorldHud::instance().generation() ||
            now < s.frame.when) return;
        revision = ++s.revision;
        s.frame = {};
        next = {};
    }
    next.position = motion.position;
    next.refresh = revision;
    if (!next.boxes || now - next.sampled >= 40) {
        const auto local = ecs::load<ecs::Entity>(address + 0x10);
        if (!local || !local->registry) { reset(); return; }
        try {
            auto updated = collect(*local, next, now);
            if (!updated) return;
            next.boxes = std::move(updated);
        } catch (...) {
            // Allocation failure in the overlay must never escape a game callback.
            return;
        }
        next.sampled = now;
    }
    next.when = now;
    next.camera = camera;
    next.generation = generation;
    const std::lock_guard lock(s.mutex);
    if (s.revision != revision || !s.active.load() || !s.gameplay.load() ||
        generation != integration::WorldHud::instance().generation() || now < s.frame.when) return;
    s.frame = std::move(next);
}

void CurrentPlayerEspModule::overlay_lines(integration::esp::Drawing& drawing,
                                           int width, int height) noexcept {
    auto& lines = drawing.lines;
    if (width <= 0 || height <= 0) return;
    auto& s = state();
    Snapshot copy{};
    {
        const std::lock_guard lock(s.mutex);
        copy = s.frame;
    }
    const auto now = GetTickCount64();
    if (!copy.boxes || now - copy.when > 175 ||
        copy.generation != integration::WorldHud::instance().generation()) return;
    drawing.refresh = copy.refresh;
    // A box sample may span several camera frames. Reproject from the latest
    // eye on each draw and keep the sample in player space for immediate exit.
    if (const auto origins = FreecamModule::origins()) copy.camera.origin = origins->eye;
    if (!s.logged_camera) {
        s.logged_camera = true;
        Logger::instance().info("PlayerESP: native camera validated.");
    }
    if (!s.logged_players && !copy.boxes->empty()) {
        s.logged_players = true;
        Logger::instance().info("PlayerESP: found another player in the current world.");
    }
    try {
        for (const auto& box : *copy.boxes) {
            const float remaining = 1 - (std::min)(1.0F, static_cast<float>(now - box.changed)/50.0F);
            const auto offset = box.movement * remaining;
            wireframe(copy.camera, box.lower - offset, box.upper - offset, width, height, lines);
        }
    } catch (...) {
        lines.clear();
        return;
    }
    if (!lines.empty() && !s.logged) {
        s.logged = true;
        Logger::instance().info("PlayerESP projected its first 3D wireframe for the Linux canvas.");
    }
}
}
