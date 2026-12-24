#!/usr/bin/env bash
set -euo pipefail

register=${1:?select the portability register}
# Keep the original acceptance set stable even as follow-up stories are added.
required=(
    51 52 54 61 82 84 85 86 96 97 134 156 157 166 172 187 201 202 297 299
    332 336 338 339 340 341 342 343 344 350 354 355 356 357 358 359 360
    361 362 363 364 365 366 367 368 369 370 371 372 373 374 375 376
)
awk -F ' *[|] *' -v required="${required[*]}" '
    /^\| Story / {
        if ($0 != "| Story | Operation or test | Linux x64 | Linux ARM64 | macOS x64 | macOS ARM64 | Windows x64 | Windows ARM64 |")
            exit 1
        headers++
    }
    /^\| \[#/ {
        if (NF != 10 || !$3)
            exit 1
        split($2, parts, "]")
        id = substr(parts[1], 3)
        link = "[#" id "](https://github.com/Dockpipe-Industries/pipelang/issues/" id ")"
        if (id !~ /^[1-9][0-9]*$/ || $2 != link || seen[id]++)
            exit 1
        if (id == 364 || id == 366 || id == 187) {
            for (target = 4; target <= 9; target++)
                if ($target != "Path")
                    exit 1
        }
        for (column = 4; column <= 9; column++)
            if ($column !~ /^(Path|Gap|Opt|Due)$/)
                exit 1
    }
    END {
        if (headers != 1)
            exit 1
        count = split(required, stories, " ")
        for (indexNumber = 1; indexNumber <= count; indexNumber++) {
            if (!(stories[indexNumber] in seen)) {
                print "Missing portability story #" stories[indexNumber] > "/dev/stderr"
                exit 1
            }
        }
    }
' "$register"

printf '## SDK revision `%s` from run %s\n\n' "$GITHUB_SHA" "$GITHUB_RUN_ID"
printf '| Native producer | SDK archive SHA-256 |\n|---|---|\n'
for target in linux-x64 linux-arm64 macos-x64 macos-arm64 windows-x64 windows-arm64; do
    if [[ "$SDK_MATRIX" == dev && "$target" == macos-x64 ]]; then
        continue
    fi
    digest=$(jq -er --arg target "$target" '
        .[$target] | select(.result == "success") |
        .outputs["archive-sha256"] | select(test("^[0-9a-f]{64}$"))
    ' <<< "$PRODUCERS")
    printf '| %s | `%s` |\n' "$target" "$digest"
done
# This summary runs only after every producer passes its relocated checks.
# Optional providers retain their own qualification evidence.
printf '\n| Operation | Evidence for each SDK above |\n|---|---|\n'
printf '| CLI build, debug and release | Tested with checked input and independent cancellation |\n'
printf '| CLI build, release | Tested with Select, Standalone, CollectionsAsync and SuspendingCollections |\n'
printf '| Prebuilt native dependencies | Tested with staged application and wrong target rejection |\n'
printf '| Source dependency resolver | Conditional on Linux x64 and pinned toolchains |\n'
printf '| Optional modules and providers | See individual rows below for supported paths, conditions and pending tests |\n'
printf '\n'
cat "$register"
