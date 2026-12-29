// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Offline Node engine test only. No JavaScript is shipped with the modules.
import assert from "node:assert/strict";
import { once } from "node:events";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import { WASI } from "node:wasi";
import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";

const expectedImports = {
    "wasm32-browser": ["ui.redraw"],
    "wasm32-restricted": [],
    "wasm32-wasi": [
        "wasi_snapshot_preview1.fd_close",
        "wasi_snapshot_preview1.path_open",
        "wasi_snapshot_preview1.proc_exit"
    ]
};

function requirePolicy(module, target) {
    const markers = WebAssembly.Module.customSections(module, "pipelang.target");
    assert.equal(markers.length, 1);
    // LLD concatenates the sections from the three scalar objects.
    assert.equal(Buffer.from(markers[0]).toString(), target.repeat(3));
    const imports = WebAssembly.Module.imports(module);
    assert(imports.every(binding => binding.kind === "function"));
    assert.deepEqual(imports.map(binding => binding.module + "." + binding.name).sort(), expectedImports[target]);
}

function checkScalar(instance) {
    const exports = instance.exports;
    const echo = exports["Legacy.Legacy.Echo"];
    const select = exports["Select.Selection.Select"];
    const next = exports["NativeProof.TelemetryAlarm.Alarm.Next"];
    for (const value of [-(1n << 63n), -1n, 0n, 38n, 39n, 1n << 32n, (1n << 63n) - 1n]) {
        assert.equal(echo(value), value);
        assert.equal(select(value), value >= 39n ? 42n : 7n);
    }

    let state = 0n;
    const states = [];
    for (const sample of [0, 79, 80, 79, 81, 80, 70, 60, 59, 80, 80, 0]) {
        state = next(state, BigInt(sample));
        states.push(state);
    }
    assert.equal(states.join(""), "001012220120");
    assert.equal(exports.memory.grow(1), 2);
    assert.throws(() => exports.memory.grow(1), RangeError);
    assert.equal(exports.memory.buffer.byteLength, 3 * 65536);
    assert.equal(select(39n), 42n);
}

function checkWasi(module, directory) {
    for (const granted of [false, true]) {
        const preopens = granted ? { "/fixture": directory } : {};
        const wasi = new WASI({ version: "preview1", preopens, returnOnExit: true });
        const instance = new WebAssembly.Instance(module, wasi.getImportObject());
        checkScalar(instance);
        assert.equal(wasi.start(instance), granted ? 42 : 8);
    }
}

async function cancelWorker(module) {
    const worker = new Worker(new URL(import.meta.url), { workerData: module });
    try {
        const [result] = await once(worker, "message", { signal: AbortSignal.timeout(5000) });
        assert.equal(result, 42n);
    } finally {
        assert.equal(await worker.terminate(), 1);
    }
    checkScalar(new WebAssembly.Instance(module));
}

async function run(build, directory) {
    mkdirSync(directory);
    writeFileSync(resolve(directory, "control.txt"), "fixture\n", { flag: "wx" });
    for (const target of Object.keys(expectedImports)) {
        for (const profile of ["debug", "release"]) {
            const bytes = readFileSync(resolve(build, target, profile + ".wasm"));
            assert(WebAssembly.validate(bytes));
            const module = new WebAssembly.Module(bytes);
            requirePolicy(module, target);
            for (const other of Object.keys(expectedImports)) {
                if (other !== target)
                    assert.throws(() => requirePolicy(module, other), assert.AssertionError);
            }

            if (target === "wasm32-wasi") {
                assert.throws(() => new WebAssembly.Instance(module, { wasi_snapshot_preview1: {} }), WebAssembly.LinkError);
                checkWasi(module, directory);
            } else if (target === "wasm32-browser") {
                assert.throws(() => new WebAssembly.Instance(module, { ui: {} }), WebAssembly.LinkError);
                const calls = [];
                const instance = new WebAssembly.Instance(module, { ui: { redraw: value => calls.push(value) } });
                instance.exports.probe(38n);
                instance.exports.probe(39n);
                assert.deepEqual(calls, [7, 42]);
                checkScalar(instance);
            } else {
                await cancelWorker(module);
            }
            console.log(target, profile, "passed", process.version);
        }
    }
}

if (isMainThread) {
    await run(process.argv[2], resolve(process.argv[3]));
} else {
    const instance = new WebAssembly.Instance(workerData);
    const select = instance.exports["Select.Selection.Select"];
    parentPort.postMessage(select(39n));
    for (;;)
        select(39n);
}
