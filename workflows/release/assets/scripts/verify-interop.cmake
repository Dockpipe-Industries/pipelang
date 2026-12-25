# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set(source_directory "${CMAKE_CURRENT_LIST_DIR}/../interop")
set(fixture "${WORK}/interop")
file(COPY "${source_directory}/Packet.pipe" "${source_directory}/Packet.h"
    "${source_directory}/Consumer.c" DESTINATION "${fixture}")
file(SHA256 "${source_directory}/Packet.h" pin)
file(SHA256 "${fixture}/Packet.h" selected)
if(NOT selected STREQUAL pin)
    message(FATAL_ERROR "C header changed during staging")
endif()

set(common --entry Portable.Reader.Run --c-interop-symbol portable_read --c-interop-include "${fixture}")
set(source "${fixture}/Packet.pipe")
run("${CXX}" -x c -std=c11 -Wall -Wextra -Werror -c "${fixture}/Consumer.c" -o "${fixture}/caller${extension}")
if(CMAKE_HOST_WIN32)
    # Both the generated owner guard and the C caller use the MinGW pthread ABI.
    set(thread_library -lwinpthread)
endif()
foreach(profile IN ITEMS debug release)
    set(object "${fixture}/${profile}${extension}")
    run("${objectc}" ${common} --source "${source}" --target host --profile "${profile}"
        --c-interop-cxx "${CXX}" --output "${object}")
    run("${CXX}" ${flags} "${fixture}/caller${extension}" "${object}" ${thread_library} ${libraries}
        -o "${fixture}/${profile}${suffix}")
    run("${fixture}/${profile}${suffix}")
endforeach()

function(reject name input target compiler expected)
    set(output "${fixture}/${name}${extension}")
    execute_process(COMMAND "${objectc}" ${common} --source "${input}" --target "${target}"
        --profile release --c-interop-cxx "${compiler}" --output "${output}"
        RESULT_VARIABLE status ERROR_VARIABLE diagnostic TIMEOUT 40)
    if(status EQUAL 0 OR EXISTS "${output}" OR NOT diagnostic MATCHES "${expected}")
        message(FATAL_ERROR "Unexpected C interop acceptance or diagnostic for ${name}: ${diagnostic}")
    endif()
endfunction()

# Choose an incompatible target with the host's object suffix.
if(CMAKE_HOST_WIN32)
    if(ARCH STREQUAL "aarch64")
        set(wrong windows-x64)
    else()
        set(wrong windows-arm64)
    endif()
elseif(CMAKE_HOST_APPLE)
    set(wrong linux-arm64)
else()
    set(wrong macos-arm64)
endif()
reject(target "${source}" "${wrong}" "${CXX}" "native host target")
reject(compiler "${source}" host "${fixture}/missing${suffix}" "not a regular file")
file(READ "${source}" valid)
string(REPLACE "Packet(16, 8)" "Packet(24, 8)" layout "${valid}")
file(WRITE "${fixture}/layout.pipe" "${layout}")
reject(layout "${fixture}/layout.pipe" host "${CXX}" "C layout mismatch")
string(REPLACE "toInt(bytes.At(0))" "bytes" escaping "${valid}")
file(WRITE "${fixture}/escaping.pipe" "${escaping}")
reject(escaping "${fixture}/escaping.pipe" host "${CXX}" "C local requires its exact scalar type")
file(SHA256 "${fixture}/Packet.h" after)
if(NOT after STREQUAL pin)
    message(FATAL_ERROR "C header changed during qualification")
endif()
file(READ "${fixture}/Packet.h" header)
string(REPLACE "int seed(" "unsigned seed(" incompatible "${header}")
file(WRITE "${fixture}/Packet.h" "${incompatible}")
reject(signature "${source}" host "${CXX}" "C signature mismatch")

# The numeric lease fixture uses no Xlib calls. Match its C unsigned long
# field to the native data model, including LLP64 on both Windows runners.
set(lease_assets "${repo}/workflows/native.x11/assets")
file(COPY "${lease_assets}/TemporaryIdentifierLease.h" DESTINATION "${fixture}")
file(READ "${lease_assets}/BorrowedIdentifier.pipe" borrowed)
if(CMAKE_HOST_WIN32)
    string(REPLACE "Record(16, 8)" "Record(8, 4)" borrowed "${borrowed}")
    string(REPLACE "cint count = 8;" "cint count = 4;" borrowed "${borrowed}")
