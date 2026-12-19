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
if(BUILD_NATIVE_BUTTON)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
    add_button(native Native.cpp)
    target_link_libraries(button-native PRIVATE PkgConfig::CAIRO)
    if(BUILD_TESTING)
        add_test(NAME NativeButton COMMAND button-native)
        set_tests_properties(NativeButton PROPERTIES TIMEOUT 10)
    endif()
endif()
