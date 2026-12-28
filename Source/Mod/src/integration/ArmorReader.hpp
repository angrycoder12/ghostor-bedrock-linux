#pragma once
#include "ArmorFrame.hpp"
#include "CurrentPlayerComponents.hpp"
#include "NavigationInventoryAccess.hpp"
#include <atomic>
#include <mutex>

namespace utility::integration::armor {
using players::Address;
using players::load;
using players::Range;

// Both supported builds use the same EnTT component and SimpleContainer.
// The name representation and the durability field changed in 1.26.71.
struct Layout {
    unsigned equipment_type, armor_member, container_size, items, stride, durability_getter;
    unsigned name, max_damage;
};
inline constexpr Layout v65{0x297a59a,0x297a617,0x297a146,0x297a153,0x2ade2e,0x1a5b520,0x128,0x150};
inline constexpr Layout v71{0x33cd16a,0x33cd1e7,0x33ccd16,0x33ccd23,0x1e5c85e,0x324f880,0x130,0x160};
inline constexpr unsigned equipment_id=0xb06141a9; // ActorEquipmentComponent
inline bool verified(const unsigned char* image, const Layout& layout) noexcept {
    if (!image) return false;
    const auto match=[&](unsigned at,std::initializer_list<unsigned char> pattern) {
        return std::memcmp(image+at,pattern.begin(),pattern.size())==0;
    };
    return match(layout.equipment_type,{0xa9,0x41,0x61,0xb0}) &&
        match(layout.armor_member,{0xc1,0xe2,4,0x48,0x8b,0x44,0x10,8}) &&
        match(layout.container_size,{0xc7,0x80,0x98,1,0,0,5,0,0,0}) &&
        match(layout.items,{0x48,0x81,0xc1,0xa0,1,0,0}) &&
        match(layout.stride,{0x48,0x69,0xc2,0x98,0,0,0}) &&
        match(layout.durability_getter,{0x0f,0xb7,0x81,static_cast<unsigned char>(layout.max_damage),1,0,0,0xc3});
}
struct Equipment { Address hands, armor; };
static_assert(sizeof(Equipment)==16);
inline Address equipped(const players::Entity& local) noexcept {
    if (!local.registry) return 0;
    const auto buckets=load<Range>(local.registry+0x48);
    const auto records=load<Range>(local.registry+0x68);
    if (!buckets || !records || !buckets->begin || !records->begin ||
        buckets->end<=buckets->begin || records->end<=records->begin) return 0;
    const auto count=(buckets->end-buckets->begin)/sizeof(Address);
    const auto size=(records->end-records->begin)/sizeof(players::Record);
    if (!count || count>65536 || (count&(count-1)) || !size || size>4096) return 0;
    auto index=load<Address>(buckets->begin+(equipment_id&(count-1))*sizeof(Address)).value_or(size);
    for (unsigned hop=0; hop<32 && index<size; ++hop) {
        const auto rec=load<players::Record>(records->begin+index*sizeof(players::Record));
        if (!rec) break;
        if (rec->type==equipment_id) {
            const auto gear=players::component<Equipment>(rec->pool,local.id);
            return gear ? gear->armor : 0;
        }
        index=rec->next;
    }
    return 0;
}

inline std::string_view identifier(Address item,const Layout& layout,char (&text)[128]) noexcept {
    const auto at=item+layout.name;
    const auto variant=layout.name==v71.name ? load<unsigned char>(at+32).value_or(255) : 0;
    if (variant>1) return {};
    const auto size=load<Address>(at+(variant?8:16)).value_or(0);
    if (!size || size>=sizeof(text)) return {};
    Address chars=at;
    if (variant) chars=load<Address>(at).value_or(0);
    else {
        const auto cap=load<Address>(at+24).value_or(0);
        if (size>cap || cap>65536) return {};
        if (cap>=16) chars=load<Address>(at).value_or(0);
    }
    if (!players::copy(chars,text,size)) return {};
    std::string_view name(text,size);
    if (const auto colon=name.find(':'); colon!=name.npos) name.remove_prefix(colon+1);
    return name;
}
struct Material { std::string_view name; unsigned tint; };
inline Material material(std::string_view id) noexcept {
    if (id.starts_with("diamond_")) return {"Diamond",0x3cded3};
    if (id.starts_with("netherite_")) return {"Netherite",0x887b91};
    if (id.starts_with("golden_") || id.starts_with("gold_")) return {"Gold",0xffc539};
    if (id.starts_with("chainmail_")) return {"Chain",0x8eacc1};
    if (id.starts_with("leather_")) return {"Leather",0xbb7647};
    if (id.starts_with("turtle_")) return {"Turtle",0x5fc887};
    if (id.starts_with("copper_")) return {"Copper",0xe88b60};
    if (id.starts_with("iron_")) return {"Iron",0xc1cfd9};
    if (id=="elytra") return {"Elytra",0xa297cf};
    return {"",0xc1cfd9};
}
inline bool enchanted(Address tag) noexcept {
    // The Bedrock item glint test uses the ench ListTag (type 9).
    Address node{};
    return tag && navigation_native::nbt_node(tag,"ench",node,players::copy) &&
           node && load<unsigned char>(node+0x68).value_or(0)==9;
}
inline Piece read_piece(Address stack,unsigned slot,const Layout& layout) noexcept {
    // Never infer "undamaged" from a failed read. Empty and non-damageable
    // items, e.g. a carved pumpkin, do not have durability to display.
    if (load<unsigned char>(stack+0x22).value_or(0)!=1) return {};
    const auto weak=load<Address>(stack+8).value_or(0);
    const auto item=weak ? load<Address>(weak).value_or(0) : 0;
    const auto tag=load<Address>(stack+0x10);
    if (!item || !tag) return {};
    const auto maximum=load<short>(item+layout.max_damage).value_or(0);
    if (maximum<=0) return {};
    int damage{};
    bool present{};
    if (!navigation_native::nbt_integer(*tag,"Damage",damage,present,players::copy) ||
        damage<0 || damage>maximum) return {};
    char text[128]{};
    const auto name=identifier(item,layout,text);
    const auto shape=slot==1 && name=="elytra" ? Shape::wings : static_cast<Shape>(slot);
    auto kind=material(name);
    if (kind.name=="Leather" && *tag) {
        int dye{};
        bool dyed{};
        for (const auto key:{"customColor","CustomColor"}) {
            if (navigation_native::nbt_integer(*tag,key,dye,dyed,players::copy) && dyed) {
                kind.tint=static_cast<unsigned>(dye)&0xffffff;
                break;
            }
        }
    }
    const bool glint=enchanted(*tag) || (load<unsigned char>(item+layout.max_damage+2).value_or(0)&1);
    return {shape,kind.tint,static_cast<unsigned>(maximum-damage),static_cast<unsigned>(maximum),
            false,glint,kind.name};
}
inline Frame capture(const void* player,const Layout& layout) noexcept {
    Frame frame{};
    if (!player) return frame;
    const auto local=load<players::Entity>(reinterpret_cast<Address>(player)+0x10);
    if (!local) return frame;
    const Address container=equipped(*local);
    if (!container || load<int>(container+0x198).value_or(0)!=5) return frame;
    const auto items=load<Range>(container+0x1a0);
    if (!items || !items->begin || items->end<=items->begin || items->end-items->begin!=5*0x98) return frame;
    // Slot five is body armor for non-player entities.
    for (unsigned i=0; i<frame.size(); ++i) frame[i]=read_piece(items->begin+i*0x98,i,layout);
    return frame;
}

// Sample on the existing local-player callback. Only numbers are published
// to the HUD, with no object references kept after the callback returns.
class Monitor {
    std::atomic_bool active_{};
    std::mutex mutex_;
    const Layout* layout_{};
    Frame frame_{};
    ULONGLONG time_{};
    unsigned generation_{};
public:
    static Monitor& instance() { static auto* m=new Monitor; return *m; }
    void configure(const unsigned char* image,bool newer) noexcept {
        const auto& layout=newer?v71:v65;
        layout_=verified(image,layout)?&layout:nullptr;
    }
    bool ready() const noexcept { return layout_!=nullptr; }
    void enable(bool value) noexcept {
        if (active_.load()==value) return;
        const std::lock_guard lock(mutex_);
        active_=value;
        frame_={}; time_=0;
    }
    void observe(const void* player,unsigned generation,ULONGLONG now) noexcept {
        if (!active_.load()) return;
        const std::lock_guard lock(mutex_);
        if (!active_.load() || !layout_) return;
        if (generation==generation_ && time_ && now-time_<150) return;
        frame_=capture(player,*layout_);
        generation_=generation;
        time_=now;
    }
    Frame read(unsigned generation,ULONGLONG now) noexcept {
        const std::lock_guard lock(mutex_);
        return active_ && generation==generation_ && time_ && now-time_<=750 ? frame_ : Frame{};
    }
};
} // namespace utility::integration::armor
