#include "stdafx.h"

#include "daily_board.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>

#include "CObjNPC.h"
#include "GS_ThreadSQL.h"
#include "GS_ThreadZONE.h"
#include "GS_USER.h"
#include "GS_Party.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;

namespace {

const char* const TEMPLATE_FILE = "SERVER\\DAILY_QUESTS.JSON";
const unsigned long PROC_MS = 1000;
const int MAX_SLOTS = 8;

/// splitmix64, as the catacombs' maze seed (catacomb_maze.cpp): one draw per call.
unsigned long long
Mix(unsigned long long x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

struct Rng {
    unsigned long long s;
    explicit Rng(unsigned long long seed): s(seed) {}
    unsigned long long Next() { return s = Mix(s); }
    int Below(int n) { return n <= 1 ? 0 : (int)(Next() % (unsigned long long)n); }
};

const unsigned long long SALT = 0xD41C0B0A2D5EEDull;

bool
Reached(unsigned long now, unsigned long at) {
    return (long)(now - at) >= 0;
}

unsigned char
KindFromName(const std::string& s, bool& ok) {
    ok = true;
    if (s == "kill")
        return DAILY_KIND_KILL;
    if (s == "boss")
        return DAILY_KIND_BOSS;
    if (s == "bring")
        return DAILY_KIND_BRING;
    if (s == "find")
        return DAILY_KIND_FIND;
    if (s == "pvp")
        return DAILY_KIND_PVP;
    if (s == "clan")
        return DAILY_KIND_CLAN;
    ok = false;
    return 0;
}

bool
IsMonsterKind(unsigned char k) {
    return k == DAILY_KIND_KILL || k == DAILY_KIND_BOSS || k == DAILY_KIND_BRING;
}

/// How many of an item the bag holds, across stacks.
unsigned int
CountInBag(classUSER* pUSER, short nType, short nNo) {
    tagITEM want;
    want.Init((unsigned)nType, (unsigned)nNo, 1u);
    unsigned int n = 0;
    for (short nI = MAX_EQUIP_IDX; nI < INVENTORY_TOTAL_SIZE; nI++) {
        tagITEM& item = pUSER->m_Inventory.m_ItemLIST[nI];
        if (item.GetHEADER() == want.GetHEADER())
            n += item.IsEnableDupCNT() ? item.GetQuantity() : 1;
    }
    return n;
}

/// Take nCount of an item out of the bag, across stacks (the catacombs' toll).
void
TakeFromBag(classUSER* pUSER, short nType, short nNo, unsigned int nCount) {
    tagITEM want;
    want.Init((unsigned)nType, (unsigned)nNo, 1u);
    unsigned int nLeft = nCount;
    for (short nI = MAX_EQUIP_IDX; nI < INVENTORY_TOTAL_SIZE && nLeft > 0; nI++) {
        tagITEM& item = pUSER->m_Inventory.m_ItemLIST[nI];
        if (item.GetHEADER() != want.GetHEADER())
            continue;
        tagITEM sub = item;
        if (item.IsEnableDupCNT()) {
            sub.m_uiQuantity = (std::min)(nLeft, item.GetQuantity());
            nLeft -= sub.m_uiQuantity;
        } else {
            nLeft -= 1;
        }
        pUSER->Sub_ItemNSend(nI, sub);
    }
}

} // namespace

CDailyBoard&
CDailyBoard::Instance() {
    static CDailyBoard s_Board;
    return s_Board;
}

CDailyBoard::CDailyBoard():
    m_bLoaded(false),
    m_iClanPointsPerKill(1),
    m_iClanPointsPerBoss(10),
    m_llSkew(0),
    m_iRolledDay(-1) {
    for (int i = 0; i < ZONE_SLOTS; i++)
        m_dwZoneTick[i] = 0;
}

//-------------------------------------------------------------------------------------------------
/// The template file. Its shape is scripts/daily-quest-pool.py's (that script's docstring
/// is the reference); a malformed file loads nothing and says why.
bool
CDailyBoard::Load(const std::string& strDataDir, std::string* pReport) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_strDataDir = strDataDir;
    const std::string path = strDataDir + TEMPLATE_FILE;

    std::vector<Board> boards;
    std::vector<Band> bands;
    KindRule kinds[6];
    std::vector<Template> templates;
    std::vector<Satchel> satchels;
    std::vector<short> clanFields;
    int iPerKill = 1, iPerBoss = 10;

