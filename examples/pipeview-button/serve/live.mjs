// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test driver only. The PipeServe process owns the HTTPS listener.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { request } from 'node:https';
import { connect } from 'node:tls';
import { existsSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { pathToFileURL } from 'node:url';

const [server, directory, certPath, keyPath, playwright] = process.argv.slice(2);
const { chromium } = await import(pathToFileURL(playwright));
const portFile = join(directory, 'listener.port');
assert.ok(!existsSync(portFile), 'Use a fresh test directory');
const listener = spawn(server, [], { cwd: directory, stdio: 'inherit', timeout: 60000 });
let browser;

async function verifyRoutes(origin) {
    const credentials = { cert: readFileSync(certPath), key: readFileSync(keyPath) };
    // A TLS probe may close before sending any request. The next client must still be served.
    const probe = connect({ ...credentials, signal: AbortSignal.timeout(5000), host: '127.0.0.1', port: Number(new URL(origin).port) });
    await once(probe, 'secureConnect');
    probe.end();
    await once(probe, 'close');

    const form = { origin, 'content-type': 'application/x-www-form-urlencoded' };
    const cases = [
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
        const response = await new Promise((resolve, reject) => {
            const options = { ...credentials, method, headers, agent: false, signal: AbortSignal.timeout(5000) };
            const client = request(origin + path, options, resolve);
            client.on('error', reject);
            client.end(body);
        });
        assert.equal(response.statusCode, status, method + ' ' + path);
        for await (const chunk of response)
            assert.equal(chunk.length, 0);
    }
    console.log('Recovered from early disconnect and rejected', cases.length, 'invalid requests');
}

async function verifyPage(page, response, saves) {
    assert.equal(response.status(), 200);
    assert.equal(response.request().method(), 'GET');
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

try {
    for (let attempt = 0; attempt < 100 && !existsSync(portFile); attempt++) {
        assert.equal(listener.exitCode, null, 'PipeServe exited before readiness');
        await delay(50);
    }
    const port = Number(readFileSync(portFile, 'utf8'));
    assert.ok(Number.isInteger(port) && port > 0 && port <= 65535);
    const origin = 'https://127.0.0.1:' + port;
    browser = await chromium.launch({ headless: true });
    console.log(browser.version(), origin);

    let saves = 0;
    for (const colorScheme of ['light', 'dark']) {
        const page = await browser.newPage({
            javaScriptEnabled: false,
            viewport: { width: 320, height: 160 },
            colorScheme,
            clientCertificates: [{ origin, certPath, keyPath }]
        });
        page.setDefaultTimeout(5000);
        const posts = [];
        page.on('request', request => {
            if (request.method() === 'POST')
                posts.push(request.postData());
        });
        await verifyPage(page, await page.goto(origin), saves);
        for (const action of ['Enter', 'Space', 'pointer', 'pointer']) {
            const before = posts.length;
            saves += 1;
            await activate(page, action, colorScheme, saves);
            assert.deepEqual(posts.slice(before), ['action=save']);
            console.log(colorScheme, action, 'POST -> 303 -> GET, saves', saves);
        }

        // Exercise rejections against nonzero state before verifying the refreshed count.
        if (colorScheme === 'light')
            await verifyRoutes(origin);

        const beforeRefresh = posts.length;
        await verifyPage(page, await page.reload(), saves);
        assert.equal(posts.length, beforeRefresh);
        await page.screenshot({ path: join(directory, colorScheme + '-refreshed.png') });
        console.log(colorScheme, 'refresh preserved', saves, 'without another POST');
        await page.close();
    }
} finally {
    await browser?.close();
    listener.kill();
}
