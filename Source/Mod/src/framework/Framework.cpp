#include "Framework.hpp"

#include "Logger.hpp"
#include "UnavailableModule.hpp"
#include "../integration/HostCompatibility.hpp"
#include "../integration/ChatCommands.hpp"
#include "../modules/AntiKnockbackModule.hpp"
#include "../modules/CriticalsModule.hpp"
#include "../modules/XrayModule.hpp"
#include "../modules/CurrentXrayModule.hpp"
#include "../modules/FullbrightModule.hpp"
#include "../modules/ReachModule.hpp"
#include "../modules/CurrentReachModule.hpp"
#include "../modules/CurrentGhostHandModule.hpp"
#include "../modules/CurrentFullbrightModule.hpp"
#include "../modules/CurrentCriticalsModule.hpp"
#include "../modules/GhostHandModule.hpp"
#include "../modules/SpeedModule.hpp"
#include "../modules/CurrentMovementModule.hpp"
#include "../modules/ArrayListModule.hpp"
#include "../modules/HideChatModule.hpp"
#include "../modules/ArmorHudModule.hpp"
#include "../modules/GameplayModules.hpp"
#include "../modules/BaritoneModule.hpp"
#include "../modules/AutoTotemModule.hpp"
#include "../modules/AutoSprintModule.hpp"
#include "../modules/CurrentAirjumpModule.hpp"
#include "../modules/CurrentPlayerEspModule.hpp"
#include "../modules/SpeedometerModule.hpp"
#include "../modules/FreecamModule.hpp"
#include "../modules/CurrentTriggerbotModule.hpp"

#include <memory>

