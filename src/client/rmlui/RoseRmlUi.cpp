#include "stdafx.h"

#include "RoseRmlUi.h"

#include "RoseRmlBuffBar.h"
#include "RoseRmlDamageMeter.h"
#include "RoseRmlOptions.h"
#include "RoseRmlNotifyButtons.h"
#include "RoseRmlZoneTimers.h"
#include "RoseRmlDailyBoard.h"
#include "RoseRmlDailyTracker.h"
#include "RoseRmlChat.h"
#include "RoseRmlLayout.h"
#include "RoseRmlStatusPanel.h"
#include "RoseRmlTargetFrame.h"
#include "RoseRmlSummons.h"
#include "RoseRmlRenderer.h"
#include "RoseRmlSkillBar.h"
#include "RoseRmlSkillWindow.h"
#include "RoseRmlCharacterWindow.h"
#include "RoseRmlPartyFrames.h"
#include "RoseRmlPartyInvite.h"
#include "RoseRmlPartyOptions.h"
#include "RoseRmlMessageBox.h"
#include "RoseRmlInventory.h"
#include "RoseRmlQuestJournal.h"
#include "RoseRmlMinimap.h"
#include "RoseRmlConversation.h"
#include "RoseRmlShop.h"
#include "RoseRmlNumberInput.h"
#include "RoseRmlTrade.h"
#include "RoseRmlTradeInvite.h"
#include "RoseRmlStorage.h"
#include "RoseRmlAvatarStore.h"
#include "RoseRmlPrivateStore.h"
#include "RoseRmlGoodsForm.h"
#include "RoseRmlSeparate.h"
#include "RoseRmlUpgrade.h"
#include "RoseRmlCraft.h"
#include "RoseRmlMenuBar.h"
#include "RoseRmlSystemMenu.h"
#include "RoseRmlCommunity.h"
#include "RoseRmlClan.h"
#include "RoseRmlClanOrganize.h"
#include "RoseRmlSkillTree.h"
#include "RoseRmlMessages.h"
#include "RoseRmlChatRoom.h"
#include "RoseRmlSystem.h"
#include "RoseRmlText.h"
#include "RoseRmlIcons.h"
#include "RoseUi2.h"

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>

#include "rose/common/log.h"

#include "../interface/CDragNDropMgr.h"
#include "../interface/CInfo.h"
#include "../interface/CToolTipMgr.h"
#include "../Network/CNetwork.h"
#include "../CObjUSER.h"
#include "../Game.h"
#include "tgamectrl/tcommand.h"
#include "../System/CGame.h"
#include "tgamectrl/winctrl.h"
#include "tgamectrl/teditbox.h"
#include "../interface/interfacetype.h"
#include "../interface/it_mgr.h"
#include "../interface/IO_ImageRes.h"
#include "../gamecommon/item.h"
#include "../Sound/IO_Sound.h"
#include "rose/io/stb.h"

#include <stdlib.h>
#include <deque>
#include <string>

