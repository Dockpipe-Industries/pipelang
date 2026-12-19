#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
proof=$3
assets=$(cd "$(dirname "$0")/.." && pwd -P)
work="$proof/results"
mkdir "$work"

link_sdk=${4:?Select the installed link SDK for hosted services}
link_digest=${5:?Pin the link SDK manifest for hosted services}
llc=${6:?Select the installed LLVM compiler for hosted services}

/bin/bash "$assets/scripts/verify-service.sh" "$sdk" "$cxx" "$work/service" "$llc"
/bin/bash "$assets/scripts/verify-shared-registry.sh" "$sdk" "$work/shared-registry" "$link_sdk" "$link_digest" "$llc" "$cxx"
/bin/bash "$assets/scripts/verify-context.sh" "$sdk" "$cxx" "$work/fault-context" "$llc"
