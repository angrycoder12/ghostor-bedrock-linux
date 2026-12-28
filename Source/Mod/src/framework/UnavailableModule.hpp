#pragma once
#include "Module.hpp"
#include <memory>

namespace utility {
// Preserve the catalog without registering or calling version-specific code.
class UnavailableModule final : public Module {
public:
    explicit UnavailableModule(std::unique_ptr<Module> module) : module_(std::move(module)) {}
    std::string_view name() const noexcept override { return module_->name(); }
    ModuleCategory category() const noexcept override { return module_->category(); }
    bool available() const noexcept override { return false; }
private:
    std::unique_ptr<Module> module_;
};
}