    std::string err;
    try {
        std::ifstream f(path);
        if (!f) {
            err = "cannot open " + path;
        } else {
            json j = json::parse(f);
            for (const json& b: j.at("boards")) {
                Board board;
                board.zone = b.at("zone").get<short>();
                board.name = b.value("name", std::string());
                board.monstersMin = b.value("monsters_min", 2);
                board.monstersMax = (std::max)(board.monstersMin, b.value("monsters_max", 3));
                boards.push_back(board);
            }
            for (const json& b: j.at("bands")) {
                Band band;
                band.level = b.at("level").get<short>();
                band.zuly = b.value("zuly", 0);
                band.satchel = b.value("satchel", (short)0);
                bands.push_back(band);
            }
            std::sort(bands.begin(), bands.end(), [](const Band& a, const Band& b) { return a.level < b.level; });
            if (j.contains("kinds")) {
                for (auto it = j["kinds"].begin(); it != j["kinds"].end(); ++it) {
                    bool ok;
                    const unsigned char k = KindFromName(it.key(), ok);
                    if (!ok)
                        continue;
                    kinds[k].expPct = it.value().value("exp_pct", kinds[k].expPct);
                    kinds[k].zulyMult = it.value().value("zuly_mult", kinds[k].zulyMult);
                    kinds[k].clanPoints = it.value().value("clan_points", kinds[k].clanPoints);
                }
            }
            if (j.contains("clan_field")) {
                const json& c = j["clan_field"];
                for (const json& z: c.value("zones", json::array()))
                    clanFields.push_back(z.get<short>());
                iPerKill = c.value("points_per_kill", iPerKill);
                iPerBoss = c.value("points_per_boss", iPerBoss);
            }
            for (const json& q: j.at("quests")) {
                Template t;
                t.id = q.at("id").get<std::string>();
                bool ok;
                t.kind = KindFromName(q.at("kind").get<std::string>(), ok);
                if (!ok) {
                    err = "quest " + t.id + ": unknown kind";
                    break;
                }
                t.board = q.value("board", -1);
                if (t.board >= (int)boards.size()) {
                    err = "quest " + t.id + ": no such board";
                    break;
                }
                t.zone = q.value("zone", (short)0);
                if (q.contains("item")) {
                    t.targetType = q["item"].at(0).get<short>();
                    t.target = q["item"].at(1).get<short>();
                } else {
                    t.target = q.value("npc", (short)0);
                }
                t.count = (unsigned short)(std::max)(1, q.value("count", 1));
                t.level = q.value("level", (short)0);
                t.x = q.value("x", 0.f);
                t.y = q.value("y", 0.f);
                t.radius = q.value("radius", 800.f);
                t.weight = (std::max)(1, q.value("weight", 1));
                t.title = q.value("title", std::string());
                t.text = q.value("text", std::string());
                if (t.title.size() > 100)
                    t.title.resize(100);
                if (t.text.size() > 700)
                    t.text.resize(700);
                if (t.kind == DAILY_KIND_BRING && !tagITEM::IsValidITEM(t.targetType, t.target)) {
                    err = "quest " + t.id + ": invalid item";
                    break;
                }
                if (t.kind == DAILY_KIND_FIND && (t.zone <= 0 || t.radius <= 0.f)) {
                    err = "quest " + t.id + ": a find needs a zone and a radius";
                    break;
                }
                templates.push_back(t);
            }
            if (err.empty() && j.contains("satchels")) {
                for (const json& s: j["satchels"]) {
                    Satchel sat;
                    sat.package = s.at("package").get<short>();
                    sat.picks = (std::max)(1, (std::min)(6, s.value("picks", 2)));
                    for (const json& e: s.at("pool")) {
                        SatchelEntry entry;
                        entry.type = (unsigned char)e.at("item").at(0).get<int>();
                        entry.no = e.at("item").at(1).get<short>();
                        entry.qmin = (std::max)(1u, e.value("min", 1u));
                        entry.qmax = (std::max)(entry.qmin, e.value("max", entry.qmin));
                        entry.weight = (std::max)(1, e.value("weight", 1));
                        if (tagITEM::IsValidITEM(entry.type, entry.no))
                            sat.pool.push_back(entry);
                        else
                            LOG_WARN("[daily] satchel {}: invalid item {}:{} left out", sat.package, entry.type, entry.no);
                    }
                    satchels.push_back(sat);
                }
            }
        }
    } catch (const std::exception& e) {
        err = std::string("parse error: ") + e.what();
    }

    if (err.empty() && (boards.empty() || bands.empty()))
        err = "no boards or no bands";
    if (!err.empty()) {
        LOG_ERROR("[daily] {}: {}. The quest boards are closed.", path, err);
        if (pReport)
            *pReport = err;
        if (!m_bLoaded) {
            m_Boards.clear();
            m_Templates.clear();
        }
        return false;
    }

    m_Boards.swap(boards);
    m_Bands.swap(bands);
    for (int i = 0; i < 6; i++)
        m_Kinds[i] = kinds[i];
    m_Templates.swap(templates);
    m_Satchels.swap(satchels);
    m_ClanFields.swap(clanFields);
    m_iClanPointsPerKill = iPerKill;
    m_iClanPointsPerBoss = iPerBoss;
    m_bLoaded = true;
    m_iRolledDay = -1; // the offers point into the templates: roll again
    m_Offers.clear();
    for (auto& p: m_Players)
        p.second.sentDay = -1; // and tell everyone

    const std::string report = fmt::format("{} boards, {} quests, {} satchels", m_Boards.size(), m_Templates.size(), m_Satchels.size());
    LOG_INFO("[daily] {}: {}", path, report);
    if (pReport)
        *pReport = report;
    return true;
}

//-------------------------------------------------------------------------------------------------
/// Under m_Mutex. The server's local calendar day (catacombs.cpp, Clock).
int
CDailyBoard::Today() const {
    time_t t = time(nullptr) + (time_t)m_llSkew;
    tm lt;
    localtime_s(&lt, &t);
    return (int)((long long)_mkgmtime(&lt) / 86400);
}

