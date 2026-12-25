param([Parameter(Mandatory = $true)][ValidateSet('Create', 'Restore')][string] $Operation)
. (Join-Path $PSScriptRoot 'windows-common.ps1')
Require-WindowsHost

$proof = Get-ExternalProof (Get-RequiredEnvironment 'PIPELANG_NATIVE_TOOLCHAIN_PROOF')
$archive = Get-AbsolutePath (Get-RequiredEnvironment 'PIPELANG_CI_SDK_ARCHIVE')
$tar = Join-Path $env:SystemRoot 'System32/tar.exe'

if ($Operation -eq 'Create') {
    # Bundle the installed SDK and executables, omitting runner-local paths
    # and containment receipts. Consumers reconstruct those on their own host.
    $members = @(
        'sdk',
        'build/containedexec/pipelang-contained.exe',
        'build/containedexec/pipelang-containment-probe.exe',
        'build/compiler-benchmark/pipelang-compiler-benchmark.exe',
        'build/legacy-compiler/pipelang-diagnostic-tests.exe',
        'build/legacy-compiler/pipelang-legacy-compiler-tests.exe',
        'build/legacy-compiler/pipelang-materialize-tests.exe',
        'build/legacy-compiler/pipelang-operation-tests.exe',
        'build/model-compiler/pipelang-async-finally-compiler-tests.exe',
        'build/model-compiler/pipelang-async-finally-scaling-compiler-tests.exe',
        'build/model-compiler/pipelang-async-finally-storage-tests.exe',
        'build/model-compiler/pipelang-bounded-calls-compiler-tests.exe',
        'build/model-compiler/pipelang-class-inheritance-compiler-tests.exe',
        'build/model-compiler/pipelang-compiler-intelligence-tests.exe',
        'build/model-compiler/pipelang-empty-source-interface-compiler-tests.exe',
        'build/model-compiler/pipelang-execution-segments-compiler-tests.exe',
        'build/model-compiler/pipelang-generic-member-compiler-tests.exe',
        'build/model-compiler/pipelang-independent-tokens-compiler-tests.exe',
        'build/model-compiler/pipelang-loop-flow-compiler-tests.exe',
        'build/model-compiler/pipelang-member-bindings-compiler-tests.exe',
        'build/model-compiler/pipelang-source-formatting-tests.exe',
        'build/model-compiler/pipelang-var-inference-compiler-tests.exe',
        'build/scalar-compiler/pipelang-scalar-tests.exe',
        'build/sdk-tools/pipelang-extended-tests.exe',
        'build/sdk-tools/pipelang-model-compat-tests.exe',
        'build/sdk-tools/pipelang-package-tests.exe',
        'build/sdk-tools/pipelang-sdk-tool-tests.exe'
    )
    Invoke-Native $tar (@('-czf', $archive, '-C', $proof) + $members)
    return
}

$runnerTemp = Get-AbsolutePath (Get-RequiredEnvironment 'RUNNER_TEMP')
$expectedArchive = Join-Path $runnerTemp 'native-sdk.tar.gz'
if (![string]::Equals($archive, $expectedArchive, [StringComparison]::OrdinalIgnoreCase) -or
    ((Get-Item -LiteralPath $archive).Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
    throw 'Native SDK restore requires the local job archive'
}

if ((Get-Sha256 $archive) -cne (Get-RequiredEnvironment 'PIPELANG_CI_SDK_SHA256')) {
    throw 'Native SDK archive checksum differs from the build output'
}
New-ProofDirectory $proof
Invoke-Native $tar @('-xzf', $archive, '-C', $proof)
$archiveBytes = (Get-Item -LiteralPath $archive).Length
$drive = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($proof))
"CI SDK local archive: $archiveBytes bytes, free with extracted proof: $($drive.AvailableFreeSpace) bytes"
Remove-Item -LiteralPath $archive
"CI disk after SDK archive cleanup: $($drive.AvailableFreeSpace) free bytes"
$tools = Get-WindowsTools "$proof-ci-tools"
Write-JsonFile (Join-Path $proof 'windows-tools.json') $tools
$runner = Join-Path $proof 'build/containedexec/pipelang-contained.exe'
$probe = Join-Path $proof 'build/containedexec/pipelang-containment-probe.exe'
Invoke-Native $probe @('--suite', $runner, (Join-Path $proof 'installed-containment'))
