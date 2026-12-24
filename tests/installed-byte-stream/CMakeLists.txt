cmake_minimum_required(VERSION 3.21.1)
project(InstalledByteStreamConsumer LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED
    PATHS "${PIPELANG_STREAM_TEST_SDK}" NO_DEFAULT_PATH)
add_executable(installed-byte-stream Entry.cpp)
target_link_libraries(installed-byte-stream PRIVATE PipeLang::ByteStreams)
target_compile_options(installed-byte-stream PRIVATE -Wall -Wextra -Wpedantic -Werror)
if(WIN32)
    target_link_options(installed-byte-stream PRIVATE -static)
endif()
