# ANTI OCD - builds with Visual Studio (MSVC) or MinGW-w64 (MSYS2)
#   Visual Studio:  cmake -B build            then  cmake --build build --config Release
#   MSYS2 (MINGW64): cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release  then  cmake --build build
cmake_minimum_required(VERSION 3.16)
project(ANTI_OCD LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(IMGUI third_party/imgui)
set(MINIZ third_party/miniz)
add_executable(ANTI_OCD WIN32
    src/main.cpp src/obs_ws.h src/recorder.h src/wgc.h src/savefmt.h src/lime_decrypt.h src/steamach.h
    src/looks.inc src/overlay.inc src/recbadge.inc src/emu_ach.inc src/setup.inc src/savefind.inc src/extras.inc src/extras2.inc src/perf.inc
    ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
    ${IMGUI}/backends/imgui_impl_win32.cpp ${IMGUI}/backends/imgui_impl_dx11.cpp ${IMGUI}/misc/cpp/imgui_stdlib.cpp
    ${MINIZ}/miniz.c ${MINIZ}/miniz_tdef.c ${MINIZ}/miniz_tinfl.c ${MINIZ}/miniz_zip.c
    res/app.rc)
set_target_properties(ANTI_OCD PROPERTIES OUTPUT_NAME "ANTI OCD")
target_include_directories(ANTI_OCD PRIVATE ${IMGUI} ${IMGUI}/backends ${MINIZ} third_party/json/single_include)
target_compile_definitions(ANTI_OCD PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_libraries(ANTI_OCD PRIVATE d3d11 d3dcompiler dxgi dwmapi ole32 uuid shell32 comdlg32 version
    gdi32 user32 imm32 advapi32 winhttp bcrypt crypt32 windowscodecs
    mfplat mfreadwrite mfuuid mmdevapi ksuser winmm gdiplus oleaut32 propsys shlwapi psapi netapi32 ws2_32 secur32)

if(MSVC)
    # main.cpp is UTF-8; wWinMain entry; static runtime so the exe runs anywhere
    target_compile_options(ANTI_OCD PRIVATE /utf-8 /W3)
    set_property(TARGET ANTI_OCD PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(ANTI_OCD PRIVATE /ENTRY:wWinMainCRTStartup /MANIFEST:NO)
else()
    target_link_options(ANTI_OCD PRIVATE -municode -static -static-libgcc -static-libstdc++ $<$<CONFIG:Release>:-s>)
endif()
