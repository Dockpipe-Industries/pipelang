param([switch] $Inside)
. (Join-Path $PSScriptRoot '../../../build/assets/scripts/windows-common.ps1')

$context = Get-WindowsBuildContext
$proof = Get-ExternalProof (Get-RequiredEnvironment 'PIPELANG_EDITOR_PROOF')
$node = Get-RequiredEnvironment 'PIPELANG_EDITOR_NODE'
if (!$Inside) {
    New-ProofDirectory $proof
    $env:PIPELANG_EDITOR_PROOF = $proof
    Invoke-WindowsJob $PSCommandPath $proof $context.runner 180
    exit 0
}

Initialize-Units $proof $context.runner
$sdk = $context.sdk
$manifest = Join-Path $sdk 'share/pipelang-model/sdk-manifest.json'
Invoke-Unit '00-sdk' (Join-Path $sdk 'bin/pipelang-sdk-tool.exe') @(
    'verify', '--prefix', $sdk, '--manifest', $manifest, '--sha256', (Get-Sha256 $manifest)
) -Timeout 75
Invoke-Unit '01-node' $node @('--version') -Timeout 75

$source = Join-Path $script:SourceRoot 'tooling/vscode-extensions/pipelang-language-support'
$editor = Join-Path $proof 'editor'
[void] [IO.Directory]::CreateDirectory($editor)
foreach ($item in @('package.json', 'README.md', 'LICENSE', 'CHANGELOG.md', 'images', 'snippets',
                    'syntaxes', 'docs', 'language-configuration.json')) {
    Copy-Item -LiteralPath (Join-Path $source $item) -Destination $editor -Recurse
}
Invoke-Unit '01-typescript' $node @(
    (Join-Path $source 'node_modules/typescript/bin/tsc'),
    '--project', (Join-Path $source 'tsconfig.json'), '--outDir', $editor
) -Timeout 75

foreach ($suite in @('extension', 'extension-lifecycle', 'language-client', 'language-server')) {
    Invoke-Unit $suite $node @((Join-Path $editor "$suite.test.js")) -Timeout 75
}
$env:PIPELANG_MODELC = Join-Path $sdk 'bin/pipelang-modelc.exe'
$env:PIPELANG_EDITOR_SDK = $sdk
Invoke-Unit 'installed-sdk' $node @((Join-Path $editor 'language-server.real.test.js')) -Timeout 75
Get-Content -LiteralPath (Join-Path $proof 'units/installed-sdk.output')
