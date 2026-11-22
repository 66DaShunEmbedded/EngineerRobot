#!/usr/bin/env python3
"""
Upload the Raspberry Pi code (this folder) to the Pi and restart the service. Runs on the PC.

    python pi/deploy.py             upload + restart (installs the service on the first run)
    python pi/deploy.py --install   upload + (re)install: systemd user service, start at boot, folders
    python pi/deploy.py --watch     upload + restart again whenever a file here changes (Ctrl+C stops)
    python pi/deploy.py --logs      follow the service log on the Pi
    python pi/deploy.py --status    service status + /api/status summary

Uses the ssh key login (BatchMode). Host: --host, or $ERLINK_HOST, default xiaohei@xiaohei.local.
Only the code is replaced on the Pi: config.json and data/ (state, media files) are kept.
Files in sounds/ and fonts/ stay on the Pi too, so they are only uploaded when they changed since the last
deploy to that host (pi/.deploy_manifest.json); --full uploads everything.
"""

import argparse
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_HOST = os.environ.get("ERLINK_HOST", "xiaohei@xiaohei.local")
DEFAULT_DEST = os.environ.get("ERLINK_DEST", "~/er_pi")
SERVICE = "erlink"
MANIFEST = os.path.join(HERE, ".deploy_manifest.json")

SKIP_DIRS = {"__pycache__", ".venv", "venv", "data", ".idea", ".git", ".pytest_cache"}
SKIP_FILES = {"config.json", "deploy.py", ".deploy_manifest.json"}
TEXT_SUFFIXES = {".py", ".sh", ".service", ".json", ".md", ".txt", ".html", ".js", ".css", ".cfg", ".ini"}
ASSET_DIRS = ("sounds/", "fonts/", "media/")  # kept on the Pi between deploys: upload only what changed


def files():
    for root, dirs, names in os.walk(HERE):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS and not d.startswith("."))
        for name in sorted(names):
            if name in SKIP_FILES or name.endswith((".pyc", ".pyo", ".log", ".wav.tmp")):
                continue
            path = os.path.join(root, name)
            yield path, os.path.relpath(path, HERE).replace(os.sep, "/")


def snapshot():
    return {rel: (os.stat(path).st_mtime_ns, os.stat(path).st_size) for path, rel in files()}


def load_manifest(host):
    try:
        with open(MANIFEST, encoding="utf-8") as f:
            return json.load(f).get(host, {})
    except (OSError, ValueError):
        return {}


def save_manifest(host, assets):
    try:
        with open(MANIFEST, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        data = {}
    data[host] = assets
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=1)


def build_tarball(uploaded_assets=None):
    """-> (tar.gz bytes, file count, {asset: [mtime_ns, size]}). Assets already on the Pi are left out."""
    buf = io.BytesIO()
    count = 0
    assets = {}
    with tarfile.open(fileobj=buf, mode="w:gz") as tar:
        for path, rel in files():
            if rel.startswith(ASSET_DIRS):
                st = os.stat(path)
                assets[rel] = [st.st_mtime_ns, st.st_size]
                if uploaded_assets and uploaded_assets.get(rel) == assets[rel]:
                    continue
            with open(path, "rb") as f:
                data = f.read()
            if os.path.splitext(rel)[1] in TEXT_SUFFIXES:
                data = data.replace(b"\r\n", b"\n")  # Windows checkouts: scripts must be LF on the Pi
            info = tarfile.TarInfo(rel)
            info.size = len(data)
            info.mtime = int(time.time())
            info.mode = 0o755 if rel.endswith(".sh") else 0o644
            tar.addfile(info, io.BytesIO(data))
            count += 1
    return buf.getvalue(), count, assets


def ssh(host, command, data=None, tty=False, check=True, capture=False):
    args = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8"]
    if tty:
        args.append("-t")
    args += [host, command]
    r = subprocess.run(args, input=data, capture_output=capture)
    if check and r.returncode != 0:
        err = r.stderr.decode(errors="replace").strip() if capture and r.stderr else ""
        raise SystemExit(f"ssh {host} failed ({r.returncode}): {command}\n{err}")
    return r


def deploy(host, dest, install, full=False):
    t0 = time.monotonic()
    data, count, assets = build_tarball(None if full else load_manifest(host))
    # replace the code folders as a whole (removed files disappear too); keep config.json, data/, sounds/, fonts/
    ssh(host, f"mkdir -p {dest} && rm -rf {dest}/erlink {dest}/systemd && tar -xzf - -C {dest}", data)
    save_manifest(host, assets)
    print(f"uploaded {count} files ({len(data) / 1024:.0f} KiB) to {host}:{dest} in {time.monotonic() - t0:.1f} s")
    installed = ssh(host, f"test -f ~/.config/systemd/user/{SERVICE}.service", check=False).returncode == 0
    if install or not installed:
        ssh(host, f"bash {dest}/install.sh")
    else:
        ssh(host, f"systemctl --user restart {SERVICE} && sleep 1 && "
                  f"systemctl --user --no-pager --lines=6 status {SERVICE} | head -n 14", check=False)


def watch(host, dest, install, full=False):
    deploy(host, dest, install, full)
    last = snapshot()
    print("watching for changes (Ctrl+C to stop)")
    while True:
        time.sleep(0.7)
        now = snapshot()
        if now == last:
            continue
        time.sleep(0.5)  # let the editor finish saving
        last = snapshot()
        changed = sorted(k for k in set(now) | set(last) if now.get(k) != last.get(k)) or ["(several files)"]
        print(time.strftime("%H:%M:%S"), "changed:", ", ".join(changed[:5]))
        try:
            deploy(host, dest, False)
        except SystemExit as e:
            print(e)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default=DEFAULT_HOST)
    ap.add_argument("--dest", default=DEFAULT_DEST, help="install folder on the Pi")
    ap.add_argument("--install", action="store_true", help="(re)install the service too")
    ap.add_argument("--watch", action="store_true", help="re-deploy on every change")
    ap.add_argument("--logs", action="store_true", help="follow the service log")
    ap.add_argument("--status", action="store_true", help="show the service status")
    ap.add_argument("--full", action="store_true", help="upload sounds/ and fonts/ even if unchanged")
    args = ap.parse_args()
    if shutil.which("ssh") is None:
        sys.exit("ssh not found (Windows: Settings > Optional features > OpenSSH Client)")
    try:
        if args.logs:
            # user units log to the system journal on Raspberry Pi OS (no per-user journal files)
            ssh(args.host, f"journalctl --user-unit={SERVICE} -n 80 -f", tty=True, check=False)
        elif args.status:
            ssh(args.host, f"systemctl --user --no-pager status {SERVICE} | head -n 12; "
                           f"curl -s --max-time 2 http://127.0.0.1:8765/api/status | head -c 1500; echo", check=False)
        elif args.watch:
            watch(args.host, args.dest, args.install, args.full)
        else:
            deploy(args.host, args.dest, args.install, args.full)
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
