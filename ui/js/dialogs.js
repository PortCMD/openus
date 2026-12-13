import { query, queryAll } from './dom.js';
let confirmQueue = Promise.resolve();

export function setAuthFields(form, auth) {
    query('.password-fields', form).hidden = auth !== 'password';
    query('.key-fields', form).hidden = auth !== 'key';
}
export function resetSecrets(form) {
    queryAll(
        'input[type="password"], input[type="text"][data-secret], input[type="file"]',
        form
    ).forEach((input) => {
        input.value = '';
        if (input.dataset.secret) input.type = 'password';
    });
    queryAll('.key-file-label', form).forEach((label) => {
        label.textContent = 'Выбрать приватный ключ';
    });
}

export function formError(form, error) {
    const el = query('.form-error', form);
    el.textContent = error?.message || error || '';
    el.hidden = !error;
}

export async function readSecret(form, auth, allowEmpty = false) {
    if (auth === 'password') {
        const password = form.elements.password.value;
        return allowEmpty && !password ? null : { password };
    }
    const file = form.elements.keyFile.files[0];
    if (!file) {
        if (allowEmpty) return null;
        throw new Error('Выберите файл приватного SSH-ключа.');
    }
    if (file.size > 128 * 1024) throw new Error('Размер ключа не должен превышать 128 КБ.');
    const privateKey = await file.text();
    if (!/-----BEGIN (?:OPENSSH |RSA |EC |DSA |ENCRYPTED )?PRIVATE KEY-----/.test(privateKey))
        throw new Error('Это не приватный ключ в формате OpenSSH или PEM.');
    return { privateKey, passphrase: form.elements.passphrase.value };
}

export function confirmAction({
    title,
    message,
    detail = '',
    action = 'Продолжить',
    danger = false,
    valid = () => true,
}) {
    const result = confirmQueue.then(() => {
        if (!valid()) return false;
        const dialog = query('#confirm-dialog');
        query('#confirm-title').textContent = title;
        query('#confirm-message').textContent = message;
        query('#confirm-detail').textContent = detail;
        query('#confirm-detail').hidden = !detail;
        query('#confirm-action').textContent = action;
        query('#confirm-action').className = `button ${danger ? 'danger' : 'primary'}`;
        dialog.returnValue = 'cancel';
        dialog.showModal();
        return new Promise((resolve) =>
            dialog.addEventListener('close', () => resolve(dialog.returnValue === 'confirm'), {
                once: true,
            })
        );
    });
    confirmQueue = result.catch(() => false);
    return result;
}
export function promptName(title, value = '') {
    const dialog = query('#prompt-dialog');
    const form = query('#prompt-form');
    if (dialog.open) return Promise.resolve(null);
    form.reset();
    formError(form, '');
    query('#prompt-title').textContent = title;
    form.elements.value.value = value;
    dialog.returnValue = 'cancel';
    dialog.showModal();
    form.elements.value.select();
    return new Promise((resolve) =>
        dialog.addEventListener(
            'close',
            () => resolve(dialog.returnValue === 'saved' ? form.elements.value.value.trim() : null),
            { once: true }
        )
    );
}

export function initializeDialogs() {
    queryAll('dialog').forEach((dialog) => {
        queryAll('.modal-close', dialog).forEach((button) =>
            button.addEventListener('click', () => dialog.close('cancel'))
        );
        let pointerOutside = false;
        dialog.addEventListener('pointerdown', (e) => {
            const r = dialog.getBoundingClientRect();
            pointerOutside =
                e.target === dialog &&
                (e.clientX < r.left ||
                    e.clientX > r.right ||
                    e.clientY < r.top ||
                    e.clientY > r.bottom);
        });
        dialog.addEventListener('click', (e) => {
            if (pointerOutside && e.target === dialog) dialog.close('cancel');
            pointerOutside = false;
        });
        dialog.addEventListener('close', () => {
            const form = query('form', dialog);
            if (form) {
                resetSecrets(form);
                if (query('.form-error', form)) formError(form, '');
            }
        });
    });
    queryAll('.show-password').forEach((button) =>
        button.addEventListener('click', () => {
            const input = query('input', button.parentElement);
            const show = input.type === 'password';
            input.type = show ? 'text' : 'password';
            input.dataset.secret = 'true';
            button.setAttribute('aria-label', show ? 'Скрыть пароль' : 'Показать пароль');
        })
    );
    queryAll('input[type="file"]').forEach((input) =>
        input.addEventListener('change', () => {
            query('.key-file-label', input.parentElement).textContent =
                input.files[0]?.name || 'Выбрать приватный ключ';
        })
    );
    query('#prompt-form').addEventListener('submit', (e) => {
        e.preventDefault();
        const value = e.currentTarget.elements.value.value.trim();
        if (!value || value === '.' || value === '..' || /[\/\0]/.test(value)) {
            formError(e.currentTarget, 'Введите имя без / и нулевых символов.');
            return;
        }
        query('#prompt-dialog').close('saved');
    });
}