namespace {
int
SecondsToMidnight(long long llSkew) {
    time_t t = time(nullptr) + (time_t)llSkew;
    tm lt;
    localtime_s(&lt, &t);
    const long long llLocal = (long long)_mkgmtime(&lt);
    return 86400 - (int)(llLocal % 86400);
}
} // namespace

/// Under m_Mutex. The day's boards: two or three monster quests (kill, boss, bring), in
/// different zones where the pool allows, then one PvP, clan or find quest. A function of
/// the day and the board alone.
void
CDailyBoard::RollIfNeeded(int iDay) {
    if (m_iRolledDay == iDay && m_Offers.size() == m_Boards.size())
        return;
    m_iRolledDay = iDay;
    m_Offers.assign(m_Boards.size(), std::vector<Offer>());
    for (int iB = 0; iB < (int)m_Boards.size(); iB++) {
        Rng rng(Mix(Mix(SALT ^ (unsigned long long)m_Boards[iB].zone) ^ (unsigned long long)(long long)iDay));
        const Board& board = m_Boards[iB];
        std::vector<Offer>& offers = m_Offers[iB];

        std::vector<const Template*> monsters;
        for (const Template& t: m_Templates) {
            if (t.board == iB && IsMonsterKind(t.kind))
                monsters.push_back(&t);
        }
        const int nWant = board.monstersMin + rng.Below(board.monstersMax - board.monstersMin + 1);
        std::vector<short> zonesUsed;
        for (int iPass = 0; iPass < 2 && (int)offers.size() < nWant; iPass++) {
            // first pass: a zone not used yet; second: any
            while ((int)offers.size() < nWant) {
                int iTotal = 0;
                std::vector<const Template*> pool;
                for (const Template* t: monsters) {
                    bool bTaken = false;
                    for (const Offer& o: offers)
                        bTaken = bTaken || o.t == t;
                    if (bTaken)
                        continue;
                    if (iPass == 0 && std::find(zonesUsed.begin(), zonesUsed.end(), t->zone) != zonesUsed.end())
                        continue;
                    pool.push_back(t);
                    iTotal += t->weight;
                }
                if (pool.empty())
                    break;
                int iPick = rng.Below(iTotal);
                const Template* pChosen = pool.back();
                for (const Template* t: pool) {
                    if (iPick < t->weight) {
                        pChosen = t;
                        break;
                    }
                    iPick -= t->weight;
                }
                Offer o;
                o.t = pChosen;
                offers.push_back(o);
                zonesUsed.push_back(pChosen->zone);
            }
        }

        // the rotating slot: PvP, clan or find, starting from the day's pick
        const unsigned char ROTATION[3] = {DAILY_KIND_PVP, DAILY_KIND_CLAN, DAILY_KIND_FIND};
        const int iFirst = rng.Below(3);
        for (int k = 0; k < 3; k++) {
            const unsigned char kind = ROTATION[(iFirst + k) % 3];
            int iTotal = 0;
            std::vector<const Template*> pool;
            for (const Template& t: m_Templates) {
                if (t.kind == kind && (t.board == iB || t.board < 0)) {
                    pool.push_back(&t);
                    iTotal += t.weight;
                }
            }
            if (pool.empty())
                continue;
            int iPick = rng.Below(iTotal);
            const Template* pChosen = pool.back();
            for (const Template* t: pool) {
                if (iPick < t->weight) {
                    pChosen = t;
                    break;
                }
                iPick -= t->weight;
            }
            Offer o;
            o.t = pChosen;
            offers.push_back(o);
            break;
        }
        if ((int)offers.size() > MAX_SLOTS)
            offers.resize(MAX_SLOTS);
    }
    LOG_INFO("[daily] day {}: boards rolled", iDay);
}

/// Under m_Mutex. A player's record for the day: another day's is dropped.
CDailyBoard::PlayerDay&
CDailyBoard::DayOf(unsigned long dbid, int iDay) {
    PlayerDay& p = m_Players[dbid];
    if (p.day != iDay) {
        p.day = iDay;
        p.held.clear();
    }
    // a record whose slot holds another quest now (the template file changed)
    for (auto it = p.held.begin(); it != p.held.end();) {
        const int iB = it->first / 16, iS = it->first % 16;
        const bool bSame = iB < (int)m_Offers.size() && iS < (int)m_Offers[iB].size()
            && m_Offers[iB][iS].t->id == it->second.id;
        it = bSame ? std::next(it) : p.held.erase(it);
    }
    return p;
}

const CDailyBoard::Band&
CDailyBoard::BandFor(int iLevel) const {
    const Band* pBand = &m_Bands.front();
    for (const Band& b: m_Bands) {
        if (b.level <= iLevel)
            pBand = &b;
    }
    return *pBand;
}

