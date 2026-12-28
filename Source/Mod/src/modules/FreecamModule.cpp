#include "FreecamModule.hpp"
#include "FreecamMotion.hpp"
#include "../framework/Logger.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/NativePatchSet.hpp"
#include "../integration/WorldHud.hpp"
#include <chrono>
#include <cstring>
#include <mutex>

namespace utility::modules {
namespace {
using namespace freecam;
using Clock = std::chrono::steady_clock;
using Setup = void(__fastcall*)(void*, void*, float);
using PrepareWorld = void(__fastcall*)(void*, void*, void*);
using CreateView = void*(__fastcall*)(void*, void*, void*, std::uintptr_t);
using ExtractInput = void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, void*, std::uintptr_t, std::uintptr_t);

struct Layout {
    std::uint32_t renderer_table, position, inverse, camera_member;
    std::uint32_t setup, main_call, draw_call, inverse_store;
    std::uint32_t prepare, prepare_call, create_view, view_call, extract, input_registration;
    unsigned char stack_store;
};
// Setup produces both the camera pair and the independent inverse translation.
// The primary path copies its pair into the world update before the draw pass.
constexpr Layout build71{0x1051b550,0x654,0x1024,0x488,
    0x5d6ecb0,0xe86316,0xe890a6,0x5d6f54b,0x5d07680,0xe86bbc,
    0x5d4d0b0,0x5cc2635,0x7b5da60,0x7b68c3c,0xb8};
constexpr Layout build65{0xf248fb0,0x64c,0x101c,0x480,
    0x53b3710,0x4e09211,0x4e0b25d,0x53b3fab,0x5359ae0,0x4e09a31,
    0x5391c90,0x5312ee5,0x6d51d50,0x6d64506,0xd0};

// Frame parameters + 0x4d select the player's section traversal. The
// neighboring byte controls shadows. Mode 0 walks the resident grid in
// X/Z order, then advances Y until the native section count is exhausted.
struct Sections {
    std::uint32_t selector_call, selector, factory, jump_table, grid_table, walk, selected;
};
constexpr Sections sections71{0x5d0cc91,0x5d3a5c0,0x5d3a830,0x1051cc98,0x1051c5b0,0x5cf4ac0,0x9b8};
constexpr Sections sections65{0x535f0f1,0x537e8f0,0x537eb60,0xf24ac70,0xf24a530,0x5346b80,0x9b0};
constexpr unsigned player_mode = 0x4d;

bool verified_sections(const unsigned char* image, const Layout& l, const Sections& v) noexcept {
    const auto word = [image](unsigned at) {
        std::int32_t n{};
        std::memcpy(&n, image+at, sizeof(n));
        return n;
    };
    const auto pointer = [image](unsigned at) {
        const unsigned char* target{};
        std::memcpy(&target, image+at, sizeof(target));
        return target;
    };
    const auto relative = [&](unsigned end) { return std::int64_t(end) + word(end-4); };
    const auto at = l.prepare_call;
    // Check the stack-local mode byte, the parameter base passed to prepare,
    // and the player-camera selector that reads it on this build.
    if (std::memcmp(image+at-20, "\xc6\x85", 2) ||
        std::memcmp(image+at-14, "\x05\x4c\x8d\x85", 4) ||
        std::int64_t(word(at-18)) - word(at-10) != player_mode ||
        std::memcmp(image+v.selector_call-7, "\x0f\xb6\x53\x4d\x48\x89\xf9\xe8", 8) ||
        relative(v.selector_call+5) != v.selector ||
        pointer(l.renderer_table+0xd0) != image+v.selector ||
        word(v.selector+0xf6) != static_cast<int>(v.selected) ||
        relative(v.selector+0x15d) != v.factory) return false;

    // Verify mode 0 reaches the full-grid implementation, including the
    // append of XYZ triples and the increment of the vertical layer.
    return std::memcmp(image+v.factory+0x23, "\x80\xfa\x05", 3) == 0 &&
        relative(v.factory+0x3d) == v.jump_table &&
        std::int64_t(v.jump_table)+word(v.jump_table) == v.factory+0x46 &&
        relative(v.factory+0xe8) == v.grid_table &&
        pointer(v.grid_table+8) == image+v.walk &&
        std::memcmp(image+v.walk+0x1f3, "\x44\x89\x2a\x8b\x45\x04\x89\x42\x04\x8b\x45\x08\x89\x42\x08\x48\x83\x47\x28\x0c", 20) == 0 &&
        std::memcmp(image+v.walk+0x2b8, "\x0f\x9d\xc0\x0f\x4d\x4d\xf8\x41\x01\xc7", 10) == 0;
}

struct Pair { Vec eye, target; };
static_assert(sizeof(Pair)==24);
struct Flight {
    unsigned generation{};
    Camera basis{};
    Position position{};
    Pair anchor{};
    std::uintptr_t camera_id{};
    Intent input{};
    Clock::time_point last{}, sample{}, direction{};
    bool started{};
};
struct State {
    std::atomic_bool ready{}, running{};
    std::atomic<float> speed{6.f};
    std::mutex mutex;
    Flight flight{};
    unsigned char* dispatch{};
    const void* renderer_table{};
    Layout layout{};
    Sections sections{};
    bool grid_supported{}, grid_confirmed{}, grid_reported{};
    Setup setup{};
    PrepareWorld prepare{};
    CreateView view{};
    ExtractInput extract{};
    bool reported{};
};
State& state() { static auto* s = new State; return *s; }

// Called under the state lock. Never carry camera coordinates into another
// world, even if Minecraft reuses the same renderer or player allocation.
Flight& current(State& s) noexcept {
    const auto generation = integration::WorldHud::instance().generation();
    if (s.flight.generation != generation) {
        s.flight = {};
        s.flight.generation = generation;
    }
    return s.flight;
}

void __fastcall input_frame(std::uintptr_t abilities, std::uintptr_t movement, std::uintptr_t flags,
                            void* raw, std::uintptr_t sneaking, std::uintptr_t water) {
    auto& s = state();
    s.extract(abilities, movement, flags, raw, sneaking, water);
    if (!raw || !s.running.load()) return;
    const std::lock_guard lock(s.mutex);
    if (!s.running.load()) return;
    auto& flight = current(s);
    flight.input = take_input(raw);
    flight.sample = Clock::now();
}

bool player_camera(const State& s, const void* camera) noexcept {
    if (!camera || !s.running.load()) return false;
    const void* table{};
    std::memcpy(&table,camera,sizeof(table));
    return table == s.renderer_table;
}

void write_pose(const State& s, unsigned char* camera, const Flight& f, bool preparing) noexcept {
    const auto point = f.position.point();
    const Pair view{point,point};
    const Vec translation = point * -1.f;
    // The level update uses the pair to place its chunk window. Its actor
    // and block renderers use a separate negative world translation instead.
    const auto& pair = preparing ? f.anchor : view;
    std::memcpy(camera+s.layout.position,&pair,sizeof(pair));
    std::memcpy(camera+s.layout.inverse,&translation,sizeof(translation));
}

void setup_pose(void* renderer, bool preparing) noexcept {
    auto& s = state();
    if (!player_camera(s,renderer)) return;
    auto* camera = static_cast<unsigned char*>(renderer);
    const std::lock_guard lock(s.mutex);
    if (!s.running.load()) return;
    auto& f = current(s);
    const auto now = Clock::now();
    if (!f.generation || f.sample == Clock::time_point{} || f.direction == Clock::time_point{}) return;
    const auto id = reinterpret_cast<std::uintptr_t>(camera);
    if (!f.started || f.camera_id != id) {
        Pair native{};
        std::memcpy(&native,camera+s.layout.position,sizeof(native));
        const auto valid = [](Vec v) {
            return std::abs(v.x)<32000000 && std::abs(v.y)<100000 && std::abs(v.z)<32000000;
        };
        if (!valid(native.eye) || !valid(native.target)) return;
        f.anchor = native;
        f.camera_id = id;
        f.position = Position(native.eye);
        f.started = true;
        f.last = now;
    }
    // Advance only once. Rebuilding a view or drawing another pass must not
    // move the terrain away from the origin captured for actors this frame.
    if (preparing) {
        if (now-f.sample < std::chrono::milliseconds(250) && now-f.direction < std::chrono::milliseconds(250))
            f.position.advance(f.basis,f.input,s.speed.load(),std::chrono::duration<double>(now-f.last).count());
        f.last = now;
    }
    write_pose(s,camera,f,preparing);
}
void __fastcall setup_main(void* renderer, void* camera, float alpha) {
    state().setup(renderer,camera,alpha);
    setup_pose(renderer,true);
}
void __fastcall setup_draw(void* renderer, void* camera, float alpha) {
    state().setup(renderer,camera,alpha);
    setup_pose(renderer,false);
}
void __fastcall prepare_world(void* level, void* screen, void* parameters) {
    auto& s = state();
    unsigned char* camera{};
    if (level && s.running.load())
        std::memcpy(&camera,static_cast<unsigned char*>(level)+s.layout.camera_member,sizeof(camera));
    // The section coordinator also reads the inverse translation. Holding
    // only the X/Z chunk center lets a vertical flight move the section grid.
    // Actor transforms were copied earlier. Keep the whole XYZ residency
    // pass at the original center, then restore the draw translation.
    bool anchored{};
    if (player_camera(s,camera)) {
        const std::lock_guard lock(s.mutex);
        const auto& f=current(s);
        if (s.running.load() && f.started && f.camera_id==reinterpret_cast<std::uintptr_t>(camera)) {
            const auto inverse=f.anchor.target * -1.f;
            std::memcpy(camera+s.layout.position,&f.anchor,sizeof(f.anchor));
            std::memcpy(camera+s.layout.inverse,&inverse,sizeof(inverse));
            anchored=true;
        }
    }
    // Anchoring alone leaves the normal distance-field culler at the
    // player's eye, so it can reject underground sections seen by Freecam.
    // Use the game's full grid only for this player pass. The engine owns
    // the grid, its bounds, mesh scheduling, and all world lifetime changes.
    auto* mode = anchored && s.grid_supported && parameters
        ? static_cast<unsigned char*>(parameters) + player_mode : nullptr;
    const bool full = mode && (*mode == 3 || *mode == 5);
    if (full) {
        struct Restore {
            unsigned char* byte;
            unsigned char value;
            ~Restore() { *byte = value; }
        } restore{mode, *mode};
        *mode = 0;
        s.prepare(level,screen,parameters);
    } else {
        s.prepare(level,screen,parameters);
    }
    if (!anchored || !s.running.load()) return;
    unsigned char* live{};
    std::memcpy(&live,static_cast<unsigned char*>(level)+s.layout.camera_member,sizeof(live));
    if (live!=camera || !player_camera(s,live)) return;
    const std::lock_guard lock(s.mutex);
    const auto& f=current(s);
    if (s.running.load() && f.started && f.camera_id==reinterpret_cast<std::uintptr_t>(live)) {
        if (full && live[s.sections.selected] == 0) s.grid_confirmed = true;
        write_pose(s,live,f,true);
    }
}
void* __fastcall create_view(void* renderer, void* out, void* screen, std::uintptr_t client) {
    auto& s = state();
    auto* result = s.view(renderer,out,screen,client);
    if (!out || result!=out || !player_camera(s,renderer)) return result;
    const std::lock_guard lock(s.mutex);
    const auto& f = current(s);
    if (s.running.load() && f.started && f.camera_id==reinterpret_cast<std::uintptr_t>(renderer)) {
        const auto eye = f.position.point();
        const Pair view{eye,eye};
        std::memcpy(out,&view,sizeof(view));
    }
    return result;
}

bool install(const Layout& l) {
    auto& s = state();
    if (!s.dispatch || !integration::running_under_wine()) return false;
    auto* image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    using PatchSet = integration::NativePatchSet;
    std::vector<PatchSet::Patch> patches;
    const auto add = [&](std::uint32_t site, std::uint32_t target, unsigned slot,
                         std::array<unsigned char,6> before, std::array<unsigned char,5> after) {
        auto* start = image + site;
        const bool registration = slot == 2;
        const int size = registration ? 7 : 5;
        if (std::memcmp(start-6, before.data(), 6) || std::memcmp(start+size, after.data(), 5)) return false;
        if (registration ? std::memcmp(start, "\x48\x8d\x05", 3) != 0 : *start != 0xe8) return false;
        std::int32_t original{};
        std::memcpy(&original, start+size-4, 4);
        if (std::int64_t(site)+size+original != target) return false;
        const auto delta = reinterpret_cast<std::intptr_t>(s.dispatch + 16*slot) -
                           reinterpret_cast<std::intptr_t>(start+size);
        if (delta < INT32_MIN || delta > INT32_MAX) return false;
        PatchSet::Patch patch{};
        patch.address = start;
        patch.size = size;
        std::memcpy(patch.before.data(), start, size);
        patch.after = patch.before;
        const auto offset = static_cast<std::int32_t>(delta);
        std::memcpy(patch.after.data()+size-4, &offset, 4);
        patches.push_back(patch);
        return true;
    };
    // Both the update and draw call must refer to this build's player camera.
    std::uint32_t member{};
    std::memcpy(&member,image+l.draw_call+9,sizeof(member));
    if (member!=l.camera_member) return false;
    const auto* store = image+l.inverse_store;
    const auto field = [store](unsigned offset, unsigned expected) {
        std::uint32_t actual{};
        std::memcpy(&actual,store+offset,4);
        return actual==expected;
    };
    if (std::memcmp(store,"\xf2\x0f\x10\x86",4) || !field(4,l.position+12) ||
        std::memcmp(store+8,"\x0f\x57\x05",3) || std::memcmp(store+15,"\x0f\x13\x86",3) ||
        !field(18,l.inverse) || std::memcmp(store+22,"\xb8\0\0\0\x80\x33\x86",7) ||
        !field(29,l.position+20) || std::memcmp(store+33,"\x89\x86",2) || !field(35,l.inverse+8)) return false;
    if (!add(l.main_call,l.setup,0,{0,0,0x48,0x8b,0x53,0x18},{0x90,0x0f,0x57,0xc0,0x0f}) ||
        !add(l.draw_call,l.setup,3,{0,0,0x48,0x8b,0x56,0x18},{0x90,0x49,0x8b,0x8f,static_cast<unsigned char>(l.camera_member)}) ||
        !add(l.prepare_call,l.prepare,4,{0x4c,0x89,0xf1,0x48,0x89,0xda},{0x90,0x8b,0x43,0x74,0x31}) ||
        !add(l.view_call, l.create_view, 1, {2,0,0,0x41,0x89,0xc1}, {0x90,0x48,0x8b,0xb5,0x98}) ||
        !add(l.input_registration, l.extract, 2, {0x46,0x60,0xff,0xff,0xff,0xff}, {0x48,0x89,0x85,l.stack_store,1}))
        return false;
    s.renderer_table = image+l.renderer_table;
    s.layout = l;
    s.sections = l.renderer_table == build71.renderer_table ? sections71 : sections65;
    s.grid_supported = verified_sections(image, l, s.sections);
    if (!s.grid_supported)
        Logger::instance().info("Freecam section layout mismatch. Keeping native visibility.");
    s.setup = reinterpret_cast<Setup>(image+l.setup);
    s.prepare = reinterpret_cast<PrepareWorld>(image+l.prepare);
    s.view = reinterpret_cast<CreateView>(image+l.create_view);
    s.extract = reinterpret_cast<ExtractInput>(image+l.extract);
    return PatchSet::apply(patches);
}
}

