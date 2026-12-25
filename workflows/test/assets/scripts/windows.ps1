param([switch] $Inside)
$testShard = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_TEST_SHARD')
if ($null -eq $testShard) {
    $testShard = 'all'
}
if ($testShard -cnotin @('all', 'language', 'extended', 'injection', 'projects', 'compiler', 'libraries-runtime')) {
    throw "Unknown native test shard: $testShard"
}
$runtimeLinkage = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_RUNTIME_LINKAGE')
if ($null -eq $runtimeLinkage) {
    $runtimeLinkage = 'header-only'
}
if ($runtimeLinkage -cnotin @("header-only", "linked")) {
    throw 'PIPELANG_NATIVE_RUNTIME_LINKAGE must be header-only or linked'
}
$suitesText = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_COMPAT_SUITES')
if (!$suitesText) {
    $suitesText = 'protocol fundamentals iteration async-composition failure-cleanup'
}
$suites = $suitesText.Split(' ', [StringSplitOptions]::RemoveEmptyEntries)
$allowed = @('protocol', 'fundamentals', 'iteration', 'async-composition', 'failure-cleanup', 'none')
foreach ($suite in $suites) {
    if ($allowed -notcontains $suite) {
        throw "Unknown native compatibility suite: $suite"
    }
}
$runtimeSelection = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_RUNTIME_SELECTION')
if (!$runtimeSelection) {
    $runtimeSelection = 'all'
}
if ($runtimeSelection -notin @('all', 'none')) {
    throw "Unknown native runtime selection: $runtimeSelection"
}
. (Join-Path $PSScriptRoot '../../../build/assets/scripts/windows-common.ps1')
$context = Get-WindowsBuildContext
$proof = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_COMPAT_PROOF')
if (!$proof) {
    $proof = Join-Path ([IO.Path]::GetTempPath()) ('pipelang-native-tests-' + [Guid]::NewGuid().ToString('N'))
}
$proof = Get-ExternalProof $proof
if (!$Inside) {
    New-ProofDirectory $proof
    $env:PIPELANG_NATIVE_TOOLCHAIN_PROOF = $context.proof
    $env:PIPELANG_NATIVE_COMPAT_PROOF = $proof
    Invoke-WindowsJob $PSCommandPath $proof $context.runner 10800
    if ($env:GITHUB_ACTIONS -eq "true") {
        Invoke-Native $context.tools.cmake @("-DPROOF=$proof", "-DSHARD=$testShard",
            "-P", (Join-Path $PSScriptRoot "verify-portable-fixtures.cmake"))
    }
    exit 0
}
Initialize-Units $proof $context.runner
Set-Content -LiteralPath (Join-Path $proof 'test-shard.txt') -Value $testShard -Encoding Ascii
$sdk = $context.sdk
$build = $context.build
$tools = $context.tools
$manifest = Join-Path $sdk 'share/pipelang-model/sdk-manifest.json'
$expected = Get-Sha256 $manifest
$tool = Join-Path $sdk 'bin/pipelang-sdk-tool.exe'
$selectionText = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_FIXTURE_SELECTION')
if ($null -eq $selectionText) {
    $selectionText = 'all'
}
$fixtureSelection = @($selectionText.Split([char[]]" `t`r`n", [StringSplitOptions]::RemoveEmptyEntries))
$knownFixtures = Get-Content -LiteralPath (Join-Path $PSScriptRoot "portable-fixtures.txt") |
    ForEach-Object { $_.Split(" ")[1] }
