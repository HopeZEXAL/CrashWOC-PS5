# CrashWOC-PS3: the PS3 title. decomp.cmake links the game into it.
set(NW_PS3_TITLEID "NWCRASH01")
set(NW_PS3_VERSION "00.21")
set(NW_PS3_CONTENT "UP0001-${NW_PS3_TITLEID}_00-CRASHWOCNUWORLD0")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(nw_ps3 ${CMAKE_CURRENT_SOURCE_DIR}/ps3)
set(nw_ps3_shaders ${CMAKE_CURRENT_BINARY_DIR}/gen/ps3_shaders.c)
add_custom_command(OUTPUT ${nw_ps3_shaders}
  COMMAND ${Python3_EXECUTABLE} ${nw_ps3}/tools/embed_shaders.py ${PS3DEV}/bin/rsx-cgc ${nw_ps3}/shaders ${nw_ps3_shaders}
  DEPENDS ${nw_ps3}/tools/embed_shaders.py ${nw_ps3}/shaders/vertex.vcg ${nw_ps3}/shaders/fragment.fcg
  VERBATIM)

add_executable(crashwoc-nuworld ps3/src/main.c ps3/src/screen.c ps3/src/trace.c ps3/src/pads.c ps3/src/gpu_rsx.c ps3/src/rsx_heap.c ${nw_ps3_shaders}
  vita/src/crash.c vita/src/overlay.c vita/src/options.c vita/src/render.c src/frontend/menulink.c src/platform/log.c
  src/platform/audio.c)
set_target_properties(crashwoc-nuworld PROPERTIES LINKER_LANGUAGE CXX SUFFIX .elf)
target_include_directories(crashwoc-nuworld PRIVATE src ps3/src vita/src ${SDL3_SOURCE_DIR}/src/render)
target_compile_options(crashwoc-nuworld PRIVATE -Wall -Wextra)
option(NUWORLD_PS3_LEVEL_TXT "PS3: start in the level that USRDIR/level.txt names, for tests" OFF)
if(NUWORLD_PS3_LEVEL_TXT)
  target_compile_definitions(crashwoc-nuworld PRIVATE NW_PS3_LEVEL_TXT)
endif()
target_link_libraries(crashwoc-nuworld PRIVATE nuworld_frontend nuworld_gfx nuworld_port SDL3::SDL3
  rsx gcm_sys sysutil sysmodule io audio lv2 rt m)
target_link_options(crashwoc-nuworld PRIVATE -Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/crashwoc-nuworld.map)

# The level select's pictures, as the Vita has them.
file(GLOB nw_level_pictures CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/previews/*.png)
set(nw_ps3_pkg ${CMAKE_CURRENT_BINARY_DIR}/CrashWOC-PS3.pkg)
add_custom_command(OUTPUT ${nw_ps3_pkg}
  COMMAND ${Python3_EXECUTABLE} ${nw_ps3}/tools/package.py --ps3dev ${PS3DEV} --source ${CMAKE_CURRENT_SOURCE_DIR}
    --build ${CMAKE_CURRENT_BINARY_DIR} --title "Crash Bandicoot: The Wrath of Cortex" --id ${NW_PS3_TITLEID} --content ${NW_PS3_CONTENT}
    --version ${NW_PS3_VERSION} --sdl ${SDL3_SOURCE_DIR} --elf $<TARGET_FILE:crashwoc-nuworld> --out ${nw_ps3_pkg}
  DEPENDS crashwoc-nuworld ${nw_ps3}/tools/package.py ${nw_ps3}/title/ICON0.PNG ${nw_ps3}/title/PIC1.PNG ${nw_ps3}/title/CREDITS.txt ${nw_level_pictures}
  VERBATIM)
add_custom_target(pkg DEPENDS ${nw_ps3_pkg})
