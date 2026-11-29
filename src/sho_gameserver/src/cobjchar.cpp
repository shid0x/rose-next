#include "stdafx.h"

#include "LIB_gsMAIN.h"
#include "CObjCHAR.h"
#include "GS_ThreadZONE.h"
#include "GS_USER.h"
#include "ZoneLIST.h"
#include "catacombs.h"
#include "daily_board.h"

#include "network.h"
#include "nav/nav_agent.h"
#include "nav/nav_grid.h"
#include "nav/nav_path.h"
#include "nav/nav_settings.h"

#include "rose/combat/skill_presentation.h"
#include "rose/network/packets/combat_generated.h"

#include <atomic>

using namespace Rose::Network;

namespace {
std::atomic<uint32_t> g_nextCombatEventId{1};

bool
skill_result_changes_visible_stats(short nSkillIDX, BYTE btResult, bool& speedChanged) {
    bool visibleStatsChanged = false;
    speedChanged = false;

    for (short nI = 0; nI < 2; ++nI) {
        if (!(btResult & (1 << nI))) {
            continue;
        }

        const short nIngSTB = SKILL_STATE_STB(nSkillIDX, nI);
        if (!nIngSTB) {
            continue;
        }

        const short nStateType = STATE_TYPE(nIngSTB);
        const bool stateChangesSpeed = nStateType == ING_INC_MOV_SPD
            || nStateType == ING_DEC_MOV_SPD || nStateType == ING_INC_ATK_SPD
            || nStateType == ING_DEC_ATK_SPD;
        const bool stateChangesAttack = nStateType == ING_INC_APOWER
            || nStateType == ING_DEC_APOWER || nStateType == ING_INC_HIT
            || nStateType == ING_DEC_HIT;

        speedChanged = speedChanged || stateChangesSpeed;
        visibleStatsChanged = visibleStatsChanged || stateChangesSpeed || stateChangesAttack;
    }

    return visibleStatsChanged;
}

void
sync_visible_skill_stats_after_effect(CObjCHAR* character, short nSkillIDX, BYTE btResult) {
    if (!character || !character->IsUSER()) {
        return;
    }

    bool speedChanged = false;
    if (!skill_result_changes_visible_stats(nSkillIDX, btResult, speedChanged)) {
        return;
    }

    classUSER* user = static_cast<classUSER*>(character);
    user->CObjAVT::UpdateAbility();
    user->send_update_stats_all();
    if (speedChanged) {
        user->Send_gsv_SPEED_CHANGED(false);
    }
}

// Legacy Send_gsv_DAMAGE2Sector forwarded a summon's death packet directly to
// its owner when the owner was outside the sector broadcast neighborhood, so
// the owner's summon gauge always updated. The FlatBuffer combat sends only
// reach send_packet_nearby's 9 sectors around the broadcast center; a summon
// ordered far away (CTRL+click) that dies off-screen would otherwise leak a
// gauge entry on the owner's client forever.
void
mirror_lethal_packet_to_summon_owner(CObjCHAR& defender,
    CGameOBJ& broadcastCenter,
    uniDAMAGE sDamage,
    Packet& packet) {
    if (!(sDamage.m_wACTION & DMG_ACT_DEAD) || !defender.GetCallerUsrIDX()) {
        return;
    }

    CObjCHAR* pOwner = g_pObjMGR->Get_CharOBJ(defender.GetCallerUsrIDX(), true);
    if (!pOwner || pOwner->Get_CharHASH() != defender.GetCallerHASH()) {
        return;
    }

    if (broadcastCenter.IsNEIGHBOR(pOwner)) {
        return; // already covered by send_packet_nearby
    }

    classUSER* pOwnerUSER = dynamic_cast<classUSER*>(pOwner);
    if (pOwnerUSER) {
        send_packet(*pOwnerUSER, packet);
    }
}

// Damage-meter display metadata: when the attacker is a player's summon,
// resolve the owner's object index so the client can credit the owner.
// Same caller-index + hash validation as mirror_lethal_packet_to_summon_owner;
// returns 0 for non-summon attackers or a stale/despawned owner.
uint32_t
resolve_summon_owner_index(CObjCHAR& attacker) {
    if (!attacker.GetCallerUsrIDX()) {
        return 0;
    }

    CObjCHAR* pOwner = g_pObjMGR->Get_CharOBJ(attacker.GetCallerUsrIDX(), true);
    if (!pOwner || pOwner->Get_CharHASH() != attacker.GetCallerHASH()) {
        return 0;
    }

    return pOwner->Get_INDEX();
}
} // namespace

CAI_OBJ*
CObjCHAR::AI_FindFirstOBJ(tPOINTF& PosCENTER, int iDistance) {
    if (this->GetZONE())
        return this->GetZONE()->FindFirstCHAR(PosCENTER, iDistance, this);

    return NULL;
}
CAI_OBJ*
CObjCHAR::AI_FindFirstOBJ(int iDistance) {
    // A monster's own scans (aggro, help calls: the AI file's conditions and actions) see
    // nobody through a deck, a cliff or a cave floor (nav/nav_settings.h).
    if (this->GetZONE()) {
        const bool bBand = this->IsA(OBJ_MOB) && Nav::settings().mob_layer_aggro.load(std::memory_order_relaxed);
        // In a crypt's maze it also sees nobody through a wall (2026-11-10: packs pulled from
        // the next corridor read as monsters coming out of the walls).
        const bool bSight = this->IsA(OBJ_MOB) && CCatacombs::IsCrypt(this->GetZONE()->Get_ZoneNO());
        return this->GetZONE()->FindFirstCHAR(
            this, iDistance, this, bBand ? this->Nav_Z() : Nav::NO_Z, bSight ? this : nullptr);
    }

    return NULL;
}
CAI_OBJ*
CObjCHAR::AI_FindNextOBJ() {
    return this->GetZONE()->FindNextCHAR();
}

// Area effects on enemies follow the vertical rule; friendly ones (party buffs, heals) stay
// 2D (decision 6). "All PCs" is friendly from a player and hostile from a monster.
static bool
nav_hostile_area(CObjCHAR* pCaster, short nSkillIDX) {
    switch (SKILL_CLASS_FILTER(nSkillIDX)) {
        case SKILL_TARGET_FILTER_MOB:
        case SKILL_TARGET_FILTER_ENEMY_ALL:
        case SKILL_TARGET_FILTER_ENEMY_PC:
        case SKILL_TARGET_FILTER_ALL_CHAR:
        case SKILL_TARGET_FILTER_ENEMY_MOB:
            return true;
        case SKILL_TARGET_FILTER_ALL_PC:
            return !pCaster->IsUSER();
        default:
            return false;
    }
}

// Whether pTarget is within the vertical rule of an area centred at (pos, fCentreZ).
static bool
nav_in_area(CObjCHAR* pTarget, const tPOINTF& pos, float fCentreZ, float fRadius) {
    const float dx = pTarget->m_PosCUR.x - pos.x, dy = pTarget->m_PosCUR.y - pos.y;
    if (Nav::InVerticalReach(fCentreZ, pTarget->Nav_Z(), sqrtf(dx * dx + dy * dy), fRadius)) {
        return true;
    }
    if (pTarget->GetZONE()) {
        pTarget->GetZONE()->m_NavMeter.CountVerticalMiss();
    }
    return false;
}

void
CObjCHAR::AI_CollectOBJs(tPOINTF& PosCENTER, int iDistance, std::vector<CObjCHAR*>& out) {
    out.clear();
    for (CObjCHAR* pFind = (CObjCHAR*)this->AI_FindFirstOBJ(PosCENTER, iDistance); pFind;
         pFind = (CObjCHAR*)this->AI_FindNextOBJ()) {
        out.push_back(pFind);
    }
}

void
CObjCHAR::AI_CollectOBJs(int iDistance, std::vector<CObjCHAR*>& out) {
    out.clear();
    if (!this->GetZONE())
        return;
    // a plain 2D scan: the callers (skill areas) apply their own vertical rule
    for (CObjCHAR* pFind = this->GetZONE()->FindFirstCHAR(this, iDistance, this); pFind;
         pFind = (CObjCHAR*)this->AI_FindNextOBJ()) {
        out.push_back(pFind);
    }
}

CAI_OBJ*
CObjCHAR::Find_LocalNPC(int iNpcNO) {
    return g_pZoneLIST->Get_LocalNPC(iNpcNO);
}

//-------------------------------------------------------------------------------------------------
int
CObjCHAR::Get_EconomyVAR(short nVarIDX) {
    return this->GetZONE()->Get_EconomyVAR(nVarIDX);
}
int
CObjCHAR::Get_WorldVAR(short nVarIDX) {
    return ::Get_WorldVAR(nVarIDX);
}

void
CObjCHAR::Set_EconomyVAR(short nVarIDX, int iValue) {
#pragma COMPILE_TIME_MSG("TODO:: CObjCHAR::Set_EconomyVAR(short nVarIDX, int iValue) ")
}
void
CObjCHAR::Set_WorldVAR(short nVarIDX, int iValue) {
    g_pZoneLIST->Set_WorldVAR(nVarIDX, iValue);
}

