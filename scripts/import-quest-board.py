#!/usr/bin/env python3
"""Import the retail Quest Board as LIST_NPC 1800 and stand one in five towns.

The user's ask (2026-11-28): the "Quest Board" model from the retail dumps as a town object
players click, row **1800** (the client special-cases that row and opens its own window
instead of a dialog, so the C++ side hard-codes the number), placed in the five town zones
below. Data only: the window is the client's, written in parallel.

The art
-------
  * **Mesh** ``QUESTBOARD.ZMS`` is byte-identical in Jrose, 668, tsuki and Rose Brasil
    (md5 3ee54edf...). One bone in its table (skeleton bone 0), every vertex on it, so any
    skeleton with a bone 0 fits. v8, pool 0, 343 vertices, 312 faces. Bounds +-337.5 x
    +-45.4 x 0..376.7 cm -- the ZMS stores metres, like every NPC mesh (Mayor Darren's parts
    read 165 cm tall, a player is ~180).
  * **Texture**: 668's ``QUESTBOARD.DDS`` (256x256 DXT1, full 9-level mip chain). Jrose's is
    the same picture with no mips; Brasil's is a DXT5 re-encode. The notice side
    ("Questboard" plaque, pinned papers) is on the mesh's -Y face -- an NPC's front -- and
    "QUEST" in big letters is painted on the back.
  * **Skeleton and idle**: Jrose / 668 / tsuki rig it on ``NPC\\plant\\plant001\\plant.ZMD`` +
    ``MOTION\\plant\\plant.ZMO``, which we do not ship. Rose Brasil ships its own pair
    (``NPC\\NPC\\QUESTBOARD\\QUESTBOARD.ZMD``, ``MOTION\\NPC\\QUESTBOARD\\QUESTBOARD.ZMO``):
    its ZMO is byte-identical to Jrose's plant.ZMO, and its ZMD is Jrose's plant.ZMD minus
    the second dummy point (same two bones, b1_pelvis at the origin + B1_ROOT01). Brasil
    uses it with this very mesh, so it is taken as is. The idle holds bone 0 on its bind
    pose: the board stands still.
  * Files land under ``3Ddata\\NPC\\ETC\\QUESTBOARD\\`` (mesh, texture, skeleton) and
    ``3Ddata\\MOTION\\NPC\\QUESTBOARD\\`` (the clip), our tree's layout.
  * One ``PART_NPC.ZSC`` object (668's object 985: the part with no transform, 668's
    material flags -- alpha test 128, no blend, identical in all three dumps) and one
    ``LIST_NPC.CHR`` entry (that skeleton, that object, the clip on anim slots 0-5 as
    Brasil does).
  * Jrose also has ``CLANBOARD.DDS`` (blue, "CLAN") and ``DUELBOARD.DDS`` (yellow, "DUEL"):
    the same UV layout on the same mesh, 256x256 DXT1 with full mips. Each would drop in as
    one more ZSC material + object (Jrose's objects 846/847 are exactly that). Not imported.

The row (LIST_NPC 1800)
-----------------------
Row 1800 was blank with a CHR hole, no map or regen point names it (all 1,666 map IFOs
scanned 2026-11-28) and no script reserves it. ``LIST_NPC_S.STL`` already held a key
``LNPC1800`` (id 1800) with an empty name in all five language blocks and no row pointing
at it: it is reused and named "Quest Board" in every block.

The row is a copy of **[Event Info] Judy (1201)**, Junon Polis' event NPC: type 999 (the
server spawns a placement only for 999, makes it invincible, `FLAG_CHEAT_INVINCIBLE`),
walk/run 0 (it never moves), no AI (col 16 blank: no aggro, no idle script), PvP state 0
(the NPC cursor, never the attack cursor). Set over the copy: name, model text
``questboard.mon``, size (col 4) = SIZE, face icon (col 29) 0 (the dialog portrait is unused:
no dialog), STL key ``LNPC1800``. Every other cell is Judy's.

There is no dialog anywhere: LIST_NPC has no .CON column -- an NPC's conversation is the
``con_file`` of its IFO placement, resolved to a LIST_EVENT row by file name -- and every
placement here leaves it **empty**. The server then gives the NPC event index 0
(``zonefile.cpp``: no name, no lookup), the client gets nothing to open, and
``audit-spawned-npcs.py`` skips it (it warns on a name with no LIST_EVENT row, such as
retail's ``EMPTY``).

Scale
-----
Size is a percentage (``NPC_SCALE``/100, client and server). Every dump ships the board at
**100**: 6.75 m wide and 3.77 m tall, the notices from ~0.8 m to ~3.3 m up -- twice the
height of a townsperson (our NPCs draw at ~2.0-2.1 m: Darren 165 cm x 1.2, Eva 160 x 1.3).
The user asked for roughly 3-4 m wide, so SIZE = **60**: 4.05 m wide, 2.26 m tall, the
notice board at ~0.5-2.0 m, a head taller than the NPCs around it. Jrose's placement in
Junon (1153 Duel Board, MAPS\\JUNON\\JPT01\\34_31.IFO, (549666, 538226), no rotation) is not
copied: our Junon has nothing there, and the town-centre spots below are better.

The five placements
-------------------
One NPC record (IFO lump 2, MOB) per zone, in the chunk file that contains it; world cm
(IFO position + 520000), z = the floor there. Facing: an NPC's front is -Y; the board turns
by `facing` degrees about Z (quaternion (0, 0, sin(a/2), cos(a/2)); 0 = notices to the
south, 180 = to the north). Each spot was picked on the zone's walk grid (``<FOLDER>.lnav``,
``rosefmt.lnav``): the board's footprint plus 0.5 m round it and 2.5 m in front is all
walkable reached floor, within 50 cm of level under the board, and no NPC within 4.5 m.
``--verify`` re-checks that against the current grid.

  zone  map file                       world x, y, z (cm)        facing  next to
  ----  -----------------------------  ------------------------  ------  -------------------------------
     2  JUNON\\JPT01\\35_32.IFO        565532, 524322,   -30       0     5 m north of the zone's start
                                                                       point, notices toward it (and the
                                                                       restore point 2 m beyond); the
                                                                       monument is 9 m east
    51  LUNAR\\LMT01\\33_33.IFO        536562, 508572,  1394    -164     6 m east of [Arumic Prophet]
                                                                       Olleck Basi (1173) by the plaza
                                                                       statue, facing the plaza's restore
                                                                       point 19 m north
    61  ELDEON\\EJT01\\34_36.IFO       544124, 456969,   699    -101     on the central platform, 6 m east
                                                                       of the start point, facing it and
                                                                       the restore point
    71  ORO\\TOWN\\32_32.IFO           520000, 527300,   394       0     on the axis of the pyramid's north
                                                                       stairway (the start point is on its
                                                                       top, 36 m south), 16 m NE of [Event
                                                                       Guide] Jalilla (2137), notices to
                                                                       the stairs
    86  KARKIA\\KCHURCH\\32_32.IFO     517000, 520900,  1500     180     in the nave, 6 m south of the start
                                                                       point, facing it; [Mage of Dreams]
                                                                       Ragia (4094) 36 m NE

The record copies its lump's ``obj_type`` (3, Karkia's maps 0) and fills ``map_x``/``map_y``
(the 2.5 m cell in the chunk, y from the north edge) as the retail records do where they
carry them; ai 0, name empty, con_file empty. A re-run replaces a 1800 record that differs
and leaves everything else in the file byte-identical (the codec round-trips every IFO).

Shipping
--------
The server reads LIST_NPC, LIST_NPC.CHR and the IFOs (it spawns the boards from them):
restart it. The client reads all of it from the VFS: bake (``scripts/pack.ps1``) and deploy
``data.idx`` + every ``rose*.vfs``. The five IFO edits make those zones' walk grids report
"stale" on the server (a warning; the grid's crc list covers every IFO): re-run
``python scripts/nav-bake.py 2 51 61 71 86``. Nothing in ``data/`` is loose-only here.

    python scripts/import-quest-board.py --dry-run
    python scripts/import-quest-board.py
    python scripts/import-quest-board.py --verify

Originals of every file touched (first run only): ``build/quest-board/orig/``. Undo by
record, never by restoring those files whole (other passes write the same tables): blank
row 1800, empty the LNPC1800 name, put the CHR hole back, drop the five IFO records.
"""
import argparse
import hashlib
import math
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from rosefmt import Chr, Stb, Stl, Zsc, ifo, lnav, zms  # noqa: E402

