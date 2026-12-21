cmake_minimum_required(VERSION 3.21.1)
project(PipeViewSettings LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)
function(resolve_form backend)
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

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11_SURFACE REQUIRED IMPORTED_TARGET cairo-xlib x11)
resolve_form(native)
compile_entry(Window WindowHost.Run pipelang_form_run Window.h)
compile_entry(Draw Draw.Paint paint_form Window.h)
set(adapter "${CMAKE_CURRENT_BINARY_DIR}/native-generated/ModelView.hpp")
set_source_files_properties("${adapter}" PROPERTIES LANGUAGE CXX HEADER_FILE_ONLY FALSE)
add_executable(settings-window "${adapter}" Window.o Draw.o)
target_compile_definitions(settings-window PRIVATE PIPELANG_NATIVE_FORM_MAIN)
target_link_libraries(settings-window PRIVATE settings-native PkgConfig::X11_SURFACE)

if(BUILD_TESTING)
    find_program(XVFB_RUN xvfb-run REQUIRED)
    add_test(NAME SettingsInput COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
        bash "${CMAKE_CURRENT_SOURCE_DIR}/WindowTest.sh" "$<TARGET_FILE:settings-window>")
    set_tests_properties(SettingsInput PROPERTIES TIMEOUT 30)
endif()