//-------------------------------------------------------------------------------------------------
DWORD
CObjCHAR::GetCurAbsSEC() {
    if (this->GetZONE())
        this->GetZONE()->GetCurAbsSEC();

    return classTIME::GetCurrentAbsSecond();
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Create_PET(int iCharIDX,
    float fPosX,
    float fPosY,
    int iRange,
    BYTE btSetOwner,
    bool bImmediate) {
    CObjMOB* pNewPET;
    pNewPET = this->GetZONE()->RegenCharacter(fPosX,
        fPosY,
        iRange,
        iCharIDX,
        1,
        this->Get_TeamNO() /* TEAMNO_MOB */,
        bImmediate,
        this->Nav_WalkZ()); // on its caller's floor, not on a deck above it
    if (pNewPET) {
        if (btSetOwner) {
            // 소환 주체를 오너로 설정...
            pNewPET->m_iCallerMobObjIDX = this->Get_INDEX();
        }
        if (this->m_IngSTATUS.IsSET(FLAG_ING_DEC_LIFE_TIME)) {
            // 소환된 케릭이 소환할 경우...
            pNewPET->m_IngSTATUS.UpdateIngSTATUS(pNewPET,
                IDX_ING_STB_DEC_LIFE_TIME,
                0 /* SKILL_DURATION(nSkillIDX) */,
                0 /* nAdjValue */,
                0 /* nSkillIDX */);
        }
    }

    return true;
}

//-------------------------------------------------------------------------------------------------
BYTE
CObjCHAR::Is_DAY(void) {
    return this->GetZONE()->Is_DAY();
}

//-------------------------------------------------------------------------------------------------
CObjCHAR::CObjCHAR() {
    m_IngSTATUS.Reset(true);

    m_iHP = 0;
    m_iMP = 0;
    m_fCurAniSPEED = 1.0f;
    m_uCombatDefenderSeq = 0;

    m_fScale = 1.0f;
}
CObjCHAR::~CObjCHAR() {
    //	LogString (LOG_NORMAL, "~CObjCHAR()  ObjTYPE: %d, ObjIDX: %d \n", Get_TYPE(), Get_INDEX() );
    SAFE_DELETE(m_pNav);
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Nav_Start(Nav::Agent* pAgent) {
    SAFE_DELETE(m_pNav);
    m_pNav = pAgent;
    if (!m_pNav->Begin(*this)) {
        SAFE_DELETE(m_pNav);
        return false;
    }
    return true;
}

void
CObjCHAR::Nav_Stop() {
    SAFE_DELETE(m_pNav);
}

//-------------------------------------------------------------------------------------------------
namespace {
// a teleport, not a step: start again from where the client drops the character
constexpr float NAV_JUMP_CM = 2000.f;
// a client height further than this from every floor is logged (the grid audit)
constexpr float NAV_AUDIT_CM = 100.f;
// a client height picks among real floors only, within this
constexpr float NAV_HINT_SNAP_CM = 300.f;
constexpr DWORD NAV_CHASE_CHECK_MS = 300; // how often a chaser looks at its line
constexpr DWORD NAV_STRAIGHT_MS = 2500; // a failed search runs straight this long
constexpr float NAV_REPLAN_CM = 400.f; // a goal that moved this far is planned again
constexpr float NAV_LINE_Z_CM = 150.f; // a line "reaches" a target ending this near its floor

float
nav_dist(const tPOINTF& a, float x, float y) {
    const float dx = a.x - x, dy = a.y - y;
    return sqrtf(dx * dx + dy * dy);
}

short
nav_short(float z) {
    return (short)(z < -32767.f ? -32767.f : (z > 32767.f ? 32767.f : z));
}
} // namespace

void
CObjCHAR::Nav_TrackZ() {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    if (!pGrid) {
        return;
    }
    const float dx = m_PosCUR.x - m_PosNavLAST.x, dy = m_PosCUR.y - m_PosNavLAST.y;
    if (Nav::NO_Z == m_nNavZ || dx * dx + dy * dy > NAV_JUMP_CM * NAV_JUMP_CM) {
        // where the client drops it; a monster then takes the walkable floor nearest that (a
        // player stands where the client put it)
        float z = pGrid->VisualTopZ(m_PosCUR.x, m_PosCUR.y);
        Nav::Span span;
        if (Nav::NO_Z != z && !this->IsUSER()
            && pGrid->NearestSpan(m_PosCUR.x, m_PosCUR.y, z, 1.0e6f, span, Nav::SPAN_WALK | Nav::SPAN_REACHED)) {
            z = span.z;
        }
        m_nNavZ = Nav::NO_Z == z ? Nav::NO_Z : nav_short(z);
    } else {
        m_nNavZ = nav_short(pGrid->FollowZ(m_nNavZ, m_PosNavLAST.x, m_PosNavLAST.y, m_PosCUR.x, m_PosCUR.y));
    }
    m_PosNavLAST = m_PosCUR;
}

void
CObjCHAR::Nav_HintZ(short nClientZ) {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    if (!pGrid) {
        return;
    }
    Nav::Span span;
    const bool bNear = pGrid->NearestSpan(m_PosCUR.x, m_PosCUR.y, nClientZ, NAV_AUDIT_CM, span);
    this->GetZONE()->m_NavMeter.CountZHint(!bNear);
    if (!bNear) {
        // every miss is either a bake mistake or a client that stands somewhere the grid
        // does not know: worth a line, but not a flood
        static std::atomic<DWORD> s_dwLastLog{0};
        const DWORD dwNow = ::timeGetTime();
        DWORD dwLast = s_dwLastLog.load(std::memory_order_relaxed);
        if (dwNow - dwLast > 10000 && s_dwLastLog.compare_exchange_strong(dwLast, dwNow)) {
            Nav::Span spans[16];
            const int n = pGrid->SpansAt(m_PosCUR.x, m_PosCUR.y, spans, 16);
            std::string floors;
            for (int k = 0; k < n; ++k)
                floors += fmt::format("{}{:.0f}", k ? ", " : "", spans[k].z);
            LOG_INFO("nav: client height {} off the grid: zone {} at ({:.1f}, {:.1f}) m, {}, floors [{}] cm",
                (int)nClientZ, (int)this->GetZONE()->Get_ZoneNO(), m_PosCUR.x / 100.f,
                m_PosCUR.y / 100.f, this->Get_NAME(), floors);
        }
    }
    if (pGrid->NearestSpan(m_PosCUR.x, m_PosCUR.y, nClientZ, NAV_HINT_SNAP_CM, span)) {
        m_nNavZ = nav_short(span.z);
        m_PosNavLAST = m_PosCUR;
    }
}

float
CObjCHAR::Nav_Z() {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    if (!pGrid) {
        return Nav::NO_Z;
    }
    if (this->IsUSER() || Nav::settings().send_z.load(std::memory_order_relaxed)) {
        // a player; or, in Stage B, anyone: the client draws monsters on the floor sent to it
        if (Nav::NO_Z == m_nNavZ) {
            this->Nav_TrackZ();
        }
        return m_nNavZ;
    }
    return pGrid->VisualTopZ(m_PosCUR.x, m_PosCUR.y); // Stage A: where GetHeightTop draws it
}

float
CObjCHAR::Nav_SendZ() {
    if (this->IsUSER() || !Nav::settings().send_z.load(std::memory_order_relaxed)) {
        return Nav::NO_Z;
    }
    return this->Nav_WalkZ();
}

float
CObjCHAR::Nav_FloorAt(float fX, float fY) {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    const float fRefZ = this->Nav_WalkZ();
    Nav::Span span;
    if (!pGrid || Nav::NO_Z == fRefZ || !pGrid->NearestSpan(fX, fY, fRefZ, 1.0e6f, span, Nav::SPAN_UP)) {
        return Nav::NO_Z;
    }
    return span.z;
}

void
CObjCHAR::Nav_PlaceNear(float fRefZ) {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    if (!pGrid || Nav::NO_Z == fRefZ) {
        return;
    }
    Nav::Span span;
    if (pGrid->NearestSpan(m_PosCUR.x, m_PosCUR.y, fRefZ, 1.0e6f, span, Nav::SPAN_WALK | Nav::SPAN_REACHED)
        || pGrid->NearestSpan(m_PosCUR.x, m_PosCUR.y, fRefZ, 1.0e6f, span, Nav::SPAN_UP)) {
        m_nNavZ = nav_short(span.z);
        m_PosNavLAST = m_PosCUR;
    }
}

float
CObjCHAR::Nav_WalkZ() {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    if (!pGrid) {
        return Nav::NO_Z;
    }
    if (Nav::NO_Z == m_nNavZ) {
        this->Nav_TrackZ();
    }
    return m_nNavZ;
}

bool
CObjCHAR::Nav_CanWalkTo(float fX, float fY, float* pLastX, float* pLastY) {
    Nav::Grid* pGrid = this->GetZONE() ? this->GetZONE()->NavGrid() : nullptr;
    const float z = this->Nav_WalkZ();
    if (!pGrid || Nav::NO_Z == z) {
        if (pLastX) {
            *pLastX = fX;
            *pLastY = fY;
        }
        return true;
    }
    return pGrid->LineWalk(m_PosCUR.x, m_PosCUR.y, z, fX, fY, pLastX, pLastY);
}

bool
CObjCHAR::Nav_MoveTowards(float fX, float fY, BYTE btRunMODE) {
    if (this->SetCMD_MOVE2D(fX, fY, btRunMODE)) {
        return true;
    }
    float fLX, fLY;
    if (this->Nav_CanWalkTo(fX, fY, &fLX, &fLY)) {
        return false; // refused for another reason (the MOV grid, a skill)
    }
    const float dx = fLX - m_PosCUR.x, dy = fLY - m_PosCUR.y;
    if (dx * dx + dy * dy < 100.f * 100.f) {
        return false;
    }
    return this->SetCMD_MOVE2D(fLX, fLY, btRunMODE);
}

bool
CObjCHAR::Nav_MoveOrStraight(float fX, float fY, BYTE btRunMODE, float fZ) {
    // a path already on its way there (summon follow re-issues this every 300 ms)
    if (m_pNav && !m_pNav->IsChase() && m_pNav->Owns(*this) && nav_dist(m_pNav->Goal(), fX, fY) <= NAV_REPLAN_CM) {
        return true;
    }
    if (this->SetCMD_MOVE2D(fX, fY, btRunMODE)) {
        return true;
    }
    if (!this->GetZONE() || !this->GetZONE()->NavGrid()) {
        return false; // no grid: the MOV refusal stands, as before
    }
    if (this->Nav_PathTo(fX, fY, fZ, btRunMODE)) {
        return true;
    }
    if (!CObjAI::SetCMD_MOVE2D(fX, fY, btRunMODE)) {
        return false;
    }
    this->GetZONE()->m_NavMeter.CountStraightFallback();
    return this->Send_gsv_MOVE();
}

// The last corner: stop there like any AI move (the clients stop on their own
// when they reach it), or run at the chase target.
void
CObjCHAR::Nav_Finish() {
    const int iChase = m_pNav->ChaseTarget();
    const bool bChase = m_pNav->IsChase();
    this->Nav_Stop();
    if (bChase) {
        // the end of a chase path: run straight at the target again
        CObjCHAR* pTarget = (CObjCHAR*)this->Get_TARGET();
        if (pTarget && CMD_ATTACK == this->Get_COMMAND() && iChase == this->Get_TargetIDX()) {
            this->Nav_ResumeChase(pTarget);
        }
        return;
    }
    CObjAI::SetCMD_STOP();
    if (iChase) {
        this->SetCMD_RUNnATTACK(iChase);
    }
}

bool
CObjCHAR::Nav_Pathing() {
    CZoneTHREAD* pZone = this->GetZONE();
    return !this->IsUSER() && this->Get_HP() > 0 && pZone && pZone->NavGrid()
        && Nav::PathingIn(pZone->Get_ZoneNO());
}

int
CObjCHAR::Nav_PrefClass() {
    const float s = this->Get_SCALE();
    return s < 1.2f ? 1 : (s <= 2.5f ? 2 : 3);
}

bool
CObjCHAR::Nav_LineTo(CObjCHAR* pTarget) {
    Nav::Grid* pGrid = this->GetZONE()->NavGrid();
    const float z0 = this->Nav_WalkZ(), z1 = pTarget->Nav_WalkZ();
    if (!pGrid || Nav::NO_Z == z0) {
        return true;
    }
    float fLZ;
    if (!pGrid->LineWalk(m_PosCUR.x, m_PosCUR.y, z0, pTarget->m_PosCUR.x, pTarget->m_PosCUR.y, nullptr, nullptr,
            &fLZ)) {
        return false;
    }
    // from the ravine the line reaches the spot under a player on the deck, on another floor
    return Nav::NO_Z == z1 || fabsf(fLZ - z1) <= NAV_LINE_Z_CM;
}

void
CObjCHAR::Nav_ResumeChase(CObjCHAR* pTarget) {
    m_PosGOTO = pTarget->m_PosCUR;
    this->Start_MOVE(this->total_move_speed());
    Packet p = build_char_move_attack_packet(*this);
    send_packet_nearby(*this, p);
}

bool
CObjCHAR::Nav_Chase(CObjCHAR* pTarget) {
    // A monster that cannot walk (walk and run speed 0: Argentia) does not chase: it lets go
    // of a target that left its reach and stands. Chasing, every client ran it on the spot.
    if (pTarget && this->IsA(OBJ_MOB) && this->total_move_speed() == 0) {
        if (CMD_ATTACK == this->Get_COMMAND() || CMD_SKILL2OBJ == this->Get_COMMAND()) {
            CObjAI::SetCMD_STOP();
            this->Send_gsv_STOP();
        }
        return true;
    }
    // A monster running to cast a skill goes straight at its target (below: only an attack
    // chase is put on a path). In a crypt's maze that run ends when a wall comes between
    // them: the cast is given up for a plain attack, which walks round. The Tomb Murilos,
    // which order their bite whenever they are hit, came through the walls (2026-11-10).
    if (pTarget && CMD_SKILL2OBJ == this->Get_COMMAND() && this->IsA(OBJ_MOB) && !m_bCastingSTART
        && CCatacombs::WallBetween(this, pTarget)) {
        this->SetCMD_RUNnATTACK(pTarget->Get_INDEX());
        if (CMD_SKILL2OBJ == this->Get_COMMAND()) {
            // it may not attack that target (taunted onto another): it stops, and its AI
            // picks again
            CObjAI::SetCMD_STOP();
            this->Send_gsv_STOP();
        }
        return true;
    }
    // an attack chase only: Goto_TARGET also walks players and monsters up to an NPC
    if (!pTarget || CMD_ATTACK != this->Get_COMMAND() || !this->Nav_Pathing()) {
        return false;
    }
    CZoneTHREAD* pZone = this->GetZONE();
    const DWORD dwNow = ::timeGetTime();
    const bool bOnPath = m_pNav && m_pNav->IsChase() && m_pNav->Owns(*this);

    if (bOnPath) {
        if ((int)(dwNow - m_dwNavCheckTIME) < 0) {
            return true;
        }
        m_dwNavCheckTIME = dwNow + NAV_CHASE_CHECK_MS;
        if (this->Nav_LineTo(pTarget)) {
            // nothing in the way any more: straight at it, as the clients are told
            pZone->m_NavMeter.CountPathLineClear();
            this->Nav_Stop();
            this->Nav_ResumeChase(pTarget);
            return true;
        }
        if (nav_dist(m_pNav->Goal(), pTarget->m_PosCUR.x, pTarget->m_PosCUR.y) <= NAV_REPLAN_CM) {
            return true;
        }
        pZone->m_NavMeter.CountPathReplan();
    } else {
        if ((int)(dwNow - m_dwNavStraightUNTIL) < 0) {
            return false; // a failed search: straight, as before pathing (no safe spot)
        }
        // The line is looked at every tick (a few dozen cells): the target moves between two
        // searches, and running straight at where it is now could cut across a gap. A chaser
        // on the Shady Jungle spiral ramp fell 26 m through the gap by the stump that way.
        if (this->Nav_LineTo(pTarget)) {
            return false;
        }
        if ((int)(dwNow - m_dwNavCheckTIME) < 0) {
            return true; // blocked: keep the last line (it was clear) until the next search
        }
        // staggered: chasers of one tick do not all search again on the same later tick
        m_dwNavCheckTIME = dwNow + NAV_CHASE_CHECK_MS + (this->Get_INDEX() % 3) * 33;
    }

    Nav::PathQuery q;
    q.x0 = m_PosCUR.x;
    q.y0 = m_PosCUR.y;
    q.z0 = this->Nav_WalkZ();
    q.x1 = pTarget->m_PosCUR.x;
    q.y1 = pTarget->m_PosCUR.y;
    q.z1 = pTarget->Nav_WalkZ();
    q.iPrefClass = this->Nav_PrefClass();
    std::vector<tPOINTF> points;
    // a zone with a router of its own (the Karkia crypts' maze) is asked first
    const Nav::PathResult r =
        pZone->m_pNavRouter && pZone->m_pNavRouter->Route(q.x0, q.y0, q.x1, q.y1, points)
            ? Nav::PathResult::Found
            : Nav::FindPath(*pZone->NavGrid(), q, pZone->m_NavBudget, pZone->m_NavMeter, points);
    if (Nav::PathResult::Found == r || Nav::PathResult::Partial == r) {
        const DWORD dwLead = (DWORD)Nav::settings().path_lead_ms.load(std::memory_order_relaxed);
        if (this->Nav_Start(new Nav::Agent(std::move(points), true, dwLead, pTarget->Get_INDEX(), true,
                pTarget->m_PosCUR))) {
            pZone->m_NavMeter.CountPathStarted();
            return true;
        }
    } else if (Nav::PathResult::Deferred == r) {
        // keep what we were doing (the path, or the last clear line), ask again next tick
        m_dwNavCheckTIME = dwNow;
        return true;
    } else {
        m_dwNavStraightUNTIL = dwNow + NAV_STRAIGHT_MS; // pathing alone makes no safe spot
    }
    if (bOnPath || m_pNav) {
        this->Nav_Stop();
        this->Nav_ResumeChase(pTarget);
        return true;
    }
    return false;
}

bool
CObjCHAR::IsInATTACK_RANGE(CObjCHAR* pT, int iRange) {
    if (!this->IsInRANGE(pT, iRange)) {
        return false;
    }
    const float dx = pT->m_PosCUR.x - m_PosCUR.x, dy = pT->m_PosCUR.y - m_PosCUR.y;
    return Nav::InAttackBand(this->Nav_Z(), pT->Nav_Z(), sqrtf(dx * dx + dy * dy));
}

// pTarget is within reach on the map but out of the vertical band (Phase 7, decision 4).
bool
CObjCHAR::Nav_OtherLevel(CObjCHAR* pTarget) {
    if (this->IsUSER()) {
        // refused, not walked on forever (the server walks a player's attack in, and on a deck
        // over the target it would stand over it for ever)
        const bool bSkill = CMD_SKILL2OBJ == this->Get_COMMAND();
        if (bSkill) {
            this->Send_gsv_SKILL_CANCEL(SKILL_CANCEL_NEED_TARGET);
            this->Del_ActiveSKILL();
        }
        CObjAI::SetCMD_STOP();
        this->Send_gsv_STOP();
        ((classUSER*)this)->send_server_whisper(
            bSkill ? "That target is on another level: the skill cannot reach it."
                   : "That target is on another level: you cannot reach it from here.");
        return true;
    }

    // A monster or a summon keeps going while a path takes it up or down (Nav_Chase); stuck,
    // it gives up after vertical_giveup_ms. A monster walks home (it still takes hits on the
    // way, accepted: decision 4), a summon stops (its follow loop takes it back to its owner).
    const DWORD dwNow = ::timeGetTime();
    if (m_pNav && m_pNav->IsChase() && m_pNav->Owns(*this)) {
        m_dwNavOtherSINCE = 0;
        return false;
    }
    if (!m_dwNavOtherSINCE || dwNow - m_dwNavOtherLAST > 500) {
        m_dwNavOtherSINCE = dwNow; // a new stretch (the last one was interrupted)
    }
    m_dwNavOtherLAST = dwNow;
    if (dwNow - m_dwNavOtherSINCE < (DWORD)Nav::settings().vertical_giveup_ms.load(std::memory_order_relaxed)) {
        return false;
    }
    m_dwNavOtherSINCE = 0;
    this->GetZONE()->m_NavMeter.CountVerticalGiveUp();
    if (this->Get_CALLER()) {
        CObjAI::SetCMD_STOP();
        this->Send_gsv_STOP();
    } else {
        CObjAI::SetCMD_STOP();
        this->Run_AWAY(500);
        if (CMD_STOP == this->Get_COMMAND()) {
            this->Send_gsv_STOP(); // no way home either: it stays, idle
        }
    }
    return true;
}

bool
CObjCHAR::Nav_PathTo(float fX, float fY, float fZ, BYTE btRunMODE, int iGoalSnap) {
    if (!this->Nav_Pathing()) {
        return false;
    }
    if (m_pNav && !m_pNav->IsChase() && m_pNav->Owns(*this) && nav_dist(m_pNav->Goal(), fX, fY) <= NAV_REPLAN_CM) {
        return true; // already on its way there
    }
    CZoneTHREAD* pZone = this->GetZONE();
    Nav::PathQuery q;
    q.x0 = m_PosCUR.x;
    q.y0 = m_PosCUR.y;
    q.z0 = this->Nav_WalkZ();
    q.x1 = fX;
    q.y1 = fY;
    q.z1 = fZ;
    q.iPrefClass = this->Nav_PrefClass();
    q.iGoalSnapCells = iGoalSnap;
    std::vector<tPOINTF> points;
    // a zone with a router of its own (the Karkia crypts' maze) is asked first
    const Nav::PathResult r =
        pZone->m_pNavRouter && pZone->m_pNavRouter->Route(q.x0, q.y0, q.x1, q.y1, points)
            ? Nav::PathResult::Found
            : Nav::FindPath(*pZone->NavGrid(), q, pZone->m_NavBudget, pZone->m_NavMeter, points);
    if (Nav::PathResult::Found != r && Nav::PathResult::Partial != r) {
        return false;
    }
    tPOINTF goal;
    goal.x = fX;
    goal.y = fY;
    const DWORD dwLead = (DWORD)Nav::settings().path_lead_ms.load(std::memory_order_relaxed);
    if (!this->Nav_Start(new Nav::Agent(std::move(points), btRunMODE != 0, dwLead, 0, false, goal))) {
        return false;
    }
    pZone->m_NavMeter.CountPathStarted();
    return true;
}

// CMD_MOVE while on a path: the agent owns arrival, corners are clamped in
// RealProc. A leg ordered during an uninterruptible motion starts here once the
// motion allows it, as Goto_POSITION would start it.
int
CObjCHAR::Nav_ProcMOVE() {
    if (!(Get_STATE() & CS_BIT_MOV)) {
        this->Start_MOVE(this->total_move_speed());
    }
    return 1;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_SKILL_CANCEL(BYTE btWhy) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_SKILL_CANCEL;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_SKILL_CANCEL);
    pCPacket->m_gsv_SKILL_CANCEL.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_SKILL_CANCEL.m_btWHY = btWhy;

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);
    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_CHAT(char* szMsg) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_CHAT;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_CHAT);
    pCPacket->m_gsv_CHAT.m_wObjectIDX = this->Get_INDEX();
    pCPacket->AppendString(szMsg);

    this->GetZONE()->SendPacketToSectors(this, pCPacket);
    Packet_ReleaseNUnlock(pCPacket);

    return true;
}
bool
CObjCHAR::Send_gsv_SHOUT(char* szMsg) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_SHOUT;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_SHOUT);
    pCPacket->AppendString(this->Get_NAME());
    pCPacket->AppendString(szMsg);

    this->GetZONE()->SendShout(this, pCPacket);
    Packet_ReleaseNUnlock(pCPacket);
    return true;
}

