"""Widen character-part mesh header boxes that their own vertices escape.

Symptom (2026-11-30): the Goblin Guardian's (LIST_NPC 219) name and HP bar sat
in its antlers. The overhead label stands at the model's height
(`CObjCHAR::GetOverheadZ` -> `m_fStature` = `::getModelHeight`), and the engine
measures that height from each part mesh's ZMS **header** box
(`load_mesh_minmax`, read eagerly at load; the vertices are never consulted).
The Goblin Guardian's headers stop well short of its vertices:

    NPC\\ETC\\GOBLINKING\\BODY01.ZMS  header z 174..176 cm, vertices 132..264
    NPC\\ETC\\GOBLINKING\\BODY02.ZMS  header z   0..191 cm, vertices -17..263
    NPC\\ETC\\GOBLINKING\\BODY03.ZMS  header z  13..14  cm, vertices  -1..98

so the client took a 264 cm model for a 191 cm one and drew the label at 72%
of its height -- exactly where the screenshot had it. A retail exporter fault:
134 of the 877 meshes under NPC\\ carry such a box (dragons, penguins,
Nepenthes, the Tombstone, castle-gear arms ...), 107 of them too low at the top.

The same box feeds everything that asks a character how big it is, and every
one of those gets more right, never less: the label and the damage digits
(`GetOverheadZ`), the crit effect's anchor, the label's depth pull and lift
(`AdjustLabelForModelSize`, `getVisibleRadius`), the Monster Inspector's
framing, and the engine's culling and click boxes (a part sticking out of its
box could be culled while on screen, and could not be clicked).

Fix: each mesh whose vertices pass its header box by more than `SLACK_CM` on
any side gets the **union** of the two -- a box never shrinks, so nothing that
was inside one before is outside it now. Only the 24 header bytes change
(min/max, file units: metres for v7/v8, cm for v5/v6), nothing else in the
file. Scope is the character parts (NPC, PAT, AVATAR, WEAPON); map-object
meshes (Junon, Karkia, Skaaj: 22 found) are left alone -- their culling goes
through the patch boxes, a separate story (doc/zsc-bounding-boxes.md).

Re-run after importing a model from another dump. Idempotent. Originals in
build/zms-bounds/orig/ with a manifest (hash before/after); --verify checks
every listed file still holds the written box and every scoped mesh is
covered; --restore puts the originals back (refuses a file changed since).
Client-only: re-bake the VFS. The server never reads meshes.

    python scripts/fix-zms-bounds.py --dry-run
    python scripts/fix-zms-bounds.py
    python scripts/fix-zms-bounds.py --verify
    python scripts/fix-zms-bounds.py --restore
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, ".."))
sys.path.insert(0, HERE)

from rosefmt import zms  # noqa: E402
from rosefmt.binio import FormatError, read_cstr  # noqa: E402

DATA_3D = os.path.join(REPO, "data", "3DDATA")
SCOPE = ("NPC", "PAT", "AVATAR", "WEAPON")
OUT_DIR = os.path.join(REPO, "build", "zms-bounds")
ORIG_DIR = os.path.join(OUT_DIR, "orig")
MANIFEST = os.path.join(OUT_DIR, "manifest.json")
SLACK_CM = 1.0


def sha(b):
    return hashlib.sha256(b).hexdigest()


def rel(path):
    return os.path.relpath(path, DATA_3D).replace("\\", "/")


def scoped_paths():
    for area in SCOPE:
        top = os.path.join(DATA_3D, area)
        for root, _, names in os.walk(top):
            for n in sorted(names):
                if n.upper().endswith(".ZMS"):
                    yield os.path.join(root, n)


def box_offset(blob):
    """Byte offset of the 3f min / 3f max pair (after the magic and u32 format)."""
    _, o = read_cstr(blob, 0)
    return o + 4


def plan_one(path):
    """(blob, new_min, new_max, escape_cm) when the vertices escape the box, else None."""
    blob = open(path, "rb").read()
    try:
        m = zms.parse(blob)
    except FormatError:
        return None
    if m.positions is None or not len(m.positions):
        return None
    vlo = m.positions.min(axis=0).astype(float)
    vhi = m.positions.max(axis=0).astype(float)
    lo = [float(v) for v in m.bbox_min]
    hi = [float(v) for v in m.bbox_max]
    escape = max(max(lo[i] - vlo[i], vhi[i] - hi[i]) for i in range(3)) * m.scale_cm
    if escape <= SLACK_CM:
        return None
    new_lo = [min(lo[i], vlo[i]) for i in range(3)]
    new_hi = [max(hi[i], vhi[i]) for i in range(3)]
    return blob, new_lo, new_hi, escape


def patched(blob, lo, hi):
    o = box_offset(blob)
    return blob[:o] + struct.pack("<6f", *lo, *hi) + blob[o + 24:]


def covered(path):
    """True when the header box holds every vertex (within the slack)."""
    return plan_one(path) is None


def apply(dry):
    manifest = {}
    if os.path.exists(MANIFEST):
        manifest = json.load(open(MANIFEST))
    changes = []
    for path in scoped_paths():
        p = plan_one(path)
        if p:
            changes.append((path, p))
    print("%d meshes under %s escape their header box by > %.0f cm"
          % (len(changes), "/".join(SCOPE), SLACK_CM))
    for path, (blob, lo, hi, esc) in sorted(changes, key=lambda c: -c[1][3])[:20]:
        print("  %6.0f cm  %s" % (esc, rel(path)))
    if dry:
        print("dry run: nothing written")
        return 0
    os.makedirs(ORIG_DIR, exist_ok=True)
    for path, (blob, lo, hi, esc) in changes:
        key = rel(path)
        new = patched(blob, lo, hi)
        if key not in manifest:
            dst = os.path.join(ORIG_DIR, key)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(path, dst)
            manifest[key] = {"before": sha(blob)}
        open(path, "wb").write(new)
        # Re-read: the file must parse, hold every vertex, and differ only in the box.
        back = open(path, "rb").read()
        zms.parse(back)
        if not covered(path):
            raise SystemExit("%s: box still escaped after writing" % key)
        o = box_offset(back)
        if back[:o] != blob[:o] or back[o + 24:] != blob[o + 24:]:
            raise SystemExit("%s: bytes outside the box changed" % key)
        manifest[key]["after"] = sha(back)
    json.dump(manifest, open(MANIFEST, "w"), indent=1, sort_keys=True)
    print("wrote %d meshes; originals in %s" % (len(changes), os.path.relpath(ORIG_DIR, REPO)))
    return 0


def verify():
    bad = 0
    manifest = json.load(open(MANIFEST)) if os.path.exists(MANIFEST) else {}
    for key, h in sorted(manifest.items()):
        path = os.path.join(DATA_3D, key)
        if not os.path.exists(path) or sha(open(path, "rb").read()) != h.get("after"):
            print("changed since written: %s" % key)
            bad += 1
    escaping = [rel(p) for p in scoped_paths() if not covered(p)]
    for key in escaping:
        print("escapes its box: %s" % key)
    bad += len(escaping)
    print("%d written meshes checked, %d problems" % (len(manifest), bad))
    return 1 if bad else 0


def restore():
    if not os.path.exists(MANIFEST):
        print("nothing to restore")
        return 0
    manifest = json.load(open(MANIFEST))
    for key, h in manifest.items():
        path = os.path.join(DATA_3D, key)
        if os.path.exists(path) and sha(open(path, "rb").read()) != h.get("after"):
            raise SystemExit("%s changed since it was written; refusing" % key)
    for key in manifest:
        shutil.copyfile(os.path.join(ORIG_DIR, key), os.path.join(DATA_3D, key))
    os.remove(MANIFEST)
    print("restored %d meshes" % len(manifest))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--dry-run", action="store_true")
    g.add_argument("--verify", action="store_true")
    g.add_argument("--restore", action="store_true")
    a = ap.parse_args()
    if a.verify:
        return verify()
    if a.restore:
        return restore()
    return apply(a.dry_run)


if __name__ == "__main__":
    sys.exit(main())
