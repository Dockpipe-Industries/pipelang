#!/usr/bin/env bash
: "${root:?Missing measurement root}" "${profile:?Missing build profile}"
# Sourced only for a private, exclusively locked run directory.
# The compiler timeout alone cannot establish that the job released the tree.
interrupted_job_stopped() {
    local job=$root/proof/interrupted.json
    local unit=$root/proof/units/interrupted-compile.json
    [[ -f $job && ! -L $job && -f $unit && ! -L $unit ]] || return 1
    jq -se --arg root "$root" --arg profile "$profile" '
        length == 2 and
        all(.[]; .protocol == "pipelang.contained-execution.v1" and
                 .tree_removed == true and .outcome == "failed") and
        .[0].command[-4:] == [$root, $profile, "interrupted", "inside"] and
        .[1].command[-4:] == ["--build", ($root + "/proof/build"), "--parallel", "1"]
    ' "$job" "$unit" > /dev/null
}

# Keep every directory. Remove regular generated files only.
eligible() {
    local filters=(-type f -links 1)
    if [[ $profile == native ]]; then
        filters+=(-name '*.o' -path '*/CMakeFiles/*.dir/*')
    else
        filters+=(! -name '*.debug' ! -name '*.dwo' ! -name '*.pdb' ! -name '*.dbg')
    fi
    find "$root/proof/build" -xdev "${filters[@]}" "$@"
}

fingerprint() {
    local build=$root/proof/build
    [[ -d $build && $(realpath -e -- "$build") == "$build" ]] || return 1
    local unexpected
    unexpected=$(find "$build" -xdev ! -type d ! \( -type f -links 1 \) -print -quit) || return 1
    [[ -z $unexpected ]] || return 1
    {
        printf '%s\0%s\0' "$profile" "$root"
        stat -c '%d:%i' "$root" "$root/proof" "$build" || return 1
        find "$build" -xdev -printf '%D:%i %y %p\0' | sort -z
        find "$build" -xdev -type f -print0 | sort -z | xargs -0 -r sha256sum -z --
    } | sha256sum
}

seal() {
    local digest pending
    digest=$(fingerprint) || return 1
    pending=$(mktemp "$root/.ownership.XXXXXXXX") || return 1
    printf '%s\n%s\n' "$profile" "$digest" > "$pending" || return 1
    mv -T "$pending" "$root/ownership"
}
