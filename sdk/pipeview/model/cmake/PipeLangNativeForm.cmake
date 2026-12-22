# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0

function(_pipelang_form_object output name entry symbol)
    set(source "${PipeLangModel_FORM_DIRECTORY}/${name}.pipe")
    set(headers "${PipeLangModel_FORM_DIRECTORY}/Window.h")
    if(name STREQUAL "Wayland")
        list(APPEND headers "${PipeLangModel_FORM_DIRECTORY}/Wayland.h")
    endif()
    set(interop_includes)
    foreach(directory IN LISTS PIPEVIEW_GIO_INCLUDE_DIRS PIPEVIEW_X11_INCLUDE_DIRS)
        list(APPEND interop_includes --c-interop-include "${directory}")
    endforeach()
    add_custom_command(OUTPUT "${output}"
        COMMAND "${PipeLangModel_OBJECTC}" --source "${source}"
            --entry "PipeView.NativeForms.${entry}" --target linux-x64
            --c-interop-cxx "${CMAKE_CXX_COMPILER}" --c-interop-symbol "${symbol}"
            --c-interop-include "${PipeLangModel_FORM_DIRECTORY}"
            --c-interop-include "${PipeLangModel_NATIVE_RUNTIME_INCLUDE_DIRECTORY}"
            ${interop_includes}
            --profile release --output "${output}"
        DEPENDS "${source}" ${headers}
            "${PipeLangModel_OBJECTC}" "${PipeLangModel_MANIFEST}"
        VERBATIM COMMENT "Compile PipeView ${name} interop")
endfunction()

# Preserve the original helper as the explicit Native selection.
function(pipelang_add_native_form target)
    pipelang_add_desktop_form("${target}" BACKEND native ${ARGN})
endfunction()

function(pipelang_add_desktop_form target)
    cmake_parse_arguments(PARSE_ARGV 1 form "" "MODEL;VIEW;CACHE;NAMESPACE;BACKEND" "")
    if(form_UNPARSED_ARGUMENTS OR NOT form_MODEL OR NOT form_VIEW OR NOT form_NAMESPACE
            OR NOT IS_ABSOLUTE "${form_CACHE}")
        message(FATAL_ERROR "Expected MODEL, VIEW, NAMESPACE and an absolute CACHE path")
    endif()
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$"
            OR CMAKE_CROSSCOMPILING OR NOT PipeLangModel_OBJECTC)
        message(FATAL_ERROR "PipeView native forms require the Linux x64 native SDK")
    endif()
    if(form_BACKEND STREQUAL "qt")
        find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets DBus)
    elseif(form_BACKEND STREQUAL "native")
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(PIPEVIEW_X11 REQUIRED IMPORTED_TARGET cairo-xlib x11)
        pkg_check_modules(PIPEVIEW_GIO REQUIRED IMPORTED_TARGET gio-2.0)
        option(PIPEVIEW_WAYLAND "Enable the SDL2 Wayland form transport when available" ON)
        if(PIPEVIEW_WAYLAND)
            pkg_check_modules(PIPEVIEW_SDL QUIET IMPORTED_TARGET sdl2>=2.26)
        endif()
    else()
        message(FATAL_ERROR "Select BACKEND native or qt")
    endif()

    set(work "${CMAKE_CURRENT_BINARY_DIR}/${target}-pipeview")
    set(project "${work}/project")
    set(generated "${work}/bindings")
    set(adapter "${generated}/ModelView.hpp")
    get_filename_component(model "${form_MODEL}" NAME)
    get_filename_component(view "${form_VIEW}" ABSOLUTE)
    configure_file("${form_MODEL}" "${project}/src/${model}" COPYONLY)
    configure_file(pipelang.json "${project}/pipelang.json" COPYONLY)
    configure_file(pipelang.lock.json "${project}/pipelang.lock.json" COPYONLY)

    # A warm build must still verify the lock and every cached declaration.
    add_custom_target("${target}-bindings"
        COMMAND "${PipeLangModel_SDK_PREFIX}/bin/pipelang" bindings
            --project-root "${project}" --entry "${model}" --offline --cache "${form_CACHE}"
            --sdk-prefix "${PipeLangModel_SDK_PREFIX}" --sdk-manifest "${PipeLangModel_MANIFEST}"
            --sdk-manifest-sha256 "${PipeLangModel_MANIFEST_SHA256}"
            --model-compiler "${PipeLangModel_MODELC}" --view-compiler "${PipeLangModel_VIEWC}"
            --view "${view}" --view-backend "${form_BACKEND}" --namespace "${form_NAMESPACE}"
            --output-directory "${generated}"
        BYPRODUCTS "${adapter}" "${generated}/Model.hpp"
        VERBATIM)

    if(form_BACKEND STREQUAL "qt")
        set(entry "${work}/QtMain.cpp")
        file(GENERATE OUTPUT "${entry}" CONTENT "#define PIPELANG_QT_ENTRY\n#include \"ModelView.hpp\"\n")
        add_executable("${target}" "${entry}" "${adapter}")
        set_target_properties("${target}" PROPERTIES AUTOMOC ON)
        add_dependencies("${target}" "${target}-bindings")
        target_compile_definitions("${target}" PRIVATE PIPELANG_QT_FORM_MAIN QT_NO_KEYWORDS)
        target_include_directories("${target}" PRIVATE "${generated}")
        target_link_libraries("${target}" PRIVATE PipeLang::ModelRuntime Qt6::Widgets Qt6::DBus)
        return()
    endif()

    _pipelang_form_object("${work}/Window.o" Window WindowHost.Run pipelang_form_run)
    _pipelang_form_object("${work}/Input.o" Input Input.Apply form_input)
    _pipelang_form_object("${work}/Draw.o" Draw Draw.Paint paint_form)
    set_source_files_properties("${adapter}" PROPERTIES LANGUAGE CXX HEADER_FILE_ONLY FALSE)
    add_executable("${target}" "${adapter}" "${work}/Window.o" "${work}/Input.o" "${work}/Draw.o")
    if(PIPEVIEW_WAYLAND AND PIPEVIEW_SDL_FOUND)
        _pipelang_form_object("${work}/Wayland.o" Wayland Wayland.Run pipelang_wayland_run)
        target_sources("${target}" PRIVATE "${work}/Wayland.o")
        target_compile_definitions("${target}" PRIVATE PIPELANG_FORM_WAYLAND)
        target_link_libraries("${target}" PRIVATE PkgConfig::PIPEVIEW_SDL)
    endif()
    add_dependencies("${target}" "${target}-bindings")
    target_compile_definitions("${target}" PRIVATE PIPELANG_NATIVE_FORM_MAIN)
    target_include_directories("${target}" PRIVATE "${generated}")
    target_link_libraries("${target}" PRIVATE PipeLang::ModelRuntime PkgConfig::PIPEVIEW_X11 PkgConfig::PIPEVIEW_GIO)
endfunction()
