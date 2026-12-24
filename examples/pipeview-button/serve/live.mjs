// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test driver only. The PipeServe process owns the HTTPS listener.
import assert from 'node:assert/strict';
import { loseResponse, retryForm } from './retry.mjs';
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
let completion;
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
        ['POST', '/', form, 'action=save', 400],
        ['POST', '/', form, 'form=1&action=save', 409],
        ['POST', '/', form, 'form=1&form=1&action=save', 400],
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

async function saveBody(page) {
    const field = page.locator('input[type=hidden][name=form]');
    const id = await field.getAttribute('value');
    assert.match(id, /^[1-9][0-9]{0,18}$/);
    return 'form=' + id + '&action=save';
}

async function verifyRetry(origin, context, body, status = 303) {
    const before = readFileSync(store);
    const response = await context.request.post(origin, {
        headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
        data: body,
        maxRedirects: 0,
        timeout: 5000
    });
    assert.equal(response.status(), status);
    if (status === 303)
        assert.equal(response.headers().location, '/');
    await response.dispose();
    assert.ok(readFileSync(store).equals(before), 'retry changed stored sessions');
}

async function activate(page, action, colorScheme, saves) {
    const body = await saveBody(page);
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
    assert.equal(submitted.postData(), body);
    const redirect = await submitted.response();
    assert.equal(redirect.status(), 303);
    assert.equal(redirect.headers().location, '/');
    return body;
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

async function verifyFailedWrite(origin, context, body) {
    // A directory at the target path makes atomic replacement fail even as root.
    const backup = join(directory, 'saved.json');
    renameSync(store, backup);
    try {
        mkdirSync(store);
        const response = await context.request.post(origin, {
            headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
            data: body,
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

function unixSeconds() {
    return Math.floor(Date.now() / 1000);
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
    const now = unixSeconds();
    // Allow five seconds each for readiness, the renewal GET and the invalid
    // POST, plus time to replace the two browser contexts on a busy worker.
    const deadline = now + 25;
    for (const model of models) {
        assert.ok(model.expires_at > now && model.expires_at <= now + 1801);
        model.expires_at = deadline;
    }
    const prefix = '0'.repeat(64) + ':';
    for (let index = 0; index < 254; index++) {
        document.models[prefix + randomUUID()] = {
            saves: 0,
            locked: false,
            expires_at: now + 1795,
            latest_form: 1234567890123456,
            used: Array(6).fill(false)
        };
    }
    writeFileSync(store, JSON.stringify(document));
    return deadline;
}

// Close each browser completely. Chromium must recover cookies from its own
// private profile when the listener returns on another port.
async function visitProfile(origin, name, saves, click) {
    const context = await chromium.launchPersistentContext(join(directory, name), {
        headless: true,
        javaScriptEnabled: false,
        clientCertificates: [{ origin, certPath, keyPath }]
    });
    try {
        const page = await context.newPage();
        page.setDefaultTimeout(5000);
        await verifyPage(page, await page.goto(origin), saves);
        if (click) {
            const navigation = page.waitForNavigation();
            await page.getByRole('button', { name: 'Save' }).click();
            await verifyPage(page, await navigation, saves + 1);
        }
        const cookies = await context.cookies(origin);
        return cookies.find(cookie => cookie.name === '__Host-PipeView').value;
    } finally {
        await context.close();
    }
}

async function startServer() {
    listener = launch();
    completion = once(listener, 'exit').then(
        ([code, signal]) => ({ code, signal }),
        error => ({ error })
    );
    for (let attempt = 0; attempt < 100 && !existsSync(portFile); attempt++) {
        const stopped = await Promise.race([completion, delay(50)]);
        if (stopped)
            throw stopped.error ?? new Error(`PipeServe exited before readiness (${stopped.signal ?? stopped.code})`);
    }
    assert.ok(existsSync(portFile), 'PipeServe did not become ready within five seconds');
    const port = Number(readFileSync(portFile, 'utf8'));
    assert.ok(Number.isInteger(port) && port > 0 && port <= 65535);
    return 'https://127.0.0.1:' + port;
}

async function stopServer() {
    const requested = listener.kill();
    const stopped = await completion;
    listener = undefined;
    if (stopped.error)
        throw stopped.error;
    assert.ok(requested, `PipeServe exited before shutdown (${stopped.signal ?? stopped.code})`);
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
        assert.ok(Math.abs(cookie.expires - unixSeconds() - 1800) < 5);
        console.log(colorScheme, 'opened at', saves);
        return { context, page, posts, colorScheme, cookie, saves };
    }

    async function save(user, action) {
        const before = user.posts.length;
        user.saves += 1;
        const body = await activate(user.page, action, user.colorScheme, user.saves);
        assert.deepEqual(user.posts.slice(before), [body]);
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

    const original = light.posts.at(-1);
    await verifyRetry(origin, light.context, original);
    await verifyRetry(origin, dark.context, original, 409);
    await verifyRetry(origin, light.context, original + '&action=save', 400);
    await verifyRoutes(origin, light.context);
    assert.equal(statSync(store).mode & 0o777, 0o600);
    await verifyFailedWrite(origin, light.context, await saveBody(light.page));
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
    await verifyRetry(origin, light.context, original);
    await save(dark, 'pointer');
    await save(light, 'Enter');
    await verifyRetry(origin, light.context, original);
    console.log('Same submission ignored before restart, after restart and after a fresh save');
    await refresh(light);
    await refresh(dark);

    await stopServer();
    // The previous app version persisted the same counts without clock fields.
    const legacy = readModels();
    for (const model of Object.values(legacy)) {
        delete model.expires_at;
        delete model.latest_form;
        delete model.used;
    }
    writeFileSync(store, JSON.stringify({ models: legacy }));
    origin = await startServer();
    const migrated = Object.values(readModels());
    assert.deepEqual(migrated.map(model => model.saves).sort(), [5, 6]);
    assert.ok(migrated.every(model => model.expires_at > unixSeconds()));
    console.log('Legacy session counts migrated with deadlines');
    await stopServer();

    // Migrate the preceding uptime format without resetting its remaining lifetime.
    const boot = Number(readFileSync('/proc/stat', 'utf8').match(/^btime (\d+)$/m)[1]);
    const previous = readModels();
    const expected = unixSeconds() + 600;
    for (const model of Object.values(previous))
        model.expires_at = expected - boot;
    const bootId = readFileSync('/proc/sys/kernel/random/boot_id', 'utf8').trim();
    writeFileSync(store, JSON.stringify({ boot_id: bootId, models: previous }));
    origin = await startServer();
    const converted = JSON.parse(readFileSync(store, 'utf8'));
    assert.equal(converted.clock, 'unix-seconds');
    assert.ok(!Object.hasOwn(converted, 'boot_id'));
    assert.equal(Object.keys(converted.models).length, 2);
    assert.ok(Object.values(converted.models).every(model => model.expires_at === expected));
    await stopServer();
    console.log('Uptime deadlines converted to Unix seconds without renewal');

    const deadline = prepareFullStore();
    origin = await startServer();
    assert.ok(deadline - unixSeconds() > 15, 'insufficient time left to renew the active session');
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
    assert.ok(unixSeconds() < deadline, 'session setup exceeded the expiry test budget');
    const before = Object.values(readModels());
    assert.equal(before.find(model => model.saves === light.saves).expires_at, deadline);
    assert.ok(before.find(model => model.saves === dark.saves).expires_at > deadline);
    // The kernel reports boot time and elapsed uptime rounded down separately.
    while (unixSeconds() < deadline + 1)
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
            model.expires_at = unixSeconds() - 2;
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

    const lost = await loseResponse(dark.page, origin, stopServer);
    const savedCookies = await dark.context.cookies();
    origin = await startServer();
    const recovery = await createContext('dark', { cookies: savedCookies, origins: [] });
    const recovered = await recovery.newPage();
    recovered.setDefaultTimeout(5000);
    await verifyPage(recovered, await recovered.goto(origin), dark.saves + 1);
    await retryForm(recovered, origin, lost, dark.saves + 1);
    await retryForm(recovered, origin, lost, dark.saves + 1);
    await activate(recovered, 'pointer', 'dark', dark.saves + 2);
    await verifyPage(recovered, await recovered.reload(), dark.saves + 2);
    await verifyRetry(origin, recovery, lost.body);
    await verifyPage(recovered, await recovered.reload(), dark.saves + 2);
    await verifyRetry(origin, recovery, lost.body, 409);
    console.log('Lost response, two exact browser retries, new save and receipt eviction verified');

    const otherTab = await recovery.newPage();
    await verifyPage(otherTab, await otherTab.goto(origin), dark.saves + 2);
    const pending = await saveBody(recovered);
    assert.notEqual(await saveBody(otherTab), pending);
    await activate(otherTab, 'pointer', 'dark', dark.saves + 3);
    await verifyFailedWrite(origin, recovery, pending);
    await activate(recovered, 'pointer', 'dark', dark.saves + 4);
    await verifyRetry(origin, recovery, pending);
    console.log('Independent tabs committed out of order, failed write left the form usable');

    await stopServer();
    const previousStore = readFileSync(store, 'utf8');
    const exhausted = JSON.parse(previousStore);
    const sessionKey = Object.keys(exhausted.models).find(key => key.endsWith(':' + dark.cookie.value));
    // Keep the 64-bit identifier exact across JSON serialization.
    exhausted.models[sessionKey].latest_form = JSON.rawJSON('9223372036854775806');
    exhausted.models[sessionKey].used = [false];
    const snapshot = JSON.stringify(exhausted);
    writeFileSync(store, snapshot);
    origin = await startServer();
    const atLimit = await createContext('dark', { cookies: savedCookies, origins: [] });
    const refused = await atLimit.request.get(origin, { timeout: 5000 });
    assert.equal(refused.status(), 500);
    await refused.dispose();
    assert.ok(readFileSync(store, 'utf8') === snapshot, 'exhausted identifier changed the snapshot');
    await stopServer();
    writeFileSync(store, previousStore);
    origin = await startServer();
    console.log('Exhausted form sequence refused without changing the snapshot');

    await browser.close();
    browser = undefined;
    const activeId = await visitProfile(origin, 'active-profile', 0, true);
    const idleId = await visitProfile(origin, 'idle-profile', 0, true);
    await stopServer();
    const saved = JSON.parse(readFileSync(store, 'utf8'));
    const idleKey = Object.keys(saved.models).find(key => key.endsWith(':' + idleId));
    saved.models[idleKey].expires_at = unixSeconds() - 2;
    writeFileSync(store, JSON.stringify(saved));
    origin = await startServer();
    const restoredId = await visitProfile(origin, 'active-profile', 1, true);
    const replacementId = await visitProfile(origin, 'idle-profile', 0, false);
    assert.ok(restoredId === activeId);
    assert.ok(replacementId !== idleId);
    await visitProfile(origin, 'active-profile', 2, false);
    console.log('Reopened Chromium profiles retained active saves and replaced the expired cookie');
} finally {
    await browser?.close();
    listener?.kill();
}
