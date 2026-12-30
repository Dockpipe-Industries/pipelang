# Native project export

Use a Linux x64 export host with Bash, jq, OpenSSL, coreutils, CMake,
a C++20 toolchain and an installed PipeLang SDK. Use trusted project
sources only. Export executes the project build and packaging plans.

```sh
bash sdk/pipeview/project/build "$PROJECT" "$SDK" "$CONTROLS" "$INPUTS" "$FORMS" out
cmake -S out/portable -B native -DCMAKE_BUILD_TYPE=Release
cmake --build native --config Release
cmake --build native --config Release --target stage-package
```

* PROJECT contains pipelang.json, pipelang.lock.json, Build.pipe, Package.pipe,
  src, pages and display.json.in. The current driver targets the two-form
  collection application layout.
* SDK is an extracted SDK directory matching the project manifest pin.
* CONTROLS points to the locked PipeKit.Controls source package.
* FORMS is a PipeLang source tree containing the compatible model-view compiler.
  Use the expanded form compiler from PR #427 for large layouts.
* INPUTS contains the following files checked against inputs.sha256.

| File | Source |
| --- | --- |
| fonts.tgz | https://codeload.github.com/vercel/geist-font/tar.gz/d07fbc10040381664adb11ca590ba9402ee1914c |
| httplib.h | https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.20.1/httplib.h |
| stb_truetype.h | https://raw.githubusercontent.com/nothings/stb/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_truetype.h |

Use a new output directory. The installed SDK stays unchanged. The disposable
overlay rebuilds the compiler and creates local registry trust for this build.
Keep the staging directory private. Transfer only out/portable to each build
machine and compile there with SDL2 development files. Set SDL_ROOT for
non-system installations. Use a separate build directory on each target.
