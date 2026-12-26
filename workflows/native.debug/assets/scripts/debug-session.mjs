// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {readFileSync, realpathSync, writeFileSync} from 'node:fs';
import path from 'node:path';
import {once} from 'node:events';

const [, , root, adapter, sdk] = process.argv;
const program = path.join(root, 'standalone');
const sourceDirectory = path.join(root, 'moved sources');
const source = path.join(sourceDirectory, 'src/Work.pipe');
const selection = {name: path.basename(source), path: source};
const digest = file => createHash('sha256').update(readFileSync(file)).digest('hex');

function identities() {
    return {
        sdk,
        executable: digest(program),
        entry: digest(path.join(sourceDirectory, 'src/Entry.pipe')),
        work: digest(source),
        adapter: digest(adapter)
    };
}

const identity = identities();
const session = spawn(adapter, [], {cwd: root, stdio: ['pipe', 'pipe', 'inherit']});
const stopped = once(session, 'exit');
const deadline = AbortSignal.timeout(30000);
session.on('exit', () => session.emit('packet'));
const inbox = [];
let sequence = 0;
let buffer = Buffer.alloc(0);

session.stdout.on('data', data => {
    buffer = Buffer.concat([buffer, data]);
    while (true) {
        const end = buffer.indexOf('\r\n\r\n');
        if (end === -1) {
            assert(buffer.length < 8192);
            break;
        }
        const match = /^Content-Length: (\d+)/i.exec(buffer.subarray(0, end).toString());
        assert(match);
        const next = end + 4 + Number(match[1]);
        assert(next <= 4 * 1024 * 1024);
        if (buffer.length < next)
            break;
        const message = JSON.parse(buffer.subarray(end + 4, next));
        buffer = buffer.subarray(next);
        if (message.event !== 'output') {
            assert(inbox.length < 128);
            inbox.push(message);
        }
        session.emit('packet');
    }
});

async function receive(predicate) {
    for (;;) {
        const index = inbox.findIndex(predicate);
        if (index >= 0)
            return inbox.splice(index, 1)[0];
        assert(session.exitCode === null && session.signalCode === null, 'Adapter exited early');
        await once(session, 'packet', {signal: deadline});
    }
}

async function request(command, args = {}) {
    const seq = ++sequence;
    const payload = Buffer.from(JSON.stringify({type: 'request', seq, command, arguments: args}));
    session.stdin.write('Content-Length: ' + payload.length + '\r\n\r\n');
    session.stdin.write(payload);
    const reply = await receive(message => message.request_seq === seq);
    assert.equal(reply.success, true, command + ': ' + reply.message);
    return reply.body;
}

async function location(line) {
    const event = await receive(message => message.event === 'stopped');
    const threadId = event.body.threadId;
    const stack = await request('stackTrace', {threadId, startFrame: 0, levels: 8});
    const frame = stack.stackFrames[0];
    const caller = stack.stackFrames[1];
    assert.match(caller.name, /NativeProfile[.]Entry[.]Run/);
    assert.equal(caller.line, 6);
    assert.equal(realpathSync(caller.source.path), realpathSync(path.join(sourceDirectory, 'src/Entry.pipe')));
    assert.match(frame.name, /NativeProfile[.]Work[.]Compute/);
    assert.equal(frame.line, line);
    assert.equal(realpathSync(frame.source.path), realpathSync(source));
    return {threadId, frameId: frame.id};
}

try {
    await request('initialize', {adapterID: 'lldb', linesStartAt1: true, columnsStartAt1: true, pathFormat: 'path'});
    const launch = request('launch', {
        program, cwd: root, args: [], disableASLR: false,
        initCommands: ['settings set target.disable-aslr false'],
        sourceMap: [['.', path.join(sourceDirectory, 'src')]]
    });
    // LLDB can delay the launch reply until after configurationDone.
    await Promise.all([launch, configure()]);
    const {threadId, frameId} = await location(7);
    const scopes = await request('scopes', {frameId});
    const locals = scopes.scopes.find(scope => scope.name === 'Locals');
    const values = await request('variables', {variablesReference: locals.variablesReference});
    const variable = name => values.variables.find(item => item.name === name)?.value;
    assert.equal(variable('count'), '4096');
    assert.equal(variable('total'), '0');
    assert.match(variable('index'), /variable not available/);

    await request('next', {threadId});
    await location(8);
    await request('setBreakpoints', {source: selection, breakpoints: []});
    await request('continue', {threadId});
    const exit = await receive(message => message.event === 'exited');
    assert.equal(exit.body.exitCode, 0);
    await request('disconnect');
    assert.deepEqual(identities(), identity);

    const evidence = {
        protocol: 'pipelang.dap-probe.v1',
        target: process.platform + '-' + process.arch,
        profile: 'debug',
        identity,
        frames: [{file: 'Work.pipe', lines: [7, 8]}, {file: 'Entry.pipe', line: 6}],
        checked: ['count', 'total'],
        unavailable: ['index'],
        exitCode: 0
    };
    writeFileSync(path.join(root, 'dap.json'), JSON.stringify(evidence, null, 2) + '\n', {flag: 'wx'});
} finally {
    session.stdin.end();
    if (session.exitCode === null)
        session.kill();
    await stopped;
}

async function configure() {
    await receive(message => message.event === 'initialized');
    const result = await request('setBreakpoints', {source: selection, breakpoints: [{line: 7}]});
    assert.equal(result.breakpoints[0].verified, true);
    await request('configurationDone');
}