namespace {

RoseRmlRenderer* g_pRenderer = NULL;
RoseRmlSystem* g_pSystem = NULL;
Rml::Context* g_pContext = NULL;
RoseRmlDamageMeter g_DamageMeter;
RoseRmlStatusPanel g_StatusPanel; ///< UI2: replaces CAvatarInfoDlg
RoseRmlBuffBar g_BuffBar; ///< UI2: replaces CEndurancePack::Draw
RoseRmlTargetFrame g_TargetFrame; ///< UI2: new, the selected target
RoseRmlSummons g_Summons; ///< UI2: replaces CSummonInfoPanel
RoseRmlOptions g_Options; ///< UI2: replaces COptionDlg, and the old Interface window ( its tab )
RoseRmlSkillBar g_SkillBar; ///< UI2: replaces the two CQuickBARs ( as their view )
RoseRmlSkillWindow g_SkillWindow; ///< UI2: replaces CSkillDLG ( a window )
RoseRmlCharacterWindow g_CharacterWindow; ///< UI2: replaces CCharacterDLG ( a window )
RoseRmlPartyFrames g_PartyFrames; ///< UI2: replaces CPartyDlg
RoseRmlPartyOptions g_PartyOptions; ///< UI2: replaces CPartyOptionDlg ( a window )
RoseRmlPartyInvite g_PartyInvite; ///< UI2: replaces the party request message box
RoseRmlMessageBox g_MessageBox; ///< UI2: questions and notices ( opt-in CMsgBox stand-in )
RoseRmlInventory g_Inventory; ///< UI2: replaces CItemDlg ( a window, a view over it )
RoseRmlQuestJournal g_QuestJournal; ///< UI2: replaces CQuestDlg ( a window )
RoseRmlMinimap g_Minimap; ///< UI2: replaces CMinimapDLG ( a view over it )
RoseRmlConversation g_Conversation; ///< UI2: replaces the three conversation dialogs
RoseRmlShop g_Shop; ///< UI2: replaces CStoreDLG + CDealDLG ( a view over them )
RoseRmlNumberInput g_NumberInput; ///< UI2: replaces CNumberInputDlg
RoseRmlTrade g_Trade; ///< UI2: replaces CExchangeDLG ( a view over it )
RoseRmlTradeInvite g_TradeInvite; ///< UI2: replaces the trade request message box
RoseRmlStorage g_Storage; ///< UI2: replaces CBankDlg ( a view over it ) and its zuly box
RoseRmlAvatarStore g_AvatarStore; ///< UI2: replaces CAvatarStoreDlg ( a view over it )
RoseRmlPrivateStore g_PrivateStore; ///< UI2: replaces CPrivateStoreDlg ( a view over it )
RoseRmlGoodsForm g_GoodsForm; ///< UI2: replaces CGoodsDlg ( the shop's price form )
RoseRmlSeparate g_Separate; ///< UI2: replaces CSeparateDlg ( break down )
RoseRmlUpgrade g_Upgrade; ///< UI2: replaces CUpgradeDlg ( refine )
RoseRmlCraft g_Craft; ///< UI2: replaces CMakeDLG ( crafting )
RoseRmlMenuBar g_MenuBar; ///< UI2: replaces CMenuDlg ( the pop-up menu ), always shown
RoseRmlSystemMenu g_SystemMenu; ///< UI2: replaces CSystemDLG ( exit / character select )
RoseRmlCommunity g_Community; ///< UI2: replaces CCommDlg + CAddFriendDlg ( friends )
RoseRmlMessages g_Messages; ///< UI2: replaces the CPrivateChatDlg windows ( one, tabbed )
RoseRmlChatRoom g_ChatRoom; ///< UI2: replaces CChatRoomDlg ( the room you are in )
RoseRmlClan g_Clan; ///< UI2: replaces CClanDlg + CClanRegistNotice
RoseRmlClanOrganize g_ClanOrganize; ///< UI2: replaces CClanOrganizeDlg ( found a clan )
RoseRmlSkillTree g_SkillTree; ///< UI2: replaces CSkillTreeDlg ( generated from LIST_SKILL )
RoseRmlNotifyButtons g_NotifyButtons; ///< UI2: the tutorial's notify buttons ( CNotifyButtonDlg )
RoseRmlDailyTracker g_DailyTracker; ///< UI2: the daily quests held, on screen
RoseRmlDailyBoard g_DailyBoard; ///< UI2: the daily quest board window ( GSV_DAILY_QUEST )
RoseRmlZoneTimers g_ZoneTimers; ///< UI2: the zone's countdowns ( CZoneTimers, GSV_ZONE_TIMER )
RoseRmlChat g_Chat; ///< UI2: replaces CChatDLG + CChatFilterDlg
bool g_bInitialised = false;
int g_iEnabled = -1; ///< -1 = not yet resolved

/// The classic button click ( CLICKSID in the dialog XML: 90 of the 96
/// buttons that have one use 8 ).
const short kClickSound = 8;

/// UI2 buttons click like the classic ones. One listener on the context sees
/// every click ( they bubble to the root ): a .ui-btn, or any custom button
/// marked .ui-click, plays the sound. .ui-close is left out on purpose -- the
/// window's own close sound plays instead ( RoseUi2::PlayWindowSound ).
class ClickSoundListener: public Rml::EventListener {
public:
    void ProcessEvent(Rml::Event& ev) override {
        for (Rml::Element* pEl = ev.GetTargetElement(); pEl != NULL; pEl = pEl->GetParentNode()) {
            if (pEl->IsClassSet("ui-static")) /// styled as a button, is not one
                return;
            if (pEl->IsClassSet("ui-btn") || pEl->IsClassSet("ui-click")) {
                /// click-sid: the control's own classic sound, where it had
                /// another ( the store's tabs are radio buttons, which play 1 ).
                const int iSound = pEl->GetAttribute<int>("click-sid", kClickSound);
                if (g_pSoundLIST != NULL && iSound > 0)
                    g_pSoundLIST->IDX_PlaySound((short)iSound);
                return;
            }
            if (pEl->GetOwnerDocument() == pEl)
                return;
        }
    }
};
ClickSoundListener g_ClickSound;

/// --- slow-frame report ---------------------------------------------------------
/// When the UI's share of one frame ( every panel's Update, RmlUi's own update
/// -- data bindings, styles, layout -- and the render, which also decodes queued
/// textures ) passes kSlowUiMs, one log line says where it went. First opens
/// are the usual suspects: a document laid out and its data-for rows built for
/// the first time. At most one line a second.
const double kSlowUiMs = 8.0;

struct UiSlice {
    const char* pszName;
    double fMs;
};
UiSlice g_UiSlices[32];
int g_iUiSlices = 0;
DWORD g_dwLastSlowLog = 0;

double
NowMs() {
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

void
AddSlice(const char* pszName, double fMs) {
    if (g_iUiSlices < (int)(sizeof(g_UiSlices) / sizeof(g_UiSlices[0]))) {
        g_UiSlices[g_iUiSlices].pszName = pszName;
        g_UiSlices[g_iUiSlices].fMs = fMs;
        ++g_iUiSlices;
    }
}

/// Times one statement into the report.
#define UI_TIMED(name, stmt)                   \
    do {                                       \
        const double fStart_ = NowMs();        \
        stmt;                                  \
        AddSlice(name, NowMs() - fStart_);     \
    } while (0)

/// --- /uistats -------------------------------------------------------------------
/// One sample per rendered frame during a capture of kStatsWindowMs, started
/// by /uistats -- nothing is recorded otherwise: what the UI cost ( panel
/// updates + RmlUi's update; RmlUi's render ) and what it drew.
const double kStatsWindowMs = 3000.0;
bool g_bStatsCapture = false;
double g_fStatsCaptureEnd = 0.0;
void ReportUiStats();

struct UiFrameSample {
    double fAt; ///< NowMs() when it was taken
    double fFrameMs; ///< since the previous rendered frame
    double fUpdateMs;
    double fRenderMs;
    RoseRmlRenderer::FrameStats draw;
};
std::deque<UiFrameSample> g_UiSamples;
double g_fLastRenderAt = 0.0;

void
RecordUiFrameSample(double fRenderMs) {
    const double fNow = NowMs();
    UiFrameSample s;
    s.fAt = fNow;
    s.fFrameMs = (g_fLastRenderAt > 0.0) ? fNow - g_fLastRenderAt : 0.0;
    g_fLastRenderAt = fNow;
    s.fRenderMs = fRenderMs;
    s.fUpdateMs = 0.0;
    for (int i = 0; i < g_iUiSlices; ++i) {
        if (strcmp(g_UiSlices[i].pszName, "rml-begin") != 0
            && strcmp(g_UiSlices[i].pszName, "rml-render") != 0)
            s.fUpdateMs += g_UiSlices[i].fMs;
    }
    s.draw = g_pRenderer ? g_pRenderer->GetFrameStats() : RoseRmlRenderer::FrameStats();
    /// The first frame has no previous one to measure from.
    if (s.fFrameMs > 0.0)
        g_UiSamples.push_back(s);

    if (fNow >= g_fStatsCaptureEnd) {
        g_bStatsCapture = false;
        ReportUiStats();
        g_UiSamples.clear();
    }
}

void
ReportSlowUiFrame() {
    double fTotal = 0.0;
    for (int i = 0; i < g_iUiSlices; ++i)
        fTotal += g_UiSlices[i].fMs;

    if (fTotal >= kSlowUiMs && GetTickCount() - g_dwLastSlowLog >= 1000) {
        g_dwLastSlowLog = GetTickCount();
        std::string strParts;
        for (int i = 0; i < g_iUiSlices; ++i) {
            if (g_UiSlices[i].fMs < 0.5)
                continue;
            char szPart[64];
            _snprintf(szPart, sizeof(szPart), " %s=%.1f", g_UiSlices[i].pszName, g_UiSlices[i].fMs);
            szPart[sizeof(szPart) - 1] = '\0';
            strParts += szPart;
        }
        /// The renderer's share of the render: what it had to build.
        const RoseRmlRenderer::WorkStats work = g_pRenderer ? g_pRenderer->TakeWorkStats()
                                                            : RoseRmlRenderer::WorkStats();
        LOG_INFO("[rmlui] slow UI frame: {:.1f} ms:{} | built: {} geometry {:.1f} ms, {} textures "
                 "{:.1f} ms, {} gradients {:.1f} ms",
            fTotal, strParts.c_str(), work.iGeometries, work.fGeometryMs, work.iGenerated,
            work.fGeneratedMs, work.iShaders, work.fShaderMs);
    }
    if (g_pRenderer)
        g_pRenderer->TakeWorkStats(); /// per frame
    g_iUiSlices = 0;
}

/// The death window's answers ( CRestartDLG's buttons ). Only while still dead:
/// a box answered late must not ask for a second revive.
class CTCmdRevive: public CTCommand {
public:
    explicit CTCmdRevive(BYTE btType): m_btType(btType) {}
    virtual bool Exec(CTObject*) {
        if (g_pNet != NULL && g_pAVATAR != NULL && g_pAVATAR->Get_HP() <= 0)
            g_pNet->Send_cli_REVIVE_REQ(m_btType);
        return true;
    }

private:
    BYTE m_btType;
};

/// The death window: a message box entry, urgent, of its own type, which
/// IT_MGR's open / close / "is open" for DLG_TYPE_RESTART reach through the
/// window routing.
void
OpenRestart() {
    if (g_MessageBox.IsTypePending(RoseRmlUi::kMsgTypeRestart))
        return;
    RoseRmlMessageBox::Request req;
    req.title = "You have fallen";
    req.text = "Where do you want to revive?";
    req.ok = "Save point";
    req.cancel = "Revive here";
    req.pOk = new CTCmdRevive(REVIVE_TYPE_SAVE_POS);
    req.pCancel = new CTCmdRevive(REVIVE_TYPE_REVIVE_POS);
    req.iType = RoseRmlUi::kMsgTypeRestart;
    req.bUrgent = true;
    if (g_MessageBox.Show(req)) {
        RoseUi2::PlayWindowSound(DLG_TYPE_RESTART, true);
    } else {
        delete req.pOk;
        delete req.pCancel;
    }
}

/// True between a left-press on a panel and its release. Needed because a panel
/// drag continues after the cursor leaves the panel: without it, the move and
/// release events stop being forwarded mid-drag and the handle latches on.
bool g_bDragging = false;

/// Buttons pressed in the world ( not over a panel ), one bit per RmlUi
/// button index. Until such a button comes back up the mouse is the world's,
/// wherever the cursor goes -- as in the classic UI: a right-drag rotating the
/// camera that crossed a panel used to have its moves eaten there, the camera
/// froze, then jumped by the whole distance once the cursor came out.
unsigned g_uWorldButtons = 0;

/// A release outside the game window never arrives: drop any world button
/// that is no longer physically down.
void
ForgetReleasedWorldButtons() {
    static const int kVk[3] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
    for (int i = 0; i < 3; ++i) {
        if ((g_uWorldButtons & (1u << i)) && (GetAsyncKeyState(kVk[i]) & 0x8000) == 0)
            g_uWorldButtons &= ~(1u << i);
    }
}

/// --- text fields ----------------------------------------------------------------
/// An RmlUi <input type="text"> ( or password, or a textarea ) with the focus
/// owns the keyboard: every key and character goes to it and none reaches the
/// game, or typing a shop's name would open the bag on "i". Plain English only
/// ( printable ASCII ), no IME. A field marked numeric takes digits only.
/// The focus goes away on Enter, Escape, a click in the world, or when its
/// window closes; the character of an Enter / Escape answered on key-down is
/// swallowed too ( it would open the chat ).

WPARAM g_TextSwallowChar = 0;

Rml::Element*
FocusedTextField() {
    if (g_pContext == NULL)
        return NULL;
    Rml::Element* pEl = g_pContext->GetFocusElement();
    if (pEl == NULL)
        return NULL;
    const Rml::String& strTag = pEl->GetTagName();
    if (strTag == "textarea") {
    } else if (strTag == "input") {
        const Rml::String strType = pEl->GetAttribute<Rml::String>("type", "text");
        if (strType != "text" && strType != "password")
            return NULL;
    } else {
        return NULL;
    }
    if (pEl->IsPseudoClassSet("disabled") || pEl->HasAttribute("disabled"))
        return NULL;
    Rml::ElementDocument* pDoc = pEl->GetOwnerDocument();
    if (pDoc == NULL || !pDoc->IsVisible())
        return NULL;
    return pEl;
}

int
KeyModifiers() {
    int iMods = 0;
    if (GetKeyState(VK_CONTROL) < 0)
        iMods |= Rml::Input::KM_CTRL;
    if (GetKeyState(VK_SHIFT) < 0)
        iMods |= Rml::Input::KM_SHIFT;
    if (GetKeyState(VK_MENU) < 0)
        iMods |= Rml::Input::KM_ALT;
    if (GetKeyState(VK_NUMLOCK) & 1)
        iMods |= Rml::Input::KM_NUMLOCK;
    return iMods;
}

Rml::Input::KeyIdentifier
KeyFromVk(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z')
        return (Rml::Input::KeyIdentifier)(Rml::Input::KI_A + (int)(vk - 'A'));
    if (vk >= '0' && vk <= '9')
        return (Rml::Input::KeyIdentifier)(Rml::Input::KI_0 + (int)(vk - '0'));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        return (Rml::Input::KeyIdentifier)(Rml::Input::KI_NUMPAD0 + (int)(vk - VK_NUMPAD0));
    switch (vk) {
        case VK_BACK: return Rml::Input::KI_BACK;
        case VK_DELETE: return Rml::Input::KI_DELETE;
        case VK_LEFT: return Rml::Input::KI_LEFT;
        case VK_RIGHT: return Rml::Input::KI_RIGHT;
        case VK_UP: return Rml::Input::KI_UP;
        case VK_DOWN: return Rml::Input::KI_DOWN;
        case VK_HOME: return Rml::Input::KI_HOME;
        case VK_END: return Rml::Input::KI_END;
        case VK_PRIOR: return Rml::Input::KI_PRIOR;
        case VK_NEXT: return Rml::Input::KI_NEXT;
        case VK_RETURN: return Rml::Input::KI_RETURN;
        case VK_ESCAPE: return Rml::Input::KI_ESCAPE;
        case VK_TAB: return Rml::Input::KI_TAB;
        default: return Rml::Input::KI_UNKNOWN;
    }
}

/// Keys and characters for a focused text field; true = consumed.
bool
ProcessTextFieldKey(UINT uiMsg, WPARAM wParam) {
    if (uiMsg == WM_CHAR && g_TextSwallowChar != 0 && wParam == g_TextSwallowChar) {
        g_TextSwallowChar = 0;
        return true;
    }

    Rml::Element* pField = FocusedTextField();
    if (pField == NULL)
        return false;

    if (uiMsg == WM_KEYDOWN || uiMsg == WM_KEYUP) {
        /// F-keys are the game's from any field: the skill bar's F1-F8 work
        /// while typing ( the chat in "Always typing" mode has the keyboard
        /// nearly all the time ).
        if (wParam >= VK_F1 && wParam <= VK_F12)
            return false;
        /// The chat in "Always typing" mode: Escape is the game's ( it closes
        /// windows ), and the field keeps the keyboard.
        if (wParam == VK_ESCAPE && pField->HasAttribute("esc-to-game"))
            return false;
    }

    if (uiMsg == WM_CHAR) {
        const bool bNumeric = pField->HasAttribute("numeric");
        if (wParam >= 0x20 && wParam < 0x7F && !(GetKeyState(VK_CONTROL) < 0)
            && (!bNumeric || (wParam >= '0' && wParam <= '9')))
            g_pContext->ProcessTextInput((Rml::Character)wParam);
        return true; /// nothing typed reaches the chat
    }
    if (uiMsg == WM_KEYUP)
        return true;

    /// WM_KEYDOWN.
    g_TextSwallowChar = 0;
    const Rml::Input::KeyIdentifier key = KeyFromVk(wParam);
    if (key != Rml::Input::KI_UNKNOWN)
        g_pContext->ProcessKeyDown(key, KeyModifiers()); /// Enter: a "change" with linebreak
    if (wParam == VK_RETURN || wParam == VK_ESCAPE) {
        g_TextSwallowChar = wParam;
        /// The panel may have closed on it, taking the field with it. A
        /// conversation's field ( keep-focus ) keeps the keyboard on Enter:
        /// the next line is typed straight away, as in the classic chat
        /// windows -- only Escape or a click elsewhere lets go. A textarea
        /// ( the clan notice ) takes Enter as a new line and keeps it too.
        if (Rml::Element* pStill = FocusedTextField()) {
            const bool bKeep =
                pStill->HasAttribute("keep-focus") || pStill->GetTagName() == "textarea";
            if (wParam == VK_ESCAPE || !bKeep)
                pStill->Blur();
        }
    }
    return true;
}

/// Assets live loose under the launch dir. The VFS-vs-loose decision for
/// shipping .rml/.rcss is Phase 1 work ( see doc/rmlui-evaluation.md ); the
/// spike deliberately uses loose files so iteration needs no rebake.
const char* kAssetDir = "3ddata/rmlui/";

bool
ResolveEnabled() {
    if (g_iEnabled >= 0)
        return g_iEnabled != 0;

    g_iEnabled = 0;

    /// UI2 ( RoseUi2.h ) is built on this overlay, so asking for UI2 also
    /// switches RmlUi on -- a player picking the new interface should not have
    /// to know about a second key.
    const char* kEnvKeys[] = {"ROSE_RMLUI", "ROSE_UI2"};
    const char* kIniKeys[] = {"RMLUI", "UI2"};
    for (int i = 0; i < 2 && !g_iEnabled; ++i) {
        const char* pEnv = getenv(kEnvKeys[i]);
        if (pEnv != NULL && *pEnv != '0') {
            g_iEnabled = 1;
        } else {
            char szBuf[16] = {0};
            /// Same INI the D3D9EX A/B switch uses.
            GetPrivateProfileStringA("VIDEO", kIniKeys[i], "0", szBuf, sizeof(szBuf),
                ".\\rose-next.ini");
            if (szBuf[0] != '\0' && szBuf[0] != '0')
                g_iEnabled = 1;
        }
    }

    /// Always say which path is live: a toggle that silently does nothing
    /// produces a false negative, which cost a debugging round on the D3D9Ex
    /// work.
    LOG_INFO("[rmlui] spike overlay {}", g_iEnabled ? "ENABLED" : "disabled");
    return g_iEnabled != 0;
}

/// Whether the cursor is over an actual panel, i.e. whether an input event
/// should be consumed instead of reaching the game world.
///
/// Deliberately NOT based on Context::GetHoverElement(). Each document's <body>
/// spans the whole viewport on purpose -- ElementHandle clamps a panel drag to
/// the move target's containing block, so a collapsed body makes panels nearly
/// immovable -- which means the hover element is a screen-wide hit target
/// whenever a document is open. Filtering that by tag name proved unreliable
/// and cost a round of "the game accepts no input at all".
///
/// Instead this tests the cursor against the geometry of each visible panel.
/// The contract is ours to keep: **a panel is a direct child of <body>**, so
/// every top-level child of every visible document is treated as solid UI and
/// everything else is transparent to the game. Nested content does not need
/// checking because it is inside its panel's box by construction.
bool
IsPointOverPanel(int x, int y) {
    if (g_pContext == NULL)
        return false;
    /// Screenshot mode ( Alt+H ): nothing is drawn, so nothing is solid --
    /// presses, wheel and the cursor all belong to the world.
    if (g_GameDATA.m_bNoUI)
        return false;

    const float fx = (float)x;
    const float fy = (float)y;

    const int iDocs = g_pContext->GetNumDocuments();
    for (int i = 0; i < iDocs; ++i) {
        Rml::ElementDocument* pDoc = g_pContext->GetDocument(i);
        if (pDoc == NULL || !pDoc->IsVisible())
            continue;

        const int iChildren = pDoc->GetNumChildren();
        for (int c = 0; c < iChildren; ++c) {
            Rml::Element* pPanel = pDoc->GetChild(c);
            if (pPanel == NULL || !pPanel->IsVisible())
                continue;

            const Rml::Vector2f offset = pPanel->GetAbsoluteOffset(Rml::BoxArea::Border);
            const Rml::Vector2f size = pPanel->GetBox().GetSize(Rml::BoxArea::Border);
            if (size.x <= 0.0f || size.y <= 0.0f)
                continue;

            if (fx >= offset.x && fy >= offset.y && fx < offset.x + size.x
                && fy < offset.y + size.y)
                return true;
        }
    }

    return false;
}

/// Maps a Win32 mouse message to RmlUi's button index, or -1.
int
MouseButtonFromMsg(UINT uiMsg) {
    switch (uiMsg) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            return 0;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            return 1;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            return 2;
        default:
            return -1;
    }
}

} // namespace

