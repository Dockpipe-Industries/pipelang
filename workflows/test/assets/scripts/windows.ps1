param([switch] $Inside)
$testShard = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_TEST_SHARD')
if ($null -eq $testShard) {
    $testShard = 'all'
}
if ($testShard -cnotin @('all', 'language', 'extended', 'projects', 'compiler', 'libraries-runtime')) {
    throw "Unknown native test shard: $testShard"
}
$runtimeLinkage = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_RUNTIME_LINKAGE')
if ($null -eq $runtimeLinkage) {
    $runtimeLinkage = 'header-only'
}
if ($runtimeLinkage -ceq 'linked') {
    throw 'Linked native workflow runtime is supported only on Linux'
}
if ($runtimeLinkage -cne 'header-only') {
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
$knownFixtures = 'semantics synchronous-host initialization-budget list-reads fundamentals uint32 uint32-integer-only iteration async-composition failure-cleanup composition interpolation parallel_source collections_source mixed concurrent_source synchronization_source objects_source objects_composition interfaces_source synchronous_host_objects initialization_budget_objects list_read_objects uint32_objects foundation foundation_objects byte_buffers byte_buffer_objects result_interface result_propagation_worker result_propagation typed_host_errors byte_buffer_iteration generic_member_calls static_methods_objects static_methods_project static_methods_compiled var_inference_objects var_inference_project var_inference_compiled bounded_calls_objects bounded_calls_project bounded_calls_compiled bounded_calls_runtime execution_segments_objects execution_segments_project execution_segments_compiled execution_segments_di_project execution_segments_di_compiled execution_segments_runtime member_bindings_objects member_bindings_project member_bindings_compiled async_finally_source async_finally_project async_finally_compiled async_finally_probe async_finally_runtime async_finally_storage_runtime loop_flow_objects loop_flow_project loop_flow_compiled testing_library independent_tokens_source independent_tokens_project independent_tokens_compiled independent_tokens_di_project independent_tokens_di_compiled empty_interfaces_objects empty_interfaces_project empty_interfaces_compiled empty_interfaces_project_types empty_interfaces_compiled_types testing_async_library json_library native-numeric project compiled-project class-inheritance extended_collections parallel_runtime concurrent_runtime synchronization_runtime lazy_task_scope synchronous_host_scope initialization_budget_runtime object_runtime object_transaction'.Split(' ')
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
$executedSuites = @()
$executedRuntimeSelection = 'none'
if ($testShard -cin @('all', 'language')) {
    . (Join-Path $PSScriptRoot 'windows-tests-language.ps1')
    $executedSuites = $suites
}
if ($testShard -cin @('all', 'extended')) {
    . (Join-Path $PSScriptRoot 'windows-tests-extended.ps1')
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
