#include "stdafx.h"

#include "dailyquests.h"

#include "CObjUSER.h"
#include "Game.h"
#include "Object.h"

#include <algorithm>
#include <stdarg.h>
#include <stdio.h>

namespace {

std::string
Fmt(const char* pszFormat, ...) {
    char szBuf[256];
    va_list args;
    va_start(args, pszFormat);
    _vsnprintf(szBuf, sizeof(szBuf), pszFormat, args);
    va_end(args);
    szBuf[sizeof(szBuf) - 1] = '\0';
    return szBuf;
}

std::string
Safe(const char* psz) {
    return psz ? psz : "";
}

} // namespace

bool
CDailyQuests::Quest::Held() const {
    return state == DAILY_STATE_TAKEN || state == DAILY_STATE_READY;
}

CDailyQuests&
CDailyQuests::Instance() {
    static CDailyQuests s_Daily;
    return s_Daily;
}

CDailyQuests::CDailyQuests(): m_iDay(-1), m_dwResetAt(0), m_iOpenRequest(-1), m_iBoardNpc(0), m_uVersion(1) {}

void
CDailyQuests::Reset(int iDay, int iResetSeconds) {
    m_Quests.clear();
    m_iDay = iDay;
    m_dwResetAt = ::GetTickCount() + (unsigned long)(std::max)(0, iResetSeconds) * 1000;
    m_uVersion++;
}

void
CDailyQuests::SetQuest(const Quest& q) {
    for (Quest& o: m_Quests) {
        if (o.board == q.board && o.slot == q.slot) {
            o = q;
            m_uVersion++;
            return;
        }
    }
    m_Quests.push_back(q);
    std::sort(m_Quests.begin(), m_Quests.end(), [](const Quest& a, const Quest& b) {
        return a.board != b.board ? a.board < b.board : a.slot < b.slot;
    });
    m_uVersion++;
}

void
CDailyQuests::SetState(int iBoard, int iSlot, int iState, int iProgress) {
    for (Quest& o: m_Quests) {
        if (o.board == iBoard && o.slot == iSlot) {
            o.state = iState;
            o.progress = iProgress;
            m_uVersion++;
            return;
        }
    }
}

void
CDailyQuests::RequestOpen(int iBoard, int iResetSeconds) {
    m_iOpenRequest = iBoard;
    m_dwResetAt = ::GetTickCount() + (unsigned long)(std::max)(0, iResetSeconds) * 1000;
    m_uVersion++;
}

int
CDailyQuests::TakeOpenRequest() {
    const int i = m_iOpenRequest;
    m_iOpenRequest = -1;
    return i;
}

const CDailyQuests::Quest*
CDailyQuests::Find(int iBoard, int iSlot) const {
    for (const Quest& o: m_Quests) {
        if (o.board == iBoard && o.slot == iSlot)
            return &o;
    }
    return NULL;
}

int
CDailyQuests::SecondsToReset() const {
    const long lLeft = (long)(m_dwResetAt - ::GetTickCount());
    return lLeft > 0 ? (int)(lLeft / 1000) : 0;
}

std::string
CDailyQuests::Objective(const Quest& q) const {
    const std::string where = q.zone > 0 ? " in " + Safe(ZONE_NAME(q.zone)) : std::string();
    switch (q.kind) {
        case DAILY_KIND_KILL:
            return Fmt("Defeat %d %s%s", q.count, Safe(NPC_NAME(q.target)).c_str(), where.c_str());
        case DAILY_KIND_BOSS:
            return q.count > 1 ? Fmt("Defeat %s %d times%s", Safe(NPC_NAME(q.target)).c_str(), q.count, where.c_str())
                               : Fmt("Defeat %s%s", Safe(NPC_NAME(q.target)).c_str(), where.c_str());
        case DAILY_KIND_BRING:
            return Fmt("Bring %d %s to the board", q.count, Safe(ITEM_NAME(q.targetType, q.target)).c_str());
        case DAILY_KIND_FIND:
            return "Find the place described" + where;
        case DAILY_KIND_PVP:
            return Fmt("Defeat %d players in PvP zones", q.count);
        case DAILY_KIND_CLAN:
            return Fmt("Earn %d clan points for your clan", q.count);
    }
    return std::string();
}

