# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
param(
    [Parameter(Mandatory = $true)][string] $Link,
    [Parameter(Mandatory = $true)][string] $Destination
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$path = [IO.Path]::GetFullPath($Link)
$target = [IO.Path]::GetFullPath($Destination)
if (!(Test-Path -LiteralPath $target -PathType Container) -or (Test-Path -LiteralPath $path)) {
    throw 'A junction fixture requires an existing target and a fresh link path'
}

New-Item -ItemType Junction -Path $path -Value $target | Out-Null
$created = Get-Item -LiteralPath $path -Force
if ($created.LinkType -ne 'Junction' -or
    ($created.Attributes -band [IO.FileAttributes]::ReparsePoint) -eq 0) {
    throw 'The test did not create a directory junction'
}
