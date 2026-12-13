import { request } from './backend.js';

const LEGACY_STORAGE = 'openus.profiles.v1';

export async function loadProfiles() {
    let response = await request('/api/profiles');
    let data = await response.json();
    let saved;
    try {
        saved = localStorage.getItem(LEGACY_STORAGE);
    } catch {
        return data.profiles;
    }
    if (saved) {
        let legacy;
        try {
            legacy = JSON.parse(saved);
        } catch {
            return data.profiles;
        }
        if (!Array.isArray(legacy)) return data.profiles;
        const valid = legacy.filter(
            (profile) =>
                profile &&
                typeof profile.id === 'string' &&
                ['name', 'host', 'username'].every((field) => typeof profile[field] === 'string') &&
                Number.isInteger(profile.port) &&
                ['password', 'key'].includes(profile.auth)
        );
        const profiles = valid.map(({ id, name, host, port, username, auth }) => ({
            id,
            name,
            host,
            port,
            username,
            auth,
        }));
        response = await request('/api/profiles/import', { method: 'POST', body: profiles });
        data = await response.json();
        // Remove the old copy only after the backend has committed the migration.
        if (valid.length === legacy.length) {
            try {
                localStorage.removeItem(LEGACY_STORAGE);
            } catch {}
        }
    }
    return data.profiles;
}

export async function fetchProfile(id) {
    return (await request(`/api/profiles/${encodeURIComponent(id)}`)).json();
}

export async function saveProfile(profile) {
    return (await request('/api/profiles', { method: 'POST', body: profile })).json();
}

export async function deleteProfile(id) {
    await request(`/api/profiles/${encodeURIComponent(id)}`, { method: 'DELETE' });
}

export async function saveCredentials(id, credentials) {
    return (
        await request(`/api/profiles/${encodeURIComponent(id)}/credentials`, {
            method: 'POST',
            body: credentials,
        })
    ).json();
}
