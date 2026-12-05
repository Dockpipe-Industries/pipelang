$numericProof = Join-Path $proof 'native-numeric'
Invoke-Unit 'native-numeric-generate' (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @('--native-numeric-fixture', $sdk, $numericProof)
Compile-SelectedFixture 'native-numeric' (Join-Path $numericProof 'main.cpp') (Join-Path $numericProof 'generated') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
if ($fixtureSelection -contains 'all' -or $fixtureSelection -contains 'native-numeric') {
    $observationProject = Join-Path $numericProof 'observation'
    foreach ($observationMode in @('normal', 'sanitizer')) {
        $observationSanitizers = 'OFF'
        if ($observationMode -eq 'sanitizer') {
            $observationSanitizers = 'ON'
        }
        $observationBuild = Join-Path $observationProject $observationMode
        Invoke-Unit "ordinary-observation-$observationMode-configure" $tools.cmake @('-S', $observationProject,
            '-B', $observationBuild, '-G', 'Ninja', "-DCMAKE_PREFIX_PATH=$sdk",
            "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)", '-DCMAKE_BUILD_TYPE=Release',
            "-DOBSERVATION_SANITIZERS=$observationSanitizers")
        Invoke-Unit "ordinary-observation-$observationMode-build" $tools.cmake @('--build', $observationBuild, '--parallel', '1')
        if ($observationMode -eq 'sanitizer') {
            foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
                Copy-Item -LiteralPath $library.FullName -Destination $observationBuild -Force
            }
            $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
            $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        }
        $timeout = 2
        if ($observationMode -eq 'sanitizer') { $timeout = 3 }
        Invoke-Unit "ordinary-observation-$observationMode-run" (Join-Path $observationBuild 'ordinary_observation.exe') @() -Timeout $timeout
    }
}
$projectProof = Join-Path $proof 'project'
Invoke-Unit 'project-generate' (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @('--project-fixture', $sdk, $projectProof)
Compile-SelectedFixture 'project' (Join-Path $projectProof 'main.cpp') (Join-Path $projectProof 'generated') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
if ($fixtureSelection -contains 'all' -or $fixtureSelection -contains 'project') {
    $documentationProof = Join-Path $proof 'documentation'
    $documentationConsumer = Join-Path $proof 'documentation-consumer'
    Invoke-Unit 'documentation-generate' (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @(
        '--documentation-fixture', $sdk, $documentationProof)
    Invoke-Unit 'documentation-consumer-configure' $tools.cmake @('-S', (Join-Path $script:SourceRoot 'tests/documentation'),
        '-B', $documentationConsumer, '-G', 'Ninja', "-DCMAKE_PREFIX_PATH=$sdk",
        "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)", '-DCMAKE_BUILD_TYPE=Release')
    Invoke-Unit 'documentation-consumer-build' $tools.cmake @('--build', $documentationConsumer, '--parallel', '1')
    Invoke-Unit 'documentation-consumer-run' (Join-Path $documentationConsumer 'documentation_consumer.exe') @($documentationProof) -Timeout 3
}
if ($fixtureSelection -contains 'all' -or $fixtureSelection -contains 'compiled-project') {
    $script:executedFixtures += 'compiled-project'
    $compiledProject = Join-Path $proof 'compiled-project'
    Invoke-Unit 'compiled-project-contracts' (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @(
        '--compiled-project-contracts', $sdk, $compiledProject)
    foreach ($ownerMode in @('normal', 'sanitizer')) {
        $ownerFixture = Join-Path $proof "compiled-owner-$ownerMode"
        Invoke-Unit "compiled-owner-$ownerMode-prepare" (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @(
            '--compiled-owner-prepare', $sdk, $ownerFixture, $ownerMode)
        $ownerConsumer = Join-Path $ownerFixture 'consumer-build'
        foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
            Copy-Item -LiteralPath $library.FullName -Destination $ownerConsumer -Force
        }
        $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
        $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        $timeout = 2
        if ($ownerMode -eq 'sanitizer') { $timeout = 3 }
        Invoke-Unit "compiled-owner-$ownerMode-run" (Join-Path $ownerConsumer 'owner_consumer.exe') @() -Timeout $timeout
    }
    $compiledSanitizer = Join-Path $compiledProject 'sanitizer'
    Invoke-Unit 'compiled-project-sanitizer-configure' $tools.cmake @('-S', $compiledProject,
        '-B', $compiledSanitizer, '-G', 'Ninja', "-DCMAKE_PREFIX_PATH=$sdk", "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)",
        '-DCMAKE_BUILD_TYPE=Release', '-DPIPELANG_COMPILED_FIXTURE_SANITIZERS=ON')
    Invoke-Unit 'compiled-project-sanitizer-policy' (Join-Path $build 'sdk-tools/pipelang-sdk-tool-tests.exe') @(
        '--compiled-project-policy', $compiledSanitizer, 'sanitizer')
    Invoke-Unit 'compiled-project-sanitizer-build' $tools.cmake @('--build', $compiledSanitizer, '--parallel', '1')
    foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
        Copy-Item -LiteralPath $library.FullName -Destination $compiledSanitizer -Force
    }
    $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
    $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
    foreach ($executable in @('consumer', 'types_consumer', 'compiled_peer')) {
        Invoke-Unit "compiled-project-$executable-sanitizer-run" (Join-Path $compiledSanitizer "$executable.exe") @() -Timeout 3
    }
}
if ($fixtureSelection -ccontains 'all' -or $fixtureSelection -ccontains 'project') {
    Invoke-Unit 'openapi-installed-consumer' $tools.cmake @(
        "-DSOURCE=$((Get-Location).Path)", "-DPROOF=$(Join-Path $proof 'openapi')",
        "-DSDK=$sdk", "-DHOST_CXX=$($tools.cxx)", '-P', (Join-Path $PSScriptRoot 'openapi-smoke.cmake'))
}
