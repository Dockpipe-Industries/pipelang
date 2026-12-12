#!/usr/bin/env bash
: "${root:?Missing measurement root}" "${profile:?Missing build profile}"
# Sourced only for a private, exclusively locked run directory.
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
