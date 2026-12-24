# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)

# Only a checkout has an index. Ignored personal selections must remain usable.
if(EXISTS ".git")
    execute_process(COMMAND git ls-files --cached -- ":(glob)**/pipelang.local.json" ":(glob)**/.pipelang/**"
        OUTPUT_VARIABLE tracked COMMAND_ERROR_IS_FATAL ANY)
    if(NOT tracked STREQUAL "")
        message(FATAL_ERROR "Local package overrides and .pipelang state must stay untracked. Remove these paths from the index.\n${tracked}")
    endif()
endif()
