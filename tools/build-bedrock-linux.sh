#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export GHOSTOR_WINSDK="${GHOSTOR_WINSDK:-$PWD/build/toolchain/winsdk}"
[[ -f "$GHOSTOR_WINSDK/sdk/include/um/Windows.h" ]] || { printf 'Missing Windows SDK at %s\n' "$GHOSTOR_WINSDK" >&2; exit 1; }
mkdir -p build/package
exec 9>build/package.lock
flock -x 9
g++ -std=c++20 -O2 -Wall -Wextra Source/Linux/esp_canvas.cpp \
    $(pkg-config --cflags --libs x11 xext xrender cairo) -o build/package/ghostor-esp
cmake --fresh -S Source/Mod -B build/wine -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/tools/windows-clang.cmake" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CROSSCOMPILING_EMULATOR=wine
cmake --build build/wine --parallel "${GHOSTOR_BUILD_JOBS:-4}"
mkdir -p dist
cp build/wine/GhostorClient.dll build/package/GhostorClient.dll
sdk_flags=(-fuse-ld=lld --target=x86_64-pc-windows-msvc /std:c++20 /EHsc /O2 /MT /DUNICODE /D_UNICODE
    "/imsvc$GHOSTOR_WINSDK/crt/include" "/imsvc$GHOSTOR_WINSDK/sdk/include/ucrt"
    "/imsvc$GHOSTOR_WINSDK/sdk/include/um" "/imsvc$GHOSTOR_WINSDK/sdk/include/shared")
link_flags=(/link "/libpath:$GHOSTOR_WINSDK/crt/lib/x86_64" "/libpath:$GHOSTOR_WINSDK/sdk/lib/um/x86_64"
    "/libpath:$GHOSTOR_WINSDK/sdk/lib/ucrt/x86_64" /manifest:no)
clang-cl "${sdk_flags[@]}" Source/Linux/injection_host.cpp /Fobuild/wine/injection_host.obj /Febuild/package/GhostorInjectionHost.exe "${link_flags[@]}"
python3 - <<'PY'
from pathlib import Path
import hashlib
rows=['#pragma once']
for label,name in [('dll','GhostorClient.dll'),('host','GhostorInjectionHost.exe')]:
    rows.append('inline constexpr char ghostor_'+label+'_sha256[] = "'+hashlib.sha256((Path('build/package')/name).read_bytes()).hexdigest()+'";')
Path('build/wine/bundle_hash.hpp').write_text('\n'.join(rows)+'\n')
PY
clang-cl "${sdk_flags[@]}" /Ibuild/wine Source/Linux/injector.cpp /Fobuild/wine/injector.obj /Febuild/package/GhostorWineInjector.exe "${link_flags[@]}"
python3 - <<'PY'
from pathlib import Path
import hashlib
import os, shutil
names=['GhostorInjectionHost.exe','GhostorWineInjector.exe','GhostorClient.dll','ghostor-esp']
files=[Path('build/package')/name for name in names]
checksums=''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in files)
# Publish only after the complete matching bundle has compiled successfully.
# Replace inodes, never overwrite a DLL already mapped into a Wine process.
for source in files:
    staged=Path('dist')/('.'+source.name+'.new')
    shutil.copyfile(source,staged)
    if source.name == 'ghostor-esp':
        staged.chmod(0o755)
    os.replace(staged,Path('dist')/source.name)
manifest=Path('dist/.SHA256SUMS.txt.new')
manifest.write_text(checksums)
os.replace(manifest,Path('dist/SHA256SUMS.txt'))
PY
printf 'Built dist/GhostorClient.dll and the Wine injector. Run ./ghostor self-test to test in an isolated prefix.\n'
