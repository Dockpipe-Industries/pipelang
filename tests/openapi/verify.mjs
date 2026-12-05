// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { chmodSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const [exporter, bindings, documentation, contractPath, output] = process.argv.slice(2);
assert.ok(output, 'usage: node verify.mjs EXPORTER BINDINGS DOCS ROUTES OUTPUT');
const temporary = mkdtempSync(join(bindings, '../openapi-probes-'));
const input = join(temporary, 'routes.json');
const contract = JSON.parse(readFileSync(contractPath, 'utf8'));

function run(contractFile = contractPath, artifact = bindings, docs = documentation, options = []) {
    const result = spawnSync(exporter, ['--contract', contractFile, '--bindings', artifact, '--docs', docs, ...options], {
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

function selectVersion(candidate, service) {
    candidate.service.symbol = 'Fixture.Widgets.' + service;
    candidate.routes = [{
        handler: 'Version', method: 'get', path: '/version', security: 'anonymous', parameters: [],
        successStatus: '200', responses: { '200': { type: 'int', mediaType: 'application/json' } },
    }];
}

function verifySchemaDepth() {
    // A bounded schema test uses synthetic record rows with the real checked route handlers.
    const model = JSON.parse(readFileSync(join(bindings, 'model.json'), 'utf8'));
    for (let depth = 1; depth <= 31; ++depth) {
        model.records.push({
            sourceName: 'Fixture.Depth.Record' + depth,
            fields: [{ name: 'value', type: depth < 31 ? 'Fixture.Depth.Record' + (depth + 1) : 'int' }],
        });
    }
    const modelBytes = JSON.stringify(model);
    const receipt = JSON.parse(readFileSync(join(bindings, 'bindings.json'), 'utf8'));
    receipt.generated['model.json'] = createHash('sha256').update(modelBytes).digest('hex');
    writeFileSync(join(temporary, 'model.json'), modelBytes);
    writeFileSync(join(temporary, 'bindings.json'), JSON.stringify(receipt));

    const candidate = structuredClone(contract);
    candidate.routes[0].responses['422'] = { type: 'Fixture.Depth.Record1', mediaType: 'application/json' };
    writeFileSync(input, JSON.stringify(candidate));
    const boundary = run(input, temporary);
    assert.equal(boundary.status, 0, boundary.stderr);
    candidate.routes.push({
        handler: 'Maintenance', method: 'get', path: '/maintenance', security: 'anonymous', parameters: [],
        successStatus: '200',
        responses: {
            '200': { type: 'bool', mediaType: 'application/json' },
            '422': { type: 'List<Fixture.Depth.Record1>', mediaType: 'application/json' },
        },
    });
    for (let order = 0; order < 2; ++order) {
        writeFileSync(input, JSON.stringify(candidate));
        const rejected = run(input, temporary);
        assert.equal(rejected.status, 1, rejected.stderr);
        assert.equal(rejected.stdout, '');
        assert.match(rejected.stderr, /exceeds schema depth/);
        candidate.routes.reverse();
    }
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
    assert.match(first.stdout, /"maximum": 9223372036854775807/);
    assert.match(first.stdout, /"minimum": -9223372036854775808/);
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
    for (const [service, summary] of [
        ['InheritedApi', 'Read the base version.'],
        ['OverridingApi', 'Read the overridden version.'],
    ]) {
        const exported = mutation((_, candidate) => selectVersion(candidate, service));
        assert.equal(exported.status, 0, exported.stderr);
        assert.equal(JSON.parse(exported.stdout).paths['/version'].get.summary, summary);
    }

    refuse((route, candidate) => candidate.routes.push(route), /\/routes\/1: conflicting route/);
    refuse((route, candidate) => candidate.routes.push({ ...route, path: '/widgets/{other}' }),
        /\/routes\/1\/path: equivalent template at \/routes\/0/);
    refuse((route, candidate) => {
        route.path = '/widgets/{id}/edit';
        candidate.routes.push({ ...route, path: '/widgets/edit/{other}' });
    }, /\/routes\/1\/path: overlapping template at \/routes\/0/);
    refuse(route => { route.parameters[0].required = false; }, /\/parameters\/0: path parameter/);
    refuse(route => { route.parameters[1].argument = 'missing'; }, /\/argument: unknown or repeated/);
    refuse(route => { route.body.mediaType = 'text/plain'; }, /\/body\/mediaType: only application\/json/);
    refuse(route => { route.responses['200'].type = 'string'; }, /\/200: success schema differs/);
    refuse(route => { route.responses['404'].type = 'ByteBuffer'; }, /\/type: unsupported checked JSON type ByteBuffer/);
    refuse(route => { route.security = 'basic'; }, /\/security: unsupported authentication/);
    refuse(route => { route.credentials = 'example-value'; }, /unexpected field credentials/);
    refuse((_, candidate) => { candidate.json.optionalValues = 'omit'; }, /\/json\/optionalValues: unsupported/);
    const published = join(temporary, 'published.json');
    const written = run(contractPath, bindings, documentation, ['--output', published]);
    assert.equal(written.status, 0, written.stderr);
    assert.equal(written.stdout, '');
    assert.equal(readFileSync(published, 'utf8'), first.stdout);
    if (process.platform !== 'win32') {
        chmodSync(published, 0o600);
        assert.equal(run(contractPath, bindings, documentation, ['--output', published]).status, 0);
        assert.equal(statSync(published).mode & 0o077, 0);
    }
    const refused = run(input, bindings, documentation, ['--output', published]);
    assert.equal(refused.status, 1, refused.stderr);
    assert.equal(readFileSync(published, 'utf8'), first.stdout);
    const protectInput = run(contractPath, bindings, documentation, ['--output', contractPath]);
    assert.equal(protectInput.status, 1, protectInput.stderr);
    assert.match(protectInput.stderr, /output must not replace an input artifact/);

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
    const example = method.documentation.find(section => section.kind === 'example');
    for (const [number, expected] of [['7.0', 0], ['7.5', 1], ['9223372036854775808', 1]]) {
        example.text = '{"responses":{"200":{"id":' + number
            + ',"expanded":true,"details":{"title":"Fixture","note":null}}}}';
        writeFileSync(incorrectDocs, JSON.stringify(graph));
        const numeric = run(contractPath, bindings, incorrectDocs);
        assert.equal(numeric.status, expected, numeric.stderr);
        if (expected !== 0)
            assert.match(numeric.stderr, /example disagrees with the checked JSON schema/);
    }
    const unsignedContract = structuredClone(contract);
    unsignedContract.routes[0].responses['404'].type = 'uint32';
    writeFileSync(input, JSON.stringify(unsignedContract));
    for (const [number, expected] of [['1.0', 0], ['1.5', 1], ['4294967296', 1], ['-1', 1]]) {
        example.text = '{"responses":{"404":' + number + '}}';
        writeFileSync(incorrectDocs, JSON.stringify(graph));
        const numeric = run(input, bindings, incorrectDocs);
        assert.equal(numeric.status, expected, numeric.stderr);
        if (expected !== 0)
            assert.match(numeric.stderr, /example disagrees with the checked JSON schema/);
    }
    verifySchemaDepth();
    writeFileSync(output, first.stdout);
    console.log('Offline export, deterministic bytes, and diagnostic checks passed');
} finally {
    rmSync(temporary, { recursive: true, force: true });
}
