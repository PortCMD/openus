import { query } from './dom.js';
import { readSecret, resetSecrets, setAuthFields, formError } from './dialogs.js';
import { saveCredentials } from './profile-api.js';

const needsAuthentication = new Set();
let authRequest = null;

export function getCredentials(profile) {
    if (profile.hasCredentials && !needsAuthentication.has(profile.id)) return Promise.resolve({});
    if (query('#auth-dialog').open) return Promise.resolve(null);
    const form = query('#auth-form');
    form.reset();
    resetSecrets(form);
    formError(form, '');
    setAuthFields(form, profile.auth);
    query('#auth-target').textContent =
        `${profile.name} · ${profile.username}@${profile.host}:${profile.port}`;
    query('#auth-dialog').showModal();
    return new Promise((resolve) => {
        authRequest = { profile, resolve };
    });
}

export function forgetCredentials(id) {
    // Ask for replacement after an authentication error; retain the stored value until replaced.
    needsAuthentication.add(id);
}

export function clearCredentials() {
    needsAuthentication.clear();
}
export function credentialsUpdated(id) {
    needsAuthentication.delete(id);
}

export function initializeCredentials() {
    query('#auth-dialog').addEventListener('close', () => {
        if (authRequest) {
            authRequest.resolve(null);
            authRequest = null;
        }
    });
    query('#auth-form').addEventListener('submit', async (event) => {
        event.preventDefault();
        if (!authRequest) return;
        const form = event.currentTarget;
        const pending = authRequest;
        const button = query('[type="submit"]', form);
        button.disabled = true;
        try {
            const secret = await readSecret(form, pending.profile.auth);
            if (authRequest !== pending || !query('#auth-dialog').open) return;
            const saved = await saveCredentials(pending.profile.id, secret);
            if (authRequest !== pending || !query('#auth-dialog').open) return;
            Object.assign(pending.profile, saved);
            needsAuthentication.delete(saved.id);
            authRequest = null;
            query('#auth-dialog').close('connected');
            pending.resolve({});
        } catch (error) {
            formError(form, error);
        } finally {
            button.disabled = false;
        }
    });
}
