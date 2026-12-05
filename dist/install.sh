#!/bin/bash
set -e

if [ "$EUID" -ne 0 ]; then
    echo "Please run as root: sudo ./install.sh"
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SERVICE=dolphin-memory-engine-daemon
INSTALL_DIR=/opt/$SERVICE

# Where v0.1.0's install.sh put the daemon. The .deb/.rpm also install there, so these are
# left alone when the daemon was installed from a package.
LEGACY_BINARY=/usr/bin/dolphin_memory_engine_daemon
LEGACY_UNIT_FILE=/lib/systemd/system/$SERVICE.service

installed_by_package() {
    if command -v dpkg-query >/dev/null &&
        dpkg-query -W -f='${Status}' "$SERVICE" 2>/dev/null | grep -q 'ok installed'; then
        return 0
    fi
    command -v rpm >/dev/null && rpm -q "$SERVICE" >/dev/null 2>&1
}

# Upgrading from v0.1.0: remove its copy so it isn't left behind once this one is installed.
if { [ -f "$LEGACY_UNIT_FILE" ] || [ -f "$LEGACY_BINARY" ]; } && ! installed_by_package; then
    echo "Removing the copy installed by v0.1.0 from /usr/bin and /lib/systemd/system."
    if [ -f "$LEGACY_UNIT_FILE" ]; then
        systemctl disable --now "$SERVICE"
    fi
    rm -f "$LEGACY_BINARY" "$LEGACY_UNIT_FILE"
fi

install -d -m 755 "$INSTALL_DIR"
install -m 755 "$SCRIPT_DIR/dolphin_memory_engine_daemon" "$INSTALL_DIR/dolphin_memory_engine_daemon"
install -m 644 "$SCRIPT_DIR/dolphin-memory-engine-daemon.service" /etc/systemd/system/dolphin-memory-engine-daemon.service

systemctl daemon-reload
systemctl restart dolphin-memory-engine-daemon

echo ""
read -p "Enable dolphin-memory-engine-daemon on boot? [y/N] " -n 1 -r
echo ""
if [[ $REPLY =~ ^[Yy]$ ]]; then
    systemctl enable dolphin-memory-engine-daemon
    echo "Service enabled."
fi

echo "Done."
