#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace utility::integration {
// A real window shape excludes transparent pixels even on Wine compositors
// that flatten a layered window's alpha against black.
inline HRGN overlay_region(const std::uint32_t* pixels, int width, int height) {
    if (!pixels || width <= 0 || height <= 0) return CreateRectRgn(0,0,0,0);
    std::vector<RECT> rectangles, row;
    std::size_t band_start{}, band_count{};
    for (int y=0; y<height; ++y) {
        row.clear();
        for (int x=0; x<width;) {
            if (!(pixels[static_cast<std::size_t>(y)*width+x] & 0xff000000u)) { ++x; continue; }
            const int left=x++;
            while (x<width && (pixels[static_cast<std::size_t>(y)*width+x] & 0xff000000u)) ++x;
            row.push_back({left,y,x,y+1});
        }
        bool same = row.size()==band_count;
        for (std::size_t i=0; same && i<row.size(); ++i)
            same = row[i].left==rectangles[band_start+i].left && row[i].right==rectangles[band_start+i].right;
        if (same) {
            for(std::size_t i=0;i<band_count;++i) rectangles[band_start+i].bottom=y+1;
        } else {
            band_start=rectangles.size();band_count=row.size();
            rectangles.insert(rectangles.end(),row.begin(),row.end());
        }
    }
    if (rectangles.empty()) return CreateRectRgn(0,0,0,0);
    const auto bytes=rectangles.size()*sizeof(RECT);
    std::vector<unsigned char> storage(sizeof(RGNDATAHEADER)+bytes);
    auto* data=reinterpret_cast<RGNDATA*>(storage.data());
    data->rdh={sizeof(RGNDATAHEADER),RDH_RECTANGLES,static_cast<DWORD>(rectangles.size()),
        static_cast<DWORD>(bytes),{0,0,width,height}};
    std::memcpy(data->Buffer,rectangles.data(),bytes);
    return ExtCreateRegion(nullptr,static_cast<DWORD>(storage.size()),data);
}
}
