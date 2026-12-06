# PipeLang source analysis

The installed `pipelang-sdk-tool analyze` checks an ordinary project with the
same source and library admission as the native compiler. Pass the directory
containing the repository as `--repository-root` when the project is in a
subdirectory. By default, result paths are relative to the project root.

```sh
/path/to/sdk/bin/pipelang-sdk-tool analyze \
  --project-root /checkout/example \
  --project-entry Entry.pipe \
  --repository-root /checkout \
  --source-libraries /checkout/example/libraries.json \
  --sdk-prefix /path/to/sdk \
  --sdk-manifest /path/to/sdk/share/pipelang-model/sdk-manifest.json \
  --sdk-manifest-sha256 "$SDK_MANIFEST_SHA256" \
  --output /tmp/pipelang-findings.sarif
```

Supply the SDK arguments when resolving an installed library reference. The
command exits successfully when it writes the report, including when it
contains findings. Invalid inputs and analysis limits fail the command.
Check the exit status before uploading SARIF. A failed invocation can leave
an earlier report at the same path. Use a fresh output path for each upload.

The analyzer follows the checked module closure, including checksum-pinned
source libraries. If a finding lands in a library outside
`--repository-root`, analysis fails with the library source identity. Set
the report root so that all reported sources have repository-relative paths.

## Managed child cleanup

Rule `PL1001` reports paths that acquire a child with `Process.Start` and
leave the invocation without attempting `Process.Stop`. It also reports a
stop whose outcome is left unexamined. Check the outcome to distinguish
`Stopped`, `ReapDeferred` and retryable `Failed`. A `cleanupError` check
alone cannot distinguish completed cleanup from a deferred wait.

The first rule follows local handles and result aliases, launch guards, branches,
loops, and `try`/`catch`/`finally`. It models exceptional edges for explicit
throws, result propagation, suspension and checked calls that may fail. It also
recognizes one-argument static predicates that compare an outcome. Resource
ownership stored in object fields or passed through general helpers and
collections is outside this first version's tracking.

GitHub accepts the SARIF report through `github/codeql-action/upload-sarif`.
Use a distinct category such as `pipelang/native-analysis`. Native PipeLang CI
checks that the fixture reports the expected authored locations on Linux x64.
The `upload_analyzer_fixture` input on a manual **Native PipeLang** workflow
run uploads the intentional fixture findings under a separate qualification
category when run on a protected branch.
