"""The daily quest boards' pool: the server's template file and the satchels (roadmap 2.1).

    python scripts/daily-quest-pool.py --dry-run     # what it would write, nothing written
    python scripts/daily-quest-pool.py               # template file + satchel items
    python scripts/daily-quest-pool.py --verify      # both still what this script makes
    python scripts/daily-quest-pool.py --restore     # satchel rows out again (cell undo)

Design: doc/daily-quest-board.md. The server half is src/sho_gameserver/src/daily_board.*.

What it writes
--------------
1. data/SERVER/DAILY_QUESTS.JSON -- read by the game server only (CDailyBoard::Load), never
   baked into the client: the quests travel in GSV_DAILY_QUEST. **Tracked in git** (the one
   file under data/ that is, .gitignore `!data/SERVER/*`) so testers who run a server
   locally get it with a pull: commit it after every run. Rewritten whole every run;
   `/daily reload` in game reads it again without a restart. Its shape:

     boards      [{zone, name, monsters_min, monsters_max}] -- index = the board's number
     bands       [{level, zuly, satchel}] -- the band of a quest is the last whose level is
                 at or under the quest's level (or the player's, for level-0 quests)
     kinds       {kill|boss|bring|find|pvp|clan: {exp_pct, zuly_mult, clan_points}} --
                 EXP = exp_pct % of the EXP from that level to the next; zuly = the band's
                 zuly x zuly_mult; clan points only to a player in a clan
     clan_field  {zones, points_per_kill, points_per_boss} -- a monster killed in a clan
                 field pays the killer's clan (a crown or skull mark counts as a boss)
     quests      [{id, board (-1 = any), kind, zone, npc | item [type, no], count, level,
                 x, y, radius (find, world cm), weight, title, text}]
     satchels    [{package, picks, pool: [{item [type, no], min, max, weight}]}]

   The quests are generated from the maps, so a zone that gets monsters gets quests:
     kill   the two most-spawned plain monsters (icons 1-7) of every zone
     boss   every gold star (10), king (11) and skull (16) a zone spawns, in the zone that
            spawns it most; three gold stars, one king or skull
     bring  the two materials (LIST_NATURAL rows LIST_PRODUCT uses) the zone's map table
            (ITEM_DROP row = zone) names most -- every kill there rolls that table
     find   every non-monster NPC placed in a field zone (the IFO MOB lump, a LIST_NPC row
            of type 999): reach it, 6 m
     pvp    one, any board: defeat 3 players in PvP zones
     clan   one, any board: earn 30 clan points, from any source (a clan field's kills,
            the Clan Point items monsters drop, quests: classUSER::AddClanSCORE)
   Boards by planet (the zones' map folders) and level, see BOARD_ZONES below. Left out:
   towns, PvP zones (PvP quests cover them), the crypts (open two hours in two), Birth
   Island and Sunshine Coast (no way in for a player who has left), Mount Eruca and LZ02
   (no way in at all, project_level_progression_audit).

2. The satchels: LIST_USEITEM rows 1114-1121 (appended past the table's end), one per band,
   class 322 (a package box) with ADD_DATA_VALUE = 9001-9008, a copy of row 1107 (the
   Lifeguard Costume Box) otherwise; their names and descriptions in LIST_USEITEM_S.STL.
   The server rolls a satchel's contents when it is opened (CDailyBoard::RollSatchel, from
   the template file's pool): potions and food a player of the band can use, materials and
   gems of the band's quality, and now and then one of the 68 costume / wing / cart boxes the
   server can open (gs_user.cpp FindUseItemPackage), weight 1 each against ~1,100 for the
   rest: about 6% a pick, 12-17% a satchel. Cell-level undo in
   build/daily-quest-pool/manifest.json.

The reward numbers (BANDS, KINDS) are first guesses to tune in play.

The client needs a re-bake for the satchels (their names and icons); the server reads the
template file at start and on `/daily reload`, LIST_USEITEM at start.
"""
import argparse
import collections
import hashlib
import importlib.util
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

_spec = importlib.util.spec_from_file_location("economy_audit", os.path.join(HERE, "economy-audit.py"))
ea = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ea)

from rosefmt import ifo  # noqa: E402
from rosefmt.stb import Stb  # noqa: E402
from rosefmt.stl import Stl  # noqa: E402

DATA = os.path.join(ROOT, "data")
STB_DIR = os.path.join(DATA, "3DDATA", "STB")
OUT_JSON = os.path.join(DATA, "SERVER", "DAILY_QUESTS.JSON")
BACKUP = os.path.join(ROOT, "build", "daily-quest-pool")
MANIFEST = os.path.join(BACKUP, "manifest.json")
GS_USER = os.path.join(ROOT, "src", "sho_gameserver", "src", "gs_user.cpp")

