#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest `modpreset_fx` (OS-MODSOUND T2): the factory presets of the insert effects (modules/effects/<id>/module.json).

usage: modpreset_fx_test.py REPO_ROOT

Every effect that carries descriptor presets (ABI 1.12) has four to six of them; each name is printable ASCII of at most 15 characters and unique;
every parameter a preset names exists, and its value lies inside that parameter's range (whole for int and bool); the six effects of T2 (biquad,
crush, drive, envfilter, fold, phaser) list every parameter in every preset, and no two presets of an effect are the same sound. A value that is
not a float32 (0.8, 3.2) would be stored rounded and read back different: every value must survive a float32 round trip unchanged.
"""
import json
import os
import struct
import sys

FAILS = []
EFFECTS = ["autopan", "biquad", "chorus", "comp", "crush", "drive", "envfilter", "fold", "phaser", "pingpong", "wide"]
ALL_LISTED = {"biquad", "crush", "drive", "envfilter", "fold", "phaser"}  # T2: every parameter in every preset
NAME_MAX = 15  # O3M_PRESET_NAME_MAX (16) counts the NUL


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("FAIL: " + msg)


def f32(v):
    return struct.unpack("<f", struct.pack("<f", float(v)))[0]


def main(root):
    with open(os.path.join(root, "tests", "modpreset_legacy.json")) as f:  # the presets of origin/dev before OS-MODSOUND: values pinned, not only names
        legacy = json.load(f)["effects"]
    for stem in EFFECTS:
        with open(os.path.join(root, "modules", "effects", stem, "module.json")) as f:
            spec = json.load(f)
        presets = spec.get("presets", [])
        by_name = {p["name"]: p for p in spec["params"]}
        check(4 <= len(presets) <= 6, "%s: %d presets, want 4 to 6" % (stem, len(presets)))
        check(spec.get("abi", "1.12") == "1.12", "%s: presets need abi 1.12, the manifest says %s" % (stem, spec.get("abi")))
        names, rows = set(), set()
        have = {pr["name"]: pr["values"] for pr in presets}
        for lname, lvalues in legacy.get(stem, {}).items():
            check(have.get(lname) == lvalues, "%s/%s: the original preset is gone or changed its values" % (stem, lname))
        for pr in presets:
            where = "%s/%s" % (stem, pr["name"])
            check(0 < len(pr["name"]) <= NAME_MAX and all(32 <= ord(c) < 127 for c in pr["name"]), where + ": name is 1..%d printable ASCII" % NAME_MAX)
            check(pr["name"] not in names, where + ": duplicate name")
            names.add(pr["name"])
            vals = pr["values"]
            if stem in ALL_LISTED:
                want = {p["name"] for p in spec["params"] if p.get("type") != "key"}
                check(set(vals) == want, where + ": must set every parameter, missing %s" % sorted(want - set(vals)))
            for pname, v in vals.items():
                p = by_name.get(pname)
                check(p is not None, where + ": no parameter '%s'" % pname)
                if p is None or p.get("type") == "key":
                    continue
                check(f32(p["min"]) <= f32(v) <= f32(p["max"]), where + ": %s = %s outside %s..%s" % (pname, v, p["min"], p["max"]))
                check(f32(v) == float(v), where + ": %s = %s is not exact in float32" % (pname, v))
                if p.get("type", "float") != "float":
                    check(float(v) == int(v), where + ": %s = %s must be whole" % (pname, v))
            row = tuple(sorted((k, f32(v)) for k, v in vals.items()))
            check(row not in rows, where + ": same values as an earlier preset")
            rows.add(row)
    if FAILS:
        print("%d failure(s)" % len(FAILS))
        return 1
    print("modpreset_fx: %d effects ok" % len(EFFECTS))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
