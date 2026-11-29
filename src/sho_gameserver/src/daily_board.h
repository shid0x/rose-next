#pragma once

#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

class CObjCHAR;
class CZoneTHREAD;
class classUSER;
struct t_PACKET;

/// Daily quest boards (roadmap 2.1, doc/daily-quest-board.md).
///
/// A board NPC (LIST_NPC row DAILY_BOARD_NPC, scripts/import-quest-board.py) stands in each
/// capital. Every day each board offers 3-4 quests, rolled from a seed (the day and the
/// board), so every player sees the same board and a restart changes nothing: two or three
/// monster quests (kill N, kill a boss, bring N materials) and one slot that rotates
/// between PvP, clan and find. The quests are not QSD: they are templates in a file of the
/// server's own, data/SERVER/DAILY_QUESTS.JSON, written by scripts/daily-quest-pool.py and
/// never shipped to the client. The server counts progress, pays, and tells the client
/// everything it shows (GSV_DAILY_QUEST): adding or changing a quest is server data only.
///
/// The day. The server's local calendar day, as the catacombs reckon it. At midnight every
/// quest still held disappears, and the boards roll again. A GM can move the clock a day
/// ahead (`/daily day`) to test tomorrow's boards.
///
/// A player's record. Per character and day, the quests taken, their progress and whether
/// they were turned in (one can do each quest once a day). In memory while the server
/// runs, in the table daily_quest (migration 0007), written on each change by the SQL
/// thread and read at login. Rows of another day are ignored and replaced.
///
/// Counting. A monster kill: the player credited with it (CObjMOB::Give_EXP) and the party
/// members near them, as the kill's EXP is shared (cobjchar.cpp, Apply_DAMAGE). A player
/// kill: whoever, or whose summon, dealt the blow in a PvP zone (classUSER::Dead). Clan
/// points: every point the player earns for their clan, whatever pays it -- a kill in a clan
/// field, a Clan Point item a monster dropped, a quest (classUSER::AddClanSCORE). A place: polled
/// once a second in the zone's thread. Materials: counted in the bag at turn-in.
///
/// Rewards: zuly, EXP (a share of the quest level's EXP to the next level), clan points for
/// a player in a clan, and a satchel (a package box, LIST_USEITEM class 322, whose contents
/// are rolled when it is opened: RollSatchel, called by classUSER::Use_PackageITEM).
///
/// Threads. Kills and finds come from zone threads, actions from the player's packet, the
/// login read from the SQL thread: one mutex covers everything. Packets are sent while it
/// is held, which is what the catacombs do too.
class CDailyBoard {
public:
    static CDailyBoard& Instance();

    /// Read the template file (lib_gsmain at start, `/daily reload`). False: no boards.
    bool Load(const std::string& strDataDir, std::string* pReport = nullptr);

    /// Every zone thread, every frame (CZoneTHREAD::Execute).
    void ProcZone(CZoneTHREAD* pZone);

    /// CLI_DAILY_QUEST.
    bool Recv_cli_DAILY_QUEST(classUSER* pUSER, t_PACKET* pPacket);

    /// Login: today's boards with this player's state (Send_gsv_INVENTORYnQUEST_DATA).
    void SendAll(classUSER* pUSER);

    /// The SQL thread read a character's rows at login. Memory wins while the server runs
    /// (a write may still be queued behind this read), as for the catacombs.
    struct LoadedRow {
        int day, board, slot, state, progress;
        std::string id; // the template's id
    };
    void OnLoaded(unsigned long dbid, const std::vector<LoadedRow>& rows);

    /// A monster died: pOwner is the player the kill is credited to (Give_EXP).
    void OnMonsterKilled(classUSER* pOwner, CObjCHAR* pMonster, CZoneTHREAD* pZone);
    /// classUSER::AddClanSCORE gained iPoints for this player's clan (any source but a daily
    /// quest's own reward): the clan quest's progress.
    void OnClanPointsEarned(classUSER* pUSER, int iPoints);
    /// A player died to another player (or that player's summon) in a PvP zone.
    void OnPlayerKilled(classUSER* pKiller, classUSER* pVictim);

    /// Use_PackageITEM: a satchel's contents, rolled now. False: not a satchel.
    struct Reward {
        unsigned char type;
        short no;
        unsigned int quantity;
    };
    bool RollSatchel(short nPackageID, std::vector<Reward>& out);

