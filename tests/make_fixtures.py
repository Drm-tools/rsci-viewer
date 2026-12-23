#!/usr/bin/env python3
"""Writes tests/data: packets of tools/rsci_sim.py, each with a 32-bit length in front."""
import pathlib
import random
import struct
import sys
import types

here = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "tools"))
sys.dont_write_bytecode = True
import rsci_sim as sim  # noqa: E402

(here / "data").mkdir(exist_ok=True)
for mode in "BDE":
    random.seed(1)
    ch = sim.Channel(mode == "E")
    ch.update(3.0)
    af = sim.af_packet(sim.build(0, 3.0, ch, types.SimpleNamespace(mode=mode, profile="D")), 7)
    for name, items in (("af", [af]), ("fec", sim.pft_fragments(af, 7, 1400, 3)), ("pft", sim.pft_fragments(af, 7, 500, 0))):
        (here / "data" / f"{name}_{mode}.bin").write_bytes(b"".join(struct.pack(">I", len(i)) + i for i in items))