WORLD = 520000            # IFO positions are zone-centre cm
BOARD_NPC = 1800          # DAILY_BOARD_NPC
COL_LEVEL, COL_MARK = 7, 27
COL_TYPE = COL_MARK  # NPC_TYPE: 999 = a placed NPC (zonefile.cpp spawns only those)
PLAIN = set(range(1, 8))
BOSS_COUNT = {10: 3, 11: 1, 16: 1}

# The five boards: zone, its name as the board says it, and the zones it sends players to.
BOARDS = [
    (2, "Junon Polis", [21, 22, 23, 24, 25, 26, 27, 28, 31, 32, 33, 126]),
    (51, "the Magic City of Eucar", [34, 52, 53, 54, 55]),
    (61, "Xita Refuge", [62, 63, 64, 65]),
    (71, "the Desert City of Muris", [78, 79, 81, 83, 85]),
    (86, "the Abandoned Church", [87, 88, 131]),
]
CLAN_FIELDS = [11, 59]

# Bands: (level, zuly) -- the satchel of band i is SATCHEL_ROW0 + i.
BANDS = [(1, 1500), (30, 6000), (60, 12000), (90, 20000), (120, 30000), (150, 42000),
         (180, 55000), (210, 70000)]
KINDS = {
    "kill": {"exp_pct": 12, "zuly_mult": 1.0, "clan_points": 3},
    "boss": {"exp_pct": 15, "zuly_mult": 1.5, "clan_points": 5},
    "bring": {"exp_pct": 10, "zuly_mult": 1.0, "clan_points": 3},
    "find": {"exp_pct": 6, "zuly_mult": 0.6, "clan_points": 2},
    "pvp": {"exp_pct": 10, "zuly_mult": 1.2, "clan_points": 10},
    "clan": {"exp_pct": 10, "zuly_mult": 1.2, "clan_points": 20},
}

SATCHEL_ROW0, SATCHEL_TEMPLATE, PACKAGE0 = 1114, 1107, 9001
ROMAN = ["I", "II", "III", "IV", "V", "VI", "VII", "VIII"]


def pick(seed, options):
    h = int(hashlib.md5(seed.encode()).hexdigest(), 16)
    return options[h % len(options)]


def text(kind, qid, **k):
    titles = {
        "kill": ["Cull the {mob}", "{mob} Hunt", "Trouble in {zone}"],
        "boss": ["Bounty: {mob}", "The Terror of {zone}", "Wanted: {mob}"],
        "bring": ["Supplies: {item}", "A Merchant's Order", "Short of {item}"],
        "find": ["Word from {npc}", "A Letter for {npc}", "Looking for {npc}"],
        "pvp": ["Trial of Arms"],
        "clan": ["For the Clan"],
    }
    stories = {
        "kill": ["The patrols of {zone} report far too many {mob}. Thin them out before they reach the roads.",
                 "A trader lost a cart to the {mob} of {zone}. The board pays whoever makes them regret it.",
                 "The {mob} have grown bold in {zone}. Remind them who holds this land."],
        "boss": ["{mob} has been sighted in {zone}. The board offers a bounty for its defeat.",
                 "Travellers no longer cross {zone} while {mob} roams there. End it.",
                 "Hunters who went after {mob} in {zone} did not come back. Do better than they did."],
        "bring": ["The craftsmen of {town} are short of {item}. The creatures of {zone} carry it.",
                  "A merchant of {town} pays well for {item}. Gather it in {zone} and bring it here.",
                  "{item} is scarce this week. Those who hunt in {zone} find it on their kills."],
        "find": ["{npc} has not sent word in days. Find them in {zone} and see that they are well.",
                 "A letter waits for {npc}, somewhere in {zone}. Seek them out.",
                 "The board needs news from {zone}. {npc} will have it: go and find them."],
        "pvp": ["Prove your worth where it counts: defeat {count} adversaries in the PvP lands."],
        "clan": ["Your clan's name grows with every point you bring it: hunt in the clan fields, "
                 "gather the Clan Points their monsters drop. Earn {count} clan points for it today."],
    }
    return (pick(qid + "t", titles[kind]).format(**k), pick(qid + "s", stories[kind]).format(**k))


def nm(table, r):
    return table.get(r, 0).strip().decode("latin-1", "replace")


def material_ids():
    items = ea.Items()
    return items


