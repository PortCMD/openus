let token = '';
let bootstrap = null;
export let backendOnline = false;

export async function checkBackend() {
    if (bootstrap) return bootstrap;
    bootstrap = (async () => {
        try {
            const response = await fetch('/api/bootstrap', {
                signal: AbortSignal.timeout(4000),
                cache: 'no-store',
            });
            if (!response.ok) throw new Error();
            const data = await response.json();
            if (!data.token) throw new Error();
            token = data.token;
            backendOnline = true;
        } catch {
            token = '';
            backendOnline = false;
        }
        return backendOnline;
    })();
    try {
        return await bootstrap;
    } finally {
        bootstrap = null;
    }
}

export async function request(path, { body, binary, signal, ...options } = {}) {
    if (!token && !(await checkBackend())) {
        throw new Error('Не удалось связаться с Openus. Перезапустите приложение.');
    }
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(new Error('Время ожидания истекло')), 30000);
    const abort = () => controller.abort(signal.reason);
    if (signal?.aborted) abort();
    else signal?.addEventListener('abort', abort, { once: true });
    try {
        const perform = () => {
            const headers = { 'X-Openus-Token': token, ...options.headers };
            if (body !== undefined)
                headers['Content-Type'] = binary ? 'application/octet-stream' : 'application/json';
            return fetch(path, {
                ...options,
                headers,
                body: body === undefined ? undefined : binary ? body : JSON.stringify(body),
                signal: controller.signal,
            });
        };
        let response = await perform();
        // A restarted backend has a new token. A rejected request has no side effects.
        if (response.status === 403 && (await checkBackend())) response = await perform();
        if (!response.ok) {
            const data = await response.json().catch(() => ({}));
            const error = new Error(
                data.error || 'Не удалось выполнить действие. Повторите попытку.'
            );
            error.code = data.code || response.status;
            throw error;
        }
        return response;
    } finally {
        clearTimeout(timer);
        signal?.removeEventListener('abort', abort);
    }
}

export function websocketUrl(id) {
    const protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
    return `${protocol}//${location.host}/ws/${id}?token=${encodeURIComponent(token)}`;
}
