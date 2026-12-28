// Exercise the live adapter against private sample data in a Wine test
// process. No game, hooks, generated input or shared player pointers.
#include "../src/modules/CurrentMovementModule.cpp"
#include "../src/framework/Config.hpp"
#include "../src/framework/ModuleManager.hpp"
#include <array>
#include <fstream>
#include <cstdlib>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "Line %d failed: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

namespace utility::modules {
bool free_camera{};
bool FreecamModule::active() noexcept { return free_camera; }

void check_movement() {
    using namespace movement;
    using Module = CurrentMovementModule;
    const auto close_enough=[](float a,float b){ return std::abs(a-b)<.0001F; };
    Module speed(Module::Mode::speed), jet(Module::Mode::jetpack);
    CHECK(!speed.enabled() && !jet.enabled() && !jet.available());
    CHECK(!speed.has_value() && jet.has_value() && jet.value()==10);
    jet.set_value(-1);
    CHECK(close_enough(jet.value(),4.3F));
    jet.adjust_value(1);
    CHECK(jet.value()==5);
    jet.set_value(200);
    jet.set_value(NAN);
    CHECK(jet.value()==100);
    jet.set_value(10);
    Velocity out{};
    CHECK(!accelerate({},out) && !accelerate({.3F,0,0},out));
    CHECK(accelerate({.12F,-.45F,.16F},out));
    CHECK(close_enough(out.x,.132F) && close_enough(out.z,.176F) && out.y==-.45F);
    CHECK(!accelerate({NAN,0,0},out));
    Controller motion;
    Motion sample{{1,2,3},{1,2,3},{}};
    Ray ray{sample.position,{0,5,0}};
    CHECK(motion.update(sample,ray,true,10,1,1000,out) && close_enough(out.y,.14F));
    CHECK(!motion.update(sample,ray,true,10,1,1017,out));
    CHECK(motion.update(sample,ray,true,10,1,1050,out) && out.y>.14F);
    CHECK(motion.update(sample,ray,true,10,2,1060,out) && close_enough(out.y,.14F));
    CHECK(!motion.update(sample,{{99,2,3},ray.direction},true,10,2,1150,out));
    CHECK(!motion.update(sample,{sample.position,{}},true,10,2,1200,out));
    for (const auto offset : {0x240u,0x248u}) {
        std::array<unsigned char, 0x250> player{};
        const auto address=reinterpret_cast<ecs::Address>(&sample);
        std::memcpy(player.data()+offset,&address,sizeof(address));
        state().offset.store(offset);
        sample.velocity={.1F,.4F,0};
        state().walking=GetTickCount64();
        Module::apply(player.data(),&ray);
        CHECK(close_enough(sample.velocity.x,.135F) && sample.velocity.y==.4F);
        Module::apply(player.data(),&ray);
        CHECK(close_enough(sample.velocity.x,.135F));
        jet.set_enabled(true);
        jet.on_input_frame(true);
        Module::apply(player.data(),&ray);
        CHECK(close_enough(sample.velocity.x,.135F*.72F) && close_enough(sample.velocity.y,.428F));
        CHECK(sample.position.x==1 && sample.position.y==2 && sample.previous.z==3);
        free_camera=true;
        sample.velocity={};
        Module::apply(player.data(),&ray);
        CHECK(sample.velocity.y==0);
        free_camera=false;
        jet.on_input_frame(false);
        speed.on_input_frame(false);
        Module::apply(player.data(),&ray);
        CHECK(sample.velocity.y==0);
        jet.set_enabled(false);
        jet.on_input_frame(true);
        Module::apply(player.data(),&ray);
        CHECK(sample.velocity.y==0);
    }

    wchar_t temp[MAX_PATH]{}, file[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH,temp) && GetTempFileNameW(temp,L"ghm",0,file));
    const std::filesystem::path path(file);
    {
        std::ofstream old(path);
        old << "Ghostor-2 2 5 1 1\n\"Speedometer\" 0 0 0 0\nend\n";
    }
    ModuleManager modules;
    modules.add(std::make_unique<Module>(Module::Mode::speed));
    modules.add(std::make_unique<Module>(Module::Mode::jetpack));
    Config config;
    CHECK(config.restore(path,modules).row==6);
    const auto& walk=modules.modules()[0];
    const auto& fly=modules.modules()[1];
    walk->set_enabled(true);
    fly->set_value(24);
    fly->set_enabled(true);
    config.save(modules,{2,5,true});
    walk->set_enabled(false);
    fly->set_enabled(false);
    fly->set_value(10);
    Config restored;
    CHECK(restored.restore(path,modules).row==5);
    CHECK(walk->enabled() && fly->enabled() && fly->value()==24);
    walk->set_enabled(false);
    restored.save(modules,{2,4,true});
    walk->set_enabled(true);
    CHECK(config.restore(path,modules).row==4 && !walk->enabled() && fly->enabled());
    CHECK(DeleteFileW(file));
}
}
int main() {
    std::fprintf(stderr,"Checking movement with private samples.\n");
    utility::modules::check_movement();
    std::puts("Speed and Jetpack movement checks passed.");
}
