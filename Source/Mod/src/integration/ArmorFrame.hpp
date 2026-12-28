#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace utility::integration::armor {
enum class Shape : unsigned { helmet, chestplate, leggings, boots, wings };
struct Piece {
    Shape shape{};
    std::uint32_t tint{};
    unsigned remaining{}, maximum{};
    bool bar{}, glint{};
    std::string_view material{}; // Only static display labels, never game memory.
    unsigned percent() const noexcept {
        if (!remaining || !maximum) return 0;
        if (remaining >= maximum) return 100;
        // Never report full durability after a hit, or zero before breaking.
        return std::clamp((remaining*100 + maximum/2)/maximum, 1u, 99u);
    }
    std::uint32_t color() const noexcept {
        return remaining*100 <= 20*maximum ? 0xff8985 :
               remaining*100 <= 45*maximum ? 0xffcd76 : 0x87eabb;
    }
};
using Frame = std::array<Piece,4>;

// Original 14-pixel silhouettes shared by the desktop and Wine renderers.
// Each character selects transparency, a shadow, the material or a highlight.
inline constexpr std::array<std::string_view,5> icons{
    ".............."
    "....111111...."
    "..1133333311.."
    ".133333222221."
    ".132222222221."
    ".132222222211."
    ".132111111221."
    ".1321....1221."
    ".1221....1211."
    ".1221....1211."
    "..121....121.."
    "...11....11..."
    ".............."
    "..............",
    "..11......11.."
    ".1331....1331."
    "133321..132221"
    "13222211222221"
    "13222222222211"
    "11132222222111"
    "..1322222211.."
    "..1322222211.."
    "..1322222211.."
    "..1222222211.."
    "..1211111121.."
    "..1122222211.."
    "....111111...."
    "..............",
    "..1111111111.."
    "..1333332221.."
    "..1222112221.."
    "..1322222211.."
    "..1322112211.."
    "..1321..1221.."
    "..1321..1221.."
    "..1321..1221.."
    "..1321..1221.."
    "..1221..1211.."
    "..1221..1211.."
    "..1111..1111.."
    ".............."
    "..............",
    ".............."
    ".............."
    "..1111..1111.."
    "..1331..1331.."
    "..1221..1221.."
    "..1321..1321.."
    "..1321..1321.."
    ".13321..13221."
    "132221..132221"
    "122211..122211"
    "111111..111111"
    ".............."
    ".............."
    "..............",
    ".............."
    "....11..11...."
    "...13211231..."
    "..1322112231.."
    "..1322112231.."
    ".132221122231."
    ".13221..12231."
    ".13221..12231."
    "13221....12231"
    "13221....12231"
    "1321......1231"
    "121........121"
    "11..........11"
    "..............",
};
static_assert([] { for (auto icon:icons) if (icon.size()!=196) return false; return true; }());
inline std::array<char,196> sprite(const Piece& piece) noexcept {
    std::array<char,196> result{};
    const auto base=icons[static_cast<unsigned>(piece.shape)];
    std::copy(base.begin(),base.end(),result.begin());
    if (piece.glint) {
        // A diagonal, two-tone glint leaves the base material readable.
        for (int i=0; i<196; ++i) {
            const int stripe=(i/14+i%14)%10;
            if (result[i]!='.' && stripe<2) result[i]=stripe?'4':'5';
        }
        // A raised four-point sparkle stays visible on purple materials.
        for (int i:{11,24,25,26,39}) result[i]=i==25?'5':'4';
    }
    return result;
}
inline std::array<unsigned,3> palette(std::uint32_t tint) noexcept {
    const auto dark=(tint&0xfefefe)>>1;
    return {dark,tint,0x808080+((tint&0xfefefe)>>1)};
}
} // namespace utility::integration::armor
