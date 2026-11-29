"""Tests for SRDB CSV import/export round-trip."""
from __future__ import annotations

import csv
import json
import tempfile
from pathlib import Path

import pytest

from obsw_srdb.loader import SRDBLoader
from obsw_srdb.csv_io import export_csv, import_csv

pytestmark = pytest.mark.requirement("OBSW-SRS-224")

DATA_DIR = Path(__file__).parent.parent / "data"


class TestCsvIoSuite:

    def test_export_creates_all_files(self) -> None:
        """export_csv creates parameters, telecommands, events, hk_sets CSV."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            files = {f for f in Path(tmp).iterdir()}
            names = {f.name for f in files}
            assert "parameters.csv" in names
            assert "telecommands.csv" in names
            assert "events.csv" in names
            assert "hk_sets.csv" in names

    def test_round_trip_parameters(self) -> None:
        """Parameters survive export → import unchanged."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
            assert len(srdb.parameters) == len(srdb2.parameters)
            for p1, p2 in zip(srdb.parameters, srdb2.parameters):
                assert p1.id == p2.id
                assert p1.name == p2.name
                assert p1.type == p2.type
                assert p1.unit == p2.unit

    def test_round_trip_events(self) -> None:
        """Events survive export → import unchanged."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
            assert len(srdb.events) == len(srdb2.events)
            for e1, e2 in zip(srdb.events, srdb2.events):
                assert e1.id == e2.id
                assert e1.name == e2.name
                assert e1.severity == e2.severity
                assert e1.safe_trigger == e2.safe_trigger
                assert ([(a.name, a.type) for a in e1.auxiliary_data]
                        == [(a.name, a.type) for a in e2.auxiliary_data])
            aux = {e.name: [(a.name, a.type.value) for a in e.auxiliary_data]
                   for e in srdb2.events}
            assert aux["temperature_hard_limit"] == [("value", "float32")]

    def test_round_trip_telecommands(self) -> None:
        """Telecommands survive export → import unchanged."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
            assert len(srdb.telecommands) == len(srdb2.telecommands)
            for tc1, tc2 in zip(srdb.telecommands, srdb2.telecommands):
                assert tc1.name == tc2.name
                assert tc1.service == tc2.service
                assert tc1.subservice == tc2.subservice
                assert tc1.safe_allowed == tc2.safe_allowed
                assert [p.count_from for p in tc1.parameters] == \
                       [p.count_from for p in tc2.parameters]

    def test_round_trip_hk_sets(self) -> None:
        """HK sets survive export → import unchanged."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
            assert len(srdb.hk_sets) == len(srdb2.hk_sets)
            for h1, h2 in zip(srdb.hk_sets, srdb2.hk_sets):
                assert h1.id == h2.id
                assert h1.parameters == h2.parameters

    def test_round_trip_whole_model(self) -> None:
        """The whole SRDB, descriptions of TC arguments and event aux data
        included, survives export -> import unchanged (#149)."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
        assert srdb2.model_dump() == srdb.model_dump()
        aux = {e.name: [a.description for a in e.auxiliary_data] for e in srdb2.events}
        assert aux["temperature_hard_limit"] == [
            "Monitored value at the limit crossing, in raw counts (S12 reports float32)"]

    def test_round_trip_descriptions_with_separators(self) -> None:
        """Descriptions keep ';', ':', ',', quotes, newlines and None."""
        srdb = SRDBLoader.load(DATA_DIR)
        awkward = ['a; b: c, "d"\nnext line', None]
        tc = srdb.telecommands[2]          # define_hk_structure: 4 arguments
        for p, d in zip(tc.parameters, awkward * 2):
            p.description = d
        ev = next(e for e in srdb.events if e.auxiliary_data)
        ev.auxiliary_data[0].description = awkward[0]
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            srdb2 = import_csv(tmp, srdb.spacecraft)
        assert srdb2.model_dump() == srdb.model_dump()

    def test_import_without_description_columns(self) -> None:
        """A CSV written before #149 (no description columns) still imports."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            for name, column in (("telecommands.csv", "parameter_descriptions"),
                                 ("events.csv", "auxiliary_descriptions")):
                path = Path(tmp) / name
                with open(path, newline="") as f:
                    rows = list(csv.DictReader(f))
                with open(path, "w", newline="") as f:
                    fields = [k for k in rows[0] if k != column]
                    w = csv.DictWriter(f, fieldnames=fields, extrasaction="ignore")
                    w.writeheader()
                    w.writerows(rows)
            srdb2 = import_csv(tmp, srdb.spacecraft)
        assert [len(tc.parameters) for tc in srdb2.telecommands] == \
               [len(tc.parameters) for tc in srdb.telecommands]
        assert all(p.description is None
                   for tc in srdb2.telecommands for p in tc.parameters)
        assert all(a.description is None
                   for e in srdb2.events for a in e.auxiliary_data)

    def test_import_rejects_description_count_mismatch(self) -> None:
        """A description array whose length differs from the items is an error."""
        srdb = SRDBLoader.load(DATA_DIR)
        with tempfile.TemporaryDirectory() as tmp:
            export_csv(srdb, tmp)
            path = Path(tmp) / "events.csv"
            with open(path, newline="") as f:
                rows = list(csv.DictReader(f))
            row = next(r for r in rows if r["auxiliary_data"])
            row["auxiliary_descriptions"] = json.dumps(["one", "two"])
            with open(path, "w", newline="") as f:
                w = csv.DictWriter(f, fieldnames=list(rows[0]))
                w.writeheader()
                w.writerows(rows)
            with pytest.raises(ValueError, match="JSON array of 1 descriptions"):
                import_csv(tmp, srdb.spacecraft)
