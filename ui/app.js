import { renderIcons } from './js/icons.js';
import { notify } from './js/notifications.js';
import { initializeDialogs } from './js/dialogs.js';
import { initializeCredentials, clearCredentials } from './js/credentials.js';
import { initializeProfiles } from './js/profiles.js';
import { initializeWorkspace } from './js/workspace.js';

renderIcons();
initializeDialogs();
initializeCredentials();
const profiles = initializeProfiles({
    connectProfile: (profile, kind) => workspace.connectProfile(profile, kind),
});
const workspace = initializeWorkspace({ onProfileOs: profiles.updateOs });

document.addEventListener('dragover', (event) => {
    if (event.dataTransfer.types.includes('Files')) event.preventDefault();
});
document.addEventListener('drop', (event) => {
    if (!event.dataTransfer.types.includes('Files')) return;
    event.preventDefault();
    if (!event.target.closest('.file-view'))
        notify('Для загрузки перетащите файлы в открытую вкладку SFTP.');
});
window.addEventListener('pagehide', () => {
    clearCredentials();
    workspace.dispose();
});
