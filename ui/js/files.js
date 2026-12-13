import { query, queryAll, escapeHtml } from './dom.js';
import { renderIcon } from './icons.js';
import { notify } from './notifications.js';
import { confirmAction, promptName } from './dialogs.js';
import { join, parentPath, formatSize } from './file-paths.js';
import { rpc } from './sftp-client.js';
import { queueUploads, downloadFile } from './transfers.js';

export function filePlaceholder(tab, message) {
    const el = query('.file-placeholder', tab.panel);
    el.hidden = false;
    el.textContent = message;
    query('.file-table', tab.panel).hidden = true;
}
export function buildFiles(tab) {
    tab.refreshDirectory = (path) => navigate(tab, path);
    const area = document.createElement('div');
    area.className = 'file-toolbar';
    area.innerHTML = /* HTML */ `<button
            class="icon-button file-up"
            title="На уровень выше"
            aria-label="На уровень выше"
        >
            ${renderIcon('up')}</button
        ><button class="icon-button file-refresh" title="Обновить" aria-label="Обновить">
            ${renderIcon('refresh')}</button
        ><input
            class="file-path"
            aria-label="Путь на сервере"
            value="~"
            spellcheck="false"
        /><button class="button secondary file-mkdir" title="Новая папка">
            ${renderIcon('folder')}Новая папка</button
        ><button class="button primary file-upload" title="Загрузить файлы">
            ${renderIcon('upload')}Загрузить файлы</button
        ><input class="file-picker" type="file" multiple hidden />`;
    tab.panel.append(area);
    const view = document.createElement('div');
    view.className = 'file-view';
    view.innerHTML = /* HTML */ `<table class="file-table" hidden>
            <thead>
                <tr>
                    <th>ИМЯ</th>
                    <th>РАЗМЕР</th>
                    <th>ИЗМЕНЁН</th>
                    <th>ДЕЙСТВИЯ</th>
                </tr>
            </thead>
            <tbody></tbody>
        </table>
        <div class="file-placeholder">
            <span class="loading-spinner" aria-label="Загрузка"></span>
        </div>
        <div class="drop-overlay" hidden>${renderIcon('upload')}Отпустите файлы для загрузки</div>`;
    tab.panel.append(view);
    const transfers = document.createElement('div');
    transfers.className = 'transfer-list';
    transfers.hidden = true;
    tab.panel.append(transfers);
    query('.file-up', area).addEventListener('click', () =>
        navigate(tab, parentPath(tab.path || '/'))
    );
    query('.file-refresh', area).addEventListener('click', () => navigate(tab, tab.path || '.'));
    query('.file-path', area).addEventListener('keydown', (e) => {
        if (e.key === 'Enter') {
            e.preventDefault();
            navigate(tab, e.target.value.trim() || '.');
        }
    });
    query('.file-mkdir', area).addEventListener('click', async () => {
        const name = await promptName('Новая папка');
        if (name) fileOperation(tab, { op: 'mkdir', path: join(tab.path, name) });
    });
    query('.file-upload', area).addEventListener('click', () =>
        query('.file-picker', area).click()
    );
    query('.file-picker', area).addEventListener('change', (e) => {
        queueUploads(tab, [...e.target.files]);
        e.target.value = '';
    });
    let dragDepth = 0;
    view.addEventListener('dragenter', (e) => {
        e.preventDefault();
        if (e.dataTransfer.types.includes('Files') && tab.state === 'connected') {
            dragDepth++;
            query('.drop-overlay', view).hidden = false;
        }
    });
    view.addEventListener('dragover', (e) => {
        e.preventDefault();
        if (e.dataTransfer.types.includes('Files'))
            e.dataTransfer.dropEffect = tab.state === 'connected' ? 'copy' : 'none';
    });
    view.addEventListener('dragleave', (e) => {
        e.preventDefault();
        if (--dragDepth <= 0) {
            dragDepth = 0;
            query('.drop-overlay', view).hidden = true;
        }
    });
    view.addEventListener('drop', (e) => {
        e.preventDefault();
        dragDepth = 0;
        query('.drop-overlay', view).hidden = true;
        if (!e.dataTransfer.files.length) return;
        const items = [...e.dataTransfer.items].filter((item) => item.kind === 'file');
        const files = items.length
            ? items
                  .filter((item) => {
                      if (item.webkitGetAsEntry?.()?.isDirectory) {
                          notify(
                              'Перетаскивайте отдельные файлы. Загрузка папок пока не поддерживается.',
                              true
                          );
                          return false;
                      }
                      return true;
                  })
                  .map((item) => item.getAsFile())
                  .filter(Boolean)
            : [...e.dataTransfer.files];
        queueUploads(tab, files);
    });
}
export async function navigate(tab, path) {
    const generation = (tab.navigation || 0) + 1;
    tab.navigation = generation;
    const old = tab.path;
    filePlaceholder(tab, '');
    query('.file-placeholder', tab.panel).classList.add('loading');
    try {
        const result = await rpc(tab, { op: 'list', path });
        if (tab.closed || generation !== tab.navigation) return;
        query('.file-placeholder', tab.panel).classList.remove('loading');
        tab.path = result.path;
        tab.entries = result.entries;
        query('.file-path', tab.panel).value = tab.path;
        renderFiles(tab);
    } catch (error) {
        if (!tab.closed && generation === tab.navigation) {
            query('.file-placeholder', tab.panel).classList.remove('loading');
            if (old && tab.entries) {
                query('.file-path', tab.panel).value = old;
                renderFiles(tab);
            } else filePlaceholder(tab, error.message);
            notify(error.message, true);
        }
    }
}
function renderFiles(tab) {
    const table = query('.file-table', tab.panel);
    const tbody = query('tbody', table);
    table.hidden = false;
    const entries = [...tab.entries].sort(
        (a, b) =>
            Number(b.directory) - Number(a.directory) ||
            a.name.localeCompare(b.name, 'ru', { numeric: true })
    );
    query('.file-placeholder', tab.panel).hidden = entries.length > 0;
    if (!entries.length) query('.file-placeholder', tab.panel).textContent = 'Папка пуста';
    tbody.replaceChildren(
        ...entries.map((entry) => {
            const row = document.createElement('tr');
            row.tabIndex = 0;
            row.draggable = true;
            row.innerHTML = /* HTML */ `<td>
                    <div class="file-name${entry.directory ? ' directory' : ''}">
                        ${renderIcon(
                            entry.directory ? 'folder' : entry.symlink ? 'link' : 'file'
                        )}<span>${escapeHtml(entry.name)}</span>
                    </div>
                </td>
                <td>${entry.directory ? '—' : formatSize(entry.size)}</td>
                <td>
                    ${entry.modified
                        ? escapeHtml(
                              new Date(entry.modified * 1000).toLocaleString('ru-RU', {
                                  dateStyle: 'short',
                                  timeStyle: 'short',
                              })
                          )
                        : '—'}
                </td>
                <td>
                    <div class="file-actions">
                        <button
                            class="icon-button file-open"
                            title="${entry.directory ? 'Открыть' : 'Скачать'}"
                            aria-label="${entry.directory
                                ? 'Открыть папку'
                                : 'Скачать файл'} ${escapeHtml(entry.name)}"
                        >
                            ${renderIcon(entry.directory ? 'arrow-right' : 'download')}</button
                        ><button
                            class="icon-button file-rename"
                            title="Переименовать"
                            aria-label="Переименовать ${escapeHtml(entry.name)}"
                        >
                            ${renderIcon('edit')}</button
                        ><button
                            class="icon-button file-remove"
                            title="Удалить"
                            aria-label="Удалить ${escapeHtml(entry.name)}"
                        >
                            ${renderIcon('trash')}
                        </button>
                    </div>
                </td>`;
            const path = join(tab.path, entry.name);
            const open = () =>
                entry.directory ? navigate(tab, path) : downloadFile(tab, entry, path);
            row.addEventListener('dblclick', (e) => {
                if (!e.target.closest('button')) open();
            });
            row.addEventListener('click', (e) => {
                if (!e.target.closest('button')) {
                    queryAll('.selected', tbody).forEach((el) => el.classList.remove('selected'));
                    row.classList.add('selected');
                }
            });
            row.addEventListener('keydown', (e) => {
                if (e.key === 'Enter' && e.target === row) open();
            });
            query('.file-open', row).addEventListener('click', open);
            query('.file-rename', row).addEventListener('click', async () => {
                const name = await promptName('Переименовать', entry.name);
                if (name && name !== entry.name)
                    fileOperation(tab, {
                        op: 'rename',
                        path,
                        target: join(tab.path, name),
                    });
            });
            query('.file-remove', row).addEventListener('click', async () => {
                if (
                    await confirmAction({
                        title: entry.symlink
                            ? 'Удалить ссылку?'
                            : entry.directory
                              ? 'Удалить папку?'
                              : 'Удалить файл?',
                        message: `«${entry.name}» будет удалён с сервера.${entry.symlink ? ' Объект, на который ведёт ссылка, останется.' : entry.directory ? ' Папка должна быть пустой.' : ''} Это действие нельзя отменить.`,
                        action: 'Удалить',
                        danger: true,
                    })
                )
                    fileOperation(tab, {
                        op: 'remove',
                        path,
                        directory: entry.directory && !entry.symlink,
                    });
            });
            row.addEventListener('dragstart', (e) => {
                e.dataTransfer.setData(
                    'application/x-openus-remote',
                    JSON.stringify({ tab: tab.id, path })
                );
                e.dataTransfer.effectAllowed = 'move';
            });
            if (entry.directory) {
                row.addEventListener('dragover', (e) => {
                    if (e.dataTransfer.types.includes('application/x-openus-remote')) {
                        e.preventDefault();
                        e.stopPropagation();
                        row.classList.add('drop-target');
                        e.dataTransfer.dropEffect = 'move';
                    }
                });
                row.addEventListener('dragleave', () => row.classList.remove('drop-target'));
                row.addEventListener('drop', (e) => {
                    row.classList.remove('drop-target');
                    const raw = e.dataTransfer.getData('application/x-openus-remote');
                    if (!raw) return;
                    e.preventDefault();
                    e.stopPropagation();
                    try {
                        const from = JSON.parse(raw);
                        if (
                            from.tab !== tab.id ||
                            from.path === path ||
                            path.startsWith(from.path + '/')
                        )
                            return;
                        fileOperation(tab, {
                            op: 'rename',
                            path: from.path,
                            target: join(path, from.path.split('/').pop()),
                        });
                    } catch {}
                });
            }
            return row;
        })
    );
}
async function fileOperation(tab, args) {
    try {
        await rpc(tab, args);
        if (!tab.closed) await navigate(tab, tab.path);
    } catch (error) {
        notify(error.message, true);
    }
}
