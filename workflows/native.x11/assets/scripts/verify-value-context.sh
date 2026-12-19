#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../value-context" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
digest=$(sha256sum "$sdk/share/pipelang-model/sdk-manifest.json" | cut -d ' ' -f 1)
"$sdk/bin/pipelang-sdk-tool" model-bindings --sdk-prefix "$sdk" \
    --sdk-manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sdk-manifest-sha256 "$digest" \
    --model-compiler "$sdk/bin/pipelang-modelc" --project-root "$project" --source-root src \
    --entry Kernel.pipe --namespace value_context --output-directory "$work/model"
generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Kernel.pipe \
        --entry ValueContextProof.Kernel --cpp-owner "$1" --output "$2"
}
generate "$project/Context.json" "$work/Context.cpp"
"$compiler" --project-root "$project" --source-root src --project-entry Kernel.pipe \
    --entry ValueContextProof.NestedKernel --cpp-owner "$project/Nested.json" --output "$work/Nested.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror -pthread \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" -I"$work/model" \
        "$work/Context.cpp" "$work/Nested.cpp" "$project/TemporaryValueContextTest.cpp" -o "$work/context-$level"
    env -i "$work/context-$level"
done
if "$cxx" -std=c++20 -O0 -DTEMPORARY_LARGE_CONTEXT=1 -I"$sdk/include" -I"$project" -I"$work/model" \
    -c "$work/Context.cpp" -o "$work/oversized.o" > "$work/oversized.log" 2>&1; then
    printf 'Unexpected oversized native context frame acceptance\n' >&2
    exit 1
fi
grep -F 'value context exceeds 64 KiB frame ceiling' "$work/oversized.log"
test ! -e "$work/oversized.o"
if "$compiler" --project-root "$project" --source-root wide --project-entry Kernel.pipe \
    --resource-budget "$project/WideBudget.json" --entry ValueContextWide.Kernel \
    --cpp-owner "$project/Wide.json" --output "$work/wide.cpp" > "$work/wide.log" 2>&1; then
    printf 'Unexpected value context scalar/collection ceiling acceptance\n' >&2
    exit 1
fi
grep -F 'value context exceeds 4096 logical scalar/collection slots' "$work/wide.log"
test ! -e "$work/wide.cpp"
# Independently admit the last shape within the projection's slot bound. The
# separate C++ frame assertion still applies when a host compiles this shape.
mkdir "$work/boundary"
cp "$project/wide/"*.pipe "$work/boundary/"
sed -i 's/FixedArray<int,4096>/FixedArray<int,4095>/' "$work/boundary/Wide.pipe"
"$compiler" --project-root "$work" --source-root boundary --project-entry Kernel.pipe \
    --resource-budget "$project/WideBudget.json" --entry ValueContextWide.Kernel \
    --cpp-owner "$project/Wide.json" --output "$work/boundary.cpp"
test -s "$work/boundary.cpp"
mkdir "$work/stateful"
cp "$work/boundary/"*.pipe "$work/stateful/"
sed -i '/public model Class Kernel {/a\    public int counter;' "$work/stateful/Kernel.pipe"
if "$compiler" --project-root "$work" --source-root stateful --project-entry Kernel.pipe \
    --resource-budget "$project/WideBudget.json" --entry ValueContextWide.Kernel \
    --cpp-owner "$project/Wide.json" \
    --output "$work/stateful.cpp" > "$work/stateful.log" 2>&1; then
    printf 'Unexpected persistent receiver state bypass\n' >&2
    exit 1
