Invoke-Unit 'cxx-resource-profile-contracts' $tools.cmake @(
    "-DSDK_PREFIX=$sdk", "-DSOURCE_ROOT=$script:SourceRoot",
    "-DOUTPUT_ROOT=$(Join-Path $proof 'compile-resource-profile-contracts')",
    "-DCXX_COMPILER=$($tools.cxx)", '-DGENERATOR=Ninja',
    '-P', (Join-Path $script:SourceRoot 'tests/compile-resource-profile/Contracts.cmake'))
$suitesText = [Environment]::GetEnvironmentVariable('PIPELANG_NATIVE_COMPAT_SUITES')
if (!$suitesText) {
    $suitesText = 'protocol fundamentals iteration async-composition failure-cleanup'
}
$suites = $suitesText.Split(' ', [StringSplitOptions]::RemoveEmptyEntries)
$allowed = @('protocol', 'fundamentals', 'iteration', 'async-composition', 'failure-cleanup', 'none')
$oracle = Join-Path $build 'sdk-tools/pipelang-model-compat-tests.exe'
foreach ($suite in $suites) {
    if ($allowed -notcontains $suite) {
        throw "Unknown native compatibility suite: $suite"
    }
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
    Compile-SelectedFixture $fixture[0] (Join-Path $script:SourceRoot "tests/native-models/$($fixture[1])") (Join-Path $proof $suite) $sdk $tools
    if ($suite -eq 'fundamentals') {
        $generated = Join-Path $proof 'fundamentals'
        Compile-SelectedFixture 'uint32' (Join-Path $script:SourceRoot 'tests/native-models/uint32.cpp') $generated $sdk $tools
        Compile-SelectedFixture 'uint32-integer-only' (Join-Path $script:SourceRoot 'tests/native-models/uint32_integer_only.cpp') $generated $sdk $tools
        $fast = Join-Path $proof 'uint32-integer-fast.exe'
        Invoke-CxxUnit 'uint32-integer-fast-build' $tools @('-std=c++20', '-pthread', '-Wall', '-Wextra', '-Werror',
            '-O2', '-static', '-ffast-math', "-I$sdk/include", "-I$generated",
            (Join-Path $script:SourceRoot 'tests/native-models/uint32_integer_only.cpp'), '-o', $fast)
        Invoke-Unit 'uint32-integer-fast-run' $fast @()
    }
    if ($suite -eq 'protocol') {
        Compile-SelectedFixture 'synchronous-host' (Join-Path $script:SourceRoot 'tests/native-models/synchronous_host.cpp') (Join-Path $proof $suite) $sdk $tools
        Compile-SelectedFixture 'initialization-budget' (Join-Path $script:SourceRoot 'tests/native-models/initialization_budget.cpp') (Join-Path $proof $suite) $sdk $tools
        Compile-SelectedFixture 'list-reads' (Join-Path $script:SourceRoot 'tests/native-models/list_reads.cpp') (Join-Path $proof $suite) $sdk $tools
    }
}
if ($suites -contains 'fundamentals') {
    Invoke-Unit 'numeric-guards' (Join-Path $build 'sdk-tools/pipelang-extended-tests.exe') @('--numeric-guard', $sdk,
        (Join-Path $proof 'fundamentals/NumericDefaults.hpp'))
}
