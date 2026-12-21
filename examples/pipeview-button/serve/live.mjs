// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test driver only. The PipeServe process owns the HTTPS listener.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { once } from 'node:events';
import { connect } from 'node:tls';
import { existsSync, mkdirSync, readFileSync, renameSync, rmdirSync, statSync, unlinkSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { pathToFileURL } from 'node:url';

const [server, directory, certPath, keyPath, playwright] = process.argv.slice(2);
const { chromium } = await import(pathToFileURL(playwright));
const portFile = join(directory, 'listener.port');
assert.ok(!existsSync(portFile), 'Use a fresh test directory');
const store = join(directory, 'sessions.json');

let listener;
let browser;

async function verifyRoutes(origin, context) {
    const credentials = { cert: readFileSync(certPath), key: readFileSync(keyPath) };
    // A TLS probe may close before sending any request. The next client must still be served.
    const probe = connect({ ...credentials, signal: AbortSignal.timeout(5000), host: '127.0.0.1', port: Number(new URL(origin).port) });
    await once(probe, 'secureConnect');
    probe.end();
    await once(probe, 'close');

    const form = { origin, 'content-type': 'application/x-www-form-urlencoded' };
    const cases = [
        ['POST', '/', { ...form, cookie: 'other=1' }, 'action=save', 403],
        ['POST', '/', { ...form, cookie: '__Host-PipeView=unknown' }, 'action=save', 403],
        ['GET', '/', { cookie: '__Host-PipeView=a; __Host-PipeView=b' }, '', 400],
        ['GET', '/missing', {}, '', 404],
        ['PUT', '/', {}, '', 405],
        ['POST', '/', { origin }, 'action=save', 415],
        ['POST', '/', { ...form, origin: 'https://example.invalid' }, 'action=save', 403],
        ['POST', '/', form, 'action=other', 400],
        ['POST', '/', form, Buffer.from([0xff, 0x00]), 400],
        ['POST', '/', form, 'action=save&action=save', 400],
        ['POST', '/', form, 'action=save\0', 400]
    ];
    for (const [method, path, headers, body, status] of cases) {
        const response = await context.request.fetch(origin + path, {
            method,
            headers,
            data: body,
            maxRedirects: 0,
            timeout: 5000
        });
        assert.equal(response.status(), status, method + ' ' + path);
        assert.equal((await response.body()).length, 0);
        await response.dispose();
    }
    console.log('Recovered from early disconnect and rejected', cases.length, 'invalid requests');
}

async function verifyPage(page, response, saves) {
    assert.equal(response.status(), 200);
    assert.equal(response.request().method(), 'GET');
    assert.equal(response.headers()['cache-control'], 'no-store');
    assert.match(response.headers()['content-security-policy'], /default-src 'none'/);
    const html = await response.text();
    assert.doesNotMatch(html, /<script|onclick|javascript:/i);
    assert.equal(await page.locator('output').innerText(), 'Saves: ' + saves);
}

async function activate(page, action, colorScheme, saves) {
    await page.keyboard.press('Tab');
    const session = await page.context().newCDPSession(page);
    const tree = await session.send('Accessibility.getFullAXTree');
    await session.detach();
    const controls = tree.nodes.filter(node => node.role.value === 'button');
    assert.equal(controls.length, 1);
    assert.equal(controls[0].name.value, 'Save');
    assert.ok(controls[0].properties.some(item => item.name === 'focused' && item.value.value));

    const button = page.getByRole('button', { name: 'Save', exact: true });
    assert.equal(await button.count(), 1);
    assert.equal(await page.locator('button:focus').count(), 1);

    if (action === 'Enter')
        await page.screenshot({ path: join(directory, colorScheme + '.png') });

    const navigation = page.waitForNavigation();
    if (action === 'pointer')
        await button.click();
    else
        await page.keyboard.press(action);

    const response = await navigation;
    await verifyPage(page, response, saves);
    const submitted = response.request().redirectedFrom();
    assert.equal(submitted.method(), 'POST');
    assert.equal(submitted.postData(), 'action=save');
    const redirect = await submitted.response();
    assert.equal(redirect.status(), 303);
    assert.equal(redirect.headers().location, '/');
}

function launch() {
    // Decoding all 256 entries exceeds the default 65,536-step segment.
    return spawn(server, ['--evaluation-steps-per-segment=524288'], {
        cwd: directory,
        stdio: 'inherit',
        timeout: 60000
    });
}

async function verifyInvalidStore() {
    const malformed = '{"models":';
    writeFileSync(store, malformed, { flag: 'wx', mode: 0o600 });
    const [code, signal] = await once(launch(), 'exit');
    assert.equal(signal, null);
    assert.notEqual(code, 0);
    assert.ok(!existsSync(portFile));
    assert.ok(readFileSync(store, 'utf8') === malformed);
    unlinkSync(store);
    console.log('Rejected malformed state before opening the listener');
}

async function verifyFailedWrite(origin, context) {
    // A directory at the target path makes atomic replacement fail even as root.
    const backup = join(directory, 'saved.json');
    renameSync(store, backup);
    try {
        mkdirSync(store);
        const response = await context.request.post(origin, {
            headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
            data: 'action=save',
            maxRedirects: 0,
            timeout: 5000
        });
        assert.equal(response.status(), 500);
        await response.dispose();
    } finally {
        rmdirSync(store);
        renameSync(backup, store);
    }
    console.log('Failed snapshot write returned 500');
}

function uptimeSeconds() {
    return Math.floor(Number(readFileSync('/proc/uptime', 'utf8').split(' ')[0]));
}

function readModels() {
    return JSON.parse(readFileSync(store, 'utf8')).models;
}

function prepareFullStore() {
    // Shorten only the remaining time in the stopped server's test fixture.
    // Both real sessions start equally close to the production idle deadline.
    const document = JSON.parse(readFileSync(store, 'utf8'));
    const models = Object.values(document.models);
    assert.equal(models.length, 2);
    const now = uptimeSeconds();
    const deadline = now + 8;
    for (const model of models) {
        assert.ok(model.expires_at > now && model.expires_at <= now + 1800);
        model.expires_at = deadline;
    }
    const prefix = '0'.repeat(64) + ':';
    for (let index = 0; index < 254; index++) {
        document.models[prefix + randomUUID()] = {
            saves: 0,
            locked: false,
            expires_at: now + 1800
        };
    }
    writeFileSync(store, JSON.stringify(document));
    return deadline;
}

async function startServer() {
    listener = launch();
    for (let attempt = 0; attempt < 100 && !existsSync(portFile); attempt++) {
        assert.equal(listener.exitCode, null, 'PipeServe exited before readiness');
        await delay(50);
    }
    const port = Number(readFileSync(portFile, 'utf8'));
    assert.ok(Number.isInteger(port) && port > 0 && port <= 65535);
    return 'https://127.0.0.1:' + port;
}

async function stopServer() {
    const stopped = once(listener, 'exit');
    listener.kill();
    await stopped;
    unlinkSync(portFile);
}

try {
    await verifyInvalidStore();
    writeFileSync(store, '{"models":{}}', { flag: 'wx', mode: 0o600 });
    let origin = await startServer();
    browser = await chromium.launch({ headless: true });
    console.log(browser.version(), origin);

    async function createContext(colorScheme, storageState) {
        return browser.newContext({
            javaScriptEnabled: false,
            storageState,
            viewport: { width: 320, height: 160 },
            colorScheme,
            clientCertificates: [{ origin, certPath, keyPath }]
        });
    }

    async function openSession(colorScheme, saves = 0, storageState = undefined) {
        const context = await createContext(colorScheme, storageState);
        const page = await context.newPage();
        page.setDefaultTimeout(5000);
        const posts = [];
        page.on('request', request => {
            if (request.method() === 'POST')
                posts.push(request.postData());
        });
        await verifyPage(page, await page.goto(origin), saves);
        const cookie = (await context.cookies(origin)).find(item => item.name === '__Host-PipeView');
        assert.ok(cookie?.value && cookie.secure && cookie.httpOnly);
        assert.equal(cookie.sameSite, 'Strict');
        assert.equal(cookie.path, '/');
        assert.equal(cookie.expires, -1);
        console.log(colorScheme, 'opened at', saves);
        return { context, page, posts, colorScheme, cookie, saves };
    }

    async function save(user, action) {
        const before = user.posts.length;
        user.saves += 1;
        await activate(user.page, action, user.colorScheme, user.saves);
        assert.deepEqual(user.posts.slice(before), ['action=save']);
        console.log(user.colorScheme, action, 'POST -> 303 -> GET, saves', user.saves);
    }

    async function refresh({ page, posts, saves, colorScheme }) {
        const before = posts.length;
        await verifyPage(page, await page.reload(), saves);
        assert.equal(posts.length, before);
        await page.screenshot({ path: join(directory, colorScheme + '-refreshed.png') });
        console.log(colorScheme, 'refresh preserved', saves, 'without another POST');
    }

    let light = await openSession('light');
    await save(light, 'Enter');
    await save(light, 'Space');
    let dark = await openSession('dark');
    assert.ok(light.cookie.value !== dark.cookie.value);
    await save(dark, 'Enter');
    await save(light, 'pointer');
    await save(dark, 'Space');
    await save(light, 'pointer');
    await save(dark, 'pointer');
    await save(dark, 'pointer');
    await save(light, 'pointer');

    await verifyRoutes(origin, light.context);
    assert.equal(statSync(store).mode & 0o777, 0o600);
    await verifyFailedWrite(origin, light.context);
    await refresh(light);
    await refresh(dark);

    // A fresh listener can have a different port. Rebind the test certificate
    // to that origin while carrying only the two independent browser cookie jars.
    const firstPid = listener.pid;
    await stopServer();
    origin = await startServer();
    assert.notEqual(listener.pid, firstPid);
    console.log('Restarted server', firstPid, '->', listener.pid, origin);

    async function resume(user) {
        const cookies = await user.context.cookies();
        await user.context.close();
        const restored = await openSession(user.colorScheme, user.saves, { cookies, origins: [] });
        await restored.page.screenshot({ path: join(directory, user.colorScheme + '-restored.png') });
        assert.ok(restored.cookie.value === user.cookie.value, 'session cookie changed on restart');
        return restored;
    }

    light = await resume(light);
    dark = await resume(dark);
    await save(dark, 'pointer');
    await save(light, 'Enter');
    await refresh(light);
    await refresh(dark);

    await stopServer();
    // The previous app version persisted the same counts without clock fields.
    const legacy = readModels();
    for (const model of Object.values(legacy))
        delete model.expires_at;
    writeFileSync(store, JSON.stringify({ models: legacy }));
    origin = await startServer();
    const migrated = Object.values(readModels());
    assert.deepEqual(migrated.map(model => model.saves).sort(), [5, 6]);
    assert.ok(migrated.every(model => model.expires_at > uptimeSeconds()));
    console.log('Legacy session counts migrated with deadlines');
    await stopServer();

    const deadline = prepareFullStore();
    origin = await startServer();
    assert.equal(Object.keys(readModels()).length, 256);
    dark = await resume(dark);
    const cookies = await light.context.cookies();
    await light.context.close();
    const idle = await createContext('light', { cookies, origins: [] });
    const invalid = await idle.request.post(origin, {
        headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
        data: 'action=other',
        timeout: 5000
    });
    assert.equal(invalid.status(), 400);
    await invalid.dispose();
    const before = Object.values(readModels());
    assert.equal(before.find(model => model.saves === light.saves).expires_at, deadline);
    assert.ok(before.find(model => model.saves === dark.saves).expires_at > deadline);
    while (uptimeSeconds() < deadline)
        await delay(100);

    const stale = await idle.request.post(origin, {
        headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
        data: 'action=save',
        maxRedirects: 0,
        timeout: 5000
    });
    assert.equal(stale.status(), 403);
    await stale.dispose();
    await idle.close();
    const expired = light.cookie.value;
    light = await openSession('light', 0, { cookies, origins: [] });
    assert.ok(light.cookie.value !== expired);
    await light.page.screenshot({ path: join(directory, 'light-expired.png') });
    const remaining = Object.keys(readModels());
    assert.equal(remaining.length, 256);
    assert.ok(!remaining.some(key => key.endsWith(':' + expired)));
    await refresh(dark);
    console.log('Expired POST rejected, idle slot reused at capacity, active session preserved');

    // A deadline reached during downtime must be pruned before any request.
    await stopServer();
    const document = JSON.parse(readFileSync(store, 'utf8'));
    for (const model of Object.values(document.models)) {
        if (model.saves === 0)
            model.expires_at = uptimeSeconds();
    }
    writeFileSync(store, JSON.stringify(document));
    origin = await startServer();
    assert.equal(Object.keys(readModels()).length, 1);
    dark = await resume(dark);
    await save(dark, 'pointer');
    await refresh(dark);
    console.log('Restart pruned 255 inactive sessions and retained the active count');

    await light.context.close();
    light = await openSession('light');
    await save(light, 'pointer');
    await light.context.clearCookies();
    await verifyPage(light.page, await light.page.reload(), 0);
    console.log('light restarted at zero after clearing cookies');
    await refresh(dark);
} finally {
    await browser?.close();
    listener?.kill();
}
