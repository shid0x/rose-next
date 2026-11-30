# Daily quest boards (roadmap 2.1)

Built 2026-11-28. A quest board in five towns offers a few quests each day. The server
rolls them, counts progress and pays. Nothing goes through QSD or `.CON` files.

## What players see

- **The boards**: LIST_NPC row 1800 "Quest Board", the retail mesh from 668 / Rose Brasil
  (`scripts/import-quest-board.py`, size 60, about 4 m wide). There is one in each of
  Junon Polis (2), the Magic City of Eucar (51), Xita Refuge (61), the Desert City of
  Muris (71) and The Abandoned Church (86). The placements are in the importer's
  docstring.
- **Each day**: every board offers two or three monster quests, in different zones where
  the pool allows, plus one slot that rotates between PvP, clan and find. The day is the
  server's local calendar day, the same one the catacombs use. The roll depends on the
  day and the board alone, so everyone sees the same board and a restart changes nothing.
- **Taking and turning in**: there is no limit on how many quests a player holds. Each
  quest can be done once a day. A quest is turned in at the board it came from. Anything
  not turned in by midnight (server time) is gone.
- **Kinds**:
  - kill N of a monster;
  - kill a boss: three gold stars, or one king or skull;
  - bring N materials, taken from the bag at turn-in;
  - find: reach a field NPC, within 6 m;
  - PvP: defeat N players in a PvP zone (clan houses excluded). No anti-farming rules, by
    decision.
  - clan: earn N clan points, from any source: clan-field kills, the Clan Point items
    monsters drop (LIST_USEITEM 181-190), quests, the GM command. Counted where every
    source ends, `classUSER::AddClanSCORE` -> `CDailyBoard::OnClanPointsEarned`. A daily
    quest's own clan-point reward is not counted (2026-11-29: it first counted only
    clan-field kills).
- **Clan points**: a monster killed in a clan field (11 Junon, 59 Luna) pays the killer's
  clan 1 point, or 10 for a crown or skull mark. Before this, nothing awarded clan points
  except the GM command `/clan score`.
- **Kill credit** goes to the player the kill is credited to (`Give_EXP`: the earliest
  recent attacker) and to their party members within EXP share range. A summon's kills
  count for its owner.
- **Rewards**:
  - zuly;
  - EXP, a share of the EXP from the quest's level to the next;
  - clan points, only for a player in a clan;
  - a **Daily Satchel** (LIST_USEITEM 1114-1121, one per band). It is a package box: when
    opened it rolls 2-3 items from its pool. The pool holds potions and food a player of
    the band can use, materials and gems of the band's quality, and about one time in
    eight (one in six for the top bands) a costume, wing or cart box.
- **The interface**, UI2 only (the user's call; the classic UI would need DDS art).
  Clicking a board opens the board window (`RoseRmlDailyBoard`, `dailyboard.rml`). The
  quest journal lists held daily quests under "Daily" with their progress and an
  Abandon button. A "!" over a board means a quest is there to take, a "?" means one is
  ready to turn in. With the classic interface, clicking a board says in the chat to
  switch to UI2.
- **Tracking** (after the first test, 2026-11-29):
  - an on-screen tracker lists the held quests with their progress, green once done
    (`RoseRmlDailyTracker`, `dailytracker.rml`). It sits under the zone timers or the
    minimap until moved.
  - a kill (or clan points) that counts prints "[Daily] Grey Wolf 12 / 25" in the chat;
    the client writes it when a STATE raises the progress.
  - the journal selects its first quest when nothing is selected: a regular quest,
    else the first daily one.
- **Opening a box**: every package box (satchels and the costume boxes alike) prints
  "You received: ..." in the chat and, under UI2, shows the items in the item popup. The
  server sends the list (`DAILY_GSV_RECEIVED`) after the bag update.

## How it is built

| Piece | Where |
|---|---|
| protocol | `CLI_DAILY_QUEST` / `GSV_DAILY_QUEST` 0x07f6, `common/net_prototype.h` (actions, modes, kinds, states). One record per packet: packets are 4 KB |
| server controller | `src/sho_gameserver/src/daily_board.*` (`CDailyBoard`): load, roll, accept / turn in / abandon, counting, rewards, satchel roll, GM |
| hooks | kill: the kill branch of `CObjCHAR::Apply_DAMAGE`; PvP: `classUSER::Dead`; login: end of `Send_gsv_INVENTORYnQUEST_DATA`; packets: the `CLI_DAILY_QUEST` case; satchels: `Use_PackageITEM`; tick: `CZoneTHREAD::Execute`; party credit: `CParty::CollectMembersNear` |
| persistence | table `daily_quest` (migration 0007): one row per character and board slot, written at each change by the SQL thread (`Add_DailySave`), read at login (`OnLoaded`; memory wins while the server runs) |
| templates | `data/SERVER/DAILY_QUESTS.JSON`, server-only (`pack.ps1` excludes `SERVER/**`). Written by `scripts/daily-quest-pool.py`, whose docstring describes the file's shape. **Tracked in git** (`.gitignore` `!data/SERVER/*`, the only tracked file under `data/` besides UI2's): testers who run a server locally get it with a pull, so commit it after every run of the script. It names LIST_USEITEM satchel rows and LIST_NPC monsters, so it goes with the matching game data. `/daily reload` reads it again live |
| client model | `src/client/dailyquests.*` (`CDailyQuests`): the day's quests with this player's state. The board window, the journal and the overhead mark all read it |
| client hooks | `CObjMOB::Check_EVENT` (a click on row 1800 sends OPEN), `CObjNPC::Proc` (the mark), `Recv_gsv_DAILY_QUEST` |

**When the server sends**: everything (a RESET, then one QUEST per quest of every board)
at login, and again within a second of midnight or of `/daily reload`
(`CDailyBoard::ProcUsers`, once a second per zone). A STATE whenever one of the player's
quests changes. OPEN after a click on a board. The client never forgets the quests on a
zone change.

**What the client never decides**: refusals (level: the quest's level minus 5; clan
quests need a clan; already done) and every count. The window offers a button; the
server says why in the chat when it refuses.

## GM commands

`/daily status` lists today's quests per board, with yours as `[state:progress]`. Then:

| Command | Effect |
|---|---|
| `/daily day` | moves the clock a day ahead: new boards |
| `/daily clock` | back to the real clock |
| `/daily reload` | reads the template file again |
| `/daily done` | sets the quests you hold to their objective (materials must still be carried) |
| `/daily forget` | clears your quests for the day |

## Tuning

`scripts/daily-quest-pool.py` holds the numbers: `BANDS` (zuly and satchel per level
band), `KINDS` (EXP share, zuly multiplier and clan points per kind), the kill and bring
counts, the boss counts, and the satchel pools. They are first guesses. Change them, run
the script, then `/daily reload`. The satchel rows need a re-bake only when their names or
icons change. Contents and rewards are server-side.

**Changing the pool mid-day changes today's boards.** A held quest whose slot now holds
another quest is dropped, because each record names its template. Change it after
midnight, or accept the shuffle.

## Not done

- Find quests only point at field NPCs. Hand-written landmarks (with a glowing object
  built from the dynamic zone objects) would make better ones.
- The PvP and clan quests are one template each.
- Escape does not close the board window. Walking away and X do.
- Each board covers its own planet, so the Junon board spans levels 5-90. A player sees
  every quest of the board and is refused those above their level.