//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Send_gsv_ANNOUNCE_CHAT(char* szMsg) {
    // 현재 맵 공지
    g_pZoneLIST->Send_gsv_ANNOUNCE_CHAT(this->GetZONE()->Get_ZoneNO(), szMsg, this->Get_NAME());
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_STOP() {
    assert(this->GetZONE());

    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_STOP;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_STOP);
    pCPacket->m_gsv_STOP.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_STOP.m_PosCUR = this->m_PosCUR;
    // a player's own report (it was pooled-packet garbage); a monster's floor (Phase 6)
    pCPacket->m_gsv_STOP.m_nPosZ = this->IsUSER() ? this->m_nPosZ : (short)this->Nav_SendZ();


    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_MOUSECMD(int iTargetObject) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_MOUSECMD;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_MOUSECMD);
    pCPacket->m_gsv_MOUSECMD.m_wSourObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_MOUSECMD.m_wDestObjIDX = iTargetObject;
    pCPacket->m_gsv_MOUSECMD.m_PosTO = this->m_PosGOTO;
    pCPacket->m_gsv_MOUSECMD.m_wSrvDIST = (WORD)::distance(m_PosCUR, m_PosGOTO);
    pCPacket->m_gsv_MOUSECMD.m_nPosZ = this->m_nPosZ;

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

bool
CObjCHAR::Send_gsv_MOVE() {
    Packet pak = build_char_move_packet(*this);
    return send_packet_nearby(*this, pak);
}

// A client learns a monster's move speed only from a move packet, but the server
// often starts or restarts a move silently: a chase begins a tick after its packet
// went out, a monster re-closes on a target that stepped out of range, a slow lands
// or wears off. An Ikaness Worker slowed by skill 988 the moment it began chasing
// had its packet sent at 500 and ran at 260 on the server: for 14 s every client
// ran it at 500, 34 m ahead, and the move home that ended the chase jumped it 30 m
// back (2026-10-15). So every tick, a moving monster whose speed differs from the
// last one sent gets the speed applied and its move sent again. Only a chase and a
// plain move are re-sent; a move packet for any other command (running away) would
// send the client after the target instead. Players are left out: their own client
// walks them and gets GSV_SPEED_CHANGED.
void
CObjCHAR::Resync_MoveSPEED() {
    if (this->IsUSER() || !(this->Get_STATE() & CS_BIT_MOV)) {
        return;
    }

    const uint16_t nSpeed = this->total_move_speed();
    if (nSpeed == m_nBroadcastMoveSpeed) {
        return;
    }

    const WORD wCommand = this->Get_COMMAND();
    const bool bSend = CMD_ATTACK == wCommand || CMD_MOVE == wCommand || (m_pNav && m_pNav->Owns(*this));
    LogString(LOG_DEBUG_,
        "CombatTrace server move speed resync: obj %d %s speed sent %d -> %d moving at %.0f command %d\n",
        this->Get_INDEX(),
        bSend ? "sent" : "not sent (command)",
        (int)m_nBroadcastMoveSpeed,
        (int)nSpeed,
        m_fCurMoveSpeed,
        (int)wCommand);

    if (!bSend) {
        m_nBroadcastMoveSpeed = nSpeed;
        return;
    }

    this->Start_MOVE(nSpeed);

    // On a path the clients walk the leg they were last told, which can be the
    // next corner already: send that one again, not m_PosGOTO.
    if (m_pNav && m_pNav->Owns(*this)) {
        m_pNav->Resend(*this);
        return;
    }

    if (CMD_ATTACK == wCommand) {
        Packet p = build_char_move_attack_packet(*this);
        send_packet_nearby(*this, p);
    } else {
        this->Send_gsv_MOVE();
    }
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_ATTACK(int iTargetObject) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_ATTACK;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_ATTACK);
    pCPacket->m_gsv_ATTACK.m_wAtkObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_ATTACK.m_wDefObjIDX = iTargetObject;
    pCPacket->m_gsv_ATTACK.m_wSrvDIST = (WORD)::distance(m_PosCUR, m_PosGOTO);
    pCPacket->m_gsv_ATTACK.m_PosTO = this->m_PosGOTO; // 2003. 12. 26 추가...

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_TOGGLE(BYTE btTYPE, bool bUpdateSpeed) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_TOGGLE;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_TOGGLE);

    pCPacket->m_gsv_TOGGLE.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_TOGGLE.m_btTYPE = btTYPE;

    if (bUpdateSpeed) {
        pCPacket->m_HEADER.m_nSize += sizeof(short);
        pCPacket->m_gsv_TOGGLE.m_nRunSPEED[0] = this->total_move_speed();
    }

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_SELF_SKILL(short nSkillIDX, short nNpcSkillMotion) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_SELF_SKILL;
    pCPacket->m_gsv_SELF_SKILL.m_wSourObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_SELF_SKILL.m_nSkillIDX = nSkillIDX;

    if (nNpcSkillMotion >= 0) {
        pCPacket->m_HEADER.m_nSize = sizeof(char) + sizeof(gsv_SELF_SKILL);
        pCPacket->m_gsv_SELF_SKILL.cNpcSkillMOTION[0] = (char)nNpcSkillMotion;
    } else {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_SELF_SKILL);
    }

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_TARGET_SKILL(short nSkillIDX, short nNpcSkillMotion) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_TARGET_SKILL;
    pCPacket->m_gsv_TARGET_SKILL.m_wSourObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_TARGET_SKILL.m_wDestObjIDX = this->Get_TargetIDX();
    pCPacket->m_gsv_TARGET_SKILL.m_nSkillIDX = nSkillIDX;
    pCPacket->m_gsv_TARGET_SKILL.m_wSrvDIST = (WORD)::distance(m_PosCUR, m_PosGOTO);
    pCPacket->m_gsv_TARGET_SKILL.m_PosTO = this->m_PosGOTO;

    if (nNpcSkillMotion >= 0) {
        pCPacket->m_HEADER.m_nSize = sizeof(char) + sizeof(gsv_TARGET_SKILL);
        pCPacket->m_gsv_TARGET_SKILL.cNpcSkillMOTION[0] = (char)nNpcSkillMotion;
    } else {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_TARGET_SKILL);
    }

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_POSITION_SKILL(short nSkillIDX) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_POSITION_SKILL;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_POSITION_SKILL);
    pCPacket->m_gsv_POSITION_SKILL.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_POSITION_SKILL.m_nSkillIDX = nSkillIDX;
    pCPacket->m_gsv_POSITION_SKILL.m_PosTARGET = this->m_PosGOTO;
    ;

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_CLEAR_STATUS(DWORD dwClearedFLAG) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    BYTE btIDX = 0;
    if (dwClearedFLAG & FLAG_ING_HP)
        pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[btIDX++] = this->Get_HP();

    if (dwClearedFLAG & FLAG_ING_MP)
        pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[btIDX++] = this->Get_MP();

    /*
        if ( dwClearedFLAG & FLAG_ING_INC_MOV_SPEED )
            pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[ btIDX++ ] = this->m_IngSTATUS.Inc_RUN_SPEED
       ();

        if ( dwClearedFLAG & FLAG_ING_DEC_MOV_SPEED )
            pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[ btIDX++ ] = this->m_IngSTATUS.Dec_RUN_SPEED
       ();

        if ( dwClearedFLAG & FLAG_ING_INC_ATK_SPEED )
            pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[ btIDX++ ] = this->m_IngSTATUS.Inc_ATK_SPEED
       ();

        if ( dwClearedFLAG & FLAG_ING_DEC_ATK_SPEED )
            pCPacket->m_gsv_CLEAR_STATUS.m_nAdjVALUE[ btIDX++ ] = this->m_IngSTATUS.Dec_ATK_SPEED
       ();
    */

    pCPacket->m_HEADER.m_wType = GSV_CLEAR_STATUS;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_CLEAR_STATUS) + btIDX * sizeof(short);
    pCPacket->m_gsv_CLEAR_STATUS.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_CLEAR_STATUS.m_dwStatusFLAG = this->m_IngSTATUS.GetFLAGs();

    // Around the character, potions included. A potion's end used to go to the party
    // only, while its start (Use_pITEM's GSV_USE_ITEM) goes to the sectors: every other
    // client nearby kept its heal-over-time icon for good. Only clients in these
    // sectors hold the character at all, the owner included.
    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_SET_MOTION(WORD wValue, short nMotionNO) {
    if (wValue & BIT_MOTION_STOP_CMD) {
        if (!CObjAI::SetCMD_STOP())
            return true;
    }

    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_SET_MOTION;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_SET_MOTION);
    pCPacket->m_gsv_SET_MOTION.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_SET_MOTION.m_wValue = wValue;
    pCPacket->m_gsv_SET_MOTION.m_nMotionNO = nMotionNO;

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_DAMAGE2Sector(int iAttackObject, int wDamage, CObjITEM* pDropITEM) {
    // iAttackObject가 자신을 죽일때...
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_DAMAGE;

    pCPacket->m_gsv_DAMAGE.m_wAtkObjIDX = iAttackObject;
    pCPacket->m_gsv_DAMAGE.m_wDefObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_DAMAGE.m_Damage.m_wDamage = wDamage;

    if (NULL == pDropITEM) {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAMAGE);
    } else {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAMAGE) + sizeof(tag_DROPITEM);

        pDropITEM->SetACTIVE();

        pCPacket->m_gsv_DAMAGE.m_DropITEM[0].m_PosCUR = pDropITEM->m_PosCUR;
        pCPacket->m_gsv_DAMAGE.m_DropITEM[0].m_ITEM = pDropITEM->m_ITEM;
        pCPacket->m_gsv_DAMAGE.m_DropITEM[0].m_wServerItemIDX = pDropITEM->Get_INDEX();
        pCPacket->m_gsv_DAMAGE.m_DropITEM[0].m_wOwnerObjIDX = pDropITEM->m_iOwnerObjIDX;
        // pCPacket->m_gsv_DAMAGE.m_FieldITEM[0].m_wRemainTIME = pDropITEM->m_iRemainTIME;
    }

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    // 자신을 소환한 케릭이 있다면...
    if (this->GetCallerUsrIDX()) {
        CObjCHAR* pOwner = g_pObjMGR->Get_CharOBJ(this->GetCallerUsrIDX(), true);
        if (pOwner && pOwner->Get_CharHASH() == this->GetCallerHASH()) {
            if (!this->IsNEIGHBOR(pOwner)) // 패킷이 전송되는 영역 밖에 있나?
                pOwner->SendPacket(pCPacket);
        }
    }

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_DAMAGE2Target(CObjCHAR* pAtkOBJ, int wDamage) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_DAMAGE;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAMAGE);
    pCPacket->m_gsv_DAMAGE.m_wAtkObjIDX = pAtkOBJ->Get_INDEX();
    pCPacket->m_gsv_DAMAGE.m_wDefObjIDX = this->Get_INDEX();
    pCPacket->m_gsv_DAMAGE.m_Damage.m_wDamage = wDamage;

    // 아바타 자신이 맞은 경우에 소속된 파티에 전송, 때리넘이 아바타이면( PvsP ) 때리넘 한테도 전송.
    // 몹이 맞을 경우 자신을 타겟팅하고 있는 유저들에게 전송...
    this->SendPacketToTARGET(pAtkOBJ, pCPacket);

    Packet_ReleaseNUnlock(pCPacket);

    return true;
}

bool
CObjCHAR::Send_combat_damage_event(CObjCHAR* pAtkOBJ,
    uniDAMAGE sDamage,
    Packets::DamagePresentationKind presentationKind,
    short nSkillIDX,
    int iSourceObjIDX) {
    if (!pAtkOBJ) {
        return false;
    }

    // Meter attribution: explicit source (DoT caster) wins; otherwise credit
    // a summon attacker's owner automatically.
    if (iSourceObjIDX == 0) {
        iSourceObjIDX = (int)resolve_summon_owner_index(*pAtkOBJ);
    }

    uint32_t eventId = g_nextCombatEventId.fetch_add(1);
    uint32_t defenderSeq = ++m_uCombatDefenderSeq;
    const int hpAfter = this->Get_HP();
    const int hpBefore = hpAfter + max(0, static_cast<int>(sDamage.m_wVALUE));
    LogString(LOG_DEBUG_,
        "CombatTrace server damage event: event %u seq %u attacker %d defender %d raw %u damage %d hp_before %d hp_after %d kind %d lethal %d\n",
        eventId,
        defenderSeq,
        pAtkOBJ->Get_INDEX(),
        this->Get_INDEX(),
        sDamage.m_wDamage,
        static_cast<int>(sDamage.m_wVALUE),
        hpBefore,
        hpAfter,
        static_cast<int>(presentationKind),
        (sDamage.m_wACTION & DMG_ACT_DEAD) ? 1 : 0);
    Packet packet = build_damage_event_packet(*pAtkOBJ,
        *this,
        sDamage,
        eventId,
        defenderSeq,
        presentationKind,
        nSkillIDX,
        (uint32_t)iSourceObjIDX);
    const bool bSent = send_packet_nearby(*this, packet);
    mirror_lethal_packet_to_summon_owner(*this, *this, sDamage, packet);
    return bSent;
}

bool
CObjCHAR::Send_combat_swing(CObjCHAR* pTarget, uniDAMAGE sDamage) {
    if (!pTarget) {
        return false;
    }

    uint32_t eventId = g_nextCombatEventId.fetch_add(1);
    uint32_t defenderSeq = ++pTarget->m_uCombatDefenderSeq;
    const int hpAfter = pTarget->Get_HP();
    const int hpBefore = hpAfter + max(0, static_cast<int>(sDamage.m_wVALUE));
    LogString(LOG_DEBUG_,
        "CombatTrace server combat swing: event %u seq %u attacker %d defender %d raw %u damage %d hp_before %d hp_after %d projectile %d lethal %d defender_def %d defender_dec_dpower %d\n",
        eventId,
        defenderSeq,
        this->Get_INDEX(),
        pTarget->Get_INDEX(),
        sDamage.m_wDamage,
        static_cast<int>(sDamage.m_wVALUE),
        hpBefore,
        hpAfter,
        this->UsesProjectileAttackPresentation() ? 1 : 0,
        (sDamage.m_wACTION & DMG_ACT_DEAD) ? 1 : 0,
        pTarget->Get_DEF(),
        pTarget->m_IngSTATUS.IsSET(FLAG_ING_DEC_DPOWER) ? 1 : 0);
    Packet packet = build_combat_swing_packet(*this,
        *pTarget,
        sDamage,
        eventId,
        defenderSeq,
        resolve_summon_owner_index(*this));
    // Center the broadcast on the *defender*, like Send_combat_damage_event: the
    // clients that hold (and can present) this event are exactly the defender's
    // 9 sectors -- recv_combat_swing early-outs without the defender object, so
    // the attacker's neighborhood adds nothing. Centered on the attacker (as it
    // was until 2026-09-23), a fight straddling a sector boundary could kill a
    // monster in full view of a client one ring away that never received the
    // lethal swing -- and a damage-killed mob's removal is never broadcast
    // (CObjMOB::Make_gsv_SUB_OBJECT), so that client kept a live-looking,
    // unclickable monster forever ("monsters that are dead server-side").
    const bool bSent = send_packet_nearby(*pTarget, packet);
    // The summon defender's owner may be outside the defender's neighborhood.
    mirror_lethal_packet_to_summon_owner(*pTarget, *pTarget, sDamage, packet);
    return bSent;
}