def zone_npcs(zone_stb, zid):
    """[(npc row, world x, world y)] of the NPCs placed in a zone (IFO MOB lump)."""
    folder = os.path.join(DATA, os.path.dirname(zone_stb.s(zid, 1).strip()))
    out = []
    if not os.path.isdir(folder):
        return out
    for f in sorted(os.listdir(folder)):
        if not f.lower().endswith(".ifo"):
            continue
        try:
            m = ifo.parse(open(os.path.join(folder, f), "rb").read())
        except Exception:
            continue
        for r in m.lump(ifo.MOB) or []:
            out.append((r.obj_id, r.pos[0] + WORLD, r.pos[1] + WORLD))
    return out


def build_quests():
    npc, zone_stb, drop = ea.npc_table(), ea.stb("LIST_ZONE"), ea.stb("ITEM_DROP")
    items = ea.Items()
    spawns = {z: c for z, _n, c in ea.zone_spawns()}
    quests = []
    used_ids = set()

    def add(q):
        assert q["id"] not in used_ids, q["id"]
        used_ids.add(q["id"])
        quests.append(q)

    # a boss is offered in the zone that spawns it most
    boss_home = {}
    for _bz, _bn, zones in BOARDS:
        for z in zones:
            for r, k in spawns.get(z, {}).items():
                if npc.i(r, COL_MARK) in BOSS_COUNT and (r not in boss_home or k > boss_home[r][1]):
                    boss_home[r] = (z, k)

    for b, (bzone, town, zones) in enumerate(BOARDS):
        for z in zones:
            c = spawns.get(z)
            if not c:
                print(f"  board {b}: zone {z} spawns nothing, skipped")
                continue
            zname = zone_stb.s(z, 0).strip()
            plain = [(k, r) for r, k in c.items() if npc.i(r, COL_MARK) in PLAIN and npc.i(r, COL_LEVEL) > 0]
            plain.sort(key=lambda t: (-t[0], t[1]))
            levels = sorted(npc.i(r, COL_LEVEL) for k, r in plain for _ in range(k))
            zlevel = levels[len(levels) // 2] if levels else 1
            # kill: the two most-spawned plain monsters
            for k, r in plain[:2]:
                lv = npc.i(r, COL_LEVEL)
                qid = f"kill-{z}-{r}"
                t, s = text("kill", qid, mob=nm(npc, r), zone=zname)
                add({"id": qid, "board": b, "kind": "kill", "zone": z, "npc": r,
                     "count": 20 if lv < 50 else 25, "level": lv, "title": t, "text": s})
            # boss
            for r in sorted(r for r, (home, _k) in boss_home.items() if home == z):
                qid = f"boss-{z}-{r}"
                t, s = text("boss", qid, mob=nm(npc, r), zone=zname)
                add({"id": qid, "board": b, "kind": "boss", "zone": z, "npc": r,
                     "count": BOSS_COUNT[npc.i(r, COL_MARK)], "level": npc.i(r, COL_LEVEL),
                     "title": t, "text": s})
            # bring: the materials the zone's map table names most
            cells = ea.table_cells(drop, z)
            tally = collections.Counter()
            for col in range(1, 31):
                v = cells[col] if col < len(cells) else 0
                if 1 <= v <= 4:
                    for kk in range(ea.REDIRECT_WIDTH):
                        cc = 1 + ea.REDIRECT_BASE + v * ea.REDIRECT_WIDTH + kk
                        d = ea.decode(cells[cc] if cc < len(cells) else 0)
                        if d and items.category(*d) == "material":
                            tally[d] += 1
                    continue
                d = ea.decode(v)
                if d and items.category(*d) == "material":
                    tally[d] += 5
            for (t_, n_), _w in sorted(tally.items(), key=lambda t: (-t[1], t[0]))[:2]:
                iname = items.t[t_].get(n_, 0).strip().decode("latin-1", "replace")
                qid = f"bring-{z}-{t_}-{n_}"
                t, s = text("bring", qid, item=iname, zone=zname, town=town.replace("the ", ""))
                add({"id": qid, "board": b, "kind": "bring", "zone": z, "item": [t_, n_],
                     "count": 10, "level": zlevel, "title": t, "text": s})
            # find: the NPCs placed in the zone
            seen = set()
            for r, x, y in zone_npcs(zone_stb, z):
                if r == BOARD_NPC or r in seen or npc.i(r, COL_TYPE) != 999:
                    continue
                name = nm(npc, r)
                if "]" in name:  # "[Ferrell Guild Staff] Crow" -> "Crow"
                    name = name.split("]", 1)[1].strip()
                if not name or "?" in name:
                    continue
                seen.add(r)
                qid = f"find-{z}-{r}"
                t, s = text("find", qid, npc=name, zone=zname)
                add({"id": qid, "board": b, "kind": "find", "zone": z, "x": round(x), "y": round(y),
                     "radius": 600, "level": zlevel, "title": t, "text": s})
    t, s = text("pvp", "pvp-3", count=3)
    add({"id": "pvp-3", "board": -1, "kind": "pvp", "count": 3, "level": 0, "title": t, "text": s})
    t, s = text("clan", "clan-30", count=30)
    add({"id": "clan-30", "board": -1, "kind": "clan", "count": 30, "level": 0, "title": t, "text": s})
    return quests


# --------------------------------------------------------------- satchels
def openable_boxes(use):
    """LIST_USEITEM class-322 rows whose package the server knows (FindUseItemPackage)."""
    src = open(GS_USER, encoding="utf-8").read()
    src = re.sub(r"//[^\n]*", "", src)
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    ids = set(int(x) for x in re.findall(r"\bPackage\((\d+),", src))
    return [r for r in range(1, use.rows)
            if use.i(r, 4) == 322 and use.i(r, 20) in ids and r < SATCHEL_ROW0]


def satchel_pools():
    use, nat, gem = (Stb(os.path.join(STB_DIR, n)) for n in
                     ("LIST_USEITEM.STB", "LIST_NATURAL.STB", "LIST_JEMITEM.STB"))
    prod = ea.Items()
    boxes = openable_boxes(use)
    out = []
    for i, (lo, _z) in enumerate(BANDS):
        hi = BANDS[i + 1][0] - 1 if i + 1 < len(BANDS) else 240
        pool = []

        def req(r):
            return use.i(r, 18) if use.i(r, 17) == 31 else 0

        # potions (311) and food (312): the best a player at the band's bottom can use
        for cls, stat_cols, w, q in ((311, (16, 17), 300, (3, 5)), (312, (16, 17), 200, (3, 5))):
            for stat in stat_cols:
                rows = [r for r in range(1, use.rows) if use.i(r, 4) == cls and use.i(r, 19) == stat
                        and use.occupied(r) and req(r) <= max(lo, 1)]
                for r in sorted(rows, key=lambda r: (-req(r), -use.i(r, 20)))[:1]:
                    pool.append({"item": [10, r], "min": q[0], "max": q[1], "weight": w})
        # materials and gems of the band's quality
        qlo, qhi = lo // 3 + 2, hi // 3 + 8
        mats = [r for r in range(1, nat.rows) if nat.occupied(r) and 421 <= nat.i(r, 4) <= 429
                and qlo <= nat.i(r, 8) <= qhi and prod.category(12, r) == "material"]
        for r in mats[:12]:
            pool.append({"item": [12, r], "min": 2, "max": 4, "weight": max(10, 400 // max(1, min(12, len(mats))))})
        gems = [r for r in range(1, gem.rows) if gem.occupied(r) and gem.i(r, 4) == 411
                and qlo <= gem.i(r, 8) <= qhi + 10]
        for r in gems[:4]:
            pool.append({"item": [11, r], "min": 1, "max": 1, "weight": 20})
        for r in boxes:
            pool.append({"item": [10, r], "min": 1, "max": 1, "weight": 1})
        out.append({"package": PACKAGE0 + i, "picks": 3 if lo >= 150 else 2, "pool": pool})
    return out


def satchel_cells(use):
    """[(row, col, new bytes)] for the satchel rows."""
    cells = []
    for i, (lo, _z) in enumerate(BANDS):
        row = SATCHEL_ROW0 + i
        over = {0: f"Daily Satchel {ROMAN[i]}".encode(), 5: b"100",
                20: str(PACKAGE0 + i).encode(), 27: f"LUSE{row}".encode()}
        for c in range(use.cols):
            cells.append((row, c, over.get(c, use.d[SATCHEL_TEMPLATE][c])))
    return cells


def satchel_texts():
    out = []
    for i, (lo, _z) in enumerate(BANDS):
        hi = BANDS[i + 1][0] - 1 if i + 1 < len(BANDS) else 240
        out.append((f"LUSE{SATCHEL_ROW0 + i}", SATCHEL_ROW0 + i, f"Daily Satchel {ROMAN[i]}",
                    f"A quest board's reward for levels {lo}-{hi}. Open it to see what is inside: "
                    "potions, materials, now and then something rare."))
    return out


def build_json():
    return {
        "version": 1,
        "generated_by": "scripts/daily-quest-pool.py",
        "boards": [{"zone": z, "name": n, "monsters_min": 2, "monsters_max": 3} for z, n, _ in BOARDS],
        "bands": [{"level": lv, "zuly": zuly, "satchel": SATCHEL_ROW0 + i} for i, (lv, zuly) in enumerate(BANDS)],
        "kinds": KINDS,
        "clan_field": {"zones": CLAN_FIELDS, "points_per_kill": 1, "points_per_boss": 10},
        "quests": build_quests(),
        "satchels": satchel_pools(),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--verify", action="store_true")
    ap.add_argument("--restore", action="store_true")
    args = ap.parse_args()
    use_path = os.path.join(STB_DIR, "LIST_USEITEM.STB")
    stl_path = os.path.join(STB_DIR, "LIST_USEITEM_S.STL")
    m = json.load(open(MANIFEST, encoding="utf-8")) if os.path.exists(MANIFEST) else None

    if args.restore:
        if not m:
            sys.exit("no manifest -- nothing to restore")
        use = Stb(use_path)
        for r, c, old, _new in m["cells"]:
            if r < use.rows:
                use.d[r][c] = bytes.fromhex(old)
        use.save(False, keep_backup=False)
        stl = Stl(stl_path)
        stl.remove([k for k, *_ in satchel_texts() if stl.has(k)])
        stl.save(False, keep_backup=False)
        os.remove(MANIFEST)
        print("restored: satchel rows blanked, their names removed (the template file stays)")
        return

    doc = build_json()
    kinds = collections.Counter(q["kind"] for q in doc["quests"])
    per_board = collections.Counter(q["board"] for q in doc["quests"])
    print(f"{len(doc['quests'])} quests: {dict(kinds)}; per board {dict(sorted(per_board.items()))}")
    print(f"{len(doc['satchels'])} satchels, pools of {[len(s['pool']) for s in doc['satchels']]}")
    text_now = json.dumps(doc, indent=1, ensure_ascii=True)

    if args.verify:
        ok = os.path.exists(OUT_JSON) and open(OUT_JSON, encoding="utf-8").read() == text_now
        print("  template file:", "current" if ok else "differs from what this script makes")
        use = Stb(use_path)
        bad = [(r, c) for r, c, v in satchel_cells(use) if r >= use.rows or use.d[r][c] != v] if m else ["not applied"]
        stl = Stl(stl_path)
        missing = [k for k, *_ in satchel_texts() if not stl.has(k)]
        print("  satchel rows:", "ok" if not bad else f"{len(bad)} cells differ")
        print("  satchel names:", "ok" if not missing else f"missing {missing}")
        good = ok and not bad and not missing
        print("verify:", "ok" if good else "FAILED")
        sys.exit(0 if good else 1)

    if args.dry_run:
        print("dry run -- nothing written")
        return

    os.makedirs(os.path.dirname(OUT_JSON), exist_ok=True)
    with open(OUT_JSON, "w", encoding="utf-8", newline="\n") as f:
        f.write(text_now)
    print(f"wrote {OUT_JSON}")

    if not m:
        use = Stb(use_path)
        for i in range(len(BANDS)):
            r = SATCHEL_ROW0 + i
            if r < use.rows and any(use.d[r]):
                sys.exit(f"LIST_USEITEM {r} is in use ({use.d[r][0]!r}) -- refusing")
        if use.rows < SATCHEL_ROW0 + len(BANDS):
            use.grow_to(SATCHEL_ROW0 + len(BANDS))
        cells = [[r, c, use.d[r][c].hex(), v.hex()] for r, c, v in satchel_cells(use) if use.d[r][c] != v]
        for r, c, _old, new in cells:
            use.d[r][c] = bytes.fromhex(new)
        use.save(False, keep_backup=False)
        stl = Stl(stl_path)
        for key, idx, name, desc in satchel_texts():
            if not stl.has(key):
                stl.append(key, idx, name, desc)
        stl.save(False, keep_backup=False)
        os.makedirs(BACKUP, exist_ok=True)
        json.dump({"cells": cells}, open(MANIFEST, "w"), indent=1)
        print(f"satchels: LIST_USEITEM {SATCHEL_ROW0}-{SATCHEL_ROW0 + len(BANDS) - 1}, {len(cells)} cells")
    else:
        print("satchels already applied (--restore to take them out)")
    print("done -- restart the game server (or /daily reload) and re-bake for the satchels")


if __name__ == "__main__":
    main()