endif()
file(WRITE "${fixture}/BorrowedIdentifier.pipe" "${borrowed}")
foreach(profile IN ITEMS debug release)
    set(object "${fixture}/borrowed-${profile}${extension}")
    run("${objectc}" --source "${fixture}/BorrowedIdentifier.pipe" --entry NativeProof.X11.BorrowedIdentifier.Run
        --target host --profile "${profile}" --output "${object}" --c-interop-cxx "${CXX}"
        --c-interop-symbol borrowed_identifier --c-interop-borrow-identifier --c-interop-include "${fixture}")
    run("${CXX}" ${flags} "-I${fixture}" "${source_directory}/Borrowed.cpp" "${object}"
        ${thread_library} ${libraries} -o "${fixture}/borrowed-${profile}${suffix}")
    run("${fixture}/borrowed-${profile}${suffix}")
endforeach()

foreach(profile IN ITEMS debug release)
    set(object "${fixture}/operation-${profile}${extension}")
    run("${objectc}" --source "${lease_assets}/operation/CloseCount.pipe" --entry NativeProof.Operation.CloseCount.Run
        --target host --profile "${profile}" --output "${object}" --c-interop-cxx "${CXX}"
        --c-interop-symbol checked_close_count --c-interop-operation close_count
        --c-interop-include "${SDK}/include" --c-interop-include "${lease_assets}/operation")
    run("${CXX}" ${flags} "${source_directory}/Operation.cpp" "${object}"
        ${thread_library} ${libraries} -o "${fixture}/operation-${profile}${suffix}")
    run("${fixture}/operation-${profile}${suffix}")
endforeach()

if(CMAKE_HOST_WIN32)
    set(module_name libPipeLangProbe-1.dll)
    set(shared_flags -shared)
elseif(CMAKE_HOST_APPLE)
    set(module_name libPipeLangProbe.1.dylib)
    set(shared_flags -dynamiclib)
else()
    set(module_name libPipeLangProbe.so.1)
    set(shared_flags -shared -fPIC)
    set(loader_flags "-Wl,-rpath,$ORIGIN" -ldl)
endif()
set(module_args --source "${lease_assets}/operation/CloseCount.pipe" --entry NativeProof.Operation.CloseCount.Run
    --target host --c-interop-cxx "${CXX}" --c-interop-symbol checked_close_count --c-interop-operation close_count
    --c-interop-include "${SDK}/include" --c-interop-include "${lease_assets}/operation")
foreach(profile IN ITEMS debug release)
    set(directory "${fixture}/provider-${profile}")
    file(MAKE_DIRECTORY "${directory}")
    set(object "${directory}/module${extension}")
    set(driver "${directory}/consumer${suffix}")
    set(provider "${directory}/${module_name}")
    run("${objectc}" ${module_args} --profile "${profile}" --c-interop-module "${module_name}" --output "${object}")
    run("${CXX}" ${flags} "${source_directory}/Module.cpp" "${object}"
        ${thread_library} ${libraries} ${loader_flags} -o "${driver}")
    run("${driver}" absent)
    run("${CXX}" ${flags} ${shared_flags} -DINCOMPLETE_PROVIDER "${source_directory}/Provider.cpp" -o "${provider}")
    run("${driver}" incomplete)
    file(REMOVE "${provider}")
    run("${CXX}" ${flags} ${shared_flags} "${source_directory}/Provider.cpp" -o "${provider}")
    run("${driver}" complete)
endforeach()
foreach(invalid IN ITEMS "../${module_name}" libUnversioned.so libUnversioned.dll libUnversioned.dylib)
    set(rejected "${fixture}/rejected${extension}")
    execute_process(COMMAND "${objectc}" ${module_args} --profile release --c-interop-module "${invalid}"
        --output "${rejected}" RESULT_VARIABLE result ERROR_VARIABLE reason TIMEOUT 40)
    if(result EQUAL 0 OR EXISTS "${rejected}" OR NOT reason MATCHES "versioned shared library soname")
        message(FATAL_ERROR "Unexpected result for rejected module '${invalid}' -- ${reason}")
    endif()
endforeach()
