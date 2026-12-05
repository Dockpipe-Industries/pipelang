// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const [exporter, bindings, documentation, contractPath, output] = process.argv.slice(2);
assert.ok(output, 'usage: node verify.mjs EXPORTER BINDINGS DOCS ROUTES OUTPUT');
const temporary = mkdtempSync(join(bindings, '../openapi-probes-'));
const input = join(temporary, 'routes.json');
const contract = JSON.parse(readFileSync(contractPath, 'utf8'));

function run(contractFile = contractPath, artifact = bindings, docs = documentation) {
    const result = spawnSync(exporter, ['--contract', contractFile, '--bindings', artifact, '--docs', docs], {
        encoding: 'utf8',
        timeout: 5000,
    });
    if (result.error)
        throw result.error;
    return result;
}

function mutation(change) {
    const candidate = structuredClone(contract);
    change(candidate.routes[0], candidate);
    writeFileSync(input, JSON.stringify(candidate));
    return run(input);
}

function refuse(change, diagnostic) {
    const result = mutation(change);
    assert.equal(result.status, 1, result.stderr);
    assert.equal(result.stdout, '');
    assert.match(result.stderr, diagnostic);
}

try {
    const first = run();
    assert.equal(first.status, 0, first.stderr);
    assert.equal(mutation(route => route.parameters.reverse()).stdout, first.stdout);
    const document = JSON.parse(first.stdout);
    assert.equal(document.openapi, '3.1.1');
    assert.deepEqual(Object.keys(document.paths), ['/widgets/{id}']);
    const operation = document.paths['/widgets/{id}'].put;
    assert.deepEqual(operation.security, [{ mutualTLS: [] }]);
    assert.deepEqual(document.components.securitySchemes, { mutualTLS: { type: 'mutualTLS' } });
    assert.deepEqual(Object.keys(operation.responses), ['200', '400', '403', '404']);
    assert.equal(operation.parameters[0].schema.type, 'integer');
    assert.equal(operation.parameters[1].schema.type, 'boolean');
    assert.equal(operation.summary, 'Replace the editable details of an existing widget.');
    assert.equal(operation.parameters[0].description, 'The widget identifier.');
    assert.equal(operation.responses['200'].description, 'The widget after replacement.');
    assert.equal(document.components.schemas['Fixture.Widgets.WidgetDetails'].properties.note.description,
        'An optional note saved with the widget.');
    assert.deepEqual(operation.requestBody.content['application/json'].example,
        { title: 'Replacement widget', note: null });
    assert.deepEqual(document.components.schemas['Fixture.Widgets.WidgetDetails'].properties.note.anyOf, [
        { type: 'string' }, { type: 'null' },
    ]);
    assert.doesNotMatch(first.stdout, /Maintenance|pl_module_type_|privateKey/i);

    refuse((route, candidate) => candidate.routes.push(route), /\/routes\/1: conflicting route/);
    refuse((route, candidate) => candidate.routes.push({ ...route, path: '/widgets/{other}' }),
        /\/routes\/1\/path: equivalent template at \/routes\/0/);
    refuse(route => { route.parameters[0].required = false; }, /\/parameters\/0: path parameter/);
    refuse(route => { route.parameters[1].argument = 'missing'; }, /\/argument: unknown or repeated/);
    refuse(route => { route.body.mediaType = 'text/plain'; }, /\/body\/mediaType: only application\/json/);
    refuse(route => { route.responses['200'].type = 'string'; }, /\/200: success schema differs/);
    refuse(route => { route.responses['404'].type = 'ByteBuffer'; }, /\/type: unsupported checked JSON type ByteBuffer/);
    refuse(route => { route.security = 'basic'; }, /\/security: unsupported authentication/);
    refuse(route => { route.credentials = 'example-value'; }, /unexpected field credentials/);
    refuse((_, candidate) => { candidate.json.optionalValues = 'omit'; }, /\/json\/optionalValues: unsupported/);

    writeFileSync(join(temporary, 'bindings.json'), readFileSync(join(bindings, 'bindings.json')));
    writeFileSync(join(temporary, 'model.json'), 'modified manifest\n');
    const changed = run(contractPath, temporary);
    assert.equal(changed.status, 1);
    assert.match(changed.stderr, /model.json: checksum differs/);

    const graph = JSON.parse(readFileSync(documentation, 'utf8'));
    const incorrectDocs = join(temporary, 'docs.json');
    const stale = structuredClone(graph);
    stale.provenance.closure_sha256 = '0'.repeat(64);
    writeFileSync(incorrectDocs, JSON.stringify(stale));
    const mismatched = run(contractPath, bindings, incorrectDocs);
    assert.equal(mismatched.status, 1);
    assert.match(mismatched.stderr, /different source bytes/);
    const method = graph.symbols.find(symbol => symbol.owner === contract.service.symbol
        && symbol.id.startsWith(contract.service.symbol + '.UpdateWidget('));
    const identities = method.checked_identities;
    method.checked_identities = [];
    writeFileSync(incorrectDocs, JSON.stringify(graph));
    const unlinked = run(contractPath, bindings, incorrectDocs);
    assert.equal(unlinked.status, 1);
    assert.match(unlinked.stderr, /selected handler is missing from the checked documentation graph/);
    method.checked_identities = identities;
    method.documentation.find(section => section.kind === 'example').text = '{"request":{"notAField":"private"}}';
    writeFileSync(incorrectDocs, JSON.stringify(graph));
    const badExample = run(contractPath, bindings, incorrectDocs);
    assert.equal(badExample.status, 1);
    assert.equal(badExample.stdout, '');
    assert.match(badExample.stderr, /WidgetApi.pipe:\d+ <example>\/request: example disagrees/);
    writeFileSync(output, first.stdout);
    console.log('Offline export, deterministic bytes, and diagnostic checks passed');
} finally {
    rmSync(temporary, { recursive: true, force: true });
}
