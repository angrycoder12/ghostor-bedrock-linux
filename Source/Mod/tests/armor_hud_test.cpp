// Private, synthetic local-player samples for both supported layouts.
// No running game, game objects or desktop input are needed.
#include "../src/modules/ArmorHudModule.hpp"
#include "../src/integration/HudNavigation.hpp"
#include "../src/integration/ArmorTextures.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace utility;
using namespace utility::integration;
using namespace utility::integration::armor;
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"ArmorHUD check failed at %d: %s\n",__LINE__,#x); std::exit(1);} } while(0)

template<class T> Address address(T& value) { return reinterpret_cast<Address>(&value); }
template<class T> void put(unsigned char* buffer, unsigned offset, T value) {
    std::memcpy(buffer+offset,&value,sizeof(value));
}
struct Fixture {
    unsigned char player[40]{}, registry[128]{}, pool[128]{}, container[464]{};
    unsigned char stacks[5][0x98]{}, item[4][0x168]{}, tag[4][24]{}, head[4][32]{}, node[4][112]{};
    Address weak[4]{}, buckets[4]{}, sparse_page{}, packed_page{};
    std::uint32_t sparse[2048]{};
    players::Record records[2]{};
    Equipment components[128]{};
    static constexpr unsigned id=0x40005;
    Fixture(const Layout& layout) {
        put(player,16,players::Entity{address(registry),id});
        put(registry,0x48,Range{address(buckets),address(buckets)+sizeof(buckets)});
        put(registry,0x68,Range{address(records),address(records)+sizeof(records)});
        records[0]={1,0x1234,0,0,0};
        records[1]={UINT64_MAX,equipment_id,0,address(pool),0};
        sparse[5]=0x40003;
        sparse_page=address(sparse);
        packed_page=address(components);
        put(pool,8,Range{address(sparse_page),address(sparse_page)+8});
        put(pool,0x50,Range{address(packed_page),address(packed_page)+8});
        components[3].armor=address(container);
        put(container,0x198,5);
        put(container,0x1a0,Range{address(stacks),address(stacks)+sizeof(stacks)});
        const char* ids[]{"minecraft:diamond_helmet","minecraft:elytra","minecraft:golden_leggings","minecraft:iron_boots"};
        for (int i=0; i<4; ++i) {
            weak[i]=address(item[i]);
            put(stacks[i],8,address(weak[i]));
            put(stacks[i],16,address(tag[i]));
            stacks[i][0x22]=1;
            put(item[i],layout.max_damage,static_cast<short>(400));
            put(item[i],layout.name,reinterpret_cast<Address>(ids[i]));
            if (layout.name==v71.name && i%2==0) {
                put(item[i],layout.name+8,std::strlen(ids[i]));
                item[i][layout.name+32]=1;
            } else {
                put(item[i],layout.name+16,std::strlen(ids[i]));
                put(item[i],layout.name+24,Address{31});
            }
            put(tag[i],8,address(head[i]));
            put(head[i],8,address(node[i]));
            head[i][0x19]=1;
            put(node[i],0,address(head[i]));
            put(node[i],16,address(head[i]));
            std::memcpy(node[i]+32,"Damage",6);
            put(node[i],0x30,Address{6});
            put(node[i],0x38,Address{15});
            node[i][0x68]=3;
            put(node[i],0x48,i*100);
        }
    }
};

