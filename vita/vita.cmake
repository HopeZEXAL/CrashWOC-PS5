# The Vita title: for now only the timing test. decomp.cmake links the game into it.
include($ENV{VITASDK}/share/vita.cmake REQUIRED)
set(NW_VITA_TITLEID "NWCRASH01")
add_executable(crashwoc-nuworld vita/src/timing.c vita/src/crash.c vita/src/screen.c vita/src/skin.c src/platform/log.c)
set_target_properties(crashwoc-nuworld PROPERTIES LINKER_LANGUAGE CXX)
target_include_directories(crashwoc-nuworld PRIVATE src vita/src ${CMAKE_CURRENT_BINARY_DIR}/_deps/sdl3-src/src/render)
target_compile_options(crashwoc-nuworld PRIVATE -Wall -Wextra)
target_compile_definitions(crashwoc-nuworld PRIVATE $<$<BOOL:${NUWORLD_NATIVE_FLOAT}>:NW_NATIVE_FLOAT>)
target_link_libraries(crashwoc-nuworld PRIVATE nuworld_frontend nuworld_gfx nuworld_port SDL3::SDL3
  SceAppMgr_stub SceCtrl_stub SceDisplay_stub SceSysmem_stub ScePower_stub pthread m)
# 365 MB for the application instead of 256.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
vita_create_self(eboot.bin crashwoc-nuworld UNSAFE)
vita_create_vpk(nuworld-timing.vpk ${NW_VITA_TITLEID} eboot.bin VERSION 00.01 NAME "NuWorld timing test")
