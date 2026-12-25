# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# The entry archive belongs to each executable. Only the versioned runtime
# crosses the dynamic library boundary, never a program-specific data symbol.
add_library(pipelang_desktop_entry STATIC $<TARGET_OBJECTS:pipelang_native_app_entry>)
add_library(pipelang_desktop_runtime SHARED
    $<TARGET_OBJECTS:pipelang_native_app_runtime> $<TARGET_OBJECTS:pipelang_json_objects>)
target_link_libraries(pipelang_desktop_runtime PRIVATE Threads::Threads)
set_target_properties(pipelang_desktop_runtime PROPERTIES LINKER_LANGUAGE CXX)
set_target_properties(pipelang_native_app_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(exports "${CMAKE_CURRENT_LIST_DIR}/desktop-runtime.exports")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${exports}")
file(STRINGS "${exports}" symbols)
if(WIN32)
    set(definition "${CMAKE_CURRENT_BINARY_DIR}/desktop-runtime.def")
    list(JOIN symbols "\n" names)
    file(WRITE "${definition}" "EXPORTS\n${names}\n")
    target_sources(pipelang_desktop_runtime PRIVATE "${definition}")
    set_target_properties(pipelang_desktop_runtime PROPERTIES
        OUTPUT_NAME pipelang_native_app_runtime-19 PREFIX "" IMPORT_PREFIX "lib")
    target_link_options(pipelang_desktop_runtime PRIVATE -static "LINKER:--no-insert-timestamp")
    target_link_libraries(pipelang_desktop_runtime PRIVATE ws2_32 advapi32 bcrypt ntdll shell32 crypt32)
elseif(APPLE)
    set(definition "${CMAKE_CURRENT_BINARY_DIR}/desktop-runtime.symbols")
    list(TRANSFORM symbols PREPEND "_")
    list(JOIN symbols "\n" names)
    file(WRITE "${definition}" "${names}\n")
    set_target_properties(pipelang_desktop_runtime PROPERTIES
        OUTPUT_NAME pipelang_native_app_runtime SOVERSION 19 INSTALL_NAME_DIR "@rpath"
        BUILD_WITH_INSTALL_NAME_DIR ON LINK_DEPENDS "${definition}")
    target_link_options(pipelang_desktop_runtime PRIVATE -mmacosx-version-min=11.0
        "LINKER:-exported_symbols_list,${definition}")
endif()
