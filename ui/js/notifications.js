import { query } from './dom.js';

export function notify(message, error = false) {
    const el = document.createElement('div');
    el.className = `toast${error ? ' error' : ''}`;
    el.textContent = message;
    query('#toasts').append(el);
    setTimeout(() => el.remove(), 6000);
}