fi
grep -F 'value context requires a fieldless model' "$work/stateful.log"
test ! -e "$work/stateful.cpp"
reject() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Context.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected value context acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject '.context.fields.total = "m_cells.clear()"' 'invalid C++ owner identifier'
reject '.context.fields.extra = "m_extra"' 'unknown value context field extra'
reject 'del(.context.fields.total)' 'missing value context field total'
reject '.context.fields.total = "m_error"' 'value context storage overlaps legacy error member'
reject '.context.fields.cells.count = "total"' 'missing value context field count'
reject '.context.fields.cells.count = "absent"' 'unknown value context path absent'
reject '.context.fields.cells.element.fields.weight = "identifier"' 'value context native fields overlap'
reject '.methods[1].publication = "accepted"' 'value context publication type must match its input context'
reject '.methods[1].output.source = "state"' 'value context output requires a scalar payload'
reject '.methods[1].arguments[0].role = "none"' 'unexpected'
reject '.methods[1].arguments[2].role = "port"' 'value context default role requires CancellationToken'
reject '.evaluationSteps = 0' 'positive size_t integer'
reject '.evaluationSteps = 1.5' 'positive size_t integer'
reject '(.methods[] | select(.name == "Effect")).reusePureModel = true' 'model reuse requires a pure operation'

# The calculation projection owns a fresh model across bounded private turns.
"$compiler" --project-root "$project" --source-root src --project-entry Kernel.pipe \
    --entry ValueContextProof.Calculation --cpp-owner "$project/Calculation.json" --output "$work/Calculation.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror -pthread \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" -I"$work/model" \
        "$work/Calculation.cpp" "$project/TemporaryCalculationTest.cpp" -o "$work/calculation-$level"
    env -i "$work/calculation-$level"
done
reject_calculation() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Calculation.json" > "$work/invalid-calculation.json"
    if "$compiler" --project-root "$project" --source-root src --project-entry Kernel.pipe \
        --entry ValueContextProof.Calculation --cpp-owner "$work/invalid-calculation.json" \
        --output "$work/invalid-calculation.cpp" > "$work/rejected-calculation.log" 2>&1; then
        printf 'Unexpected calculation context acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected-calculation.log"
    test ! -e "$work/invalid-calculation.cpp"
}
reject_calculation '.methods[0].maximumTurns = 0' 'maximumTurns must be a positive size_t integer'
reject_calculation '.methods[0].maximumTurns = 1.5' 'maximumTurns must be a positive size_t integer'
reject_calculation '.methods[0].maximumTurns = -1' 'maximumTurns must be a positive size_t integer'
reject_calculation '.methods[0].step = "Finish"' 'requires distinct operations'
reject_calculation '.methods[0].finish = "Step" | .methods[0].step = "Finish"' 'mutable Begin/Step and pure Finish'
reject_calculation '.methods[0].begin = "BadBegin"' 'Begin must return Result<void,Fault>'
reject_calculation '.methods[0].step = "BadStep"' 'Step must return Result<bool,Fault>'
reject_calculation '.methods[0].step = "OtherFaultStep"' 'fault types must agree'
reject_calculation '.methods[0].step = "ExtraArgumentStep"' 'Step/Finish require only a cancellation token'
reject_calculation '.methods[0].reusePureModel = true' 'calculation context cannot reuse a model'
reject_calculation '.methods[0].publication = "accepted"' 'publication type must match its input context'
reject_calculation 'del(.methods[0].arguments[1])' 'argument mapping is incomplete'
reject_calculation '.context.fields.total = "m_total.clear()"' 'invalid C++ owner identifier'
mkdir "$work/calculation-constructor"
cp "$project/src/"*.pipe "$work/calculation-constructor/"
sed -i '/public Result<void,Fault> Begin/i\    public Calculation(int seed) { turns = seed; }' \
    "$work/calculation-constructor/Calculation.pipe"
if "$compiler" --project-root "$work" --source-root calculation-constructor --project-entry Kernel.pipe \
    --entry ValueContextProof.Calculation --cpp-owner "$project/Calculation.json" \
    --output "$work/constructor.cpp" > "$work/constructor.log" 2>&1; then
    printf 'Unexpected calculation constructor bypass\n' >&2
    exit 1
fi
grep -F 'value context cannot bypass an authored constructor' "$work/constructor.log"
test ! -e "$work/constructor.cpp"
printf 'Checked no-port value context and contract refusals passed\n'
