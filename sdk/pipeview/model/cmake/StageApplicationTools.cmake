# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Stage only the inputs ApplicationLink admits. The caller owns the fresh
# directory. No compiler path or developer SDK is recorded in the product.
function(application_tool_output variable)
    execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE value
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(value STREQUAL "")
        message(FATAL_ERROR "Native application tool returned no value for ${variable}")
    endif()
    set(${variable} "${value}" PARENT_SCOPE)
endfunction()

# The compiler compares canonical JSON bytes. Normalize Windows console
# line endings before hashing and staging the package client's description.
function(describe_package_client object_compiler policy output)
    file(READ "${policy}" capabilities)
    string(STRIP "${capabilities}" capabilities)
    execute_process(
        COMMAND "${object_compiler}" --describe-target ${ARGN} --target-capabilities "${capabilities}"
        OUTPUT_VARIABLE description
        COMMAND_ERROR_IS_FATAL ANY)
    string(REPLACE "\r\n" "\n" description "${description}")
    # Https.Fetch delegates to curl. Process.Run exposes only the process
    # requirement to the compiler, so check the transfer before linking.
    string(JSON target GET "${description}" id)
    string(JSON count LENGTH "${description}" runtime allowed_capabilities)
    set(network_allowed FALSE)
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE 0 ${last})
            string(JSON capability GET "${description}" runtime allowed_capabilities ${index})
            if(capability STREQUAL "network")
                set(network_allowed TRUE)
                break()
            endif()
        endforeach()
    endif()
    if(NOT network_allowed)
        message(FATAL_ERROR "target ${target} lacks capability network required by PackageTool.Https.Fetch via curl")
    endif()
    # Keep canonical LF bytes even when the Windows host writes text as CRLF.
    file(CONFIGURE OUTPUT "${output}" CONTENT "${description}" @ONLY NEWLINE_STYLE LF)
endfunction()

function(stage_application_tools sdk compiler link)
    if(EXISTS "${link}" OR NOT IS_ABSOLUTE "${compiler}")
        message(FATAL_ERROR "Select a new link SDK and an absolute native compiler")
    endif()
    set(runtime "${sdk}/share/pipelang-model/native-application/libpipelang_native_app_runtime.a")
    file(MAKE_DIRECTORY "${link}")
    set(platform "")
    set(description_options "")
    application_tool_output(machine "${compiler}" -dumpmachine)
    if(machine MATCHES "^(aarch64|arm64)-")
        set(architecture arm64)
        set(llvm_arch aarch64)
    elseif(machine MATCHES "^x86_64-")
        set(architecture x64)
        set(llvm_arch x86_64)
    else()
        message(FATAL_ERROR "Unsupported native compiler ${machine}")
    endif()

    if(CMAKE_HOST_WIN32 AND machine MATCHES "-(w64|pc)-windows-gnu|-w64-mingw32")
        set(target "windows-${architecture}")
        get_filename_component(bin "${compiler}" DIRECTORY)
        set(linker "${bin}/ld.lld.exe")
        set(tool "${sdk}/bin/pipelang-sdk-tool.exe")
        set(roots link)
        file(COPY "${runtime}" DESTINATION "${link}/link")
        foreach(input IN ITEMS crt2.o crtbegin.o crtend.o libc++.a libmingw32.a libunwind.a
                libmoldname.a libmingwex.a libmsvcrt.a libpthread.a libadvapi32.a libshell32.a
                libuser32.a libkernel32.a libws2_32.a libntdll.a libcrypt32.a libbcrypt.a
                libuserenv.a libsynchronization.a libbcryptprimitives.a)
            application_tool_output(source "${compiler}" "-print-file-name=${input}")
            if(NOT IS_ABSOLUTE "${source}" OR NOT EXISTS "${source}")
                message(FATAL_ERROR "Missing ${target} native link input ${input}")
            endif()
            file(COPY_FILE "${source}" "${link}/link/${input}")
        endforeach()
        application_tool_output(resource "${compiler}" -print-resource-dir)
        set(builtins "libclang_rt.builtins-${llvm_arch}.a")
        file(COPY_FILE "${resource}/lib/windows/${builtins}" "${link}/link/${builtins}")
    elseif(CMAKE_HOST_APPLE AND machine MATCHES "-apple-")
        set(target "macos-${architecture}")
        set(tool "${sdk}/bin/pipelang-sdk-tool")
        set(roots libpipelang_native_app_runtime.a)
        file(COPY "${runtime}" DESTINATION "${link}")
        application_tool_output(linker /usr/bin/xcrun --sdk macosx --find ld)
        application_tool_output(dsymutil /usr/bin/xcrun --sdk macosx --find dsymutil)
        application_tool_output(sysroot /usr/bin/xcrun --sdk macosx --show-sdk-path)
        application_tool_output(version /usr/bin/xcrun --sdk macosx --show-sdk-version)
        set(description_options --macos-sdk-version "${version}")
        set(platform --macos-sysroot "${sysroot}" --macos-sdk-version "${version}" --dsymutil "${dsymutil}")
    else()
        message(FATAL_ERROR "Native compiler does not match the selected application host: ${machine}")
    endif()
    set(manifest "${link}/link-sdk.json")
    execute_process(COMMAND "${tool}" manifest --prefix "${link}" --manifest "${manifest}"
        --roots ${roots} COMMAND_ERROR_IS_FATAL ANY)
    file(SHA256 "${manifest}" digest)
    set(application_target "${target}" PARENT_SCOPE)
    set(application_description_options --target "${target}" --link-sdk-sha256 "${digest}"
        ${description_options} PARENT_SCOPE)
    set(application_tools --target "${target}" --profile release --llvm-clang "${compiler}"
        --linker "${linker}" --link-sdk "${link}" --link-sdk-sha256 "${digest}" ${platform} PARENT_SCOPE)
endfunction()