TESTCLIENTS = r"C:\Users\Thomas\Desktop\Testclients"
SRC_668 = os.path.join(TESTCLIENTS, r"668\Extracted")
SRC_BRAZIL = os.path.join(TESTCLIENTS, r"rose brazil\Extracted")
BUILD_DIR = os.path.join(ROOT, "build", "quest-board")

NPC_STB_REL = r"3DDATA\STB\LIST_NPC.STB"
NPC_STL_REL = r"3DDATA\STB\LIST_NPC_S.STL"
NPC_CHR_REL = r"3DDATA\NPC\LIST_NPC.CHR"
PART_ZSC_REL = r"3DDATA\NPC\PART_NPC.ZSC"

# ---- the art: (our path as the tables name it, source root, source path, md5)
MESH = r"3Ddata\NPC\ETC\QUESTBOARD\QUESTBOARD.ZMS"
TEXTURE = r"3Ddata\NPC\ETC\QUESTBOARD\QUESTBOARD.DDS"
SKELETON = r"3Ddata\NPC\ETC\QUESTBOARD\QUESTBOARD.ZMD"
CLIP = r"3Ddata\MOTION\NPC\QUESTBOARD\QUESTBOARD.ZMO"
FILES = (
    (MESH, SRC_668, r"3DDATA\NPC\ETC\QUESTBOARD\QUESTBOARD.ZMS", "3ee54edf50c5e1c97996ac17e36597bc"),
    (TEXTURE, SRC_668, r"3DDATA\NPC\ETC\QUESTBOARD\QUESTBOARD.DDS", "d13d76f9717bd024b694d19436fc4712"),
    (SKELETON, SRC_BRAZIL, r"3DDATA\NPC\NPC\QUESTBOARD\QUESTBOARD.ZMD", "22254dfad3eb933029f1277ead4498b7"),
    (CLIP, SRC_BRAZIL, r"3DDATA\MOTION\NPC\QUESTBOARD\QUESTBOARD.ZMO", "1d7a125b00e546251fdc072abc5e3a71"),
)
SRC_ZSC_OBJECT = 985                # 668's PART_NPC.ZSC object for the board
CHR_NAME = b"questboard"
CHR_SLOTS = (0, 1, 2, 3, 4, 5)      # Brasil's: every slot plays the idle

