#!/usr/bin/env bash
set -euo pipefail
umask 077

assets=$(realpath "$(dirname "$0")/..")
destination="$PWD/bin/pl-port"
mkdir -p "$destination/snapshots"
exec 9>"$destination/.publish.lock"
flock -x 9

pending_snapshot=
work=
generation=
cleanup() {
    # A signal can arrive immediately after the atomic rename.
    if [[ -n $generation && "$destination/.published" -ef "$generation" ]]; then
        pending_snapshot=
    elif [[ -n $generation ]]; then
        rm -rf -- "$generation"
    fi
    if [[ -n $work ]]; then
        rm -rf -- "$work"
    fi
    if [[ -n $pending_snapshot ]]; then
        rm -rf -- "$pending_snapshot"
    fi
}
trap cleanup EXIT

if [[ -n ${PL_PORT_BUNDLE:-} ]]; then
    bundle=$(realpath -e "$PL_PORT_BUNDLE")
    bash "$assets/scripts/verify.sh" "$bundle"
    snapshot=$(mktemp -d "$destination/snapshots/report.XXXXXXXX")
    pending_snapshot=$snapshot
    cp --preserve=timestamps "$bundle"/{archive.sha256,expected.json,impact.json,indices,rejected.txt} "$snapshot/"
    while read -r digest file; do
        cp "$bundle/$file" "$snapshot/"
    done <"$bundle/archive.sha256"
    bash "$assets/scripts/verify.sh" "$snapshot"
    if [[ -n ${PL_PORT_EVIDENCE_ROOT:-} ]]; then
        bash "$assets/scripts/receipts.sh" "$snapshot" "$PL_PORT_EVIDENCE_ROOT"
    else
        echo '[]' >"$snapshot/links.json"
    fi
    if [[ -n ${PL_PORT_WORKERS:-} ]]; then
        jq -e 'select((.jobs | type=="array") and (.time | type=="string") and
            all(.jobs[]; (.node | type=="string") and (.phase | type=="string") and
                (.status | type=="string")))' "$PL_PORT_WORKERS" >"$snapshot/workers.json"
    else
        echo 'null' >"$snapshot/workers.json"
    fi
    (
        cd "$snapshot"
        jq -r '.[] | "receipts/" + .' links.json |
            xargs -r -d '\n' sha256sum >receipts.sha256
        sha256sum archive.sha256 expected.json indices rejected.txt links.json workers.json receipts.sha256 >snapshot.sha256
    )
else
    if [[ ! -f $destination/current ]]; then
        echo "Set PL_PORT_BUNDLE to a completed qualification bundle for the first import." >&2
        exit 1
    fi
    name=$(cat "$destination/current")
    [[ $name =~ ^report\.[A-Za-z0-9]+$ ]]
    snapshot="$destination/snapshots/$name"
    bash "$assets/scripts/verify.sh" "$snapshot"
fi
(
    cd "$snapshot"
    sha256sum --check --strict --quiet snapshot.sha256
    if [[ -s receipts.sha256 ]]; then
        sha256sum --check --strict --quiet receipts.sha256
    fi
)
jq -e '(.en|keys) as $keys | length==17 and all(.[]; keys==$keys and
    all(.[]; type=="string" and length>0 and (test("</script";"i")|not)))' "$assets/translations.json" >/dev/null
work=$(mktemp -d "$destination/render.XXXXXXXX")
sed -nE 's/^\| \[#([0-9]+)\]\([^)]*\) \| ([^|]*) \|.*/\1\t\2/p' docs/portability.md |
    jq -Rn '[inputs|split("\t")|{key:("desktop-story-"+.[0]),value:.[1]}]|from_entries' >"$work/stories.json"
digest=$(sha256sum <"$snapshot/impact.json" | cut -c1-64)
jq -n --slurpfile workers "$snapshot/workers.json" --arg digest "$digest" \
    --arg base "snapshots/${snapshot##*/}/" --arg time "$(date -u -r "$snapshot/archive.sha256" +%FT%TZ)" \
    --argjson checks "$(wc -l <"$snapshot/indices")" --slurpfile stories "$work/stories.json" \
    --slurpfile links "$snapshot/links.json" \
    '{workers:$workers[0],digest:$digest,base:$base,time:$time,checks:$checks,stories:$stories[0],links:$links[0]}' \
    >"$work/meta.json"
{
    cat "$assets/view.html"
    echo '<script type="application/octet-stream" id="snapshot">'
    base64 -w0 "$snapshot/impact.json"
    echo '</script><script type="application/octet-stream" id="metadata">'
    base64 -w0 "$work/meta.json"
    echo '</script><script>'
    echo 'const catalogs ='
    cat "$assets/translations.json"
    echo ';'
    cat "$assets/localization.js" "$assets/dashboard.js"
    echo '</script></body></html>'
} >"$work/index.html"
echo "${snapshot##*/}" >"$work/current"
cp "$snapshot/impact.json" "$work/impact.json"

# Migrate a flat report without changing the bytes behind any public path.
pointer="$destination/.published"
files=(impact.json index.html current)
if [[ ! -L $pointer && -f $destination/current ]]; then
    legacy=$(mktemp -d "$destination/view.XXXXXXXX")
    for file in "${files[@]}"; do
        ln "$destination/$file" "$legacy/$file"
    done
    ln -s "${legacy##*/}" "$pointer"
fi

previous=$(readlink "$pointer" || true)
for file in "${files[@]}"; do
    if [[ $(readlink "$destination/$file" || true) != ".published/$file" ]]; then
        ln -s ".published/$file" "$work/link"
        mv -Tf "$work/link" "$destination/$file"
    fi
done

generation=$(mktemp -d "$destination/view.XXXXXXXX")
for file in "${files[@]}"; do
    mv "$work/$file" "$generation/$file"
done
ln -s ../snapshots "$generation/snapshots"
ln -s "${generation##*/}" "$work/next"
mv -Tf "$work/next" "$pointer"
pending_snapshot=
if [[ $previous =~ ^view\.[A-Za-z0-9]{8}$ && ! -L $destination/$previous ]]; then
    rm -f -- "$destination/$previous"/{impact.json,index.html,current,snapshots}
    rmdir -- "$destination/$previous"
fi
echo "$digest  $destination/index.html"
