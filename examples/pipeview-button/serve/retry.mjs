// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Browser test only. Keep the original form in memory across a server outage.
import assert from 'node:assert/strict';

export async function loseResponse(page, origin, stopServer) {
    const response = await page.goto(origin);
    assert.equal(response.status(), 200);
    const html = await response.body();
    const failed = page.waitForEvent('requestfailed', request => request.method() === 'POST');
    const intercepted = Promise.withResolvers();
    await page.route(origin + '/', async route => {
        try {
            assert.equal(route.request().method(), 'POST');
            // Forward the submission once. Only the test transport sees
            // the 303, so Chromium cannot follow the redirect.
            const reply = await route.fetch({ maxRedirects: 0, maxRetries: 0 });
            assert.equal(reply.status(), 303);
            await stopServer();
            await route.abort('connectionclosed');
            await reply.dispose();
            intercepted.resolve();
        } catch (error) {
            intercepted.reject(error);
        }
    }, { times: 1 });
    const click = page.getByRole('button', { name: 'Save' }).click({ noWaitAfter: true });
    const [request] = await Promise.all([failed, intercepted.promise, click]);
    assert.equal(await request.response(), null);
    return { html, body: request.postData() };
}

export async function retryForm(page, origin, original, saves) {
    // A new ephemeral listener needs a new certificate origin. Restore the
    // original document there once. The POST and redirected GET go to PipeServe.
    await page.route(origin + '/', route => route.fulfill({
        contentType: 'text/html; charset=utf-8',
        body: original.html
    }), { times: 1 });
    await page.goto(origin);
    const [response] = await Promise.all([
        page.waitForNavigation(),
        page.getByRole('button', { name: 'Save' }).click()
    ]);
    const submission = response.request().redirectedFrom();
    assert.equal(submission.method(), 'POST');
    assert.equal(submission.postData(), original.body);
    assert.equal((await submission.response()).status(), 303);
    assert.equal(response.status(), 200);
    assert.equal(await page.locator('output').innerText(), 'Saves: ' + saves);
}
