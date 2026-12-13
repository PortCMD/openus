// Run against a disposable SSH server: node tests/integration.mjs --ssh-port 22222 --user NAME --key PATH --remote /tmp/test-dir
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { parseArgs } from 'node:util';
import http from 'node:http';
const { values } = parseArgs({
    options: {
        port: { type: 'string', default: '8317' },
        'ssh-host': { type: 'string', default: '127.0.0.1' },
        'ssh-port': { type: 'string', default: '22222' },
        user: { type: 'string' },
        key: { type: 'string' },
        'password-env': { type: 'boolean' },
        remote: { type: 'string' },
        'expected-os': { type: 'string' },
    },
});
const base = `http://127.0.0.1:${values.port}`;
let token;
const sessions = [];
const savedProfiles = [];
async function request(path, body, options = {}) {
    const res = await fetch(base + path, {
        method: body === undefined ? 'GET' : 'POST',
        ...options,
        headers: {
            'X-Openus-Token': token || '',
            ...(body === undefined ? {} : { 'Content-Type': 'application/json' }),
            ...options.headers,
        },
        body: body === undefined ? undefined : JSON.stringify(body),
        signal: AbortSignal.timeout(30000),
    });
    return res;
}
async function connect(kind, overrides = {}) {
    const config = {
        host: values['ssh-host'],
        port: Number(values['ssh-port']),
        username: values.user,
        auth: values.key ? 'key' : 'password',
        kind,
        cols: 90,
        rows: 24,
        ...(values.key
            ? { privateKey: await readFile(values.key, 'utf8') }
            : { password: process.env.OPENUS_TEST_PASSWORD || '' }),
        ...overrides,
    };
    const profileResponse = await request('/api/profiles', {
        name: `Integration ${kind}`,
        host: config.host,
        port: config.port,
        username: config.username,
        auth: config.auth,
        credentials:
            config.auth === 'key'
                ? { privateKey: config.privateKey, passphrase: config.passphrase || '' }
                : { password: config.password },
    });
    assert.equal(profileResponse.status, 200, await profileResponse.clone().text());
    const profile = await profileResponse.json();
    savedProfiles.push(profile.id);
    const res = await request('/api/sessions', { profileId: profile.id, kind, cols: 90, rows: 24 });
    assert.equal(res.status, 201, await res.clone().text());
    const { id } = await res.json(),
        ws = new WebSocket(base.replace('http:', 'ws:') + `/ws/${id}?token=${token}`);
    const events = [],
        state = { id, ws, events, output: '', poll: null };
    sessions.push(state);
    ws.onopen = () => {
        state.poll = setInterval(() => {
            if (ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: 'poll' }));
        }, 40);
    };
    ws.onmessage = ({ data }) => {
        const event = JSON.parse(data);
        events.push(event);
        if (event.type === 'hostkey')
            ws.send(JSON.stringify({ type: 'trust', fingerprint: event.fingerprint }));
        if (event.type === 'output')
            state.output += Buffer.from(event.data, 'base64').toString('utf8');
    };
    ws.onclose = () => clearInterval(state.poll);
    state.wait = async (predicate) => {
        const deadline = Date.now() + 25000;
        while (!predicate(state)) {
            const error = events.find((e) => e.type === 'error');
            if (error) throw new Error(error.message);
            if (Date.now() > deadline)
                throw new Error('Timed out: ' + JSON.stringify(events) + ' ' + state.output);
            await new Promise((resolve) => setTimeout(resolve, 30));
        }
    };
    await state.wait((s) => s.events.some((e) => e.type === 'ready'));
    const detected = events.find((event) => event.type === 'os');
    assert.ok(detected, 'Missing OS detection event');
    assert.ok(['debian', 'ubuntu', 'arch', 'unknown'].includes(detected.os));
    if (values['expected-os']) assert.equal(detected.os, values['expected-os']);
    const savedProfile = await (await request(`/api/profiles/${profile.id}`)).json();
    assert.equal(savedProfile.os, detected.os, 'Detected OS was not persisted');
    state.send = (message) => ws.send(JSON.stringify(message));
    state.rpc = async (args, bytes) => {
        const response =
            bytes === undefined
                ? await request(`/api/sftp/${id}`, args)
                : await fetch(base + `/api/sftp/${id}`, {
                      method: 'PUT',
                      headers: { 'X-Openus-Token': token, 'X-Openus-Args': JSON.stringify(args) },
                      body: bytes,
                      signal: AbortSignal.timeout(30000),
                  });
        if (!response.ok) throw new Error(await response.text());
        return args.op === 'read' ? Buffer.from(await response.arrayBuffer()) : response.json();
    };
    return state;
}
try {
    let res = await request('/api/health');
    assert.equal(res.status, 200);
    assert.equal((await res.json()).ok, true);
    assert.match(res.headers.get('content-security-policy'), /frame-ancestors 'none'/);
    res = await request('/api/bootstrap');
    ({ token } = await res.json());
    assert.ok(token.length >= 32);
    assert.equal(
        (await request('/api/bootstrap', undefined, { headers: { Origin: 'https://example.com' } }))
            .status,
        403
    );
    const foreignHostStatus = await new Promise((resolve, reject) => {
        http.get(base + '/api/bootstrap', { headers: { Host: 'evil.example' } }, (response) => {
            response.resume();
            resolve(response.statusCode);
        }).on('error', reject);
    });
    assert.equal(foreignHostStatus, 403);
    assert.equal(
        (await request('/api/sessions', {}, { headers: { 'X-Openus-Token': 'wrong' } })).status,
        403
    );
    assert.equal(
        (
            await request('/api/sessions', {
                host: '127.0.0.1',
                username: 'test',
                port: 0,
                kind: 'ssh',
            })
        ).status,
        400
    );
    assert.equal((await request('/backend/main.cpp')).status, 404);
    assert.equal((await request('/vendor/xterm.js')).status, 200);
    console.log('PASS HTTP, local-origin restrictions, token, static files and validation');
    if (
        !values.user ||
        !values.remote ||
        (!values.key && (!values['password-env'] || process.env.OPENUS_TEST_PASSWORD === undefined))
    )
        throw new Error(
            'Provide --user, --remote, and --key or --password-env with OPENUS_TEST_PASSWORD for SSH/SFTP tests'
        );
    const ssh = await connect('ssh');
    ssh.send({ type: 'input', data: "printf '\\nOPENUS_'TEST_OK'\\n'\n" });
    await ssh.wait((s) => /\r?\nOPENUS_TEST_OK\r?\n/.test(s.output));
    ssh.send({ type: 'resize', cols: 107, rows: 34 });
    ssh.send({ type: 'input', data: 'stty size\n' });
    await ssh.wait((s) => /\r?\n34 107\r?\n/.test(s.output));
    assert.equal((await request(`/api/sftp/${ssh.id}`, { op: 'list', path: '.' })).status, 410);
    ssh.send({
        type: 'input',
        data: "printf '\\nOPENUS_BULK_BEGIN\\n'; head -c 1572864 /dev/zero | tr '\\000' x; printf '\\nOPENUS_BULK_END\\n'\n",
    });
    await ssh.wait((s) => s.output.includes('\nOPENUS_BULK_END\r\n'));
    const start = ssh.output.indexOf('\nOPENUS_BULK_BEGIN\r\n') + '\nOPENUS_BULK_BEGIN\r\n'.length;
    assert.equal(
        ssh.output.slice(start, ssh.output.indexOf('\r\nOPENUS_BULK_END', start)),
        'x'.repeat(1572864)
    );
    console.log('PASS SSH authentication, shell input/output, PTY resize');
    const sftp = await connect('sftp'),
        rpc = sftp.rpc;
    const folder = values.remote.replace(/\/$/, '') + '/openus-test-' + Date.now();
    await rpc({ op: 'mkdir', path: folder });
    const filename = folder + '/тест-данные.bin';
    const data = Buffer.alloc(730123);
    for (let i = 0; i < data.length; i++) data[i] = (i * 73 + 19) % 256;
    const { upload } = await rpc({ op: 'upload-begin', path: filename, size: data.length });
    for (let offset = 0; offset < data.length; offset += 262144)
        await rpc({ op: 'upload-write', upload, offset }, data.subarray(offset, offset + 262144));
    await rpc({ op: 'upload-finish', upload });
    let list = await rpc({ op: 'list', path: folder });
    assert.equal(list.entries.find((e) => e.name === 'тест-данные.bin').size, data.length);
    const chunks = [];
    for (let offset = 0; offset < data.length; offset += 262144)
        chunks.push(await rpc({ op: 'read', path: filename, offset, length: 262144 }));
    assert.deepEqual(Buffer.concat(chunks), data);
    await assert.rejects(rpc({ op: 'upload-begin', path: filename, size: 1 }), /уже существует/);
    const cancelled = await rpc({
        op: 'upload-begin',
        upload: crypto.randomUUID(),
        path: folder + '/cancel.bin',
        size: 100,
    });
    await assert.rejects(
        rpc({ op: 'upload-write', upload: cancelled.upload, offset: 99 }, Buffer.from([1])),
        /порядок/
    );
    await rpc({ op: 'upload-write', upload: cancelled.upload, offset: 0 }, Buffer.from([1, 2, 3]));
    await rpc({ op: 'upload-cancel', upload: cancelled.upload });
    await rpc({ op: 'upload-cancel', upload: cancelled.upload });
    list = await rpc({ op: 'list', path: folder });
    assert.equal(list.entries.length, 1);
    const empty = await rpc({ op: 'upload-begin', path: folder + '/empty.txt', size: 0 });
    await rpc({ op: 'upload-finish', upload: empty.upload });
    await rpc({ op: 'mkdir', path: folder + '/nested' });
    await rpc({ op: 'rename', path: filename, target: folder + '/nested/moved.bin' });
    await rpc({ op: 'remove', path: folder + '/nested/moved.bin', directory: false });
    await rpc({ op: 'remove', path: folder + '/empty.txt', directory: false });
    await rpc({ op: 'remove', path: folder + '/nested', directory: true });
    assert.equal((await rpc({ op: 'list', path: folder })).entries.length, 0);
    await rpc({ op: 'remove', path: folder, directory: true });
    console.log(
        'PASS SFTP list, binary upload/download, Unicode names, empty file, cancel, collision protection, mkdir, rename/move, delete'
    );
    ssh.send({ type: 'input', data: 'exit\n' });
    await ssh.wait((s) => s.events.some((e) => e.type === 'exit'));
    console.log('PASS remote session exit');
} finally {
    for (const session of sessions) {
        clearInterval(session.poll);
        session.ws.close();
        await request(`/api/sessions/${session.id}`, undefined, { method: 'DELETE' }).catch(
            () => {}
        );
    }
    for (const id of savedProfiles)
        await request(`/api/profiles/${id}`, undefined, { method: 'DELETE' });
}
