#!/usr/bin/env bash
# Install / update the erlink service on the Raspberry Pi. deploy.py runs it; by hand: bash ~/er_pi/install.sh
# The service runs as a systemd *user* service: no sudo needed to deploy or restart it.
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
UNIT_DIR="$HOME/.config/systemd/user"
echo "== erlink: installing from $DIR"

missing=()
python3 -c "import serial" 2>/dev/null || missing+=(python3-serial)
python3 -c "import numpy" 2>/dev/null || missing+=(python3-numpy)
python3 -c "import PIL" 2>/dev/null || missing+=(python3-pil)
command -v ffmpeg >/dev/null 2>&1 || missing+=(ffmpeg)
if [ ${#missing[@]} -gt 0 ]; then
    if sudo -n true 2>/dev/null; then
        sudo apt-get install -y "${missing[@]}"
    else
        echo "!! missing packages, run on the Pi: sudo apt install ${missing[*]}"
    fi
fi
if ! id -nG | grep -qw dialout; then
    echo "!! $USER cannot open the serial port: sudo usermod -aG dialout $USER (then reboot)"
fi
if ! id -nG | grep -qw video; then
    echo "!! $USER cannot open the USB camera: sudo usermod -aG video $USER (then reboot)"
fi

mkdir -p "$DIR/data/media" "$UNIT_DIR"
sed "s|@DIR@|$DIR|g" "$DIR/systemd/erlink.service" > "$UNIT_DIR/erlink.service"
systemctl --user daemon-reload
systemctl --user enable erlink.service >/dev/null 2>&1
systemctl --user restart erlink.service

# A user service starts at boot only when the user "lingers" (otherwise: after a login)
if [ "$(loginctl show-user "$USER" -p Linger --value 2>/dev/null || true)" != "yes" ]; then
    if loginctl enable-linger "$USER" 2>/dev/null || sudo -n loginctl enable-linger "$USER" 2>/dev/null; then
        echo "== linger enabled: erlink starts at boot"
    else
        echo "!! run once on the Pi so erlink starts at boot without a login: sudo loginctl enable-linger $USER"
    fi
fi

sleep 1
systemctl --user --no-pager --lines=8 status erlink.service | head -n 16 || true
