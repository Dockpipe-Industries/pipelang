#!/usr/bin/env bash
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh
umask 077
mkdir "$1"
cd "$1"

authority() {
    local name="$1"
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 1 \
        -sha256 -subj "/CN=$name" -keyout "$name.key" -out "$name.pem"
}
leaf() {
    local name="$1" authority="$2" purpose="$3"
    openssl req -new -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
        -subj "/CN=$name" -keyout "$name.key" -out "$name.csr"
    printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=%s\nsubjectAltName=IP:127.0.0.1\n' \
        "$purpose" > "$name.ext"
    openssl x509 -req -in "$name.csr" -CA "$authority.pem" -CAkey "$authority.key" \
        -CAcreateserial -days 1 -sha256 -extfile "$name.ext" -out "$name.pem"
    openssl x509 -in "$name.pem" -outform DER | sha256sum - | cut -d ' ' -f 1 > "$name.sha256"
}
authority trusted
authority untrusted
leaf server trusted serverAuth
leaf client trusted clientAuth
leaf stranger untrusted clientAuth
rm -- trusted.key untrusted.key
