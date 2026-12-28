#include "../src/integration/OverlayRegion.hpp"
#include <cassert>
int main() {
    // Separate panels, a hole and disjoint bands must keep real cutouts.
    constexpr std::uint32_t solid=0xff202020, clear=0;
    const std::uint32_t pixels[]={
        solid,solid,clear,solid,clear,
        solid,solid,clear,solid,clear,
        clear,clear,clear,clear,clear,
        clear,solid,solid,solid,clear,
        clear,solid,clear,solid,clear};
    auto region=utility::integration::overlay_region(pixels,5,5);
    assert(region);
    for(int y=0;y<5;++y)for(int x=0;x<5;++x)
        assert(bool(PtInRegion(region,x,y))==bool(pixels[y*5+x]));
    assert(!PtInRegion(region,5,5));
    DeleteObject(region);
    region=utility::integration::overlay_region(nullptr,0,0);
    assert(region && !PtInRegion(region,0,0));DeleteObject(region);
}
