# CrashWOC-Switch: the homebrew title. cmake/decomp.cmake links the game into it.
target_sources(crashwoc-nuworld PRIVATE switch/src/host.c)
set_target_properties(crashwoc-nuworld PROPERTIES OUTPUT_NAME CrashWOC-Switch SUFFIX .elf LINKER_LANGUAGE CXX)
target_link_options(crashwoc-nuworld PRIVATE -Wl,--wrap=rename -Wl,-Map,CrashWOC-Switch.map)

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(NW_SWITCH_VERSION "0.1.0" CACHE STRING "The version the homebrew menu shows")
set(nw_nro ${CMAKE_CURRENT_BINARY_DIR}/CrashWOC-Switch.nro)
add_custom_command(OUTPUT ${nw_nro}
  COMMAND ${DEVKITPRO}/tools/bin/nacptool --create "Crash Bandicoot: The Wrath of Cortex" "HopeZEXAL"
    ${NW_SWITCH_VERSION} CrashWOC-Switch.nacp
  COMMAND ${DEVKITPRO}/tools/bin/elf2nro $<TARGET_FILE:crashwoc-nuworld> ${nw_nro}
    --icon=${CMAKE_CURRENT_SOURCE_DIR}/switch/title/icon.jpg --nacp=CrashWOC-Switch.nacp
  DEPENDS crashwoc-nuworld ${CMAKE_CURRENT_SOURCE_DIR}/switch/title/icon.jpg
  VERBATIM)
add_custom_target(nro ALL DEPENDS ${nw_nro})

# The installable title's parts, which switch/packer seals with the player's own keys.
set(nw_title ${CMAKE_CURRENT_BINARY_DIR}/title)
add_custom_command(OUTPUT ${nw_title}/main
  COMMAND ${CMAKE_COMMAND} -E make_directory ${nw_title}
  COMMAND ${DEVKITPRO}/tools/bin/nacptool --create "Crash Bandicoot: The Wrath of Cortex" "HopeZEXAL"
    ${NW_SWITCH_VERSION} ${nw_title}/control.nacp --titleid=05574F4352530000
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/switch/tools/nacp.py ${nw_title}/control.nacp
  COMMAND ${DEVKITPRO}/tools/bin/npdmtool ${CMAKE_CURRENT_SOURCE_DIR}/switch/title/title.json ${nw_title}/main.npdm
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/switch/title/icon.jpg ${nw_title}/icon.jpg
  COMMAND ${DEVKITPRO}/tools/bin/elf2nso $<TARGET_FILE:crashwoc-nuworld> ${nw_title}/main
  DEPENDS crashwoc-nuworld ${CMAKE_CURRENT_SOURCE_DIR}/switch/title/icon.jpg
    ${CMAKE_CURRENT_SOURCE_DIR}/switch/title/title.json ${CMAKE_CURRENT_SOURCE_DIR}/switch/tools/nacp.py
  VERBATIM)
add_custom_target(title ALL DEPENDS ${nw_title}/main)
