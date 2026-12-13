import { notify } from './notifications.js';

export function initializeTerminal(tab, send) {
    const panel = tab.panel;

    const container = document.createElement('div');
    container.className = 'terminal-container';
    panel.append(container);
    tab.terminal = new Terminal({
        cursorBlink: true,
        fontFamily: '"SFMono-Regular", Menlo, Consolas, monospace',
        fontSize: 13,
        lineHeight: 1.35,
        scrollback: 10000,
        allowTransparency: false,
        theme: {
            background: '#191a2d',
            foreground: '#d5d9ec',
            cursor: '#2293fd',
            selectionBackground: '#2293fd44',
            black: '#222437',
            red: '#f08799',
            green: '#86cfb0',
            yellow: '#e9cb8b',
            blue: '#8faeea',
            magenta: '#bfa2ed',
            cyan: '#89c7d7',
            white: '#e5e6f4',
            brightBlack: '#6f7898',
        },
    });
    tab.fit = new FitAddon.FitAddon();
    tab.terminal.loadAddon(tab.fit);
    tab.terminal.open(container);
    tab.terminal.onData((data) => {
        if (tab.state !== 'connected') return;
        for (let offset = 0; offset < data.length; ) {
            if (tab.socket?.bufferedAmount > 1024 * 1024) {
                notify('Дождитесь отправки ввода в терминал.', true);
                break;
            }
            let end = Math.min(offset + 8192, data.length);
            if (end < data.length && /[\uD800-\uDBFF]/.test(data[end - 1])) end--;
            send(tab, { type: 'input', data: data.slice(offset, end) });
            offset = end;
        }
    });
    tab.terminal.onResize(({ cols, rows }) => {
        if (tab.state === 'connected') send(tab, { type: 'resize', cols, rows });
    });
    tab.observer = new ResizeObserver(() => {
        if (!panel.hidden && container.clientWidth > 0 && container.clientHeight > 0) tab.fit.fit();
    });
    tab.observer.observe(container);
}