std::string
CDailyQuests::Progress(const Quest& q) const {
    if (q.state == DAILY_STATE_DONE)
        return "Turned in";
    if (!q.Held())
        return std::string();
    if (q.kind == DAILY_KIND_BRING) {
        int n = 0;
        if (g_pAVATAR) {
            tagITEM want;
            want.Init(q.targetType, q.target, 1);
            for (int i = MAX_EQUIP_IDX; i < INVENTORY_TOTAL_SIZE; i++) {
                tagITEM& item = g_pAVATAR->m_Inventory.m_ItemLIST[i];
                if (item.GetHEADER() == want.GetHEADER())
                    n += item.IsEnableDupCNT() ? (int)item.GetQuantity() : 1;
            }
        }
        return Fmt("%d / %d carried", (std::min)(n, q.count), q.count);
    }
    if (q.state == DAILY_STATE_READY)
        return "Done: turn it in";
    if (q.kind == DAILY_KIND_FIND)
        return "Not found yet";
    return Fmt("%d / %d", q.progress, q.count);
}

std::string
CDailyQuests::ProgressLine(const Quest& q) const {
    std::string what;
    switch (q.kind) {
        case DAILY_KIND_KILL:
        case DAILY_KIND_BOSS:
            what = Safe(NPC_NAME(q.target));
            break;
        case DAILY_KIND_BRING:
            what = Safe(ITEM_NAME(q.targetType, q.target));
            break;
        case DAILY_KIND_FIND:
            what = q.title;
            break;
        case DAILY_KIND_PVP:
            what = "Players defeated";
            break;
        case DAILY_KIND_CLAN:
            what = "Clan points";
            break;
    }
    std::string done;
    if (q.state == DAILY_STATE_READY || (q.state == DAILY_STATE_TAKEN && CarriesEnough(q)))
        done = q.boardZone > 0 ? " - done: turn it in at the quest board of " + Safe(ZONE_NAME(q.boardZone))
                               : std::string(" - done: turn it in");
    if (q.kind == DAILY_KIND_FIND)
        return "[Daily] " + what + (done.empty() ? ": not found yet" : done);
    const std::string count = q.kind == DAILY_KIND_BRING ? Progress(q) : Fmt("%d / %d", q.progress, q.count);
    return "[Daily] " + what + " " + count + done;
}

bool
CDailyQuests::CarriesEnough(const Quest& q) const {
    if (q.kind != DAILY_KIND_BRING || !g_pAVATAR)
        return false;
    tagITEM want;
    want.Init(q.targetType, q.target, 1);
    int n = 0;
    for (int i = MAX_EQUIP_IDX; i < INVENTORY_TOTAL_SIZE; i++) {
        tagITEM& item = g_pAVATAR->m_Inventory.m_ItemLIST[i];
        if (item.GetHEADER() == want.GetHEADER())
            n += item.IsEnableDupCNT() ? (int)item.GetQuantity() : 1;
    }
    return n >= q.count;
}

int
CDailyQuests::BoardSignal(short nZoneNO) const {
    if (!g_pAVATAR)
        return 0;
    const int iLevel = g_pAVATAR->Get_LEVEL();
    bool bOffer = false;
    for (const Quest& q: m_Quests) {
        if (q.boardZone != nZoneNO)
            continue;
        if (q.state == DAILY_STATE_READY || (q.state == DAILY_STATE_TAKEN && CarriesEnough(q)))
            return 3;
        if (q.state == DAILY_STATE_OFFERED && (q.level <= 0 || iLevel >= q.level - 5))
            bOffer = true;
    }
    return bOffer ? 1 : 0;
}

void
CDailyQuests::Forget() {
    m_Quests.clear();
    m_iDay = -1;
    m_iOpenRequest = -1;
    m_uVersion++;
}
