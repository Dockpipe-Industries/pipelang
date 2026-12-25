#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
helper="$PWD/workflows/check/assets/scripts/stack-landing.sh"
directory=$(mktemp -d)
trap 'rm -rf -- "$directory"' EXIT
cd "$directory"
git init -q
git config --local commit.gpgSign false
export GIT_AUTHOR_NAME=fixture GIT_COMMITTER_NAME=fixture
export GIT_AUTHOR_EMAIL=ci@example.invalid GIT_COMMITTER_EMAIL=ci@example.invalid
export BASE LOWER TIP
git commit --allow-empty -qm base
BASE=$(git rev-parse HEAD)
git commit --allow-empty -qm lower
LOWER=$(git rev-parse HEAD)
git commit --allow-empty -qm tip
TIP=$(git rev-parse HEAD)
jq -n '
    def layer($n; $base; $branch; $sha): {
        number:$n, draft:false, state:"open",
        base:{ref:$base,repo:{id:1429006269}},
        head:{ref:$branch,sha:$sha,repo:{id:1429006269}}
    };
    {number:12, open:true, base:{ref:"dev"}, pull_requests:[
        layer(10;"dev";"lower";env.LOWER),layer(11;"lower";"tip";env.TIP)
    ]}
' > stack
gh() {
    case "$1 $2" in
        'api repos/Dockpipe-Industries/pipelang/stacks/12')
            if [[ $# == 2 ]]; then
                cat stack
            else
                jq '.pull_requests | map(.head.sha)' stack
            fi
            ;;
        'api repos/Dockpipe-Industries/pipelang/commits/dev') echo "$BASE" ;;
        'api graphql')
            jq -n --arg n "$4" '{data:{repository:{pullRequest:{
                headRefOid:(if $n == "number=10" then env.LOWER else env.TIP end),
                mergeQueueEntry:(if env.QUEUED then {state:"QUEUED"} else null end),
                reviewThreads:{nodes:[],pageInfo:{hasNextPage:false}}
            }}}}'
            ;;
        'pr checks')
            jq -n '["test","test-windows","CodeQL (C/C++)","CodeQL (Actions)"] |
                map({name:.,state:(env.CHECK // "SUCCESS")})'
            ;;
        'api repos/Dockpipe-Industries/pipelang/git/matching-refs/heads/'*)
            cat refs
            ;;
        'api repos/Dockpipe-Industries/pipelang/pulls?state=open&base=dev&head=Dockpipe-Industries:'*)
            cat pulls
            ;;
        'api --method')
            echo "$*" >> writes
            jq -n '[{ref:env.LANDING_REF, object:{sha:env.TIP}}]' > refs
            ;;
        'pr create')
            echo "$*" >> writes
            [[ -z "${FAIL_DRAFT:-}" ]] || return 1
            jq -n '[{draft:true, head:{sha:env.TIP, repo:{id:1429006269}}, html_url:"fixture-draft"}]' > pulls
            ;;
        *) return 1 ;;
    esac
}
export -f gh
bash "$helper" 12 >/dev/null
if QUEUED=1 bash "$helper" 12 --create 2>/dev/null; then
    exit 1
fi
if CHECK=FAILURE bash "$helper" 12 --create 2>/dev/null; then
    exit 1
fi
test ! -e writes
export LANDING_REF="refs/heads/codex/land-stack-12-${TIP:0:12}"
jq -n '[{ref:(env.LANDING_REF + "-other"), object:{sha:env.LOWER}}]' > refs
echo '[]' > pulls
if FAIL_DRAFT=1 bash "$helper" 12 --create >/dev/null; then
    exit 1
fi
test "$(grep -c '^api --method POST ' writes)" = 1
test "$(grep -c '^pr create ' writes)" = 1
bash "$helper" 12 --create >/dev/null
test "$(grep -c '^api --method POST ' writes)" = 1
test "$(grep -c '^pr create ' writes)" = 2
cp writes completed
bash "$helper" 12 --create | grep -Fxq fixture-draft
jq -n '[{ref:env.LANDING_REF, object:{sha:env.LOWER}}]' > refs
if bash "$helper" 12 --create > /dev/null 2>error; then
    exit 1
fi
grep -Fq 'different commit' error
cmp completed writes
grep -Fq "ref=refs/heads/codex/land-stack-12-${TIP:0:12} -f sha=$TIP" writes
grep -Fq "pr create --draft --repo Dockpipe-Industries/pipelang --base dev --head codex/land-stack-12-${TIP:0:12}" writes
echo 'Single landing preview, partial recovery, draft reuse and moved branch refusal passed'