# ---- the row
ROW = 1800
TEMPLATE = 1201                     # [Event Info] Judy, Junon Polis
NAME = "Quest Board"
STRID = "LNPC1800"
SIZE = 60                           # % -> 4.05 m wide, 2.26 m tall (see the docstring)
C_NAME, C_MODEL, C_WALK, C_RUN, C_SIZE, C_AI, C_FACE, C_TYPE, C_STRID, C_PVP = \
    0, 1, 2, 3, 4, 16, 29, 27, 40, 43
CELLS = {C_NAME: NAME, C_MODEL: "questboard.mon", C_SIZE: SIZE, C_FACE: 0, C_STRID: STRID}
# the template cells the row depends on, checked so a changed template refuses
TEMPLATE_EXPECT = {C_WALK: b"0", C_RUN: b"0", C_AI: b"", C_TYPE: b"999", C_PVP: b"0"}

# ---- the placements: zone -> (map folder, chunk IFO, world x, y, z cm, facing deg, next to)
PLACEMENTS = {
    2: (r"3DDATA\MAPS\JUNON\JPT01", "35_32.IFO", 565532, 524322, -30, 0,
        "5 m north of the start point"),
    51: (r"3DDATA\MAPS\LUNAR\LMT01", "33_33.IFO", 536562, 508572, 1394, -164,
         "6 m east of [Arumic Prophet] Olleck Basi (1173)"),
    61: (r"3DDATA\MAPS\ELDEON\EJT01", "34_36.IFO", 544124, 456969, 699, -101,
         "6 m east of the start point, on the central platform"),
    71: (r"3DDATA\MAPS\ORO\TOWN", "32_32.IFO", 520000, 527300, 394, 0,
         "the pyramid's north stairway, 16 m NE of [Event Guide] Jalilla (2137)"),
    86: (r"3DDATA\MAPS\KARKIA\KCHURCH", "32_32.IFO", 517000, 520900, 1500, 180,
         "6 m south of the start point, in the nave"),
}
LNAV_FILE = {2: "JPT01", 51: "LMT01", 61: "EJT01", 71: "TOWN", 86: "KChurch"}
WORLD = 520000                      # IFO positions are zone-centre cm
CHUNK_CM, CELL_CM = 16000, 250
# the spot check: half the board's width at SIZE plus a margin, its depth, the walk in front
HALF_W, HALF_D, FRONT, LEVEL_CM, NPC_CLEAR = 260, 60, 250, 50, 450


