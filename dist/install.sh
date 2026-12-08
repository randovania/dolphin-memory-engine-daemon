#!/bin/bash
set -e

if [ "$EUID" -ne 0 ]; then
    echo "Please run as root: sudo ./install.sh"
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SERVICE=dolphin-memory-engine-daemon
INSTALL_DIR=/opt/$SERVICE

# Where v0.1.0's install.sh put the daemon. The .deb/.rpm also install there, which is why this
# script refuses to run alongside a package.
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

# Both installs share one service name, and this script's unit in /etc/systemd/system would
# override the package's, so package updates would silently stop applying.
if installed_by_package; then
    echo "$SERVICE is already installed from a .deb or .rpm package."
    echo "Remove it first (sudo apt remove $SERVICE, or sudo dnf remove $SERVICE), then run this again."
    exit 1
fi

# Upgrading from v0.1.0: remove its copy so it isn't left behind once this one is installed.
if [ -f "$LEGACY_UNIT_FILE" ] || [ -f "$LEGACY_BINARY" ]; then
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
