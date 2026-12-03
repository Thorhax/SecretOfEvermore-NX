#!/usr/bin/env python3
"""
Nintendo Switch test rig helper for Secret of Evermore.
Supports:
  - ftp_sync: Uploads dist/SD_CARD/switch/SecretOfEvermore to Switch SD card via FTP
  - screenshot: Captures live framebuffer via sys-botbase pixelPeek
  - fetch_logs: Downloads soe-switch.log and soe-switch-err.log
  - get_title: Queries current title ID via sys-botbase
  - button: Sends controller button presses/clicks via sys-botbase
"""
import binascii
import ftplib
import os
import socket
import sys
import time

SWITCH_IP = os.environ.get("SWITCH_IP", "192.168.1.203")
SB_PORT = int(os.environ.get("SB_PORT", "6000"))
FTP_PORT = int(os.environ.get("FTP_PORT", "5000"))
FTP_USER = os.environ.get("FTP_USER", "")
FTP_PASS = os.environ.get("FTP_PASS", "")

def _load_local_env():
    global SWITCH_IP, SB_PORT, FTP_PORT, FTP_USER, FTP_PASS
    env_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "rig_secrets.env")
    if not os.path.exists(env_path):
        return
    with open(env_path, "r", encoding="utf-8") as fp:
        for line in fp:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            k, v = k.strip(), v.strip().strip('"').strip("'")
            if k == "SWITCH_IP" and "SWITCH_IP" not in os.environ:
                SWITCH_IP = v
            elif k == "SB_PORT" and "SB_PORT" not in os.environ:
                SB_PORT = int(v)
            elif k == "FTP_PORT" and "FTP_PORT" not in os.environ:
                FTP_PORT = int(v)
            elif k == "FTP_USER" and not FTP_USER:
                FTP_USER = v
            elif k == "FTP_PASS" and not FTP_PASS:
                FTP_PASS = v

_load_local_env()

def get_sb_conn():
    return socket.create_connection((SWITCH_IP, SB_PORT), timeout=15)

def sb_cmd(c):
    s = get_sb_conn()
    s.sendall(c.encode("ascii") + b"\r\n")
    s.close()

def sb_query(c):
    s = get_sb_conn()
    s.sendall(c.encode("ascii") + b"\r\n")
    buf = b""
    while not buf.endswith(b"\n"):
        d = s.recv(1 << 20)
        if not d:
            break
        buf += d
    s.close()
    return buf.strip()

def screenshot(out_path):
    raw = sb_query("pixelPeek")
    data = binascii.unhexlify(raw)
    with open(out_path, "wb") as f:
        f.write(data)
    print(f"Saved screenshot ({len(data)} bytes) to {out_path}")

def get_title_id():
    return sb_query("getTitleID").decode("ascii", errors="replace")

def click_button(b):
    sb_cmd("press " + b)
    time.sleep(0.15)
    sb_cmd("release " + b)
    time.sleep(0.35)

def get_ftp():
    if not FTP_USER or not FTP_PASS:
        raise RuntimeError(
            "FTP_USER and FTP_PASS must be set in environment or switch/rig_secrets.env"
        )
    f = ftplib.FTP()
    f.connect(SWITCH_IP, FTP_PORT, timeout=30)
    f.login(FTP_USER, FTP_PASS)
    return f

def ftp_put_dir(f, local_dir, remote_dir):
    try:
        f.mkd(remote_dir)
    except ftplib.error_perm:
        pass
    for item in sorted(os.listdir(local_dir)):
        local_path = os.path.join(local_dir, item)
        remote_path = f"{remote_dir}/{item}"
        if os.path.isdir(local_path):
            ftp_put_dir(f, local_path, remote_path)
        else:
            with open(local_path, "rb") as fp:
                f.storbinary(f"STOR {remote_path}", fp)
            print(f"Uploaded: {remote_path}")

def sync_dist(dist_dir=None):
    if dist_dir is None:
        root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        dist_dir = os.path.join(root, "dist", "SD_CARD", "switch", "SecretOfEvermore")
    if not os.path.exists(dist_dir):
        raise FileNotFoundError(f"Dist dir not found: {dist_dir}")
    print(f"Connecting to FTP {SWITCH_IP}:{FTP_PORT}...")
    f = get_ftp()
    remote_dir = "/switch/SecretOfEvermore"
    print(f"Uploading {dist_dir} -> {remote_dir}...")
    ftp_put_dir(f, dist_dir, remote_dir)
    f.quit()
    print("Sync complete.")

def fetch_logs(out_dir="."):
    f = get_ftp()
    os.makedirs(out_dir, exist_ok=True)
    for log_name in ["soe-switch.log", "soe-switch-err.log", "soe-switch.prev.log", "soe-switch-err.prev.log"]:
        remote_path = f"/switch/SecretOfEvermore/logs/{log_name}"
        local_path = os.path.join(out_dir, log_name)
        buf = bytearray()
        try:
            f.retrbinary(f"RETR {remote_path}", buf.extend)
        except Exception as e:
            print(f"Could not retrieve {remote_path}: {e}")
            continue
        if not buf:
            print(f"Skipped empty remote log {remote_path}")
            continue
        tmp_path = local_path + ".tmp"
        with open(tmp_path, "wb") as fp:
            fp.write(buf)
        os.replace(tmp_path, local_path)
        print(f"Downloaded {remote_path} ({len(buf)} bytes) -> {local_path}")
    f.quit()

if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Usage: soe_rig.py [sync|shot <out.jpg>|title|click <btn>|logs <out_dir>]")
        sys.exit(1)
    action = sys.argv[1]
    if action == "sync":
        sync_dist()
    elif action == "shot":
        out = sys.argv[2] if len(sys.argv) > 2 else "screenshot.jpg"
        screenshot(out)
    elif action == "title":
        print(f"Current Title ID: {get_title_id()}")
    elif action == "click":
        click_button(sys.argv[2])
    elif action == "logs":
        out_dir = sys.argv[2] if len(sys.argv) > 2 else "switch_logs"
        fetch_logs(out_dir)
    else:
        print(f"Unknown action: {action}")
        sys.exit(1)
