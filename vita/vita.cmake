# CrashWOC-Vita: the Vita title. decomp.cmake links the game into it.
include($ENV{VITASDK}/share/vita.cmake REQUIRED)
set(NW_VITA_TITLEID "NWCRASH01")
add_executable(crashwoc-nuworld vita/src/main.c vita/src/crash.c vita/src/screen.c vita/src/overlay.c vita/src/pads.c vita/src/files.c vita/src/render.c
  vita/src/options.c src/frontend/menulink.c
  vita/src/gpu_gxm.c vita/src/shaders.c src/platform/log.c src/platform/audio.c)
set_target_properties(crashwoc-nuworld PROPERTIES LINKER_LANGUAGE CXX)
target_include_directories(crashwoc-nuworld PRIVATE src vita/src ${CMAKE_CURRENT_BINARY_DIR}/_deps/sdl3-src/src/render)
target_compile_options(crashwoc-nuworld PRIVATE -Wall -Wextra)
# Only for an emulator, which has no shader compiler: a folder with an emulator_shaders.h (vita/src/gpu_gxm.h).
set(NUWORLD_VITA_EMULATOR_SHADERS "" CACHE PATH "Vita: compiled shaders to test the renderer with in an emulator")
if(NUWORLD_VITA_EMULATOR_SHADERS)
  target_compile_definitions(crashwoc-nuworld PRIVATE NV_EMULATOR_SHADERS)
  target_include_directories(crashwoc-nuworld PRIVATE ${NUWORLD_VITA_EMULATOR_SHADERS})
endif()
target_link_libraries(crashwoc-nuworld PRIVATE nuworld_frontend nuworld_gfx nuworld_port SDL3::SDL3
  SceShaccCg_stub_weak SceGxm_stub SceTouch_stub SceAppMgr_stub SceCtrl_stub SceDisplay_stub SceSysmem_stub ScePower_stub
  pthread m)
# 365 MB for the application instead of 256.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
target_link_options(crashwoc-nuworld PRIVATE -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/vita/cmake/room.ld)
vita_create_self(eboot.bin crashwoc-nuworld UNSAFE)
set(NUWORLD_VITA_ART "${CMAKE_CURRENT_SOURCE_DIR}/vita/title" CACHE PATH
    "Folder of icon0.png, pic0.png, bg0.png and startup.png: pictures of your own, for a build you keep")
# The level select's pictures.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB nw_level_pictures CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/previews/*.png)
set(nw_vita_files)
set(nw_vita_pictures)
foreach(picture ${nw_level_pictures})
  get_filename_component(name ${picture} NAME)
  list(APPEND nw_vita_pictures ${CMAKE_CURRENT_BINARY_DIR}/previews/${name})
  list(APPEND nw_vita_files FILE ${CMAKE_CURRENT_BINARY_DIR}/previews/${name} previews/${name})
endforeach()
add_custom_command(OUTPUT ${nw_vita_pictures}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/vita/tools/level_pictures.py
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/previews ${CMAKE_CURRENT_BINARY_DIR}/previews
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vita/tools/level_pictures.py ${nw_level_pictures}
  VERBATIM)
vita_create_vpk(CrashWOC-Vita.vpk ${NW_VITA_TITLEID} eboot.bin VERSION 00.33 NAME "CrashWOC-Vita"
  FILE ${NUWORLD_VITA_ART}/icon0.png sce_sys/icon0.png
  FILE ${NUWORLD_VITA_ART}/pic0.png sce_sys/pic0.png
  FILE ${NUWORLD_VITA_ART}/bg0.png sce_sys/livearea/contents/bg0.png
  FILE ${NUWORLD_VITA_ART}/startup.png sce_sys/livearea/contents/startup.png
  FILE vita/title/template.xml sce_sys/livearea/contents/template.xml
  FILE vita/title/CREDITS.txt CREDITS.txt
  FILE LICENSE licenses/GPL-3.0.txt
  FILE ${SDL3_SOURCE_DIR}/LICENSE.txt licenses/SDL3.txt
  ${nw_vita_files})
