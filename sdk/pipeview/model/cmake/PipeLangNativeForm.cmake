# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0

function(_pipelang_form_object output name entry symbol)
    set(source "${PipeLangModel_FORM_DIRECTORY}/${name}.pipe")
    set(headers "${PipeLangModel_FORM_DIRECTORY}/Window.h")
    set(include_dirs ${PIPEVIEW_GIO_INCLUDE_DIRS} ${PIPEVIEW_X11_INCLUDE_DIRS})
    if(name STREQUAL "Wayland")
        list(APPEND include_dirs ${PIPEVIEW_SDL_INCLUDE_DIRS})
        list(APPEND headers "${PipeLangModel_FORM_DIRECTORY}/Wayland.h")
    endif()
    set(interop_includes)
    foreach(directory IN LISTS include_dirs)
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

# Stage only compiled bindings and their runtime headers. The Linux SDK
# remains responsible for offline lock verification and both language passes.
function(_pipelang_export_form target backend work generated)
    set(bundle "${work}/portable")
    set(include "${PipeLangModel_NATIVE_RUNTIME_INCLUDE_DIRECTORY}/pipelang")
    set(forms "${PipeLangModel_FORM_DIRECTORY}")
    set(sources)
    if(backend STREQUAL "native")
        foreach(name IN ITEMS Input Draw Wayland)
            if(name STREQUAL "Input")
                set(entry Input.Apply)
                set(symbol form_input)
            elseif(name STREQUAL "Draw")
                set(entry Draw.Paint)
                set(symbol paint_form)
            else()
                set(entry Wayland.Run)
                set(symbol pipelang_wayland_run)
            endif()
            set(source "${work}/${name}.cpp")
            add_custom_command(OUTPUT "${source}"
                COMMAND "${PipeLangModel_OBJECTC}" --source "${forms}/${name}.pipe"
                    --entry "PipeView.NativeForms.${entry}" --target linux-x64
                    --c-interop-emit-cxx --c-interop-symbol "${symbol}"
                    --profile release --output "${source}"
                DEPENDS "${forms}/${name}.pipe" "${PipeLangModel_OBJECTC}" "${PipeLangModel_MANIFEST}"
                VERBATIM)
            list(APPEND sources "${source}")
        endforeach()
        list(APPEND sources "${forms}/Window.h" "${forms}/Wayland.h")
        set(renderer [=[
find_package(SDL2 CONFIG QUIET)
if(TARGET SDL2::SDL2)
    target_link_libraries(form PRIVATE SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
    target_link_libraries(form PRIVATE SDL2::SDL2-static)
else()
    find_path(SDL_ROOT SDL.h PATH_SUFFIXES SDL2 REQUIRED)
    set(sdl_suffixes)
    if(WIN32)
        if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64")
            list(APPEND sdl_suffixes lib/arm64)
        elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
            list(APPEND sdl_suffixes lib/x64)
        else()
            list(APPEND sdl_suffixes lib/x86)
        endif()
    endif()
    find_library(SDL_LIBRARY SDL2 PATH_SUFFIXES ${sdl_suffixes} REQUIRED)
    target_include_directories(form PRIVATE "${SDL_ROOT}")
    target_link_libraries(form PRIVATE "${SDL_LIBRARY}")
endif()
find_path(CAIRO_ROOT cairo/cairo.h REQUIRED)
find_library(CAIRO_LIBRARY cairo REQUIRED)
target_sources(form PRIVATE Draw.cpp Input.cpp Wayland.cpp)
target_compile_definitions(form PRIVATE PIPELANG_NATIVE_FORM_MAIN PIPELANG_FORM_PORTABLE
    PIPELANG_C_INTEROP_ULONG_OWNER NOMINMAX)
target_include_directories(form PRIVATE "${CAIRO_ROOT}")
target_link_libraries(form PRIVATE "${CAIRO_LIBRARY}")
]=])
    else()
        set(renderer [=[
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
target_compile_definitions(form PRIVATE PIPELANG_QT_ENTRY PIPELANG_QT_FORM_MAIN QT_NO_KEYWORDS)
target_link_libraries(form PRIVATE Qt6::Widgets)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    set_target_properties(form PROPERTIES AUTOMOC ON)
    target_link_libraries(form PRIVATE Qt6::DBus)
endif()
]=])
    endif()
    set(project [=[
cmake_minimum_required(VERSION 3.21.1)
project(PipeViewForm LANGUAGES CXX)
add_executable(form Main.cpp ModelView.hpp)
target_compile_features(form PRIVATE cxx_std_20)
target_include_directories(form PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(form PRIVATE /utf-8 /Zc:__cplusplus /permissive-)
endif()
]=])
    file(GENERATE OUTPUT "${work}/CMakeLists.txt" CONTENT "${project}${renderer}")
    file(GENERATE OUTPUT "${work}/Main.cpp" CONTENT "#include \"ModelView.hpp\"\n")
    add_custom_target("${target}" ALL
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${bundle}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${generated}/Model.hpp" "${generated}/ModelView.hpp"
            "${work}/CMakeLists.txt" "${work}/Main.cpp" ${sources} "${bundle}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${include}/model" "${bundle}/pipelang/model"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${include}/pipeview" "${bundle}/pipelang/pipeview"
        DEPENDS ${sources}
        VERBATIM)
    add_dependencies("${target}" "${target}-bindings")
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
    option(PIPEVIEW_EXPORT_ONLY "Generate a standalone CMake source bundle for another desktop" OFF)
    if(NOT form_BACKEND MATCHES "^(native|qt)$")
        message(FATAL_ERROR "Select BACKEND native or qt")
    endif()
    _pipelang_check_model_tools(CLI MODELC VIEWC)
    if(form_BACKEND STREQUAL "native")
        _pipelang_check_model_tools(OBJECTC)
    endif()
    if(NOT PIPEVIEW_EXPORT_ONLY AND form_BACKEND STREQUAL "qt")
        find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets DBus)
    elseif(NOT PIPEVIEW_EXPORT_ONLY)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(PIPEVIEW_X11 REQUIRED IMPORTED_TARGET cairo-xlib x11)
        pkg_check_modules(PIPEVIEW_GIO REQUIRED IMPORTED_TARGET gio-2.0)
        option(PIPEVIEW_WAYLAND "Enable the SDL2 Wayland form transport when available" ON)
        if(PIPEVIEW_WAYLAND)
            pkg_check_modules(PIPEVIEW_SDL QUIET IMPORTED_TARGET sdl2>=2.26)
        endif()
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

    # A consumer may explicitly bind an immutable package lock to another
    # installed SDK. Reconfigure on addition or removal as well as edits.
    file(GLOB host_binding CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pipelang.host.json")
    if(host_binding)
        configure_file(pipelang.host.json "${project}/pipelang.host.json" COPYONLY)
    else()
        file(REMOVE "${project}/pipelang.host.json")
    endif()

    # A warm build must still verify the lock and every cached declaration.
    add_custom_target("${target}-bindings"
        COMMAND "${PipeLangModel_CLI}" bindings
            --project-root "${project}" --entry "${model}" --offline --cache "${form_CACHE}"
            --sdk-prefix "${PipeLangModel_SDK_PREFIX}" --sdk-manifest "${PipeLangModel_MANIFEST}"
            --sdk-manifest-sha256 "${PipeLangModel_MANIFEST_SHA256}"
            --model-compiler "${PipeLangModel_MODELC}" --view-compiler "${PipeLangModel_VIEWC}"
            --view "${view}" --view-backend "${form_BACKEND}" --namespace "${form_NAMESPACE}"
            --output-directory "${generated}"
        BYPRODUCTS "${adapter}" "${generated}/Model.hpp"
        VERBATIM)

    if(PIPEVIEW_EXPORT_ONLY)
        _pipelang_export_form("${target}" "${form_BACKEND}" "${work}" "${generated}")
        return()
    endif()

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