namespace RoseRmlUi {

bool
IsEnabled() {
    return ResolveEnabled();
}

bool
Initialise(HWND hWnd, void* pD3DDevice, int iWidth, int iHeight) {
    if (!ResolveEnabled())
        return false;
    if (g_bInitialised)
        return true;
    if (pD3DDevice == NULL)
        return false;

    g_pSystem = new RoseRmlSystem();
    g_pRenderer = new RoseRmlRenderer();

    if (!g_pRenderer->Initialise((IDirect3DDevice9*)pD3DDevice)) {
        LOG_ERROR("[rmlui] render interface failed to initialise");
        delete g_pRenderer;
        g_pRenderer = NULL;
        delete g_pSystem;
        g_pSystem = NULL;
        return false;
    }
    g_pRenderer->SetViewportSize(iWidth, iHeight);

    Rml::SetSystemInterface(g_pSystem);
    Rml::SetRenderInterface(g_pRenderer);

    if (!Rml::Initialise()) {
        LOG_ERROR("[rmlui] Rml::Initialise failed");
        return false;
    }

    g_pContext = Rml::CreateContext("main", Rml::Vector2i(iWidth, iHeight));
    if (g_pContext == NULL) {
        LOG_ERROR("[rmlui] failed to create context");
        Rml::Shutdown();
        return false;
    }

    Rml::Debugger::Initialise(g_pContext);
    g_pContext->AddEventListener("click", &g_ClickSound);

    /// Fonts: the client's own UI font is Verdana ( CStringManager::
    /// GetFontNameByCharSet is hardcoded to it ), so load that from the system
    /// font directory to match the rest of the HUD. The bundled Lato face is the
    /// fallback for machines where it is missing.
    bool bFont = false;
    char szWinDir[MAX_PATH] = {0};
    if (GetWindowsDirectoryA(szWinDir, MAX_PATH) > 0) {
        const std::string strFonts = std::string(szWinDir) + "\\Fonts\\";
        bFont = Rml::LoadFontFace((strFonts + "verdana.ttf").c_str());
        /// Bold is a separate face; without it font-weight: bold silently
        /// synthesises nothing and headers look identical to body text.
        Rml::LoadFontFace((strFonts + "verdanab.ttf").c_str());
    }
    if (!bFont) {
        const std::string strFallback = std::string(kAssetDir) + "fonts/LatoLatin-Regular.ttf";
        if (!Rml::LoadFontFace(strFallback.c_str()))
            LOG_WARN("[rmlui] no font face could be loaded; text will not render");
        else
            LOG_WARN("[rmlui] Verdana unavailable, using bundled Lato fallback");
    }

    g_DamageMeter.Initialise(g_pContext, kAssetDir);
    g_StatusPanel.Initialise(g_pContext, kAssetDir);
    g_BuffBar.Initialise(g_pContext, kAssetDir);
    g_BuffBar.SetAnchor(g_StatusPanel.GetPanel());
    g_TargetFrame.Initialise(g_pContext, kAssetDir);
    g_Summons.Initialise(g_pContext, kAssetDir);
    g_Options.Initialise(g_pContext, kAssetDir);
    g_SkillBar.Initialise(g_pContext, kAssetDir);
    g_SkillWindow.Initialise(g_pContext, kAssetDir);
    g_CharacterWindow.Initialise(g_pContext, kAssetDir);
    g_PartyFrames.Initialise(g_pContext, kAssetDir);
    g_PartyOptions.Initialise(g_pContext, kAssetDir);
    g_PartyOptions.SetAnchor(g_PartyFrames.GetPanel());
    g_PartyInvite.Initialise(g_pContext, kAssetDir);
    g_Inventory.Initialise(g_pContext, kAssetDir);
    g_QuestJournal.Initialise(g_pContext, kAssetDir);
    g_Minimap.Initialise(g_pContext, kAssetDir);
    g_Conversation.Initialise(g_pContext, kAssetDir);
    g_Shop.Initialise(g_pContext, kAssetDir);
    g_Trade.Initialise(g_pContext, kAssetDir);
    g_TradeInvite.Initialise(g_pContext, kAssetDir);
    g_Storage.Initialise(g_pContext, kAssetDir);
    g_AvatarStore.Initialise(g_pContext, kAssetDir);
    g_PrivateStore.Initialise(g_pContext, kAssetDir);
    g_GoodsForm.Initialise(g_pContext, kAssetDir);
    g_Separate.Initialise(g_pContext, kAssetDir);
    g_Upgrade.Initialise(g_pContext, kAssetDir);
    g_Craft.Initialise(g_pContext, kAssetDir);
    g_MenuBar.Initialise(g_pContext, kAssetDir);
    g_SystemMenu.Initialise(g_pContext, kAssetDir);
    g_Community.Initialise(g_pContext, kAssetDir);
    g_Messages.Initialise(g_pContext, kAssetDir);
    g_ChatRoom.Initialise(g_pContext, kAssetDir);
    g_Clan.Initialise(g_pContext, kAssetDir);
    g_ClanOrganize.Initialise(g_pContext, kAssetDir);
    g_SkillTree.Initialise(g_pContext, kAssetDir);
    g_NotifyButtons.Initialise(g_pContext, kAssetDir);
    g_ZoneTimers.Initialise(g_pContext, kAssetDir);
    g_DailyBoard.Initialise(g_pContext, kAssetDir);
    g_DailyTracker.Initialise(g_pContext, kAssetDir);
    g_Chat.Initialise(g_pContext, kAssetDir);
    /// Late, so they stack over the windows that ask them.
    g_NumberInput.Initialise(g_pContext, kAssetDir);
    g_MessageBox.Initialise(g_pContext, kAssetDir);

    /// After every document is loaded: the lock walks their <handle>s.
    RoseRmlLayout::Initialise(g_pContext);

    g_bInitialised = true;
    return true;
}

void
Shutdown() {
    if (!g_bInitialised)
        return;

    g_DamageMeter.Shutdown();
    g_StatusPanel.Shutdown();
    g_BuffBar.Shutdown();
    g_TargetFrame.Shutdown();
    g_Summons.Shutdown();
    g_Options.Shutdown();
    g_SkillBar.Shutdown();
    g_SkillWindow.Shutdown();
    g_CharacterWindow.Shutdown();
    g_PartyFrames.Shutdown();
    g_PartyOptions.Shutdown();
    g_PartyInvite.Shutdown();
    g_Inventory.Shutdown();
    g_QuestJournal.Shutdown();
    g_Minimap.Shutdown();
    g_Conversation.Shutdown();
    g_Shop.Shutdown();
    g_Trade.Shutdown();
    g_TradeInvite.Shutdown();
    g_Storage.Shutdown();
    g_AvatarStore.Shutdown();
    g_PrivateStore.Shutdown();
    g_GoodsForm.Shutdown();
    g_Separate.Shutdown();
    g_Upgrade.Shutdown();
    g_Craft.Shutdown();
    g_MenuBar.Shutdown();
    g_SystemMenu.Shutdown();
    g_Community.Shutdown();
    g_Messages.Shutdown();
    g_ChatRoom.Shutdown();
    g_Clan.Shutdown();
    g_ClanOrganize.Shutdown();
    g_SkillTree.Shutdown();
    g_NotifyButtons.Shutdown();
    g_ZoneTimers.Shutdown();
    g_DailyBoard.Shutdown();
    g_DailyTracker.Shutdown();
    g_Chat.Shutdown();
    g_NumberInput.Shutdown();
    g_MessageBox.Shutdown();
    RoseRmlLayout::Shutdown();
    g_pContext = NULL;

    Rml::Debugger::Shutdown();
    Rml::Shutdown();

    if (g_pRenderer != NULL) {
        g_pRenderer->Shutdown();
        delete g_pRenderer;
        g_pRenderer = NULL;
    }
    delete g_pSystem;
    g_pSystem = NULL;

    g_bInitialised = false;
}

/// resetScreen() releases the D3D device and creates a brand new one
/// ( zz_renderer_d3d::cleanup -> SAFE_RELEASE(d3d_device), then initialize() ).
/// Any cached device pointer is therefore dead after a resolution change,
/// fullscreen toggle or frame-drag resize.
///
/// Explicitly hooking every call site proved unreliable -- they are spread
/// across CApplication (5) and the video options dialog (2), plus
/// CGameStatePrepareMain's resetScreenIfNeeded, and it is easy to add another. So the authoritative check is this one: compare the engine's
/// current device against ours every frame and rebuild when it changes. The
/// explicit hooks remain as an optimisation ( they release while the old device
/// is still current, which is tidier ), but correctness does not depend on them.
///
/// Releasing our resources here is safe even though the engine already dropped
/// its reference: our own outstanding references keep the old device object
/// alive until we let go, so this is an orderly teardown rather than a
/// use-after-free.
static void
SyncDeviceIfChanged() {
    if (!g_bInitialised || g_pRenderer == NULL)
        return;

    IDirect3DDevice9* pCurrent = reinterpret_cast<IDirect3DDevice9*>(::getDevice());
    if (pCurrent == g_pRenderer->GetDevice())
        return;

    /// Reaching this means an unhooked resetScreen() ran -- e.g. the video
    /// options apply path ( coptiondlg.cpp ). That is expected and handled; the
    /// line is here so such paths stay visible rather than silently working.
    LOG_INFO("[rmlui] device changed without a hook, rebuilding overlay resources");

    Rml::ReleaseTextures();
    g_pRenderer->ReleaseDeviceObjects();
    g_pRenderer->SetDevice(pCurrent);

    if (pCurrent != NULL) {
        int iWidth = g_pCApp->GetWIDTH();
        int iHeight = g_pCApp->GetHEIGHT();
        g_pRenderer->SetViewportSize(iWidth, iHeight);
        g_pRenderer->CreateDeviceObjects();
        if (g_pContext != NULL)
            g_pContext->SetDimensions(Rml::Vector2i(iWidth, iHeight));
    }
}

void
Update() {
    if (!g_bInitialised || g_pContext == NULL)
        return;

    SyncDeviceIfChanged();
    g_iUiSlices = 0;
    UI_TIMED("meter", g_DamageMeter.Update());
    UI_TIMED("status", g_StatusPanel.Update());
    UI_TIMED("buffs", g_BuffBar.Update());
    UI_TIMED("target", g_TargetFrame.Update());
    UI_TIMED("summons", g_Summons.Update());
    UI_TIMED("options", g_Options.Update());
    UI_TIMED("skillbar", g_SkillBar.Update());
    UI_TIMED("skills", g_SkillWindow.Update());
    UI_TIMED("char", g_CharacterWindow.Update());
    UI_TIMED("party", g_PartyFrames.Update());
    UI_TIMED("partyopt", g_PartyOptions.Update());
    UI_TIMED("invite", g_PartyInvite.Update());
    UI_TIMED("inventory", g_Inventory.Update());
    UI_TIMED("quests", g_QuestJournal.Update());
    UI_TIMED("minimap", g_Minimap.Update());
    UI_TIMED("talk", g_Conversation.Update());
    UI_TIMED("shop", g_Shop.Update());
    UI_TIMED("trade", g_Trade.Update());
    UI_TIMED("tradeinvite", g_TradeInvite.Update());
    UI_TIMED("storage", g_Storage.Update());
    UI_TIMED("avatarstore", g_AvatarStore.Update());
    UI_TIMED("privatestore", g_PrivateStore.Update());
    UI_TIMED("goods", g_GoodsForm.Update());
    UI_TIMED("separate", g_Separate.Update());
    UI_TIMED("upgrade", g_Upgrade.Update());
    UI_TIMED("craft", g_Craft.Update());
    UI_TIMED("menubar", g_MenuBar.Update());
    UI_TIMED("sysmenu", g_SystemMenu.Update());
    UI_TIMED("community", g_Community.Update());
    UI_TIMED("messages", g_Messages.Update());
    UI_TIMED("chatroom", g_ChatRoom.Update());
    UI_TIMED("clan", g_Clan.Update());
    UI_TIMED("clanorganize", g_ClanOrganize.Update());
    UI_TIMED("skilltree", g_SkillTree.Update());
    UI_TIMED("notify", g_NotifyButtons.Update());
    UI_TIMED("timers", g_ZoneTimers.Update());
    UI_TIMED("dailyboard", g_DailyBoard.Update());
    UI_TIMED("dailytracker", g_DailyTracker.Update());
    UI_TIMED("chat", g_Chat.Update());
    UI_TIMED("numinput", g_NumberInput.Update());
    UI_TIMED("msgbox", g_MessageBox.Update());
    /// Saved panel spots, after a resolution or UI-scale change.
    UI_TIMED("layout", RoseRmlLayout::Update());
    /// Data bindings, styles and layout of every document.
    UI_TIMED("rml-update", g_pContext->Update());
}

short
SkillBarSlotAt(int x, int y, int iDlgType) {
    return g_bInitialised ? g_SkillBar.SlotAt(x, y, iDlgType) : -1;
}

void
SetWindowOpen(int iDlgType, bool bOpen) {
    if (!g_bInitialised)
        return;
    switch (iDlgType) {
        case DLG_TYPE_SKILL:
            g_SkillWindow.SetOpen(bOpen);
            break;
        case DLG_TYPE_CHAR:
            g_CharacterWindow.SetOpen(bOpen);
            break;
        case DLG_TYPE_PARTYOPTION:
            g_PartyOptions.SetOpen(bOpen);
            break;
        case DLG_TYPE_ITEM:
            g_Inventory.SetOpen(bOpen);
            break;
        case DLG_TYPE_QUEST:
            g_QuestJournal.SetOpen(bOpen);
            break;
        case DLG_TYPE_MINIMAP:
            g_Minimap.SetOpen(bOpen);
            break;
        case DLG_TYPE_DIALOG:
            g_Conversation.SetOpen(RoseRmlConversation::MODE_NPC, bOpen);
            break;
        case DLG_TYPE_SELECTEVENT:
            g_Conversation.SetOpen(RoseRmlConversation::MODE_SELECT, bOpen);
            break;
        case DLG_TYPE_EVENTDIALOG:
            g_Conversation.SetOpen(RoseRmlConversation::MODE_EVENT, bOpen);
            break;
        case DLG_TYPE_STORE:
        case DLG_TYPE_DEAL:
            g_Shop.SetOpen(bOpen);
            break;
        case DLG_TYPE_N_INPUT:
            g_NumberInput.SetOpen(bOpen);
            break;
        case DLG_TYPE_EXCHANGE:
            g_Trade.SetOpen(bOpen);
            break;
        case DLG_TYPE_BANK:
            g_Storage.SetOpen(bOpen);
            break;
        case DLG_TYPE_AVATARSTORE:
            g_AvatarStore.SetOpen(bOpen);
            break;
        case DLG_TYPE_PRIVATESTORE:
            g_PrivateStore.SetOpen(bOpen);
            break;
        case DLG_TYPE_GOODS:
            g_GoodsForm.SetOpen(bOpen);
            break;
        case DLG_TYPE_SEPARATE:
            g_Separate.SetOpen(bOpen);
            break;
        case DLG_TYPE_UPGRADE:
            g_Upgrade.SetOpen(bOpen);
            break;
        case DLG_TYPE_MAKE:
            g_Craft.SetOpen(bOpen);
            break;
        case DLG_TYPE_MENU:
            /// The bar is always shown: opening is a no-op, and the classic
            /// "close the pop-up on a world click" is ignored.
            break;
        case DLG_TYPE_SYSTEM:
            g_SystemMenu.SetOpen(bOpen);
            break;
        case DLG_TYPE_COMMUNITY:
            g_Community.SetOpen(bOpen);
            break;
        case DLG_TYPE_ADDFRIEND:
            /// The add-friend box is the community window's name field.
            if (bOpen)
                g_Community.FocusAddFriend();
            break;
        case DLG_TYPE_PRIVATECHAT:
            g_Messages.SetOpen(bOpen);
            break;
        case DLG_TYPE_CHATROOM:
            g_ChatRoom.SetOpen(bOpen);
            break;
        case DLG_TYPE_CLAN:
            g_Clan.SetOpen(bOpen);
            break;
        case DLG_TYPE_CLAN_NOTICE:
            /// The notice box is the clan window's Notice tab, editing.
            if (bOpen)
                g_Clan.EditNotice();
            break;
        case DLG_TYPE_CLAN_ORGANIZE:
            g_ClanOrganize.SetOpen(bOpen);
            break;
        case DLG_TYPE_SKILLTREE:
            g_SkillTree.SetOpen(bOpen);
            break;
        case DLG_TYPE_OPTION:
            g_Options.SetOpen(bOpen);
            break;
        case DLG_TYPE_RESTART:
            if (bOpen)
                OpenRestart();
            else
                g_MessageBox.CloseType(kMsgTypeRestart);
            break;
        default:
            break;
    }
}

bool
IsWindowOpen(int iDlgType) {
    if (!g_bInitialised)
        return false;
    switch (iDlgType) {
        case DLG_TYPE_SKILL:
            return g_SkillWindow.IsOpen();
        case DLG_TYPE_CHAR:
            return g_CharacterWindow.IsOpen();
        case DLG_TYPE_PARTYOPTION:
            return g_PartyOptions.IsOpen();
        case DLG_TYPE_ITEM:
            return g_Inventory.IsOpen();
        case DLG_TYPE_QUEST:
            return g_QuestJournal.IsOpen();
        case DLG_TYPE_MINIMAP:
            return g_Minimap.IsOpen();
        case DLG_TYPE_DIALOG:
            return g_Conversation.IsOpen(RoseRmlConversation::MODE_NPC);
        case DLG_TYPE_SELECTEVENT:
            return g_Conversation.IsOpen(RoseRmlConversation::MODE_SELECT);
        case DLG_TYPE_EVENTDIALOG:
            return g_Conversation.IsOpen(RoseRmlConversation::MODE_EVENT);
        case DLG_TYPE_STORE:
        case DLG_TYPE_DEAL:
            return g_Shop.IsOpen();
        case DLG_TYPE_N_INPUT:
            return g_NumberInput.IsOpen();
        case DLG_TYPE_EXCHANGE:
            return g_Trade.IsOpen();
        case DLG_TYPE_BANK:
            return g_Storage.IsOpen();
        case DLG_TYPE_AVATARSTORE:
            return g_AvatarStore.IsOpen();
        case DLG_TYPE_PRIVATESTORE:
            return g_PrivateStore.IsOpen();
        case DLG_TYPE_GOODS:
            return g_GoodsForm.IsOpen();
        case DLG_TYPE_SEPARATE:
            return g_Separate.IsOpen();
        case DLG_TYPE_UPGRADE:
            return g_Upgrade.IsOpen();
        case DLG_TYPE_MAKE:
            return g_Craft.IsOpen();
        case DLG_TYPE_MENU:
            return true;
        case DLG_TYPE_SYSTEM:
            return g_SystemMenu.IsOpen();
        case DLG_TYPE_COMMUNITY:
            return g_Community.IsOpen();
        case DLG_TYPE_ADDFRIEND:
            return false;
        case DLG_TYPE_PRIVATECHAT:
            return g_Messages.IsOpen();
        case DLG_TYPE_CHATROOM:
            return g_ChatRoom.IsOpen();
        case DLG_TYPE_CLAN:
            return g_Clan.IsOpen();
        case DLG_TYPE_CLAN_NOTICE:
            return false;
        case DLG_TYPE_CLAN_ORGANIZE:
            return g_ClanOrganize.IsOpen();
        case DLG_TYPE_SKILLTREE:
            return g_SkillTree.IsOpen();
        case DLG_TYPE_OPTION:
            return g_Options.IsOpen();
        case DLG_TYPE_RESTART:
            return g_MessageBox.IsTypePending(kMsgTypeRestart);
        default:
            return false;
    }
}

bool
ShowPartyInvite(unsigned short wFromObjSvrIdx, const char* pszFrom, bool bMake) {
    return g_bInitialised && g_PartyInvite.Show(wFromObjSvrIdx, pszFrom, bMake);
}

bool
IsPartyInvitePending() {
    return g_bInitialised && g_PartyInvite.IsPending();
}

bool
ShowTradeInvite(unsigned short wFromObjSvrIdx, const char* pszFrom) {
    return g_bInitialised && g_TradeInvite.Show(wFromObjSvrIdx, pszFrom);
}

bool
IsTradeInvitePending() {
    return g_bInitialised && g_TradeInvite.IsPending();
}

bool
TradeOfferChangedWhileReady() {
    return g_bInitialised && g_Trade.OfferChangedWhileReady();
}

bool
ConfirmBox(const char* pszTitle,
    const char* pszText,
    const char* pszOk,
    const char* pszCancel,
    CTCommand* pOk,
    CTCommand* pCancel) {
    return g_bInitialised && g_MessageBox.Confirm(pszTitle, pszText, pszOk, pszCancel, pOk, pCancel);
}

bool
NoticeBox(const char* pszTitle, const char* pszText) {
    return g_bInitialised && g_MessageBox.Notice(pszTitle, pszText);
}

bool
AlertBox(const char* pszTitle,
    const char* pszText,
    const char* pszOk,
    CTCommand* pOk,
    int iType,
    bool bUrgent) {
    if (!g_bInitialised)
        return false;
    RoseRmlMessageBox::Request req;
    req.title = pszTitle ? pszTitle : "";
    req.text = pszText ? pszText : "";
    req.ok = (pszOk && pszOk[0]) ? pszOk : "OK";
    req.pOk = pOk;
    req.iType = iType;
    req.bUrgent = bUrgent;
    return g_MessageBox.Show(req);
}

bool
RequestBox(const char* pszTitle,
    const char* pszText,
    const char* pszOk,
    const char* pszCancel,
    CTCommand* pOk,
    CTCommand* pCancel,
    int iType,
    unsigned long dwTimeoutMs,
    const char* pszTimeoutChat,
    std::function<bool()> valid) {
    if (!g_bInitialised)
        return false;
    RoseRmlMessageBox::Request req;
    req.title = pszTitle ? pszTitle : "";
    req.text = pszText ? pszText : "";
    req.ok = (pszOk && pszOk[0]) ? pszOk : "Accept";
    req.cancel = (pszCancel && pszCancel[0]) ? pszCancel : "Decline";
    req.pOk = pOk;
    req.pCancel = pCancel;
    req.iType = iType;
    req.dwTimeoutMs = dwTimeoutMs;
    req.bTimeoutOk = false;
    req.timeoutChat = pszTimeoutChat ? pszTimeoutChat : "";
    req.valid = valid;
    return g_MessageBox.Show(req);
}

bool
MarkupNoticeBox(const char* pszTitle, const char* pszGameMarkup) {
    if (!g_bInitialised)
        return false;
    RoseRmlMessageBox::Request req;
    req.title = pszTitle ? pszTitle : "";
    req.text = RoseRmlConversation::MarkupToRml(pszGameMarkup);
    req.bRml = true;
    return g_MessageBox.Show(req);
}

bool
ItemsBox(const char* pszTitle, const char* pszGameText, const std::vector<tagITEM>& items) {
    if (!g_bInitialised)
        return false;

    /// The text, then one row per item: its icon at the native 40x40, the
    /// name, how many ( stacks ).
    Rml::String rml = RoseRmlText::Escape(RoseRmlText::FromGame(pszGameText));
    rml += "<div class=\"gains\">";
    for (size_t i = 0; i < items.size(); ++i) {
        tagITEM Item = items[i];
        if (Item.IsEmpty())
            continue;
        Rml::String strSrc, strRect;
        const bool bIcon = RoseRmlIcons::Resolve(
            IMAGE_RES_ITEM, ITEM_ICON_NO(Item.GetTYPE(), Item.GetItemNO()), strSrc, strRect);
        rml += "<div class=\"gain\"><div class=\"gcell ui-icon\">";
        if (bIcon)
            rml += "<img src=\"" + strSrc + "\" rect=\"" + strRect + "\"/>";
        rml += "</div><span class=\"gname\">" + RoseRmlText::Escape(RoseRmlText::FromGame(Item.GetName()))
            + "</span>";
        if (Item.IsEnableDupCNT()) {
            char szCount[32];
            _snprintf(szCount, sizeof(szCount), "x %u", Item.GetQuantity());
            szCount[sizeof(szCount) - 1] = '\0';
            rml += "<span class=\"gcount\">" + Rml::String(szCount) + "</span>";
        }
        rml += "</div>";
    }
    rml += "</div>";

    RoseRmlMessageBox::Request req;
    req.title = pszTitle ? pszTitle : "";
    req.text = rml;
    req.bRml = true;
    req.ok = "OK";
    return g_MessageBox.Show(req);
}

bool
IsMessageTypePending(int iType) {
    return g_bInitialised && g_MessageBox.IsTypePending(iType);
}

void
CloseMessageType(int iType) {
    if (g_bInitialised)
        g_MessageBox.CloseType(iType);
}

void
SetMessageText(int iType, const char* pszText) {
    if (g_bInitialised)
        g_MessageBox.SetTypeText(iType, pszText);
}

bool
InventoryBagAt(int x, int y) {
    return g_bInitialised && g_Inventory.BagAt(x, y);
}

bool
InventoryBagSlotAt(int x, int y, int& iPage, int& iSlot) {
    return g_bInitialised && g_Inventory.BagSlotAt(x, y, iPage, iSlot);
}

bool
InventoryEquipAt(int x, int y) {
    return g_bInitialised && g_Inventory.EquipAt(x, y);
}

int
InventoryEquipSlotAt(int x, int y) {
    return g_bInitialised ? g_Inventory.EquipSlotAt(x, y) : -1;
}

bool
InventoryCostumeOpen() {
    return g_bInitialised && g_Inventory.CostumeOpen();
}

void
MinimapToggleCollapsed() {
    if (g_bInitialised)
        g_Minimap.ToggleCollapsed();
}

void
MinimapCycleSize() {
    if (g_bInitialised)
        g_Minimap.CycleSize();
}

void
ConversationBegin(int iMode, const char* pszText, int iOwnerClientIdx) {
    if (g_bInitialised)
        g_Conversation.Begin(iMode, pszText, iOwnerClientIdx);
}

void
ConversationAddAnswer(const char* pszText, int iEventID, void (*fpHandler)(int iEventID)) {
    if (g_bInitialised)
        g_Conversation.AddAnswer(pszText, iEventID, fpHandler);
}

void
SetSkillBarVertical(bool bVertical) {
    if (g_bInitialised)
        g_SkillBar.SetVertical(bVertical);
}

bool
IsSkillBarVertical() {
    return g_bInitialised && g_SkillBar.IsVertical();
}

void
ToggleInterfaceOptions() {
    if (g_bInitialised)
        g_Options.ToggleInterfaceTab();
}

bool
IsInitialised() {
    return g_bInitialised;
}

int
ReloadStyleSheets() {
    if (!g_bInitialised || g_pContext == NULL)
        return 0;

    int iCount = 0;
    for (int i = 0; i < g_pContext->GetNumDocuments(); ++i) {
        Rml::ElementDocument* pDoc = g_pContext->GetDocument(i);
        if (pDoc == NULL)
            continue;

        /// The debugger's documents are built in memory and have no file to
        /// re-read; only the ones loaded from an .rml on disk are reloadable.
        const Rml::String& strUrl = pDoc->GetSourceURL();
        if (strUrl.size() < 4 || strUrl.compare(strUrl.size() - 4, 4, ".rml") != 0)
            continue;

        /// Clears the stylesheet cache and re-parses every <link>ed sheet, so
        /// an edit to the shared theme reaches every panel at once.
        pDoc->ReloadStyleSheet();
        ++iCount;
    }

    LOG_INFO("[rmlui] reloaded stylesheets of {} document(s)", iCount);
    return iCount;
}

void
ToggleDamageMeter() {
    if (g_bInitialised)
        g_DamageMeter.Toggle();
}

bool
IsDamageMeterVisible() {
    return g_bInitialised && g_DamageMeter.IsVisible();
}

void
Render() {
    if (!g_bInitialised || g_pContext == NULL || g_pRenderer == NULL)
        return;

    /// BeginFrame also decodes queued textures ( within its own budget ).
    const double fRenderStart = g_bStatsCapture ? NowMs() : 0.0;
    UI_TIMED("rml-begin", g_pRenderer->BeginFrame());
    UI_TIMED("rml-render", g_pContext->Render());
    g_pRenderer->EndFrame();
    if (g_bStatsCapture)
        RecordUiFrameSample(NowMs() - fRenderStart);
    ReportSlowUiFrame();
}

void
OnBeforeDeviceRebuild() {
    if (!g_bInitialised)
        return;

    /// Force RmlUi to drop and re-request every texture; our own records handle
    /// the compiled geometry, which RmlUi will NOT re-issue on its own.
    Rml::ReleaseTextures();
    if (g_pRenderer != NULL)
        g_pRenderer->ReleaseDeviceObjects();
}

void
OnAfterDeviceRebuild(int iWidth, int iHeight) {
    if (!g_bInitialised || g_pRenderer == NULL)
        return;

    /// The device object itself is new -- adopt it before touching anything.
    g_pRenderer->SetDevice(reinterpret_cast<IDirect3DDevice9*>(::getDevice()));
    g_pRenderer->SetViewportSize(iWidth, iHeight);
    g_pRenderer->CreateDeviceObjects();

    if (g_pContext != NULL)
        g_pContext->SetDimensions(Rml::Vector2i(iWidth, iHeight));

    /// Logged so the hooked path is visible too. Without this the common case is
    /// silent and only the fallback announces itself, which reads as "the
    /// fallback never runs" when the truth is "the hook got there first".
    LOG_INFO("[rmlui] device rebuilt via hook ({}x{})", iWidth, iHeight);
}

void
OnResize(int iWidth, int iHeight) {
    if (!g_bInitialised)
        return;

    if (g_pRenderer != NULL)
        g_pRenderer->SetViewportSize(iWidth, iHeight);
    if (g_pContext != NULL)
        g_pContext->SetDimensions(Rml::Vector2i(iWidth, iHeight));
}

/// The legacy drop-target type declared by the element under the point, or 0
/// ( a UI2 panel that accepts nothing ). A row of the skill bar declares
/// drop-target="8" ( DLG_TYPE_QUICKBAR ): a drop there is a drop on that
/// legacy dialog, whose command then asks CQuickBAR::GetMouseClickSlot.
static int
DropTargetAt(int x, int y) {
    for (Rml::Element* pEl = g_pContext->GetElementAtPoint(Rml::Vector2f((float)x, (float)y));
         pEl != NULL;
         pEl = pEl->GetParentNode()) {
        if (pEl->HasAttribute("drop-target"))
            return pEl->GetAttribute<int>("drop-target", 0);
    }
    return 0;
}

/// A left release while the LEGACY drag-and-drop system carries an icon.
/// Without this, a release over any RmlUi panel was eaten here and never
/// reached CITStateNormal, so DragEnd never ran and the icon stayed glued to
/// the cursor.
///   - over a UI2 drop target: end the legacy drag there ( its command runs );
///   - over any other UI2 panel: cancel it -- nothing happens, as if dropped
///     back where it came from ( NOT the ground, which removes / drops items );
///   - elsewhere: hand the release to the legacy chain untouched, which drops
///     on the ground or on a legacy dialog as it always did.
static bool
ReleaseLegacyDrag(int x, int y) {
    const bool bOverPanel = IsPointOverPanel(x, y);

    /// RmlUi still needs the release to close whatever press it tracked.
    if (g_bDragging || bOverPanel)
        g_pContext->ProcessMouseButtonUp(0, 0);
    g_bDragging = false;

    if (!bOverPanel)
        return false;

    /// The legacy chain resets this on every release; it is skipped here.
    CWinCtrl::SetMouseExclusiveCtrl(NULL);

    const int iTarget = DropTargetAt(x, y);
    if (iTarget > 0)
        CDragNDropMgr::GetInstance().DragEnd(iTarget);
    else
        CDragNDropMgr::GetInstance().DragCancel();
    return true;
}

bool
ProcessWndMsg(HWND hWnd, UINT uiMsg, WPARAM wParam, LPARAM lParam) {
    if (!g_bInitialised || g_pContext == NULL)
        return false;

    const int x = (short)LOWORD(lParam);
    const int y = (short)HIWORD(lParam);

    switch (uiMsg) {
        case WM_MOUSEMOVE: {
            /// A world drag ( camera, click-to-move ) keeps every move, over a
            /// panel or not; RmlUi is not told either, so nothing it passes
            /// over lights up or shows a tooltip.
            ForgetReleasedWorldButtons();
            if (g_uWorldButtons != 0)
                return false;
            /// Screenshot mode: no hover on panels nobody can see ( a hover
            /// left from before the hide is dropped ).
            if (g_GameDATA.m_bNoUI) {
                g_pContext->ProcessMouseLeave();
                return false;
            }
            /// Otherwise RmlUi always sees the move -- an in-progress panel
            /// drag has to keep tracking once the cursor leaves the panel.
            /// Only the consume decision depends on where the cursor is.
            g_pContext->ProcessMouseMove(x, y, 0);
            return g_bDragging || IsPointOverPanel(x, y);
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            const int iButton = MouseButtonFromMsg(uiMsg);
            if (iButton < 0)
                return false;
            /// Pressed in the world, or while another button already drags
            /// there: the world's, until it comes back up.
            ForgetReleasedWorldButtons();
            const bool bOverPanel = IsPointOverPanel(x, y);
            /// The right button is the camera's wherever it is pressed: no UI2
            /// panel uses it, and the game has to see the press to anchor the
            /// drag. Before, a right-drag started over a panel did nothing
            /// while the panel ate the moves, then the camera jumped the whole
            /// distance once the cursor left it. ( A panel that ever wants a
            /// right click has to take this back. )
            if (g_uWorldButtons != 0 || !bOverPanel || iButton == 1) {
                g_uWorldButtons |= 1u << iButton;
                /// A click in the world ends typing in a UI2 field ( a camera
                /// drag started on a panel does not ).
                if (!bOverPanel) {
                    if (Rml::Element* pField = FocusedTextField())
                        pField->Blur();
                }
                return false; /// let the world have it; RmlUi gets no phantom press
            }
            if (iButton == 0)
                g_bDragging = true;
            g_pContext->ProcessMouseButtonDown(iButton, 0);
            /// Clicked into a UI2 field: the classic chat box stops listening,
            /// or both would show a caret.
            if (FocusedTextField() != NULL && CTEditBox::s_pFocusEdit != NULL)
                CTEditBox::s_pFocusEdit->SetFocus(false);
            return true;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            const int iButton = MouseButtonFromMsg(uiMsg);
            if (iButton < 0)
                return false;
            /// A legacy icon drag first: it can start in a classic window ( a
            /// world press, here ) and still end on a UI2 panel.
            if (iButton == 0 && CDragNDropMgr::GetInstance().IsDraging()) {
                g_uWorldButtons &= ~1u;
                return ReleaseLegacyDrag(x, y);
            }
            /// The release of a world press is the world's too.
            if (g_uWorldButtons & (1u << iButton)) {
                g_uWorldButtons &= ~(1u << iButton);
                return false;
            }
            /// A release that ends a panel drag must reach RmlUi even if the
            /// cursor has left the panel, or the handle keeps dragging forever.
            const bool bConsume = g_bDragging || IsPointOverPanel(x, y);
            if (iButton == 0)
                g_bDragging = false;
            if (!bConsume)
                return false;
            g_pContext->ProcessMouseButtonUp(iButton, 0);
            return true;
        }
        case WM_KEYDOWN:
        case WM_CHAR:
            /// The UI2 quantity question first ( digits, Enter, Escape, only
            /// while it is up ), then a focused text field; everything else is
            /// the game's.
            if (g_NumberInput.ProcessKey(uiMsg, wParam))
                return true;
            /// Enter with nobody typing: the chat's input takes the keyboard
            /// ( what the classic chat's edit box did, in both chat modes ).
            if (uiMsg == WM_KEYDOWN && wParam == VK_RETURN && FocusedTextField() == NULL
                && CTEditBox::s_pFocusEdit == NULL && g_Chat.FocusInput()) {
                g_TextSwallowChar = VK_RETURN;
                return true;
            }
            return ProcessTextFieldKey(uiMsg, wParam);
        case WM_KEYUP:
            return ProcessTextFieldKey(uiMsg, wParam);
        case WM_MOUSEWHEEL: {
            /// Wheel coordinates are screen-space, unlike every other mouse
            /// message here, so convert before hit-testing -- otherwise camera
            /// zoom breaks in a way that depends on where the window sits.
            POINT pt = {x, y};
            ::ScreenToClient(hWnd, &pt);
            if (!IsPointOverPanel(pt.x, pt.y))
                return false;
            const float fDelta = -(float)GET_WHEEL_DELTA_WPARAM(wParam) / (float)WHEEL_DELTA;
            g_pContext->ProcessMouseWheel(fDelta, 0);
            return true;
        }
        default:
            break;
    }

    return false;
}

void
PlaceTooltipAtCursor(CInfo& ToolTip) {
    POINT ptMouse;
    CGame::GetInstance().Get_MousePos(ptMouse);
    const int iScreenW = g_pCApp->GetWIDTH();
    const int iScreenH = g_pCApp->GetHEIGHT();
    const int iWidth = ToolTip.GetWidth();
    const int iHeight = ToolTip.GetHeight();

    /// CSlot::Update's spot: 20 px right of the cursor, top at the cursor.
    /// Near the right edge it goes to the cursor's left rather than being
    /// clamped back under it.
    POINT pt;
    pt.x = ptMouse.x + 20;
    if (pt.x + iWidth > iScreenW)
        pt.x = ptMouse.x - iWidth - 8;
    pt.y = ptMouse.y;
    if (pt.y + iHeight > iScreenH)
        pt.y = iScreenH - iHeight;
    if (pt.x < 0)
        pt.x = 0;
    if (pt.y < 0)
        pt.y = 0;

    ToolTip.SetPosition(pt);
    CToolTipMgr::GetInstance().RegistInfo(ToolTip);
}

bool
LogUiStats() {
    if (!g_bInitialised || g_pContext == NULL)
        return false;
    if (g_bStatsCapture)
        return true; /// already measuring

    g_UiSamples.clear();
    g_fLastRenderAt = 0.0;
    g_fStatsCaptureEnd = NowMs() + kStatsWindowMs;
    g_bStatsCapture = true;
    g_itMGR.AppendChatMsg("Measuring the UI for 3 seconds...", IT_MGR::CHAT_TYPE_SYSTEM);
    return true;
}

} // namespace RoseRmlUi

