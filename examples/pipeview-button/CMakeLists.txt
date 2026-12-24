cmake_minimum_required(VERSION 3.21.1)
project(PipeViewButton LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)

option(BUILD_HTML_BUTTON "Build the standalone HTML consumer" ON)
option(BUILD_NATIVE_BUTTON "Run the independent C++ image oracle" OFF)
option(BUILD_X11_BUTTON "Build the PipeLang X11 window on Linux x64" OFF)

function(resolve_button backend)
    pipelang_add_model_bindings(settings-${backend}
        MODEL "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pipe"
        VIEW "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pview"
        VIEW_BACKEND "${backend}"
        NAMESPACE button_example
        OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${backend}-generated")
endfunction()

function(compile_entry name entry symbol)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.o"
        COMMAND "${PipeLangModel_OBJECTC}" --source "${CMAKE_CURRENT_SOURCE_DIR}/${name}.pipe"
            --entry "PipeView.Example.${entry}" --target linux-x64
            --c-interop-cxx "${CMAKE_CXX_COMPILER}" --c-interop-symbol "${symbol}"
            --c-interop-include "${CMAKE_CURRENT_SOURCE_DIR}"
            --c-interop-include "${PipeLangModel_SDK_PREFIX}/include"
            --profile release --output "${CMAKE_CURRENT_BINARY_DIR}/${name}.o"
        DEPENDS "${name}.pipe" ${ARGN} "${PipeLangModel_OBJECTC}" "${PipeLangModel_MANIFEST}"
        VERBATIM COMMENT "Compile checked interop for ${name}.pipe")
endfunction()

if(BUILD_HTML_BUTTON OR BUILD_X11_BUTTON)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"
            OR NOT PipeLangModel_OBJECTC)
        message(FATAL_ERROR "The PipeLang host needs a Linux x64 NativeObject SDK")
    endif()
endif()

if(BUILD_HTML_BUTTON)
    resolve_button(html)
    compile_entry(Html HtmlHost.Run pipelang_button_run Html.h)
    set(adapter "${CMAKE_CURRENT_BINARY_DIR}/html-generated/ModelView.hpp")
    set_source_files_properties("${adapter}" PROPERTIES LANGUAGE CXX HEADER_FILE_ONLY FALSE)
    add_executable(button-html "${adapter}" Html.o)
    target_compile_definitions(button-html PRIVATE PIPELANG_HTML_BUTTON_MAIN)
    target_link_libraries(button-html PRIVATE settings-html)
    if(BUILD_TESTING)
        add_test(NAME ButtonForm COMMAND "${CMAKE_COMMAND}"
            "-DPROGRAM=$<TARGET_FILE:button-html>" -P "${CMAKE_CURRENT_SOURCE_DIR}/FormTest.cmake")
    endif()
endif()

if(BUILD_NATIVE_BUTTON OR BUILD_X11_BUTTON)
    find_package(PkgConfig REQUIRED)
    resolve_button(native)
endif()

if(BUILD_NATIVE_BUTTON)
    pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
    add_executable(button-native Native.cpp)
    target_link_libraries(button-native PRIVATE settings-native PkgConfig::CAIRO)
    if(BUILD_TESTING)
        add_test(NAME NativeButton COMMAND button-native)
        set_tests_properties(NativeButton PROPERTIES TIMEOUT 10)
    endif()
endif()

if(BUILD_X11_BUTTON)
    pkg_check_modules(X11_SURFACE REQUIRED IMPORTED_TARGET cairo-xlib x11)
    compile_entry(Window WindowHost.Run pipelang_button_run Window.h)
    compile_entry(Draw Draw.Paint paint_button)

    set(adapter "${CMAKE_CURRENT_BINARY_DIR}/native-generated/ModelView.hpp")
    set_source_files_properties("${adapter}" PROPERTIES LANGUAGE CXX HEADER_FILE_ONLY FALSE)
    add_executable(button-window "${adapter}" Window.o Draw.o)
    target_compile_definitions(button-window PRIVATE PIPELANG_NATIVE_BUTTON_MAIN)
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
