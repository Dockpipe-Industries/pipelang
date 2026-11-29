param([Parameter(Mandatory = $true)][ValidateSet('Create', 'Restore')][string] $Operation)
. (Join-Path $PSScriptRoot 'windows-common.ps1')
Require-WindowsHost

$proof = Get-ExternalProof (Get-RequiredEnvironment 'PIPELANG_NATIVE_TOOLCHAIN_PROOF')
$archive = Get-AbsolutePath (Get-RequiredEnvironment 'PIPELANG_CI_SDK_ARCHIVE')
$tar = (Get-Command tar.exe -CommandType Application -ErrorAction Stop).Source

if ($Operation -eq 'Create') {
    # Bundle the installed SDK and executables, omitting runner-local paths
    # and containment receipts. Consumers reconstruct those on their own host.
    $members = @(
        'sdk',
        'build/containedexec/pipelang-contained.exe',
        'build/containedexec/pipelang-containment-probe.exe',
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
        'build/sdk-tools/pipelang-sdk-tool-tests.exe'
    )
    Invoke-Native $tar (@('-czf', $archive, '-C', $proof) + $members)
    return
}

if ((Get-Sha256 $archive) -cne (Get-RequiredEnvironment 'PIPELANG_CI_SDK_SHA256')) {
    throw 'Native SDK archive checksum differs from the build output'
}
New-ProofDirectory $proof
Invoke-Native $tar @('-xzf', $archive, '-C', $proof)
$tools = Get-WindowsTools "$proof-ci-tools"
Write-JsonFile (Join-Path $proof 'windows-tools.json') $tools
$runner = Join-Path $proof 'build/containedexec/pipelang-contained.exe'
$probe = Join-Path $proof 'build/containedexec/pipelang-containment-probe.exe'
Invoke-Native $probe @('--suite', $runner, (Join-Path $proof 'installed-containment'))
