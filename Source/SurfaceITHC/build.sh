#!/bin/bash
# Builds SurfaceITHC.kext (x86_64) with clang + acidanthera/MacKernelSDK. Run on macOS with Xcode.
set -euo pipefail
cd "$(dirname "$0")"
SDK=${SDK:-MacKernelSDK}
[ -d "$SDK" ] || git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git "$SDK"
OUT=build; rm -rf "$OUT"; mkdir -p "$OUT/obj" "$OUT/SurfaceITHC.kext/Contents/MacOS"
RES=$(clang -print-resource-dir)
COMMON=(-target x86_64-apple-macos10.15 -mkernel -nostdlibinc -isystem "$RES/include" -I "$SDK/Headers"
        -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -O2 -g -Wall
        -Wno-unused-parameter -Wno-inconsistent-missing-override -Wno-deprecated-declarations -fno-stack-protector)
for f in SurfaceITHC/*.cpp; do
  echo "CXX $f"
  clang++ "${COMMON[@]}" -x c++ -std=c++17 -fapple-kext -fno-rtti -fno-exceptions -c "$f" -o "$OUT/obj/$(basename "$f" .cpp).o"
done
echo "CC kmod_info.c"
clang "${COMMON[@]}" -c SurfaceITHC/kmod_info.c -o "$OUT/obj/kmod_info.o"
CCKEXT=()
[ -f "$RES/lib/darwin/libclang_rt.cc_kext.a" ] && CCKEXT=("$RES/lib/darwin/libclang_rt.cc_kext.a")
echo "LD SurfaceITHC"
clang++ -target x86_64-apple-macos10.15 -nostdlib -Xlinker -kext -Xlinker -export_dynamic -Xlinker -no_deduplicate \
  "$OUT"/obj/*.o -L "$SDK/Library/x86_64" -lkmodc++ -lkmod "${CCKEXT[@]}" \
  -o "$OUT/SurfaceITHC.kext/Contents/MacOS/SurfaceITHC"
cp SurfaceITHC/Info.plist "$OUT/SurfaceITHC.kext/Contents/Info.plist"
plutil -lint "$OUT/SurfaceITHC.kext/Contents/Info.plist"
file "$OUT/SurfaceITHC.kext/Contents/MacOS/SurfaceITHC"
echo "--- undefined symbols (resolved by the kernel at load time):"
nm -u "$OUT/SurfaceITHC.kext/Contents/MacOS/SurfaceITHC" | sort | tee "$OUT/undefined.txt" | wc -l
(cd "$OUT" && zip -qr SurfaceITHC.kext.zip SurfaceITHC.kext)
echo "built $OUT/SurfaceITHC.kext"
