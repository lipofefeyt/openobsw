#!/usr/bin/env python3
"""
renode/test_task_watchdog_stm32h7.py — task watchdog on STM32H7 FreeRTOS (#174).

For each watched task (TMTC, PUS, AOCS, MODE):
  1. Hang it with the test-only S8 function 0x7F01 (args: task ID).
  2. Expect a new boot_complete: FDIR stopped kicking, the IWDG reset the
     machine and the firmware booted again.
  3. Read the culprit record in .noinit over the Renode monitor and expect
     that task's ID, with a valid magic and check word.
It first checks that a healthy image is not reset.

Not covered here: the watchdog_reset event at boot. The Renode build does
not read RCC_RSR (RCC is a stub), so it never learns the reset was an IWDG
reset; that path is verified by inspection and needs the board.

Renode runs below real time, so each cycle takes about 30 s of wall time.

Prerequisites:
    cmake -S targets/stm32h7 -B build_stm32h7_renode \\
        -DCMAKE_TOOLCHAIN_FILE=cmake/stm32h7-toolchain.cmake \\
        -DOBSW_ROOT=$(pwd) -DOBSW_FREERTOS=ON -DOBSW_RENODE=ON \\
        -DOBSW_TASK_HANG_TEST=ON
    cmake --build build_stm32h7_renode -j$(nproc)
    renode -P 1234 renode/stm32h750_obsw.resc      # -P: monitor on port 1234

Usage:
    python3 renode/test_task_watchdog_stm32h7.py [--elf build_stm32h7_renode/obsw_stm32h7.elf]
"""
import argparse
import os
import re
import socket
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import proto

S8_FID_TEST_HANG_TASK = 0x7F01
TASKS = [("TMTC", 1), ("PUS", 2), ("AOCS", 3), ("MODE", 4)]
EVENT_BOOT_COMPLETE = 0x0001
RECORD_MAGIC = 0x7A5C4D0E       # TMON_RECORD_MAGIC in src/fdir/task_monitor.c
MONITOR_PORT = 1234
REBOOT_WAIT_S = 90.0            # wall time; deadline + 4 s IWDG, emulated slower


def check(condition, label):
    status = "PASS" if condition else "FAIL"
    print(f"  [{status}] — {label}")
    return condition


def symbol_address(elf, name):
    out = subprocess.run(["arm-none-eabi-nm", elf], capture_output=True, text=True,
                         check=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16)
    raise SystemExit(f"ERROR: {name} not in {elf}")


IAC, DONT, DO, WONT, WILL = 255, 254, 253, 252, 251


def telnet_refuse(data):
    """Answer each telnet DO/WILL with WONT/DONT; unanswered, the monitor
    swallows the start of the next command."""
    reply = b""
    for i in range(len(data) - 2):
        if data[i] == IAC and data[i + 1] in (DO, WILL):
            reply += bytes([IAC, WONT if data[i + 1] == DO else DONT, data[i + 2]])
    return reply


def read_word(addr):
    """One 32-bit read over the Renode monitor (one connection per read)."""
    s = socket.create_connection(("127.0.0.1", MONITOR_PORT), timeout=5)
    s.settimeout(1.0)
    out = b""
    try:
        s.sendall(telnet_refuse(s.recv(4096)))
        time.sleep(0.3)
        s.recv(4096)                          # prompt
    except socket.timeout:
        pass
    s.sendall(f"sysbus ReadDoubleWord {addr:#x}\n".encode())
    time.sleep(0.6)
    try:
        while True:
            c = s.recv(4096)
            if not c:
                break
            out += c
    except socket.timeout:
        pass
    s.close()
    text = re.sub(r"\x1b\[[0-9;]*m", "", out.decode(errors="replace"))
    values = [l.strip() for l in text.splitlines() if re.fullmatch(r"\s*0x[0-9A-Fa-f]{8}\s*", l)]
    if not values:
        raise SystemExit(f"ERROR: no value read at {addr:#x}; is Renode started with -P {MONITOR_PORT}?")
    return int(values[-1], 16)


def boot_events(pkts):
    return sum(1 for s, ss, b in pkts
               if (s, ss) == (5, 1) and len(b) >= 19
               and struct.unpack(">H", b[17:19])[0] == EVENT_BOOT_COMPLETE)


def wait_for_boot(sock, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if boot_events(proto.recv_tms(sock, wait=1.0)):
            return time.time() - t0
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", default="build_stm32h7_renode/obsw_stm32h7.elf")
    args = ap.parse_args()
    rec = symbol_address(args.elf, "s_wdg_record")

    print("=== Task watchdog test (STM32H750 Renode, #174) ===\n")
    failures = 0

    print("Connecting to Renode on localhost:3456 ...")
    try:
        sock = proto.connect()
    except OSError as e:
        print(f"ERROR: cannot connect — {e}")
        print("Is Renode running? (renode -P 1234 renode/stm32h750_obsw.resc)")
        sys.exit(2)
    print(f"Connected. Culprit record at {rec:#x}\n")

    # The first boot_complete may still be on its way if Renode just started
    wait_for_boot(sock, 10.0)
    print("[0] Healthy image is not reset (20 s wall)")
    if not check(wait_for_boot(sock, 20.0) is None, "no boot_complete while all tasks run"):
        failures += 1

    for i, (name, task_id) in enumerate(TASKS, start=1):
        print(f"\n[{i}] Hang {name} (task {task_id})")
        proto.send_tc(sock, proto.build_tc(proto.APID_DEFAULT, 8, 1,
                                           struct.pack(">HB", S8_FID_TEST_HANG_TASK, 1)
                                           + bytes([task_id])))
        took = wait_for_boot(sock, REBOOT_WAIT_S)
        if not check(took is not None, f"board reset and booted again ({took or 0:.0f} s wall)"):
            failures += 1
            continue
        magic, culprit, chk = (read_word(rec + off) for off in (0, 4, 8))
        if not check(magic == RECORD_MAGIC and chk == ((~culprit) ^ RECORD_MAGIC) & 0xFFFFFFFF,
                     "culprit record valid after the reset"):
            failures += 1
        if not check(culprit == task_id, f"culprit is {name} (read {culprit})"):
            failures += 1

    sock.close()

    print(f"\n{'='*44}")
    if failures == 0:
        print("RESULT: ALL CHECKS PASSED — task watchdog ✓")
        sys.exit(0)
    else:
        print(f"RESULT: {failures} CHECK(S) FAILED")
        sys.exit(1)


if __name__ == "__main__":
    main()