std::array<void*,5> FreecamModule::callbacks() noexcept {
    return {reinterpret_cast<void*>(&setup_main),reinterpret_cast<void*>(&create_view),reinterpret_cast<void*>(&input_frame),
            reinterpret_cast<void*>(&setup_draw),reinterpret_cast<void*>(&prepare_world)};
}
void FreecamModule::set_dispatch(unsigned char* dispatch) noexcept { state().dispatch = dispatch; }
void FreecamModule::on_register(EventBus&) {
    auto& s = state();
    const auto layout = integration::current_layout();
    if (!s.ready.load()) s.ready.store(layout == integration::HostLayout::bedrock71 ? install(build71) :
                                      layout == integration::HostLayout::bedrock65 && install(build65));
    Logger::instance().info(s.ready.load() ? "Freecam camera and local movement adapters ready."
                                          : "Freecam unavailable. Camera or movement layout validation failed.");
}
bool FreecamModule::available() const noexcept { return state().ready.load(); }
float FreecamModule::value() const noexcept { return state().speed.load(); }
void FreecamModule::set_value(float speed) noexcept {
    if (std::isfinite(speed)) state().speed.store(std::clamp(std::round(speed), minimum_value(), maximum_value()));
}
void FreecamModule::adjust_value(int direction) noexcept { set_value(value()+direction); }
void FreecamModule::on_enable() { on_input_frame(false); }
void FreecamModule::on_disable() { on_input_frame(false); }
void FreecamModule::on_input_frame(bool gameplay) noexcept {
    auto& s = state();
    const bool run = enabled() && gameplay && available();
    bool report{}, report_grid{};
    {
        const std::lock_guard lock(s.mutex);
        if (s.running.exchange(run) != run) s.flight = {};
        report_grid = run && s.grid_confirmed && !s.grid_reported;
        if (report_grid) s.grid_reported = true;
        report = run && !s.reported && s.flight.started;
    }
    if (report_grid) Logger::instance().info("Freecam confirmed full-grid section traversal.");
    if (report) {
        s.reported = true;
        Logger::instance().info("Freecam received local input and positioned the render camera.");
    }
}
bool FreecamModule::active() noexcept { return state().running.load(); }
std::optional<FreecamModule::Origins> FreecamModule::origins() noexcept {
    auto& s = state();
    if (!s.running.load()) return std::nullopt;
    const std::lock_guard lock(s.mutex);
    const auto& f = current(s);
    if (!s.running.load() || !f.started) return std::nullopt;
    return Origins{f.anchor.eye,f.position.point()};
}
void FreecamModule::camera(const Camera& camera) noexcept {
    auto& s = state();
    const std::lock_guard lock(s.mutex);
    if (!s.running.load()) return;
    auto& f = current(s);
    f.basis = camera;
    f.direction = Clock::now();
}
}
