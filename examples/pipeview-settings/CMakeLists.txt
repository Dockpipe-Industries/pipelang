cmake_minimum_required(VERSION 3.21.1)
project(PipeViewSettings LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
include(CTest)

set(PIPEKIT_CACHE "" CACHE PATH "Cache containing the locked controls package")
pipelang_add_native_form(settings-window
    MODEL Settings.pipe VIEW Settings.pview
    NAMESPACE settings_app CACHE "${PIPEKIT_CACHE}")

if(BUILD_TESTING)
    find_program(XVFB_RUN xvfb-run REQUIRED)
    foreach(theme IN ITEMS auto system light dark fallback)
        set(captures "${CMAKE_CURRENT_BINARY_DIR}/${theme}")
        file(MAKE_DIRECTORY "${captures}")
        add_test(NAME SettingsInput-${theme}
            COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
                bash "${CMAKE_CURRENT_SOURCE_DIR}/WindowTest.sh" "$<TARGET_FILE:settings-window>" "${theme}")
        set_tests_properties(SettingsInput-${theme} PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${captures}")
    endforeach()
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/portal")
    add_test(NAME SettingsPortal
        COMMAND "${XVFB_RUN}" -a -s "-screen 0 900x760x24 -nolisten tcp"
            bash "${CMAKE_CURRENT_SOURCE_DIR}/PortalTest.sh" "$<TARGET_FILE:settings-window>")
    set_tests_properties(SettingsPortal PROPERTIES TIMEOUT 45 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/portal")
endif()
