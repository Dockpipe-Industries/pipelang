# GNU find supplies NUL-terminated device:inode, blocks and relative path.
BEGIN {
    RS = "\0"
    count = split("objects generated debug cache packages sdk temporary qualification other", categories)
}

function category(path) {
    if (path ~ /^temp\//)
        return "temporary"
    if (path ~ /(^|\/)(cache|CMakeCache\.txt|_deps)(\/|$)/)
        return "cache"
    if (path ~ /^proof\/package\//)
        return "packages"
    if (path ~ /^proof\/(sdk|relocated-sdk)\//)
        return "sdk"
    if (path ~ /\.(o|obj|a|lib)$/)
        return "objects"
    if (path ~ /\.(dbg|pdb|debug|dwo)$/ || path ~ /\.dSYM\//)
        return "debug"
    if (path ~ /\.(cpp|c|hpp|h|ll|s)$/)
        return "generated"
    if (path ~ /^proof\/(units|.*tests|.*containment|.*fixture|consumer|.*\.json)/)
        return "qualification"
    return "other"
}

!seen[$1]++ {
    path = $0
    sub(/^[^ ]+ [^ ]+ /, "", path)
    size = $2 * 512
    total += size
    bytes[category(path)] += size
}

END {
    printf "%.0f", total
    for (i = 1; i <= count; i++)
        printf " %s=%.0f", categories[i], bytes[categories[i]]
    print ""
}
