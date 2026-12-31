# SDL3's sources with ps3/sdl/ps3sys.c in place of a system it knows, as SDL3::SDL3.
set(sdl ${SDL3_SOURCE_DIR})
file(GLOB nw_sdl_c
  ${sdl}/src/*.c ${sdl}/src/atomic/*.c ${sdl}/src/audio/*.c ${sdl}/src/audio/dummy/*.c ${sdl}/src/camera/*.c
  ${sdl}/src/camera/dummy/*.c ${sdl}/src/cpuinfo/*.c ${sdl}/src/dialog/*.c ${sdl}/src/dialog/dummy/*.c
  ${sdl}/src/dynapi/*.c ${sdl}/src/events/*.c ${sdl}/src/filesystem/*.c ${sdl}/src/filesystem/posix/*.c
  ${sdl}/src/gpu/*.c ${sdl}/src/haptic/*.c ${sdl}/src/haptic/dummy/*.c ${sdl}/src/hidapi/*.c ${sdl}/src/io/*.c
  ${sdl}/src/io/generic/*.c ${sdl}/src/joystick/*.c ${sdl}/src/joystick/dummy/*.c ${sdl}/src/libm/*.c
  ${sdl}/src/loadso/dummy/*.c ${sdl}/src/locale/*.c ${sdl}/src/locale/dummy/*.c ${sdl}/src/main/*.c
  ${sdl}/src/main/generic/*.c ${sdl}/src/misc/*.c ${sdl}/src/misc/dummy/*.c ${sdl}/src/power/*.c
  ${sdl}/src/process/*.c ${sdl}/src/process/dummy/*.c ${sdl}/src/render/*.c ${sdl}/src/render/software/*.c
  ${sdl}/src/sensor/*.c ${sdl}/src/sensor/dummy/*.c ${sdl}/src/stdlib/*.c ${sdl}/src/storage/*.c
  ${sdl}/src/storage/generic/*.c ${sdl}/src/thread/SDL_thread.c ${sdl}/src/thread/generic/SDL_syscond.c
  ${sdl}/src/thread/generic/SDL_sysrwlock.c ${sdl}/src/thread/generic/SDL_systls.c ${sdl}/src/time/*.c
  ${sdl}/src/timer/*.c ${sdl}/src/tray/*.c ${sdl}/src/tray/dummy/*.c ${sdl}/src/video/*.c ${sdl}/src/video/dummy/*.c
  ${sdl}/src/video/yuv2rgb/*.c)
add_library(SDL3-ps3 STATIC ${nw_sdl_c} ${CMAKE_CURRENT_LIST_DIR}/ps3sys.c)
target_include_directories(SDL3-ps3 PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/include ${sdl}/src)
target_include_directories(SDL3-ps3 SYSTEM PUBLIC ${sdl}/include)
target_compile_options(SDL3-ps3 PRIVATE -w -Werror=implicit-function-declaration -Werror=int-conversion)
target_compile_definitions(SDL3-ps3 PRIVATE DLL_EXPORT= PUBLIC SDL_MAIN_HANDLED)
set_source_files_properties(${sdl}/src/io/SDL_iostream.c PROPERTIES COMPILE_DEFINITIONS fopen=nw_ps3_fopen)
set_source_files_properties(${sdl}/src/filesystem/posix/SDL_sysfsops.c PROPERTIES COMPILE_DEFINITIONS "remove=nw_ps3_remove;mkdir=nw_ps3_mkdir;rename=nw_ps3_rename")
target_link_libraries(SDL3-ps3 PUBLIC audio)
add_library(SDL3::SDL3 ALIAS SDL3-ps3)
