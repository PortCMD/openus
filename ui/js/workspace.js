import { query, queryAll, escapeHtml, createId } from './dom.js';
import { renderIcon } from './icons.js';
import { notify } from './notifications.js';
import { fetchProfile } from './profile-api.js';
import { getCredentials } from './credentials.js';
import { confirmAction } from './dialogs.js';
import { buildFiles } from './files.js';
import { initializeTerminal } from './terminal.js';
import { createConnectionManager } from './connection.js';
import { setHostIcon } from './host-icons.js';

export function initializeWorkspace({ onProfileOs }) {
    const tabs = new Map();
    let activeTab = 'home';
    const { send, cleanupTransport, startConnection } = createConnectionManager({
        setState,
        selectTab,
        updateOs,
    });
    function updateOs(profile, os) {
        for (const tab of tabs.values()) {
            if (
                tab.profile.id === profile.id &&
                tab.profile.host === profile.host &&
                tab.profile.port === profile.port
            ) {
                tab.profile.os = os;
                setHostIcon(query('img', tab.element), os);
            }
        }
        onProfileOs(profile, os);
    }
    function selectTab(id) {
        if (id !== 'home' && !tabs.has(id)) return;
        activeTab = id;
        query('#context-menu').hidden = true;
        // Switch by visibility only: these exact panels, xterm instances and sockets stay alive.
        for (const panel of query('#panels').children) panel.hidden = panel.id !== `panel-${id}`;
        for (const button of query('#tabs').children) {
            const active = button.dataset.tab === id;
            button.classList.toggle('active', active);
            button.setAttribute('aria-selected', String(active));
            button.tabIndex = active ? 0 : -1;
        }
        const tab = tabs.get(id);
        tab?.element.scrollIntoView({ block: 'nearest', inline: 'nearest' });
        if (tab?.terminal)
            requestAnimationFrame(() => {
                if (!tab.closed && !tab.panel.hidden) {
                    tab.fit.fit();
                    tab.terminal.focus();
                }
            });
    }
    function setState(tab, state, message = '') {
        tab.state = state;
        const needsAction = state === 'failed' || state === 'closed';
        const notice = query('.session-notice', tab.panel);
        notice.hidden = !needsAction;
        query('.session-message', notice).textContent = needsAction ? message : '';
        const indicator = query('.session-dot', tab.element);
        indicator.className = `session-dot ${state}`;
        indicator.hidden = state === 'connected';
        tab.element.title = state === 'connecting' ? 'Подключение…' : needsAction ? message : '';
        tab.panel.classList.toggle('disconnected', state !== 'connected');
        if (tab.kind === 'sftp') {
            queryAll(
                '.file-toolbar button, .file-toolbar input, .file-actions button',
                tab.panel
            ).forEach((element) => {
                element.disabled = state !== 'connected';
            });
        }
    }

    async function connectProfile(profile, kind) {
        try {
            if (kind === 'ssh' && (!globalThis.Terminal || !globalThis.FitAddon)) {
                throw new Error('Не удалось загрузить терминал. Перезапустите приложение.');
            }
            const currentProfile = await fetchProfile(profile.id);
            const secret = await getCredentials(currentProfile);
            if (!secret) return;
            const tab = createTab(currentProfile, kind);
            startConnection(tab);
        } catch (error) {
            notify(error.message, true);
        }
    }
    function createTab(profile, kind) {
        const id = createId();
        const element = document.createElement('div');
        const panel = document.createElement('section');
        element.className = 'tab';
        element.dataset.tab = id;
        element.id = `tab-${id}`;
        element.setAttribute('role', 'tab');
        element.setAttribute('aria-controls', `panel-${id}`);
        element.tabIndex = -1;
        element.innerHTML = /* HTML */ `<img alt="" /><span
                class="session-dot"
            ></span
            ><span class="tab-name"
                >${escapeHtml(profile.name)}${kind === 'sftp' ? ' · SFTP' : ''}</span
            ><button
                class="close-tab icon-button"
                aria-label="Закрыть вкладку ${escapeHtml(profile.name)}"
            >
                ${renderIcon('x')}
            </button>`;
        setHostIcon(query('img', element), profile.os);
        panel.className = 'panel session-panel';
        panel.id = `panel-${id}`;
        panel.setAttribute('role', 'tabpanel');
        panel.setAttribute('aria-labelledby', element.id);
        panel.hidden = true;
        panel.innerHTML = /* HTML */ ` <div class="session-notice" role="alert" hidden>
            <span class="session-message"></span>
            <button class="button secondary reconnect">
                ${renderIcon('refresh')}Подключиться снова
            </button>
        </div>`;
        const tab = {
            id,
            element,
            panel,
            profile: { ...profile },
            kind,
            state: 'connecting',
            closed: false,
            generation: 0,
            jobs: new Set(),
            uploadQueue: Promise.resolve(),
        };
        tabs.set(id, tab);
        query('#tabs').append(element);
        query('#panels').append(panel);
        element.addEventListener('click', (e) =>
            e.target.closest('.close-tab') ? closeTab(tab) : selectTab(id)
        );
        element.addEventListener('auxclick', (e) => {
            if (e.button === 1) {
                e.preventDefault();
                closeTab(tab);
            }
        });
        element.addEventListener('keydown', (e) => {
            if ((e.key === 'Enter' || e.key === ' ') && e.target === element) {
                e.preventDefault();
                selectTab(id);
            }
        });
        query('.reconnect', panel).addEventListener('click', async () => {
            if (tab.state === 'connecting') return;
            try {
                const profile = await fetchProfile(tab.profile.id);
                const secret = await getCredentials(profile);
                if (!secret || tab.closed) return;
                tab.profile = profile;
                query('.tab-name', tab.element).textContent =
                    profile.name + (kind === 'sftp' ? ' · SFTP' : '');
                startConnection(tab);
            } catch (error) {
                setState(tab, 'failed', error.message);
            }
        });
        if (kind === 'ssh') initializeTerminal(tab, send);
        else buildFiles(tab);
        selectTab(id);
        setState(tab, 'connecting', 'Подключение…');
        return tab;
    }

    async function closeTab(tab) {
        if (tab.closed) return;
        if (
            tab.jobs.size &&
            !(await confirmAction({
                title: 'Остановить передачу файлов?',
                message: 'Незавершённые загрузки будут отменены при закрытии вкладки.',
                action: 'Остановить и закрыть',
                danger: true,
            }))
        )
            return;
        if (tab.closed) return;
        const order = [...tabs.keys()];
        const index = order.indexOf(tab.id);
        tab.closed = true;
        tab.generation++;
        cleanupTransport(tab);
        tab.observer?.disconnect();
        tab.terminal?.dispose();
        tabs.delete(tab.id);
        // Removing a panel is only allowed when its tab is explicitly closed, never on a switch.
        tab.element.remove();
        tab.panel.remove();
        if (activeTab === tab.id) selectTab(order[index - 1] || order[index + 1] || 'home');
    }

    query('#tabs').addEventListener('keydown', (e) => {
        if (
            !['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key) ||
            !e.target.closest('[role="tab"]')
        )
            return;
        e.preventDefault();
        const ids = ['home', ...tabs.keys()];
        const i = ids.indexOf(activeTab);
        const id =
            e.key === 'Home'
                ? 'home'
                : e.key === 'End'
                  ? ids.at(-1)
                  : ids[(i + (e.key === 'ArrowRight' ? 1 : -1) + ids.length) % ids.length];
        selectTab(id);
        query(`[data-tab="${id}"]`).focus();
    });
    document.addEventListener('keydown', (e) => {
        if (e.key === 'Escape') query('#context-menu').hidden = true;
        if (queryAll('dialog[open]').length) return;
        if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'k') {
            e.preventDefault();
            selectTab('home');
            query('#search').focus();
        }
        if (
            (e.metaKey || (e.ctrlKey && e.shiftKey)) &&
            e.key.toLowerCase() === 'w' &&
            activeTab !== 'home'
        ) {
            e.preventDefault();
            closeTab(tabs.get(activeTab));
        }
        if (e.ctrlKey && e.key === 'Tab') {
            e.preventDefault();
            const ids = ['home', ...tabs.keys()];
            const i = ids.indexOf(activeTab);
            selectTab(ids[(i + (e.shiftKey ? -1 : 1) + ids.length) % ids.length]);
        }
    });

    query('#tab-home').addEventListener('click', () => selectTab('home'));
    selectTab('home');
    return {
        connectProfile,
        dispose() {
            tabs.forEach((tab) => {
                tab.closed = true;
                cleanupTransport(tab);
                tab.observer?.disconnect();
                tab.terminal?.dispose();
            });
        },
    };
}