def P(root, rel):
    return os.path.join(root, rel.replace("\\", "/"))


def find_ci(root, rel):
    """The file for a data-relative path, matched case-insensitively per component."""
    cur = root
    for part in rel.replace("\\", "/").split("/"):
        hit = [f for f in os.listdir(cur) if f.lower() == part.lower()] if os.path.isdir(cur) else []
        cur = os.path.join(cur, hit[0] if hit else part)
    return cur


def md5(path):
    return hashlib.md5(open(path, "rb").read()).hexdigest()


def tracked(ours):
    rels = [NPC_STB_REL, NPC_STL_REL, NPC_CHR_REL, PART_ZSC_REL]
    rels += [os.path.join(folder, chunk) for folder, chunk, *_ in PLACEMENTS.values()]
    return [find_ci(ours, rel) for rel in rels]


def keep_originals(ours):
    """Snapshot every file this script touches, once, before the first write."""
    for path in tracked(ours):
        dst = os.path.join(BUILD_DIR, "orig", os.path.relpath(path, ours))
        if os.path.isfile(path) and not os.path.isfile(dst):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(path, dst)


def b(v):
    return str(v).encode("latin-1")


# ---------------------------------------------------------------------- the art
def copy_art(ours, dry):
    for rel, src_root, src_rel, want in FILES:
        src = find_ci(src_root, src_rel)
        if md5(src) != want:
            raise SystemExit(f"{src} is not the file this import was written for (md5 {md5(src)})")
        dst = find_ci(ours, rel)
        if os.path.isfile(dst) and md5(dst) == want:
            print(f"    {os.path.basename(rel):26s} in place")
            continue
        if os.path.isfile(dst):
            raise SystemExit(f"{dst} exists with other bytes -- refusing to overwrite")
        if not dry:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
        print(f"    {os.path.basename(rel):26s} copied from {os.path.relpath(src, TESTCLIENTS)}")


def check_mesh_fits_skeleton(mesh, skel):
    """The mesh's bone table must name bones the skeleton has (ZMD0003: u32 bone count)."""
    m = zms.parse(mesh)
    blob = open(skel, "rb").read()
    if blob[:7] != b"ZMD0003":
        raise SystemExit(f"{skel}: not a ZMD0003")
    nbones = int.from_bytes(blob[7:11], "little")
    if int(m.bone_slots.max()) >= len(m.bones):
        raise SystemExit(f"{mesh}: a bone slot past its bone table")
    used = sorted({int(m.bones[s]) for s in set(m.bone_slots.reshape(-1).tolist())})
    if max(used) >= nbones:
        raise SystemExit(f"mesh binds bones {used}, the skeleton has {nbones}")
    return nbones, used


