#include "stdafx.h"

#include "RoseRmlDailyBoard.h"
#include "RoseRmlLayout.h"
#include "RoseRmlText.h"
#include "RoseRmlUi.h"
#include "RoseUi2.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include "../CObjUSER.h"
#include "../Game.h"
#include "../Object.h"
#include "../IO_Terrain.h"
#include "../System/CGame.h"
#include "../dailyquests.h"
#include "../interface/interfacetype.h"
#include "../Network/CNetwork.h"

#include "rose/common/log.h"

#include <cmath>
#include <stdarg.h>
#include <stdio.h>

namespace {

const int kMaxShown = 8; ///< rows kept ( grow-only list, unused rows hidden )

Rml::String
Printf(const char* pszFormat, ...) {
    char szBuf[128];
    va_list args;
    va_start(args, pszFormat);
    _vsnprintf(szBuf, sizeof(szBuf), pszFormat, args);
    va_end(args);
    szBuf[sizeof(szBuf) - 1] = '\0';
    return szBuf;
}

/// 1234567 -> "1,234,567"
Rml::String
Grouped(long long v) {
    char szBuf[32];
    _snprintf(szBuf, sizeof(szBuf), "%lld", v);
    szBuf[sizeof(szBuf) - 1] = '\0';
    std::string s = szBuf, out;
    const int n = (int)s.size();
    for (int i = 0; i < n; ++i) {
        out += s[i];
        const int left = n - 1 - i;
        if (left > 0 && left % 3 == 0 && s[i] != '-')
            out += ',';
    }
    return out;
}

const char*
KindName(int kind) {
    switch (kind) {
        case DAILY_KIND_KILL: return "Hunt";
        case DAILY_KIND_BOSS: return "Boss";
        case DAILY_KIND_BRING: return "Gather";
        case DAILY_KIND_FIND: return "Explore";
        case DAILY_KIND_PVP: return "PvP";
        case DAILY_KIND_CLAN: return "Clan";
    }
    return "";
}

const char*
KindClass(int kind) {
    switch (kind) {
        case DAILY_KIND_KILL: return "k-hunt";
        case DAILY_KIND_BOSS: return "k-boss";
        case DAILY_KIND_BRING: return "k-gather";
        case DAILY_KIND_FIND: return "k-explore";
        case DAILY_KIND_PVP: return "k-pvp";
        case DAILY_KIND_CLAN: return "k-clan";
    }
    return "k-hunt";
}

} // namespace

RoseRmlDailyBoard::RoseRmlDailyBoard():
    m_pContext(NULL),
    m_pDocument(NULL),
    m_pPanel(NULL),
    m_bOpen(false),
    m_bVisible(false),
    m_iBoard(-1),
    m_nZoneNO(0),
    m_uSampled(0),
    m_iShownSeconds(-1),
    m_iCount(0) {}