//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Init_ADD_CHAR(classPACKET* pCPacket) {
    pCPacket->m_tag_ADD_CHAR.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_tag_ADD_CHAR.m_PosCUR = this->m_PosCUR;
    // A new viewer of a character on a path walks the leg the others were told, as a
    // target-less move (a chase on a path would otherwise run straight at its target).
    const bool bOnPath = m_pNav && m_pNav->Owns(*this);
    pCPacket->m_tag_ADD_CHAR.m_PosTO = bOnPath ? m_pNav->AnnouncedPoint() : this->m_PosGOTO;
    pCPacket->m_tag_ADD_CHAR.m_wCommand = bOnPath ? (WORD)CMD_MOVE : this->Get_COMMAND();
    pCPacket->m_tag_ADD_CHAR.m_wTargetOBJ = bOnPath ? 0 : this->Get_TargetIDX();
    pCPacket->m_tag_ADD_CHAR.m_iHP = this->Get_HP();

    pCPacket->m_tag_ADD_CHAR.m_btMoveMODE = this->Get_MoveMODE();
    pCPacket->m_tag_ADD_CHAR.m_dwStatusFALG = this->m_IngSTATUS.GetFLAGs();

#ifdef __APPLY_04_10_15_TEAMNO
    pCPacket->m_tag_ADD_CHAR.m_iTeamNO = this->Get_TeamNO();
#else
    pCPacket->m_tag_ADD_CHAR.m_cTeamNO = this->Get_TeamNO();
#endif

    pCPacket->m_tag_ADD_CHAR.pvp_state = this->pvp_state;
}

void
CObjCHAR::Add_ADJ_STATUS(classPACKET* pCPacket) {
    if (this->m_IngSTATUS.GetFLAGs()
        & (FLAG_ING_MAX_HP | FLAG_ING_INC_MOV_SPEED | FLAG_ING_DEC_MOV_SPEED
            | FLAG_ING_INC_ATK_SPEED | FLAG_ING_DEC_ATK_SPEED | FLAG_ING_DEC_LIFE_TIME)) {
        BYTE btIDX = 0;
        short* pAdjSTATUS = (short*)&pCPacket->m_pDATA[pCPacket->m_HEADER.m_nSize];

        if (this->m_IngSTATUS.IsSET(FLAG_ING_MAX_HP))
            pAdjSTATUS[btIDX++] = this->m_IngSTATUS.Inc_MAX_HP();

        if (this->m_IngSTATUS.IsSET(FLAG_ING_INC_MOV_SPEED))
            pAdjSTATUS[btIDX++] = this->m_IngSTATUS.Inc_RUN_SPEED();

        if (this->m_IngSTATUS.IsSET(FLAG_ING_DEC_MOV_SPEED))
            pAdjSTATUS[btIDX++] = this->m_IngSTATUS.Dec_RUN_SPEED();

        if (this->m_IngSTATUS.IsSET(FLAG_ING_INC_ATK_SPEED))
            pAdjSTATUS[btIDX++] = this->m_IngSTATUS.Inc_ATK_SPEED();

        if (this->m_IngSTATUS.IsSET(FLAG_ING_DEC_ATK_SPEED))
            pAdjSTATUS[btIDX++] = this->m_IngSTATUS.Dec_ATK_SPEED();

        if (this->m_IngSTATUS.IsSET(FLAG_ING_DEC_LIFE_TIME)) {
            ((WORD*)pAdjSTATUS)[btIDX++] = this->GetCallerUsrIDX();
            if (this->GetCallerUsrIDX()) {
                pAdjSTATUS[btIDX++] = this->GetSummonedSkillIDX();

                // The summon's max HP as CObjSUMMON::SetCallerOBJ scaled it. Only the
                // owner's client could rebuild it (skill level + its own level); every
                // other client kept the wild-monster NPC_HP * NPC_LEVEL and showed a
                // total ~50x too high. The tail is short-aligned, hence memcpy.
                int iOriMaxHP = this->GetOri_MaxHP();
                memcpy(&pAdjSTATUS[btIDX], &iOriMaxHP, sizeof(int));
                btIDX += sizeof(int) / sizeof(short);
            }
        }

        pCPacket->m_HEADER.m_nSize += sizeof(short) * btIDX;
    }
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Send_gsv_EFFECT_OF_SKILL(int iSpellOBJ,
    short nSkillIDX,
    BYTE btResult,
    short nSpellerINT) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_EFFECT_OF_SKILL;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_EFFECT_OF_SKILL);

    pCPacket->m_gsv_EFFECT_OF_SKILL.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_EFFECT_OF_SKILL.m_wSpellObjIDX = iSpellOBJ;
    pCPacket->m_gsv_EFFECT_OF_SKILL.m_nSkillIDX = nSkillIDX;
    pCPacket->m_gsv_EFFECT_OF_SKILL.m_btSuccessBITS = btResult;
    pCPacket->m_gsv_EFFECT_OF_SKILL.m_nINT = nSpellerINT;
    // Skill_ApplyIngSTATUS has already run, so for a direct heal this is the
    // post-heal HP. The client applies it as an HP sync at receive and reveals
    // the raise at the caster's action frame; without it a heal was invisible to
    // the client's shadow HP and folded back out on the next hit.
    pCPacket->m_gsv_EFFECT_OF_SKILL.m_iHP_AFTER = this->Get_HP();

    this->GetZONE()->SendPacketToSectors(this, pCPacket);
    Packet_ReleaseNUnlock(pCPacket);

    sync_visible_skill_stats_after_effect(this, nSkillIDX, btResult);

    return true;
}
bool
CObjCHAR::Send_gsv_DAMAGE_OF_SKILL(int iSpellOBJ,
    short nSkillIDX,
    int wDamage,
    BYTE btResult,
    short nSpellerINT,
    CObjITEM* pDropITEM) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return false;

    pCPacket->m_HEADER.m_wType = GSV_DAMAGE_OF_SKILL;

    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_wSpellObjIDX = iSpellOBJ;
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_nSkillIDX = nSkillIDX;
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_btSuccessBITS = btResult;
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_nINT = nSpellerINT;
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_wDamage = wDamage;
    pCPacket->m_gsv_DAMAGE_OF_SKILL.m_iHP_AFTER = this->Get_HP();

    LogString(LOG_DEBUG_,
        "CombatTrace server skill damage: caster %d target %d skill %d raw %d damage %d hp_after %d success_bits %d\n",
        iSpellOBJ,
        this->Get_INDEX(),
        nSkillIDX,
        wDamage,
        static_cast<int>(pCPacket->m_gsv_DAMAGE_OF_SKILL.m_Damage.m_wVALUE),
        pCPacket->m_gsv_DAMAGE_OF_SKILL.m_iHP_AFTER,
        static_cast<int>(btResult));

    if (NULL == pDropITEM) {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAMAGE_OF_SKILL);
    } else {
        pCPacket->m_HEADER.m_nSize = sizeof(gsv_DAMAGE_OF_SKILL) + sizeof(tag_DROPITEM);

        pDropITEM->SetACTIVE();

        pCPacket->m_gsv_DAMAGE_OF_SKILL.m_DropITEM[0].m_PosCUR = pDropITEM->m_PosCUR;
        pCPacket->m_gsv_DAMAGE_OF_SKILL.m_DropITEM[0].m_ITEM = pDropITEM->m_ITEM;
        pCPacket->m_gsv_DAMAGE_OF_SKILL.m_DropITEM[0].m_wServerItemIDX = pDropITEM->Get_INDEX();
        pCPacket->m_gsv_DAMAGE_OF_SKILL.m_DropITEM[0].m_wOwnerObjIDX = pDropITEM->m_iOwnerObjIDX;
    }

    this->GetZONE()->SendPacketToSectors(this, pCPacket);

    // 자신을 소환한 케릭이 있다면...
    if (this->GetCallerUsrIDX()) {
        CObjCHAR* pOwner = g_pObjMGR->Get_CharOBJ(this->GetCallerUsrIDX(), true);
        if (pOwner && pOwner->IsUSER() && pOwner->Get_CharHASH() == this->GetCallerHASH()) {
            if (!this->IsNEIGHBOR(pOwner)) // 패킷이 전송되는 영역 밖에 있나?
                pOwner->SendPacket(pCPacket);
        }
    }

    Packet_ReleaseNUnlock(pCPacket);

    sync_visible_skill_stats_after_effect(this, nSkillIDX, btResult);

    return true;
}
//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Send_gsv_RESULT_OF_SKILL(short nSkillIDX) {
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return;

    pCPacket->m_HEADER.m_wType = GSV_RESULT_OF_SKILL;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_RESULT_OF_SKILL);

    pCPacket->m_gsv_RESULT_OF_SKILL.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_RESULT_OF_SKILL.m_nSkillIDX = nSkillIDX;

    this->GetZONE()->SendPacketToSectors(this, pCPacket);
    Packet_ReleaseNUnlock(pCPacket);
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::SetCMD_STOP() {
    if (CObjAI::SetCMD_STOP())
        return this->Send_gsv_STOP();

    return false;
}
bool
CObjCHAR::SetCMD_MOVE(tPOINTF& PosCUR, tPOINTF& PosTO, int iTargetObjIDX) {
    if (CObjAI::SetCMD_MOVE(PosCUR, PosTO, iTargetObjIDX)) {
        // 위장술도 안풀려~
        return this->Send_gsv_MOUSECMD(iTargetObjIDX);
    }
    return false;
}
bool
CObjCHAR::SetCMD_MOVE2D(float fPosX, float fPosY, BYTE btRunMODE) {
    // 인공지능에서 호출되는 이동함수 !!!
    // With a walk grid, the whole straight walk must stay on walkable floors (Phase 4). Without
    // one (a zone not baked yet, or /nav set walls 0) it is not checked: the *.MOV files that
    // checked the destination cell are no longer read (2026-10-30).
    const bool bGrid = this->GetZONE()->NavGrid() && Nav::settings().ai_walls.load(std::memory_order_relaxed);
    if (bGrid && !this->Nav_CanWalkTo(fPosX, fPosY)) {
        this->GetZONE()->m_NavMeter.CountMoveReject();
        return false;
    }

    // 타운트 상태면 풀어라...
    if (this->m_IngSTATUS.IsSET(FLAG_ING_TAUNT)) {
        this->m_IngSTATUS.ExpireSTATUS(ING_TAUNT);
        // this->m_IngSTATUS.ClearSTATUS( ING_TAUNT );
    }

    if (CObjAI::SetCMD_MOVE2D(fPosX, fPosY, btRunMODE)) {
        return this->Send_gsv_MOVE();
    }
    return false;
}

bool
CObjCHAR::SetCMD_ATTACK(int iTargetObject) {
    if (CObjAI::SetCMD_ATTACK(iTargetObject)) {
        if (CMD_ATTACK == this->Get_COMMAND()) {
            // 위장술 해제...
            if (this->m_IngSTATUS.IsSET(FLAG_ING_DISGUISE)) { // 위장중이면 해제...
                this->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_DISGUISE);
            }
            this->Send_gsv_ATTACK(iTargetObject);
        } else
            this->Send_gsv_STOP();

        return true;
    }
    return false;
}

bool
CObjCHAR::UsesProjectileAttackPresentation() {
    // A riding player attacks with the mount's arms, not the hand weapon: the
    // client fires PAT_BULLET from the arms (CObjCHAR::FireBulletWithPetWeapon),
    // and speed / range / power already switch to them (CObjAVT, the same
    // MOVE_MODE test). Keying this on the hand weapon tagged a shooting castle
    // gear's shots MeleeHitFrame, so a stun mid-flight discarded the shot's digit.
    if (this->IsUSER()) {
        CObjAVT* pAVT = static_cast<CObjAVT*>(this);
        if (pAVT->GetCur_MOVE_MODE() > MOVE_MODE_RUN) {
            const int arms = pAVT->m_RideITEM[RIDE_PART_ARMS].m_nItemNo;
            return arms > 0 && PAT_BULLET(arms) > 0;
        }
    }

    const int weapon = this->Get_R_WEAPON();
    return weapon > 0 && WEAPON_BULLET_EFFECT(weapon) > 0;
}

void
CObjCHAR::SetCMD_RUNnATTACK(int target_id) {
    if (Is_TauntSTATUS(target_id)) {
        return;
    }

    if (!this->can_attack(target_id)) {
        return;
    }
    // ... and it takes only a target already in its reach (see Nav_Chase)
    if (this->IsA(OBJ_MOB) && this->total_move_speed() == 0) {
        CObjCHAR* pTarget = g_pObjMGR->Get_CharOBJ((WORD)target_id, true);
        if (!pTarget || !this->IsInRANGE(pTarget, this->Get_AttackRange(0)))
            return;
    }

    this->m_bRunMODE = true;

    if (!CObjAI::SetCMD_ATTACK(target_id)) {
        return;
    }

    if (CMD_ATTACK != this->Get_COMMAND()) {
        this->Send_gsv_STOP();
        return;
    }

    if (this->m_IngSTATUS.IsSET(FLAG_ING_DISGUISE)) {
        this->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_DISGUISE);
    }

    Packet p = build_char_move_attack_packet(*this);
    send_packet_nearby(*this, p);
}

