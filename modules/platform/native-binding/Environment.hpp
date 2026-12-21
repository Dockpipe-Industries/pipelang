// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Included by Platform.cpp. Scalar 1 requests generic path separators.
#include <cstdlib>

/// Read one named environment value into the bounded reply.
PIPELANG_DEFINE_DEPENDENCY_V1(environment_value)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (cancelled(*request, *reply) || !request->size || request->size > 128)
        return;
    char name[129]{};
    for (size_t index = 0; index < request->size; ++index) {
        const auto c = request->bytes[index];
        if (c != '_' && !(c >= 'A' && c <= 'Z') && !(index && c >= '0' && c <= '9'))
            return;
        name[index] = static_cast<char>(c);
    }
#ifdef _WIN32
    wchar_t variable[129]{};
    for (size_t index = 0; index < request->size; ++index)
        variable[index] = name[index];
    SetLastError(ERROR_SUCCESS);
    wchar_t value[4097]{};
    const auto size = GetEnvironmentVariableW(variable, value, 4097);
    if (!size && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
        return;
    }
    if (size >= 4097 || (!size && GetLastError() != ERROR_SUCCESS))
        return;
    if (request->scalar == 1) {
        for (auto& c : value)
            if (c == L'\\')
                c = L'/';
    }
    int length = 0;
    if (size) {
        if (!request->output_capacity)
            return;
        length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, size,
            reinterpret_cast<char*>(request->output), static_cast<int>(request->output_capacity), nullptr, nullptr);
        if (!length)
            return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 1, static_cast<size_t>(length)};
#else
    const auto* value = std::getenv(name);
    if (!value) {
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
        return;
    }
    const auto length = std::strlen(value);
    if (length > request->output_capacity)
        return;
    if (length)
        std::memcpy(request->output, value, length);
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 1, length};
#endif
}
