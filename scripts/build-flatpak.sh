#!/bin/sh
# Build a distributable bundle and, by default, install it for the current user.
set -eu

usage() {
    cat <<'HELP'
Usage: sh scripts/build-flatpak.sh [--build-only] [--run]

Default: build Openus, install/update it for the current user, and export a .flatpak.
  --build-only  Export the bundle without installing the application.
  --run         Launch the application after installation.
  --help        Show this help.

Requires Linux, flatpak and flatpak-builder. Run as your desktop user, without sudo.
The first build downloads GNOME Platform/SDK 50 and pinned source dependencies.
HELP
}

install_app=true
run_app=false
for argument in "$@"; do
    case "$argument" in
        --build-only) install_app=false ;;
        --run) run_app=true ;;
        --help|-h) usage; exit 0 ;;
        *) echo "Unknown argument: $argument" >&2; usage >&2; exit 1 ;;
    esac
done
if [ "$install_app" = false ] && [ "$run_app" = true ]; then
    echo '--run cannot be combined with --build-only.' >&2
    exit 1
fi
if [ "$(uname -s)" != Linux ]; then
    echo 'Flatpak must be built on Linux (a Linux VM also works).' >&2
    exit 1
fi
if [ "$(id -u)" = 0 ]; then
    echo 'Run this script as your desktop user, without sudo.' >&2
    exit 1
fi
for command in flatpak flatpak-builder; do
    if ! command -v "$command" >/dev/null 2>&1; then
        echo "Missing $command. Install flatpak and flatpak-builder first." >&2
        echo 'Ubuntu/Debian: sudo apt install flatpak flatpak-builder' >&2
        exit 1
    fi
done

cd "$(dirname "$0")/.."
project_directory=$(pwd -P)
app_id=com.openus.Openus
architecture=$(flatpak --default-arch)
case "$architecture" in
    x86_64|aarch64) ;;
    *) echo "Unsupported build architecture: $architecture (expected x86_64 or aarch64)." >&2; exit 1 ;;
esac
for asset in assets/app-icon.png ui/vendor/xterm.js ui/vendor/xterm.css ui/vendor/addon-fit.js \
             ui/vendor/roboto-cyrillic.woff2 ui/vendor/roboto-latin.woff2; do
    if [ ! -f "$asset" ]; then
        echo "Missing $asset. Restore the project assets before building." >&2
        exit 1
    fi
done

output_directory="$project_directory/build/flatpak/$architecture"
bundle="$output_directory/Openus-$architecture.flatpak"
temporary_bundle="$output_directory/.Openus-$architecture.pending.flatpak"
mkdir -p "$output_directory"
if ! mkdir "$output_directory/.build-lock" 2>/dev/null; then
    echo "Another build is running. If it was interrupted, remove $output_directory/.build-lock." >&2
    exit 1
fi
trap 'rm -f "$temporary_bundle"; rmdir "$output_directory/.build-lock"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
set -- --user --force-clean --install-deps-from=flathub \
    "--arch=$architecture" "--state-dir=$output_directory/cache" "--repo=$output_directory/repo"
flatpak-builder "$@" "$output_directory/app" \
    "$project_directory/packaging/flatpak/$app_id.json"

# Check the binary against the runtime, which has fewer libraries than the SDK.
flatpak build --runtime "$output_directory/app" /app/bin/openus --help
rm -f "$temporary_bundle"
flatpak build-bundle "--arch=$architecture" \
    --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$output_directory/repo" "$temporary_bundle" "$app_id" stable
mv -f "$temporary_bundle" "$bundle"
echo "Bundle: $bundle"
if [ "$install_app" = true ]; then
    flatpak install --user --reinstall --assumeyes "$bundle"
    echo "Openus installed. Launch it from the applications menu or: flatpak run $app_id"
fi
if [ "$run_app" = true ]; then
    flatpak run --user "$app_id"
fi
