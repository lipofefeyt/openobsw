#!/usr/bin/env python3
"""
renode/test_ping_zynqmp.py — Send TC(17,1) to obsw_zynqmp in Renode.

Connects to the TCP terminal exposed by Renode on port 3456 and expects
TM(1,1), TM(17,2) and TM(1,7) back. Framing and parsing come from
renode/proto.py (wire protocol v4), as in test_ping_stm32h7.py.

Exit status: 0 if all three reports arrive, 1 otherwise (#148).

Usage:
    # Terminal 1: build then start Renode
    cmake -S . -B build_zynqmp_baremetal \\
        -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-none-elf.cmake \\
        -DOBSW_BUILD_ZYNQMP=ON -DOBSW_BUILD_TESTS=OFF -DOBSW_BUILD_SIM=OFF
    cmake --build build_zynqmp_baremetal
    renode renode/zynqmp_obsw.resc

    # Terminal 2: run this script
    python3 renode/test_ping_zynqmp.py
"""
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import proto

EXPECTED = ((1, 1), (17, 2), (1, 7))
REPLY_WAIT_S = 6.0  # Renode speed varies; the AOCS test allows 6 s too


def main() -> int:
    print(f"Connecting to Renode ZynqMP uart0 on {proto.HOST}:{proto.PORT}...")
    try:
        sock = socket.create_connection((proto.HOST, proto.PORT), timeout=proto.TIMEOUT)
    except OSError as exc:
        print(f"ERROR: cannot connect — {exc}")
        print("Is Renode running? (renode renode/zynqmp_obsw.resc)")
        return 1

    with sock:
        print("Connected.")
        sock.settimeout(2.0)
        try:
            banner = sock.recv(256)
            print(f"Banner: {banner.decode(errors='replace').strip()}")
        except socket.timeout:
            pass
        sock.settimeout(proto.TIMEOUT)

        print("Sending TC(17,1) ping...")
        proto.send_tc(sock, proto.build_ping())
        packets = []
        deadline = time.monotonic() + REPLY_WAIT_S
        while time.monotonic() < deadline:
            packets += proto.recv_tms(sock, wait=0.5)
            if all(proto.has_tm(packets, s, ss) for s, ss in EXPECTED):
                break

    print(f"Parsed {len(packets)} TM packets: {proto.describe(packets)}")
    missing = [f"TM({s},{ss})" for s, ss in EXPECTED if not proto.has_tm(packets, s, ss)]
    if missing:
        print(f"\nFAIL — missing {', '.join(missing)}")
        return 1
    print("\nSUCCESS — ZynqMP OBSW responding in Renode ✓")
    return 0


if __name__ == "__main__":
    sys.exit(main())
