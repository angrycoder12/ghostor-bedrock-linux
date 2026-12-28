#include "ArmorTextures.hpp"
#include <Windows.h>
#include <wincodec.h>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <utility>

namespace utility::integration::armor {
namespace {
namespace fs=std::filesystem;
using Bytes=std::span<const unsigned char>;
struct Kind { std::string_view label, prefix; };
constexpr Kind kinds[]={{"Leather","leather"},{"Chain","chainmail"},{"Iron","iron"},
    {"Gold","gold"},{"Diamond","diamond"},{"Netherite","netherite"},{"Copper","copper"}};
constexpr std::string_view parts[]={"helmet","chestplate","leggings","boots"};
constexpr int turtle=std::size(kinds)*4, wings=turtle+1, broken=wings+1, count=broken+1;

int index_for(const Piece& p) noexcept {
    if (p.shape==Shape::wings) return p.remaining<=1?broken:wings;
    if (p.material=="Turtle" && p.shape==Shape::helmet) return turtle;
    for (int i=0; i<static_cast<int>(std::size(kinds)); ++i)
        if (p.material==kinds[i].label) return i*4+static_cast<int>(p.shape);
    return -1;
}
std::string filename(int i) {
    if (i==wings) return "elytra";
    if (i==broken) return "broken_elytra";
    if (i==turtle) return "turtle_helmet";
    return std::string(kinds[i/4].prefix)+"_"+std::string(parts[i%4]);
}

template<class T> struct Com {
    T* ptr{};
    Com()=default;
    Com(const Com&)=delete;
    ~Com() { if (ptr) ptr->Release(); }
};
struct Apartment {
    HRESULT state=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(state)) CoUninitialize(); }
};

bool png(IWICImagingFactory* factory, Bytes bytes, Pixels& out) {
    constexpr unsigned char header[]{137,80,78,71,13,10,26,10};
    if (!factory || bytes.size()<33 || std::memcmp(bytes.data(),header,sizeof(header))) return false;
    Com<IWICStream> stream;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> rgba;
    UINT w{},h{};
    return SUCCEEDED(factory->CreateStream(&stream.ptr)) &&
        SUCCEEDED(stream.ptr->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),static_cast<DWORD>(bytes.size()))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream.ptr,nullptr,WICDecodeMetadataCacheOnLoad,&decoder.ptr)) &&
        SUCCEEDED(decoder.ptr->GetFrame(0,&frame.ptr)) &&
        SUCCEEDED(frame.ptr->GetSize(&w,&h)) && w==16 && h==16 &&
        SUCCEEDED(factory->CreateFormatConverter(&rgba.ptr)) &&
        SUCCEEDED(rgba.ptr->Initialize(frame.ptr,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,
                                     nullptr,0,WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(rgba.ptr->CopyPixels(nullptr,64,sizeof(out),reinterpret_cast<BYTE*>(out.data())));
}

bool tga(Bytes bytes,Pixels& out) {
    // Vanilla leather uses uncompressed BGRA. Its small nonzero alpha
    // marks fixed-color details rather than nearly transparent pixels.
    if (bytes.size()<18 || bytes[1]!=0 || bytes[2]!=2 || bytes[12]!=16 || bytes[13] ||
        bytes[14]!=16 || bytes[15] || bytes[16]!=32 || (bytes[17]&0xc0) ||
        bytes.size()<18u+bytes[0]+sizeof(out)) return false;
    const auto* data=bytes.data()+18+bytes[0];
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        const int row=bytes[17]&32?y:15-y, column=bytes[17]&16?15-x:x;
        const auto* p=data+4*(row*16+column);
        out[16*y+x]={p[2],p[1],p[0],p[3]};
    }
    return true;
}

unsigned u32(Bytes data,std::size_t offset) {
    unsigned value{};
    std::memcpy(&value,data.data()+offset,sizeof(value));
    return value;
}
bool visible(const Pixels& pixels) {
    return std::any_of(pixels.begin(),pixels.end(),[](Pixel p){return p.a!=0;});
}

// The two supported Bedrock releases use a 16-byte v1 directory header,
// 256-byte entries, then contiguous file data. Validate all lengths before
// passing any of the selected item resources to the image decoder.
void read_pack(const fs::path& file,IWICImagingFactory* factory,
               const std::array<std::string,count>& names,std::vector<Pixels>& images) {
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    const auto size=in.tellg();
    if (size<16 || size>16*1024*1024) return;
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(data.data()),size)) return;
    if (u32(data,0)!=0xb125277d || u32(data,4)!=0x267052a0 || u32(data,12)!=1) return;
    const auto n=u32(data,8);
    if (n>(data.size()-16)/256) return;
    std::size_t pos=16+256*n;
    std::array<Bytes,count> entries{};
    for (unsigned j=0;j<n;++j) {
        const auto at=16+256*j;
        const auto length=u32(data,at+252);
        if (data[at]>251 || length>data.size()-pos) return;
        const std::string_view name(reinterpret_cast<char*>(data.data()+at+1),data[at]);
        if (length && length<=65536 && (name.ends_with(".png") || name.ends_with(".tga"))) {
            const auto stem=name.substr(0,name.size()-4);
            const auto found=std::find(names.begin(),names.end(),stem);
            if (found!=names.end()) entries[found-names.begin()]=Bytes(data).subspan(pos,length);
        }
        pos+=length;
    }
    if (pos!=data.size()) return;
    for (int i=0;i<count;++i) {
        if (entries[i].empty() || visible(images[i])) continue;
        Pixels decoded{};
        if (png(factory,entries[i],decoded) || tga(entries[i],decoded)) images[i]=decoded;
    }
}