bool
CObjCHAR::SetCMD_Skill2SELF(short nSkillIDX) {
    if (SKILL_TYPE_01 != SKILL_TYPE(nSkillIDX)) {
        if (CObjAI::SetCMD_Skill2SELF(nSkillIDX)) {
            // 위장술/투명 해제...
            if (this->m_IngSTATUS.IsSET(FLAG_ING_DISGUISE)) { // 위장중이면 해제...
                this->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_DISGUISE);
            }
            return this->Send_gsv_SELF_SKILL(nSkillIDX);
        }
    }
    return false;
}
bool
CObjCHAR::SetCMD_Skill2OBJ(int iTargetObjIDX, short nSkillIDX) {
    if (CObjAI::SetCMD_Skill2OBJ(iTargetObjIDX, nSkillIDX)) {
        // 위장술 해제...
        if (this->m_IngSTATUS.IsSET(FLAG_ING_DISGUISE)) { // 위장중이면 해제...
            this->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_DISGUISE);
        }
        return this->Send_gsv_TARGET_SKILL(nSkillIDX);
    }
    return false;
}
bool
CObjCHAR::SetCMD_Skill2POS(tPOINTF& PosGOTO, short nSkillIDX) {
    if (CObjAI::SetCMD_Skill2POS(PosGOTO, nSkillIDX)) {
        // 위장술 해제...
        if (this->m_IngSTATUS.IsSET(FLAG_ING_DISGUISE)) { // 위장중이면 해제...
            this->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_DISGUISE);
        }
        return this->Send_gsv_POSITION_SKILL(nSkillIDX);
    }
    return false;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Set_MOTION(short nActionIdx, float fMoveSpeed, float fAniSpeed, bool bAttackMotion) {
    /*
        if ( !bAttackMotion && m_bAttackSTART )
            Attack_END ();
    */
    if (fAniSpeed <= 0.f || fAniSpeed > 6.f) {
        g_LOG.CS_ODS(0xffff,
            ">>> ERROR:: Invalid motion speed: ActionIdx:%d, MoveSpeed:%f, AniApeed:%f, bAtk:%d \n",
            nActionIdx,
            fMoveSpeed,
            fAniSpeed,
            bAttackMotion);
        // assert( fAniSpeed > 0.f && fAniSpeed <= 5.f );
    }

    tagMOTION* pMotion = this->Get_MOTION(nActionIdx);
    if (!pMotion)
        return false;

    // Chg_CurMOTION returns false when the motion pointer is unchanged, which is every
    // swing after the first in a standing attack sequence (ProcCMD_ATTACK re-issues
    // Start_ATTACK at each motion end). Storing the rate only on a change meant an
    // attack-speed buff applied mid-fight reached the cadence at the next motion
    // *change*, not the next swing (only expiry had an explicit retune, in
    // Proc_IngSTATUS). Re-arm it on every swing start; the client's Set_MOTION does the
    // same for its animatable rate, so the two stay in step (2026-09-19).
    if (this->Chg_CurMOTION(pMotion) || bAttackMotion) {
        m_fCurAniSPEED = fAniSpeed;
    }
    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Dead(CObjCHAR* pKiller) {
    if (Get_HP() <= DEAD_HP)
        return false;

    // 기절 상태로 만들어 명령 불복 시킨다.
    this->m_IngSTATUS.SetFLAG(FLAG_ING_FAINTING);

    this->Set_HP(DEAD_HP);
    this->SetCMD_DIE();

    return true;
}

//-------------------------------------------------------------------------------------------------
#define SEND_DAMAGE_TO_NULL 0x00 // Miss
#define SEND_DAMAGE_TO_TARGET 0x01
#define SEND_DAMAGE_TO_SECTOR 0x02
BYTE
CObjCHAR::Apply_DAMAGE(CObjCHAR* pTarget,
    uniDAMAGE& sDamage,
    CObjITEM** ppOutITEM,
    bool bDropItem) {
    // Dealing damage ends the attacker's own revive protection (30 s after a revive in a
    // PvP zone, Recv_cli_REVIVE_REQ). This lived in Give_DAMAGE only, which normal swings
    // (Attack_START) and most skills never call, so a revived player could fight while
    // nobody could hurt them.
    if (this->m_IngSTATUS.IsSET(FLAG_ING_REVIVE)) {
        this->m_IngSTATUS.ExpireSTATUS(ING_REVIVE);
    }

    if (pTarget->m_IngSTATUS.IsSET(FLAG_ING_REVIVE)) {
        // 타겟이 죽었다가 금방 부활한 상태면... 뎀지 안들어 오게...
        return SEND_DAMAGE_TO_NULL;
    }

    int iDamage = sDamage.m_wVALUE;

    //// 위장술/투명 해제...
    // if ( this->m_IngSTATUS.IsSET( FLAG_ING_DISGUISE | FLAG_ING_TRANSPARENT) ) {	// 위장중이면
    // 해제... 	this->m_IngSTATUS.ClearStatusFLAG( FLAG_ING_DISGUISE | FLAG_ING_TRANSPARENT );
    //}

    // Normal Attack !
    if (iDamage) {
        if (this->GetCallerUsrIDX()) {
            // if ( NULL == this->Get_OWNER() )	주인이 죽었을때 소환몹이 자살시 스킵되어 생략..
            //	return SEND_DAMAGE_TO_NULL;
            if (DIV02(iDamage) > 0) // iDamge > 2
                pTarget->Save_Damage(this->GetCallerUsrIDX(),
                    DIV02(iDamage)); // 소환된 넘은 경치를 1/2로...
        } else
            pTarget->Save_Damage(this->Get_INDEX(), iDamage);

        // 무적 상태인가 ???
        if (pTarget->m_IngSTATUS.IsSubSET(FLAG_CHEAT_INVINCIBLE)) {
            if (pTarget->Get_HP() <= iDamage) {
                pTarget->Set_HP(iDamage + 100);
            }
        }

        this->Stamp_AttackTIME();

        if (pTarget->Sub_HP(iDamage) <= 0) {
            // 공격자가 사람또는 사람이 소환한 몹 !!!  경험치 & 레벨업
            if (this->IsUSER() || this->GetCallerUsrIDX()) {
                if (pTarget->IsUSER() || pTarget->GetCallerUsrIDX()) { // USER 또는 소환된몹
                    // TODO:: PK !!!!
                } else if (pTarget->IsNPC()) { // MOB or NPC
                    classUSER* pMobOWNER = pTarget->Give_EXP();

                    pTarget->Do_DeadAI(pMobOWNER, iDamage); // pMobOWNER == NULL일때도 수행되도록...

                    if (pMobOWNER) {
                        // daily quest boards: kill counts (the owner and the party near
                        // them) and a clan field's clan points
                        CDailyBoard::Instance().OnMonsterKilled(pMobOWNER, pTarget, this->GetZONE());

                        if (NPC_DEAD_EVENT(pTarget->Get_CharNO())) {
                            // Target죽을때 이벤트 있으면 클라이언트에 체크해 봐라 전송...
                            pMobOWNER->Send_gsv_CHECK_NPC_EVENT(pTarget->Get_CharNO());
                        }

                        if (bDropItem) {
                            // A dropped item lands within 1 m of the dead monster, on its
                            // floor, owned by the killer (and its party for a summon kill).
                            auto spawn_field_item = [&](tagITEM& sDROP) -> CObjITEM* {
                                CObjITEM* pItem = new CObjITEM;
                                if (!pItem)
                                    return nullptr;
                                tPOINTF PosSET;
                                PosSET.x = pTarget->m_PosCUR.x + RANDOM(201) - 100;
                                PosSET.y = pTarget->m_PosCUR.y + RANDOM(201) - 100;

                                // this는 사용자나 사용자가 소환한 소환수다.
                                CObjCHAR* pSummonOWNER = (CObjCHAR*)this->Get_CALLER();
                                CParty* pCParty =
                                    (pSummonOWNER) ? pSummonOWNER->GetPARTY() : NULL;

                                pItem->InitItemOBJ(NULL,
                                    PosSET,
                                    pTarget->m_PosSECTOR,
                                    sDROP,
                                    pMobOWNER,
                                    false,
                                    pCParty); // 죽을때 떨굼
                                // on the dead monster's floor (Phase 6)
                                pItem->m_fFloorZ = pTarget->Nav_FloorAt(PosSET.x, PosSET.y);

                                /// Must precede Add_DIRECT. The item is
                                /// created inactive (m_iRemainTIME = 0)
                                /// because the legacy gsv_DAMAGE packets
                                /// carried the drop inline and called
                                /// SetACTIVE() while building it. This path
                                /// sends a FlatBuffer DamageEvent instead,
                                /// which carries no drop -- so nothing woke
                                /// the item up, Make_gsv_ADD_OBJECT
                                /// early-returned on m_iRemainTIME <= 0, and
                                /// AddObjectToSector skipped its whole
                                /// broadcast block. The item sat in the zone
                                /// with a valid index, invisible to everyone.
                                ///
                                /// Announcement happens once, at insertion,
                                /// so activating after Add_DIRECT is too
                                /// late -- SetACTIVE() also applies the
                                /// longer party-ownership window, which
                                /// passing bActive=true above would skip.
                                pItem->SetACTIVE();

                                this->GetZONE()->Add_DIRECT(pItem); // 드롭 아이템
                                return pItem;
                            };

                            // The double drop (roadmap 1.3): the monster's own table, then
                            // the zone's map table, two independent rolls. server.toml
                            // [game] map_drop = 0 restores the retail single roll.
                            const bool bMapDrop = server_config().game.map_drop != 0;
                            // Pre-refined gear drops, by the killer's Charm (CCal::Get_DropITEM).
                            const int iRefineBase =
                                static_cast<int>(server_config().game.drop_refine);

                            tagITEM sITEM;
                            sITEM.init();
                            if (CCal::Get_DropITEM(pMobOWNER->Get_LEVEL() - pTarget->Get_LEVEL(),
                                    (CObjMOB*)pTarget,
                                    sITEM,
                                    this->GetZONE()->Get_ZoneNO(),
                                    pMobOWNER->GetCur_DropRATE(),
                                    pMobOWNER->Get_CHARM(),
                                    bMapDrop ? CCal::DropRoll::Monster : CCal::DropRoll::Legacy,
                                    iRefineBase))
                            {
                                // The caller may also hand this one to a skill's
                                // GSV_DAMAGE_OF_SKILL, which carries one drop inline.
                                *ppOutITEM = spawn_field_item(sITEM);
                            }

                            if (bMapDrop) {
                                tagITEM sMAP;
                                sMAP.init();
                                if (CCal::Get_DropITEM(pMobOWNER->Get_LEVEL() - pTarget->Get_LEVEL(),
                                        (CObjMOB*)pTarget,
                                        sMAP,
                                        this->GetZONE()->Get_ZoneNO(),
                                        pMobOWNER->GetCur_DropRATE(),
                                        pMobOWNER->Get_CHARM(),
                                        CCal::DropRoll::Map,
                                        iRefineBase))
                                {
                                    // Announced by the sector broadcast alone, never
                                    // through ppOutITEM: the skill packet holds one item,
                                    // and a second route to the client is what once left
                                    // duplicate ground items (root CLAUDE.md, drops).
                                    spawn_field_item(sMAP);
                                }
                            }
                        }
                    }
                }
            } else {
                this->Do_KillAI(pTarget, iDamage);
            }

            pTarget->Dead(this);

            sDamage.m_wACTION &= ~DMG_ACT_HITTED;
            sDamage.m_wACTION |= DMG_ACT_DEAD;

            return SEND_DAMAGE_TO_SECTOR;
        } else {
            // 수면 상태에서 상대방의 공격을 받으면 풀리게된다.
            if (pTarget->m_IngSTATUS.IsSET(FLAG_ING_SLEEP)) {
                pTarget->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_SLEEP);
                pTarget->Send_gsv_CLEAR_STATUS(FLAG_ING_SLEEP);
            }

            pTarget->Do_DamagedAI(this, iDamage);

            // No hit reaction. This is a deliberate removal, not an oversight --
            // do not restore it without reading the client CLAUDE.md note.
            //
            // The retail flinch replaced the target's current motion with its hit
            // motion (DMG_ACT_HITTED, gated on !CS_BIT_INT2). Three measured reasons
            // it had to go:
            //   * Its mechanical effect ran BACKWARDS. Damage is dealt at frame 0 of
            //     the attack motion (Start_ATTACK -> Attack_START), so a flinch never
            //     cancelled a hit -- it swapped the remainder of the attack motion for
            //     the (usually shorter, and never attack-speed-scaled) hit motion,
            //     after which the attack restarted and dealt damage again. 85% of
            //     monsters had hit motion < half their attack motion, so staggering a
            //     monster made it damage you *sooner* -- up to 1.85x in a party.
            //   * It was one-way. Players staggered monsters on 29-65% of hits;
            //     monsters staggered players on 0-12%, because monster ATK sits at
            //     parity with player DEF so the (ATK+20)/(DEF+5) term never cleared
            //     the gate.
            //   * It was illegible -- the trigger is a hidden crit-adjacent roll.
            // Numbers: scripts/measure-flinch-timing.py.
            //
            // CCal::Get_*DAMAGE still sets DMG_BIT_HITTED and it still rides the wire;
            // nothing consumes it now. Left in place so the wire format is unchanged
            // and the information is there if a future interrupt wants it.

            return SEND_DAMAGE_TO_TARGET;
        }
    } else {
        // 대상이 사용자 일경우 Miss시에도 방어구 감소 처리..
        if (pTarget->IsUSER()) {
            pTarget->Save_Damage(this->Get_INDEX(), iDamage);
        }

        // 수면 상태에서 상대방의 공격을 받으면 풀리게된다.
        if (pTarget->m_IngSTATUS.IsSET(FLAG_ING_SLEEP)) {
            pTarget->m_IngSTATUS.ClearStatusFLAG(FLAG_ING_SLEEP);
            pTarget->Send_gsv_CLEAR_STATUS(FLAG_ING_SLEEP);
        }

        pTarget->Do_DamagedAI(this, 0);
    }

    return SEND_DAMAGE_TO_TARGET;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::IsProjectilePresentedSkill(short nSkillIDX) {
    // Mirrors CObjCHAR::IsProjectilePresentedSkillDamage on the client.
    // Keep the two in sync; client gates effect/damage presentation on
    // bullet impact for the same set of skill types. Server uses
    // SKILL_TYPE_NN, client uses SKILL_ACTION_*; the underlying STB
    // column 5 values are identical.
    //   SKILL_TYPE_03 == SKILL_ACTION_IMMEDIATE
    //   SKILL_TYPE_05 == SKILL_ACTION_ENFORCE_BULLET
    //   SKILL_TYPE_06 == SKILL_ACTION_FIRE_BULLET
    //   SKILL_TYPE_09 == SKILL_ACTION_TARGET_BOUND_DURATION
    //   SKILL_TYPE_11 == SKILL_ACTION_TARGET_BOUND
    //   SKILL_TYPE_13 == SKILL_ACTION_TARGET_STATE_DURATION
    //   SKILL_TYPE_19 == SKILL_ACTION_SELF_AND_TARGET
    const int iSkillType = SKILL_TYPE(nSkillIDX);
    return Rose::Combat::is_projectile_presented_skill(iSkillType, SKILL_BULLET_NO(nSkillIDX));
}

//-------------------------------------------------------------------------------------------------
int
CObjCHAR::Hit_WithSKILL(CObjCHAR* pTarget, short nSkillIDX, float fScale) {
    uniDAMAGE sDamage;
    sDamage.m_wDamage = CCal::Get_SkillDAMAGE(this, pTarget, nSkillIDX, 1);
    if (fScale != 1.f && sDamage.m_wVALUE > 0) {
        const float fShare = sDamage.m_wVALUE * fScale;
        sDamage.m_wVALUE = fShare < 1.f ? 1u : (fShare > 4000000.f ? 4000000u : (unsigned int)fShare);
    }
    CObjITEM* pOutITEM = NULL;
    this->Apply_DAMAGE(pTarget, sDamage, &pOutITEM, false);
    pTarget->Send_gsv_DAMAGE_OF_SKILL(this->Get_INDEX(), nSkillIDX, sDamage.m_wDamage, 0, 0, pOutITEM);
    return (int)sDamage.m_wVALUE;
}

void
CObjCHAR::Blink_POSITION(float fX, float fY, short nDirDeg) {
    CZoneTHREAD* pZone = this->GetZONE();
    if (!pZone || this->IsUSER())
        return;
    if (m_pNav)
        this->Nav_Stop(); // a path's next leg would start from where it was
    m_PosCUR.x = fX;
    m_PosCUR.y = fY;
    m_PosGOTO = m_PosCUR;
    m_PosMoveSTART = m_PosCUR;
    // a sector step per call: a blink may cross more than one
    for (int i = 0; i < 8; i++) {
        const POINTS was = m_PosSECTOR;
        if (!pZone->UpdateSECTOR(this) || (was.x == m_PosSECTOR.x && was.y == m_PosSECTOR.y))
            break;
    }
    classPACKET* pCPacket = Packet_AllocNLock();
    if (!pCPacket)
        return;
    pCPacket->m_HEADER.m_wType = GSV_MOB_BLINK;
    pCPacket->m_HEADER.m_nSize = sizeof(gsv_MOB_BLINK);
    pCPacket->m_gsv_MOB_BLINK.m_wObjectIDX = this->Get_INDEX();
    pCPacket->m_gsv_MOB_BLINK.m_fX = fX;
    pCPacket->m_gsv_MOB_BLINK.m_fY = fY;
    pCPacket->m_gsv_MOB_BLINK.m_nPosZ = (short)this->Nav_SendZ();
    pCPacket->m_gsv_MOB_BLINK.m_nDirDeg = nDirDeg;
    pZone->SendPacketToZONE(pCPacket);
    Packet_ReleaseNUnlock(pCPacket);
}

void
CObjCHAR::Give_DAMAGE(CObjCHAR* pTarget,
    uniDAMAGE sDamage,
    bool bDropItem,
    Packets::DamagePresentationKind kind,
    short nSkillIDX) {
    CObjITEM* pOutITEM = NULL;

    switch (Apply_DAMAGE(pTarget, sDamage, &pOutITEM, bDropItem)) {
        case SEND_DAMAGE_TO_SECTOR:
            pTarget->Send_combat_damage_event(this, sDamage, kind, nSkillIDX);
            return;

        case SEND_DAMAGE_TO_TARGET:
            // 데미지 전송 :: 아바타만 해당 ...
            pTarget->Send_combat_damage_event(this, sDamage, kind, nSkillIDX);

            if (pTarget->m_IngSTATUS.IsSET(FLAG_ING_SHIELD_DAMAGE)) {
                // 방패 데미지 설정됐다 !!!
                if (!this->m_IngSTATUS.IsSET(FLAG_ING_SHIELD_DAMAGE)) {
                    // 왼손에 방패 아이템 종류 261번 장착하고 있어야 :: 스킬 시작 조건에 들어
                    // 있겠지...
                    if (pTarget->IsInRANGE(this, 4000)) { // 거리가 4미터 이내 이면...
                        short nShieldSKILL = pTarget->m_IngSTATUS.GetSkillIDX(ING_SHIELD_DAMAGE);
                        sDamage.m_wDamage = sDamage.m_wVALUE * SKILL_POWER(nShieldSKILL) / 100.f;

                        if (sDamage.m_wDamage > 0) {
                            sDamage.m_wDamage |= DMG_BIT_IMMEDIATE;
                            pTarget->Give_DAMAGE(this,
                                sDamage,
                                true,
                                Packets::DamagePresentationKind::Immediate,
                                nShieldSKILL);
                        }
                    }
                }
            }
            return;
    }
}

void
CObjCHAR::Give_STATUS_DAMAGE(short nDamage, short nSkillIDX, int iSourceObjIDX) {
    if (nDamage <= 0 || this->Get_HP() <= 0) {
        return;
    }

    const int iDamage = (this->Get_HP() > nDamage) ? nDamage : this->Get_HP() - 1;
    if (iDamage <= 0) {
        return;
    }

    this->Sub_HP(iDamage);
    LogString(LOG_DEBUG_,
        "SkillStatusTrace tick: target %d skill %d source %d damage %d hp_after %d\n",
        this->Get_INDEX(), nSkillIDX, iSourceObjIDX, iDamage, this->Get_HP());

    uniDAMAGE sDamage;
    sDamage.m_wDamage = 0;
    sDamage.m_wVALUE = iDamage;
    sDamage.m_wDamage |= DMG_BIT_IMMEDIATE | DMG_BIT_HITTED;

    this->Send_combat_damage_event(this,
        sDamage,
        Packets::DamagePresentationKind::StatusTick,
        nSkillIDX,
        iSourceObjIDX);
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Skill_IsPassFilter(CObjCHAR* pTarget, short nSkillIDX) {
    if (NULL == pTarget)
        return false;

    bool bResult = false;
    switch (SKILL_CLASS_FILTER(nSkillIDX)) {
        case SKILL_TARGET_FILTER_GROUP: ///< 그룹(파티)원
            if (this->GetPARTY()) {
                bResult = (pTarget->GetPARTY() == this->GetPARTY());
                break;
            }
            // else 아래에서 파티가 없으면 자신인지 판다...

        case SKILL_TARGET_FILTER_SELF: ///< 자기 자신
            bResult = (pTarget == this);
            break;

        case SKILL_TARGET_FILTER_GUILD: ///< 길드원
            // GetGUILD() is a stub that always returns NULL; the clan id lives on CObjAVT.
            if (this->IsUSER() && pTarget->IsUSER()) {
                DWORD dwClanID = static_cast<CObjAVT*>(this)->GetClanID();
                bResult = (dwClanID && dwClanID == static_cast<CObjAVT*>(pTarget)->GetClanID());
            }
            break;

        case SKILL_TARGET_FILTER_FRIEND_ALL: ///< 아군 (아바타, 소환몹)
            bResult = (this->Is_ALLIED(pTarget));
            break;

        case SKILL_TARGET_FILTER_MOB: ///< 모든 몬스터 (소환몹,적군몹)
            bResult = pTarget->IsA(OBJ_MOB);
            break;

        case SKILL_TARGET_FILTER_ENEMY_ALL: ///< 적 PC + 몬스터
            bResult = (!this->Is_ALLIED(pTarget));
            break;

        case SKILL_TARGET_FILTER_ENEMY_PC: ///< 적 PC( 적 상태 포함 )
            bResult = (pTarget->IsUSER() && !this->Is_ALLIED(pTarget));
            break;

        case SKILL_TARGET_FILTER_ALL_PC: ///< 모든 PC
            bResult = (pTarget->IsUSER());
            break;

        case SKILL_TARGET_FILTER_DEAD_USER: // 죽은 플레이어
            return (pTarget->Get_HP() == DEAD_HP && pTarget->IsUSER() && this->Is_ALLIED(pTarget));

        case SKILL_TARGET_FILTER_ENEMY_MOB: // 적 몬스터.
            bResult = (!this->Is_ALLIED(pTarget) && pTarget->IsA(OBJ_MOB));
            break;

        case SKILL_TARGET_FILTER_ALL_CHAR:
            bResult = true;
            break;

        default:
            return false;
    }

    if (pTarget->Get_HP() > 0)
        return bResult;
    return false;
}

//-------------------------------------------------------------------------------------------------
/*
BYTE CObjCHAR::Skill_IncAbilityValue( short nSkillIDX )
{
    BYTE btResult=0;
    for (short nI=0; nI<SKILL_INCREASE_ABILITY_CNT; nI++) {
        switch( SKILL_INCREASE_ABILITY( nSkillIDX, nI ) ) {
            case AT_HP	:
                this->Add_HP( SKILL_INCREASE_ABILITY_VALUE( nSkillIDX, nI ) );
                btResult |= ( 1<<nI );
                continue;
            case AT_MP	:
                this->Add_MP( SKILL_INCREASE_ABILITY_VALUE( nSkillIDX, nI ) );
                btResult |= ( 1<<nI );
                continue;
        }
    }

    return btResult;
}
*/

//-------------------------------------------------------------------------------------------------
// 능력치의 증/감을 일정시간 지속(셀프)
// 능력치의 증/감을 일정시간 지속(타겟)
// 상태 지속형(셀프)	중독, 벙어리, 기절, 투명, 방패데미지, 추가 데미지
// 상태 지속형(타겟)	중독, 벙어리, 기절, 투명, 방패데미지, 추가 데미지
BYTE
CObjCHAR::Skill_ApplyIngSTATUS(short nSkillIDX, CObjCHAR* pSpeller, int iAdjustINT) {
    if (this->Get_HP() <= 0)
        return 0;

    const int iSpellerINT = iAdjustINT >= 0 ? iAdjustINT : pSpeller->Get_INT();

    if (SKILL_HARM(nSkillIDX)) {
        // 적대유발...
        if (this->m_IngSTATUS.IsSET(FLAG_ING_REVIVE)) {
            // 타겟이 죽었다가 금방 부활한 상태면... 뎀지 안들어 오게...
            return 0;
        }

        this->Do_DamagedAI(pSpeller, 0);

        this->Stamp_AttackTIME();
        pSpeller->Stamp_AttackTIME();
    }

    short nI, nIngSTB, nAdjValue;

    BYTE btSuccessBITS = 0; // 성공여부
    for (nI = 0; nI < 2; nI++) {
        nIngSTB = SKILL_STATE_STB(nSkillIDX, nI);
        if (0 == nIngSTB) {
            switch (SKILL_INCREASE_ABILITY(nSkillIDX, nI)) {
                case AT_STAMINA:
                    this->Add_STAMINA(SKILL_INCREASE_ABILITY_VALUE(nSkillIDX, nI));
                    break;
                case AT_MONEY:
                    this->Add_MONEY(SKILL_INCREASE_ABILITY_VALUE(nSkillIDX, nI));
                    break;
                case AT_HP: {
                    nAdjValue = CCal::Get_SkillAdjustVALUE(this, nSkillIDX, nI, iSpellerINT);
                    this->Add_HP(nAdjValue);
                    break;
                }
                case AT_MP: {
                    // Use the same scaled formula as AT_HP so server and client
                    // agree on the per-pulse MP delta. The client's
                    // ApplyEffectOfSkill / Recv_gsv_EFFECT_OF_SKILL paths both
                    // run Get_SkillAdjustVALUE for AT_MP (target's current MP
                    // * rate / 100 + flat * (casterINT + 300) / 315). The old
                    // raw SKILL_INCREASE_ABILITY_VALUE here drifted from that
                    // every pulse (e.g. Bonfire heal: server +flat, client
                    // +flat * INT factor) and the next authoritative MP packet
                    // snapped the client back down — the visible "MP jumping
                    // down after a few pulses".
                    nAdjValue = CCal::Get_SkillAdjustVALUE(this, nSkillIDX, nI, iSpellerINT);
                    this->Add_MP(nAdjValue);
                    break;
                }
                default:
                    continue;
            }
            btSuccessBITS |= (1 << nI);
            continue;
        }

        // A monster's stun does not land on a player who has just come out of one. The
        // boss stuns (Kera / Golem Stun Blast, Stun Blast, Hellfire Stomp) have no success
        // roll and cover 12-30 m, and a monster's casts come from its hit reactions, so with
        // a group hitting the boss they came often enough to chain one stun into the next.
        // The window caps a player's stunned time whatever the group size. Players'
        // stuns (PvP) and their summons' are not affected.
        classUSER* pStunUSER = NULL;
        if (ING_FAINTING == STATE_TYPE(nIngSTB) && this->IsUSER() && !pSpeller->IsUSER()
            && !pSpeller->GetCallerUsrIDX() && server_config().game.stun_immunity_ms) {
            pStunUSER = static_cast<classUSER*>(this);
            if ((int)(pStunUSER->m_dwStunImmuneUNTIL - ::GetTickCount()) > 0) {
                LogString(LOG_DEBUG_,
                    "SkillStatusTrace stun immune: caster %d target %d skill %d, %d ms left\n",
                    pSpeller->Get_INDEX(), this->Get_INDEX(), nSkillIDX,
                    (int)(pStunUSER->m_dwStunImmuneUNTIL - ::GetTickCount()));
                continue;
            }
        }

        if (SKILL_SUCCESS_RATIO(nSkillIDX)) {
            if (STATE_PRIFITS_LOSSES(nIngSTB)) {
                if (SKILL_SUCCESS_RATIO(nSkillIDX)
                        * (pSpeller->Get_LEVEL() * 2 + pSpeller->Get_INT() + 20)
                        / (this->Get_RES() * 0.6f + 5 + this->Get_AVOID())
                    <= (1 + RANDOM(100)))
                    continue;
            } else {
                // 유리
                // 성공룔(12번칼럼) > [상대 레벨 - 자신레벨 + 랜덤수치(1~100) ]  일경우 상태적용
                // 성공
                if (SKILL_SUCCESS_RATIO(nSkillIDX)
                    < this->Get_LEVEL() - pSpeller->Get_LEVEL() + (1 + RANDOM(100)))
                    continue;
            }
        }

        nAdjValue = CCal::Get_SkillAdjustVALUE(this, nSkillIDX, nI, iSpellerINT);
        // Trace only what a player can see happen to someone: a player or a
        // player's summon on either side, or a self-cast (boss buffs). Monsters
        // buffing each other were 85% of a debug session's gameserver log.
        const bool bTraceStatus = pSpeller == this || pSpeller->IsUSER() || this->IsUSER()
            || pSpeller->GetCallerUsrIDX() || this->GetCallerUsrIDX();
        // 적용 가능 한가 ???
        if (!this->m_IngSTATUS.IsEnableApplay(nIngSTB, nAdjValue)) {
            if (bTraceStatus) {
                LogString(LOG_DEBUG_,
                    "SkillStatusTrace IsEnableApplay rejected: caster %d target %d skill %d slot %d ing_stb %d state_type %d nAdjValue %d\n",
                    pSpeller->Get_INDEX(), this->Get_INDEX(), nSkillIDX, nI,
                    nIngSTB, STATE_TYPE(nIngSTB), nAdjValue);
            }
            continue;
        }

        btSuccessBITS |= (1 << nI);

        const int defBefore = this->Get_DEF();
        if (this->m_IngSTATUS.UpdateIngSTATUS(this,
                nIngSTB,
                SKILL_DURATION(nSkillIDX),
                nAdjValue,
                nSkillIDX,
                pSpeller->Get_INDEX())) {
            // 명령을 STOP으로 바꿀꺼... 기절, 수면 걸리면 정지 명령 설정...
            this->Del_ActiveSKILL();
            CObjAI::SetCMD_STOP();
        }
        if (ING_FAINTING == STATE_TYPE(nIngSTB) && this->IsUSER()) {
            // A player's stun ends when its duration is up (Proc_IngSTATUS), not on the
            // once-a-second status tick after the count runs out, up to a second later.
            classUSER* pUSER = static_cast<classUSER*>(this);
            pUSER->m_dwStunENDS = ::GetTickCount() + SKILL_DURATION(nSkillIDX) * 1000;
            if (!pUSER->m_dwStunENDS)
                pUSER->m_dwStunENDS = 1; // 0 means none
            if (pStunUSER) {
                pStunUSER->m_dwStunImmuneUNTIL =
                    pUSER->m_dwStunENDS + server_config().game.stun_immunity_ms;
            }
        }
        if (bTraceStatus) {
            LogString(LOG_DEBUG_,
                "SkillStatusTrace applied: caster %d target %d skill %d slot %d ing_stb %d state_type %d nAdjValue %d duration %d DEF before %d after %d\n",
                pSpeller->Get_INDEX(), this->Get_INDEX(), nSkillIDX, nI,
                nIngSTB, STATE_TYPE(nIngSTB), nAdjValue, SKILL_DURATION(nSkillIDX),
                defBefore, this->Get_DEF());
        }

        // 타운트 스킬이면...공격 대상 바꿈...
        if (ING_TAUNT == STATE_TYPE(nIngSTB)) {
            this->SetCMD_RUNnATTACK(pSpeller->Get_INDEX());
        }
    }

    return btSuccessBITS;
}

//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Skill_ChangeIngSTATUS(CObjCHAR* pTarget) {
    short nResultCNT = 0;
    if (pTarget->Get_RideMODE() < MOVE_MODE_DRIVE
#ifdef __KCHS_BATTLECART__
        || IsTAIWAN() // 타이완이면.. 팻모드에서 쓸수 있다.
#endif
    ) {
        // 데미지 적용된후 상태 변경이와서 죽은후 속성적용 안되도록~~~
        BYTE btResult;
        if (0 == SKILL_SCOPE(this->Get_ActiveSKILL())) {
            if (this->Skill_IsPassFilter(pTarget, this->Get_ActiveSKILL())) {
                btResult = pTarget->Skill_ApplyIngSTATUS(this->Get_ActiveSKILL(), this);
                if (btResult) {
                    pTarget->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                        this->Get_ActiveSKILL(),
                        btResult,
                        this->Get_INT());
                    nResultCNT++;
                }
            }
        } else {
            // Everyone in range first, then the statuses (AI_CollectOBJs).
            std::vector<CObjCHAR*> found;
            pTarget->AI_CollectOBJs(SKILL_SCOPE_RADIUS(Get_ActiveSKILL()), found);
            const bool bVert = nav_hostile_area(this, Get_ActiveSKILL());
            const float fCentreZ = bVert ? pTarget->Nav_Z() : Nav::NO_Z;
            for (CObjCHAR* pFindCHAR: found) {
                if (bVert && !nav_in_area(pFindCHAR, pTarget->m_PosCUR, fCentreZ,
                                 (float)SKILL_SCOPE_RADIUS(Get_ActiveSKILL()))) {
                    continue;
                }
                if (this->Skill_IsPassFilter(pFindCHAR, Get_ActiveSKILL())) {
                    btResult = pFindCHAR->Skill_ApplyIngSTATUS(Get_ActiveSKILL(), this);
                    if (btResult) {
                        pFindCHAR->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                            Get_ActiveSKILL(),
                            btResult,
                            this->Get_INT());
                        nResultCNT++;
                    }
                }
            }
        }
    }

    this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, nResultCNT */);
}

