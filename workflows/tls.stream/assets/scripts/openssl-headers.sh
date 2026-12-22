#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use relative names so the same digest covers a relocated header tree.
openssl_headers() (
    cd "$1" || exit 1
    export LC_ALL=C
    test -d openssl
    test ! -L openssl
    test -z "$(find openssl -mindepth 1 ! -type f -print -quit)"
    sha256sum openssl/*.h
)
