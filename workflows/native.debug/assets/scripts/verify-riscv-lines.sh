#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# These scalar fixtures link exactly one PipeLang function without relaxation.
set -euo pipefail
export LC_ALL=C
width=${1:?Supply 32 or 64}
profile=${2:?Supply debug or release}
source_file=${3:?Supply the frozen source}
object=${4:?Supply its relocatable object}
image=${5:?Supply its linked executable}
source_name=${source_file##*/}
scripts=$(cd "$(dirname "$0")" && pwd -P)

case "$width" in 32|64) ;; *) exit 2 ;; esac
case "$profile" in debug|release) ;; *) exit 2 ;; esac
case "$source_name" in
    Select.pipe)
        digest=657af36956438207a3724cbe9ba02b771d0782d2111652d39c26a0d053914562
        method=Select.Selection.Select
        lines='3 4 5 6 9'
        if [[ $profile == debug ]]; then
            lines="2 $lines"
        fi
        ;;
    TelemetryAlarm.pipe)
        digest=1b45c8471fa46d7045d09d319a6043cf70397af9347b2bbd3fafe4eb074659e8
        method=NativeProof.TelemetryAlarm.Alarm.Next
        lines='8 9 13 15 17'
        if [[ $profile == debug ]]; then
            lines='7 8 9 10 11 13 14 15 16 17'
        fi
        ;;
    *) exit 2 ;;
esac
if [[ $(sha256sum < "$source_file" | cut -d ' ' -f1) != "$digest" ]]; then
    echo "Review changed fixture $source_name" >&2
    exit 1
fi

scratch=$(mktemp -d)
trap 'rm -f "$scratch/object" "$scratch/image" "$scratch/resolved"; rmdir "$scratch"' EXIT
extract_rows() {
    local kind=$1 file=$2
    /usr/bin/readelf -hWs --debug-dump=decodedline "$file" |
        awk -v class="ELF$width" -v kind="$kind" -v source="$source_name" \
            -v method="$method" -v required="$lines" '
        function reject(message) {
            failed = 1
            print kind, method, message > "/dev/stderr"
            exit 1
        }
        function hex(value,    result, i) {
            sub(/^0x/, "", value)
            if (value !~ /^[0-9a-f]+$/)
                reject("bad address")
            for (i = 1; i <= length(value); ++i)
                result = result*16 + index("0123456789abcdef", substr(value, i, 1)) - 1
            return result
        }
        $1 == "Class:" && $2 == class { validClass = 1 }
        $1 == "Type:" && $2 == kind { validKind = 1 }
        $1 == "Machine:" && $2 == "RISC-V" { riscv = 1 }
        $4 == "FUNC" && $5 == "GLOBAL" && $7 != "UND" && $8 == method {
            ++functions
            base = hex($2)
            size = $3
        }
        $1 == source {
            offset = hex($3) - base
            if (!functions || ended || offset < previous || offset % 2 || offset > size)
                reject("line outside function or out of order")
            if ($2 == "-") {
                if (offset != size)
                    reject("wrong end of sequence")
                ended = 1
            } else if (offset == size || ($2 != 0 && !($2 in expected))) {
                reject("unexpected source row")
            }
            if ($NF == "x")
                statements[$2] = 1
            previous = offset
            print offset, $2, ($NF == "x"), $3
        }
        BEGIN {
            count = split(required, numbers)
            for (i = 1; i <= count; ++i)
                expected[numbers[i]] = 1
            previous = 0
        }
        END {
            if (failed)
                exit 1
            if (!validClass || !validKind || !riscv || functions != 1 || !size || !ended)
                reject("wrong ELF or missing function or line table")
            for (line in expected)
                if (!(line in statements))
                    reject("missing statement on line " line)
        }'
}

extract_rows REL "$object" > "$scratch/object"
extract_rows EXEC "$image" > "$scratch/image"
if ! cmp <(cut -d ' ' -f1-3 "$scratch/object") <(cut -d ' ' -f1-3 "$scratch/image"); then
    echo "Linked line table differs from $object for $method" >&2
    exit 1
fi
for file in "$object" "$image"; do
    /usr/bin/readelf --debug-dump=info "$file" |
        awk -v width="$width" -v profile="$profile" -v source="$source_name" \
            -v method="$method" -f "$scripts/riscv-debug-info.awk"
done

awk '$2 + 0 > 0 {print $4}' "$scratch/image" |
    /usr/bin/addr2line -f -e "$image" | paste - - > "$scratch/resolved"
paste <(awk '$2 + 0 > 0 {print $4, $2}' "$scratch/image") "$scratch/resolved" |
    awk -v source="$source_name" -v method="$method" -v profile="$profile" '
        NF != 4 || $4 != "./" source ":" $2 || ($3 != method && !(profile == "release" && $3 == "??")) {
            print "Unexpected mapping", $0 > "/dev/stderr"
            exit 1
        }
        # Keep the actual resolver output separate from the ELF function
        # whose verified range contains this address.
        { print $1, $3, $4, "ELF=" method }
        END { if (!NR) exit 1 }
    '
