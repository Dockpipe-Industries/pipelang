cmake_minimum_required(VERSION 3.21.1)
project(PipeViewSettings LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)

set(PIPEKIT_CACHE "" CACHE PATH "Cache containing the locked controls package")
if(NOT IS_ABSOLUTE "${PIPEKIT_CACHE}")
    message(FATAL_ERROR "Pass the absolute path to the restored PipeKit cache")
endif()

set(project_root "${CMAKE_CURRENT_BINARY_DIR}/project")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/native-generated")
set(adapter "${generated}/ModelView.hpp")
configure_file(Settings.pipe "${project_root}/src/Settings.pipe" COPYONLY)
configure_file(pipelang.json "${project_root}/pipelang.json" COPYONLY)
configure_file(pipelang.lock.json "${project_root}/pipelang.lock.json" COPYONLY)
# Reverify the locked package even on a warm incremental build.
add_custom_target(settings-bindings
    COMMAND "${PipeLangModel_SDK_PREFIX}/bin/pipelang" bindings
        --project-root "${project_root}" --entry Settings.pipe --offline --cache "${PIPEKIT_CACHE}"
        --sdk-prefix "${PipeLangModel_SDK_PREFIX}" --sdk-manifest "${PipeLangModel_MANIFEST}"
        --sdk-manifest-sha256 "${PipeLangModel_MANIFEST_SHA256}"
        --model-compiler "${PipeLangModel_MODELC}" --view-compiler "${PipeLangModel_VIEWC}"
        --view "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pview" --view-backend native
        --namespace button_example --output-directory "${generated}"
    BYPRODUCTS "${adapter}" "${generated}/Model.hpp"
    VERBATIM)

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
compile_entry(Window WindowHost.Run pipelang_form_run Window.h)
compile_entry(Draw Draw.Paint paint_form Window.h)
set_source_files_properties("${adapter}" PROPERTIES LANGUAGE CXX HEADER_FILE_ONLY FALSE)
add_executable(settings-window "${adapter}" Window.o Draw.o)
target_compile_definitions(settings-window PRIVATE PIPELANG_NATIVE_FORM_MAIN)
add_dependencies(settings-window settings-bindings)
target_include_directories(settings-window PRIVATE "${generated}")
target_link_libraries(settings-window PRIVATE PipeLang::ModelRuntime PkgConfig::X11_SURFACE)

if(BUILD_TESTING)
    find_program(XVFB_RUN xvfb-run REQUIRED)
    add_test(NAME SettingsInput COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
        bash "${CMAKE_CURRENT_SOURCE_DIR}/WindowTest.sh" "$<TARGET_FILE:settings-window>")
    set_tests_properties(SettingsInput PROPERTIES TIMEOUT 30)
endif()