# ---------------------------------------------------------------------- the model
def want_material():
    z = Zsc(find_ci(SRC_668, r"3DDATA\NPC\PART_NPC.ZSC"))
    cyl, parts, dummies, bb = z.objects[SRC_ZSC_OBJECT]
    if len(parts) != 1 or b"questboard.zms" not in z.meshes[parts[0][0]].lower():
        raise SystemExit(f"668 PART_NPC.ZSC object {SRC_ZSC_OBJECT} is not the quest board")
    return cyl, parts[0][2], dummies, bb, z.materials[parts[0][1]][1]


def model_object(z):
    """Our PART_NPC.ZSC object index for the board, or None."""
    for i, (cyl, parts, dummies, bb) in enumerate(z.objects):
        if len(parts) == 1 and parts[0][0] < len(z.meshes) and parts[0][1] < len(z.materials) \
                and z.meshes[parts[0][0]].lower() == MESH.encode().lower() \
                and z.materials[parts[0][1]][0].lower() == TEXTURE.encode().lower():
            return i
    return None


def model(ours, dry):
    path = find_ci(ours, PART_ZSC_REL)
    z = Zsc(path)
    obj = model_object(z)
    if obj is not None:
        print(f"    {'PART_NPC.ZSC':26s} object {obj} already in place")
        return obj
    cyl, props, dummies, bb, flags = want_material()
    mesh_i = next((i for i, m in enumerate(z.meshes) if m.lower() == MESH.encode().lower()), None)
    mat_i = next((i for i, (m, _) in enumerate(z.materials) if m.lower() == TEXTURE.encode().lower()), None)
    new_meshes, new_mats = [], []
    if mesh_i is None:
        mesh_i = len(z.meshes)
        new_meshes.append(MESH.encode())
    if mat_i is None:
        mat_i = len(z.materials)
        new_mats.append((TEXTURE.encode(), flags))
    obj = len(z.objects)
    blob = z.to_bytes(new_meshes, new_mats, [Zsc.object_bytes(cyl, [(mesh_i, mat_i, props)], dummies, bb)])
    if not dry:
        with open(path, "wb") as fh:
            fh.write(blob)
    print(f"    {'PART_NPC.ZSC':26s} object {obj} (+{len(new_meshes)} mesh, +{len(new_mats)} material)")
    return obj


def want_entry(c, obj):
    def pool(lst, s):
        hit = [i for i, x in enumerate(lst) if x.lower() == s.lower()]
        if hit:
            return hit[0]
        lst.append(s)
        return len(lst) - 1
    skel = pool(c.skeletons, SKELETON.encode())
    clip = pool(c.motions, CLIP.encode())
    return dict(skel=skel, name=CHR_NAME, models=[obj], anims=[(s, clip) for s in CHR_SLOTS], effects=[])


def character(ours, dry, obj):
    c = Chr(find_ci(ours, NPC_CHR_REL))
    if ROW >= len(c.chars):
        raise SystemExit(f"LIST_NPC.CHR has {len(c.chars)} entries, none for {ROW}")
    cur = c.chars[ROW]
    want = want_entry(c, obj)
    if cur == want:
        print(f"    {'LIST_NPC.CHR':26s} entry {ROW} already in place")
        return
    if cur is not None:
        raise SystemExit(f"LIST_NPC.CHR entry {ROW} is taken ({cur['name']!r}) -- refusing")
    c.chars[ROW] = want
    c.save(dry, keep_backup=False)
    print(f"    {'LIST_NPC.CHR':26s} entry {ROW} (skeleton {want['skel']}, object {obj}, clip {want['anims'][0][1]})")


# ---------------------------------------------------------------------- the row
def want_row(npc):
    tmpl = npc.d[TEMPLATE]
    for c, v in TEMPLATE_EXPECT.items():
        if tmpl[c].strip() != v:
            raise SystemExit(f"template LIST_NPC {TEMPLATE} col {c} is {tmpl[c]!r}, expected {v!r}")
    row = list(tmpl)
    for c, v in CELLS.items():
        row[c] = b(v)
    return row


