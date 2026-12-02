#!/usr/bin/env python3
"""
renode/test_framing.py — UART framing on the targets (#152).

Checks, on a target running under Renode (socket terminal on port 3456):

  1. A frame of length 0 is answered with one 0xFF.
  2. A frame whose body is too long to keep (600 B: over 512 on STM32H7, over
     256 on ZynqMP) is read to its end and answered with one 0xFF. Its body
     is made of complete ping frames, so a target that parses the body as new
     frames answers those pings, and the test sees it.
  3. A ping sent after it is answered normally: the stream is still in step.
  4. STM32H7 FreeRTOS only: a burst of 12 pings sent without waiting fills the
     4-deep TC queue. Every ping gets exactly one outcome: TM(1,1) and TM(1,7),
     or TM(1,2) with code 0x0008 (queue full). None is lost without a report.

Usage:
    # Terminal 1: start Renode with the target image (see the .resc files)
    renode renode/stm32h750_obsw.resc        # or renode/zynqmp_obsw.resc
    # Terminal 2:
    python3 renode/test_framing.py --target stm32h7-freertos
    python3 renode/test_framing.py --target stm32h7-superloop
    python3 renode/test_framing.py --target zynqmp

Exit status: 0 all checks pass, 1 a check failed, 2 Renode not reachable.
Not run in CI (Renode tests are local; see docs/known-limits.md).
"""

import argparse
import os
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import proto  # noqa: E402

FAIL_BUSY = 0x0008
OVERSIZE = 600        # body length: too long for every target's TC buffer
BURST = 12            # pings sent back to back (FreeRTOS queue holds 4)


def ping(seq):
    """TC(17,1) with its own sequence count, wrapped in a type-0x01 frame."""
    tc = bytearray(proto.build_ping())
    tc[2] = 0xC0 | ((seq >> 8) & 0x3F)
    tc[3] = seq & 0xFF
    return bytes([proto.FRAME_TC]) + struct.pack(">H", len(tc)) + bytes(tc)


def read_quiet(sock, quiet=1.5, limit=10.0):
    """Read until no byte arrives for `quiet` s (or `limit` s in total)."""
    raw, end = b"", time.monotonic() + limit
    sock.settimeout(quiet)
    while time.monotonic() < end:
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            break
        if not chunk:
            break
        raw += chunk
    return raw


def parse(raw):
    """Return (number of 0xFF, list of TM packets) from a downlink stream."""
    eots, tms, i = 0, [], 0
    while i < len(raw):
        kind = raw[i]
        if kind == proto.SYNC_EOT:
            eots += 1
            i += 1
        elif kind in (proto.FRAME_TM, proto.FRAME_ACT) and i + 3 <= len(raw):
            n = struct.unpack(">H", raw[i + 1:i + 3])[0]
            body = raw[i + 3:i + 3 + n]
            if kind == proto.FRAME_TM and len(body) >= 9:
                tms.append(body)
            i += 3 + n
        else:
            raise AssertionError(f"unexpected byte 0x{kind:02X} at {i} in the downlink")
    return eots, tms


def s1_reports(tms):
    """{TC seq count: [(subservice, failure code or None), ...]} from TM(1,x)."""
    out = {}
    for b in tms:
        if b[7] != 1:
            continue
        app = b[17:]
        seq = struct.unpack(">H", app[2:4])[0] & 0x3FFF
        code = struct.unpack(">H", app[4:6])[0] if len(app) >= 6 else None
        out.setdefault(seq, []).append((b[8], code))
    return out


def check(ok, label):
    print(f"  [{'PASS' if ok else 'FAIL'}] {label}")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--target", required=True,
                    choices=["stm32h7-freertos", "stm32h7-superloop", "zynqmp"])
    args = ap.parse_args()
    print(f"=== UART framing test ({args.target}, Renode) ===\n")

    try:
        sock = proto.connect()
    except OSError as e:
        print(f"ERROR: cannot connect: {e}")
        return 2
    time.sleep(2.0)
    read_quiet(sock, quiet=1.0)          # boot banner and boot TM
    ok = True

    print("1. Frame of length 0")
    sock.sendall(bytes([proto.FRAME_TC, 0x00, 0x00]))
    eots, _ = parse(read_quiet(sock))
    ok &= check(eots == 1, f"one 0xFF (got {eots})")

    print(f"2. Frame with a {OVERSIZE} B body of ping frames")
    inner = ping(0x3FF0)
    body = inner * (OVERSIZE // len(inner))
    body += bytes(OVERSIZE - len(body))
    sock.sendall(bytes([proto.FRAME_TC]) + struct.pack(">H", OVERSIZE) + body)
    eots, tms = parse(read_quiet(sock))
    ok &= check(eots == 1, f"one 0xFF (got {eots})")
    ok &= check(0x3FF0 not in s1_reports(tms), "the pings inside the body were not run")
    ok &= check(not any(b[7] == 17 for b in tms), "no TM(17,2)")

    print("3. Ping after it")
    sock.sendall(ping(1))
    eots, tms = parse(read_quiet(sock))
    rep = s1_reports(tms).get(1, [])
    ok &= check(eots == 1, f"one 0xFF (got {eots})")
    ok &= check([s for s, _ in rep] == [1, 7], f"TM(1,1) then TM(1,7) (got {rep})")
    ok &= check(any(b[7] == 17 and b[8] == 2 for b in tms), "TM(17,2) pong")

    if args.target == "stm32h7-freertos":
        print(f"4. Burst of {BURST} pings into the 4-deep TC queue")
        seqs = list(range(100, 100 + BURST))
        sock.sendall(b"".join(ping(s) for s in seqs))
        eots, tms = parse(read_quiet(sock, quiet=2.0, limit=20.0))
        rep = s1_reports(tms)
        accepted = [s for s in seqs if [x for x, _ in rep.get(s, [])] == [1, 7]]
        busy = [s for s in seqs if rep.get(s) == [(2, FAIL_BUSY)]]
        ok &= check(eots == BURST, f"one 0xFF per frame (got {eots} for {BURST})")
        lost = len(seqs) - len(accepted) - len(busy)
        ok &= check(sorted(accepted + busy) == seqs,
                    f"each ping has one outcome: {len(accepted)} run, "
                    f"{len(busy)} TM(1,2) 0x0008, {lost} without a report")
        ok &= check(len(busy) > 0, "the queue filled at least once (else the check proves nothing)")

    sock.close()
    print("\nRESULT:", "ALL CHECKS PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
