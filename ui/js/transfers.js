import { query, queryAll, escapeHtml, createId } from './dom.js';
import { renderIcon } from './icons.js';
import { notify } from './notifications.js';
import { join, formatSize } from './file-paths.js';
import { rpc } from './sftp-client.js';

function transfer(tab, name, direction) {
    const row = document.createElement('div');
    row.className = 'transfer';
    row.innerHTML = /* HTML */ `${renderIcon(direction)}<span class="transfer-name"
            >${escapeHtml(name)}</span
        ><progress max="100" value="0"></progress><span class="transfer-status">В очереди</span
        ><button class="icon-button" aria-label="Отменить передачу">${renderIcon('x')}</button>`;
    const list = query('.transfer-list', tab.panel);
    list.hidden = false;
    list.append(row);
    const job = { row, controller: new AbortController() };
    tab.jobs.add(job);
    query('button', row).addEventListener('click', () => job.controller.abort());
    job.update = (done, total) => {
        query('progress', row).value = total ? (done / total) * 100 : 100;
        query('.transfer-status', row).textContent =
            `${Math.round(total ? (done / total) * 100 : 100)}% · ${formatSize(done)}`;
    };
    job.finish = (error) => {
        tab.jobs.delete(job);
        query('button', row).remove();
        const status = query('.transfer-status', row);
        if (error) {
            status.textContent = job.controller.signal.aborted ? 'Отменено' : 'Ошибка';
            status.classList.add('failed');
            row.title = error.message;
            if (!job.controller.signal.aborted && !tab.closed)
                notify(`${name}: ${error.message}`, true);
        } else {
            status.textContent = 'Готово';
            query('progress', row).value = 100;
            setTimeout(() => {
                row.remove();
                if (!list.children.length) list.hidden = true;
            }, 5000);
        }
        const dismiss = document.createElement('button');
        dismiss.className = 'icon-button';
        dismiss.setAttribute('aria-label', 'Скрыть передачу');
        dismiss.innerHTML = renderIcon('x');
        dismiss.onclick = () => {
            row.remove();
            if (!list.children.length) list.hidden = true;
        };
        row.append(dismiss);
        const finished = queryAll('.transfer', list).filter(
            (el) => ![...tab.jobs].some((item) => item.row === el)
        );
        finished.slice(0, -20).forEach((el) => el.remove());
    };
    return job;
}
export function queueUploads(tab, files) {
    if (tab.state !== 'connected' || !tab.path) {
        notify('Дождитесь подключения к SFTP.', true);
        return;
    }
    const destination = tab.path;
    for (const file of files) {
        const job = transfer(tab, file.name, 'upload');
        tab.uploadQueue = tab.uploadQueue
            .catch(() => {})
            .then(async () => {
                let upload = createId();
                try {
                    job.controller.signal.throwIfAborted();
                    if (
                        !file.name ||
                        file.name === '.' ||
                        file.name === '..' ||
                        /[\/\0]/.test(file.name)
                    )
                        throw new Error('Недопустимое имя файла');
                    await rpc(
                        tab,
                        {
                            op: 'upload-begin',
                            upload,
                            path: join(destination, file.name),
                            size: file.size,
                        },
                        undefined,
                        job.controller.signal
                    );
                    for (let offset = 0; offset < file.size; offset += 256 * 1024) {
                        job.controller.signal.throwIfAborted();
                        const chunk = await file.slice(offset, offset + 256 * 1024).arrayBuffer();
                        await rpc(
                            tab,
                            { op: 'upload-write', upload, offset },
                            chunk,
                            job.controller.signal
                        );
                        job.update(Math.min(offset + chunk.byteLength, file.size), file.size);
                    }
                    await rpc(
                        tab,
                        { op: 'upload-finish', upload },
                        undefined,
                        job.controller.signal
                    );
                    upload = null;
                    job.finish();
                    if (!tab.closed && tab.path === destination) tab.refreshDirectory(destination);
                } catch (error) {
                    if (upload && !tab.closed)
                        await rpc(tab, { op: 'upload-cancel', upload }).catch(() => {});
                    job.finish(error);
                }
            });
    }
}
export async function downloadFile(tab, entry, path) {
    if (entry.size > 256 * 1024 * 1024) {
        notify('Скачивание через WebView пока ограничено 256 МБ на файл.', true);
        return;
    }
    const job = transfer(tab, entry.name, 'download');
    const chunks = [];
    try {
        let offset = 0;
        while (offset < entry.size) {
            job.controller.signal.throwIfAborted();
            const chunk = await rpc(
                tab,
                {
                    op: 'read',
                    path,
                    offset,
                    length: Math.min(256 * 1024, entry.size - offset),
                },
                undefined,
                job.controller.signal
            );
            if (!chunk.byteLength) throw new Error('Файл изменился или передан не полностью');
            chunks.push(chunk);
            offset += chunk.byteLength;
            job.update(offset, entry.size);
        }
        job.controller.signal.throwIfAborted();
        const url = URL.createObjectURL(new Blob(chunks));
        const link = document.createElement('a');
        link.href = url;
        link.download = entry.name;
        document.body.append(link);
        link.click();
        link.remove();
        setTimeout(() => URL.revokeObjectURL(url), 60000);
        job.finish();
    } catch (error) {
        job.finish(error);
    }
}