def npc_row(ours, dry):
    npc = Stb(find_ci(ours, NPC_STB_REL))
    want = want_row(npc)
    cur = npc.d[ROW]
    if cur == want:
        print(f"    {'LIST_NPC.STB':26s} row {ROW} already in place")
    else:
        if any(x.strip() for x in cur) and cur[C_NAME] != NAME.encode():
            raise SystemExit(f"LIST_NPC row {ROW} is taken ({cur[C_NAME]!r}) -- refusing")
        npc.d[ROW] = want
        npc.save(dry, keep_backup=False)
        print(f"    {'LIST_NPC.STB':26s} row {ROW} {NAME} (from {TEMPLATE}, size {SIZE})")

    stl = Stl(find_ci(ours, NPC_STL_REL))
    j = stl.index(STRID)
    if j is None:
        stl.append(STRID, ROW, NAME)
    else:
        if stl.keys[j][1] != ROW:
            raise SystemExit(f"{STRID} carries id {stl.keys[j][1]}, not {ROW}")
        names = {rows[j][0] for rows in stl.langs}
        if names == {NAME.encode()}:
            print(f"    {'LIST_NPC_S.STL':26s} {STRID} already named")
            return
        if names - {b"", NAME.encode()}:
            raise SystemExit(f"{STRID} is named {names} -- refusing")
        stl.set_name(STRID, NAME)
    stl.save(dry, keep_backup=False)
    print(f"    {'LIST_NPC_S.STL':26s} {STRID} = {NAME!r} (every language block)")


# ---------------------------------------------------------------------- the placements
def f32(v):
    """A value as the IFO stores it (float32), so a re-read record compares equal."""
    return struct.unpack("<f", struct.pack("<f", v))[0]


def quat(facing):
    a = math.radians(facing) / 2
    return (0.0, 0.0, f32(math.sin(a)), f32(math.cos(a)))


