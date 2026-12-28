#include "../src/framework/UnavailableModule.hpp"
#include "../src/framework/EventBus.hpp"
#include <cassert>
struct Trap final : utility::Module {
    std::string_view name() const noexcept override { return "Native module"; }
    utility::ModuleCategory category() const noexcept override { return utility::ModuleCategory::combat; }
    void on_register(utility::EventBus&) override { assert(false); }
    void on_enable() override { assert(false); }
    void on_tick() noexcept override { assert(false); }
    void on_key_down(unsigned) noexcept override { assert(false); }
    void draw_overlay(void*, int, int) noexcept override { assert(false); }
};
int main() {
    utility::UnavailableModule wrapped(std::make_unique<Trap>());
    assert(wrapped.name()=="Native module");
    assert(wrapped.category()==utility::ModuleCategory::combat);
    assert(!wrapped.available());
    utility::EventBus events;
    wrapped.on_register(events);
    wrapped.set_enabled(true);
    assert(!wrapped.enabled());
    wrapped.on_tick(); wrapped.on_key_down(1); wrapped.draw_overlay(nullptr,1,1);
}