//-------------------------------------------------------------------------------------------------
// 7, 17번 유형 스킬...
bool
CObjCHAR::Skill_DamageToAROUND(tPOINTF& PosCENTER) {
    // 범위안의 적용할 타켓을 모두 구한다...
    // 각각 타겟에 데미지 적용...
    BYTE btResult;
    uniDAMAGE sDamage;
    CObjCHAR* pFindCHAR;
    short nResultCNT = 0;

    CObjITEM* pOutITEM;

    // A frontal area (SKILL_SCOPE_FRONTAL, io_skill.h; 2026-10-18) is a length x width
    // rectangle that starts at the caster and points at PosCENTER, the spot a type-7 skill
    // was aimed at. The search is a circle around the rectangle's middle that just holds it
    // (40 x 25 m needs 23.6 m, well inside the 3x3 sectors FindNextCHAR walks), and only
    // what falls inside the rectangle is hit. A plain scope searches PosCENTER as before.
    // A cone (SKILL_SCOPE_CONE) has its point at the caster and opens toward PosCENTER:
    // what stands within its length and its half-angle of the aim is hit; the search is a
    // circle of its length around the caster. A monster aims both at the spot its target
    // stood on when the cast began (Casting_START). Aimed at the caster's own feet (a
    // type-17 skill) there is no direction, and either falls back to a circle of its length
    // around the caster.
    // A fan (SKILL_FAN, io_skill.h; 2026-11-03) is that strip several times over, turned
    // round the caster: what stands in any of them is hit, and the search is a circle
    // around the caster that holds them all.
    const short nSkillIDX = Get_ActiveSKILL();
    const bool bCone = SKILL_SCOPE_CONE(nSkillIDX);
    bool bAimed = SKILL_SCOPE_AIMED(nSkillIDX);
    const int iFanLINES = SKILL_FAN_LINES(nSkillIDX);
    const float fFanSTEP = SKILL_FAN_DEGREES(nSkillIDX) * 3.14159265f / 180.f;
    tPOINTF PosSEARCH = PosCENTER;
    int iSearchDIST = SKILL_SCOPE_RADIUS(nSkillIDX);
    float fDirX = 0, fDirY = 0, fLength = 0, fHalfWidth = 0, fCosHalfAngle = -1.f;
    if (bAimed) {
        fLength = (float)SKILL_SCOPE_RADIUS(nSkillIDX);
        fHalfWidth = SKILL_SCOPE_WIDTH(nSkillIDX) * 0.5f;
        fDirX = PosCENTER.x - m_PosCUR.x;
        fDirY = PosCENTER.y - m_PosCUR.y;
        const float fAim = sqrtf(fDirX * fDirX + fDirY * fDirY);
        if (fAim < 1.f) {
            bAimed = false;
            PosSEARCH = m_PosCUR;
        } else if (bCone) {
            fDirX /= fAim;
            fDirY /= fAim;
            PosSEARCH = m_PosCUR;
            const int iAngle = SKILL_SCOPE_ANGLE(nSkillIDX);
            if (iAngle < 360)
                fCosHalfAngle = cosf(iAngle * 0.5f * 3.14159265f / 180.f);
        } else if (iFanLINES > 1) {
            fDirX /= fAim;
            fDirY /= fAim;
            PosSEARCH = m_PosCUR;
            iSearchDIST = (int)ceilf(sqrtf(fLength * fLength + fHalfWidth * fHalfWidth));
        } else {
            fDirX /= fAim;
            fDirY /= fAim;
            PosSEARCH.x = m_PosCUR.x + fDirX * fLength * 0.5f;
            PosSEARCH.y = m_PosCUR.y + fDirY * fLength * 0.5f;
            iSearchDIST = (int)ceilf(sqrtf(fLength * fLength * 0.25f + fHalfWidth * fHalfWidth));
        }
    }

    // PosGOTO좌표를 중심으로 탐색...
    // Everyone in range first, then the damage: Apply_DAMAGE runs the victim's
    // DAMAGED/DEAD AI at once, and an AI scan there took over the zone's single
    // iterator, cutting the AoE short or moving its centre (AI_CollectOBJs).
    std::vector<CObjCHAR*> found;
    this->AI_CollectOBJs(PosSEARCH, iSearchDIST, found);
    // Height (doc/pathfinding-and-z-plan.md, 3.4): a cone or a frontal strip starts at the
    // caster; a circle centred away from the caster (a ground target) sits on the floor there
    // nearest the caster's height.
    const float fCasterZ = this->Nav_Z();
    float fCentreZ = fCasterZ;
    const tPOINTF PosVERT = bAimed ? m_PosCUR : PosSEARCH;
    if (!bAimed && Nav::NO_Z != fCasterZ && this->GetZONE()->NavGrid()) {
        const float fAX = PosSEARCH.x - m_PosCUR.x, fAY = PosSEARCH.y - m_PosCUR.y;
        Nav::Span span;
        if (fAX * fAX + fAY * fAY > 100.f * 100.f
            && this->GetZONE()->NavGrid()->NearestSpan(PosSEARCH.x, PosSEARCH.y, fCasterZ, 1.0e6f, span)) {
            fCentreZ = span.z;
        }
    }
    const float fVertRADIUS = (float)SKILL_SCOPE_RADIUS(nSkillIDX);
    // Still counted: how often a victim's AI scans in the middle of an AoE, which
    // is what used to break it (nav_stats, doc/pathfinding-and-z-plan.md).
    const DWORD dwScanGEN = this->GetZONE()->GetFindGEN();
    bool bScanClobbered = false;
    for (CObjCHAR* pFound: found) {
        pFindCHAR = pFound;
        if (pFindCHAR->Get_HP() <= 0) {
            continue; // killed since the scan (the scan only finds the living)
        }
        if (!nav_in_area(pFindCHAR, PosVERT, fCentreZ, fVertRADIUS)) {
            continue; // across a floor, a deck or a cliff
        }

        bool bInside = true;
        if (bAimed) {
            const float fX = pFindCHAR->Get_CurXPOS() - m_PosCUR.x;
            const float fY = pFindCHAR->Get_CurYPOS() - m_PosCUR.y;
            const float fAhead = fX * fDirX + fY * fDirY;
            if (bCone) {
                const float fDist = sqrtf(fX * fX + fY * fY);
                bInside = fDist <= fLength && (fDist < 1.f || fAhead >= fDist * fCosHalfAngle);
            } else if (iFanLINES > 1) {
                bInside = false;
                for (int iLine = 0; iLine < iFanLINES && !bInside; iLine++) {
                    const float fTurn = (iLine - (iFanLINES - 1) * 0.5f) * fFanSTEP;
                    const float fC = cosf(fTurn), fS = sinf(fTurn);
                    const float fLX = fDirX * fC - fDirY * fS, fLY = fDirX * fS + fDirY * fC;
                    const float fLineAhead = fX * fLX + fY * fLY;
                    bInside = fLineAhead >= 0.f && fLineAhead <= fLength
                              && fabsf(fX * fLY - fY * fLX) <= fHalfWidth;
                }
            } else {
                const float fAside = fabsf(fX * fDirY - fY * fDirX);
                bInside = fAhead >= 0.f && fAhead <= fLength && fAside <= fHalfWidth;
            }
        }
        if (bInside && this->Skill_IsPassFilter(pFindCHAR, Get_ActiveSKILL())) {
            sDamage.m_wDamage = CCal::Get_SkillDAMAGE(this, pFindCHAR, Get_ActiveSKILL(), 1);

            pOutITEM = NULL;
            this->Apply_DAMAGE(pFindCHAR, sDamage, &pOutITEM, true);

            if (this->Skill_IsPassFilter(pFindCHAR, Get_ActiveSKILL())) {
                btResult = pFindCHAR->Skill_ApplyIngSTATUS(Get_ActiveSKILL(), this);
            } else
                btResult = 0;

            // A monster's area skill that misses still says so: the 0-damage result
            // is sent and the client shows MISS when the skill goes off. Sending only
            // what landed left a clean miss with no digit at all, and the monster's
            // next swing's MISS a second later read as the area's, late (Cerberus's
            // breath, 2026-11-01). Players' and their summons' area skills still
            // send only what landed.
            const bool bMonsterMiss =
                !sDamage.m_wDamage && !btResult && !this->IsUSER() && !this->GetCallerUsrIDX();

            if (sDamage.m_wDamage || btResult || bMonsterMiss) {
                sDamage.m_wDamage |= DMG_BIT_IMMEDIATE; // 스킬 뎀쥐는 즉각 반응...
                pFindCHAR->Send_gsv_DAMAGE_OF_SKILL(this->Get_INDEX(),
                    Get_ActiveSKILL(),
                    sDamage.m_wDamage,
                    btResult,
                    this->Get_INT(),
                    pOutITEM);
                nResultCNT++;
            }
        }

        if (!bScanClobbered && this->GetZONE()->GetFindGEN() != dwScanGEN) {
            bScanClobbered = true;
            this->GetZONE()->m_NavMeter.CountScanClobber();
        }
    }

    this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, nResultCNT */);

    // 공격자 무기 수명 감소...
    if (3 != SKILL_DAMAGE_TYPE(Get_ActiveSKILL())) {
        this->Dec_WeaponLife();
    }

    return true;
}

