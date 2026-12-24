# Run only for fresh hosted Linux proofs. Charge measured work, never queue time.
function reject(reason) {
    print "Native timing proof rejected: " reason > "/dev/stderr"
    invalid = 1
    exit 1
}

BEGIN {
    FS = ","
    if (arch != "x86_64" && arch != "aarch64")
        reject("unknown architecture")

    arm = arch == "aarch64"
    if (shard == "toolchain-build")
        ceiling = arm ? 1680 : 1740
    else if (shard == "compiler-models") {
        ceiling = arm ? 1500 : 810
        minimum = 14
    } else if (shard == "compiler-async") {
        ceiling = arm ? 600 : 660
        minimum = 4
    } else if (shard == "compiler-flow") {
        ceiling = arm ? 1800 : 960
        minimum = 18
    } else if (shard == "libraries-core") {
        ceiling = arm ? 1200 : 840
        minimum = 15
    } else if (shard == "libraries-json") {
        ceiling = arm ? 1620 : 720
        minimum = 1
    } else
        reject("unknown shard")
}

NR == 1 {
    if ($0 != "platform,shard,unit,mode,outcome,elapsed_seconds")
        reject("invalid header")
    next
}

{
    if (NF != 6 || $1 != "Linux-" arch || $2 != shard || $5 != "completed" ||
        $6 !~ /^[0-9]+([.][0-9]+)?([eE][-+]?[0-9]+)?$/ || $6 + 0 > 900)
        reject("invalid receipt at row " NR)
    if (seen[$3]++)
        reject("duplicate " $3)
    total += $6
    if ($3 ~ /-sanitizer-run$/) {
        fixture = $3
        sub(/-sanitizer-run$/, "", fixture)
        executed[fixture] = 1
        executions++
    }
    if ($3 ~ /-sanitizer-build$/) {
        name = $3
        sub(/-sanitizer-build$/, "", name)
        paired[name] = 1
        count++
    }
}

END {
    if (invalid)
        exit 1
    if (shard == "toolchain-build") {
        if (!seen["build"] || !seen["build-model-compiler"] || !seen["sdk-tests"])
            reject("incomplete SDK proof")
    } else {
        if (!seen["sdk-verify-before"] || !seen["sdk-verify-after"])
            reject("missing SDK verification")
        if (count < minimum)
            reject("incomplete fixture inventory")
        if (executions < (shard == "libraries-json" ? 12 : minimum))
            reject("missing sanitizer executions")
        if (shard == "libraries-json" && !seen["json-library-large-array-run"])
            reject("missing JSON boundary case")
        if (shard == "compiler-async" && (!seen["async-finally-storage"] || !seen["async-finally-scaling-compiler"]))
            reject("missing async storage or scaling check")
        for (name in executed) {
            if (!seen[name "-run"] && !seen[name "-normal-run"])
                reject("missing normal execution for " name)
        }
        for (name in paired) {
            if (!seen[name "-build"] && !seen[name "-normal-build"])
                reject("missing normal build for " name)
            if (shard ~ /^compiler-/ && (!seen[name "-run"] || !seen[name "-sanitizer-run"]))
                reject("missing fixture execution for " name)
        }
    }
    printf "%s %s measured %.2fs, ceiling %ds\n", arch, shard, total, ceiling
    if (total <= 0 || total > ceiling)
        reject("elapsed time outside budget")
}
