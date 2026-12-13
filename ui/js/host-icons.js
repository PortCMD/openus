const icons = {
    debian: 'debian.png',
    ubuntu: 'ubuntu.png',
    arch: 'arch.png',
    unknown: 'unknown.png',
};

export function setHostIcon(image, os = 'unknown') {
    const filename = Object.prototype.hasOwnProperty.call(icons, os) ? icons[os] : icons.unknown;
    image.alt = '';
    image.onerror = filename === icons.unknown ? null : () => {
        image.onerror = null;
        image.src = 'img/' + icons.unknown;
    };
    image.src = 'img/' + filename;
}
