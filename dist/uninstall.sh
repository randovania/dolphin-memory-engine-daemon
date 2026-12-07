#!/bin/bash
set -e

if [ "$EUID" -ne 0 ]; then
    echo "Please run as root: sudo ./uninstall.sh"
    exit 1
fi

SERVICE=dolphin-memory-engine-daemon
INSTALL_DIR=/opt/$SERVICE
UNIT_FILE=/etc/systemd/system/$SERVICE.service

# Where v0.1.0's install.sh put the daemon. The .deb/.rpm also install there, so these are
# left alone when the daemon was installed from a package.
LEGACY_BINARY=/usr/bin/dolphin_memory_engine_daemon
LEGACY_UNIT_FILE=/lib/systemd/system/$SERVICE.service

installed_by_package() {
    if command -v dpkg-query >/dev/null; then
        # Every other state can have the package's files on disk, such as unpacked but not configured
        case "$(dpkg-query -W -f='${db:Status-Status}' "$SERVICE" 2>/dev/null)" in
            ''|not-installed|config-files) ;;
            *) return 0 ;;
        esac
    fi
    command -v rpm >/dev/null && rpm -q "$SERVICE" >/dev/null 2>&1
}

REMOVE_LEGACY=no
if ! installed_by_package; then
    REMOVE_LEGACY=yes
fi

# Stop and disable while the unit file still exists: disable reads its [Install] section
# to find the symlinks to remove.
if [ -f "$UNIT_FILE" ] || { [ "$REMOVE_LEGACY" = yes ] && [ -f "$LEGACY_UNIT_FILE" ]; }; then
    systemctl disable --now "$SERVICE"
fi

rm -f "$INSTALL_DIR/dolphin_memory_engine_daemon" "$UNIT_FILE"
# Only remove the folder once it's empty, so nothing else someone put there is deleted.
if [ -d "$INSTALL_DIR" ]; then
    rmdir --ignore-fail-on-non-empty "$INSTALL_DIR"
fi
if [ "$REMOVE_LEGACY" = yes ]; then
    rm -f "$LEGACY_BINARY" "$LEGACY_UNIT_FILE"
fi

systemctl daemon-reload
# Clear any leftover failed state so the removed unit stops showing up in `systemctl --failed`.
systemctl reset-failed "$SERVICE" 2>/dev/null || true

echo "Done."