//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Skill_START_03_04_05(CObjCHAR* pTarget) {
    assert(m_pCurMOTION->m_wTatalAttackFrame);

    // 03~06 :: 적 케릭터 공격 스킬...
    // @bug:: 스킬을 사용하기 전에 필터링을 하지만...
    // 스킬 사용중 다른 스킬 명령이 올경우 중간에 스킬이 바뀌어
    // 필터링을 적용하지 않으면 뻑난다.
    if (this->Skill_IsPassFilter(pTarget, Get_ActiveSKILL())) {
        uniDAMAGE sDamage;

        sDamage.m_wDamage = CCal::Get_SkillDAMAGE(this,
            pTarget,
            Get_ActiveSKILL(),
            m_pCurMOTION->m_wTatalAttackFrame);

        CObjITEM* pOutITEM = NULL;
        this->Apply_DAMAGE(pTarget, sDamage, &pOutITEM, true);
        pTarget->Send_gsv_DAMAGE_OF_SKILL(this->Get_INDEX(),
            Get_ActiveSKILL(),
            sDamage.m_wDamage,
            0,
            0,
            pOutITEM);
        this->Skill_ChangeIngSTATUS(pTarget);
    }

    // 공격자 무기 수명 감소...
    if (3 != SKILL_DAMAGE_TYPE(Get_ActiveSKILL())) {
        this->Dec_WeaponLife();
    }
}
//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Skill_START_10_11(CObjCHAR* pTarget) {
    short nResultCNT = 0;
    BYTE btResult;
    if (0 == SKILL_SCOPE(Get_ActiveSKILL())) {
        if (this->Skill_IsPassFilter(pTarget, Get_ActiveSKILL())) {
            // btResult = pTarget->Skill_IncAbilityValue( Get_ActiveSKILL() );
            btResult = pTarget->Skill_ApplyIngSTATUS(Get_ActiveSKILL(), this);
            if (btResult) {
                pTarget->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                    Get_ActiveSKILL(),
                    btResult,
                    this->Get_INT());
                nResultCNT++;
            }
        }
    } else {
        // Everyone in range first, then the statuses (AI_CollectOBJs).
        std::vector<CObjCHAR*> found;
        pTarget->AI_CollectOBJs(SKILL_SCOPE_RADIUS(Get_ActiveSKILL()), found);
        const bool bVert = nav_hostile_area(this, Get_ActiveSKILL());
        const float fCentreZ = bVert ? pTarget->Nav_Z() : Nav::NO_Z;
        for (CObjCHAR* pFindCHAR: found) {
            if (bVert && !nav_in_area(pFindCHAR, pTarget->m_PosCUR, fCentreZ,
                             (float)SKILL_SCOPE_RADIUS(Get_ActiveSKILL()))) {
                continue;
            }
            if (this->Skill_IsPassFilter(pFindCHAR, Get_ActiveSKILL())) {
                // btResult = pFindCHAR->Skill_IncAbilityValue( Get_ActiveSKILL() );
                btResult = pFindCHAR->Skill_ApplyIngSTATUS(Get_ActiveSKILL(), this);
                if (btResult) {
                    pFindCHAR->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                        Get_ActiveSKILL(),
                        btResult,
                        this->Get_INT());
                    nResultCNT++;
                }
            }
        }
    }

    this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, nResultCNT */);
}
//-------------------------------------------------------------------------------------------------
void
CObjCHAR::Skill_START_19(CObjCHAR* pTarget) {
    // 03~06 :: 적 케릭터 공격 스킬...
    // @bug:: 스킬을 사용하기 전에 필터링을 하지만...
    // 스킬 사용중 다른 스킬 명령이 올경우 중간에 스킬이 바뀌어
    // 필터링을 적용하지 않으면 뻑난다.
    if (this->Skill_IsPassFilter(pTarget, Get_ActiveSKILL())) {
        uniDAMAGE sDamage;

        sDamage.m_wDamage = CCal::Get_SkillDAMAGE(this,
            pTarget,
            Get_ActiveSKILL(),
            m_pCurMOTION->m_wTatalAttackFrame);

        CObjITEM* pOutITEM = NULL;
        this->Apply_DAMAGE(pTarget, sDamage, &pOutITEM, true);
        if (sDamage.m_wVALUE > 0) {
            // The drain lands on the attacker, so the target stands in as "speller" (aggro,
            // Taunt, the status roll keep that meaning) -- but the amount scales with the
            // attacker's own INT. It used to take the victim's.
            BYTE btResult =
                this->Skill_ApplyIngSTATUS(Get_ActiveSKILL(), pTarget, this->Get_INT());
            pTarget->Send_gsv_DAMAGE_OF_SKILL(this->Get_INDEX(),
                Get_ActiveSKILL(),
                sDamage.m_wDamage,
                btResult,
                this->Get_INT(),
                pOutITEM);
            // Healing must be announced: the damage packet carries the victim's HP
            // only, and a monster's bar moves on no other packet, so a monster's drain
            // healed it on the server and never on any client (the Necromancer's Soul
            // Siphon, 2026-10-24). An effect packet on the caster itself carries its
            // post-heal HP; the client takes it as a heal checkpoint and shows the raise
            // when the drain lands. Players keep their own path.
            if (btResult && !this->IsUSER()) {
                this->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                    Get_ActiveSKILL(),
                    btResult,
                    this->Get_INT());
            }
        } else {
            pTarget->Send_gsv_DAMAGE_OF_SKILL(this->Get_INDEX(),
                Get_ActiveSKILL(),
                sDamage.m_wDamage,
                0,
                0,
                pOutITEM);
        }
        this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, nResultCNT */);
        //		this->Skill_ChangeIngSTATUS( pTarget );
    }

    // 공격자 무기 수명 감소...
    if (3 != SKILL_DAMAGE_TYPE(Get_ActiveSKILL())) {
        this->Dec_WeaponLife();
    }
}
bool
CObjCHAR::Skill_START(CObjCHAR* pTarget) {
    // 서버에서는 스킬이 완료된후 결과만 처리 하면 된다....
    switch (SKILL_TYPE(Get_ActiveSKILL())) {
            /*
            case SKILL_TYPE_01 :	// 기본 동작 스킬
            case SKILL_TYPE_02 :	// 창 생성 스킬
            case SKILL_TYPE_15 :	// 패시브
            case SKILL_TYPE_16 :	// emotion
            case SKILL_TYPE_18 :	// warp
                break;
            */

        case SKILL_TYPE_03: // 공격 동작 변경형
        case SKILL_TYPE_04: // 무기 상태 변경형
        case SKILL_TYPE_05: // 총알 변경헝 공격형
            this->Skill_START_03_04_05(pTarget);
            return true;

        case SKILL_TYPE_06: // 발사 마법형
        {
            if (this->Skill_IsPassFilter(pTarget, Get_ActiveSKILL())) {
                uniDAMAGE sDamage;

                sDamage.m_wDamage = CCal::Get_SkillDAMAGE(this,
                    pTarget,
                    Get_ActiveSKILL(),
                    m_pCurMOTION->m_wTatalAttackFrame);
                // Projectile magic (Icebolt, Lightning, etc.) must present at
                // bullet-impact time so the client damage digit / HP drop /
                // stun status sync line up with the visual. Without this the
                // client shows the hit on click and orphans any queued
                // effect-of-skill payload (Lightning stun bug).
                const Packets::DamagePresentationKind kind
                    = IsProjectilePresentedSkill(Get_ActiveSKILL())
                        ? Packets::DamagePresentationKind::ProjectileImpact
                        : Packets::DamagePresentationKind::Immediate;
                this->Give_DAMAGE(pTarget, sDamage, true, kind, Get_ActiveSKILL());
                this->Skill_ChangeIngSTATUS(pTarget);
            }

            // 공격자 무기 수명 감소...
            if (3 != SKILL_DAMAGE_TYPE(Get_ActiveSKILL())) {
                this->Dec_WeaponLife();
            }
            return true;
        }

        case SKILL_TYPE_07: // 지역 마법 공격형
            return this->Skill_DamageToAROUND(this->m_PosGOTO);
        case SKILL_TYPE_17: // self & damage ...
            return this->Skill_DamageToAROUND(this->m_PosCUR);

        case SKILL_TYPE_10: // 능력치 변경형(셀프)	:	한방에 올림
            if (pTarget) {
                this->CloseNETWORK();
                return false;
            }
            this->Skill_START_10_11(this);
            return true;
        case SKILL_TYPE_11: // 능력치 변경형(타겟)	:	한방에 올림
            this->Skill_START_10_11(pTarget);
            return true;

        case SKILL_TYPE_08: // 능력치의 증/감을 일정시간 지속(셀프)
        case SKILL_TYPE_12: // 상태 지속형(셀프)	중독, 벙어리, 기절, 투명, 방패데미지, 추가
                            // 데미지
            /*
            if ( pTarget ) {
                this->CloseNETWORK ();
                return false;
            }
            */
            this->Skill_ChangeIngSTATUS(this);
            return true;

        case SKILL_TYPE_09: // 능력치의 증/감을 일정시간 지속(타겟)
        case SKILL_TYPE_13: // 상태 지속형(타겟)	중독, 벙어리, 기절, 투명, 방패데미지, 추가
                            // 데미지
            this->Skill_ChangeIngSTATUS(pTarget);
            return true;

        case SKILL_TYPE_14: // 자신의 팀 번호로 NPC를 소환...
        {
            CObjSUMMON* pNewPET;
            pNewPET = new CObjSUMMON;

            if (pNewPET
                && this->GetZONE()->RegenCharacter(pNewPET,
                    this->m_PosCUR.x,
                    this->m_PosCUR.y,
                    150,
                    SKILL_SUMMON_PET(Get_ActiveSKILL()),
                    this->Get_TeamNO())) {
                // on its summoner's floor, not on a deck above it (announced next zone pass)
                pNewPET->Nav_PlaceNear(this->Nav_WalkZ());
                // pNewPET->m_btSummonCMD = this->Get_SummonCMD();
                pNewPET->SetCallerOBJ(this->Get_INDEX(),
                    this->Get_CharHASH(),
                    this->Get_LEVEL(),
                    this->Get_ActiveSKILL(),
                    this); // 2005-06-30(kchs) 대만 소환수 능력치 수정 관련...

                pNewPET->m_IngSTATUS.UpdateIngSTATUS(pNewPET,
                    IDX_ING_STB_DEC_LIFE_TIME,
                    0 /* SKILL_DURATION(nSkillIDX) */,
                    0 /* nAdjValue */,
                    0 /* nSkillIDX */);
                short nNeedValue = NPC_NEED_SUMMON_CNT(pNewPET->Get_CharNO());
                this->Add_SummonCNT(nNeedValue);
                this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, 1*/);

                // 소환된 케릭 AI
                pNewPET->Do_CreatedAI();
            } else
                SAFE_DELETE(pNewPET);
            return true;
        }

        case SKILL_TYPE_19: // (타겟에 데미지공격을 하면서 HP,MP 뺏어오기 개념)
            this->Skill_START_19(pTarget);
            return true;

        case SKILL_TYPE_20: // 부활
        {
            if (this->Skill_IsPassFilter(pTarget, Get_ActiveSKILL())) {
                pTarget->Send_gsv_EFFECT_OF_SKILL(this->Get_INDEX(),
                    Get_ActiveSKILL(),
                    0x01,
                    this->Get_INT());
                this->Send_gsv_RESULT_OF_SKILL(Get_ActiveSKILL() /*, 1*/);
                ((CObjAVT*)pTarget)->Resurrection(Get_ActiveSKILL());
            }
            return true;
        }
        default:
            this->CloseNETWORK();
            return false;
    }

    return true;
}

