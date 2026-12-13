import { request } from './backend.js';

export async function rpc(tab, args, data, signal) {
    if (tab.closed || tab.state !== 'connected' || !tab.session)
        throw new Error('SFTP-соединение не установлено');
    const res = await request(`/api/sftp/${tab.session}`, {
        method: data === undefined ? 'POST' : 'PUT',
        body: data === undefined ? args : data,
        binary: data !== undefined,
        signal,
        headers: data === undefined ? {} : { 'X-Openus-Args': JSON.stringify(args) },
    });
    return args.op === 'read' ? res.arrayBuffer() : res.json();
}