if ($fixtureSelection.Count -eq 0) {
    throw 'Native fixture selection must not be empty'
}
foreach ($selectedFixture in $fixtureSelection) {
    if ($selectedFixture -ceq 'all') {
        if ($fixtureSelection.Count -ne 1) {
            throw 'Native fixture selection all must be used alone'
        }
    } elseif ($knownFixtures -cnotcontains $selectedFixture) {
        throw "Unknown native fixture selection: $selectedFixture"
    }
}
$script:executedFixtures = @()
function Compile-SelectedFixture {
    param(
        $Name, $Source, $Generated, $Sdk, $Tools, [string[]] $ExtraArguments = @(),
        [int] $NormalTestTimeout = 900, [int] $SanitizerTestTimeout = 900
    )
    if ($fixtureSelection -cnotcontains 'all' -and $fixtureSelection -cnotcontains $Name) {
        return
    }
    $script:executedFixtures += $Name
    Compile-Fixture $Name $Source $Generated $Sdk $Tools $ExtraArguments `
        -NormalTestTimeout $NormalTestTimeout -SanitizerTestTimeout $SanitizerTestTimeout
}
Invoke-Unit 'sdk-verify-before' $tool @('verify', '--prefix', $sdk, '--manifest', $manifest, '--sha256', $expected)
Initialize-CxxResourceProfile $sdk $tools
$script:LinkedArchives = @{}
if ($runtimeLinkage -ceq 'linked') {
    foreach ($mode in @('normal', 'sanitizer')) {
        $outputRoot = Join-Path $proof "linked-runtime-$mode"
        Invoke-Unit "linked-runtime-$mode-prepare" $tools.cmake @(
            "-DSDK_PREFIX=$sdk", "-DOUTPUT_ROOT=$outputRoot", "-DCXX_COMPILER=$($tools.cxx)",
            "-DRESOURCE_PROFILE=$script:CxxResourceProfile", "-DRUNTIME_MODE=$mode",
            "-DHOST_ARCHITECTURE=$script:CompilerArchitecture",
            '-P', (Join-Path $PSScriptRoot '../linked-runtime/prepare.cmake'))
        $archive = Get-Content -LiteralPath (Join-Path $outputRoot 'archive-path.txt') -Encoding UTF8
        $archivePath = [IO.Path]::GetFullPath($archive)
        if (!$archivePath.StartsWith("$outputRoot\", [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Linked runtime archive escaped its fresh proof directory'
        }
        $script:LinkedArchives[$mode] = $archivePath
    }
}
$executedSuites = @()
$executedRuntimeSelection = 'none'
if ($testShard -cin @('all', 'language')) {
    . (Join-Path $PSScriptRoot 'windows-tests-language.ps1')
    $executedSuites = $suites
}
if ($testShard -cin @('all', 'extended')) {
    . (Join-Path $PSScriptRoot 'windows-tests-extended.ps1')
}
if ($testShard -cin @('all', 'injection')) {
    . (Join-Path $PSScriptRoot 'windows-tests-injection.ps1')
}
if ($testShard -cin @('all', 'projects')) {
    . (Join-Path $PSScriptRoot 'windows-tests-projects.ps1')
}
if ($testShard -cin @('all', 'compiler')) {
    . (Join-Path $PSScriptRoot 'windows-tests-compiler.ps1')
}
if ($testShard -cin @('all', 'libraries-runtime')) {
    . (Join-Path $PSScriptRoot 'windows-tests-libraries-runtime.ps1')
    $executedRuntimeSelection = $runtimeSelection
}
foreach ($selectedFixture in $fixtureSelection) {
    if ($selectedFixture -cne 'all' -and $script:executedFixtures -cnotcontains $selectedFixture) {
        throw "Selected fixture unavailable in selected suites: $selectedFixture"
    }
}
Invoke-Unit 'sdk-verify-after' $tool @('verify', '--prefix', $sdk, '--manifest', $manifest, '--sha256', $expected)
Write-JsonFile (Join-Path $proof 'workflow-acceptance.json') ([ordered]@{
    status = 'passed'; platform = $script:WindowsTarget; suites = $executedSuites; runtime_selection = $executedRuntimeSelection
    fixture_selection = $fixtureSelection
    sanitizer = $script:Sanitizers; leak_sanitizer = $false; sdk_manifest_sha256 = $expected
})
Set-Content -LiteralPath (Join-Path $proof 'executed-fixtures.txt') -Value $script:executedFixtures -Encoding Ascii
