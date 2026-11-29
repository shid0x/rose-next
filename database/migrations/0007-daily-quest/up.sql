-- The daily quest boards (2026-11-28, roadmap 2.1, doc/daily-quest-board.md).
--
-- One row per character and board slot: the quest the character took from that slot,
-- on which day (the server's local calendar day number), how far along it is and
-- whether it was turned in (state: 0 offered/abandoned, 1 taken, 2 objective met,
-- 3 turned in). `template` names the quest template the slot held, so a template
-- file changed during the day cannot hand the record to another quest. A row of
-- another day means nothing and is overwritten when the slot is used again. The
-- game server writes a row at each change (taken, progress, turned in), not at
-- logout, and reads them at login. Without this table the boards still work, from
-- memory: the records are lost at a restart.
CREATE TABLE IF NOT EXISTS "daily_quest" (
    "character_id" integer NOT NULL REFERENCES "character" ("id") ON DELETE CASCADE,
    "board" smallint NOT NULL,
    "slot" smallint NOT NULL,
    "day" integer NOT NULL,
    "state" smallint NOT NULL,
    "progress" integer NOT NULL,
    "template" text NOT NULL,
    PRIMARY KEY ("character_id", "board", "slot")
);
