function reject(message) {
    print "Disk check failed for " profile ": " message > "/dev/stderr"
    failed = 1
}

NR == FNR {
    if ($1 == profile) {
        limit["peak"] = $2
        limit["retained"] = $3
        matches++
    }
    next
}

{
    metric = $1
    if ($2 != profile || !(metric in limit) || $4 !~ /^[0-9]+$/ || $NF != "exit=0") {
        reject("invalid or unsuccessful measurement " $0)
        next
    }
    if (++seen[metric, $3] > 1)
        reject("duplicate " metric " for " $3)

    if ($4 + 0 > limit[metric] + 0) {
        reject($3 " " metric " observed=" $4 " limit=" limit[metric] " allocated bytes")
        print "Owning categories at breach: " $0 > "/dev/stderr"
    }
}

END {
    if (matches != 1 || limit["peak"] !~ /^[1-9][0-9]*$/ || limit["retained"] !~ /^[1-9][0-9]*$/)
        reject("expected exactly one positive pair of limits")
    phases = "clean"
    if (profile == "headless" || profile == "byte-stream")
        phases = "clean repeat repeat2 switch return"
    count = split(phases, required)
    for (i = 1; i <= count; i++) {
        phase = required[i]
        if (!seen["peak", phase] || !seen["retained", phase])
            reject("missing measurement for " phase)
    }
    if (failed)
        exit 1
    print "Disk check passed for " profile ", peak limit " limit["peak"] ", retained limit " limit["retained"]
}
