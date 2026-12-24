// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { pathToFileURL } from 'node:url';

const [server, directory, certPath, keyPath, playwright, colorScheme = 'light'] = process.argv.slice(2);
const { chromium } = await import(pathToFileURL(playwright));
const portFile = join(directory, 'listener.port');
assert.ok(!existsSync(portFile));
writeFileSync(join(directory, 'sessions.json'), '{"models":{}}', { flag: 'wx', mode: 0o600 });
const listener = spawn(server, ['--evaluation-steps-per-segment=524288'], {
    cwd: directory, stdio: 'inherit', timeout: 60000
});
let browser;
try {
    for (let attempt = 0; attempt < 100 && !existsSync(portFile); attempt++)
        await delay(50);
    const origin = 'https://127.0.0.1:' + readFileSync(portFile, 'utf8').trim();
    browser = await chromium.launch({ headless: true });
    const context = await browser.newContext({
        javaScriptEnabled: false,
        colorScheme,
        hasTouch: true,
        clientCertificates: [{ origin, certPath, keyPath }]
    });
    const page = await context.newPage();
    page.setDefaultTimeout(5000);
    page.on('response', response => console.log(response.request().method(), response.status()));
    await page.goto(origin);
    assert.equal(await page.locator('script').count(), 0);
    const name = page.getByRole('textbox', { name: 'Display name' });
    const email = page.getByRole('textbox', { name: 'Email' });
    const updates = page.getByRole('checkbox', { name: 'Email updates' });
    const compact = page.getByRole('checkbox', { name: 'Compact layout' });
    const save = page.getByRole('button', { name: 'Save' });
    const cancel = page.getByRole('button', { name: 'Cancel' });
    async function checkLayout(stacked) {
        const [first, second, left, right, primary, secondary] = await Promise.all(
            [name, email, updates.locator('..'), compact.locator('..'), save, cancel].map(control => control.boundingBox()));
        assert.ok(first.y + first.height < second.y);
        assert.ok(second.y + second.height < left.y);
        if (stacked) {
            assert.ok(left.y + left.height < right.y);
            assert.equal(left.x, right.x);
            assert.ok(primary.y + primary.height < secondary.y);
            assert.equal(primary.x, secondary.x);
        } else {
            assert.equal(left.y, right.y);
            assert.ok(left.x + left.width < right.x);
            assert.equal(primary.y, secondary.y);
            assert.ok(primary.x + primary.width < secondary.x);
        }
        assert.ok(right.y + right.height < primary.y);
        // Chromium distributes a fractional CSS pixel between equal grid tracks.
        assert.ok(Math.abs(primary.width - secondary.width) <= 1 / 64);
        assert.ok(secondary.x + secondary.width <= page.viewportSize().width);
    }
    await checkLayout(false);
    const press = key => page.keyboard.press(key);
    async function expectPalette(scheme) {
        const dark = scheme === 'dark';
        const paper = dark ? 'rgb(22, 35, 56)' : 'rgb(255, 255, 255)';
        const ink = dark ? 'rgb(255, 255, 255)' : 'rgb(22, 35, 56)';
        const accent = dark ? 'rgb(168, 206, 255)' : 'rgb(23, 78, 166)';
        const soft = dark ? 'rgb(38, 62, 96)' : 'rgb(219, 234, 254)';
        const style = (locator, property) =>
            locator.evaluate((element, key) => getComputedStyle(element)[key], property);
        assert.equal(await style(page.locator('body'), 'backgroundColor'), paper);
        assert.equal(await style(name, 'color'), ink);
        assert.equal(await style(name, 'backgroundColor'), paper);
        assert.equal(await style(updates, 'accentColor'), accent);
        assert.equal(await style(save, 'backgroundColor'), accent);
        assert.equal(await style(save, 'color'), paper);
        assert.equal(await style(cancel, 'backgroundColor'), soft);
        assert.equal(await style(page.getByRole('link'), 'color'), accent);
        console.log('Verified Filament', scheme);
    }
    await expectPalette(colorScheme);
    async function expectState(message, count) {
        await page.getByText(message, { exact: true }).waitFor();
        assert.equal(await page.locator('output').last().innerText(), 'Saves: ' + count);
        console.log(message, count);
    }
    const receipt = await page.locator('input[name=form]').inputValue();
    for (const invalid of [
        'name=' + encodeURIComponent('界'.repeat(39) + '😀') + '&email=a%40b&action=save',
        'name=Lee&action=save',
        'name=Lee&email=a%40b&updates=0&action=save',
        'name=Lee&email=a%40b&action=save&action=cancel',
        'name=Lee&email=a%40b&extra=1&action=save',
        'name=Lee%ZZ&email=a%40b&action=save',
        'name=Lee%C3&email=a%40b&action=save',
        'name=Lee%FF&email=a%40b&action=save',
        'name=Lee%7F&email=a%40b&action=save'
    ]) {
        const response = await context.request.post(origin, {
            headers: { origin, 'content-type': 'application/x-www-form-urlencoded' },
            data: 'form=' + receipt + '&' + invalid,
            maxRedirects: 0
        });
        assert.equal(response.status(), 400);
    }
    await save.click();
    await expectState('Enter a display name without leading spaces.', 0);
    await press('Tab');
    assert.equal(await page.locator("input:focus").getAttribute("id"), "name");
    const outline = await name.evaluate(element => getComputedStyle(element).outlineColor);
    assert.equal(outline, colorScheme === "dark" ? "rgb(168, 206, 255)" : "rgb(23, 78, 166)");
    const displayName = 'José & "<A>"';
    await page.keyboard.type(displayName);
    for (const width of [360, 800]) {
        await page.setViewportSize({ width, height: 800 });
        await checkLayout(width === 360);
        assert.equal(await page.locator('input:focus').getAttribute('id'), 'name');
        assert.equal(await name.inputValue(), displayName);
        await page.keyboard.type('x');
        await press('Backspace');
        assert.equal(await name.inputValue(), displayName);
        await compact.click();
        assert.ok(await compact.isChecked());
        await compact.click();
        assert.ok(!await compact.isChecked());
        await name.click();
        await press('End');
    }
    console.log('Verified wide, stacked and restored layouts, focus and pointer targets');
    const otherScheme = colorScheme === 'light' ? 'dark' : 'light';
    const draftReceipt = await page.locator('input[name=form]').inputValue();
    for (const scheme of [otherScheme, colorScheme]) {
        await page.emulateMedia({ colorScheme: scheme });
        await expectPalette(scheme);
        assert.equal(await name.inputValue(), displayName);
        assert.equal(await page.locator('input:focus').getAttribute('id'), 'name');
        assert.equal(await page.locator('input[name=form]').inputValue(), draftReceipt);
    }
    // The browser counts the supplementary character as two UTF-16 units.
    const fullName = displayName + '界'.repeat(38 - displayName.length) + '😀';
    assert.equal(fullName.length, 40);
    await name.fill(fullName);
    await press('Tab');
    await page.keyboard.type('lee');
    await press('Tab');
    await press('Space');
    await compact.click();
    await save.click();
    await expectState('Enter a valid email address.', 0);
    assert.equal(await name.inputValue(), fullName);
    assert.ok(await updates.isChecked());
    await email.click();
    await press('End');
    await page.keyboard.type('+test@example.org');
    await press('Tab');
    await press('Tab');
    await press('Tab');
    await Promise.all([page.waitForNavigation(), press('Enter')]);
    await expectState('Settings saved.', 1);
    await page.reload();
    await page.screenshot({ path: join(directory, 'saved.png') });
    await name.click();
    await press('Control+a');
    await page.keyboard.type('discard');
    await email.click();
    await press('Control+a');
    await press('Backspace');
    await updates.click();
    await compact.click();
    await cancel.click();
    await expectState('Changes discarded.', 1);
    assert.equal(await name.inputValue(), fullName);
    assert.equal(await email.inputValue(), 'lee+test@example.org');
    assert.ok(await updates.isChecked());
    assert.ok(await compact.isChecked());
    await updates.click();
    await save.click();
    await expectState('Settings saved.', 2);
    assert.equal(await updates.isChecked(), false);
    assert.ok(await compact.isChecked());
    const link = page.getByRole("link", { name: "Back to display name" });
    assert.equal(await link.getAttribute("href"), "#name");
    assert.equal(await name.getAttribute("aria-describedby"), "status");
    await page.setViewportSize({ width: 360, height: 216 });
    async function expectVisibleFocus(control) {
        await control.waitFor({ state: 'visible' });
        const box = await control.boundingBox();
        assert.ok(await control.evaluate(element => element.matches(':focus')));
        // Browser scroll offsets are integral while line boxes can be fractional.
        assert.ok(Math.round(box.y) >= 0 && Math.round(box.y + box.height) <= page.viewportSize().height);
    }
    await name.focus();
    for (const control of [email, updates, compact, save, cancel, link]) {
        await press('Tab');
        await expectVisibleFocus(control);
    }
    await press('Shift+Tab');
    await expectVisibleFocus(cancel);
    await press('Tab');
    await press('Enter');
    await expectVisibleFocus(name);
    console.log('Verified short-window traversal and jump');
    await cancel.focus();
    await press("Tab");
    assert.equal(await page.locator("a:focus").count(), 1);
    await press("Enter");
    assert.equal(await page.locator("input:focus").getAttribute("id"), "name");
    await page.setViewportSize({ width: 320, height: 640 });
    await page.emulateMedia({ colorScheme: "dark" });
    await expectPalette("dark");
    await link.tap();
    assert.equal(await page.locator("input:focus").getAttribute("id"), "name");
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth), 320);
    assert.equal(await page.evaluate(() => getComputedStyle(document.body).backgroundColor), "rgb(22, 35, 56)");
    await page.screenshot({ path: join(directory, "dark.png"), fullPage: true });
    await expectState("Settings saved.", 2);
} finally {
    listener.kill();
    await browser?.close();
}
