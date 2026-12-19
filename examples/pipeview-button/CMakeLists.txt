cmake_minimum_required(VERSION 3.21.1)
project(PipeViewButton LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
pipelang_add_model(settings
    MODEL "${CMAKE_CURRENT_SOURCE_DIR}/Settings.pipe"
    NAMESPACE button_example
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")

add_executable(button-html Html.cpp)
target_link_libraries(button-html PRIVATE settings)

option(BUILD_NATIVE_BUTTON "Build the GTK input and Cairo drawing example" OFF)
if(BUILD_NATIVE_BUTTON)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK REQUIRED IMPORTED_TARGET gtk+-3.0)
    add_executable(button-native Native.cpp)
    target_link_libraries(button-native PRIVATE settings PkgConfig::GTK)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME ButtonForm COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:button-html>" -P "${CMAKE_CURRENT_SOURCE_DIR}/FormTest.cmake")
endif()

if(BUILD_TESTING AND BUILD_NATIVE_BUTTON)
    find_program(XVFB_RUN xvfb-run REQUIRED)
    find_program(XDOTOOL xdotool REQUIRED)
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(NAME NativeActivation COMMAND "${XVFB_RUN}" -a
        "${DBUS_RUN_SESSION}" -- bash "${CMAKE_CURRENT_SOURCE_DIR}/NativeTest.sh"
        "$<TARGET_FILE:button-native>")
    set_tests_properties(NativeActivation PROPERTIES TIMEOUT 20 ENVIRONMENT "GDK_BACKEND=x11;GIO_USE_VFS=local;NO_AT_BRIDGE=1")
endif()
