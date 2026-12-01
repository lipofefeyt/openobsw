"""
System tests: drive the real obsw_sim binary over wire protocol v4.

The binary is taken from $OBSW_SIM, else build/sim/obsw_sim. Each test
builds one input stream (TC and sensor frames), runs the sim to EOF and
inspects the ordered output. Stream building and parsing are in
obsw_systest.py; this file holds only pytest hooks and fixtures.
"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

import pytest

from obsw_systest import REPO, Output, Stream, parse


def pytest_configure(config: pytest.Config) -> None:
    config.addinivalue_line("markers", "requirement(id): SRS requirement verified by the test")


@pytest.fixture(scope="session")
def sim_path() -> Path:
    explicit = os.environ.get("OBSW_SIM")
    path = Path(explicit or REPO / "build" / "sim" / "obsw_sim")
    if not path.exists():
        # CI sets OBSW_SIM, so a missing binary there is a failure, not a skip
        if explicit:
            pytest.fail(f"OBSW_SIM={explicit} does not exist")
        pytest.skip(f"obsw_sim not built at {path} (set OBSW_SIM)")
    return path


@pytest.fixture
def run(sim_path: Path):
    def _run(stream: Stream) -> Output:
        proc = subprocess.run([str(sim_path)], input=stream.data,
                              capture_output=True, timeout=20, check=True)
        return parse(proc.stdout)
    return _run


@pytest.fixture
def run_process(sim_path: Path):
    """Run the sim without checking its exit status."""
    def _run(stream: Stream) -> subprocess.CompletedProcess:
        return subprocess.run([str(sim_path)], input=stream.data,
                              capture_output=True, timeout=20)
    return _run
