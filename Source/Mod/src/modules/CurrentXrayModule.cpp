#include "CurrentXrayModule.hpp"
#include "XrayModule.hpp"
#include "FreecamModule.hpp"
#include "../integration/CurrentPlayerComponents.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/NativePatchSet.hpp"
#include "../framework/Logger.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <mutex>

namespace utility::modules {
namespace {
namespace mem = integration::players;
using Address = mem::Address;
using Point = std::array<int,3>;
using Render = void(__fastcall*)(void*,void*,void*);
using Dirty = void(__fastcall*)(void*,const Point*,const Point*,bool,bool,bool);

struct Layout {
    unsigned graphics, table, vector_load, constructor, name;
    unsigned renderer_player, position, coordinator, dirty, render, first, second, ambient_key;
};
constexpr Layout build71{0x13aa8850,0x10527620,0x5fa1e1a,0x5fa2310,0xe8,
    0x488,0x654,0x105d5b70,0x77e8ae0,0x5d0d930,0xe89502,0xe8965c,0x5f9ee95};
constexpr Layout build65{0x129fc4b0,0xf2c33b0,0x67f9fca,0x67fa4f0,0xe0,
    0x480,0x64c,0xf3297f0,0x7922bf0,0x535fe00,0x4e0b6a0,0x4e0b7ec,0x67f7233};

struct Graphics { Address table, block; LONG shape; float ambient; };
static_assert(sizeof(Graphics)==24);
static_assert(offsetof(Graphics,shape)==16 && offsetof(Graphics,ambient)==20);
struct Entry {
    Address address, block, type;
    std::size_t slot;
    LONG original;
    bool ore;
    volatile LONG* field() const noexcept {
        return reinterpret_cast<volatile LONG*>(address+
            (ore ? offsetof(Graphics,ambient) : offsetof(Graphics,shape)));
    }
    LONG replacement() const noexcept { return ore ? std::bit_cast<LONG>(0.f) : -1; }
};
struct State {
    std::atomic_bool ready{}, requested{}, applied{}, rejected{};
    std::mutex mutex;
    unsigned char* dispatch{};
    Address base{};
    Layout layout{};
    Render render{};
    Dirty dirty{};
    mem::Range registry{};
    std::vector<Entry> originals;
    Entry stone{};
    ULONGLONG retry{};
    int ring{-1}, center_x{}, center_z{};
};
State& state() { static auto* s = new State; return *s; }

bool block_name(Address type, const Layout& layout, char (&out)[160]) noexcept {
    // 65 stores a string. 71 may also hold a string_view, tagged after
    // the 32-byte MSVC string storage inside the hashed name.
    std::array<Address,5> fields{};
    if (!mem::copy(type+layout.name+8, fields.data(), sizeof(fields))) return false;
    const unsigned tag = layout.name == 0xe8 ? unsigned(fields[4]&255) : 0;
    if (tag > 1) return false;
    const auto size = tag ? fields[1] : fields[2];
    if (!size || size >= sizeof(out)) return false;
    if (!tag && (fields[3] < size || fields[3] > 65536)) return false;
    if (!tag && fields[3]<16) std::memcpy(out, fields.data(), size);
    else if (!mem::copy(fields[0], out, size)) return false;
    out[size] = 0;
    return true;
}

bool collect(State& s, mem::Range range) {
    if (!range.begin || range.end<=range.begin || (range.end-range.begin)%8 ||
        range.end-range.begin > 65536*8) return false;
    std::vector<Address> entries((range.end-range.begin)/8);
    if (!mem::copy(range.begin, entries.data(), range.end-range.begin)) return false;
    std::vector<Entry> saved;
    saved.reserve(entries.size());
    bool air{}, water{}, lava{}, diamond{}, debris{};
    Entry stone{};
    unsigned ores{};
    for (std::size_t i=0; i<entries.size(); ++i) {
        const auto addr = entries[i];
        if (!addr) continue;
        const auto g = mem::load<Graphics>(addr);
        if (!g || g->table != s.base+s.layout.table || !g->block ||
            g->shape < -1 || g->shape > 1024 || (addr&3)) return false;
        const auto type = mem::load<Address>(g->block+0x68).value_or(0);
        char name[160]{};
        if (!type || !block_name(type,s.layout,name)) continue;
        const std::string_view id(name);
        if (!id.starts_with("minecraft:")) continue;
        air |= id=="minecraft:air" && g->shape==-1;
        diamond |= id=="minecraft:diamond_ore";
        debris |= id=="minecraft:ancient_debris";
        water |= id=="minecraft:water" || id=="minecraft:flowing_water";
        lava |= id=="minecraft:lava" || id=="minecraft:flowing_lava";
        const bool ore = XrayModule::valuable(id);
        if (ore) {
            // Night vision lifts low light levels, but the mesh still bakes
            // in face darkening unless its ambient occlusion exponent is zero.
            if (!std::isfinite(g->ambient)) return false;
            ++ores;
            if (g->ambient!=0.f)
                saved.push_back({addr,g->block,type,i,std::bit_cast<LONG>(g->ambient),true});
            continue;
        }
        if (g->shape == -1 || XrayModule::retained(id, XrayModule::default_visibility)) continue;
        Entry e{addr,g->block,type,i,g->shape,false};
        if (id=="minecraft:stone" && g->shape==0) stone=e;
        saved.push_back(e);
    }
    // Do not publish a partial or unrecognized registry. Ore geometry,
    // textures, liquid animation and the actual world blocks stay untouched.
    if (!air || !stone.address || !water || !lava || !diamond || !debris || ores<21) return false;
    s.originals.swap(saved);
    s.stone = stone;
    s.registry = range;
    // Retain only writes we actually made, including when multiple registry
    // slots alias a single graphics object.
    std::erase_if(s.originals,[](const Entry& e) {
        return InterlockedCompareExchange(e.field(),e.replacement(),e.original)!=e.original;
    });
    s.applied.store(true);
    return true;
}

bool same_entry(const State& s, const Entry& e, mem::Range range) noexcept {
    if (!range.begin || range.end<=range.begin || e.slot >= (range.end-range.begin)/8 ||
        mem::load<Address>(range.begin+e.slot*8) != e.address) return false;
    const auto g = mem::load<Graphics>(e.address);
    return g && g->table == s.base+s.layout.table && g->block == e.block &&
        mem::load<Address>(g->block+0x68) == e.type;
}
void restore(State& s, mem::Range range) noexcept {
    // Revalidate each object against the live vector after resource reloads.
    // Never restore into a freed block or overwrite a third-party change.
    for (const auto& e : s.originals)
        if (same_entry(s,e,range))
            InterlockedCompareExchange(e.field(),e.original,e.replacement());
    s.originals.clear();
    s.applied.store(false);
    s.stone = {};
}

struct Node { Address next, prev, key, coordinator, control; };
void refresh(State& s, Address renderer) noexcept {
    if (s.ring<0) return;
    if (!s.ring) {
        const auto player = mem::load<Address>(renderer+s.layout.renderer_player).value_or(0);
        if (!player) return;
        // The detached view may already be far outside the resident grid.
        auto pos = mem::load<esp_projection::Vec>(player+s.layout.position);
        if (const auto origins = FreecamModule::origins()) pos = origins->anchor;
        if (!pos || !(std::abs(pos->x)<32000000 && std::abs(pos->z)<32000000)) return;
        s.center_x = int(std::floor(pos->x/16))*16;
        s.center_z = int(std::floor(pos->z/16))*16;
    }
    const auto head = mem::load<Address>(renderer+0x30).value_or(0);
    if (!head) return;
    auto node = mem::load<Address>(head).value_or(0);
    bool marked{};
    for (unsigned i=0; node && node!=head && i<16; ++i) {
        const auto item = mem::load<Node>(node);
        if (!item) break;
        node = item->next;
        if (!item->coordinator || mem::load<Address>(item->coordinator)!=s.base+s.layout.coordinator) continue;
        const auto mark = [&](int x0,int z0,int x1,int z1) {
            const Point low{s.center_x+x0*16,-64,s.center_z+z0*16};
            const Point high{s.center_x+x1*16+15,319,s.center_z+z1*16+15};
            s.dirty(reinterpret_cast<void*>(item->coordinator), &low,&high,false,true,false);
        };
        // Refresh near the camera first, then work outwards in chunk rings.
        const int r = (std::max)(2,s.ring);
        if (!s.ring) mark(-r,-r,r,r);
        else {
            mark(-r,-r,r,-r); mark(-r,r,r,r);
            mark(-r,-r+1,-r,r-1); mark(r,-r+1,r,r-1);
        }
        marked = true;
    }
    if (marked) s.ring = s.ring >= 96 ? -1 : (s.ring ? s.ring+1 : 3);
}

void update(State& s, Address renderer) {
    const std::lock_guard lock(s.mutex);
    const bool want = s.requested.load();
    if (!want && !s.applied.load() && s.ring<0) return;
    const auto range = mem::load<mem::Range>(s.base+s.layout.graphics);
    if (!range || !range->begin || range->end<=range->begin) return;
    if (s.applied.load() && (!want || range->begin!=s.registry.begin || range->end!=s.registry.end ||
        !same_entry(s,s.stone,*range) || mem::load<LONG>(s.stone.address+16)!=-1)) {
        restore(s,*range);
        s.ring=0;
        s.retry=0;
    }
    if (want && !s.applied.load() && GetTickCount64()>=s.retry) {
        const bool ok=collect(s,*range);
        if (ok) s.ring=0;
        else s.retry=GetTickCount64()+2500;
        if (!ok && !s.rejected.exchange(true))
            Logger::instance().info("Xray waiting for a complete graphics registry. No shapes changed.");
        if (ok) s.rejected.store(false);
    }
    refresh(s,renderer);
}
void __fastcall render_level(void* renderer, void* screen, void* frame) {
    auto& s=state();
    if (renderer) {
        try { update(s,reinterpret_cast<Address>(renderer)); }
        catch (...) { s.rejected.store(true); }
    }
    s.render(renderer,screen,frame);
}

bool install(const Layout& l) {
    auto& s=state();
    if (!s.dispatch || !integration::running_under_wine()) return false;
    auto* base=reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    const auto rip = [&](unsigned address) {
        std::int32_t displacement{};
        std::memcpy(&displacement,base+address+3,4);
        return address+7+displacement;
    };
    // Verify the resource parser really writes this float into BlockGraphics.
    constexpr char key[] = "ambient_occlusion_exponent";
    const bool newer = l.name==0xe8;
    if (std::memcmp(base+l.ambient_key,"\x48\x8d\x15",3) ||
        std::memcmp(base+rip(l.ambient_key),key,sizeof(key)) ||
        (newer ? std::memcmp(base+l.ambient_key+50,"\xf3\x41\x0f\x11\x46\x14",6)
               : std::memcmp(base+l.ambient_key+50,"\xf3\x41\x0f\x11\x44\x24\x14",7))) return false;
    if (std::memcmp(base+l.vector_load,"\x48\x8b\x1d",3) ||
        std::memcmp(base+l.vector_load+7,"\x4c\x8b\x35",3) ||
        rip(l.vector_load)!=l.graphics || rip(l.vector_load+7)!=l.graphics+8 ||
        std::memcmp(base+l.constructor,"\x48\x8d\x05",3) || rip(l.constructor)!=l.table ||
        std::memcmp(base+l.constructor+7,"\x48\x89\x03\x4c\x89\x73\x08\x48\xb8\0\0\0\0\0\0\x80\x3f\x48\x89\x43\x10",21) ||
        std::memcmp(base+l.dirty,"\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x55\x53\x48\x81\xec\x88\0\0\0",19)) return false;
    std::vector<integration::NativePatchSet::Patch> patches;
    for (const auto site : {l.first,l.second}) {
        auto* call=base+site;
        if (std::memcmp(call-6,"\x4c\x89\xea\x4d\x89\xf8\xe8",7)) return false;
        std::int32_t old{};
        std::memcpy(&old,call+1,4);
        if (site+5+old!=l.render) return false;
        const auto distance = reinterpret_cast<std::intptr_t>(s.dispatch)-reinterpret_cast<std::intptr_t>(call+5);
        if (distance<INT32_MIN || distance>INT32_MAX) return false;
        integration::NativePatchSet::Patch patch{};
        patch.address=call; patch.size=5;
        std::memcpy(patch.before.data(),call,5);
        patch.after=patch.before;
        const auto displacement=static_cast<std::int32_t>(distance);
        std::memcpy(patch.after.data()+1,&displacement,4);
        patches.push_back(patch);
    }
    s.base=reinterpret_cast<Address>(base);
    s.layout=l;
    s.render=reinterpret_cast<Render>(base+l.render);
    s.dirty=reinterpret_cast<Dirty>(base+l.dirty);
    return integration::NativePatchSet::apply(patches);
}
}
void* CurrentXrayModule::callback() noexcept { return reinterpret_cast<void*>(&render_level); }
void CurrentXrayModule::set_dispatch(unsigned char* dispatch) noexcept { state().dispatch=dispatch; }
bool CurrentXrayModule::available() const noexcept { return state().ready.load(); }
bool CurrentXrayModule::showing() noexcept { return state().applied.load(); }
void CurrentXrayModule::on_register(EventBus&) {
    const auto host=integration::current_layout();
    auto& s=state();
    if (!s.ready.load()) s.ready.store(host==integration::HostLayout::bedrock71 ? install(build71) :
                                     host==integration::HostLayout::bedrock65 && install(build65));
    Logger::instance().info(available() ? "Xray terrain renderer ready." : "Xray unsupported renderer layout.");
}
void CurrentXrayModule::on_enable() { state().requested.store(true); }
void CurrentXrayModule::on_disable() { state().requested.store(false); }
std::wstring CurrentXrayModule::hud_line() const {
    return !showing() && state().rejected.load() ? L"Xray  Waiting for terrain" : L"";
}
}
