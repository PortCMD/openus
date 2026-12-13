import { query, queryAll, escapeHtml, createId } from './dom.js';
import { renderIcon } from './icons.js';
import { notify } from './notifications.js';
import { confirmAction, readSecret, resetSecrets, setAuthFields, formError } from './dialogs.js';
import { loadProfiles, saveProfile, deleteProfile } from './profile-api.js';
import { credentialsUpdated } from './credentials.js';
import { setHostIcon } from './host-icons.js';

export function initializeProfiles({ connectProfile }) {
    let profiles = [];
    let editingId = null;
    let menuHost = null;
    async function refreshProfiles() {
        query('#profiles-error').hidden = true;
        query('#empty-state').hidden = true;
        try {
            profiles = await loadProfiles();
            renderProfiles();
        } catch (error) {
            query('#empty-state').hidden = true;
            query('#profiles-error').hidden = false;
        }
    }
    function renderProfiles() {
        const searchText = query('#search').value.toLocaleLowerCase().trim();
        const visible = profiles.filter((profile) =>
            `${profile.name} ${profile.host} ${profile.username} ${profile.port}`
                .toLocaleLowerCase()
                .includes(searchText)
        );

        query('#empty-state').hidden = profiles.length > 0;
        query('#no-results').hidden = !profiles.length || visible.length > 0;
        query('#servers').replaceChildren(
            ...visible.map((profile) => {
                const card = document.createElement('div');
                card.className = 'host';
                card.tabIndex = 0;
                card.setAttribute('role', 'button');
                card.dataset.hostId = profile.id;
                card.setAttribute(
                    'aria-label',
                    `${profile.name}, ${profile.username}@${profile.host}:${profile.port}, подключиться по SSH`
                );
                card.innerHTML = /* HTML */ ` <img alt="" />
                    <div>
                        <span class="name">${escapeHtml(profile.name)}</span><br /><span
                            class="info"
                            >ssh, ${escapeHtml(profile.username)}</span
                        >
                    </div>
                    <button
                        class="icon-button host-menu"
                        aria-label="Действия с хостом ${escapeHtml(profile.name)}"
                    >
                        ${renderIcon('more')}
                    </button>`;
                setHostIcon(query('img', card), profile.os);
                card.addEventListener('click', (event) => {
                    if (event.target.closest('.host-menu')) {
                        const rect = event.target.closest('button').getBoundingClientRect();
                        showMenu(profile, rect.right, rect.bottom);
                    } else connectProfile(profile, 'ssh');
                });
                card.addEventListener('contextmenu', (event) => {
                    event.preventDefault();
                    showMenu(profile, event.clientX, event.clientY);
                });
                card.addEventListener('keydown', (event) => {
                    if (event.target !== card) return;
                    if (event.key === 'Enter' || event.key === ' ') {
                        event.preventDefault();
                        connectProfile(profile, 'ssh');
                    }
                    if (event.key === 'ContextMenu' || (event.shiftKey && event.key === 'F10')) {
                        event.preventDefault();
                        const bounds = card.getBoundingClientRect();
                        showMenu(profile, bounds.left + 20, bounds.top + 30);
                    }
                });
                return card;
            })
        );
    }
    function showMenu(profile, x, y) {
        const menu = query('#context-menu');
        menuHost = profile;
        query('#menu-name').textContent = profile.name;
        menu.hidden = false;
        menu.style.left = `${Math.max(8, Math.min(x, innerWidth - menu.offsetWidth - 8))}px`;
        menu.style.top = `${Math.max(8, Math.min(y, innerHeight - menu.offsetHeight - 8))}px`;
        query('button', menu).focus();
    }
    function hideMenu() {
        query('#context-menu').hidden = true;
    }
    query('#context-menu').addEventListener('click', async (event) => {
        const action = event.target.closest('[data-action]')?.dataset.action;
        const profile = menuHost;
        if (!action || !profile) return;
        hideMenu();
        if (action === 'ssh' || action === 'sftp') connectProfile(profile, action);
        if (action === 'edit') openHostDialog(profile);
        if (
            action === 'delete' &&
            (await confirmAction({
                title: 'Удалить профиль?',
                message: `«${profile.name}» будет удалён из списка. Открытые соединения продолжат работать.`,
                action: 'Удалить',
                danger: true,
            }))
        ) {
            try {
                await deleteProfile(profile.id);
                profiles = profiles.filter((candidate) => candidate.id !== profile.id);
                renderProfiles();
            } catch {
                notify('Не удалось сохранить список профилей.', true);
            }
        }
    });
    document.addEventListener('pointerdown', (event) => {
        if (!event.target.closest('#context-menu') && !event.target.closest('.host-menu'))
            hideMenu();
    });
    window.addEventListener('resize', hideMenu);
    query('#panel-home').addEventListener('scroll', hideMenu);
    query('#context-menu').addEventListener('keydown', (event) => {
        const buttons = queryAll('button', query('#context-menu'));
        const index = buttons.indexOf(document.activeElement);
        if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
            event.preventDefault();
            buttons[
                (index + (event.key === 'ArrowDown' ? 1 : -1) + buttons.length) % buttons.length
            ].focus();
        }
        if (event.key === 'Escape') {
            hideMenu();
            queryAll('[data-host-id]')
                .find((el) => el.dataset.hostId === menuHost?.id)
                ?.focus();
        }
        if (event.key === 'Tab') hideMenu();
    });

    function openHostDialog(profile = null) {
        hideMenu();
        const dialog = query('#add-window');
        const form = query('#host-form');
        form.reset();
        resetSecrets(form);
        formError(form, '');
        editingId = profile?.id || null;
        for (const field of ['name', 'host', 'port', 'username'])
            form.elements[field].value =
                profile?.[field] ?? { port: 22, username: 'root' }[field] ?? '';
        form.elements.auth.value = profile?.auth || 'password';
        setAuthFields(form, form.elements.auth.value);
        if (profile?.hasCredentials) {
            form.elements.password.placeholder = 'Сохранён; введите новый для замены';
            query('.key-file-label', form).textContent = 'Ключ сохранён · выбрать другой';
        } else {
            form.elements.password.placeholder = 'Пароль сервера';
        }
        query('#host-dialog-title').textContent = profile
            ? 'Редактирование профиля'
            : 'Создание профиля';
        query('#save-host').textContent = profile ? 'Сохранить' : 'Создать';
        dialog.showModal();
        form.elements.name.focus();
    }
    query('#host-form').addEventListener('change', (event) => {
        if (event.target.name === 'auth')
            setAuthFields(event.currentTarget, event.currentTarget.elements.auth.value);
    });
    query('#host-form').addEventListener('submit', async (event) => {
        event.preventDefault();
        const form = event.currentTarget;
        const button = query('[type="submit"]', form);
        button.disabled = true;
        try {
            const profileId = editingId;
            const auth = form.elements.auth.value;
            const profile = {
                id: editingId || createId(),
                name: form.elements.name.value.trim(),
                host: form.elements.host.value.trim().replace(/^\[|\]$/g, ''),
                port: Number(form.elements.port.value),
                username: form.elements.username.value.trim(),
                auth,
            };
            if (
                !profile.name ||
                !profile.host ||
                !profile.username ||
                /[\s\0]/.test(profile.host + profile.username)
            )
                throw new Error(
                    'Проверьте название, адрес и пользователя. В адресе и имени пользователя не должно быть пробелов.'
                );
            const secret = await readSecret(form, auth, true);
            if (!query('#add-window').open) return;
            const saved = await saveProfile({
                ...profile,
                ...(secret ? { credentials: secret } : {}),
            });
            if (secret) credentialsUpdated(saved.id);
            profiles = profileId
                ? profiles.map((candidate) => (candidate.id === profileId ? saved : candidate))
                : [...profiles, saved];
            renderProfiles();
            query('#add-window').close('saved');
        } catch (error) {
            formError(form, error);
        } finally {
            button.disabled = false;
        }
    });

    query('#search').addEventListener('input', renderProfiles);
    query('#new-host').addEventListener('click', () => openHostDialog());
    query('#profiles-retry').addEventListener('click', refreshProfiles);
    refreshProfiles();
    function updateOs(profile, os) {
        const saved = profiles.find((candidate) => candidate.id === profile.id);
        if (!saved || saved.host !== profile.host || saved.port !== profile.port) return;
        saved.os = os;
        const card = queryAll('[data-host-id]').find((card) => card.dataset.hostId === saved.id);
        if (card) setHostIcon(query('img', card), os);
    }
    return { openHostDialog, hideMenu, updateOs };
}