//-------------------------------------------------------------------------------------------------
bool
CObjCHAR::Attack_START(CObjCHAR* pTarget) {
    if (!m_pCurMOTION->m_wTatalAttackFrame) {
        return false;
    }

    // 소모탄 체크...
    if (!this->Dec_ShotITEM((BYTE)(m_pCurMOTION->m_wTatalAttackFrame)))
        return true;

    uniDAMAGE sDamage;
    sDamage.m_wDamage = CCal::Get_DAMAGE(this, pTarget, m_pCurMOTION->m_wTatalAttackFrame);

    CObjITEM* pOutITEM = NULL;
    BYTE applyResult = this->Apply_DAMAGE(pTarget, sDamage, &pOutITEM, true);
    if (pOutITEM) {
        pOutITEM->SetACTIVE();
    }
    // A target under revive protection takes nothing: send the swing as a miss. The
    // client starts an attack swing only on a CombatSwing, so sending none left the
    // attacker standing beside the target for the whole protection, looking unable to
    // attack (castle gear vs a player revived in view, 2026-11-02).
    if (applyResult == SEND_DAMAGE_TO_NULL) {
        sDamage.m_wDamage = 0;
    }
    this->Send_combat_swing(pTarget, sDamage);

    // 공격자 무기 수명 감소...
    this->Dec_WeaponLife();

    return true;
}

void
CObjCHAR::ActionEVENT(int iActionIDX) {
    // 서버는 일루 못와 !!!
    assert(0 && "Invalid function called");
}

bool
CObjCHAR::Casting_START(CObjCHAR* pTarget) {
    m_bCastingSTART = true;

    if (CMD_SKILL2OBJ == this->Get_COMMAND()) {
        // 스킬 타겟이 이동중일경우 클라이언트가 케스팅 시작 위치를 알지 못하므로...
        classPACKET* pCPacket = Packet_AllocNLock();
        if (!pCPacket)
            return false;

        pCPacket->m_HEADER.m_wType = GSV_SKILL_START;
        pCPacket->m_HEADER.m_nSize = GSV_SKILL_START_SIZE;
        pCPacket->m_gsv_SKILL_START.m_wObjectIDX = this->Get_INDEX();

        // A frontal area or a cone is aimed where the target stands now, as the cast begins
        // (2026-10-18). Goto_TARGET reset m_PosGOTO to the caster's own position once in
        // range, so a type-7 skill cast on a target hit around the caster; nothing writes
        // m_PosGOTO while the cast runs, and Skill_START measures the area from it when the
        // skill fires. The clients get the same spot here, to draw it and to face it.
        const short nSkillIDX = m_nToDoSkillIDX; // m_nActiveSkillIDX is set after this
        CObjCHAR* pAimTarget = (CObjCHAR*)this->Get_TARGET(false);
        if (nSkillIDX && SKILL_TYPE(nSkillIDX) == SKILL_TYPE_07 && SKILL_SCOPE_AIMED(nSkillIDX)
            && pAimTarget) {
            m_PosGOTO = pAimTarget->m_PosCUR;
            pCPacket->m_HEADER.m_nSize = sizeof(gsv_SKILL_START);
            pCPacket->m_gsv_SKILL_START.m_PosAIM = m_PosGOTO;
        }

        this->GetZONE()->SendPacketToSectors(this, pCPacket);
        Packet_ReleaseNUnlock(pCPacket);
    }

    return true;
}

//-------------------------------------------------------------------------------------------------
/*
void CObjCHAR::Move_COMPLETED ()
{
    m_PosCUR = m_PosGOTO;
}
*/

int
CObjCHAR::RealProc(DWORD dwPassTIME) {
    // A path ends the moment anything else (AI, a hit, a skill) re-commands us. A chase
    // that reached its range (Goto_TARGET set m_PosGOTO to where it stands) is still a
    // chase: the clients, walking a target-less leg, are told it again.
    if (m_pNav && !m_pNav->Owns(*this)) {
        const bool bChase = m_pNav->IsChase();
        const int iTarget = m_pNav->ChaseTarget();
        this->Nav_Stop();
        if (bChase && CMD_ATTACK == this->Get_COMMAND() && iTarget == this->Get_TargetIDX()) {
            Packet p = build_char_move_attack_packet(*this);
            send_packet_nearby(*this, p);
        }
    }

    if ((CS_BIT_MOV | CS_BIT_MOV2) & this->Get_STATE()) {
        if (m_pNav) {
            if (!m_pNav->Advance(*this, dwPassTIME)) {
                this->Nav_Finish();
            }
        } else {
            m_PosCUR += (m_MoveVEC * dwPassTIME);
        }
        this->Nav_TrackZ(); // players and monsters: the floor each one walks on
        if (!this->GetZONE()->UpdateSECTOR(this)) { // 섹터 변환이 있을경우 호출하는 함수.
            // 좌표가 이상한넘이다 짤러 !!!
            return 0;
        }

        this->UpdateCartGuest();
    }

    // if ( this->Get_MoveMODE() < MOVE_MODE_DRIVE && this->Get_HP() > 0 ) {
    //	// 탑승 모드가 아니고 앉기 모드면...
    //	this->RecoverHPnMP (dwPassTIME);
    //}

    bool bFrameING;
    bFrameING = this->ProcMotionFrame();
    if (bFrameING && (Get_STATE() & CS_BIT_INT)) { // 이동작중에는 암거두 할수 없다.
        return 1;
    }

    if (2 == Get_PatHP_MODE())
        Set_PatHP_MODE(3);

    switch (Get_COMMAND()) {
        case CMD_DIE:
            return this->IsUSER();

        case CMD_SIT:
            return ProcCMD_SIT();

        case CMD_STOP:
            return ProcCMD_STOP();

        case CMD_MOVE:
            if (m_pNav) {
                return this->Nav_ProcMOVE();
            }
            return ProcCMD_MOVE();

        case CMD_RUNAWAY:
            if (m_pNav) {
                return this->Nav_ProcMOVE(); // a leash home on a path: the agent owns arrival
            }
            return ProcCMD_PICK_ITEM();

        case CMD_PICK_ITEM:
            return ProcCMD_PICK_ITEM();

        case CMD_ATTACK:
            return ProcCMD_ATTACK();

        case CMD_SKILL2SELF:
            return ProcCMD_Skill2SELF();

        case CMD_SKILL2POS:
            return ProcCMD_Skill2POSITION();

        case CMD_SKILL2OBJ:
            return ProcCMD_Skill2OBJECT();
    }

    return 1;
}

void
CObjCHAR::Proc_IngSTATUS(DWORD dwPassTime) {
    // 무적 빼고 지속상태가 설정됐다.
    classUSER* user = this->IsUSER() ? static_cast<classUSER*>(this) : NULL;
    classUSER::VisibleStatSnapshot before = {};
    if (user) {
        before = user->visible_stat_snapshot();
    }

    DWORD dwClearedFLAGS = this->m_IngSTATUS.Proc(this, dwPassTime);

    // A player's stun ends on its duration, not on the next status tick: the tick came up
    // to a second later, and the client's STUNNED bar ran out before the player could act.
    if (user && user->m_dwStunENDS) {
        const int iPastMs = (int)(::GetTickCount() - user->m_dwStunENDS);
        if (!this->m_IngSTATUS.IsSET(FLAG_ING_FAINTING) || iPastMs > 2000) {
            user->m_dwStunENDS = 0; // ended another way, or this faint is not that stun (death)
        } else if (iPastMs >= 0) {
            user->m_dwStunENDS = 0;
            this->m_IngSTATUS.ClearSTATUS(ING_FAINTING);
            dwClearedFLAGS |= FLAG_ING_FAINTING;
        }
    }

    if (dwClearedFLAGS) {
        const DWORD dwSpeedFLAGS =
            FLAG_ING_INC_MOV_SPEED | FLAG_ING_DEC_MOV_SPEED | FLAG_ING_INC_ATK_SPEED
            | FLAG_ING_DEC_ATK_SPEED;
        const DWORD dwVisibleStatFLAGS =
            dwSpeedFLAGS | FLAG_ING_INC_APOWER | FLAG_ING_DEC_APOWER | FLAG_ING_INC_HIT
            | FLAG_ING_DEC_HIT;

        if (dwClearedFLAGS & (FLAG_ING_INC_MOV_SPEED | FLAG_ING_DEC_MOV_SPEED)) {
            // 이속에 변화가 생겼고 현재 모션이 이동 모션이면...이속 수정
            if (m_pCurMOTION == this->Get_MOTION(this->GetANI_Move())) {
                m_fCurMoveSpeed = this->total_move_speed();
            }
        }
        if (dwClearedFLAGS & (FLAG_ING_INC_ATK_SPEED | FLAG_ING_DEC_ATK_SPEED)) {
            // 공속에 변화가 생겼고 현재 모션이 공격 모션이면...공속 수정
            if (m_pCurMOTION == this->Get_MOTION(this->GetANI_Attack())) {
                m_fCurAniSPEED = (this->total_attack_speed() / 100.f);
            }
        }

        // 상태가 바뀌었다....
        this->Send_gsv_CLEAR_STATUS(dwClearedFLAGS);

        if (user && (dwClearedFLAGS & dwVisibleStatFLAGS)) {
            user->CObjAVT::UpdateAbility();
            user->sync_update_stats_if_visible_stats_changed(before);
        }
    }
}

int
CObjCHAR::Proc(void) {
    if (NULL == m_pCurMOTION) {
        g_LOG.CS_ODS(0xffff,
            "		**** ERROR:: m_pCurMOTION == NULL CObjCHAR::Proc[ %s ] ..\n",
            this->Get_NAME());
        return 0;
    }

    DWORD dwNeedTIME, dwPassTIME = (this->GetZONE())->GetPassTIME();
    WORD wRamainFRAME;

    if (this->Get_HP() > 0 && this->m_IngSTATUS.GetFLAGs()) {
        this->Proc_IngSTATUS(dwPassTIME);
    }

    this->Resync_MoveSPEED();

    // 현재 동작의 남은 프레임을 계산...
    wRamainFRAME = m_pCurMOTION->Get_ReaminFRAME(m_iCurMotionFRAME);

    // assert( m_pCurMOTION->Get_TotalFRAME() == ( m_iCurMotionFRAME + wRamainFRAME ) );
    // assert( m_fCurAniSPEED != 0.f );

    // 남은 프레임동안 소요될 시간계산...
    dwNeedTIME = m_pCurMOTION->Get_NeedTIME(wRamainFRAME, m_fCurAniSPEED);

    // 2003.09.19 >= 를 >로 해서 프레임이 넘어가는 오류가 있었음...
    while (dwPassTIME >= dwNeedTIME) {
        // 모션이 완료된다..
        m_iCurMotionFRAME += wRamainFRAME;
        if (!this->RealProc(dwNeedTIME))
            return 0;

        dwPassTIME -= dwNeedTIME;

        m_iCurMotionFRAME = 0, m_fAccMotionFRAME = 0.f;

        wRamainFRAME = m_pCurMOTION->Get_TotalFRAME();
        dwNeedTIME = m_pCurMOTION->Get_NeedTIME(wRamainFRAME, m_fCurAniSPEED);
    }

    // 현재동작을 dwPassTIME만큼 진행...
    // 초당 30 frame 일경우 전체 프레임이 30보다 작으면???
    float fPassFrame = m_pCurMOTION->Get_PassFRAME(dwPassTIME, m_fCurAniSPEED);
    m_fAccMotionFRAME += fPassFrame;
    wRamainFRAME = (WORD)m_fAccMotionFRAME;
    if (wRamainFRAME) {
        m_fAccMotionFRAME -= wRamainFRAME;
        m_iCurMotionFRAME += wRamainFRAME;
        return this->RealProc(dwPassTIME);
    }

    return 1;
}

uint16_t
CObjCHAR::total_move_speed() {
    // A slow is stored as a flat value sized from the speed at the moment it landed
    // (a monster in combat runs), but it is subtracted from whatever base applies
    // now. A Rot Tracker slowed by 392 (49% of its 800 run) walking home after a kill
    // had 300 - 392 = -92, which this uint16_t wrapped to 65444: 654 m/s, 10 m a
    // frame on the server and on every client -- the "teleport" (2026-09-29). Floor
    // at 30% of the current base: the strongest slow the house authors is 70%.
    const int iBase = this->stats.move_speed;
    const int iSpeed = iBase + this->m_IngSTATUS.Adj_RUN_SPEED();
    const int iFloor = iBase * 3 / 10;
    const int iClamped = iSpeed < iFloor ? iFloor : (iSpeed > 0xFFFF ? 0xFFFF : iSpeed);
    return static_cast<uint16_t>(iClamped);
}

uint16_t
CObjCHAR::total_attack_speed() {
    return this->stats.attack_speed + this->m_IngSTATUS.Adj_ATK_SPEED();
}

uint32_t
CObjCHAR::total_attack_power() {
    return this->stats.attack_power + this->m_IngSTATUS.Adj_APOWER();
}

uint32_t
CObjCHAR::total_hit_rate() {
    return this->stats.hit_rate + this->m_IngSTATUS.Adj_HIT();
}

bool
CObjCHAR::is_pvp_enabled() {
    switch (this->pvp_state) {
        case PvpState::AllExceptClan:
        case PvpState::AllExceptParty:
        case PvpState::All:
            return true;
    }

    return false;
}
