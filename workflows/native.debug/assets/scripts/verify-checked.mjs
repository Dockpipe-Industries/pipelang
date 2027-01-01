// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const methods = ['Add', 'Subtract', 'Multiply', 'Divide', 'Remainder', 'Negate', 'Nested'];
const module = new WebAssembly.Module(readFileSync(process.argv[2]));
assert.deepEqual(WebAssembly.Module.imports(module), []);
const { exports } = new WebAssembly.Instance(module);
const view = new DataView(exports.memory.buffer);
const output = Number(exports.__heap_base.value);
const vectors = readFileSync(process.argv[3], 'utf8').trim().split('\n');
assert.equal(vectors.length, 48);
for (const line of vectors) {
    const fields = line.split(' ').map(word => BigInt('0x' + word));
    assert.equal(fields.length, 16);
    for (const [index, method] of methods.entries()) {
        view.setBigUint64(output, 0xa5a5a5a5a5a5a5a5n, true);
        const invoke = exports['NativeProof.Checked.Math.' + method + '.checked.v1'];
        const status = invoke(fields[0], fields[1], output);
        assert.equal(BigInt(status), fields[2 + 2 * index], method);
        assert.equal(view.getBigUint64(output, true), fields[3 + 2 * index], method);
    }
}
console.log(process.argv[2], 'passed with zero imports');
