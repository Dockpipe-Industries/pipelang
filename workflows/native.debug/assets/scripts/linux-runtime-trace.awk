# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Parse glibc LD_DEBUG=libs. A lookup attempt does not prove which file
# initialized. Match the full path, even when the bundle contains spaces.
BEGIN {
    count = split(runtime, parts, "/")
    soname = parts[count]
}

/^[[:space:]]*[0-9]+:[[:space:]]+calling init: / {
    pid = $1
    sub(/^[[:space:]]*[0-9]+:[[:space:]]+calling init: /, "")
    count = split($0, parts, "/")
    if (parts[count] != soname)
        next
    if ($0 != runtime || transfers)
        mismatch = 1
    owner = pid
    initializations++
}

/^[[:space:]]*[0-9]+:[[:space:]]+transferring control: / {
    pid = $1
    sub(/^[[:space:]]*[0-9]+:[[:space:]]+transferring control: /, "")
    if ($0 != application || pid != owner)
        mismatch = 1
    transfers++
}

END {
    if (mismatch || initializations != 1 || transfers != 1) {
        print "Expected one loader initialization of " runtime " before entry into " application > "/dev/stderr"
        exit 1
    }
}
