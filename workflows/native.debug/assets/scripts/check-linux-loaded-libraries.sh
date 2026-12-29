#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compare a glibc trace to a trusted per-image list of absolute library
# paths and digests, plus the runtime from the pinned SDK.
set -euo pipefail
export LC_ALL=C
system=${1:?Supply the system library checksum file}
runtime=${2:?Supply the installed SDK runtime}
application=${3:?Supply the absolute relocated application path}
trace=${4:?Supply the LD_DEBUG=libs trace}
proof=${5:?Supply a fresh output directory}
scripts=$(cd "$(dirname "$0")" && pwd -P)
mkdir "$proof"
loaded="$(dirname "$application")/libpipelang_native_app_runtime.so.19"
test -f "$loaded"
test ! -L "$loaded"
cmp "$runtime" "$loaded"
awk -v runtime="$loaded" -v application="$application" \
    -f "$scripts/linux-runtime-trace.awk" "$trace"

# Reject duplicate initializations, missing libraries and foreign paths.
# Keep the full path after the trace prefix, including embedded spaces.
awk '
    /^[[:space:]]*[0-9]+:[[:space:]]+calling init: / {
        if (owner && owner != $1) {
            print "Loader initialization spans processes" > "/dev/stderr"
            exit 1
        }
        owner = $1
        sub(/^[[:space:]]*[0-9]+:[[:space:]]+calling init: /, "")
        print
    }
' "$trace" | sort > "$proof/actual"
awk '
    length($1) != 64 || $1 !~ /^[0-9a-f]+$/ || substr($0, 65, 3) != "  /" { exit 1 }
    { print substr($0, 67) }
    END { if (!NR) exit 1 }
' "$system" > "$proof/system"
printf '%s\n' "$loaded" | sort - "$proof/system" > "$proof/expected"
uniq -d "$proof/expected" > "$proof/duplicates"
test ! -s "$proof/duplicates"
cmp "$proof/actual" "$proof/expected"
if [[ $# == 6 ]]; then
    guest=${6:?Supply the guest runtime root}
    (cd "$guest" && sed "s|  /|  ./|" "$system" | sha256sum --check --strict) > "$proof/system.log"
else
    sha256sum --check --strict "$system" > "$proof/system.log"
fi
sha256sum "$loaded" "$application" > "$proof/bundle.sha256"
