cmake_minimum_required(VERSION 3.21.1)
project(PipeViewButton LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)

function(add_button backend source)
    pipelang_add_model_bindings(settings-${backend}
        MODEL "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pipe"
        VIEW "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pview"
        VIEW_BACKEND "${backend}"
        NAMESPACE button_example
        OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${backend}-generated")
    add_executable(button-${backend} "${source}")
    target_link_libraries(button-${backend} PRIVATE settings-${backend})
endfunction()

add_button(html Html.cpp)
if(BUILD_TESTING)
    add_test(NAME ButtonForm COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:button-html>" -P "${CMAKE_CURRENT_SOURCE_DIR}/FormTest.cmake")
endif()

option(BUILD_NATIVE_BUTTON "Exercise generated drawing calls on a Cairo image surface" OFF)
option(BUILD_X11_BUTTON "Build a Linux x64 window with PipeLang Xlib interop" OFF)
if(BUILD_NATIVE_BUTTON OR BUILD_X11_BUTTON)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
    add_button(native Native.cpp)
    target_link_libraries(button-native PRIVATE PkgConfig::CAIRO)
    if(BUILD_TESTING)
        add_test(NAME NativeButton COMMAND button-native)
        set_tests_properties(NativeButton PROPERTIES TIMEOUT 10)
    endif()
endif()

if(BUILD_X11_BUTTON)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"
            OR NOT PipeLangModel_OBJECTC)
        message(FATAL_ERROR "The X11 example needs a Linux x64 NativeObject SDK")
    endif()
    pkg_check_modules(X11_SURFACE REQUIRED IMPORTED_TARGET cairo-xlib x11)

    set(window_object "${CMAKE_CURRENT_BINARY_DIR}/Window.o")
    add_custom_command(OUTPUT "${window_object}"
        COMMAND "${PipeLangModel_OBJECTC}" --source "${CMAKE_CURRENT_SOURCE_DIR}/Window.pipe"
            --entry PipeView.Example.WindowHost.Step --target linux-x64
            --c-interop-cxx "${CMAKE_CXX_COMPILER}" --c-interop-symbol button_window_step
            --c-interop-include "${CMAKE_CURRENT_SOURCE_DIR}" --profile release --output "${window_object}"
        DEPENDS Window.pipe Window.h "${PipeLangModel_OBJECTC}"
        VERBATIM COMMENT "Compile checked Xlib imports")
    add_executable(button-window Window.cpp "${window_object}")
    target_link_libraries(button-window PRIVATE settings-native PkgConfig::X11_SURFACE)

    if(BUILD_TESTING)
        find_program(XVFB_RUN xvfb-run REQUIRED)
        find_program(XDOTOOL xdotool REQUIRED)
        find_program(XWD xwd REQUIRED)
        add_test(NAME WindowInput COMMAND "${XVFB_RUN}" -a -s "-screen 0 800x600x24 -nolisten tcp"
            bash "${CMAKE_CURRENT_SOURCE_DIR}/WindowTest.sh" "$<TARGET_FILE:button-window>")
        set_tests_properties(WindowInput PROPERTIES TIMEOUT 25)
    endif()
endif()
