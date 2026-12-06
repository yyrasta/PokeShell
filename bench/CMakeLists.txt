# SPDX-License-Identifier: MIT
# PokeShell Phase-1 benchmark rig. Dev tooling only: none of this ships in the shell.
#
#   cmake -S bench -B build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/bench
#
# Targets (optional ones are skipped with a message if their dependencies are missing):
#   wl_cairo_bar  Cairo+Pango software client, wlr-layer-shell + wl_shm + fractional-scale + viewporter  [required]
#   gtk4_bar      same scene in GTK4 + gtk4-layer-shell                                                  [optional]
#   qt_runner     same scene in Qt Quick (QML), plain xdg_toplevel (see README for why)                  [optional]
#   libcost       resident-memory cost of linking cairo/pango/librsvg/libsystemd/libpulse/GTK            [optional]
cmake_minimum_required(VERSION 3.20)
project(pokeshell_bench C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)
set(CMAKE_BUILD_RPATH_USE_LINK_PATH ON)  # finds a locally built gtk4-layer-shell without LD_LIBRARY_PATH

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_get_variable(WLP_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

# --- Wayland protocol glue (generated at build time; nothing generated is committed) -------------------
set(PROTO_XML
  ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml   # vendored, MIT (see file header)
  ${WLP_DIR}/stable/xdg-shell/xdg-shell.xml                               # layer-shell references xdg_popup
  ${WLP_DIR}/stable/viewporter/viewporter.xml
  ${WLP_DIR}/staging/fractional-scale/fractional-scale-v1.xml)
set(PROTO_SRC "")
foreach(xml ${PROTO_XML})
  get_filename_component(name ${xml} NAME_WE)
  set(hdr ${CMAKE_CURRENT_BINARY_DIR}/gen/${name}-client-protocol.h)
  set(src ${CMAKE_CURRENT_BINARY_DIR}/gen/${name}-protocol.c)
  set(fixup "")
  if(name STREQUAL "wlr-layer-shell-unstable-v1")
    # The protocol names an argument `namespace`, which is a C++ keyword; rename it in the generated header only
    # (argument names are not part of the wire format).
    set(fixup COMMAND sed -i "s/\\bnamespace\\b/namespace_/g" ${hdr})
  endif()
  add_custom_command(
    OUTPUT ${hdr} ${src}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/gen
    COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${hdr}
    COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${src}
    ${fixup}
    DEPENDS ${xml}
    VERBATIM)
  list(APPEND PROTO_SRC ${src} ${hdr})
endforeach()
add_library(bench_protocols STATIC ${PROTO_SRC})
target_include_directories(bench_protocols PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/gen)
target_link_libraries(bench_protocols PUBLIC PkgConfig::WAYLAND_CLIENT)

# --- 1. Cairo + Pango client ----------------------------------------------------------------------------
add_executable(wl_cairo_bar wl_cairo_bar.cpp)
target_link_libraries(wl_cairo_bar PRIVATE bench_protocols PkgConfig::CAIRO PkgConfig::PANGOCAIRO)

# --- 2. GTK4 + gtk4-layer-shell (optional) ---------------------------------------------------------------
pkg_check_modules(GTK4 IMPORTED_TARGET gtk4)
pkg_check_modules(GTK4_LS IMPORTED_TARGET gtk4-layer-shell-0)
if(GTK4_FOUND AND GTK4_LS_FOUND)
  add_executable(gtk4_bar gtk4_bar.c)
  target_link_libraries(gtk4_bar PRIVATE PkgConfig::GTK4 PkgConfig::GTK4_LS m)
else()
  message(STATUS "gtk4_bar skipped (gtk4=${GTK4_FOUND} gtk4-layer-shell-0=${GTK4_LS_FOUND}); "
                 "set PKG_CONFIG_PATH to a gtk4-layer-shell install if you built it locally")
endif()

# --- 3. Qt Quick (optional) -------------------------------------------------------------------------------
find_package(Qt6 QUIET COMPONENTS Gui Qml Quick)
if(Qt6_FOUND)
  add_executable(qt_runner qt_runner.cpp)
  set_target_properties(qt_runner PROPERTIES AUTOMOC ON)
  target_link_libraries(qt_runner PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick)
  # QML lives next to the sources; the runner takes --qml-dir, nothing is baked in.
else()
  message(STATUS "qt_runner skipped (Qt6 Gui/Qml/Quick not found)")
endif()

# --- 4. Library resident-cost probes ------------------------------------------------------------------------
# One tiny executable per library, all built from libcost.c with a different -DPROBE_x. Each initialises the
# library, does one representative operation, then prints its own PSS/RSS. (probe PSS) - (libcost_null PSS)
# is the incremental resident cost of that dependency. Run via `bench.py libcost`.
function(add_probe name define)
  add_executable(libcost_${name} libcost.c)
  target_compile_definitions(libcost_${name} PRIVATE ${define}=1)
  if(ARGN)
    target_link_libraries(libcost_${name} PRIVATE ${ARGN})
  endif()
endfunction()
add_probe(null  PROBE_NULL)
add_probe(cairo PROBE_CAIRO PkgConfig::CAIRO)
add_probe(pango PROBE_PANGO PkgConfig::PANGOCAIRO)
pkg_check_modules(RSVG IMPORTED_TARGET librsvg-2.0)
pkg_check_modules(SYSTEMD IMPORTED_TARGET libsystemd)
pkg_check_modules(PULSE IMPORTED_TARGET libpulse)
pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)
if(PIPEWIRE_FOUND)
  add_probe(pipewire PROBE_PIPEWIRE PkgConfig::PIPEWIRE)
endif()
if(RSVG_FOUND)
  add_probe(rsvg PROBE_RSVG PkgConfig::RSVG PkgConfig::CAIRO)
endif()
if(SYSTEMD_FOUND)
  add_probe(systemd PROBE_SYSTEMD PkgConfig::SYSTEMD)
endif()
if(PULSE_FOUND)
  add_probe(pulse PROBE_PULSE PkgConfig::PULSE)
endif()
