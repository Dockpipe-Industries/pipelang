#!/usr/bin/env bash
# Emit native SDK bindings from trusted application entry points and web assets.
set -euo pipefail

output=$1
session=$2
header=$3
marker=$4
shift 4

[[ $session =~ ^[A-Za-z][A-Za-z0-9_]*$ ]]
[[ $header =~ ^[A-Za-z0-9_-]+$ ]]
[[ $marker =~ ^[A-Za-z0-9_@-]+$ ]]
declare -A seen
seen[${session,,}]=1
handlers=()
while [[ $1 != -- ]]; do
    [[ $1 =~ ^[A-Za-z][A-Za-z0-9_]*$ ]]
    key=${1,,}
    if [[ -n ${seen[$key]:-} ]]; then
        echo "Duplicate application handler: $1" >&2
        exit 1
    fi
    handlers+=("$1")
    seen[$key]=1
    shift
done
shift

{
    echo "extern \"C\" int app_$session(unsigned long, Document*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;"
    echo "static constexpr auto sessionEntry = app_$session;"
    for unit in "${handlers[@]}"; do
        echo "extern \"C\" int app_$unit(unsigned long, Document*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;"
    done
    echo 'static const std::map<std::string, Handler> handlers = {'
    for unit in "${handlers[@]}"; do
        echo "    {\"${unit,,}\", app_$unit},"
    done
    echo '};'
} > "$output/Handlers.inc"

{
    echo '#include <map>'
    echo "static constexpr auto requestHeader = \"$header\";"
    echo "static constexpr auto payloadMarker = \"$marker\";"
    echo 'static const std::map<int, const char*> pages = {'
    index=1
    for asset in "$@"; do
        if grep -Fq ')HTML"' "$asset"; then
            echo "Raw string terminator in $asset" >&2
            exit 1
        fi
        echo "    {$index, R\"HTML("
        cat "$asset"
        echo ')HTML"},'
        index=$((index + 1))
    done
    echo '};'
} > "$output/WebAssets.inc"
