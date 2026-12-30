#!/usr/bin/env python3
"""Headless PS5 virtual analog controller wrapper around libchiaki (gt7_vpad)."""

from __future__ import annotations

import argparse
import os
import plistlib
import signal
import subprocess
import sys
import time
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent
VPAD_BIN = BASE_DIR / "vpad" / "gt7_vpad"
PLIST_PATH = Path.home() / "Library/Preferences/com.chiaki.Chiaki.plist"


def load_chiaki_creds(host_index: int = 1) -> tuple[str, str]:
    """Read PS5 regist_key and rp_key hex from Chiaki-ng plist without logging them."""
    if not PLIST_PATH.exists():
        raise RuntimeError(
            f"Chiaki plist not found at {PLIST_PATH}. Pair your PS5 once in chiaki-ng first."
        )
    data = plistlib.loads(PLIST_PATH.read_bytes())
    regist_key: bytes = data[f"registered_hosts.{host_index}.rp_regist_key"]
    rp_key: bytes = data[f"registered_hosts.{host_index}.rp_key"]
    if len(regist_key) != 16 or len(rp_key) != 16:
        raise RuntimeError("Unexpected credential length in Chiaki plist.")
    return regist_key.hex(), rp_key.hex()


def main() -> int:
    parser = argparse.ArgumentParser(
        description="GT7 headless virtual analog gamepad via libchiaki."
    )
    parser.add_argument(
        "--host",
        default=os.environ.get("PS5_HOST"),
        help="PS5 local IP address (or set PS5_HOST env var)",
    )
    parser.add_argument(
        "--host-index",
        type=int,
        default=1,
        help="Registered host index in com.chiaki.Chiaki.plist (default: 1)",
    )
    parser.add_argument(
        "--mode", choices=["loop", "test", "once", "wakeup"], default="loop"
    )
    parser.add_argument("--race-sec", type=float, default=2030.0)
    parser.add_argument(
        "--steer", type=float, default=0.08, help="Analog left stick X (-1.0..1.0)"
    )
    parser.add_argument("--gas", type=int, default=255, help="Analog R2 (0..255)")
    parser.add_argument("--start-race", action="store_true")
    parser.add_argument(
        "--need-daily-ticket",
        action="store_true",
        help="Add +1 CROSS on Cycle #1 post-race if today's Daily Marathon ticket hasn't been claimed yet",
    )
    parser.add_argument(
        "--no-av", action="store_true", help="Disable both audio and video"
    )
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument("--loop", action="store_true", help="Alias for --mode loop")
    parser.add_argument(
        "--test-race",
        type=float,
        default=None,
        help="Alias for --mode test --race-sec <N>",
    )
    parser.add_argument(
        "--max-reconnects",
        type=int,
        default=5,
        help="Auto-reconnect attempts on transient drop in loop mode",
    )
    args = parser.parse_args()

    if not args.host:
        parser.error("Missing --host (or set PS5_HOST environment variable).")

    mode = args.mode
    race_sec = args.race_sec
    if args.loop:
        mode = "loop"
    if args.test_race is not None:
        mode = "test"
        race_sec = args.test_race

    if not VPAD_BIN.exists():
        print(f"Error: {VPAD_BIN} not built yet. Run ./build.sh first.", file=sys.stderr)
        return 1

    regist_hex, rp_hex = load_chiaki_creds(args.host_index)

    cmd = [
        str(VPAD_BIN),
        "--host", args.host,
        "--mode", mode,
        "--race-sec", str(race_sec),
        "--steer", str(args.steer),
        "--gas", str(args.gas),
    ]
    if args.start_race:
        cmd.append("--start-race")
    if args.need_daily_ticket:
        cmd.append("--need-daily-ticket")
    if args.no_av:
        cmd.append("--no-av")
    if args.verbose:
        cmd.append("--verbose")

    caff = subprocess.Popen(
        ["caffeinate", "-di", "-w", str(os.getpid())],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    stop_requested = False
    current_proc: subprocess.Popen[str] | None = None

    def forward_sig(signum: int, _frame: object) -> None:
        nonlocal stop_requested
        stop_requested = True
        if current_proc is not None and current_proc.poll() is None:
            current_proc.send_signal(signum)

    signal.signal(signal.SIGINT, forward_sig)
    signal.signal(signal.SIGTERM, forward_sig)

    max_attempts = (args.max_reconnects + 1) if mode == "loop" else 1
    rc = 1
    try:
        for attempt in range(1, max_attempts + 1):
            if stop_requested:
                rc = 0
                break
            run_cmd = list(cmd)
            if attempt > 1 and "--start-race" in run_cmd:
                run_cmd.remove("--start-race")
            proc = subprocess.Popen(
                run_cmd,
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                bufsize=1,
            )
            current_proc = proc
            assert proc.stdin is not None
            proc.stdin.write(f"{regist_hex}\n{rp_hex}\n")
            proc.stdin.flush()
            proc.stdin.close()

            saw_console_crash = False
            assert proc.stdout is not None
            for line in proc.stdout:
                sys.stdout.write(line)
                sys.stdout.flush()
                if "0x80108b15" in line or "Remote Play on Console has crashed" in line:
                    saw_console_crash = True
            rc = proc.wait()
            current_proc = None

            if rc == 0 or stop_requested or mode != "loop":
                break
            if saw_console_crash:
                print(
                    "[vpad-py] PS5 Remote Play crashed (0x80108b15); stopping cleanly.",
                    file=sys.stderr,
                    flush=True,
                )
                rc = 0
                break
            if attempt < max_attempts:
                wait_s = min(10 * attempt, 30)
                print(
                    f"[vpad-py] Connection dropped (rc={rc}). Reconnecting in {wait_s}s ({attempt}/{args.max_reconnects})...",
                    flush=True,
                )
                for _ in range(wait_s):
                    if stop_requested:
                        break
                    time.sleep(1)
        return rc
    finally:
        if caff.poll() is None:
            caff.terminate()
            try:
                caff.wait(timeout=2)
            except subprocess.TimeoutExpired:
                caff.kill()


if __name__ == "__main__":
    raise SystemExit(main())