namespace utility {

Framework& Framework::instance() noexcept {
    static Framework framework;
    return framework;
}

bool Framework::initialize(HMODULE module) noexcept {
    if (!integration::supported_current_host(true)) return false;
    const auto layout = integration::current_layout();
    const bool native_hooks = layout == integration::HostLayout::legacy;
    if (eject_requested_.load()) return false;
    bool expected = false;
    if (!initialized_.compare_exchange_strong(expected, true)) {
        return true;
    }

    module_ = module;

    if (!Logger::instance().initialize()) {
        initialized_.store(false);
        return false;
    }

    Logger::instance().info("Ghostor Client loaded successfully.");
    if (native_hooks && splash_text_hook_.install()) {
        Logger::instance().info("Native splash-text hook installed; replacement is 'Ghostor Client'.");
    } else {
        Logger::instance().info("Native splash-text hook not installed: host/build/signature is unsupported.");
    }

    Logger::instance().info(native_hooks ? "Legacy native layout recognized; Linux gameplay remains unverified."
        : layout == integration::HostLayout::bedrock71 ? "1.26.71.1 arrow HUD and gameplay adapters."
        : "1.26.65.1 arrow HUD and gameplay adapters.");
    renderer_.set_compatibility_mode(!native_hooks);
    renderer_.set_arrows_only(true);
    const auto add_game_module = [this, native_hooks](std::unique_ptr<Module> module) {
        if (native_hooks) modules_.add(std::move(module));
        else modules_.add(std::make_unique<UnavailableModule>(std::move(module)));
    };
    if (native_hooks) {
        auto entity_reach = std::make_unique<modules::ReachModule>();
        auto* reach = entity_reach.get();
        modules_.add(std::move(entity_reach));
        modules_.add(std::make_unique<modules::BlockReachModule>(*reach));
        modules_.add(std::make_unique<modules::GhostHandModule>());
    } else {
        modules_.add(std::make_unique<modules::CurrentReachModule>(false));
        modules_.add(std::make_unique<modules::CurrentReachModule>(true));
        modules_.add(std::make_unique<modules::CurrentGhostHandModule>());
    }
    add_game_module(std::make_unique<modules::AntiKnockbackModule>());
    if (native_hooks) add_game_module(std::make_unique<modules::CriticalsModule>());
    else modules_.add(std::make_unique<modules::CurrentCriticalsModule>());
    if (native_hooks) add_game_module(std::make_unique<modules::XrayModule>());
    else modules_.add(std::make_unique<modules::CurrentXrayModule>());
    if (native_hooks) add_game_module(std::make_unique<modules::FullbrightModule>());
    else modules_.add(std::make_unique<modules::CurrentFullbrightModule>());
    using Movement = modules::CurrentMovementModule;
    if (native_hooks) add_game_module(std::make_unique<modules::SpeedModule>());
    else modules_.add(std::make_unique<Movement>(Movement::Mode::speed));
    modules_.add(std::make_unique<modules::ArrayListModule>());
    for (unsigned i=0; i<static_cast<unsigned>(modules::GameplayFeature::count); ++i) {
        const auto feature = static_cast<modules::GameplayFeature>(i);
        if (!native_hooks && feature == modules::GameplayFeature::autosprint)
            modules_.add(std::make_unique<modules::AutoSprintModule>());
        else if (!native_hooks && feature == modules::GameplayFeature::airjump)
            modules_.add(std::make_unique<modules::CurrentAirjumpModule>());
        else if (!native_hooks && feature == modules::GameplayFeature::jetpack)
            modules_.add(std::make_unique<Movement>(Movement::Mode::jetpack));
        else if (!native_hooks && feature == modules::GameplayFeature::triggerbot)
            modules_.add(std::make_unique<modules::CurrentTriggerbotModule>());
        else if (!native_hooks && feature == modules::GameplayFeature::esp) {
            auto esp = std::make_unique<modules::CurrentPlayerEspModule>();
            if (renderer_.prepare_esp(module_)) modules_.add(std::move(esp));
            else {
                Logger::instance().info("PlayerESP unavailable. Check the native canvas in logs/playeresp.log.");
                add_game_module(std::move(esp));
            }
        }
        else add_game_module(std::make_unique<modules::GameplayModule>(feature));
    }
    add_game_module(std::make_unique<modules::BaritoneModule>());
    add_game_module(std::make_unique<modules::AutoTotemModule>());
    if (!native_hooks) modules_.add(std::make_unique<modules::SpeedometerModule>());
    if (!native_hooks) modules_.add(std::make_unique<modules::FreecamModule>());
    if (!native_hooks) modules_.add(std::make_unique<modules::HideChatModule>());
    if (!native_hooks) modules_.add(std::make_unique<modules::ArmorHudModule>());
    modules_.initialize(events_);
    const auto directory = Logger::instance().path().parent_path();
    const auto position = config_.restore(directory / (native_hooks ? L"legacy.cfg" : L"linux.cfg"), modules_);
    renderer_.configure_hud(position, [this](HudPosition current) { config_.save(modules_, current); });
    if (renderer_.initialize(module_, modules_)) {
        Logger::instance().info("Arrow HUD ready. Ctrl+Right opens settings. Ctrl+Left closes them.");
    } else {
        Logger::instance().info("Menu overlay initialization failed.");
        shutdown();
        return false;
    }
    modules_.commands().set_eject_handler([this]{return request_eject();});
    Logger::instance().info(native_hooks && integration::install_chat_commands(modules_)
        ? "Local comma commands installed: ,help, ,keybind, ,unbind and ,eject."
        : "Local commands unavailable: unsupported chat signature or hook installation failed.");
    return true;
}

void Framework::shutdown() noexcept {
    if (!initialized_.exchange(false)) {
        return;
    }

    integration::stop_chat_commands(true);
    renderer_.shutdown();
    splash_text_hook_.uninstall();
    modules_.deactivate();
    Logger::instance().info("Ghostor Client shutting down.");
    Logger::instance().shutdown();
    module_ = nullptr;
}

bool Framework::request_eject() noexcept {
    bool expected=false;
    if (!initialized_.load() || !eject_requested_.compare_exchange_strong(expected,true)) return false;
    // Shutdown waits for the current chat callback, then joins the overlay thread.
    // Never run it inline from either of those threads.
    const auto thread=CreateThread(nullptr,0,[](void* context)->DWORD {
        static_cast<Framework*>(context)->shutdown();
        return 0;
    },this,0,nullptr);
    if (!thread) {eject_requested_=false;return false;}
    CloseHandle(thread);
    return true;
}

bool Framework::initialized() const noexcept {
    return initialized_.load();
}

} // namespace utility
