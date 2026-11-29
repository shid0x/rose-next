#pragma once

#include <unordered_map>

namespace Rose::Common {

enum class CommandContext { Client, Server };

struct CommandInfo {
    const char* name;
    int level;
    const char* description;
    const char* usage;
    CommandContext context;
};

namespace Command {
enum CommandId {
    HELP,
    HP,

    DAYTIME,
    KILL_ALL,
    LEVELUP,
    MAPS,
    ONLINE,
    RATES,
    STATS,
    TELEPORT,

    RELOAD_CONFIG,
    CERBERUS,
    NAV,
    ESCORT,
    CATACOMB,
    DAILY,
};
}

const char* HELP_HELP = "Display this help.";
const char* HELP_USAGE = "Usage: help";

const char* HP_HELP = "Display your current HP.";
const char* HP_USAGE = "Usage: hp";

const char* DAYTIME_HELP = "Set time of day.";
const char* DAYTIME_USAGE = "Usage: daytime <morning|night>";

const char* KILL_ALL_HELP = "Kill all mobs in the current map";
const char* KILL_ALL_USAGE = "Usage: killall";

const char* LEVELUP_HELP = "Level up by the given amount.";
const char* LEVELUP_USAGE = "Usage: levelup <amount>";

const char* MAPS_HELP = "List all maps by id.";
const char* MAPS_USAGE = "Usage: maps";

const char* ONLINE_HELP = "Display online user count.";
const char* ONLINE_USAGE = "Usage: online";

const char* RATES_HELP = "List server rates.";
const char* RATES_USAGE = "Usage: rates";

const char* STATS_HELP = "List server side character stats.";
const char* STATS_USAGE = "Usage: stats [target_name]";

const char* TP_HELP = "Teleport to a location.";
const char* TP_USAGE = "Usage: tp <map_id> [x_coord] [y_coord]";

const char* RELOADCONFIG_HELP = "Reload server game configs.";
const char* RELOADCONFIG_USAGE = "Usage: reloadconfig";

const char* CERBERUS_HELP = "Drive the Cerberus Lair draw (open registration, draw now, reset, ice wall).";
const char* CERBERUS_USAGE = "Usage: cerberus <status|open|draw|reset|wall up|wall down>";

const char* NAV_HELP = "Pathfinding and Z: the floors under you and your target; route probe; tick stats.";
const char* NAV_USAGE = "Usage: nav [here|aoe [radius m]|spawns|walk|path [go]|set [aoe|base|slope|aggro|roofs|walls|reach|path|lead|cells|z|range|giveup value | zones list]|rec|mark|trail [lead_ms] [walk|run] [chase]|stats]";

const char* ESCORT_HELP = "Drive the Wisdom Tree escort (Forest of Wisdom): start a run for your party, stop it, skip ahead.";
const char* ESCORT_USAGE = "Usage: escort <status|start|stop|skip>";

const char* CATACOMB_HELP = "Drive the Karkia catacombs' clock: seal in a minute, start the next opening, skip a day, clear a daily pass, raise a fresh boss, show or re-seed the maze.";
const char* CATACOMB_USAGE = "Usage: catacomb <status|close|open|daily|clock|boss [name|day]|maze|seed [n]|pass [name]>";

const char* DAILY_HELP = "Daily quest boards: today's quests and yours, skip a day, back to the real clock, reload the template file, finish your quests, forget them.";
const char* DAILY_USAGE = "Usage: daily <status|day|clock|reload|done|forget>";


static const std::vector<CommandInfo> commands = {
    {"help", 1, HELP_HELP, HELP_USAGE, CommandContext::Client},
    {"hp", 1, HP_HELP, HP_USAGE, CommandContext::Server},

    {"daytime", 100, DAYTIME_HELP, DAYTIME_USAGE, CommandContext::Server},
    {"kill_all", 100, KILL_ALL_HELP, KILL_ALL_USAGE, CommandContext::Server },
    {"levelup", 100, LEVELUP_HELP, LEVELUP_USAGE, CommandContext::Server},
    {"maps", 100, MAPS_HELP, MAPS_USAGE, CommandContext::Server},
    {"online", 1, ONLINE_HELP, ONLINE_USAGE, CommandContext::Server},
    {"rates", 100, RATES_HELP, RATES_USAGE, CommandContext::Server},
    {"stats", 100, STATS_HELP, STATS_USAGE, CommandContext::Server},
    {"tp", 100, TP_HELP, TP_USAGE, CommandContext::Server},

    {"reloadconfig", 500, RELOADCONFIG_HELP, RELOADCONFIG_USAGE, CommandContext::Server},
    {"cerberus", 100, CERBERUS_HELP, CERBERUS_USAGE, CommandContext::Server},
    {"nav", 100, NAV_HELP, NAV_USAGE, CommandContext::Server},
    {"escort", 100, ESCORT_HELP, ESCORT_USAGE, CommandContext::Server},
    {"catacomb", 100, CATACOMB_HELP, CATACOMB_USAGE, CommandContext::Server},
    {"daily", 100, DAILY_HELP, DAILY_USAGE, CommandContext::Server},
};

} // namespace Rose::Common