void
CDailyBoard::RewardsFor(const Template& t, classUSER* pUSER, int& iZuly, long long& llExp, short& nClan, short& nSatchel) const {
    const int iLevel = t.level > 0 ? t.level : pUSER->Get_LEVEL();
    const Band& band = BandFor(iLevel);
    const KindRule& rule = m_Kinds[t.kind];
    iZuly = (int)(band.zuly * rule.zulyMult);
    llExp = (long long)((double)CCal::Get_NeedRawEXP(iLevel) * rule.expPct / 100.0);
    nClan = pUSER->GetClanID() ? rule.clanPoints : 0;
    nSatchel = band.satchel;
}

int
CDailyBoard::BoardInZone(short nZoneNO) const {
    for (int i = 0; i < (int)m_Boards.size(); i++) {
        if (m_Boards[i].zone == nZoneNO)
            return i;
    }
    return -1;
}

/// The board NPC the client named: a board, in the player's zone, within reach.
bool
CDailyBoard::NearBoard(classUSER* pUSER, unsigned short wNpcIDX, int& iBoard) const {
    CGameOBJ* pObj = g_pObjMGR->Get_OBJECT(wNpcIDX);
    if (!pObj || !pObj->IsA(OBJ_NPC) || pObj->GetZONE() != pUSER->GetZONE())
        return false;
    CObjCHAR* pNPC = (CObjCHAR*)pObj;
    if (pNPC->Get_CharNO() != DAILY_BOARD_NPC)
        return false;
    const float dx = pNPC->m_PosCUR.x - pUSER->m_PosCUR.x, dy = pNPC->m_PosCUR.y - pUSER->m_PosCUR.y;
    if (std::sqrt(dx * dx + dy * dy) > DAILY_BOARD_TALK_CM)
        return false;
    iBoard = BoardInZone(pUSER->GetZONE()->Get_ZoneNO());
    return iBoard >= 0;
}

//-------------------------------------------------------------------------------------------------
// Packets. Under m_Mutex.

namespace {
classPACKET*
NewDailyPacket(BYTE btMode) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return nullptr;
    ::ZeroMemory(&pCPacket->m_gsv_DAILY_QUEST, sizeof(gsv_DAILY_QUEST));
    pCPacket->m_HEADER.m_wType = GSV_DAILY_QUEST;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAILY_QUEST);
    pCPacket->m_gsv_DAILY_QUEST.m_btMode = btMode;
    return pCPacket;
}

void
SendAndFree(classUSER* pUSER, classPACKET* pCPacket) {
    pUSER->SendPacket(pCPacket);
    Packet_ReleaseNUnlock(pCPacket);
}
} // namespace

void
CDailyBoard::SendReset(classUSER* pUSER, int iDay) {
    classPACKET* p = NewDailyPacket(DAILY_GSV_RESET);
    if (!p)
        return;
    p->m_gsv_DAILY_QUEST.m_iDay = iDay;
    p->m_gsv_DAILY_QUEST.m_iResetSeconds = SecondsToMidnight(m_llSkew);
    SendAndFree(pUSER, p);
}

void
CDailyBoard::SendQuest(classUSER* pUSER, int iBoard, int iSlot, const Held* pHeld) {
    const Template& t = *m_Offers[iBoard][iSlot].t;
    classPACKET* p = NewDailyPacket(DAILY_GSV_QUEST);
    if (!p)
        return;
    gsv_DAILY_QUEST& q = p->m_gsv_DAILY_QUEST;
    q.m_btBoard = (BYTE)iBoard;
    q.m_btSlot = (BYTE)iSlot;
    q.m_btKind = t.kind;
    q.m_btState = pHeld ? pHeld->state : DAILY_STATE_OFFERED;
    q.m_wProgress = pHeld ? pHeld->progress : 0;
    q.m_wCount = t.count;
    q.m_nZoneNO = t.zone;
    q.m_nTargetType = t.targetType;
    q.m_nTarget = t.target;
    q.m_nLevel = t.level;
    q.m_iDay = m_iRolledDay;
    int iZuly;
    long long llExp;
    short nClan, nSatchel;
    this->RewardsFor(t, pUSER, iZuly, llExp, nClan, nSatchel);
    q.m_iZuly = iZuly;
    q.m_i64Exp = llExp;
    q.m_nClanPoints = nClan;
    q.m_nSatchelNo = nSatchel;
    q.m_nBoardZone = m_Boards[iBoard].zone;
    p->AppendString((char*)t.title.c_str());
    p->AppendString((char*)t.text.c_str());
    SendAndFree(pUSER, p);
}

void
CDailyBoard::SendState(classUSER* pUSER, int iBoard, int iSlot, const Held& h) {
    classPACKET* p = NewDailyPacket(DAILY_GSV_STATE);
    if (!p)
        return;
    p->m_gsv_DAILY_QUEST.m_btBoard = (BYTE)iBoard;
    p->m_gsv_DAILY_QUEST.m_btSlot = (BYTE)iSlot;
    p->m_gsv_DAILY_QUEST.m_btState = h.state;
    p->m_gsv_DAILY_QUEST.m_wProgress = h.progress;
    p->m_gsv_DAILY_QUEST.m_iDay = m_iRolledDay;
    SendAndFree(pUSER, p);
}

