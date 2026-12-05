// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { spawn, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { request } from 'node:https';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { pathToFileURL } from 'node:url';

const [serverPath, documentPath, ajvPath] = process.argv.slice(2);
assert.ok(ajvPath, 'usage: node live.mjs SERVER OPENAPI AJV2020_MODULE');
const { default: Ajv } = await import(pathToFileURL(ajvPath));
const document = JSON.parse(readFileSync(documentPath, 'utf8'));
const ajv = new Ajv({ strict: false, validateFormats: false });
const artifact = 'https://fixture.invalid/openapi.json';
ajv.addSchema(document, artifact);
const operation = '#/paths/~1widgets~1{id}/put';
const route = document.paths['/widgets/{id}'].put;

function validates(value, pointer) {
    const validate = ajv.compile({ $ref: artifact + operation + pointer });
    assert.ok(validate(value), ajv.errorsText(validate.errors));
}

const directory = mkdtempSync(join(tmpdir(), 'pipelang-openapi-mtls-'));
const secrets = name => readFileSync(join(directory, name));
const interruption = new AbortController();
const deadline = AbortSignal.any([interruption.signal, AbortSignal.timeout(30000)]);
const stop = () => interruption.abort(new Error('PipeServe verification interrupted'));
const clients = new Map();
let server;
let exit;

function openssl(...args) {
    const result = spawnSync('openssl', args, { cwd: directory, timeout: 5000 });
    if (result.error)
        throw result.error;
    assert.equal(result.status, 0, result.stderr.toString());
    return result.stdout;
}

function issue(name, extensions) {
    openssl('req', '-new', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256',
        '-nodes', '-subj', '/CN=' + name, '-keyout', name + '.key', '-out', name + '.csr');
    writeFileSync(join(directory, 'extensions.cnf'), extensions);
    openssl('x509', '-req', '-in', name + '.csr', '-CA', 'ca.crt', '-CAkey', 'ca.key',
        '-CAcreateserial', '-days', '1', '-extfile', 'extensions.cnf', '-out', name + '.crt');
}

function send(port, identity, path, body) {
    return new Promise((resolve, reject) => {
        const payload = JSON.stringify(body);
        const socket = request({
            hostname: '127.0.0.1',
            port,
            method: 'PUT',
            path,
            ...clients.get(identity),
            agent: false,
            headers: { 'content-type': 'application/json', 'content-length': Buffer.byteLength(payload) },
            signal: deadline,
        }, reply => {
            const chunks = [];
            reply.on('data', chunk => chunks.push(chunk));
            reply.on('error', reject);
            reply.on('end', () => resolve({
                status: reply.statusCode,
                media: reply.headers['content-type'],
                content: Buffer.concat(chunks).toString('utf8'),
            }));
        });
        socket.on('error', reject);
        socket.end(payload);
    });
}

async function verify(port, identity, id, expand, details, status, expected) {
    validates(id, '/parameters/0/schema');
    let path = '/widgets/' + id;
    if (expand !== undefined) {
        validates(expand, '/parameters/1/schema');
        path += '?expand=' + expand;
    }
    validates(details, '/requestBody/content/application~1json/schema');
    const actual = await send(port, identity, path, details);
    assert.equal(actual.status, status);
    assert.ok(route.responses[status]);
    if (expected === undefined) {
        assert.equal(actual.content, '');
        return;
    }
    assert.equal(actual.media, 'application/json');
    const body = JSON.parse(actual.content);
    validates(body, '/responses/' + status + '/content/application~1json/schema');
    assert.deepEqual(body, expected);
}

try {
    process.on('SIGINT', stop);
    process.on('SIGTERM', stop);
    openssl('req', '-new', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256',
        '-nodes', '-subj', '/CN=OpenAPI fixture CA', '-days', '1', '-keyout', 'ca.key', '-out', 'ca.crt');
    issue('server', 'subjectAltName=IP:127.0.0.1\nextendedKeyUsage=serverAuth\n');
    issue('allowed', 'extendedKeyUsage=clientAuth\n');
    issue('denied', 'extendedKeyUsage=clientAuth\n');
    for (const name of ['allowed', 'denied'])
        clients.set(name, { ca: secrets('ca.crt'), cert: secrets(name + '.crt'), key: secrets(name + '.key') });
    const certificate = openssl('x509', '-in', 'allowed.crt', '-outform', 'DER');
    const fingerprint = createHash('sha256').update(certificate).digest('hex');
    server = spawn(resolve(serverPath), ['server.crt', 'server.key', 'ca.crt', fingerprint], {
        cwd: directory,
        stdio: ['ignore', 'pipe', 'inherit'],
    });
    exit = once(server, 'exit');
    const lines = createInterface({ input: server.stdout });
    const port = await Promise.race([
        once(lines, 'line', { signal: deadline }).then(([line]) => Number(line)),
        exit.then(() => { throw new Error('PipeServe fixture exited before reporting its port'); }),
    ]);
    assert.ok(Number.isInteger(port) && port > 0 && port <= 65535);
    // The server has loaded its TLS context and the client credentials are in memory.
    rmSync(directory, { recursive: true, force: true });

    const details = route.requestBody.content['application/json'].example;
    const updated = route.responses['200'].content['application/json'].example;
    await verify(port, 'allowed', 7, true, details, 200, updated);
    const withNote = { ...details, note: 'Fixture note' };
    await verify(port, 'allowed', 7, undefined, withNote, 200, { id: 7, expanded: false, details: withNote });
    const missing = route.responses['404'].content['application/json'].example;
    await verify(port, 'allowed', 8, false, details, 404, missing);
    await verify(port, 'denied', 7, true, details, 403);
    const malformed = await send(port, 'allowed', '/widgets/7', { title: 'Missing required note' });
    assert.equal(malformed.status, 400);
    assert.equal(malformed.content, '');
    assert.ok(route.responses['400']);
    assert.deepEqual(await exit, [0, null]);
    console.log('Documented requests, response schemas, statuses, and mTLS identity policy match live PipeServe');
} finally {
    if (server?.exitCode === null && server.signalCode === null) {
        server.kill();
        await exit.catch(() => {});
    }
    rmSync(directory, { recursive: true, force: true });
    process.off('SIGINT', stop);
    process.off('SIGTERM', stop);
}
