#!/usr/bin/env python3
"""Writes test packets of tools/rsci_sim.py, each with a 32-bit length in front.

The build runs this: make_fixtures.py OUTPUT_DIRECTORY

af_*, fec_*, pft_*  one packet per robustness mode, whole and as fragments
rev_*               one packet per RSCI revision, from a receiver in the south and west
"""
import pathlib
import random
import struct
import sys
import types

here = pathlib.Path(__file__).resolve().parent
output = pathlib.Path(sys.argv[1])
sys.path.insert(0, str(here.parent / "tools"))
sys.dont_write_bytecode = True
import rsci_sim as sim  # noqa: E402

sim.time.time = lambda: 1798034400.0  # 2026-12-23 14:00 UTC, so that every run gives the same files


def packet(**options):
    defaults = dict(mode="B", profile="D", revision="5.0", audio_units=10, latitude=47.4917, longitude=19.0375)
    a = types.SimpleNamespace(**{**defaults, **options})
    random.seed(1)
    ch = sim.Channel(a.mode == "E")
    ch.update(3.0)
    return sim.af_packet(sim.build(0, 3.0, ch, a), 7)


def write(name, items):
    (output / f"{name}.bin").write_bytes(b"".join(struct.pack(">I", len(i)) + i for i in items))


output.mkdir(parents=True, exist_ok=True)
for mode in "BDE":
    af = packet(mode=mode)
    write(f"af_{mode}", [af])
    write(f"fec_{mode}", sim.pft_fragments(af, 7, 1400, 3))
    write(f"pft_{mode}", sim.pft_fragments(af, 7, 500, 0))
for revision in sim.REVISIONS:
    south_west = dict(revision=revision, latitude=-33.25, longitude=-70.75)
    # 4.0 reports CELP and HVXC, with up to 40 units; in 5.0, 17 + n means n units and some unknown
    units = {"4.0": 20, "5.0": 23}.get(revision, 10)
    write(f"rev_{revision}", [packet(audio_units=units, **south_west)])
    if sim.REVISIONS[revision] >= (3, 2):
        write(f"rev_{revision}_G", [packet(profile="G", **south_west)])