namespace {

void
ReportUiStats() {
    if (g_pContext == NULL)
        return;

    const size_t n = g_UiSamples.size();
    double fFrame = 0.0, fFrameMax = 0.0, fUpd = 0.0, fUpdMax = 0.0, fRen = 0.0, fRenMax = 0.0;
    double fUi = 0.0, fUiMax = 0.0;
    double fDraws = 0.0, fGrad = 0.0, fTex = 0.0, fSwitch = 0.0, fScis = 0.0;
    int iDrawsMax = 0;
    for (size_t i = 0; i < n; ++i) {
        const UiFrameSample& s = g_UiSamples[i];
        fFrame += s.fFrameMs;
        fFrameMax = max(fFrameMax, s.fFrameMs);
        fUpd += s.fUpdateMs;
        fUpdMax = max(fUpdMax, s.fUpdateMs);
        fRen += s.fRenderMs;
        fRenMax = max(fRenMax, s.fRenderMs);
        fUi += s.fUpdateMs + s.fRenderMs;
        fUiMax = max(fUiMax, s.fUpdateMs + s.fRenderMs);
        fDraws += s.draw.iDraws;
        iDrawsMax = max(iDrawsMax, s.draw.iDraws);
        fGrad += s.draw.iGradients;
        fTex += s.draw.iTextured;
        fSwitch += s.draw.iTextureSwitches;
        fScis += s.draw.iScissorChanges;
    }
    const double d = n > 0 ? (double)n : 1.0;

    /// The open UI2 windows ( and HUD pieces ): every visible document, by
    /// its <title>.
    std::string strDocs;
    int iDocs = 0;
    for (int i = 0; i < g_pContext->GetNumDocuments(); ++i) {
        Rml::ElementDocument* pDoc = g_pContext->GetDocument(i);
        if (pDoc == NULL || !pDoc->IsVisible())
            continue;
        ++iDocs;
        if (!strDocs.empty())
            strDocs += ", ";
        strDocs += pDoc->GetTitle().empty() ? std::string("?") : pDoc->GetTitle();
    }

    LOG_INFO("[rmlui] uistats over {} frames ({:.1f} s): frame {:.2f} ms avg / {:.2f} max ({:.0f} fps) | "
             "UI {:.2f} ms avg / {:.2f} max = update {:.2f} / {:.2f} + render {:.2f} / {:.2f} | "
             "draws {:.0f} avg / {} max: gradients {:.0f}, textured {:.0f}, texture switches {:.0f}, "
             "scissors {:.0f} | ui2={} | {} documents: {}",
        n, kStatsWindowMs / 1000.0, fFrame / d, fFrameMax, (fFrame > 0.0) ? 1000.0 * d / fFrame : 0.0,
        fUi / d, fUiMax, fUpd / d, fUpdMax, fRen / d, fRenMax, fDraws / d, iDrawsMax, fGrad / d,
        fTex / d, fSwitch / d, fScis / d, RoseUi2::IsActive() ? "on" : "off", iDocs, strDocs.c_str());

    char szChat[200];
    _snprintf(szChat, sizeof(szChat), "UI: %.2f ms/frame (max %.2f), %.0f draws, frame %.2f ms. Details in client.log.",
        fUi / d, fUiMax, fDraws / d, fFrame / d);
    szChat[sizeof(szChat) - 1] = '\0';
    g_itMGR.AppendChatMsg(szChat, IT_MGR::CHAT_TYPE_SYSTEM);
}

} // namespace

