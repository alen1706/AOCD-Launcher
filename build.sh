#!/bin/bash
# Cross-compile ANTI OCD.exe with MinGW-w64 (works the same with MSYS2 on Windows: use g++ instead of the prefix)
set -e
cd "$(dirname "$0")"
CXX=${CXX:-x86_64-w64-mingw32-g++-posix}
CC=${CC:-x86_64-w64-mingw32-gcc-posix}
WINDRES=${WINDRES:-x86_64-w64-mingw32-windres}
IMGUI=third_party/imgui
MINIZ=third_party/miniz
mkdir -p build/obj
FLAGS="-O2 -DNDEBUG -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS"
INC="-I$IMGUI -I$IMGUI/backends -I$MINIZ -Ithird_party/json/single_include"
for f in $MINIZ/miniz.c $MINIZ/miniz_tdef.c $MINIZ/miniz_tinfl.c $MINIZ/miniz_zip.c; do
  o=build/obj/$(basename $f .c).o; [ -f $o ] || $CC -O2 -I$MINIZ -c $f -o $o
done
for f in $IMGUI/imgui.cpp $IMGUI/imgui_draw.cpp $IMGUI/imgui_tables.cpp $IMGUI/imgui_widgets.cpp \
         $IMGUI/backends/imgui_impl_win32.cpp $IMGUI/backends/imgui_impl_dx11.cpp $IMGUI/misc/cpp/imgui_stdlib.cpp; do
  o=build/obj/$(basename $f .cpp).o; [ -f $o ] || $CXX $FLAGS -std=c++17 $INC -c $f -o $o
done
command -v python3 >/dev/null && python3 tools/gen_settings_index.py || echo "python3 not found - using the settings index as it is"
$WINDRES res/app.rc -O coff -o build/obj/app_res.o
$CXX $FLAGS -std=c++17 -Wall -Wno-unused-function $INC -c src/main.cpp -o build/obj/main.o
$CXX -o "build/ANTI OCD.exe" build/obj/*.o -mwindows -municode -static -static-libgcc -static-libstdc++ -s -Wl,-Map=build/aocd.map \
  -ld3d11 -ld3dcompiler -ldxgi -ldwmapi -lole32 -luuid -lshell32 -lcomdlg32 -lversion -lgdi32 -luser32 -limm32 -ladvapi32 -lwinhttp -lbcrypt -lcrypt32 -lwindowscodecs -lmfplat -lmfreadwrite -lmfuuid -lmmdevapi -lksuser -lwinmm -lgdiplus -loleaut32 -lpropsys -lshlwapi -lpsapi -lnetapi32 -lws2_32 -lsecur32
ls -la "build/ANTI OCD.exe"
