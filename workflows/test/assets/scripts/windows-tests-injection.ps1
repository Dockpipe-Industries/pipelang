foreach ($suite in @('di', 'lifecycle')) {
    if ($fixtureSelection -cnotcontains 'all' -and $fixtureSelection -cnotcontains $suite) {
        continue
    }
    $diSource = Join-Path $script:SourceRoot 'tests/native-di'
    $consumers = @('integration', 'concurrency', 'shadow')
    if ($suite -eq 'lifecycle') {
        $diSource = Join-Path $diSource 'lifecycle'
        $consumers = @('integration', 'async', 'hostile')
    }
    foreach ($profile in @('header', 'compiled', 'sanitizer')) {
        $output = Join-Path $proof "$suite-$profile"
        $mode = 'COMPILED'
        $instrument = 'OFF'
        $deadline = 2
        if ($profile -eq 'header') {
            $mode = 'HEADER_ONLY'
        } elseif ($profile -eq 'sanitizer') {
            $instrument = 'ON'
            $deadline = 4
        }
        Invoke-Unit "$suite-$profile-configure" $tools.cmake @(
            '-G', 'Ninja', '-S', $diSource, '-B', $output, '-DCMAKE_BUILD_TYPE=Release',
            "-DCMAKE_PREFIX_PATH=$sdk", "-DCMAKE_CXX_COMPILER=$($tools.cxx)",
            "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile",
            "-DDI_EXPECTED_SDK_MANIFEST_SHA256=$expected", "-DDI_MODEL_COMPILATION=$mode",
            "-DDI_ENABLE_SANITIZERS=$instrument")
        Invoke-Unit "$suite-$profile-build" $tools.cmake @('--build', $output, '--parallel', '1')
        if ($profile -eq 'sanitizer') {
            foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
                Copy-Item -LiteralPath $library.FullName -Destination $output -Force
            }
            $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
            $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        }
        foreach ($consumer in $consumers) {
            $program = Join-Path $output "pipelang-$suite-$consumer.exe"
            Invoke-Unit "$suite-$consumer-$profile-run" $program @() -Timeout $deadline
        }
    }
    $script:executedFixtures += $suite
}
