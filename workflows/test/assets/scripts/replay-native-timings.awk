# Partition an existing full Linux report to estimate the new critical path.
# Include the common SDK and toolchain checks on both sides.
BEGIN { FS = OFS = "," }

FNR == 1 { print; next }

$2 == "compiler" {
    owner = "compiler-models"
    if ($3 ~ /^(execution[_-]segments|independent[_-]tokens|empty[_-]|loop[_-]flow)/)
        owner = "compiler-flow"
    if ($3 ~ /^async[_-]finally/)
        owner = "compiler-async"
}

$2 == "libraries-runtime" {
    owner = ($3 ~ /^json-library-/) ? "libraries-json" : "libraries-core"
}

{
    if ($3 ~ /^(sdk-verify-|cxx-resource-profile-)/ || owner == shard) {
        $2 = shard
        print
    }
}
