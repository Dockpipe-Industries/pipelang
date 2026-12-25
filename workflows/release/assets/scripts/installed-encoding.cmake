# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Exercise a relocated optional source library against the selected SDK.
set(encoding_root "${WORK}/encoding-library")
file(COPY "${repo}/modules/encoding/library.json" "${repo}/modules/encoding/src"
    DESTINATION "${encoding_root}")
set(encoding_pin 7f8b351dc7c2f38f5946335aab78cc7dc11fa06721eff6a3234da1f7f8969efe)
set(encoding_refs [[{"protocol":"pipelang.source-library-references.v1","libraries":[{"descriptor":"library.json"}]}]])
string(JSON encoding_refs SET "${encoding_refs}" libraries 0 root "\"${encoding_root}\"")
string(JSON encoding_refs SET "${encoding_refs}" libraries 0 sha256 "\"${encoding_pin}\"")
file(WRITE "${WORK}/encoding.json" "${encoding_refs}")
file(COPY "${repo}/tests/base64/Entry.pipe" DESTINATION "${WORK}/encoding-project/src")
build_consumer(encoding EncodingTests.Entry.Run
    --project-root "${WORK}/encoding-project" --project-entry Entry.pipe
    --source-libraries "${WORK}/encoding.json" --sdk-prefix "${SDK}"
    --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${DIGEST}")
run("${WORK}/encoding${suffix}")
string(REPEAT "Zm9v" 256 encoded)
string(REPEAT "foo" 256 decoded)
file(WRITE "${WORK}/encoded.txt" "${encoded}")
file(WRITE "${WORK}/decoded.txt" "${decoded}")
run("${WORK}/encoding${suffix}" encoded.txt decoded.txt)
list(APPEND probes encoding)