bool
RoseRmlDailyBoard::Initialise(Rml::Context* pContext, const std::string& strAssetDir) {
    if (pContext == NULL)
        return false;
    m_pContext = pContext;

    Rml::DataModelConstructor constructor = pContext->CreateDataModel("dailyboard");
    if (!constructor)
        return false;

    if (auto q = constructor.RegisterStruct<QuestVM>()) {
        q.RegisterMember("slot", &QuestVM::slot);
        q.RegisterMember("kind", &QuestVM::kind);
        q.RegisterMember("kind_class", &QuestVM::kind_class);
        q.RegisterMember("title", &QuestVM::title);
        q.RegisterMember("objective", &QuestVM::objective);
        q.RegisterMember("text", &QuestVM::text);
        q.RegisterMember("level", &QuestVM::level);
        q.RegisterMember("zuly", &QuestVM::zuly);
        q.RegisterMember("exp", &QuestVM::exp);
        q.RegisterMember("clan", &QuestVM::clan);
        q.RegisterMember("satchel", &QuestVM::satchel);
        q.RegisterMember("status", &QuestVM::status);
        q.RegisterMember("can_accept", &QuestVM::can_accept);
        q.RegisterMember("can_turn_in", &QuestVM::can_turn_in);
        q.RegisterMember("done", &QuestVM::done);
        q.RegisterMember("used", &QuestVM::used);
    }
    constructor.RegisterArray<std::vector<QuestVM>>();

    constructor.Bind("title", &m_strTitle);
    constructor.Bind("reset", &m_strReset);
    constructor.Bind("quests", &m_Quests);
    constructor.Bind("count", &m_iCount);

    constructor.BindEventCallback("accept",
        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
            if (args.empty() || m_iBoard < 0)
                return;
            g_pNet->Send_cli_DAILY_QUEST(
                DAILY_CLI_ACCEPT, CDailyQuests::Instance().ClickedBoard(), m_iBoard, args[0].Get<int>());
        });
    constructor.BindEventCallback("turnin",
        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
            if (args.empty() || m_iBoard < 0)
                return;
            g_pNet->Send_cli_DAILY_QUEST(
                DAILY_CLI_TURN_IN, CDailyQuests::Instance().ClickedBoard(), m_iBoard, args[0].Get<int>());
        });
    constructor.BindEventCallback("close",
        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { Close(); });

    m_Model = constructor.GetModelHandle();

    m_Quests.resize(kMaxShown);
    for (int i = 0; i < kMaxShown; ++i) {
        m_Quests[i] = QuestVM();
        m_Quests[i].slot = i;
        m_Quests[i].kind_class = "k-hunt";
        m_Quests[i].can_accept = m_Quests[i].can_turn_in = m_Quests[i].done = m_Quests[i].used = false;
    }

    const std::string strDoc = strAssetDir + "dailyboard.rml";
    m_pDocument = pContext->LoadDocument(strDoc.c_str());
    if (m_pDocument == NULL) {
        LOG_WARN("[rmlui] could not load daily board document '{}'", strDoc.c_str());
        return false;
    }
    m_pPanel = m_pDocument->GetElementById("dailyboard");
    RoseRmlLayout::Track(m_pPanel, "dailyboard");
    LOG_INFO("[rmlui] daily board document loaded");
    return true;
}

void
RoseRmlDailyBoard::Shutdown() {
    m_pDocument = NULL;
    m_pContext = NULL;
    m_pPanel = NULL;
    m_bVisible = false;
    m_bOpen = false;
}

void
RoseRmlDailyBoard::Close() {
    if (m_bOpen)
        RoseUi2::PlayWindowSound(DLG_TYPE_QUEST, false);
    m_bOpen = false;
}

void
RoseRmlDailyBoard::SetVisible(bool bVisible) {
    if (m_pDocument == NULL || bVisible == m_bVisible)
        return;
    m_bVisible = bVisible;
    if (bVisible)
        m_pDocument->Show();
    else
        m_pDocument->Hide();
}

