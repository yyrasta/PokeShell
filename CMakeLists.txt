# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.20)
project(pokeshell VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(POKESHELL_SANITIZE "Build with ASan+UBSan" OFF)
option(POKESHELL_TESTS "Build unit tests" ON)
option(POKESHELL_TESTHOOKS "Enable synthetic-input IPC commands (debug/CI only)" OFF)
set(POKESHELL_DATA_DIR "${CMAKE_INSTALL_PREFIX}/share/pokeshell" CACHE STRING "Install location of themes/layouts/assets")

add_compile_options(-Wall -Wextra -Wno-unused-parameter)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  add_compile_options(-O2 -fdata-sections -ffunction-sections)
  add_link_options(-Wl,--gc-sections)
endif()
if(POKESHELL_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(XKB REQUIRED IMPORTED_TARGET xkbcommon)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(PULSE IMPORTED_TARGET libpulse)
pkg_check_modules(RSVG IMPORTED_TARGET librsvg-2.0)
pkg_check_modules(WLP REQUIRED wayland-protocols)
pkg_get_variable(WLP_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
find_package(tomlplusplus QUIET)
if(NOT tomlplusplus_FOUND)
  pkg_check_modules(TOMLPP REQUIRED IMPORTED_TARGET tomlplusplus)
  set(TOML_TARGET PkgConfig::TOMLPP)
else()
  set(TOML_TARGET tomlplusplus::tomlplusplus)
endif()
find_path(STB_INCLUDE stb_image.h PATH_SUFFIXES stb)
find_library(PAM_LIB pam)

# ---- Wayland protocols (generated at build time; nothing generated is committed) --------------------------------
set(PROTO_XML
  ${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml
  ${WLP_DIR}/stable/xdg-shell/xdg-shell.xml
  ${WLP_DIR}/stable/viewporter/viewporter.xml
  ${WLP_DIR}/staging/fractional-scale/fractional-scale-v1.xml
  ${WLP_DIR}/staging/single-pixel-buffer/single-pixel-buffer-v1.xml
  ${WLP_DIR}/staging/cursor-shape/cursor-shape-v1.xml
  ${WLP_DIR}/unstable/tablet/tablet-unstable-v2.xml
  ${WLP_DIR}/staging/ext-session-lock/ext-session-lock-v1.xml
  ${WLP_DIR}/staging/ext-background-effect/ext-background-effect-v1.xml)
set(PROTO_SRC "")
foreach(xml ${PROTO_XML})
  get_filename_component(name ${xml} NAME_WE)
  set(hdr ${CMAKE_BINARY_DIR}/gen/${name}-client-protocol.h)
  set(src ${CMAKE_BINARY_DIR}/gen/${name}-protocol.c)
  set(fixup "")
  if(name STREQUAL "wlr-layer-shell-unstable-v1")
    set(fixup COMMAND sed -i "s/\\bnamespace\\b/namespace_/g" ${hdr})  # C++ keyword used as an argument name
  endif()
  add_custom_command(OUTPUT ${hdr} ${src}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/gen
    COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${hdr}
    COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${src}
    ${fixup}
    DEPENDS ${xml} VERBATIM)
  list(APPEND PROTO_SRC ${src} ${hdr})
endforeach()
add_library(ps_protocols STATIC ${PROTO_SRC})
target_include_directories(ps_protocols PUBLIC ${CMAKE_BINARY_DIR}/gen)
target_link_libraries(ps_protocols PUBLIC PkgConfig::WAYLAND)

# ---- core library (everything except main) ------------------------------------------------------------------------
add_library(ps_core STATIC
  core/util.cpp core/json.cpp core/loop.cpp core/config.cpp
  ipc/ipc.cpp
  ui/painter.cpp ui/sprites.cpp ui/widget.cpp ui/display.cpp ui/surface.cpp
  services/hypr.cpp services/niri.cpp services/mpris.cpp services/niricfg.cpp services/compositor.cpp services/apps.cpp services/battery.cpp services/audio.cpp services/notifd.cpp
  services/sysinfo.cpp services/icons.cpp
  modules/shell.cpp modules/bar.cpp modules/launcher.cpp modules/panel.cpp modules/overlays.cpp modules/wallpaper.cpp
  modules/lock.cpp modules/settings.cpp modules/backdrop.cpp services/netbt.cpp modules/panel_pages.cpp modules/usage_ring.cpp)
target_include_directories(ps_core PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ps_core PUBLIC ps_protocols PkgConfig::XKB PkgConfig::PANGOCAIRO PkgConfig::FONTCONFIG
                      PkgConfig::SYSTEMD ${TOML_TARGET})
if(RSVG_FOUND)
  target_compile_definitions(ps_core PUBLIC PS_HAVE_RSVG=1)
  target_link_libraries(ps_core PUBLIC PkgConfig::RSVG)
else()
  message(WARNING "librsvg not found: SVG app icons disabled (install librsvg2-devel)")
endif()
if(PULSE_FOUND)
  target_compile_definitions(ps_core PUBLIC PS_HAVE_PULSE=1)
  target_link_libraries(ps_core PUBLIC PkgConfig::PULSE)
endif()
if(PAM_LIB)
  target_compile_definitions(ps_core PUBLIC PS_HAVE_PAM=1)
  target_link_libraries(ps_core PUBLIC ${PAM_LIB})
endif()
if(STB_INCLUDE)
  target_include_directories(ps_core PRIVATE ${STB_INCLUDE})
  target_compile_definitions(ps_core PRIVATE PS_HAVE_STB=1)
endif()
if(POKESHELL_TESTHOOKS)
  target_compile_definitions(ps_core PUBLIC PS_TESTHOOKS=1)
endif()
target_compile_definitions(ps_core PUBLIC PS_DATA_DIR="${POKESHELL_DATA_DIR}")

add_executable(pokeshell app/main.cpp)
target_link_libraries(pokeshell PRIVATE ps_core)

# ---- install ------------------------------------------------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS pokeshell RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY themes layouts assets DESTINATION ${CMAKE_INSTALL_DATADIR}/pokeshell)
install(FILES config.example.toml DESTINATION ${CMAKE_INSTALL_DATADIR}/pokeshell)
install(FILES packaging/pokeshell.pam DESTINATION /etc/pam.d RENAME pokeshell)
install(FILES packaging/pokeshell.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/wayland-sessions OPTIONAL)

if(POKESHELL_TESTS)
  find_path(DOCTEST_INCLUDE doctest/doctest.h)
  if(DOCTEST_INCLUDE)
    enable_testing()
    add_subdirectory(tests)
  else()
    message(STATUS "doctest not found: unit tests skipped (install doctest-devel / doctest to enable)")
  endif()
endif()
