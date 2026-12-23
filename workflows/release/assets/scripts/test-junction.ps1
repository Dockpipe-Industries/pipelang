# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
$ErrorActionPreference = 'Stop'
$target = (Resolve-Path -LiteralPath 'blocked').Path
$link = New-Item -ItemType Junction -Path 'redirected' -Target $target
if (($link.Attributes -band [IO.FileAttributes]::ReparsePoint) -eq 0) {
    throw 'Expected a reparse point for the installed file test'
}
