#!/usr/bin/env python3
"""
Cooperative multi-AI board guard for Waveshare ESP32-P4 on COM7.

Coordinates access via shared lockfile C:\\Users\\finnn\\.esp32_p4_com7.lock,
checks Windows & WSL processes using COM7/esptool/monitors, and optionally
performs a strictly passive zero-reset serial peek (dtr=False, rts=False).

Exit codes:
  0 - Safe / lock acquired / lock released
  1 - Locked by another active owner
  2 - Busy (active esptool/monitor/pyserial process or port already open)
  3 - Non-Bitcoin-Terminal firmware detected on COM7
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

LOCK_PATH = Path(r"C:\Users\finnn\.esp32_p4_com7.lock")
DEFAULT_PORT = "COM7"
DEFAULT_TTL_SEC = 180

BT_PATTERNS = [
    r"bitcoin_terminal",
    r"Bitcoin Terminal",
    r"\bbt_api\b",
    r"\bbt_net\b",
    r"\bbt_wifi\b",
    r"\bbt_board\b",
    r"\bbt_ui\b",
    r"\bbt_audio\b",
    r"\bbt_webui\b",
    r"\bbt_media\b",
    r"\bbt_camera\b",
    r"\[HEARTBEAT\].*sup_hwm=",
]

OTHER_FW_PATTERNS = [
    r"ai[_-]?terminal",
    r"xiaozhi",
    r"brookesia",
    r"openai",
    r"anthropic",
    r"gemini",
    r"whisper",
    r"ollama",
    r"voice[_-]?agent",
    r"assistant",
]


def is_pid_alive(pid: int) -> bool:
    if not isinstance(pid, int) or pid <= 0:
        return False
    if os.name == "nt":
        try:
            out = subprocess.check_output(
                ["tasklist", "/FI", f"PID eq {pid}", "/NH"],
                stderr=subprocess.DEVNULL,
                text=True,
                timeout=5,
            )
            return str(pid) in out and "No tasks" not in out
        except Exception:
            return False
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def read_lock() -> dict | None:
    if not LOCK_PATH.exists():
        return None
    try:
        data = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
        if not isinstance(data, dict):
            return None
        return data
    except Exception:
        return None


def is_lock_active(lock: dict | None, my_owner: str | None = None) -> tuple[bool, str]:
    if not lock:
        return False, "no_lock"
    now = time.time()
    acquired = float(lock.get("acquired_at", 0))
    ttl = float(lock.get("ttl_sec", DEFAULT_TTL_SEC))
    pid = int(lock.get("pid", 0))
    owner = str(lock.get("owner", "unknown"))

    if acquired <= 0 or (now - acquired) > ttl:
        return False, f"stale_ttl(owner={owner},age={int(now - acquired)}s)"
    if pid > 0 and not is_pid_alive(pid):
        return False, f"stale_dead_pid(owner={owner},pid={pid})"
    if my_owner and owner == my_owner:
        return False, f"owned_by_self({owner})"
    return True, f"active(owner={owner},project={lock.get('project')},pid={pid},age={int(now - acquired)}s)"


def find_busy_processes(port: str) -> list[str]:
    hits: list[str] = []
    my_pid = os.getpid()
    parent_pid = os.getppid()
    port_l = port.lower()

    # 1. Windows process check via PowerShell CIM (covers esptool, idf.py monitor, pyserial, putty, etc.)
    if os.name == "nt":
        ps_cmd = (
            "Get-CimInstance Win32_Process | "
            "Where-Object { $_.CommandLine -match 'esptool|idf\\.py.*monitor|minicom|pyserial|serial\\.tools|"
            + re.escape(port)
            + "' } | Select-Object ProcessId,Name,CommandLine | ConvertTo-Json -Compress"
        )
        try:
            out = subprocess.check_output(
                ["powershell", "-NoProfile", "-Command", ps_cmd],
                stderr=subprocess.DEVNULL,
                text=True,
                timeout=8,
            ).strip()
            if out:
                parsed = json.loads(out)
                if isinstance(parsed, dict):
                    parsed = [parsed]
                for proc in parsed:
                    pid = int(proc.get("ProcessId", 0))
                    cmd = str(proc.get("CommandLine", ""))
                    if pid in (my_pid, parent_pid):
                        continue
                    if "com7_guard.py" in cmd or "Get-CimInstance Win32_Process" in cmd:
                        continue
                    # Ignore unrelated python/powershell unless referencing COM7/esptool/monitor
                    cmd_l = cmd.lower()
                    if any(k in cmd_l for k in ("esptool", "idf.py", "minicom", "pyserial", "serial.tools", port_l)):
                        hits.append(f"WIN pid={pid} {proc.get('Name')}: {cmd[:140]}")
        except Exception:
            pass

        # 2. WSL process check (in case another AI runs esptool/minicom/idf_monitor via usbipd or /dev/ttyS*)
        try:
            wsl_out = subprocess.check_output(
                [
                    "wsl", "-d", "Ubuntu", "-e", "bash", "-lc",
                    "ps -eo pid,args | grep -E 'esptool|idf_monitor|minicom|picocom|pyserial|COM7|/dev/ttyACM|/dev/ttyUSB' "
                    "| grep -v grep | grep -v com7_guard || true",
                ],
                stderr=subprocess.DEVNULL,
                text=True,
                timeout=6,
            ).strip()
            for line in wsl_out.splitlines():
                line = line.strip()
                if line:
                    hits.append(f"WSL {line[:140]}")
        except Exception:
            pass

    return hits


def passive_serial_peek(port: str, listen_sec: float, baud: int = 115200) -> dict:
    """Strictly passive listen: dtr=False, rts=False BEFORE open() so ESP32 NEVER resets!"""
    res = {
        "port_opened": False,
        "port_busy": False,
        "bytes_read": 0,
        "classification": "skipped",
        "sample": "",
        "error": "",
    }
    if listen_sec <= 0:
        return res

    try:
        import serial  # type: ignore
    except ImportError:
        res["classification"] = "no_pyserial"
        res["error"] = "pyserial not installed"
        return res

    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    ser.dsrdtr = False
    ser.rtscts = False
    ser.dtr = False
    ser.rts = False

    chunks: list[bytes] = []
    try:
        ser.open()
        # Re-assert False immediately after open to guarantee zero reset pulse
        ser.dtr = False
        ser.rts = False
        res["port_opened"] = True

        deadline = time.monotonic() + listen_sec
        while time.monotonic() < deadline:
            data = ser.read(4096)
            if data:
                chunks.append(data)
    except Exception as exc:
        msg = str(exc)
        res["error"] = msg
        if "PermissionError" in msg or "Access is denied" in msg or "busy" in msg.lower():
            res["port_busy"] = True
            res["classification"] = "port_busy"
        else:
            res["classification"] = "port_unavailable"
        return res
    finally:
        try:
            if ser.is_open:
                ser.close()
        except Exception:
            pass

    raw = b"".join(chunks)
    res["bytes_read"] = len(raw)
    text = raw.decode("utf-8", errors="replace")
    res["sample"] = text[-600:]

    if not raw:
        res["classification"] = "silent"
        return res

    for pat in OTHER_FW_PATTERNS:
        if re.search(pat, text, re.IGNORECASE):
            res["classification"] = "other_firmware"
            return res

    for pat in BT_PATTERNS:
        if re.search(pat, text):
            res["classification"] = "bitcoin_terminal"
            return res

    # If ESP-IDF log lines appeared (`I (12345) tag: ...`) and NONE matched Bitcoin Terminal,
    # conservatively classify as other_firmware so we never clobber another project!
    if re.search(r"[IWE]\s*\(\d+\)\s+[A-Za-z0-9_.-]+:", text):
        res["classification"] = "other_firmware"
    else:
        res["classification"] = "unknown_output"
    return res


def cmd_check(args: argparse.Namespace) -> int:
    lock = read_lock()
    locked, lock_reason = is_lock_active(lock, my_owner=args.owner)
    busy_procs = find_busy_processes(args.port)

    peek = {"classification": "skipped", "port_busy": False, "bytes_read": 0}
    if not locked and not busy_procs and not args.no_listen:
        peek = passive_serial_peek(args.port, args.listen, args.baud)

    status = "SAFE"
    code = 0
    if locked:
        status = "LOCKED_BY_OTHER"
        code = 1
    elif busy_procs or peek.get("port_busy"):
        status = "BUSY"
        code = 2
    elif peek.get("classification") in ("other_firmware", "unknown_output"):
        status = "OTHER_FIRMWARE"
        code = 3
    elif peek.get("classification") == "port_unavailable":
        status = "PORT_UNAVAILABLE"
        code = 2

    report = {
        "status": status,
        "port": args.port,
        "lock_path": str(LOCK_PATH),
        "lock_state": lock_reason,
        "busy_processes": busy_procs,
        "serial_peek": peek,
    }
    print(json.dumps(report, indent=2))
    return code


def cmd_acquire(args: argparse.Namespace) -> int:
    lock = read_lock()
    locked, lock_reason = is_lock_active(lock, my_owner=args.owner)
    if locked:
        print(json.dumps({"status": "LOCKED_BY_OTHER", "lock_state": lock_reason}, indent=2))
        return 1

    busy_procs = find_busy_processes(args.port)
    if busy_procs:
        print(json.dumps({"status": "BUSY", "busy_processes": busy_procs}, indent=2))
        return 2

    # Remove stale or self-owned lock before atomic O_EXCL create
    if LOCK_PATH.exists():
        try:
            LOCK_PATH.unlink()
        except OSError:
            pass

    payload = {
        "owner": args.owner,
        "project": args.project,
        "pid": os.getppid() if args.pid <= 0 else args.pid,
        "port": args.port,
        "acquired_at": time.time(),
        "ttl_sec": args.ttl,
    }

    try:
        fd = os.open(str(LOCK_PATH), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        with os.fdopen(fd, "w", encoding="utf-8") as fp:
            json.dump(payload, fp, indent=2)
    except FileExistsError:
        print(json.dumps({"status": "LOCK_RACE_LOST", "lock": read_lock()}, indent=2))
        return 1

    print(json.dumps({"status": "ACQUIRED", "lock": payload}, indent=2))
    return 0


def cmd_release(args: argparse.Namespace) -> int:
    lock = read_lock()
    if not lock:
        print(json.dumps({"status": "RELEASED", "note": "no_lock_present"}, indent=2))
        return 0
    owner = str(lock.get("owner", ""))
    if not args.force and args.owner and owner != args.owner:
        print(json.dumps({"status": "REFUSED_NOT_OWNER", "current_owner": owner}, indent=2))
        return 1
    try:
        LOCK_PATH.unlink()
    except FileNotFoundError:
        pass
    print(json.dumps({"status": "RELEASED", "previous_owner": owner}, indent=2))
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Cooperative multi-AI COM7 board guard")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", action="store_true", help="Non-invasive lock, process, and passive serial check")
    group.add_argument("--acquire", action="store_true", help="Acquire cooperative lock on COM7")
    group.add_argument("--release", action="store_true", help="Release cooperative lock on COM7")

    parser.add_argument("--port", default=DEFAULT_PORT, help="Serial port (default: COM7)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate for passive listen")
    parser.add_argument("--listen", type=float, default=2.0, help="Passive serial listen seconds (default: 2.0)")
    parser.add_argument("--no-listen", action="store_true", help="Skip passive serial listen during --check")
    parser.add_argument("--owner", default="bitcoin-terminal", help="Lock owner identifier")
    parser.add_argument("--project", default="Bitcoin-Terminal", help="Project name recorded in lockfile")
    parser.add_argument("--ttl", type=int, default=DEFAULT_TTL_SEC, help="Lock TTL in seconds (default: 180)")
    parser.add_argument("--pid", type=int, default=0, help="PID to record (defaults to caller/script PID)")
    parser.add_argument("--force", action="store_true", help="Force release even if owner differs")

    args = parser.parse_args()
    if args.check:
        return cmd_check(args)
    if args.acquire:
        return cmd_acquire(args)
    if args.release:
        return cmd_release(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