void
CDailyBoard::SendOpen(classUSER* pUSER, int iBoard) {
    classPACKET* p = NewDailyPacket(DAILY_GSV_OPEN);
    if (!p)
        return;
    p->m_gsv_DAILY_QUEST.m_btBoard = (BYTE)iBoard;
    p->m_gsv_DAILY_QUEST.m_nZoneNO = m_Boards[iBoard].zone;
    p->m_gsv_DAILY_QUEST.m_iDay = m_iRolledDay;
    p->m_gsv_DAILY_QUEST.m_iResetSeconds = SecondsToMidnight(m_llSkew);
    SendAndFree(pUSER, p);
}

void
CDailyBoard::SendNotice(classUSER* pUSER, const std::string& text, bool bRefusal) {
    classPACKET* p = NewDailyPacket(DAILY_GSV_NOTICE);
    if (!p)
        return;
    p->m_gsv_DAILY_QUEST.m_btState = bRefusal ? 1 : 0;
    std::string s = text.size() > 300 ? text.substr(0, 300) : text;
    p->AppendString((char*)s.c_str());
    SendAndFree(pUSER, p);
}

void
CDailyBoard::SendAll(classUSER* pUSER) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_bLoaded)
        return;
    const int iDay = Today();
    RollIfNeeded(iDay);
    PlayerDay& p = DayOf(pUSER->m_dwDBID, iDay);
    p.sentDay = iDay;
    SendReset(pUSER, iDay);
    for (int iB = 0; iB < (int)m_Offers.size(); iB++) {
        for (int iS = 0; iS < (int)m_Offers[iB].size(); iS++) {
            auto it = p.held.find(Key(iB, iS));
            SendQuest(pUSER, iB, iS, it != p.held.end() ? &it->second : nullptr);
        }
    }
}

void
CDailyBoard::Save(unsigned long dbid, int iDay, int iBoard, int iSlot, const Held& h) {
    if (g_pThreadSQL)
        g_pThreadSQL->Add_DailySave(dbid, iDay, iBoard, iSlot, h.state, h.progress, h.id);
}

//-------------------------------------------------------------------------------------------------
void
CDailyBoard::OnLoaded(unsigned long dbid, const std::vector<LoadedRow>& rows) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Players.find(dbid) != m_Players.end())
        return; // memory wins
    PlayerDay& p = m_Players[dbid];
    for (const LoadedRow& r: rows) {
        if (r.day > p.day) {
            p.day = r.day;
            p.held.clear();
        }
        if (r.day != p.day || r.state == DAILY_STATE_OFFERED)
            continue;
        Held h;
        h.state = (unsigned char)r.state;
        h.progress = (unsigned short)r.progress;
        h.id = r.id;
        p.held[Key(r.board, r.slot)] = h;
    }
}

//-------------------------------------------------------------------------------------------------
/// Under m_Mutex. Count `amount` for every quest of this kind the player holds.
void
CDailyBoard::Advance(classUSER* pUSER, unsigned char kind, short target, unsigned short amount) {
    const int iDay = Today();
    if (iDay != m_iRolledDay)
        return; // midnight: the next tick rolls and resets
    auto pit = m_Players.find(pUSER->m_dwDBID);
    if (pit == m_Players.end() || pit->second.day != iDay)
        return;
    PlayerDay& p = pit->second;
    for (auto& it: p.held) {
        Held& h = it.second;
        if (h.state != DAILY_STATE_TAKEN)
            continue;
        const int iB = it.first / 16, iS = it.first % 16;
        if (iB >= (int)m_Offers.size() || iS >= (int)m_Offers[iB].size())
            continue;
        const Template& t = *m_Offers[iB][iS].t;
        if (t.id != h.id || t.kind != kind)
            continue;
        if ((kind == DAILY_KIND_KILL || kind == DAILY_KIND_BOSS) && t.target != target)
            continue;
        h.progress = (unsigned short)(std::min)((int)t.count, (int)h.progress + amount);
        if (h.progress >= t.count) {
            h.state = DAILY_STATE_READY;
            SendNotice(pUSER,
                fmt::format("Daily quest complete: {}. Turn it in at the quest board in {}.",
                    t.title,
                    m_Boards[iB].name),
                false);
        }
        SendState(pUSER, iB, iS, h);
        Save(pUSER->m_dwDBID, iDay, iB, iS, h);
    }
}

void
CDailyBoard::OnMonsterKilled(classUSER* pOwner, CObjCHAR* pMonster, CZoneTHREAD* pZone) {
    if (!pOwner || !pMonster || !pZone)
        return;
    std::vector<classUSER*> credited;
    if (CParty* pParty = pOwner->GetPARTY())
        pParty->CollectMembersNear(pOwner, credited);
    if (std::find(credited.begin(), credited.end(), pOwner) == credited.end())
        credited.push_back(pOwner);

    const short nRow = (short)pMonster->Get_CharNO();
    int iClanPoints = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_bLoaded)
            return;
        for (classUSER* pUSER: credited) {
            Advance(pUSER, DAILY_KIND_KILL, nRow, 1);
            Advance(pUSER, DAILY_KIND_BOSS, nRow, 1);
        }
        // Clan points: a monster killed in a clan field pays the killer's clan.
        const short nZoneNO = pZone->Get_ZoneNO();
        if (pOwner->GetClanID() && std::find(m_ClanFields.begin(), m_ClanFields.end(), nZoneNO) != m_ClanFields.end()) {
            const int iMark = NPC_TYPE(nRow);
            iClanPoints = (iMark == 11 || iMark == 16) ? m_iClanPointsPerBoss : m_iClanPointsPerKill;
        }
    }
    // Paid outside the lock: AddClanSCORE counts them for the clan quest (OnClanPointsEarned),
    // as it counts every other source.
    if (iClanPoints > 0)
        pOwner->AddClanSCORE(iClanPoints);
}

