$extended = Join-Path $proof 'extended'
Invoke-Unit 'extended-generate' (Join-Path $build 'sdk-tools/pipelang-extended-tests.exe') @($script:SourceRoot, $sdk, $extended)
foreach ($fixture in @('composition', 'interpolation', 'parallel_source', 'collections_source', 'mixed', 'concurrent_source',
    'synchronization_source', 'objects_source', 'objects_composition', 'interfaces_source', 'synchronous_host_objects', 'initialization_budget_objects', 'list_read_objects', 'uint32_objects', 'foundation', 'foundation_objects', 'byte_buffers', 'byte_buffer_objects', 'result_interface', 'result_propagation_worker', 'result_propagation', 'typed_host_errors', 'byte_buffer_iteration', 'context_owner_source')) {
    Compile-SelectedFixture $fixture (Join-Path $script:SourceRoot "tests/native-models/$fixture.cpp") $extended $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
}

Compile-SelectedFixture context_ownership (Join-Path $script:SourceRoot 'tests/native-models/ContextOwnershipTests.cpp') `
    $extended $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
Compile-SelectedFixture context_publication (Join-Path $script:SourceRoot 'tests/native-models/ContextPublicationTests.cpp') `
    $extended $sdk $tools -NormalTestTimeout 2 -SanitizerTestTimeout 3
