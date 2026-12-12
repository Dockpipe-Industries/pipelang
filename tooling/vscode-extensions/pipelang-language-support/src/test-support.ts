// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import Module = require("module");
import type { execFile, ExecFileOptions } from "child_process";

/** Node's private loader is replaced only while loading the fake editor host. */
export const loader = Module as typeof Module & {
  _load(request: string, parent: NodeModule, isMain: boolean): unknown;
};

interface StubProcess {
  stdin: {
    on(event: string, listener: () => void): void;
    end(input: string): void;
  };
  kill?(signal: string): void;
}

type Failure = { code?: number | string; killed?: boolean; name?: string };

/** Adapt a fake that implements only the UTF-8 pipe subset used by both compiler clients. */
export function fakeCompiler(run: (binary: string,
  args: string[],
  options: ExecFileOptions,
  complete: (failure: Failure | null, output?: string) => void) => StubProcess): typeof execFile {
  return run as typeof execFile;
}
