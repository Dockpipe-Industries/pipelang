
$classOracle = Join-Path $build 'model-compiler/pipelang-class-inheritance-compiler-tests.exe'
$classProof = Join-Path $proof 'class-inheritance'
Invoke-Unit 'class-inheritance-generate' $classOracle @($script:SourceRoot, $classProof)
Invoke-Unit 'compiler-intelligence' (Join-Path $build 'model-compiler/pipelang-compiler-intelligence-tests.exe') @() -Timeout 2
Invoke-Unit 'source-formatting' (Join-Path $build 'model-compiler/pipelang-source-formatting-tests.exe') @() -Timeout 2

$genericMember = Join-Path $proof 'generic-member'
Invoke-Unit 'generic-member-generate' (Join-Path $build 'model-compiler/pipelang-generic-member-compiler-tests.exe') @($script:SourceRoot, $genericMember)
Compile-SelectedFixture 'generic_member_calls' (Join-Path $script:SourceRoot 'tests/native-models/generic_member_calls_runtime.cpp') $genericMember $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
$staticMethodsSource = Join-Path $script:SourceRoot 'tests/native-models/static_methods_source.cpp'
Compile-SelectedFixture 'static_methods_objects' $staticMethodsSource (Join-Path $genericMember 'static-objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'static_methods_project' $staticMethodsSource (Join-Path $genericMember 'static-project') $sdk $tools @('-DPIPELANG_STATIC_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$staticMethodsCompiled = Join-Path $genericMember 'static-compiled'
$staticMethodsImplementation = @(Get-ChildItem -LiteralPath $staticMethodsCompiled -Filter 'Implementation_*.cpp' | Sort-Object Name | ForEach-Object { $_.FullName })
if ($staticMethodsImplementation.Count -eq 0) {
    throw 'Static methods compiled fixture has no implementation units'
}
Compile-SelectedFixture 'static_methods_compiled' $staticMethodsSource $staticMethodsCompiled $sdk $tools (@('-DPIPELANG_STATIC_PROJECT=1') + $staticMethodsImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$varInference = Join-Path $proof 'var-inference'
Invoke-Unit 'var-inference-generate' (Join-Path $build 'model-compiler/pipelang-var-inference-compiler-tests.exe') @($script:SourceRoot, $varInference)
$varInferenceSource = Join-Path $script:SourceRoot 'tests/native-models/var_inference_source.cpp'
Compile-SelectedFixture 'var_inference_objects' $varInferenceSource (Join-Path $varInference 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'var_inference_project' $varInferenceSource (Join-Path $varInference 'project') $sdk $tools @('-DPIPELANG_VAR_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$varInferenceCompiled = Join-Path $varInference 'compiled'
$varInferenceImplementation = @(Get-ChildItem -LiteralPath $varInferenceCompiled -Filter 'Implementation_*.cpp' | Sort-Object Name | ForEach-Object { $_.FullName })
if ($varInferenceImplementation.Count -eq 0) {
    throw 'Var inference compiled fixture has no implementation units'
}
Compile-SelectedFixture 'var_inference_compiled' $varInferenceSource $varInferenceCompiled $sdk $tools (@('-DPIPELANG_VAR_PROJECT=1') + $varInferenceImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$boundedCalls = Join-Path $proof 'bounded-calls'
Invoke-Unit 'bounded-calls-generate' (Join-Path $build 'model-compiler/pipelang-bounded-calls-compiler-tests.exe') @($script:SourceRoot, $boundedCalls)
$boundedSource = Join-Path $script:SourceRoot 'tests/native-models/bounded_calls_source.cpp'
Compile-SelectedFixture 'bounded_calls_objects' $boundedSource (Join-Path $boundedCalls 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'bounded_calls_project' $boundedSource (Join-Path $boundedCalls 'project') $sdk $tools @('-DPIPELANG_BOUNDED_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
# The fresh oracle output contains exactly the emitted implementation units.
$boundedCompiled = Join-Path $boundedCalls 'compiled'
$boundedImplementation = @(Get-ChildItem -LiteralPath $boundedCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($boundedImplementation.Count -eq 0) {
    throw 'Bounded calls compiled fixture has no implementation units'
}
Compile-SelectedFixture 'bounded_calls_compiled' $boundedSource $boundedCompiled $sdk $tools (@('-DPIPELANG_BOUNDED_PROJECT=1') + $boundedImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$memberBindings = Join-Path $proof 'member-bindings'
Invoke-Unit 'member-bindings-generate' (Join-Path $build 'model-compiler/pipelang-member-bindings-compiler-tests.exe') @($script:SourceRoot, $memberBindings)
$memberBindingsSource = Join-Path $script:SourceRoot 'tests/native-models/member_bindings_source.cpp'
Compile-SelectedFixture 'member_bindings_objects' $memberBindingsSource (Join-Path $memberBindings 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'member_bindings_project' $memberBindingsSource (Join-Path $memberBindings 'project') $sdk $tools @('-DPIPELANG_BINDING_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$memberBindingsCompiled = Join-Path $memberBindings 'compiled'
$memberBindingsImplementation = @(Get-ChildItem -LiteralPath $memberBindingsCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($memberBindingsImplementation.Count -eq 0) {
    throw 'Member bindings compiled fixture has no implementation units'
}
Compile-SelectedFixture 'member_bindings_compiled' $memberBindingsSource $memberBindingsCompiled $sdk $tools (@('-DPIPELANG_BINDING_PROJECT=1') + $memberBindingsImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$asyncFinally = Join-Path $proof 'async-finally'
Invoke-Unit 'async-finally-generate' (Join-Path $build 'model-compiler/pipelang-async-finally-compiler-tests.exe') @($script:SourceRoot, $asyncFinally)
$asyncFinallySource = Join-Path $script:SourceRoot 'tests/native-models/async_finally_source.cpp'
Compile-SelectedFixture 'async_finally_source' $asyncFinallySource (Join-Path $asyncFinally 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'async_finally_project' $asyncFinallySource (Join-Path $asyncFinally 'project') $sdk $tools @('-DPIPELANG_ASYNC_FINALLY_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$asyncFinallyCompiled = Join-Path $asyncFinally 'compiled'
$asyncFinallyImplementation = @(Get-ChildItem -LiteralPath $asyncFinallyCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($asyncFinallyImplementation.Count -eq 0) {
    throw 'Async finally compiled fixture has no implementation units'
}
Compile-SelectedFixture 'async_finally_compiled' $asyncFinallySource $asyncFinallyCompiled $sdk $tools (@('-DPIPELANG_ASYNC_FINALLY_PROJECT=1') + $asyncFinallyImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'async_finally_probe' (Join-Path $script:SourceRoot 'tests/native-models/async_finally_probe.cpp') (Join-Path $asyncFinally 'probe') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
foreach ($fixture in @('ClassInheritance', 'ClassModules')) {
    $actual = Join-Path $classProof "$fixture.actual.json"
    Invoke-Unit "$fixture-transport" $classOracle @('--transport', (Join-Path $sdk 'bin/pipelang-modelc.exe'),
        (Join-Path $classProof "$fixture.request.json"), $actual)
    Invoke-Unit "$fixture-verify" $classOracle @('--verify', (Join-Path $classProof "$fixture.expected.json"), $actual)
}
Compile-SelectedFixture 'class-inheritance' (Join-Path $script:SourceRoot 'tests/native-models/class_inheritance_runtime.cpp') $classProof $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 5
$executionSegments = Join-Path $proof 'execution-segments'
Invoke-Unit 'execution-segments-generate' (Join-Path $build 'model-compiler/pipelang-execution-segments-compiler-tests.exe') @($script:SourceRoot, $executionSegments)
$executionSegmentsSource = Join-Path $script:SourceRoot 'tests/native-models/execution_segments_source.cpp'
$executionSegmentsDiSource = Join-Path $script:SourceRoot 'tests/native-models/execution_segments_di.cpp'
Compile-SelectedFixture 'execution_segments_objects' $executionSegmentsSource (Join-Path $executionSegments 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'execution_segments_project' $executionSegmentsSource (Join-Path $executionSegments 'project') $sdk $tools @('-DPIPELANG_SEGMENTS_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$executionSegmentsCompiled = Join-Path $executionSegments 'compiled'
$executionSegmentsImplementation = @(Get-ChildItem -LiteralPath $executionSegmentsCompiled -Filter 'Implementation_*.cpp' | Sort-Object Name | ForEach-Object { $_.FullName })
if ($executionSegmentsImplementation.Count -eq 0) {
    throw 'Execution segments compiled fixture has no implementation units'
}
Compile-SelectedFixture 'execution_segments_compiled' $executionSegmentsSource $executionSegmentsCompiled $sdk $tools (@('-DPIPELANG_SEGMENTS_PROJECT=1') + $executionSegmentsImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'execution_segments_di_project' $executionSegmentsDiSource (Join-Path $executionSegments 'di_project') $sdk $tools @('-DPIPELANG_SEGMENTS_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$executionSegmentsDiCompiled = Join-Path $executionSegments 'di_compiled'
$executionSegmentsDiImplementation = @(Get-ChildItem -LiteralPath $executionSegmentsDiCompiled -Filter 'Implementation_*.cpp' | Sort-Object Name | ForEach-Object { $_.FullName })
if ($executionSegmentsDiImplementation.Count -eq 0) {
    throw 'Execution segments DI compiled fixture has no implementation units'
}
Compile-SelectedFixture 'execution_segments_di_compiled' $executionSegmentsDiSource $executionSegmentsDiCompiled $sdk $tools (@('-DPIPELANG_SEGMENTS_PROJECT=1') + $executionSegmentsDiImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$independentTokens = Join-Path $proof 'independent-tokens'
Invoke-Unit 'independent-tokens-generate' (Join-Path $build 'model-compiler/pipelang-independent-tokens-compiler-tests.exe') @($script:SourceRoot, $independentTokens)
$independentSource = Join-Path $script:SourceRoot 'tests/native-models/independent_tokens_source.cpp'
$independentDiSource = Join-Path $script:SourceRoot 'tests/native-models/independent_tokens_di.cpp'
Compile-SelectedFixture 'independent_tokens_source' $independentSource (Join-Path $independentTokens 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'independent_tokens_project' $independentSource (Join-Path $independentTokens 'project') $sdk $tools @('-DPIPELANG_TOKENS_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$independentCompiled = Join-Path $independentTokens 'compiled'
$independentImplementation = @(Get-ChildItem -LiteralPath $independentCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($independentImplementation.Count -eq 0) {
    throw 'Independent tokens compiled fixture has no implementation units'
}
Compile-SelectedFixture 'independent_tokens_compiled' $independentSource $independentCompiled $sdk $tools (@('-DPIPELANG_TOKENS_PROJECT=1') + $independentImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'independent_tokens_di_project' $independentDiSource (Join-Path $independentTokens 'di_project') $sdk $tools @('-DPIPELANG_TOKENS_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$independentDiCompiled = Join-Path $independentTokens 'di_compiled'
$independentDiImplementation = @(Get-ChildItem -LiteralPath $independentDiCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($independentDiImplementation.Count -eq 0) {
    throw 'Independent tokens DI compiled fixture has no implementation units'
}
Compile-SelectedFixture 'independent_tokens_di_compiled' $independentDiSource $independentDiCompiled $sdk $tools (@('-DPIPELANG_TOKENS_PROJECT=1') + $independentDiImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
$emptyInterfaces = Join-Path $proof 'empty-source-interfaces'
Invoke-Unit 'empty-source-interface-generate' (Join-Path $build 'model-compiler/pipelang-empty-source-interface-compiler-tests.exe') @($script:SourceRoot, $emptyInterfaces)
$emptySource = Join-Path $script:SourceRoot 'tests/native-models/empty-source-interfaces/empty_source_interface_source.cpp'
$emptyTypes = Join-Path $script:SourceRoot 'tests/native-models/empty-source-interfaces/empty_source_interface_types.cpp'
Compile-SelectedFixture 'empty_interfaces_objects' $emptySource (Join-Path $emptyInterfaces 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'empty_interfaces_project' $emptySource (Join-Path $emptyInterfaces 'project') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'empty_interfaces_project_types' $emptyTypes (Join-Path $emptyInterfaces 'project') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
$emptyCompiled = Join-Path $emptyInterfaces 'compiled'
$emptyImplementation = @(Get-ChildItem -LiteralPath $emptyCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($emptyImplementation.Count -eq 0) {
    throw 'Empty source interface compiled fixture has no implementation units'
}
Compile-SelectedFixture 'empty_interfaces_compiled' $emptySource $emptyCompiled $sdk $tools $emptyImplementation -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'empty_interfaces_compiled_types' $emptyTypes $emptyCompiled $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Invoke-Unit 'async-finally-scaling-compiler' (Join-Path $build 'model-compiler/pipelang-async-finally-scaling-compiler-tests.exe') @($script:SourceRoot, (Join-Path $proof 'async-finally-scaling'))
Invoke-Unit 'async-finally-storage' (Join-Path $build 'model-compiler/pipelang-async-finally-storage-tests.exe') @() -Timeout 2
$loopFlow = Join-Path $proof 'loop-flow'
Invoke-Unit 'loop-flow-generate' (Join-Path $build 'model-compiler/pipelang-loop-flow-compiler-tests.exe') @($script:SourceRoot, $loopFlow)
$loopFlowSource = Join-Path $script:SourceRoot 'tests/native-models/loop_flow_source.cpp'
Compile-SelectedFixture 'loop_flow_objects' $loopFlowSource (Join-Path $loopFlow 'objects') $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture 'loop_flow_project' $loopFlowSource (Join-Path $loopFlow 'project') $sdk $tools @('-DPIPELANG_LOOP_FLOW_PROJECT=1') -NormalTestTimeout 2 -SanitizerTestTimeout 3
$loopFlowCompiled = Join-Path $loopFlow 'compiled'
$loopFlowImplementation = @(Get-ChildItem -LiteralPath $loopFlowCompiled -Filter 'Implementation_*.cpp' -File |
    Sort-Object Name | ForEach-Object { $_.FullName })
if ($loopFlowImplementation.Count -eq 0) {
    throw 'Loop flow compiled fixture has no implementation units'
}
Compile-SelectedFixture 'loop_flow_compiled' $loopFlowSource $loopFlowCompiled $sdk $tools (@('-DPIPELANG_LOOP_FLOW_PROJECT=1') + $loopFlowImplementation) -NormalTestTimeout 2 -SanitizerTestTimeout 3
