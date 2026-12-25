"""
Helpers for the system tests: build a wire protocol v5 input stream for
obsw_sim and parse its output.

Kept out of conftest.py so that tests import them by a name no other test
directory uses: `from conftest import ...` picks whichever conftest.py pytest
loaded first, and with srdb/tests in the same run that is the wrong one (#153).
"""

from __future__ import annotations

import binascii
import struct
from dataclasses import dataclass, field
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

FRAME_TC = 0x01
FRAME_SENSOR = 0x02
FRAME_ACTUATOR = 0x03
# obsw_actuator_frame_t, wire protocol v5: dipole xyz, torque xyz, controller,
# sim_time, thrust xyz
ACTUATOR_FMT = "<3f3fBf3f"
FRAME_TM = 0x04
END_OF_TICK = 0xFF

# HK set IDs and parameter IDs used by the tests (srdb/data)
HK_DHS_OBC = 3
HK_AOCS = 4
HK_AOCS_POINTING = 8
PARAM_OBC_TEMPERATURE = 0x0001
PARAM_OBC_UPTIME = 0x0004
PARAM_BDOT_GAIN = 0x20A0

# TM(1,2) failure codes (include/obsw/pus/s1.h)
FAIL_ILLEGAL_SVC = 0x0002
FAIL_ILLEGAL_SUBSVC = 0x0003
FAIL_ILLEGAL_APP_DATA = 0x0005
FAIL_MEM_ACCESS = 0x0006
FAIL_MODE_GATED = 0x0007
PARAM_THRUSTER_MAX_FORCE = 0x3021
FAIL_CHECKSUM = 0x0009

# obc_mode enumeration (srdb/data/parameters.yaml)
MODE_STANDBY, MODE_SAFE, MODE_NOMINAL = 0, 1, 2


@dataclass
class Tm:
    service: int
    subservice: int
    app: bytes
    time: int = 0  # 4-byte time field of the PUS-C TM secondary header
    seq: int = 0   # CCSDS packet sequence count (14 bits)

    @property
    def tc_seq(self) -> int:
        """Sequence count of the TC a TM(1,x) report refers to."""
        return struct.unpack(">H", self.app[2:4])[0] & 0x3FFF

    @property
    def failure_code(self) -> int:
        return struct.unpack(">H", self.app[4:6])[0]


@dataclass
class Output:
    """Ordered sim output: ('tm', Tm), ('act', bytes) or ('eot', None)."""
    events: list[tuple[str, object]] = field(default_factory=list)

    @property
    def tms(self) -> list[Tm]:
        return [e for k, e in self.events if k == "tm"]  # type: ignore[misc]

    def s1_for(self, seq: int) -> list[Tm]:
        return [t for t in self.tms if t.service == 1 and t.tc_seq == seq]

    def hk(self, set_id: int) -> list[bytes]:
        return [t.app[1:] for t in self.tms
                if t.service == 3 and t.subservice == 25 and t.app[0] == set_id]


def tc_packet(svc: int, sub: int, app: bytes = b"", seq: int = 0x3FFF,
              apid: int = 0x010) -> bytes:
    """A PUS-C TC space packet ending in its CRC-16/CCITT (#173)."""
    body = bytes([0x11, svc, sub, 0x00, 0x00]) + app
    pkt = struct.pack(">HHH", 0x1800 | apid, 0xC000 | seq, len(body) + 1) + body
    return pkt + struct.pack(">H", binascii.crc_hqx(pkt, 0xFFFF))


class Stream:
    """Builds a wire protocol v5 input stream."""

    def __init__(self) -> None:
        self.data = b""
        self.seq = 0
        self.sim_time = 0.0

    def tc(self, svc: int, sub: int, app: bytes = b"", apid: int = 0x010,
           corrupt: bool = False) -> int:
        """Append a PUS-C TC; returns its sequence count. With corrupt, one bit
        of the last application data byte is flipped after the CRC is computed."""
        self.seq += 1
        pkt = tc_packet(svc, sub, app, self.seq, apid)
        if corrupt:
            pkt = pkt[:-3] + bytes([pkt[-3] ^ 0x01]) + pkt[-2:]
        self.data += bytes([FRAME_TC]) + struct.pack(">H", len(pkt)) + pkt
        return self.seq

    def ticks(self, n: int, dt: float = 0.1, temperature_raw: int | None = None) -> None:
        """Append n sensor frames, dt seconds apart. AOCS sensors are invalid; the
        thermal input is valid with temperature_raw (SRDB counts) when given."""
        for _ in range(n):
            self.sim_time += dt
            thermal = struct.pack("<hB", temperature_raw or 0, temperature_raw is not None)
            self.sensor(bytes(13 + 17 + 13) + struct.pack("<f", self.sim_time) + thermal)

    def attitude_ticks(self, n: int, q: tuple[float, float, float, float],
                       dt: float = 0.1) -> None:
        """Append n sensor frames with a valid star tracker at attitude q
        (body to ECI, [w, x, y, z]), a valid gyro at rest and no magnetometer."""
        for _ in range(n):
            self.sim_time += dt
            self.sensor(struct.pack("<3fB4fB3fBfhB", 0.0, 0.0, 0.0, 0, *q, 1,
                                    0.0, 0.0, 0.0, 1, self.sim_time, 0, 0))

    def start_burn(self, duration: float, force: tuple[float, float, float]) -> int:
        """TC(8,1) function 5: burn with force [N] for duration [s]."""
        return self.tc(8, 1, struct.pack(">HB4f", 5, 16, duration, *force))

    def stop_burn(self) -> int:
        """TC(8,1) function 6: end any burn."""
        return self.tc(8, 1, struct.pack(">HB", 6, 0))

    def set_pointing(self, q: tuple[float, float, float, float] | None) -> int:
        """TC(8,1) function 4: inertial target q, or back to nadir when None."""
        if q is None:
            return self.tc(8, 1, struct.pack(">HBB", 4, 1, 0))
        return self.tc(8, 1, struct.pack(">HBB4f", 4, 17, 1, *q))

    def sensor(self, body: bytes) -> None:
        """Append a type-0x02 frame with an arbitrary body."""
        self.data += bytes([FRAME_SENSOR]) + struct.pack(">H", len(body)) + body

    def nominal(self) -> int:
        """TC(8,1) function 1: recover to NOMINAL."""
        return self.tc(8, 1, struct.pack(">HB", 1, 0))


def parse(out: bytes) -> Output:
    res, i = Output(), 0
    while i < len(out):
        kind = out[i]
        if kind == END_OF_TICK:
            res.events.append(("eot", None))
            i += 1
            continue
        n = struct.unpack(">H", out[i + 1:i + 3])[0]
        body = out[i + 3:i + 3 + n]
        i += 3 + n
        if kind == FRAME_TM:
            res.events.append(("tm", Tm(body[7], body[8], body[17:],
                                        struct.unpack(">I", body[13:17])[0],
                                        struct.unpack(">H", body[2:4])[0] & 0x3FFF)))
        elif kind == FRAME_ACTUATOR:
            res.events.append(("act", body))
        else:
            raise AssertionError(f"unexpected frame type 0x{kind:02X} from obsw_sim")
    return res