void exercise(bool newer) {
    const auto& layout=newer?v71:v65;
    Fixture f(layout);
    auto frame=capture(f.player,layout);
    for (unsigned i=0;i<4;++i) CHECK(frame[i].percent()==100-25*i);
    CHECK(frame[0].tint==0x3cded3 && frame[1].shape==Shape::wings && frame[2].tint==0xffc539);
    CHECK(!frame[0].glint && frame[0].material=="Diamond");
    unsigned char enchantment[112]{}, dye[112]{};
    const char leather[]="minecraft:leather_helmet";
    put(f.item[0],layout.name,address(leather));
    put(f.item[0],layout.name+(newer?8:16),std::strlen(leather));
    put(f.node[0],0x10,address(enchantment));
    put(enchantment,0,address(dye)); put(enchantment,16,address(f.head[0]));
    put(dye,0,address(f.head[0])); put(dye,16,address(f.head[0]));
    std::memcpy(enchantment+0x20,"ench",4);
    put(enchantment,0x30,Address{4}); put(enchantment,0x38,Address{15});
    enchantment[0x68]=9;
    std::memcpy(dye+0x20,"customColor",11);
    put(dye,0x30,Address{11}); put(dye,0x38,Address{15});
    dye[0x68]=3; put(dye,0x48,0xff93512fu);
    frame=capture(f.player,layout);
    CHECK(frame[0].material=="Leather" && frame[0].shape==Shape::helmet && frame[0].glint);
    CHECK(frame[0].tint==0x93512f && frame[0].percent()==100 && !frame[1].glint);
    const auto glint=sprite(frame[0]);
    CHECK(std::count(glint.begin(),glint.end(),'4')>=5 && std::count(glint.begin(),glint.end(),'2')>8);
    enchantment[0x68]=3;
    CHECK(!capture(f.player,layout)[0].glint);
    std::memcpy(enchantment+0x20,"Name",4);
    enchantment[0x68]=9;
    CHECK(!capture(f.player,layout)[0].glint);
    f.item[0][layout.max_damage+2]=1;
    CHECK(capture(f.player,layout)[0].glint);
    f.item[0][layout.max_damage+2]=0;
    put(f.node[0],0x48,1);
    put(f.node[1],0x48,399);
    f.node[1][0x68]=2;
    put(f.node[2],0x48,405);
    f.stacks[3][0x22]=0;
    frame=capture(f.player,layout);
    CHECK(frame[0].percent()==99 && frame[1].percent()==1 && !frame[2].maximum && !frame[3].maximum);
    put(f.stacks[0],16,Address{0});
    put(f.stacks[1],16,Address{1});
    frame=capture(f.player,layout);
    CHECK(frame[0].percent()==100 && !frame[1].maximum);
    f.sparse[5]=0x80003;
    CHECK(!capture(f.player,layout)[0].maximum);
    f.sparse[5]=0x40003;
    put(f.container,0x198,2);
    CHECK(!capture(f.player,layout)[0].maximum);
    put(f.container,0x198,5);
    std::vector<unsigned char> image(0x3400000);
    auto fill=[&](unsigned at,std::initializer_list<unsigned char> bytes) {
        std::copy(bytes.begin(),bytes.end(),image.data()+at);
    };
    fill(layout.equipment_type,{0xa9,0x41,0x61,0xb0});
    fill(layout.armor_member,{0xc1,0xe2,4,0x48,0x8b,0x44,0x10,8});
    fill(layout.container_size,{0xc7,0x80,0x98,1,0,0,5,0,0,0});
    fill(layout.items,{0x48,0x81,0xc1,0xa0,1,0,0});
    fill(layout.stride,{0x48,0x69,0xc2,0x98,0,0,0});
    fill(layout.durability_getter,{0x0f,0xb7,0x81,static_cast<unsigned char>(newer?0x60:0x50),1,0,0,0xc3});
    auto& monitor=Monitor::instance();
    monitor.configure(image.data(),newer);
    CHECK(monitor.ready());
    image[layout.armor_member]=0;
    CHECK(!verified(image.data(),layout));
    monitor.enable(true);
    monitor.observe(f.player,3,1000);
    CHECK(monitor.read(3,1000)[0].percent()==100);
    CHECK(!monitor.read(4,1010)[0].maximum);
    f.stacks[0][0x22]=0;
    monitor.observe(f.player,4,1010);
    CHECK(!monitor.read(4,1020)[0].maximum);
    f.stacks[0][0x22]=1;
    monitor.observe(f.player,4,1165);
    CHECK(monitor.read(4,1170)[0].percent()==100);
    CHECK(!monitor.read(4,1916)[0].maximum);
    monitor.enable(false);
    CHECK(!monitor.read(4,1170)[0].maximum);
}

