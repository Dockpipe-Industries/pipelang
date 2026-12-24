cmake_minimum_required(VERSION 3.21.1)
project(PipeViewSettings LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)

set(PIPEKIT_CACHE "" CACHE PATH "Cache containing the locked controls package")
set(SETTINGS_VIEW_FORMAT "pview" CACHE STRING "Settings source format")
set_property(CACHE SETTINGS_VIEW_FORMAT PROPERTY STRINGS pview pxml)
if(NOT SETTINGS_VIEW_FORMAT MATCHES "^(pview|pxml)$")
    message(FATAL_ERROR "Expected pview or pxml")
endif()
set(SETTINGS_BACKEND "native" CACHE STRING "Desktop renderer")
set_property(CACHE SETTINGS_BACKEND PROPERTY STRINGS native qt)
pipelang_add_desktop_form(settings-window BACKEND "${SETTINGS_BACKEND}"
    MODEL Settings.pipe VIEW "Settings.${SETTINGS_VIEW_FORMAT}"
    NAMESPACE settings_app CACHE "${PIPEKIT_CACHE}")

if(PIPEVIEW_EXPORT_ONLY)
    return()
endif()

if(BUILD_TESTING AND SETTINGS_BACKEND STREQUAL "native")
    find_program(XVFB_RUN xvfb-run REQUIRED)
    foreach(theme IN ITEMS auto system light dark fallback)
        set(captures "${CMAKE_CURRENT_BINARY_DIR}/${theme}")
        file(MAKE_DIRECTORY "${captures}")
        add_test(NAME SettingsInput-${theme}
            COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
                bash "${CMAKE_CURRENT_SOURCE_DIR}/WindowTest.sh" "$<TARGET_FILE:settings-window>" "${theme}")
        set_tests_properties(SettingsInput-${theme} PROPERTIES ENVIRONMENT "WAYLAND_DISPLAY=;WAYLAND_SOCKET=" TIMEOUT 30 WORKING_DIRECTORY "${captures}")
    endforeach()
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/portal")
    add_test(NAME SettingsPortal
        COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
            bash "${CMAKE_CURRENT_SOURCE_DIR}/PortalTest.sh" "$<TARGET_FILE:settings-window>")
    set_tests_properties(SettingsPortal PROPERTIES ENVIRONMENT "WAYLAND_DISPLAY=;WAYLAND_SOCKET=" TIMEOUT 45 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/portal")
endif()

option(PIPEVIEW_TEST_PLASMA "Run the isolated Debian 12 Plasma Wayland test" OFF)
if(BUILD_TESTING AND PIPEVIEW_TEST_PLASMA)
    if(SETTINGS_BACKEND STREQUAL "native" AND (NOT PIPEVIEW_WAYLAND OR NOT TARGET PkgConfig::PIPEVIEW_SDL))
        message(FATAL_ERROR "The Plasma test requires the SDL2 Wayland transport")
    endif()
    add_test(NAME SettingsPlasma
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/PlasmaTest.sh" "$<TARGET_FILE:settings-window>" "${SETTINGS_BACKEND}")
    set_tests_properties(SettingsPlasma PROPERTIES TIMEOUT 80)
    if(SETTINGS_BACKEND STREQUAL "qt")
        add_test(NAME SettingsQtX11
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/PlasmaTest.sh" "$<TARGET_FILE:settings-window>" qt-x11)
        set_tests_properties(SettingsQtX11 PROPERTIES TIMEOUT 80)
    endif()
endif()