namespace RoseRmlUi {

bool
MessagesOpen(DWORD dwUserTag, const char* pszName) {
    if (!g_bInitialised || !RoseUi2::IsActive())
        return false;
    g_Messages.OpenConversation(dwUserTag, pszName);
    return true;
}

bool
MessagesReceive(DWORD dwUserTag, const char* pszName, const char* pszMsg) {
    if (!g_bInitialised || !RoseUi2::IsActive())
        return false;
    g_Messages.Receive(dwUserTag, pszName, pszMsg);
    return true;
}

bool
ChatRoomMessage(WORD wUserId, const char* pszMsg) {
    if (!g_bInitialised || !RoseUi2::IsReplaced(DLG_TYPE_CHATROOM))
        return false;
    g_ChatRoom.Receive(wUserId, pszMsg);
    return true;
}

void
ChatAppend(const char* pszMsg, DWORD dwColor, int iFilter) {
    if (g_bInitialised)
        g_Chat.Append(pszMsg, dwColor, iFilter);
}

bool
ChatIsActive() {
    return g_bInitialised && g_Chat.IsActive();
}

std::string
ChatGetInput() {
    return g_bInitialised ? g_Chat.GetInput() : std::string();
}

bool
ChatAppendInput(const char* pszText) {
    return g_bInitialised && g_Chat.AppendInput(pszText);
}

bool
HasFocusedTextField() {
    return g_bInitialised && FocusedTextField() != NULL;
}

bool
IsMouseOverUi() {
    /// A press that started in the world keeps it ( a right-drag camera
    /// crossing a panel keeps its cursor ).
    if (!g_bInitialised || g_uWorldButtons != 0)
        return false;
    POINT ptMouse;
    CGame::GetInstance().Get_MousePos(ptMouse);
    return IsPointOverPanel(ptMouse.x, ptMouse.y);
}

bool
HasMessages() {
    return g_bInitialised && g_Messages.HasConversations();
}

bool
BlinkButton(int iDlgType, int iButtonId) {
    if (!g_bInitialised)
        return false;
    if (iDlgType == DLG_TYPE_MENU)
        return g_MenuBar.Blink(iButtonId);
    return false;
}

int
GetDrawCallCount() {
    return (g_pRenderer != NULL) ? g_pRenderer->GetDrawCallCount() : 0;
}

} // namespace RoseRmlUi
