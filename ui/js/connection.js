import { request, websocketUrl } from './backend.js';
import { forgetCredentials } from './credentials.js';
import { confirmAction } from './dialogs.js';
import { notify } from './notifications.js';
import { navigate } from './files.js';

export function createConnectionManager({ setState, selectTab, updateOs }) {
    function send(tab, data) {
        if (tab.socket?.readyState === WebSocket.OPEN) tab.socket.send(JSON.stringify(data));
    }
    function cleanupTransport(tab) {
        clearInterval(tab.poll);
        clearTimeout(tab.connectionTimer);
        if (tab.socket) {
            tab.socket.onopen = null;
            tab.socket.onclose = null;
            tab.socket.onmessage = null;
            tab.socket.onerror = null;
            tab.socket.close();
            tab.socket = null;
        }
        if (tab.session) {
            request(`/api/sessions/${tab.session}`, { method: 'DELETE' }).catch(() => {});
            tab.session = null;
        }
        tab.jobs.forEach((job) => job.controller.abort());
    }
    async function startConnection(tab) {
        cleanupTransport(tab);
        const generation = ++tab.generation;
        const current = () => !tab.closed && tab.generation === generation;
        const fail = (message, code) => {
            if (!current() || ['failed', 'closed'].includes(tab.state)) return;
            if (code === 'authentication_failed' || code === 'credentials_required')
                forgetCredentials(tab.profile.id);
            setState(tab, 'failed', message);
            cleanupTransport(tab);
        };
        setState(tab, 'connecting');
        try {
            const response = await request('/api/sessions', {
                method: 'POST',
                body: {
                    profileId: tab.profile.id,
                    kind: tab.kind,
                    cols: tab.terminal?.cols || 100,
                    rows: tab.terminal?.rows || 30,
                },
            });
            const { id } = await response.json();
            if (!current()) {
                request(`/api/sessions/${id}`, { method: 'DELETE' }).catch(() => {});
                return;
            }
            tab.session = id;
            const socket = new WebSocket(websocketUrl(id));
            tab.socket = socket;
            tab.connectionTimer = setTimeout(() => fail('Сервер не ответил вовремя.'), 150000);
            socket.onopen = () => {
                if (!current()) return socket.close();
                send(tab, { type: 'poll' });
                tab.poll = setInterval(() => send(tab, { type: 'poll' }), 50);
            };
            socket.onmessage = async (message) => {
                if (!current()) return;
                let event;
                try {
                    event = JSON.parse(message.data);
                } catch {
                    fail('Не удалось прочитать ответ сервера.');
                    return;
                }
                switch (event.type) {
                    case 'os':
                        updateOs(tab.profile, event.os);
                        break;
                    case 'output':
                        tab.terminal?.write(
                            Uint8Array.from(atob(event.data), (character) =>
                                character.charCodeAt(0)
                            )
                        );
                        break;
                    case 'hostkey': {
                        selectTab(tab.id);
                        const trusted = await confirmAction({
                            title: 'Доверять этому серверу?',
                            message: `Первое подключение к ${event.host}. Сверьте отпечаток ключа с администратором сервера.`,
                            detail: event.fingerprint,
                            action: 'Доверять и подключиться',
                            valid: current,
                        });
                        if (!current()) return;
                        if (trusted) send(tab, { type: 'trust', fingerprint: event.fingerprint });
                        else {
                            setState(tab, 'closed', 'Подключение отменено');
                            cleanupTransport(tab);
                        }
                        break;
                    }
                    case 'ready':
                        clearTimeout(tab.connectionTimer);
                        setState(tab, 'connected');
                        if (tab.kind === 'sftp') navigate(tab, '.');
                        else {
                            if (!tab.panel.hidden) {
                                tab.fit.fit();
                                tab.terminal.focus();
                            }
                            send(tab, {
                                type: 'resize',
                                cols: tab.terminal.cols,
                                rows: tab.terminal.rows,
                            });
                        }
                        break;
                    case 'error':
                        fail(event.message, event.code);
                        break;
                    case 'warning':
                        notify(event.message, true);
                        break;
                    case 'exit':
                        setState(tab, 'closed', 'Сеанс завершён');
                        cleanupTransport(tab);
                        break;
                }
            };
            socket.onerror = () => fail('Соединение прервано. Попробуйте подключиться снова.');
            socket.onclose = () => fail('Соединение закрыто.');
        } catch (error) {
            fail(error.message, error.code);
        }
    }
    return { send, cleanupTransport, startConnection };
}