    /// GM: `/daily status|day|clock|reload|done|forget`.
    std::string GmStatus(classUSER* pUSER);
    std::string GmDay(); // one day ahead
    std::string GmClock(); // back to the real clock
    std::string GmReload();
    std::string GmDone(classUSER* pUSER); // every quest this player holds: objective met
    std::string GmForget(classUSER* pUSER); // this player's day: nothing taken

private:
    CDailyBoard();

    struct Template {
        std::string id;
        int board = -1; // index into m_Boards; -1: any board
        unsigned char kind = 0;
        short zone = 0;
        short targetType = 0, target = 0;
        unsigned short count = 1;
        short level = 0; // 0: the player's own level
        float x = 0.f, y = 0.f, radius = 0.f; // FIND
        int weight = 1;
        std::string title, text;
    };
    struct Board {
        short zone = 0;
        std::string name;
        int monstersMin = 2, monstersMax = 3;
    };
    struct Band {
        short level = 1;
        int zuly = 0;
        short satchel = 0; // LIST_USEITEM row
    };
    struct KindRule {
        float expPct = 10.f; // share of the EXP to the next level, %
        float zulyMult = 1.f;
        short clanPoints = 0; // paid only to a player in a clan
    };
    struct SatchelEntry {
        unsigned char type;
        short no;
        unsigned int qmin, qmax;
        int weight;
    };
    struct Satchel {
        short package = 0; // LIST_USEITEM ADD_DATA_VALUE
        int picks = 2;
        std::vector<SatchelEntry> pool;
    };
    /// One of today's quests.
    struct Offer {
        const Template* t = nullptr;
    };
    /// A quest this player took today. It names its template: a template file changed
    /// in the day may put another quest in that slot, and the old record then goes.
    struct Held {
        unsigned char state = 0;
        unsigned short progress = 0;
        std::string id;
    };
    struct PlayerDay {
        int day = -1;
        int sentDay = -1; // the day the client was last sent the boards
        std::map<int, Held> held; // key: board * 16 + slot
    };

    static int Key(int iBoard, int iSlot) { return iBoard * 16 + iSlot; }

    int Today() const; // under m_Mutex
    void RollIfNeeded(int iDay); // under m_Mutex
    PlayerDay& DayOf(unsigned long dbid, int iDay); // under m_Mutex
    const Band& BandFor(int iLevel) const;
    void RewardsFor(const Template& t, classUSER* pUSER, int& iZuly, long long& llExp, short& nClan, short& nSatchel) const;
    int BoardInZone(short nZoneNO) const;
    bool NearBoard(classUSER* pUSER, unsigned short wNpcIDX, int& iBoard) const;

    void SendReset(classUSER* pUSER, int iDay);
    void SendQuest(classUSER* pUSER, int iBoard, int iSlot, const Held* pHeld);
    void SendState(classUSER* pUSER, int iBoard, int iSlot, const Held& h);
    void SendOpen(classUSER* pUSER, int iBoard);
    void SendNotice(classUSER* pUSER, const std::string& text, bool bRefusal);
    void Save(unsigned long dbid, int iDay, int iBoard, int iSlot, const Held& h);
    void Advance(classUSER* pUSER, unsigned char kind, short target, unsigned short amount);
    void Accept(classUSER* pUSER, int iBoard, int iSlot);
    void TurnIn(classUSER* pUSER, int iBoard, int iSlot);
    void Abandon(classUSER* pUSER, int iBoard, int iSlot);
    /// Once a second per zone: boards re-sent after midnight, places reached.
    void ProcUsers(CZoneTHREAD* pZone);

    std::mutex m_Mutex;
    bool m_bLoaded;
    std::vector<Board> m_Boards;
    std::vector<Band> m_Bands; // by level, ascending
    KindRule m_Kinds[6];
    std::vector<Template> m_Templates;
    std::vector<Satchel> m_Satchels;
    std::vector<short> m_ClanFields;
    int m_iClanPointsPerKill;
    int m_iClanPointsPerBoss;

    long long m_llSkew; // seconds, GM
    int m_iRolledDay;
    std::vector<std::vector<Offer>> m_Offers; // [board][slot]
    std::unordered_map<unsigned long, PlayerDay> m_Players; // by character dbid
    /// Each zone thread's own tick (only that thread touches its entry).
    static constexpr int ZONE_SLOTS = 1024;
    unsigned long m_dwZoneTick[ZONE_SLOTS];
    std::string m_strDataDir;
};