namespace {
/// Set while a daily quest pays its own clan points: those are a reward, not progress
/// (and the payer holds m_Mutex, which OnClanPointsEarned would take again).
thread_local bool t_bPayingDailyReward = false;
} // namespace

/// classUSER::AddClanSCORE, for every positive gain of a player in a clan: a clan field's
/// kill, a Clan Point item dropped by a monster (LIST_USEITEM 181-190, AT_GUILD_SCORE), a
/// QSD reward, the GM command. The clan quest counts them all.
void
CDailyBoard::OnClanPointsEarned(classUSER* pUSER, int iPoints) {
    if (!pUSER || iPoints <= 0 || t_bPayingDailyReward)
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_bLoaded)
        Advance(pUSER, DAILY_KIND_CLAN, 0, (unsigned short)(std::min)(iPoints, 60000));
}

void
CDailyBoard::OnPlayerKilled(classUSER* pKiller, classUSER* pVictim) {
    if (!pKiller || !pVictim || pKiller == pVictim)
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_bLoaded)
        Advance(pKiller, DAILY_KIND_PVP, 0, 1);
}

//-------------------------------------------------------------------------------------------------
void
CDailyBoard::ProcZone(CZoneTHREAD* pZone) {
    const short nZoneNO = pZone->Get_ZoneNO();
    if (nZoneNO < 0 || nZoneNO >= ZONE_SLOTS)
        return;
    const unsigned long now = ::GetTickCount();
    if (!Reached(now, m_dwZoneTick[nZoneNO] + PROC_MS))
        return;
    m_dwZoneTick[nZoneNO] = now;
    this->ProcUsers(pZone);
}

/// The zone's thread, once a second: after midnight (or a reload) each player is sent the
/// new boards, and a player holding a find quest here is checked against its place.
void
CDailyBoard::ProcUsers(CZoneTHREAD* pZone) {
    std::vector<classUSER*> users;
    pZone->ForEachObject([&](CGameOBJ* pObj) {
        if (pObj->IsUSER())
            users.push_back((classUSER*)pObj);
    });
    if (users.empty())
        return;

    std::vector<classUSER*> stale;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_bLoaded)
            return;
        const int iDay = Today();
        RollIfNeeded(iDay);
        const short nZoneNO = pZone->Get_ZoneNO();
        for (classUSER* pUSER: users) {
            auto pit = m_Players.find(pUSER->m_dwDBID);
            if (pit == m_Players.end() || pit->second.sentDay != iDay) {
                stale.push_back(pUSER);
                continue;
            }
            PlayerDay& p = DayOf(pUSER->m_dwDBID, iDay);
            if (pUSER->Get_HP() <= 0)
                continue;
            for (auto& it: p.held) {
                Held& h = it.second;
                if (h.state != DAILY_STATE_TAKEN)
                    continue;
                const int iB = it.first / 16, iS = it.first % 16;
                const Template& t = *m_Offers[iB][iS].t;
                if (t.kind != DAILY_KIND_FIND || t.zone != nZoneNO)
                    continue;
                const float dx = pUSER->m_PosCUR.x - t.x, dy = pUSER->m_PosCUR.y - t.y;
                if (std::sqrt(dx * dx + dy * dy) > t.radius)
                    continue;
                h.progress = t.count;
                h.state = DAILY_STATE_READY;
                SendNotice(pUSER,
                    fmt::format("You found it: {}. Turn the quest in at the quest board in {}.",
                        t.title,
                        m_Boards[iB].name),
                    false);
                SendState(pUSER, iB, iS, h);
                Save(pUSER->m_dwDBID, iDay, iB, iS, h);
            }
        }
    }
    for (classUSER* pUSER: stale)
        this->SendAll(pUSER);
}

