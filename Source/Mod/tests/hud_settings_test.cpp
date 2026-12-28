// Exercise HUD input and real configuration I/O in a disposable Wine prefix.
// No global keyboard hook or game objects are needed.
#include "../src/integration/HudNavigation.hpp"
#include "../src/modules/ArrayListModule.hpp"
#include "../src/modules/AutoSprintModule.hpp"
#include "../src/modules/SpeedometerModule.hpp"
#include "../src/modules/FreecamModule.hpp"
#include "../src/modules/HideChatModule.cpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"HUD check failed at line %d: %s\n",__LINE__,#condition); std::exit(1); } } while(false)
using namespace utility;
using namespace utility::integration;
bool utility::modules::FreecamModule::active() noexcept { return false; }

class Placeholder final : public Module {
public:
    std::string_view name() const noexcept override { return "Offline"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::gui; }
    bool available() const noexcept override { return false; }
};

int main() {
    ModuleManager manager;
    manager.add(std::make_unique<modules::ArrayListModule>());
    manager.add(std::make_unique<modules::HideChatModule>());
    manager.add(std::make_unique<Placeholder>());
    auto& list=*manager.modules()[0];
    auto& chat=*manager.modules()[1];
    auto& offline=*manager.modules()[2];
    modules::state().installed=true; // Only the local visibility timer is exercised.
    HudNavigation nav;
    nav.restore(manager,{6,0,false});
    auto right=[&]{return nav.arrow(manager,VK_RIGHT,false);};
    auto down=[&]{return nav.arrow(manager,VK_DOWN,false);};
    auto expand=[&]{return nav.arrow(manager,VK_RIGHT,true);};
    auto collapse=[&]{return nav.arrow(manager,VK_LEFT,true);};
    CHECK(!expand() && !nav.expanded);
    CHECK(right() && nav.rows(manager).size()==3);
    CHECK(expand() && !list.enabled() && nav.open==&list && nav.rows(manager).size()==6);
    CHECK(!expand() && nav.row==0);
    CHECK(right() && list.enabled());
    CHECK(down() && down() && right() && list.show_array_keys());
    CHECK(down() && !right() && nav.binding==&list);
    CHECK(nav.assign(manager,'G') && list.keybind()=='G');
    CHECK(down() && expand() && nav.open==&chat && nav.row==1);
    CHECK(nav.rows(manager).size()==5 && !chat.value_visible());
    CHECK(down() && right() && chat.boolean_setting() && nav.rows(manager).size()==6);
    CHECK(down() && right() && chat.value()==11);
    CHECK(down() && !right() && nav.binding==&chat);
    CHECK(!nav.assign(manager,'G') && nav.conflict==&list && chat.keybind()==0);
    CHECK(nav.assign(manager,VK_F6) && chat.keybind()==VK_F6 && !nav.conflict);
    CHECK(!right() && !nav.assign(manager,VK_ESCAPE) && chat.keybind()==VK_F6);
    CHECK(!right() && nav.assign(manager,VK_BACK) && !chat.keybind());
    CHECK(!right() && collapse() && !nav.binding && nav.row==1 && !nav.open);
    CHECK(down() && expand() && down() && !right() && nav.assign(manager,'J'));
    CHECK(offline.keybind()=='J' && !HudNavigation::bound(manager,'J'));
    CHECK(collapse() && nav.row==2 && nav.arrow(manager,VK_LEFT,false) && !nav.expanded);

    HudKeys keys;
    using Action=HudKeys::Action;
    auto event=[&](unsigned vk, bool held, unsigned flags=0, bool playing=true) {
        return keys.route(nav,manager,HudKeys::physical(vk,flags),flags,held,playing);
    };
    CHECK(event(VK_CONTROL,true,LLKHF_INJECTED)==Action::pass && !keys.control());
    CHECK(event('G',true)==Action::toggle && event('G',true)==Action::consume);
    CHECK(event('G',false)==Action::consume);
    CHECK(event('G',true,0,false)==Action::pass);
    CHECK(event('G',true)==Action::pass && event('G',false)==Action::pass);
    CHECK(event('G',true)==Action::toggle && event(VK_LCONTROL,true)==Action::pass);
    keys.resume([](unsigned vk){return vk=='G';});
    CHECK(!keys.control() && event('G',true)==Action::consume);
    keys.resume([](unsigned){return false;});
    CHECK(event('G',true)==Action::toggle && event('G',false)==Action::consume);
    CHECK(event(VK_CONTROL,true)==Action::pass && keys.control());
    CHECK(event('G',true)==Action::pass && event('G',false)==Action::pass);
    CHECK(event(VK_RIGHT,true)==Action::arrow && event(VK_RIGHT,true)==Action::consume);
    CHECK(event(VK_CONTROL,false)==Action::pass && !keys.control());
    CHECK(event(VK_RIGHT,false)==Action::consume);
    CHECK(event(VK_CONTROL,true,LLKHF_EXTENDED)==Action::pass && keys.control());
    CHECK(event(VK_LEFT,true)==Action::arrow && event(VK_LEFT,false)==Action::consume);
    CHECK(event(VK_CONTROL,false,LLKHF_EXTENDED)==Action::pass && !keys.control());
    CHECK(right() && expand() && down() && down() && down() && !right());
    CHECK(event('K',true)==Action::assign && event('K',false)==Action::consume);
    CHECK(event(VK_ESCAPE,true)==Action::assign && event(VK_ESCAPE,false)==Action::consume);
    CHECK(event(VK_BACK,true)==Action::assign && event(VK_BACK,false)==Action::consume);
    CHECK(event(VK_LCONTROL,true)==Action::pass && event(VK_ESCAPE,true)==Action::assign);
    CHECK(event(VK_LCONTROL,false)==Action::pass && event(VK_ESCAPE,false)==Action::consume);
    nav.cancel();

    wchar_t directory[MAX_PATH]{}, file[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH,directory) && GetTempFileNameW(directory,L"hud",0,file));
    std::filesystem::path path(file);
    {
        std::ofstream out(path);
        out << "Ghostor-2 6 3 1 2\n\"ArrayList\" 1 0 0 1 \"Left\" 1\n"
            << "\"HideChat\" 0 0 0 1 \"On combat\" 1\nend\n";
    }
    Config cfg;
    nav.restore(manager,cfg.restore(path,manager));
    CHECK(nav.open==&chat && nav.row==2 && nav.position(manager).option=="On combat");
    CHECK(down() && nav.position(manager).option=="value");
    chat.set_keybind(VK_F6);
    list.set_keybind(0);
    cfg.save(manager,nav.position(manager));
    list.set_keybind(0xdc);
    chat.set_keybind(0);
    chat.set_value(4);
    chat.set_boolean_setting(false);
    offline.set_keybind(0);
    Config restored;
    nav.restore(manager,restored.restore(path,manager));
    CHECK(nav.open==&chat && nav.row==3 && nav.position(manager).option=="value");
    CHECK(chat.value()==11 && chat.boolean_setting() && chat.keybind()==VK_F6);
    CHECK(list.enabled() && list.boolean_setting() && list.show_array_keys() && !list.keybind());
    CHECK(offline.keybind()=='J');
    CHECK(DeleteFileW(file));
    modules::Visibility visibility{modules::Mode::combat,0,0,3};
    visibility.hit(2,1000);
    CHECK(visibility.hidden(2,3999) && !visibility.hidden(2,4000));
    visibility.hit(2,3000);
    CHECK(visibility.hidden(2,5500) && !visibility.hidden(2,6000) && !visibility.hidden(1,5500));
    modules::AutoSprintModule sprint;
    CHECK(sprint.value()==50);
    sprint.adjust_value(1); CHECK(sprint.value()==75);
    sprint.set_value(999); CHECK(sprint.value()==250);
    modules::SpeedometerModule meter;
    CHECK(meter.boolean_setting());
    meter.set_boolean_setting(false); CHECK(!meter.boolean_setting());
    std::puts("HUD navigation, key capture, settings, timer and profile migration passed.");
}
