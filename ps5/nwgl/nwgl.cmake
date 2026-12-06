# NWGL: NuWorld's OpenGL on Vulkan (ps5/nwgl). NUWORLD_NWGL builds it in for a desktop test or the PS5.
set(NW_NWGL_DIR ${CMAKE_CURRENT_LIST_DIR})
set(NW_NWGL_GLSLANG_ROOT "" CACHE PATH "glslang install prefix (lib/ and include/)")
set(NW_NWGL_VULKAN_HEADERS "" CACHE PATH "Vulkan headers (vulkan/vulkan.h)")
set(NW_NWGL_VOLK "" CACHE PATH "volk source tree")
set(NW_NWGL_VMA "" CACHE PATH "VulkanMemoryAllocator include directory")

add_library(nuworld_nwgl STATIC
  ${NW_NWGL_DIR}/nwgl_gl.c
  ${NW_NWGL_DIR}/nwgl_vk.c
  ${NW_NWGL_DIR}/nwgl_glsl.cpp
  ${NW_NWGL_DIR}/nwgl_vma.cpp
  ${NW_NWGL_VOLK}/volk.c)
target_include_directories(nuworld_nwgl PUBLIC ${NW_NWGL_DIR} ${NW_NWGL_VOLK} ${NW_NWGL_VMA} ${NW_NWGL_VULKAN_HEADERS}
  ${NW_NWGL_GLSLANG_ROOT}/include)
target_compile_definitions(nuworld_nwgl PUBLIC VK_NO_PROTOTYPES)
target_compile_options(nuworld_nwgl PRIVATE -w)
# glslang's libraries name each other: one group resolves them in any order.
target_link_libraries(nuworld_nwgl PUBLIC
  "-Wl,--start-group"
  ${NW_NWGL_GLSLANG_ROOT}/lib/libglslang.a ${NW_NWGL_GLSLANG_ROOT}/lib/libMachineIndependent.a
  ${NW_NWGL_GLSLANG_ROOT}/lib/libGenericCodeGen.a ${NW_NWGL_GLSLANG_ROOT}/lib/libOSDependent.a
  ${NW_NWGL_GLSLANG_ROOT}/lib/libSPIRV.a ${NW_NWGL_GLSLANG_ROOT}/lib/libglslang-default-resource-limits.a
  "-Wl,--end-group")
if(NOT PS5)
  target_link_libraries(nuworld_nwgl PUBLIC ${CMAKE_DL_LIBS} pthread)
endif()

foreach(t crashwoc-nuworld nuworld-updater)
  if(TARGET ${t})
    target_sources(${t} PRIVATE ${NW_NWGL_DIR}/nw_sdlgl.c)
    target_compile_options(${t} PRIVATE "SHELL:-include ${NW_NWGL_DIR}/nw_sdlgl.h")
  endif()
endforeach()
target_link_libraries(nuworld_imgui PUBLIC nuworld_nwgl)
target_compile_definitions(nuworld_imgui PRIVATE IMGUI_IMPL_OPENGL_LOADER_CUSTOM)
target_compile_options(nuworld_imgui PRIVATE "SHELL:-include ${NW_NWGL_DIR}/imgui_gl_loader.h")
target_include_directories(nuworld_imgui PRIVATE ${NW_NWGL_DIR}/include)
# glslang is built without RTTI: UBSan's vptr check cannot see its types.
if(NUWORLD_SANITIZE)
  set_source_files_properties(${NW_NWGL_DIR}/nwgl_glsl.cpp PROPERTIES COMPILE_OPTIONS -fno-sanitize=vptr)
endif()
