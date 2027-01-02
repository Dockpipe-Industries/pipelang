#!/usr/bin/env bash
# Assemble a disposable development overlay without modifying the installed SDK.
set -euo pipefail
umask 077
project=$(realpath "${1:?project root}")
base=$(realpath "${2:?installed Linux x64 SDK}")
controls=$(realpath "${3:?PipeKit.Controls source package}")
inputs=$(realpath "${4:?verified native headers and font archive}")
forms=$(realpath "${5:?form compiler source root}")
mkdir "${6:?new build directory}"
work=$(realpath "$6")
root=$(realpath "$(dirname "$0")/../../../..")
here="$root/sdk/pipeview/project"
manifest=share/pipelang-model/sdk-manifest.json
pin=$(jq -er .sdk_sha256 "$project/pipelang.json")
[[ "$pin" =~ ^[0-9a-f]{64}$ ]]
jq -e --arg sha "$pin" '.sdk_sha256 == $sha' "$project/pipelang.lock.json" >/dev/null
"$base/bin/pipelang-sdk-tool" verify --prefix "$base" --manifest "$base/$manifest" --sha256 "$pin"
(
    cd "$inputs"
    sha256sum -c "$here/inputs.sha256"
)

cmake -S "$root/sdk/pipeview/model" -B "$work/compiler" -DPIPELANG_BUILD_SDK_TOOL_TESTS=ON
cmake --build "$work/compiler" --target pipelang-objectc pipelang-sdk-tool-tests --parallel 2
"$work/compiler/sdk-tools/pipelang-sdk-tool-tests" --native-value-contracts
cmake -S "$forms/src/native/model-view-compiler" -B "$work/view" -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/view" --parallel 2

cd "$work"
mkdir -p kit/include kit/trust kit/model project fonts
cp -R "$base" kit/sdk
cp -R "$here" kit/project
cp -R "$here/../model/native" kit/model/
cp -R "$root/src/native/support/hash" kit/
cp -R "$root/src/native/third_party/tf-psa-crypto" kit/provider
cp -R "$root/src/native/third_party/nlohmann" kit/include/
cp "$inputs"/{httplib.h,stb_truetype.h} kit/include/
cp compiler/toolchain-hash/libpipelang_toolchain_sha256.a kit/
install -m 755 view/pipelang-model-viewc kit/sdk/bin/
install -m 755 compiler/sdk-tools/pipelang-objectc kit/sdk/share/pipelang-model/native-application/
install -m 644 "$here/../model/native/include/pipelang"/{native_document,document_null_policy}.hpp kit/sdk/include/pipelang/
mapfile -t roots < <(jq -r '.roots[]' "$base/$manifest")
"$base/bin/pipelang-sdk-tool" manifest --prefix "$work/kit/sdk" --manifest "$work/kit/sdk/$manifest" --roots "${roots[@]}"
bash "$here/restore" "$project" "$controls" kit/sdk stage
cp stage/desktop/local.{pem,floor} kit/trust/
cp -R stage/cache kit/
cp stage/desktop/pipelang{,.lock}.json project/
cp -R "$project"/{Build.pipe,Package.pipe,src,pages,display.json.in} project/

tar -xzf "$inputs/fonts.tgz" --strip-components=1 -C fonts
cp fonts/OFL.txt kit/
index=0
for font in fonts/fonts/Geist/ttf/Geist-{Regular,SemiBold}.ttf fonts/fonts/GeistMono/ttf/GeistMono-Regular.ttf fonts/OFL.txt; do
    echo "extern const unsigned char face$index[] = {"
    od -An -v -tu1 "$font" | awk '{for (i=1; i<=NF; ++i) printf "%d,", $i; print ""}'
    echo "0};"
    index=$((index + 1))
done >kit/Fonts.cpp

bash kit/project/prepare project generated
bash kit/project/emit project generated
mkdir portable
cp -R generated/{tools,application,collections,production,export,include,Fonts.cpp,plan.json,display.json.in} portable/
cp "$here/Portable.cmake" portable/CMakeLists.txt
cp kit/OFL.txt portable/
