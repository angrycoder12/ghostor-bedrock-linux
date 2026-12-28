#pragma once
#include "ArmorFrame.hpp"
#include <filesystem>
#include <vector>

namespace utility::integration::armor {
struct Pixel {
    unsigned char r{},g{},b{},a{};
    bool operator==(const Pixel&) const = default;
};
static_assert(sizeof(Pixel)==4);
using Pixels=std::array<Pixel,16*16>;

struct ItemIcon {
    Pixels pixels{};
    std::array<char,sizeof(Pixels)*2> rgba_hex{};
    bool original{};
};

// Owned exclusively by the overlay thread. No game resources on disk are
// changed or installed with the client. All lookups are local to this build.
class Textures {
    struct Rendered {
        int index{-1};
        unsigned tint{};
        bool glint{};
        ItemIcon icon;
    };
    std::vector<Pixels> images_;
    std::array<Rendered,5> last_{};
    bool initialized_{};
    void open_installed() noexcept;
public:
    void open(const std::filesystem::path& resource_packs);
    const ItemIcon& get(const Piece& piece) noexcept;
};
} // namespace utility::integration::armor