Pixel color(unsigned rgb) {
    return {static_cast<BYTE>(rgb>>16),static_cast<BYTE>(rgb>>8),static_cast<BYTE>(rgb),255};
}
void fallback(const Piece& piece,Pixels& pixels) {
    const auto shades=palette(piece.tint);
    const auto pattern=sprite(piece);
    for (int i=0;i<196;++i) {
        const char v=pattern[i];
        if (v!='.') pixels[16*(1+i/14)+1+i%14]=color(v=='4'?0xbe8bff:v=='5'?0xf1d9ff:shades[v-'1']);
    }
}

void decorate(const Piece& piece,Pixels& pixels) {
    const auto tint=color(piece.tint);
    for (int i=0;i<256;++i) {
        auto& p=pixels[i];
        if (!p.a) continue;
        if (piece.material=="Leather") {
            if (p.a==255) {
                p.r=static_cast<BYTE>(p.r*tint.r/255);
                p.g=static_cast<BYTE>(p.g*tint.g/255);
                p.b=static_cast<BYTE>(p.b*tint.b/255);
            }
            p.a=255;
        }
        if (piece.glint && (i/16+i%16)%9<2) {
            // Blend rather than replace the item shading.
            p.r=static_cast<BYTE>((p.r+190)/2);
            p.g=static_cast<BYTE>((p.g+139)/2);
            p.b=static_cast<BYTE>((p.b+255)/2);
        }
    }
    if (piece.glint) for (int i:{13,28,29,30,45}) pixels[i]=color(i==29?0xf1d9ff:0xbe8bff);
}
} // namespace

void Textures::open(const fs::path& resource_packs) {
    initialized_=true;
    images_.assign(count,Pixels{});
    for (auto& slot:last_) slot=Rendered{};
    Apartment apartment;
    Com<IWICImagingFactory> factory;
    if (SUCCEEDED(apartment.state) || apartment.state==RPC_E_CHANGED_MODE)
        CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory.ptr));
    std::array<std::string,count> names;
    for (int i=0;i<count;++i) names[i]=filename(i);
    // These are the vanilla item layers carrying armor for both checked builds.
    for (const auto* pack:{L"vanilla_1.21.110",L"vanilla_1.21.90",L"vanilla_1.17.0",L"vanilla_1.16",L"vanilla"}) {
        read_pack(resource_packs/pack/L"__brarchive/textures/items.brarchive",factory.ptr,names,images_);
        if (std::all_of(images_.begin(),images_.end(),visible)) break;
    }
}
void Textures::open_installed() noexcept {
    initialized_=true;
    try {
        std::wstring path(32768,L'\0');
        const auto length=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if (!length || length>=path.size()) return;
        path.resize(length);
        open(fs::path(path).parent_path()/L"data/resource_packs");
    } catch (...) { images_.clear(); }
}
const ItemIcon& Textures::get(const Piece& piece) noexcept {
    if (!initialized_) open_installed();
    const auto slot=static_cast<unsigned>(piece.shape);
    if (slot>=last_.size()) {
        static constexpr ItemIcon empty{};
        return empty;
    }
    auto& entry=last_[slot];
    const int index=index_for(piece);
    if (entry.index==index && entry.tint==piece.tint && entry.glint==piece.glint &&
        entry.icon.rgba_hex.front()) return entry.icon;
    entry.index=index;
    entry.tint=piece.tint;
    entry.glint=piece.glint;
    auto& icon=entry.icon;
    icon.pixels={};
    icon.original=index>=0 && index<static_cast<int>(images_.size()) && visible(images_[index]);
    if (icon.original) {
        icon.pixels=images_[index];
        decorate(piece,icon.pixels);
    } else fallback(piece,icon.pixels);
    constexpr char hex[]="0123456789abcdef";
    std::size_t offset=0;
    for (const auto& p:icon.pixels) for (const auto byte:{p.r,p.g,p.b,p.a}) {
        icon.rgba_hex[offset++]=hex[byte>>4];
        icon.rgba_hex[offset++]=hex[byte&15];
    }
    return icon;
}
} // namespace utility::integration::armor