static void check_textures() {
    Textures textures;
    Piece leather{Shape::helmet,0xbb7647,50,100,false,false,"Leather"};
    auto visible=[](Pixel p){return p.a!=0;};
    auto validate=[&](Piece piece,bool original) {
        const auto& icon=textures.get(piece);
        if (icon.original!=original)
            std::fprintf(stderr,"Texture mismatch: %s, slot %u\n",piece.material.data(),unsigned(piece.shape));
        CHECK(icon.original==original);
        auto n=std::count_if(icon.pixels.begin(),icon.pixels.end(),visible);
        CHECK(n>10 && n<256);
        CHECK(std::all_of(icon.rgba_hex.begin(),icon.rgba_hex.end(),[](char c){
            return (c>='0' && c<='9') || (c>='a' && c<='f');
        }));
        return icon.pixels;
    };
    textures.open(L"missing-resource-directory");
    validate(leather,false);
    wchar_t path[2048]{};
    const auto length=GetEnvironmentVariableW(L"GHOSTOR_TEST_PACKS",path,2048);
    if (!length) return;
    CHECK(length<2048);
    textures.open(path);
    for (std::string_view label:{"Leather","Chain","Iron","Gold","Diamond","Netherite","Copper"})
        for (unsigned slot=0;slot<4;++slot)
            validate({Shape(slot),0xbb7647,50,100,false,false,label},true);
    validate({Shape::helmet,0,50,100,false,false,"Turtle"},true);
    Piece elytra{Shape::wings,0,10,100,false,false,"Elytra"};
    auto intact=validate(elytra,true);
    elytra.remaining=1;
    CHECK(intact!=validate(elytra,true));
    auto brown=validate(leather,true);
    leather.tint=0x145acf;
    auto blue=validate(leather,true);
    CHECK(blue!=brown);
    bool fixed_detail=false;
    for (unsigned i=0;i<blue.size();++i)
        if (blue[i].a==255 && blue[i]==brown[i]) fixed_detail=true;
    CHECK(fixed_detail);
    leather.glint=true;
    CHECK(blue!=validate(leather,true));
    textures.open(L"missing-resource-directory");
    validate(leather,false);
    std::puts("ArmorHUD: 31 vanilla textures, dye mask, glint, broken Elytra and fallback passed.");
}

int main() {
    check_textures();
    exercise(false);
    exercise(true);
    ModuleManager manager;
    manager.add(std::make_unique<modules::ArmorHudModule>());
    auto& armor=*manager.modules().front();
    HudNavigation nav;
    nav.restore(manager,{6,0,true});
    CHECK(nav.arrow(manager,VK_RIGHT,true));
    CHECK(nav.rows(manager).size()==6 && nav.rows(manager).back().setting==HudRow::key);
    CHECK(nav.arrow(manager,VK_RIGHT,false) && armor.enabled());
    for (unsigned i=0;i<4;++i) {
        CHECK(armor.boolean_setting_text(i)=="%");
        CHECK(nav.arrow(manager,VK_DOWN,false));
        if (i%2) CHECK(nav.arrow(manager,VK_RIGHT,false));
    }
    CHECK(nav.arrow(manager,VK_DOWN,false) && !nav.arrow(manager,VK_RIGHT,false));
    CHECK(nav.assign(manager,'H'));
    wchar_t directory[MAX_PATH]{}, file[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH,directory) && GetTempFileNameW(directory,L"arm",0,file));
    CHECK(DeleteFileW(file));
    Config cfg;
    cfg.restore(file,manager);
    cfg.save(manager,nav.position(manager));
    armor.set_enabled(false);
    armor.set_keybind(0);
    for (unsigned i=0;i<4;++i) armor.set_boolean_setting(i,false);
    Config restored;
    nav.restore(manager,restored.restore(file,manager));
    CHECK(armor.enabled() && armor.keybind()=='H' && nav.row==5 && nav.open==&armor);
    for (unsigned i=0;i<4;++i) CHECK(armor.boolean_setting_text(i)==(i%2?"Bar":"%"));
    CHECK(DeleteFileW(file));
    std::puts("ArmorHUD: both layouts, enchanted leather, dye, damage, stale data, settings, binding and profile checks passed.");
}
