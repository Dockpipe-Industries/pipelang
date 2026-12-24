if ($fixtureSelection -ccontains 'all' -or $fixtureSelection -ccontains 'testing_library') {
    $script:executedFixtures += 'testing_library'
    $testingPackage = Join-Path $sdk 'lib/cmake/PipeLangModel'
    if (!(Test-Path -LiteralPath (Join-Path $testingPackage 'PipeLangModelConfig.cmake') -PathType Leaf)) {
        throw 'Selected installed SDK is missing its PipeLangModel package config'
    }
    foreach ($testingMode in @('normal', 'sanitizer')) {
        $testingSanitizers = 'OFF'
        if ($testingMode -eq 'sanitizer') {
            $testingSanitizers = 'ON'
        }
        $testingBuild = Join-Path $proof "testing-library/$testingMode"
        Invoke-Unit "testing-library-$testingMode-configure" $tools.cmake @(
            '-S', (Join-Path $script:SourceRoot 'tests/testing'), '-B', $testingBuild, '-G', 'Ninja',
            "-DCMAKE_PREFIX_PATH=$sdk", "-DPipeLangModel_DIR=$testingPackage",
            "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)", '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG', "-DPIPELANG_TESTING_SANITIZERS=$testingSanitizers")
        Invoke-Unit "testing-library-$testingMode-build" $tools.cmake @(
            '--build', $testingBuild, '--target', 'testing_contracts', 'testing_probe_contracts', '--parallel', '1')
        if ($testingMode -eq 'sanitizer') {
            foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
                Copy-Item -LiteralPath $library.FullName -Destination $testingBuild -Force
            }
            $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
            $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        }
        $testingTimeout = if ($testingMode -eq "sanitizer") { 5 } else { 2 }
        Invoke-Unit "testing-library-$testingMode-run" (Join-Path $testingBuild 'testing_contracts.exe') @() -Timeout $testingTimeout
        Invoke-Unit "testing-probe-library-$testingMode-run" (Join-Path $testingBuild 'testing_probe_contracts.exe') @() -Timeout $testingTimeout
    }
}
if ($fixtureSelection -ccontains 'all' -or $fixtureSelection -ccontains 'testing_async_library') {
    $script:executedFixtures += 'testing_async_library'
    $testingPackage = Join-Path $sdk 'lib/cmake/PipeLangModel'
    if (!(Test-Path -LiteralPath (Join-Path $testingPackage 'PipeLangModelConfig.cmake') -PathType Leaf)) {
        throw 'Selected installed SDK is missing its PipeLangModel package config'
    }
    foreach ($testingMode in @('normal', 'sanitizer')) {
        $testingSanitizers = 'OFF'
        if ($testingMode -eq 'sanitizer') {
            $testingSanitizers = 'ON'
        }
        $testingBuild = Join-Path $proof "testing-async-library/$testingMode"
        Invoke-Unit "testing-async-library-$testingMode-configure" $tools.cmake @(
            '-S', (Join-Path $script:SourceRoot 'tests/testing-async'), '-B', $testingBuild, '-G', 'Ninja',
            "-DCMAKE_PREFIX_PATH=$sdk", "-DPipeLangModel_DIR=$testingPackage",
            "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)", '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG', "-DPIPELANG_TESTING_SANITIZERS=$testingSanitizers")
        Invoke-Unit "testing-async-library-$testingMode-build" $tools.cmake @(
            '--build', $testingBuild, '--target', 'testing_async_contracts', '--parallel', '1')
        if ($testingMode -eq 'sanitizer') {
            foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
                Copy-Item -LiteralPath $library.FullName -Destination $testingBuild -Force
            }
            $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
            $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        }
        $testingTimeout = if ($testingMode -eq "sanitizer") { 6 } else { 4 }
        Invoke-Unit "testing-async-library-$testingMode-run" (Join-Path $testingBuild 'testing_async_contracts.exe') @() -Timeout $testingTimeout
    }
}
if ($fixtureSelection -ccontains 'all' -or $fixtureSelection -ccontains 'json_library') {
    $script:executedFixtures += 'json_library'
    foreach ($jsonMode in @('normal', 'sanitizer')) {
        $jsonSanitizers = 'OFF'
        if ($jsonMode -eq 'sanitizer') {
            $jsonSanitizers = 'ON'
        }

        $jsonBuild = Join-Path $proof "json-library/$jsonMode"
        Invoke-Unit "json-library-$jsonMode-configure" $tools.cmake @(
            '-S', (Join-Path $script:SourceRoot 'tests/json'), '-B', $jsonBuild, '-G', 'Ninja',
            "-DCMAKE_PREFIX_PATH=$sdk", "-DPipeLangModel_DIR=$sdk/lib/cmake/PipeLangModel",
            "-DPipeLangModel_CXX_RESOURCE_PROFILE=$script:CxxResourceProfile", "-DCMAKE_CXX_COMPILER=$($tools.cxx)",
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG',
            "-DPIPELANG_JSON_SANITIZERS=$jsonSanitizers")
        Invoke-Unit "json-library-$jsonMode-build" $tools.cmake @(
            '--build', $jsonBuild, '--parallel', '1', '--target',
            'json_registered_contracts')
        foreach ($library in Get-ChildItem -LiteralPath $tools.runtime -Filter '*.dll' -File) {
            Copy-Item -LiteralPath $library.FullName -Destination $jsonBuild -Force
        }
        $env:ASAN_OPTIONS = 'detect_leaks=0:halt_on_error=1'
        $env:UBSAN_OPTIONS = 'halt_on_error=1:print_stacktrace=1'
        $inventory = Get-Content -LiteralPath (Join-Path $jsonBuild 'json-contracts.txt')
        if (-not $inventory) {
            throw 'Missing registered JSON contracts'
        }
        foreach ($jsonTest in $inventory) {
            $jsonExecutable = Join-Path $jsonBuild "$jsonTest.exe"
            $jsonTimeout = 3
            if ($jsonMode -eq "sanitizer" -and $jsonTest -eq "json_maximum_input_contracts") {
                $jsonTimeout = 6
            }
            if ($jsonMode -eq 'sanitizer' -and $jsonTest -in @('json_native_contracts', 'json_string_index_contracts')) {
                # Measure each aggregate ceiling in a fresh sanitizer process.
                Invoke-Unit "json-library-$jsonTest-$jsonMode-run" $jsonExecutable @('operations') -Timeout $jsonTimeout
                Invoke-Unit "json-library-$jsonTest-aggregate-$jsonMode-run" $jsonExecutable @('aggregate') -Timeout $jsonTimeout
            } elseif ($jsonTest -eq 'json_document_writer_source_contracts') {
                $destination = Join-Path $jsonBuild 'json-document-writer-source-out.json'
                Invoke-Unit "json-library-$jsonTest-$jsonMode-run" $jsonExecutable @($destination) -Timeout $jsonTimeout
            } else {
                Invoke-Unit "json-library-$jsonTest-$jsonMode-run" $jsonExecutable @() -Timeout $jsonTimeout
            }
        }
        if ($jsonMode -eq 'normal') {
            $maximumInput = Join-Path $jsonBuild 'json_maximum_input_contracts.exe'
            Invoke-Unit 'json-library-large-array-run' $maximumInput @('--large') -Timeout 60
            Invoke-Unit 'json-profile-build' $tools.cmake @(
                '--build', $jsonBuild, '--parallel', '1', '--target', 'json_installed_profiles')
            Invoke-Unit 'json-profile-run' $tools.cmake @(
                "-DBUILD=$jsonBuild", '-P', (Join-Path $PSScriptRoot 'json-installed-profile.cmake')) -Timeout 600
        }
    }
}
if ($runtimeSelection -eq 'all') {
    foreach ($fixture in @('extended_collections', 'parallel_runtime', 'concurrent_runtime', 'synchronization_runtime', 'lazy_task_scope', 'synchronous_host_scope', 'initialization_budget_runtime', 'execution_segments_runtime', 'object_runtime', 'object_transaction', 'bounded_calls_runtime', 'async_finally_runtime')) {
        Compile-SelectedFixture $fixture (Join-Path $script:SourceRoot "tests/native-models/$fixture.cpp") (Join-Path $sdk 'include') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
    }
    Compile-SelectedFixture 'async_finally_storage_runtime' (Join-Path $script:SourceRoot 'tests/native-models/AsyncFinallyStorageTests.cpp') (Join-Path $sdk 'include') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
}
