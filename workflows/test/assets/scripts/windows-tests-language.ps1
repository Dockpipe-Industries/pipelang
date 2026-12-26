$controls = Join-Path $proof 'sanitizer-controls'
[void] [IO.Directory]::CreateDirectory($controls)
Invoke-CxxUnit 'heap-lifetime-build' $tools @(
    '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O0',
    (Join-Path $PSScriptRoot '../sanitizers/HeapLifetime.cpp'),
    '-o', (Join-Path $controls 'heap-lifetime.exe'))
$diagnosticFlags = @('-O0', "-fsanitize=$script:Sanitizers")
if ($script:Sanitizers -eq 'undefined') {
    # Object size instrumentation needs optimization to retain allocation sizes.
    $diagnosticFlags = @('-O1', '-fsanitize=undefined,object-size', '-fno-sanitize-recover=all')
}
Invoke-CxxUnit 'diagnostics-build' $tools ($diagnosticFlags + @(
    '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fno-omit-frame-pointer',
    (Join-Path $PSScriptRoot '../sanitizers/Controls.cpp'),
    '-o', (Join-Path $controls 'controls.exe')))
Invoke-Unit 'diagnostics-check' $tools.cmake @(
    "-DWORK=$controls", "-DRUNTIME=$($tools.runtime)", "-DSANITIZERS=$script:Sanitizers",
    '-P', (Join-Path $PSScriptRoot 'sanitizer-controls.cmake')) -Timeout 60
Get-Content -LiteralPath (Join-Path $controls 'coverage.txt')

Invoke-Unit 'cxx-resource-profile-contracts' $tools.cmake @(
    "-DSDK_PREFIX=$sdk", "-DSOURCE_ROOT=$script:SourceRoot",
    "-DOUTPUT_ROOT=$(Join-Path $proof 'compile-resource-profile-contracts')",
    "-DCXX_COMPILER=$($tools.cxx)", '-DGENERATOR=Ninja',
    '-P', (Join-Path $script:SourceRoot 'tests/compile-resource-profile/Contracts.cmake'))
$oracle = Join-Path $build 'sdk-tools/pipelang-model-compat-tests.exe'
foreach ($suite in $suites) {
    if ($suite -eq 'none') {
        continue
    }
    Invoke-Unit "$suite-generate" $oracle @('--suite', $suite, '--compiler', (Join-Path $sdk 'bin/pipelang-modelc.exe'),
        '--source-root', $script:SourceRoot, '--output', (Join-Path $proof $suite))
}
$fixtures = [ordered]@{
    protocol = @('semantics', 'semantics.cpp')
    fundamentals = @('fundamentals', 'fundamentals.cpp')
    iteration = @('iteration', 'iteration-tests.cpp')
    'async-composition' = @('async-composition', 'async-composition.cpp')
    'failure-cleanup' = @('failure-cleanup', 'failure-cleanup.cpp')
}
foreach ($suite in $suites) {
    if ($suite -eq 'none') {
        continue
    }
    $fixture = $fixtures[$suite]
    Compile-SelectedFixture $fixture[0] (Join-Path $script:SourceRoot "tests/native-models/$($fixture[1])") (Join-Path $proof $suite) $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
    if ($suite -eq 'fundamentals') {
        $generated = Join-Path $proof 'fundamentals'
        Compile-SelectedFixture 'uint32' (Join-Path $script:SourceRoot 'tests/native-models/uint32.cpp') $generated $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
        Compile-SelectedFixture 'uint32-integer-only' (Join-Path $script:SourceRoot 'tests/native-models/uint32_integer_only.cpp') $generated $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
        $fast = Join-Path $proof 'uint32-integer-fast.exe'
        Invoke-CxxUnit 'uint32-integer-fast-build' $tools @('-std=c++20', '-pthread', '-Wall', '-Wextra', '-Werror',
            '-O2', '-static', '-ffast-math', "-I$sdk/include", "-I$generated",
            (Join-Path $script:SourceRoot 'tests/native-models/uint32_integer_only.cpp'), '-o', $fast)
        Invoke-Unit 'uint32-integer-fast-run' $fast @() -Timeout 2
    }
    if ($suite -eq 'protocol') {
        Compile-SelectedFixture 'synchronous-host' (Join-Path $script:SourceRoot 'tests/native-models/synchronous_host.cpp') (Join-Path $proof $suite) $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
        Compile-SelectedFixture 'initialization-budget' (Join-Path $script:SourceRoot 'tests/native-models/initialization_budget.cpp') (Join-Path $proof $suite) $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
        Compile-SelectedFixture 'list-reads' (Join-Path $script:SourceRoot 'tests/native-models/list_reads.cpp') (Join-Path $proof $suite) $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
    }
}
if ($suites -contains 'fundamentals') {
    Invoke-Unit 'numeric-guards' (Join-Path $build 'sdk-tools/pipelang-extended-tests.exe') @('--numeric-guard', $sdk,
        (Join-Path $proof 'fundamentals/NumericDefaults.hpp'))
}