def want_record(siblings, x, y, z, facing, chunk):
    cx, cy = (int(v) for v in chunk.split(".")[0].split("_"))
    sx, sy = x // CHUNK_CM, y // CHUNK_CM
    if (sx, 64 - sy) != (cx, cy):
        raise SystemExit(f"({x}, {y}) is not in chunk {chunk}")
    obj_type = siblings[0].obj_type if siblings else 3
    rec = ifo.Mob(obj_type=obj_type, obj_id=ROW, rot=quat(facing),
                  pos=(f32(x - WORLD), f32(y - WORLD), f32(z)), scale=(1.0, 1.0, 1.0),
                  ai=0, con_file=b"")
    if obj_type == 3:       # retail fills the cell where it fills the type
        rec.map_x = int((x - sx * CHUNK_CM) // CELL_CM)
        rec.map_y = int(((sy + 1) * CHUNK_CM - y) // CELL_CM)
    return rec


def load_ifo(path):
    data = open(path, "rb").read()
    m = ifo.parse(data)
    if ifo.build(m) != data:
        raise SystemExit(f"{path}: the IFO codec does not round-trip it -- refusing")
    regions = [r for r in m.regions if r.lump_type == ifo.MOB]
    if not regions or regions[0].is_raw:
        raise SystemExit(f"{path}: no parsed MOB lump")
    return m, regions[0].body


def place(ours, dry):
    for zone, (folder, chunk, x, y, z, facing, why) in PLACEMENTS.items():
        path = find_ci(ours, os.path.join(folder, chunk))
        m, mobs = load_ifo(path)
        others = [r for r in mobs if r.obj_id != ROW]
        want = want_record(others, x, y, z, facing, chunk)
        mine = [r for r in mobs if r.obj_id == ROW]
        if mine == [want]:
            print(f"    zone {zone:<3d} {chunk:10s} already placed")
            continue
        mobs[:] = others + [want]
        if not dry:
            with open(path, "wb") as fh:
                fh.write(ifo.build(m))
        print(f"    zone {zone:<3d} {chunk:10s} ({x}, {y}, {z}) facing {facing}: {why}"
              + (f" (replaced {len(mine)})" if mine else ""))


# ---------------------------------------------------------------------- the walk grid
class Grid:
    """Floors per 1 m cell from a zone's .lnav (rosefmt.lnav's layout)."""

    def __init__(self, path):
        import numpy as np
        self.nav = lnav.parse(open(path, "rb").read())
        self.idx = {}
        for k, t in self.nav.tiles.items():
            ci = np.cumsum(t.complex_mask.reshape(-1)) - 1
            so = np.concatenate([[0], np.cumsum(t.cells["n_spans"])]) if len(t.cells) else [0]
            self.idx[k] = (ci, so)

    def floors(self, x, y):
        sx, sy = int(x // CHUNK_CM), int(y // CHUNK_CM)
        t = self.nav.tiles.get((sx, sy))
        if t is None:
            return []
        cx, cy = int((x - sx * CHUNK_CM) // 100), int((y - sy * CHUNK_CM) // 100)
        if t.complex_mask[cy, cx]:
            ci, so = self.idx[(sx, sy)]
            j = ci[cy * 160 + cx]
            return [int(p["z"]) for p in t.spans[so[j]:so[j + 1]]
                    if p["flags"] & lnav.WALK and p["flags"] & lnav.REACHED]
        if t.simple[cy, cx] == 0:
            return []
        fx, fy = (x - sx * CHUNK_CM) / 250, (y - sy * CHUNK_CM) / 250
        i, j = min(int(fx), 63), min(int(fy), 63)
        u, v, h = fx - i, fy - j, t.heights
        return [int(h[j, i] * (1 - u) * (1 - v) + h[j, i + 1] * u * (1 - v)
                    + h[j + 1, i] * (1 - u) * v + h[j + 1, i + 1] * u * v)]


def spot_problems(grid, x, y, z, facing, npcs):
    """Why this is not a clear, level, walkable spot (empty = fine)."""
    th = math.radians(facing)
    fx, fy, rx, ry = math.sin(th), -math.cos(th), math.cos(th), math.sin(th)
    out, under = [], []
    for a in range(-HALF_W, HALF_W + 1, 50):
        for d in range(-HALF_D, FRONT + 1, 50):
            px, py = x + rx * a + fx * d, y + ry * a + fy * d
            fl = grid.floors(px, py)
            if not fl:
                out.append(f"no walkable floor at ({px:.0f}, {py:.0f})")
                continue
            near = min(fl, key=lambda q: abs(q - z))
            if d <= HALF_D:
                under.append(near)
            elif abs(near - z) > 120:
                out.append(f"step of {near - z} cm in front at ({px:.0f}, {py:.0f})")
    if under and max(under) - min(under) > LEVEL_CM:
        out.append(f"ground under the board varies {min(under)}..{max(under)} cm")
    if under and abs(sum(under) / len(under) - z) > 60:
        out.append(f"record z {z} is off the floor ({sum(under) / len(under):.0f})")
    close = [(n, round(math.hypot(x - nx, y - ny))) for n, nx, ny in npcs
             if n != ROW and math.hypot(x - nx, y - ny) < NPC_CLEAR]
    if close:
        out.append(f"NPCs within {NPC_CLEAR} cm: {close}")
    return out


# ---------------------------------------------------------------------- verify
def verify(ours):
    bad = []

    def check(ok, what):
        print(f"    {'ok  ' if ok else 'FAIL'} {what}")
        if not ok:
            bad.append(what)

    for rel, _src_root, _src_rel, want in FILES:
        p = find_ci(ours, rel)
        check(os.path.isfile(p) and md5(p) == want, f"{rel}")
    nbones, used = check_mesh_fits_skeleton(find_ci(ours, MESH), find_ci(ours, SKELETON))
    check(True, f"mesh binds bones {used} of the skeleton's {nbones}")

    npc = Stb(find_ci(ours, NPC_STB_REL))
    check(npc.d[ROW] == want_row(npc), f"LIST_NPC {ROW} = {NAME} (Judy {TEMPLATE}'s cells, size {SIZE})")
    stl = Stl(find_ci(ours, NPC_STL_REL))
    j = stl.index(STRID)
    check(j is not None and stl.keys[j][1] == ROW
          and all(rows[j][0] == NAME.encode() for rows in stl.langs), f"LIST_NPC_S {STRID} = {NAME}")

    z = Zsc(find_ci(ours, PART_ZSC_REL))
    obj = model_object(z)
    check(obj is not None, f"PART_NPC.ZSC object for the board ({obj})")
    if obj is not None:
        cyl, props, dummies, bb, flags = want_material()
        o = z.objects[obj]
        check(o[0] == cyl and o[2] == dummies and o[3] == bb and o[1][0][2] == props
              and z.materials[o[1][0][1]][1] == flags, "  its part, bounds and material flags are 668's")
        c = Chr(find_ci(ours, NPC_CHR_REL))
        cur = c.chars[ROW] if ROW < len(c.chars) else None
        check(cur is not None and cur == want_entry(c, obj), f"LIST_NPC.CHR {ROW}: skeleton, object {obj}, idle on 0-5")

    for zone, (folder, chunk, x, y, zc, facing, why) in PLACEMENTS.items():
        zdir = find_ci(ours, folder)
        path = find_ci(zdir, chunk)
        _m, mobs = load_ifo(path)
        want = want_record([r for r in mobs if r.obj_id != ROW], x, y, zc, facing, chunk)
        check([r for r in mobs if r.obj_id == ROW] == [want], f"zone {zone} {chunk}: one board at ({x}, {y}, {zc})")
        npcs, strays = [], []
        for f in sorted(os.listdir(zdir)):
            if not f.lower().endswith(".ifo"):
                continue
            for r in (ifo.parse(open(os.path.join(zdir, f), "rb").read()).lump(ifo.MOB) or []):
                npcs.append((r.obj_id, r.pos[0] + WORLD, r.pos[1] + WORLD))
                if r.obj_id == ROW and f.lower() != chunk.lower():
                    strays.append(f)
        check(not strays, f"zone {zone}: no other board ({strays})" if strays else f"zone {zone}: no other board")
        grid_path = os.path.join(zdir, LNAV_FILE[zone] + ".lnav")
        if os.path.isfile(grid_path):
            probs = spot_problems(Grid(grid_path), x, y, zc, facing, npcs)
            check(not probs, f"zone {zone}: spot clear and walkable on {LNAV_FILE[zone]}.lnav"
                  + (f": {probs[:3]}" if probs else ""))
        else:
            check(False, f"zone {zone}: no walk grid {grid_path}")

    leftovers = [p for p in tracked(ours)
                 if any(f.lower().startswith(os.path.basename(p).lower()) and f.lower().endswith(".bak")
                        for f in os.listdir(os.path.dirname(p)))]
    check(not leftovers, "no .bak beside the files touched")
    print("OK" if not bad else f"{len(bad)} problem(s)")
    return 0 if not bad else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ours", default=os.path.join(ROOT, "data"))
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--verify", action="store_true")
    args = ap.parse_args()
    if args.verify:
        return verify(args.ours)
    nbones, used = check_mesh_fits_skeleton(find_ci(SRC_668, FILES[0][2]), find_ci(SRC_BRAZIL, FILES[2][2]))
    print(f"the art (mesh binds bones {used}, skeleton has {nbones})")
    if not args.dry_run:
        keep_originals(args.ours)
    copy_art(args.ours, args.dry_run)
    print("the model")
    obj = model(args.ours, args.dry_run)
    character(args.ours, args.dry_run, obj)
    print("the row")
    npc_row(args.ours, args.dry_run)
    print("the placements")
    place(args.ours, args.dry_run)
    print("dry run, nothing written" if args.dry_run else "done -- run --verify")
    return 0


if __name__ == "__main__":
    sys.exit(main())