void
RoseRmlDailyBoard::Sample() {
    CDailyQuests& daily = CDailyQuests::Instance();
    const int iLevel = g_pAVATAR ? g_pAVATAR->Get_LEVEL() : 0;

    std::vector<QuestVM> rows(kMaxShown);
    int iCount = 0;
    Rml::String strTitle = "Quest Board";
    for (const CDailyQuests::Quest& q: daily.Quests()) {
        if (q.board != m_iBoard)
            continue;
        if (iCount == 0 && q.boardZone > 0)
            strTitle = "Quest Board of " + RoseRmlText::FromGame(ZONE_NAME(q.boardZone));
        if (iCount >= kMaxShown)
            break;
        QuestVM& vm = rows[iCount++];
        vm.slot = q.slot;
        vm.kind = KindName(q.kind);
        vm.kind_class = KindClass(q.kind);
        vm.title = RoseRmlText::FromGame(q.title.c_str());
        vm.objective = RoseRmlText::FromGame(daily.Objective(q).c_str());
        vm.text = RoseRmlText::FromGame(q.text.c_str());
        vm.level = q.level > 0 ? Printf("Level %d", q.level) : Rml::String("Any level");
        vm.zuly = q.zuly > 0 ? Grouped(q.zuly) + " zuly" : Rml::String();
        vm.exp = q.exp > 0 ? Grouped(q.exp) + " EXP" : Rml::String();
        vm.clan = q.clanPoints > 0 ? Printf("%d clan points", q.clanPoints) : Rml::String();
        vm.satchel = q.satchel > 0 ? RoseRmlText::FromGame(ITEM_NAME(ITEM_TYPE_USE, q.satchel)) : Rml::String();
        vm.status = RoseRmlText::FromGame(daily.Progress(q).c_str());
        if (q.state == DAILY_STATE_OFFERED && q.level > 0 && iLevel < q.level - 5)
            vm.status = Printf("From level %d", q.level - 5);
        vm.can_accept = q.state == DAILY_STATE_OFFERED && (q.level <= 0 || iLevel >= q.level - 5);
        vm.can_turn_in = q.state == DAILY_STATE_READY || (q.state == DAILY_STATE_TAKEN && daily.CarriesEnough(q));
        vm.done = q.state == DAILY_STATE_DONE;
        vm.used = true;
    }
    for (int i = iCount; i < kMaxShown; ++i) {
        rows[i] = QuestVM();
        rows[i].slot = i;
        rows[i].kind_class = "k-hunt";
        rows[i].can_accept = rows[i].can_turn_in = rows[i].done = rows[i].used = false;
    }
    if (rows != m_Quests) {
        m_Quests.swap(rows);
        m_Model.DirtyVariable("quests");
    }
    if (iCount != m_iCount) {
        m_iCount = iCount;
        m_Model.DirtyVariable("count");
    }
    if (strTitle != m_strTitle) {
        m_strTitle = strTitle;
        m_Model.DirtyVariable("title");
    }
}

void
RoseRmlDailyBoard::Update() {
    if (m_pDocument == NULL)
        return;

    CDailyQuests& daily = CDailyQuests::Instance();
    const bool bInWorld = RoseUi2::IsActive() && g_pAVATAR != NULL
        && CGame::GetInstance().GetCurrStateID() == CGame::GS_MAIN;

    const int iRequest = daily.TakeOpenRequest();
    if (iRequest >= 0 && bInWorld) {
        if (!m_bOpen)
            RoseUi2::PlayWindowSound(DLG_TYPE_QUEST, true);
        m_bOpen = true;
        m_iBoard = iRequest;
        m_nZoneNO = g_pTerrain ? (short)g_pTerrain->GetZoneNO() : 0;
        m_uSampled = 0;
    }
    if (!bInWorld)
        m_bOpen = false;

    // walked away from the board, or another zone
    if (m_bOpen) {
        CObjCHAR* pBoard = g_pObjMGR->Get_CharOBJ(daily.ClickedBoard(), false);
        const bool bZone = g_pTerrain && (short)g_pTerrain->GetZoneNO() == m_nZoneNO;
        bool bNear = false;
        if (pBoard && pBoard->Get_CharNO() == DAILY_BOARD_NPC) {
            const float dx = pBoard->Get_CurPOS().x - g_pAVATAR->Get_CurPOS().x;
            const float dy = pBoard->Get_CurPOS().y - g_pAVATAR->Get_CurPOS().y;
            bNear = std::sqrt(dx * dx + dy * dy) <= DAILY_BOARD_TALK_CM;
        }
        if (!bZone || !bNear)
            Close();
    }

    SetVisible(m_bOpen && bInWorld);
    if (!m_bVisible)
        return;

    // the bag counts of a materials quest change without a packet: resample each second
    const int iSeconds = daily.SecondsToReset();
    if (m_uSampled != daily.Version() || iSeconds != m_iShownSeconds) {
        m_uSampled = daily.Version();
        Sample();
    }
    if (iSeconds != m_iShownSeconds) {
        m_iShownSeconds = iSeconds;
        const Rml::String strReset = iSeconds >= 3600
            ? Printf("New quests in %d h %02d min", iSeconds / 3600, (iSeconds % 3600) / 60)
            : Printf("New quests in %d min", (std::max)(1, iSeconds / 60));
        if (strReset != m_strReset) {
            m_strReset = strReset;
            m_Model.DirtyVariable("reset");
        }
    }

    const Rml::Vector2i view = m_pContext->GetDimensions();
    RoseRmlLayout::Clamp(m_pPanel, view.x, view.y);
}
