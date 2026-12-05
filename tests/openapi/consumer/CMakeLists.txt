# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)
project(OpenApiConsumer LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
option(OPENAPI_COMPILED "Emit the compiled project artifact receipt" OFF)
set(model_options "")
if(OPENAPI_COMPILED)
    list(APPEND model_options COMPILATION COMPILED)
endif()
pipelang_add_model(widget-model
    PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    ENTRY WidgetApi.pipe
    NAMESPACE widget_api
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/checked"
    ${model_options})

option(OPENAPI_WITH_PIPESERVE "Build the live PipeServe contract fixture" OFF)
if(OPENAPI_WITH_PIPESERVE)
    find_package(PipeServe 0.1.0 EXACT CONFIG REQUIRED)
    add_executable(widget-server WidgetServer.cpp)
    target_link_libraries(widget-server PRIVATE widget-model PipeServe::PipeServe)
    target_include_directories(widget-server PRIVATE "${OPENAPI_JSON_INCLUDE_DIRECTORY}")
endif()
