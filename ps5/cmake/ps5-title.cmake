# NuWorld as a PS5 title: the payload SDK's target and sysroot, PS5_Vulkan's title flags. The executable's
# link is ps5/title/link.sh's (RADV, the console's modules, a signed eboot), not the compiler's.
if(NOT DEFINED ENV{PS5_VULKAN})
  message(FATAL_ERROR "set PS5_VULKAN to the PS5_Vulkan checkout (its .deps/native holds the payload SDK and RADV)")
endif()
set(PS5_VULKAN $ENV{PS5_VULKAN})
include(${PS5_VULKAN}/.deps/native/ps5-payload-sdk/toolchain/prospero.cmake)
set(CMAKE_C_COMPILER ${CMAKE_CURRENT_LIST_DIR}/ps5-cc CACHE FILEPATH "" FORCE)
set(CMAKE_CXX_COMPILER ${CMAKE_CURRENT_LIST_DIR}/ps5-cxx CACHE FILEPATH "" FORCE)
set(CMAKE_C_COMPILER_ID Clang)
set(CMAKE_CXX_COMPILER_ID Clang)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(NW_PS5_LINK ${CMAKE_CURRENT_LIST_DIR}/../title/link.sh)
set(CMAKE_C_LINK_EXECUTABLE "${NW_PS5_LINK} <TARGET> <OBJECTS> -- <LINK_LIBRARIES>")
set(CMAKE_CXX_LINK_EXECUTABLE "${NW_PS5_LINK} <TARGET> <OBJECTS> -- <LINK_LIBRARIES>")
# -O3 makes clang 18's optimizer crash on the decomp's terrain.c for this target; -O2 does not.
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
