#pragma once
#include <Windows.h>
#include <cstddef>
#include <cstdint>
#include <cwchar>

namespace utility::integration {
enum class HostLayout { unsupported, legacy, bedrock65, bedrock71 };

inline HostLayout host_layout(const IMAGE_DOS_HEADER& dos, const IMAGE_NT_HEADERS64& nt) noexcept {
    const bool valid = dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) &&
        dos.e_lfanew <= 0x100000 && nt.Signature == IMAGE_NT_SIGNATURE &&
        nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
        nt.FileHeader.SizeOfOptionalHeader == sizeof(IMAGE_OPTIONAL_HEADER64) &&
        nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.OptionalHeader.SizeOfHeaders >= static_cast<std::size_t>(dos.e_lfanew) + sizeof(nt) &&
        nt.OptionalHeader.SizeOfHeaders <= nt.OptionalHeader.SizeOfImage;
    if (!valid) return HostLayout::unsupported;
    const auto stamp=nt.FileHeader.TimeDateStamp, size=nt.OptionalHeader.SizeOfImage;
    if (stamp==0x6A8378BA && size==0x12888000) return HostLayout::legacy;
    if (stamp==0x6AFA31EC && size==0x1383E000) return HostLayout::bedrock65;
    if (stamp==0x6B1C57C1 && size==0x149EE000) return HostLayout::bedrock71;
    return HostLayout::unsupported;
}
inline bool supported_host_headers(const IMAGE_DOS_HEADER& dos, const IMAGE_NT_HEADERS64& nt) noexcept {
    return host_layout(dos,nt)==HostLayout::legacy;
}
inline bool menu_host_headers(const IMAGE_DOS_HEADER& dos, const IMAGE_NT_HEADERS64& nt) noexcept {
    return host_layout(dos,nt)!=HostLayout::unsupported;
}
inline bool running_under_wine() noexcept {
    const auto ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version");
}
// This gate also applies when a third-party injector bypasses Ghostor.exe.
// Unsupported hosts load the DLL inertly: no game hooks or keyboard hook.
inline HostLayout current_layout() noexcept {
    wchar_t path[32768]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,32768);
    if(!length || length>=32768) return HostLayout::unsupported;
    const auto* slash=std::wcsrchr(path,L'\\');
    if(_wcsicmp(slash ? slash+1 : path,L"Minecraft.Windows.exe")!=0) return HostLayout::unsupported;
    const auto base=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if(!base) return HostLayout::unsupported;
    IMAGE_DOS_HEADER dos{}; SIZE_T copied{};
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(base),&dos,sizeof(dos),&copied) || copied!=sizeof(dos) ||
       dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<static_cast<LONG>(sizeof(dos)) || dos.e_lfanew>0x100000) return HostLayout::unsupported;
    IMAGE_NT_HEADERS64 nt{};
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(base+dos.e_lfanew),&nt,sizeof(nt),&copied) || copied!=sizeof(nt)) return HostLayout::unsupported;
    return host_layout(dos,nt);
}
inline bool supported_current_host(bool menu_only = false) noexcept {
    const auto layout=current_layout();
    return menu_only ? running_under_wine() && layout!=HostLayout::unsupported : layout==HostLayout::legacy;
}
inline bool bedrock65_host() noexcept {
    return running_under_wine() && current_layout()==HostLayout::bedrock65;
}
}
