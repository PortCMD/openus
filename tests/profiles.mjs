// Tests a disposable backend and its real OS credential store. No SSH server is needed.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { mkdir, rm } from 'node:fs/promises';
import { createServer } from 'node:net';
import { resolve } from 'node:path';

const directory = resolve('.deps', `profiles-test-${randomUUID()}`);
await mkdir(directory, { recursive: true });
const listener = createServer();
await new Promise((resolve) => listener.listen(0, '127.0.0.1', resolve));
const port = listener.address().port;
await new Promise((resolve) => listener.close(resolve));
const origin = `http://127.0.0.1:${port}`;
let processHandle;
let token;
const credentials = { password: `fixture-${randomUUID()}` };
const key = `-----BEGIN OPENSSH PRIVATE KEY-----\nfixture-${randomUUID()}\n-----END OPENSSH PRIVATE KEY-----\n`;

async function startBackend() {
    processHandle = spawn(resolve('build/openus'), ['--server', String(port)], {
        env: { ...process.env, OPENUS_DATA_DIR: directory },
        stdio: ['ignore', 'pipe', 'pipe'],
    });
    let output = '';
    processHandle.stderr.on('data', (data) => {
        output += data;
    });
    const deadline = Date.now() + 10000;
    while (Date.now() < deadline) {
        if (processHandle.exitCode !== null) throw new Error(output || 'Backend exited');
        try {
            const response = await fetch(`${origin}/api/bootstrap`, {
                signal: AbortSignal.timeout(500),
            });
            if (response.ok) {
                ({ token } = await response.json());
                return;
            }
        } catch {}
        await new Promise((resolve) => setTimeout(resolve, 50));
    }
    throw new Error('Backend did not start');
}
async function stopBackend() {
    if (!processHandle || processHandle.exitCode !== null) return;
    const child = processHandle;
    await new Promise((resolve) => {
        const timer = setTimeout(() => child.kill('SIGKILL'), 5000);
        child.once('exit', () => {
            clearTimeout(timer);
            resolve();
        });
        child.kill('SIGTERM');
    });
}
async function api(path, body, method = body === undefined ? 'GET' : 'POST', status = 200) {
    const response = await fetch(origin + path, {
        method,
        headers: { 'X-Openus-Token': token, 'Content-Type': 'application/json' },
        body: body === undefined ? undefined : JSON.stringify(body),
        signal: AbortSignal.timeout(20000),
    });
    const text = await response.text();
    assert.equal(response.status, status, text);
    assert.ok(
        !text.includes(credentials.password) && !text.includes(key),
        'API leaked a saved credential'
    );
    return JSON.parse(text);
}

let cleaned = false;
try {
    await startBackend();
    const first = {
        id: randomUUID(),
        name: 'Тест',
        host: '127.0.0.1',
        port: 22,
        username: 'test',
        auth: 'password',
    };
    const second = { ...first, id: randomUUID(), name: 'SSH key', auth: 'key' };
    let saved = await api('/api/profiles', { ...first, credentials });
    assert.equal(saved.hasCredentials, true);
    await api('/api/profiles', {
        ...second,
        credentials: { privateKey: key, passphrase: 'fixture-passphrase' },
    });
    saved.name = 'Изменённый профиль';
    await api('/api/profiles', saved);
    await api('/api/profiles/import', [first, second]);
    assert.equal((await api('/api/profiles')).profiles.length, 2);
    assert.equal((await api(`/api/profiles/${first.id}`)).name, saved.name);
    await stopBackend();
    await startBackend();
    const profiles = (await api('/api/profiles')).profiles;
    assert.equal(profiles.length, 2);
    assert.ok(profiles.every((profile) => profile.hasCredentials));
    for (const profile of profiles) {
        const session = await api(
            '/api/sessions',
            { profileId: profile.id, kind: 'ssh' },
            'POST',
            201
        );
        await api(`/api/sessions/${session.id}`, undefined, 'DELETE');
    }
    await api(`/api/profiles/${first.id}`, undefined, 'DELETE');
    assert.equal((await api('/api/profiles')).profiles.length, 1);
    await api(`/api/profiles/${second.id}`, undefined, 'DELETE');
    assert.equal((await api('/api/profiles')).profiles.length, 0);
    await api('/api/profiles', { ...first, port: 0 }, 'POST', 400);
    cleaned = true;
    console.log(
        'PASS profile API, metadata edits, idempotent import, process restart, stored password/key loading and deletion'
    );
} finally {
    if (processHandle?.exitCode === null) {
        try {
            for (const profile of (await api('/api/profiles')).profiles)
                await api(`/api/profiles/${profile.id}`, undefined, 'DELETE');
            cleaned = true;
        } catch {
            console.error(`Test data left for inspection: ${directory}`);
        }
    }
    await stopBackend();
    if (cleaned) await rm(directory, { recursive: true, force: true });
}