//-------------------------------------------------------------------------------------------------
bool
CDailyBoard::Recv_cli_DAILY_QUEST(classUSER* pUSER, t_PACKET* pPacket) {
    if (pPacket->m_HEADER.m_nSize < (short)sizeof(cli_DAILY_QUEST))
        return true;
    const cli_DAILY_QUEST& c = pPacket->m_cli_DAILY_QUEST;
    bool bStale = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_bLoaded) {
            SendNotice(pUSER, "The quest boards are closed today.", true);
            return true;
        }
        const int iDay = Today();
        RollIfNeeded(iDay);
        bStale = DayOf(pUSER->m_dwDBID, iDay).sentDay != iDay;
    }
    if (bStale)
        this->SendAll(pUSER); // midnight passed since the client was told: the new boards first

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (c.m_btAction == DAILY_CLI_ABANDON) {
        this->Abandon(pUSER, c.m_btBoard, c.m_btSlot);
        return true;
    }
    int iBoard = -1;
    if (pUSER->Get_HP() <= 0 || !NearBoard(pUSER, c.m_wNpcIDX, iBoard))
        return true; // not at a board: a stale click, or a crafted packet
    switch (c.m_btAction) {
        case DAILY_CLI_OPEN:
            SendOpen(pUSER, iBoard);
            break;
        case DAILY_CLI_ACCEPT:
            if (c.m_btBoard == iBoard)
                this->Accept(pUSER, iBoard, c.m_btSlot);
            break;
        case DAILY_CLI_TURN_IN:
            if (c.m_btBoard == iBoard)
                this->TurnIn(pUSER, iBoard, c.m_btSlot);
            else
                SendNotice(pUSER, fmt::format("Turn this one in at the board where you took it, in {}.", m_Boards[c.m_btBoard < m_Boards.size() ? c.m_btBoard : 0].name), true);
            break;
    }
    return true;
}

/// Under m_Mutex.
void
CDailyBoard::Accept(classUSER* pUSER, int iBoard, int iSlot) {
    if (iBoard >= (int)m_Offers.size() || iSlot >= (int)m_Offers[iBoard].size())
        return;
    const Template& t = *m_Offers[iBoard][iSlot].t;
    PlayerDay& p = DayOf(pUSER->m_dwDBID, m_iRolledDay);
    auto it = p.held.find(Key(iBoard, iSlot));
    if (it != p.held.end() && it->second.state != DAILY_STATE_OFFERED) {
        SendNotice(pUSER, it->second.state == DAILY_STATE_DONE ? "You have done this one today." : "You already have this quest.", true);
        return;
    }
    if (t.level > 0 && pUSER->Get_LEVEL() < t.level - 5) {
        SendNotice(pUSER, fmt::format("This quest is written for level {}. Come back stronger.", t.level), true);
        return;
    }
    if (t.kind == DAILY_KIND_CLAN && !pUSER->GetClanID()) {
        SendNotice(pUSER, "This one is for clan members: join a clan first.", true);
        return;
    }
    Held h;
    h.state = DAILY_STATE_TAKEN;
    h.progress = 0;
    h.id = t.id;
    p.held[Key(iBoard, iSlot)] = h;
    SendState(pUSER, iBoard, iSlot, h);
    Save(pUSER->m_dwDBID, m_iRolledDay, iBoard, iSlot, h);
}

/// Under m_Mutex.
void
CDailyBoard::TurnIn(classUSER* pUSER, int iBoard, int iSlot) {
    if (iBoard >= (int)m_Offers.size() || iSlot >= (int)m_Offers[iBoard].size())
        return;
    const Template& t = *m_Offers[iBoard][iSlot].t;
    PlayerDay& p = DayOf(pUSER->m_dwDBID, m_iRolledDay);
    auto it = p.held.find(Key(iBoard, iSlot));
    if (it == p.held.end() || it->second.state == DAILY_STATE_OFFERED)
        return;
    Held& h = it->second;
    if (h.state == DAILY_STATE_DONE)
        return;
    if (t.kind == DAILY_KIND_BRING) {
        if (CountInBag(pUSER, t.targetType, t.target) < t.count) {
            SendNotice(pUSER, "You do not carry all of it yet.", true);
            return;
        }
    } else if (h.state != DAILY_STATE_READY) {
        SendNotice(pUSER, "This quest is not done yet.", true);
        return;
    }

    int iZuly;
    long long llExp;
    short nClan, nSatchel;
    this->RewardsFor(t, pUSER, iZuly, llExp, nClan, nSatchel);

    // A full bag still pays: the satchel drops at the player's feet (Add_ItemNSend).
    if (t.kind == DAILY_KIND_BRING)
        TakeFromBag(pUSER, t.targetType, t.target, t.count);
    h.state = DAILY_STATE_DONE;
    h.progress = t.count;
    Save(pUSER->m_dwDBID, m_iRolledDay, iBoard, iSlot, h);

    if (iZuly > 0)
        pUSER->Add_MoneyNSend(iZuly, GSV_REWARD_MONEY);
    if (llExp > 0)
        pUSER->Add_EXP(llExp, false, 0);
    if (nClan > 0) {
        t_bPayingDailyReward = true;
        pUSER->AddClanSCORE(nClan);
        t_bPayingDailyReward = false;
    }
    if (nSatchel > 0 && tagITEM::IsValidITEM(ITEM_TYPE_USE, nSatchel)) {
        tagITEM sat;
        sat.Init(ITEM_TYPE_USE, (unsigned)nSatchel, 1u);
        pUSER->Add_ItemNSend(sat); // a full bag drops it at the player's feet, theirs
    }
    SendState(pUSER, iBoard, iSlot, h);
    SendNotice(pUSER, fmt::format("Daily quest turned in: {}.", t.title), false);
    LOG_INFO("[daily] {} turned in {} (board {}, slot {}): {} zuly, {} EXP, {} clan points, satchel {}",
        pUSER->Get_NAME(),
        t.id,
        iBoard,
        iSlot,
        iZuly,
        llExp,
        nClan,
        nSatchel);
}

