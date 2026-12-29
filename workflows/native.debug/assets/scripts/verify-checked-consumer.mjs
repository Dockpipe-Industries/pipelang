// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const module = new WebAssembly.Module(readFileSync(process.argv[2]));
assert.deepEqual(WebAssembly.Module.imports(module), []);
const { exports } = new WebAssembly.Instance(module);
const adjust = exports['CheckedConsumer.Decoder.Adjust.checked.v1'];
const output = Number(exports.__heap_base.value);
const view = new DataView(exports.memory.buffer);
const maximum = 9223372036854775807n;

function expect(previous, sample, status, value) {
    assert.equal(adjust(previous, sample, output), status);
    assert.equal(view.getBigInt64(output, true), value);
}

expect(0n, 79n, 0, 79n);
expect(0n, 80n, 0, 81n);
expect(1n, 80n, 0, 82n);
expect(2n, 60n, 0, 62n);
expect(2n, 59n, 0, 59n);
expect(2n, maximum - 2n, 0, maximum);
expect(2n, maximum - 1n, 1, maximum);
expect(0n, maximum, 1, maximum);
console.log(process.argv[2], 'passed six thresholds and two overflow cases with zero imports');
