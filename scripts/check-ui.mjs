// Usage: node --experimental-vm-modules scripts/check-ui.mjs
// Link the actual UI modules without executing browser code.
import { readFile } from 'node:fs/promises';
import { dirname, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

if (!vm.SourceTextModule) {
    console.error('Run with: node --experimental-vm-modules scripts/check-ui.mjs');
    process.exit(1);
}

const projectDirectory = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const uiDirectory = resolve(projectDirectory, 'ui');
const modules = new Map();

async function loadModule(filename) {
    const absolutePath = resolve(filename);
    if (!absolutePath.startsWith(uiDirectory + sep)) {
        throw new Error(`Import outside ui/: ${absolutePath}`);
    }
    if (modules.has(absolutePath)) return modules.get(absolutePath);

    const loading = readFile(absolutePath, 'utf8').then(
        (source) => new vm.SourceTextModule(source, { identifier: absolutePath })
    );
    modules.set(absolutePath, loading);
    return loading;
}

try {
    const entry = await loadModule(resolve(uiDirectory, 'app.js'));
    await entry.link((specifier, parent) => {
        if (!specifier.startsWith('.')) {
            throw new Error(`Unexpected external UI dependency: ${specifier}`);
        }
        return loadModule(resolve(dirname(parent.identifier), specifier));
    });
    console.log(`PASS syntax and imports: ${modules.size} UI modules`);
} catch (error) {
    console.error(error.message.replaceAll(projectDirectory + sep, ''));
    process.exitCode = 1;
}