/// Under m_Mutex.
void
CDailyBoard::Abandon(classUSER* pUSER, int iBoard, int iSlot) {
    PlayerDay& p = DayOf(pUSER->m_dwDBID, m_iRolledDay);
    auto it = p.held.find(Key(iBoard, iSlot));
    if (it == p.held.end() || it->second.state == DAILY_STATE_DONE)
        return;
    Held h = it->second;
    p.held.erase(it);
    h.state = DAILY_STATE_OFFERED;
    h.progress = 0;
    SendState(pUSER, iBoard, iSlot, h);
    Save(pUSER->m_dwDBID, m_iRolledDay, iBoard, iSlot, h);
}

//-------------------------------------------------------------------------------------------------
bool
CDailyBoard::RollSatchel(short nPackageID, std::vector<Reward>& out) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const Satchel& s: m_Satchels) {
        if (s.package != nPackageID)
            continue;
        out.clear();
        if (s.pool.empty())
            return true;
        int iTotal = 0;
        for (const SatchelEntry& e: s.pool)
            iTotal += e.weight;
        for (int i = 0; i < s.picks; i++) {
            int iPick = rand() % iTotal;
            const SatchelEntry* pE = &s.pool.back();
            for (const SatchelEntry& e: s.pool) {
                if (iPick < e.weight) {
                    pE = &e;
                    break;
                }
                iPick -= e.weight;
            }
            Reward r;
            r.type = pE->type;
            r.no = pE->no;
            r.quantity = pE->qmin + (pE->qmax > pE->qmin ? (unsigned)(rand() % (int)(pE->qmax - pE->qmin + 1)) : 0u);
            // the same item twice: one stack
            bool bMerged = false;
            for (Reward& o: out) {
                if (o.type == r.type && o.no == r.no) {
                    tagITEM probe;
                    probe.Init(r.type, (unsigned)r.no, 1u);
                    if (probe.IsEnableDupCNT()) {
                        o.quantity += r.quantity;
                        bMerged = true;
                    }
                }
            }
            if (!bMerged)
                out.push_back(r);
        }
        return true;
    }
    return false;
}

//-------------------------------------------------------------------------------------------------
// GM

std::string
CDailyBoard::GmStatus(classUSER* pUSER) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_bLoaded)
        return "The quest boards are closed: the template file did not load (see the log).";
    const int iDay = Today();
    RollIfNeeded(iDay);
    std::string s = fmt::format("Day {} (skew {} h), {} quests in the pool, midnight in {} min.",
        iDay,
        m_llSkew / 3600,
        m_Templates.size(),
        SecondsToMidnight(m_llSkew) / 60);
    PlayerDay& p = DayOf(pUSER->m_dwDBID, iDay);
    for (int iB = 0; iB < (int)m_Offers.size(); iB++) {
        s += fmt::format("\n{}:", m_Boards[iB].name);
        for (int iS = 0; iS < (int)m_Offers[iB].size(); iS++) {
            auto it = p.held.find(Key(iB, iS));
            s += fmt::format(" {}{}", m_Offers[iB][iS].t->id, it == p.held.end() ? "" : fmt::format("[{}:{}]", it->second.state, it->second.progress));
        }
    }
    return s;
}

std::string
CDailyBoard::GmDay() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_llSkew += 86400;
    return fmt::format("The boards' clock is {} day(s) ahead. Everyone gets the new boards within a second.", m_llSkew / 86400);
}

std::string
CDailyBoard::GmClock() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_llSkew = 0;
    return "The boards are back on the real clock.";
}

std::string
CDailyBoard::GmReload() {
    std::string report;
    const bool ok = this->Load(m_strDataDir, &report);
    return (ok ? "Reloaded: " : "Reload failed, the old boards stay: ") + report;
}

std::string
CDailyBoard::GmDone(classUSER* pUSER) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    const int iDay = Today();
    RollIfNeeded(iDay);
    PlayerDay& p = DayOf(pUSER->m_dwDBID, iDay);
    int n = 0;
    for (auto& it: p.held) {
        Held& h = it.second;
        if (h.state != DAILY_STATE_TAKEN)
            continue;
        const int iB = it.first / 16, iS = it.first % 16;
        const Template& t = *m_Offers[iB][iS].t;
        h.progress = t.count;
        if (t.kind != DAILY_KIND_BRING)
            h.state = DAILY_STATE_READY;
        SendState(pUSER, iB, iS, h);
        Save(pUSER->m_dwDBID, iDay, iB, iS, h);
        n++;
    }
    return fmt::format("{} quest(s) set to their objective (materials still have to be carried).", n);
}

std::string
CDailyBoard::GmForget(classUSER* pUSER) {
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const int iDay = Today();
        PlayerDay& p = DayOf(pUSER->m_dwDBID, iDay);
        for (auto& it: p.held) {
            Held h = it.second;
            h.state = DAILY_STATE_OFFERED;
            h.progress = 0;
            Save(pUSER->m_dwDBID, iDay, it.first / 16, it.first % 16, h);
        }
        p.held.clear();
    }
    this->SendAll(pUSER);
    return "Your daily quests are forgotten: every board is open to you again.";
}
