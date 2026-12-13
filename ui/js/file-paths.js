export const join = (parent, name) => `${parent.replace(/\/$/, '')}/${name}`;
export const parentPath = (path) => path.replace(/\/+$/, '').replace(/\/[^/]*$/, '') || '/';
export const formatSize = (value) => {
    if (!value) return '0 Б';
    const unit = Math.min(Math.floor(Math.log(value) / Math.log(1024)), 4);
    return `${(value / 1024 ** unit).toLocaleString('ru-RU', { maximumFractionDigits: unit ? 1 : 0 })} ${['Б', 'КБ', 'МБ', 'ГБ', 'ТБ'][unit]}`;
};
