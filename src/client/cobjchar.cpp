/*
    $Header: /Client/CObjCHAR.cpp 652   05-10-20 2:46p Gioend $
*/
#include "stdAFX.h"

#include <set>

#include "Game.h"
#include "OBJECT.h"
#include "BULLET.h"
#include "BoneEffectBudget.h"
#include "IO_Event.h"
#include "CViewMSG.h"
#include "Network\CNetwork.h"
#include "System/FrameProfiler.h"
#include "calculation.h"
#include "Game_FUNC.h"
#include "Interface/CUIMediator.h"
#include "Interface/TypeResource.h"
#include "Interface/Dlgs/ChattingDlg.h"
#include "Interface/CClanMarkUserDefined.h"
#include "GameCommon/Skill.h"
#include "Event/Quest_FUNC.h"
#include "CCamera.h"
#include "Game_FUNC.h"

#include "GameProc/ChangeVisibility.h"
#include "CObjCART.h"
#include "CObjCHAR_Collision.h"

#include "GameCommon/Item.h"
#include "GameData/CParty.h"
#include "GameData/CDamageMeter.h"
#include "rose/io/stb.h"
#include "Misc/GameUtil.h"
#include "CommandFilter.h"
#include "dailyquests.h"
#include "../GameProc/DelayedExp.h"
#include "CInventory.h"
#include "system/System_Func.h"

#include "rose/combat/skill_presentation.h"
#include "rose/common/status_effect/status_effect_flag.h"

using namespace Rose::Common;

extern CCamera* g_pCamera;

extern CAI_OBJ* AI_FindFirstOBJ(CAI_OBJ* pBaseOBJ, int iDistance);
extern CAI_OBJ* AI_FindNextOBJ();

namespace {
/// For the remote command trace (see IsCombatTraceSubject).
const char*
CommandName(WORD wCommand) {
    switch (wCommand) {
        case CMD_STOP: return "stop";
        case CMD_MOVE: return "move";
        case CMD_ATTACK: return "attack";
        case CMD_DIE: return "die";
        case CMD_PICK_ITEM: return "pick";
        case CMD_SKILL2SELF: return "skill2self";
        case CMD_SKILL2OBJ: return "skill2obj";
        case CMD_SKILL2POS: return "skill2pos";
        case CMD_RUNAWAY: return "runaway";
        case CMD_SIT: return "sit";
    }
    return "?";
}

/// A monster stays a trace subject this long after it stops qualifying. A fight
/// that breaks off -- the player walks away, the monster loses its target and walks
/// home -- is where a position jump shows, and by then neither target points at the
/// other (2026-10-15: an Ikaness Worker left the trace on its walk home, and the
/// jump the player saw went unlogged).
const DWORD kCombatTraceLingerMs = 20000;

struct RecentTraceSubject {
    int iClientIndex;
    DWORD dwUntil;
};
RecentTraceSubject s_RecentTraceSubjects[8] = {};

bool
IsRecentTraceSubject(int iClientIndex, DWORD dwNow) {
    for (const RecentTraceSubject& entry : s_RecentTraceSubjects) {
        if (entry.iClientIndex == iClientIndex && entry.dwUntil > dwNow) {
            return true;
        }
    }
    return false;
}

void
RememberTraceSubject(int iClientIndex, DWORD dwNow) {
    RecentTraceSubject* pSlot = &s_RecentTraceSubjects[0];
    for (RecentTraceSubject& entry : s_RecentTraceSubjects) {
        if (entry.iClientIndex == iClientIndex) {
            pSlot = &entry;
            break;
        }
        if (entry.dwUntil < pSlot->dwUntil) {
            pSlot = &entry;
        }
    }
    pSlot->iClientIndex = iClientIndex;
    pSlot->dwUntil = dwNow + kCombatTraceLingerMs;
}
} // namespace

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param int iDistance 거리
/// @brief  : AI 동작을 위해 첫번재 오브젝트를 찾는다..
//--------------------------------------------------------------------------------

CAI_OBJ*
CObjCHAR::AI_FindFirstOBJ(int iDistance) {
    return ::AI_FindFirstOBJ(this, iDistance);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  :AI_FindFirstOBJ 호출후 호출하여 리스트상의 다음 오브젝트를 꺼집어 냄
//--------------------------------------------------------------------------------

CAI_OBJ*
CObjCHAR::AI_FindNextOBJ() {
    return ::AI_FindNextOBJ();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param wSrvDIST 서버에서 계산되어 날아온 목표위치와 현재위치와의 2차원적 거리. 단위 cm
/// @param PosGOTO 서버에서 날아온 이동할 목표위치. 현재로서 Z 값은 의미없다.
/// @brief  : 이동 속도 보정. 매 프레임마다 갱신됨. 서버와 클라이언트의 속도차가 나는 경우에,
///           강제로 속도를 증가시킨다. 혹은 너무 많은 차이가 날 때에, 강제로 이동시킨다.
///
//--------------------------------------------------------------------------------

void
CObjCHAR::Adj_MoveSPEED(WORD wSrvDIST, const D3DVECTOR& PosGOTO) {
    int iClientDIST;
    float fCurSpeed, fNewSpeed, fNeedTime;

    fCurSpeed = this->stats.move_speed;

    if (0 == fCurSpeed) {
        this->adjusted_move_speed = 0;
        return;
    }

    fNeedTime = float(wSrvDIST) / fCurSpeed;

    // 클라이언트의 현재-목표 거리를 계산한다.
    iClientDIST =
        CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)PosGOTO.x, (int)PosGOTO.y);

    assert(iClientDIST >= 0);

    if (0 == iClientDIST) {
        this->adjusted_move_speed = 0;
        return;
    } else if (iClientDIST <= wSrvDIST) {
        this->adjusted_move_speed = fCurSpeed;
        return; 
    } else {
        fNewSpeed = float(iClientDIST) / fNeedTime;

        if (this->IsA(OBJ_USER) == false) {
            int iDiffDistance =
                iClientDIST - wSrvDIST;

            float fNeedTimeDiff =
                float(iDiffDistance) / fNewSpeed;

            if (fNeedTimeDiff > 1.0f) {
                fNewSpeed = fCurSpeed;

                D3DXVECTOR3 vDir = (D3DXVECTOR3)PosGOTO - m_PosCUR;
                float fRatio = (float)iDiffDistance / (float)iClientDIST;

                D3DXVECTOR3 vPosCur = m_PosCUR + (vDir * fRatio);
                vPosCur.z = m_PosCUR.z;

                // The visible "teleport": this copy was more than a second of
                // walking behind the server's, so it jumps the difference.
                if (Log::level_enabled(Rose::Common::LogLevel::Debug) && IsCombatTraceSubject()) {
                    LogString(LOG_DEBUG_,
                        "CombatTrace position snapped forward: obj %d jump %d client_dist %d server_dist %d command %s\n",
                        this->Get_INDEX(),
                        iDiffDistance,
                        iClientDIST,
                        (int)wSrvDIST,
                        CommandName(Get_COMMAND()));
                }

                this->ResetCUR_POS(vPosCur);
            }
        }
    }

    this->adjusted_move_speed = fCurSpeed;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 공격속도 조정..
//--------------------------------------------------------------------------------

void
CObjCHAR::Adj_AniSPEED(float fAniSpeed) {
    ::setAnimatableSpeed(this->m_hNodeMODEL, fAniSpeed);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param int iServerTarget 오브젝트 서버인덱스
/// @param tPOINTF &PosFROM
/// @param tPOINTF &PosGOTO
/// @brief  : 공격명령 설정
//--------------------------------------------------------------------------------

void
CObjCHAR::SetCMD_ATTACK(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosGOTO) {
    if (this->IsA(OBJ_USER)) {
        CObjAttackCommand* pObjCommand =
            (CObjAttackCommand*)g_CommandFilter.GetCommandObject(OBJECT_COMMAND_ATTACK);
        pObjCommand->SetCMD_ATTACK(iServerTarget, wSrvDIST, PosGOTO);

        g_CommandFilter.SetPrevCommand(pObjCommand);
    }

    // Mounted combat is driven by the cart / castle gear child, not the rider.
    // Route the attack command to the mount before checking the rider's own
    // command gate so the first post-mount attack cannot get stuck queued on the
    // avatar while the server already starts processing damage.
    int iPetMode = this->GetPetMode();
    if (iPetMode >= 0) {
        if (this->CanAttackPetMode()) {
            if (this->m_pObjCART) {
                this->m_pObjCART->SetPendingMountedAttackTarget(
                    iServerTarget, g_GameDATA.GetGameTime());
            }
            SetCMD_PET_ATTACK(iServerTarget, wSrvDIST, PosGOTO);
        }
//박지호::펫모드일 경우 아바타도 공격속성을 설정 하도록 한다.
#ifndef _GBC
        return;
#endif
    }

    /// 현재 명령이 들어갈수 있나?
    // Also while the avatar plays a swing it owed before a cast (see
    // PlayOwedSwingBeforeCast): the server may already be swinging again after a
    // quick skill, and applying that attack now would drop the cast on this
    // client (CObjAI::SetCMD_ATTACK calls Casting_END). Queued, it runs once the
    // cast has started, like any attack that arrives during a cast.
    if (this->CanApplyCommand() == false || this->IsPlayingOwedSwingBeforeCast()) {
        this->PushCommandAttack(iServerTarget, wSrvDIST, PosGOTO);
        return;
    }

    /// 서버에서 받은 공격 패킷 처리...
    this->Adj_MoveSPEED(wSrvDIST, PosGOTO);

    this->m_PosGOTO = PosGOTO;

    CObjAI::SetCMD_ATTACK(iServerTarget);
}

void
CObjCHAR::SetCombatAttackIntent(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosGOTO) {
    this->SetCMD_MOVE(wSrvDIST, PosGOTO, iServerTarget);
}

uint32_t
CObjCHAR::GetTrackedCombatSwingEventId() {
    if (m_dwPendingCombatSwingEventId != 0) {
        return m_dwPendingCombatSwingEventId;
    }

    if (this->IsPET()) {
        CObjCHAR* pRider = ((CObjCART*)this)->GetParent();
        if (pRider) {
            return pRider->GetPendingCombatSwingEventId();
        }
    }

    return 0;
}

bool
CObjCHAR::IsLocalAvatarAttacker() {
    if (this == (CObjCHAR*)g_pAVATAR) {
        return true;
    }

    if (this->IsPET()) {
        CObjCHAR* pRider = ((CObjCART*)this)->GetParent();
        return pRider && pRider == (CObjCHAR*)g_pAVATAR;
    }

    return false;
}

void
CObjCHAR::StartConfirmedCombatSwing(int iServerTarget,
    WORD wSrvDIST,
    const D3DVECTOR& PosGOTO,
    const Rose::Combat::DamageEvent& event) {
    CObjCHAR* pTarget = g_pObjMGR->Get_ClientCharOBJ(iServerTarget, true);

    // Avatar swing sync (Debug): PosGOTO is the server's own position for this
    // attacker at the swing (Goto_TARGET sets m_PosGOTO = m_PosCUR before
    // Start_ATTACK), so this line shows how far the client's avatar sits from the
    // server's, and whether this client thinks the target is in range while the
    // server is already shooting -- the suspect when the avatar animates fewer
    // swings than the server runs (2026-09-29: 3 against 8 in ten seconds).
    if (this == (CObjCHAR*)g_pAVATAR && pTarget && Log::level_enabled(Rose::Common::LogLevel::Debug)) {
        LogString(LOG_DEBUG_,
            "CombatTrace avatar swing sync: event %u self_drift %d client_dist %d server_dist %d range %d command %d state 0x%x\n",
            event.event_id,
            CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)PosGOTO.x, (int)PosGOTO.y),
            CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)pTarget->m_PosCUR.x, (int)pTarget->m_PosCUR.y),
            CD3DUtil::distance((int)PosGOTO.x, (int)PosGOTO.y, (int)pTarget->m_PosCUR.x, (int)pTarget->m_PosCUR.y),
            this->Get_AttackRange(),
            (int)Get_COMMAND(),
            (unsigned int)Get_STATE());
    }

    if (pTarget) {
        pTarget->PushCombatDamageEvent(event);
        m_dwPendingCombatSwingEventId = event.event_id;
        m_iPendingCombatSwingDefenderIndex = pTarget->Get_INDEX();
        m_bPendingCombatSwingProjectile =
            event.presentation_kind == Rose::Combat::DamagePresentationKind::ProjectileImpact;
        m_bPendingCombatSwingProjectileSpawned = false;
        m_dwPendingCombatSwingTime = g_GameDATA.GetGameTime();

        // Start this swing now if the previous one has nothing left to present
        // (see StandDownSpentAttackMotion). Remote attackers only -- the local
        // player's motion self-loops -- and not mounted ones, whose mount plays it.
        if (!this->IsLocalAvatarAttacker() && this->GetCombatSwingMotionOBJ() == this) {
            this->StandDownSpentAttackMotion();
        }
    } else {
        ClearPendingCombatSwingPresentation();
    }

    this->SetCMD_ATTACK(iServerTarget, wSrvDIST, PosGOTO);
}

// The local player's own hits can fall a cast cycle behind the server: with a skill
// every few seconds, the server swings through its casts while this client animates
// each owed swing and then the full cast, so the swings the server ran during one
// cast are still owed at the next -- a standing 1-3 s lag (Scout vs Rot Tracker,
// 2026-09-29: range and position were in sync, the server ran 14 swings to the
// client's 5 in twenty seconds, kills shown 4 s late). Catch up at the hit that
// lands: once that hit has waited kOwnHitFoldAgeMs, this client's other hits on
// the same target are folded into it, whatever their age -- one digit (the sum),
// one bar drop, the newest checkpoint, death if any of them was the killing blow.
// The trigger was the age of each *queued* hit until 2026-10-06; a Knight swinging
// once a second sat 2-3 s behind with the next queued hit at ~1.3 s, just under
// it, and four folds in a whole boss fight. Only the surplus
// over this attacker's bullets still in flight is folded, so no arrow lands blank;
// oldest first, so the order is kept. The player preferred one number to several
// here (the crowd catch-up on hits taken shows several). The damage meter is
// untouched: it records hits when they arrive.
static const DWORD kOwnHitFoldAgeMs = 1500;
static const int kOwnHitFoldMax = 4;

// Hits taken fall behind the same way, one attacker at a time: a monster whose
// cast or chase cost the client a swing keeps it, because the server and this
// client run its attack clip at the same rate and nothing ever catches up. Each
// of its attack motions then pops the swing before its own -- a standing
// 2-3 s lag on hits taken, the bar ~2000 HP above the server's, potions pressed
// after the killing blow (Hebarn, 2026-10-06: every one of his last 17 swings
// shown 2-3 s late). The signal differs from the own-hit case: the newer queued
// swing is always young (it arrived with the motion now hitting), so what says
// "behind" is the age of the hit being presented. When it has waited
// kIncomingHitLagMs and the same attacker has more hit-frame events queued, they
// are folded into it (any age) and the next motion presents its own swing again.
// Crowd mode drains its own way and is left alone.
static const DWORD kIncomingHitLagMs = 1500;

bool
CObjCHAR::FoldLaggingHits(CObjCHAR* pFromOBJ,
    Rose::Combat::DamageEvent& event,
    DWORD dwMinAgeMs,
    const char* szWho) {
    const DWORD dwNow = g_GameDATA.GetGameTime();
    int iRemaining = static_cast<int>(
        m_CombatDamageQueue.count_frame_presented_for_attacker(pFromOBJ->Get_INDEX()));
    const int iInFlight = g_pBltMGR->CountLiveBullets(pFromOBJ->Get_INDEX(), this->Get_INDEX());

    int iFolded = 0;
    int iFoldedDamage = 0;
    DWORD dwOldestAge = 0;
    uniDAMAGE merged;
    merged.m_wDamage = event.raw_damage;
    unsigned int uFlags = merged.m_wACTION;
    int iTotal = max(0, event.damage_value);

    while (iFolded < kOwnHitFoldMax && iRemaining - iInFlight > 0) {
        Rose::Combat::DamageEvent older;
        if (!m_CombatDamageQueue.pop_aged_frame_presented(
                pFromOBJ->Get_INDEX(), dwNow, dwMinAgeMs, older)) {
            break;
        }
        --iRemaining;
        ++iFolded;
        if (dwNow - older.queued_at_ms > dwOldestAge) {
            dwOldestAge = dwNow - older.queued_at_ms;
        }
        pFromOBJ->ClearPendingCombatSwingPresentation(older.event_id);

        uniDAMAGE olderRaw;
        olderRaw.m_wDamage = older.raw_damage;
        uFlags |= olderRaw.m_wACTION;
        iFoldedDamage += max(0, older.damage_value);
        iTotal += max(0, older.damage_value);
        event.lethal = event.lethal || older.lethal;
        // The newer checkpoint is the later server truth.
        if (older.arrival_seq > event.arrival_seq) {
            event.hp_after = older.hp_after;
            event.arrival_seq = older.arrival_seq;
            event.defender_seq = older.defender_seq;
        }
        if (older.hp_after <= DEAD_HP) {
            event.hp_after = older.hp_after;
        }
    }

    if (iFolded == 0) {
        return false;
    }

    event.damage_value = iTotal;
    merged.m_wVALUE = static_cast<unsigned int>(iTotal) & 0x3FFFFF;
    merged.m_wACTION = uFlags;
    event.raw_damage = merged.m_wDamage;

    LogString(LOG_DEBUG_,
        "CombatTrace %s hits folded: attacker %d target %d event %u folded %d folded_damage %d total %d oldest_age %u in_flight %d lethal %d\n",
        szWho,
        pFromOBJ->Get_INDEX(),
        this->Get_INDEX(),
        event.event_id,
        iFolded,
        iFoldedDamage,
        iTotal,
        (unsigned int)dwOldestAge,
        iInFlight,
        event.lethal ? 1 : 0);
    return true;
}

bool
CObjCHAR::IsCombatTraceSubject() {
    if (!g_pAVATAR || this == (CObjCHAR*)g_pAVATAR || !this->IsA(OBJ_MOB)) {
        return false;
    }
    const int iAvatarServer = g_pObjMGR->Get_ServerObjectIndex(g_pAVATAR->Get_INDEX());
    const int iOwnServer = g_pObjMGR->Get_ServerObjectIndex(this->Get_INDEX());
    const DWORD dwNow = g_GameDATA.GetGameTime();
    if ((iAvatarServer && this->Get_TargetIDX() == iAvatarServer)
        || (iOwnServer && g_pAVATAR->Get_TargetIDX() == iOwnServer)) {
        RememberTraceSubject(this->Get_INDEX(), dwNow);
        return true;
    }
    return IsRecentTraceSubject(this->Get_INDEX(), dwNow);
}

bool
CObjCHAR::IsPresentedDead() const {
    // Deliberately not consulted for the local avatar. Avatar death runs through the
    // pending-authoritative-death path instead, and m_bDead is only ever *set* -- no
    // code path clears it on revive -- so reading it here would latch the player's
    // attacks off permanently after their first death.
    if (this == (const CObjCHAR*)g_pAVATAR) {
        return false;
    }

    // m_bDead is the pre-mark set when a lethal event is queued; the queue itself is
    // the primary source. Reading both means a committed death is honoured even if the
    // pre-mark was never applied (legacy paths, or a defender resolved through a
    // different lookup than the one that queued the event).
    return m_bDead || m_CombatDamageQueue.has_lethal_pending(DEAD_HP);
}

void
CObjCHAR::MarkPendingCombatSwingProjectileSpawned() {
    // A cart / castle gear fires its own bullet, but its swing is tracked on the
    // rider (see ClearPendingCombatSwingPresentation). Forward, or the rider never
    // learns the bullet is in flight: a sleep/faint, a pre-empting cast or the
    // orphaned-swing sweep would then discard the event the bullet still owns, and
    // the shot lands with no digit. A mount is never itself a tracker, so the
    // recursion is one level deep.
    if (this->IsPET()) {
        CObjCHAR* pRider = ((CObjCART*)this)->GetParent();
        if (pRider) {
            pRider->MarkPendingCombatSwingProjectileSpawned();
        }
    }

    if (m_dwPendingCombatSwingEventId == 0 || !m_bPendingCombatSwingProjectile) {
        return;
    }

    m_bPendingCombatSwingProjectileSpawned = true;
}

// DORMANT since hit reactions were removed -- nothing currently defers a motion
// change behind a swing, so this has no caller and m_bOwedHitReaction is never set.
// Kept on purpose: it is the correct guard for *any* effect that would cancel an
// attack motion (knockback, stun, a crit-only flinch), because the server applies a
// swing's damage at frame 0 of that motion and the client still owes its hit frame.
// Wire it up rather than re-deriving it.
bool
CObjCHAR::HasUnconsumedConfirmedSwing() {
    if (m_dwPendingCombatSwingEventId == 0 || m_iPendingCombatSwingDefenderIndex == 0) {
        return false;
    }

    // A projectile swing's timing belongs to the bullet, not to the attack motion,
    // so interrupting the motion costs it nothing.
    if (m_bPendingCombatSwingProjectile) {
        return false;
    }

    // The attack motion is the presentation vehicle. Once it is gone there is no
    // hit frame left to protect -- the orphan sweep in Proc() resolves that case.
    // Mounted swings are tracked here but played by the mount, so read the motion
    // state off the object that owns it (see GetCombatSwingMotionOBJ).
    if (!(this->GetCombatSwingMotionOBJ()->Get_STATE() & CS_BIT_ATTACK)) {
        return false;
    }

    // The pending id is only cleared through ClearPendingCombatSwingPresentation,
    // so confirm against the defender's queue rather than trusting it alone.
    CObjCHAR* pDefender = g_pObjMGR->Get_CharOBJ(m_iPendingCombatSwingDefenderIndex, false);
    return pDefender && pDefender->HasQueuedCombatDamageEvent(m_dwPendingCombatSwingEventId);
}

// DORMANT alongside HasUnconsumedConfirmedSwing() -- m_bOwedHitReaction is never
// set now that hit reactions are gone, so this is a no-op on every call. It stays
// wired into ClearPendingCombatSwingPresentation so a future deferred motion change
// only needs to set the flag.
void
CObjCHAR::ResolveOwedHitReaction() {
    if (!m_bOwedHitReaction) {
        return;
    }

    m_bOwedHitReaction = false;

    // A corpse does not react, a mounted rider's motion is driven by its cart, and
    // CS_BIT_INT2 states (casting, skill action) suppress the hit motion outright.
    if (this->Get_HP() <= DEAD_HP || this->GetPetMode() > 0
        || (this->Get_STATE() & CS_BIT_INT2)) {
        return;
    }

    this->Set_MOTION(this->GetANI_Hit());
    this->Set_STATE(CS_HIT);
}

// Mounted combat splits a single confirmed swing across two client objects.
// canonical_client_attacker_index() keys the queued damage event to the cart /
// castle gear, because that is what plays the attack motion and runs the hit
// frame; StartConfirmedCombatSwing records the pending swing on the *rider*,
// because that is the object recv_combat_swing resolves the attacker to. The
// rider's own SetCMD_ATTACK returns early into SetCMD_PET_ATTACK, so while
// mounted it never enters CMD_ATTACK and never carries CS_BIT_ATTACK -- reading
// the rider's motion state to decide whether a swing is still live always says
// "dead". Ask the mount instead.
CObjCHAR*
CObjCHAR::GetCombatSwingMotionOBJ() {
    if (this->GetPetMode() >= 0 && this->IsUSER() && m_pObjCART) {
        return m_pObjCART;
    }

    return this;
}

void
CObjCHAR::ClearPendingCombatSwingPresentation(uint32_t eventId) {
    // The presentation paths (Hitted(), and the queue-keyed present/discard
    // helpers) resolve the attacker from the event key, which for a mounted swing
    // is the mount -- but the pending swing is tracked on the rider. Forward, or
    // the rider's id stays set after its swing was consumed and the Proc() orphan
    // sweep fires on an event that no longer exists. The eventId argument keeps
    // this from clobbering a newer swing; a mount is never itself a tracker, so
    // the recursion is one level deep.
    if (this->IsPET()) {
        CObjCHAR* pRider = ((CObjCART*)this)->GetParent();
        if (pRider) {
            pRider->ClearPendingCombatSwingPresentation(eventId);
        }
    }

    if (eventId != 0 && m_dwPendingCombatSwingEventId != eventId) {
        return;
    }

    m_dwPendingCombatSwingEventId = 0;
    m_iPendingCombatSwingDefenderIndex = 0;
    m_bPendingCombatSwingProjectile = false;
    m_bPendingCombatSwingProjectileSpawned = false;
    m_dwPendingCombatSwingTime = 0;
    m_bPreemptedSwingAwaitingMotionEnd = false;

    // The swing is settled (presented at its hit frame, or discarded). Anything
    // that was waiting on it can run now -- including a flinch we held back.
    ResolveOwedHitReaction();
}

void
CObjCHAR::CancelInterruptedCombatSwingPresentation(const char* reason) {
    if (m_dwPendingCombatSwingEventId == 0 || m_iPendingCombatSwingDefenderIndex == 0) {
        return;
    }

    if (m_bPendingCombatSwingProjectile && m_bPendingCombatSwingProjectileSpawned) {
        LogString(LOG_DEBUG_,
            "CombatTrace interrupted swing kept for spawned projectile: attacker %d defender %d event %u reason %s\n",
            this->Get_INDEX(),
            m_iPendingCombatSwingDefenderIndex,
            m_dwPendingCombatSwingEventId,
            reason ? reason : "");
        return;
    }

    const uint32_t eventId = m_dwPendingCombatSwingEventId;
    CObjCHAR* pDefender = g_pObjMGR->Get_CharOBJ(m_iPendingCombatSwingDefenderIndex, true);
    ClearPendingCombatSwingPresentation();

    if (!pDefender) {
        return;
    }

    pDefender->DiscardQueuedCombatDamageEvent(eventId, this, reason);
}

// The attacker's own next command is replacing the motion that owed this hit
// frame. Unlike the hard-control path above (sleep/faint: the *defender* stopped
// the swing) and the Proc() orphan sweep (the motion was genuinely lost), this is
// not ambiguous: the server applied the swing at frame 0 of the attack motion and
// the attacker is simply moving on to a skill. Fold-and-hide was measured against
// Fearsome Terrasaurus King (2026-09-14): its when-damaged AI casts a skill right
// after swinging, the cast replaced the attack motion before its hit frame (or,
// arriving in the same frame as the CombatSwing, before ProcCMD_ATTACK ever
// started it), two 500-600 HP swings in a row were discarded, and the lethal hit
// then presented death from a bar 1068 HP too high -- "I died at 1300 HP to a
// 545 hit". Presenting at the moment of pre-emption keeps every server hit on
// screen; the digit is the event's own damage_value as always.
//
// Same eligibility as the cancel path: a projectile swing whose bullet already
// spawned keeps its impact consumer. Deliberately does NOT require CS_BIT_ATTACK
// (HasUnconsumedConfirmedSwing): in the same-frame case the attack motion never
// existed, and the hit is owed regardless.
// Hold a remote caster's skill command behind the swing it would otherwise cut.
// Presenting the owed hit at the moment of pre-emption is honest but has no
// animation behind it; the server itself sequences a cast after its own attack
// motion ends (SetCMD_Skill2OBJ -> CS_NEXT_STOP), only the packet is sent early.
// So the client holds the cast in m_CommandQueue until the hit frame presents the
// swing -- or until the swing stops being presentable: the defender dropped the
// event (its own sweep, death, despawn), or kOrphanedSwingGraceMs passed, after
// which the attacker-side sweep would be waiting on this very queue to empty.
// Skill commands only: move/stop are never held, so chase and repositioning are
// untouched, and each monster holds only its own cast.
static const DWORD kOwedSwingHoldMs = 3000; // == kOrphanedSwingGraceMs

bool
CObjCHAR::OwesConfirmedSwingHitFrame(DWORD now) {
    if (m_dwPendingCombatSwingEventId == 0 || m_iPendingCombatSwingDefenderIndex == 0) {
        return false;
    }
    if (m_bPendingCombatSwingProjectile && m_bPendingCombatSwingProjectileSpawned) {
        return false; // the bullet owns it; nothing to wait for on this motion
    }
    if ((now - m_dwPendingCombatSwingTime) >= kOwedSwingHoldMs) {
        return false;
    }
    CObjCHAR* pDefender = g_pObjMGR->Get_CharOBJ(m_iPendingCombatSwingDefenderIndex, false);
    return pDefender && pDefender->HasQueuedCombatDamageEvent(m_dwPendingCombatSwingEventId);
}

void
CObjCHAR::PresentPreemptedCombatSwing(const char* reason) {
    if (m_dwPendingCombatSwingEventId == 0 || m_iPendingCombatSwingDefenderIndex == 0) {
        return;
    }

    if (m_bPendingCombatSwingProjectile && m_bPendingCombatSwingProjectileSpawned) {
        LogString(LOG_DEBUG_,
            "CombatTrace pre-empted swing kept for spawned projectile: attacker %d defender %d event %u reason %s\n",
            this->Get_INDEX(),
            m_iPendingCombatSwingDefenderIndex,
            m_dwPendingCombatSwingEventId,
            reason ? reason : "");
        return;
    }

    // If the attack motion is still attached, its hit frame may yet consume the
    // swing on its own: the client applies a skill command as CS_NEXT_STOP, so the
    // running motion is not replaced on the spot. Measured on the same boss with
    // the first version of this hook: the hit frame (frame 10 of 37, 0.42 s) fired
    // right after the command and found an empty queue ("queued presentation
    // miss"). Leave the event where it is; the hit frame presents it in the normal
    // way, or Attack_END presents it the instant the motion is actually replaced
    // (Set_MOTION's prologue), whichever comes first.
    if (GetCombatSwingMotionOBJ()->m_bAttackSTART) {
        if (!m_bPreemptedSwingAwaitingMotionEnd) {
            LogString(LOG_DEBUG_,
                "CombatTrace pre-empted swing left to running attack motion: attacker %d defender %d event %u reason %s\n",
                this->Get_INDEX(),
                m_iPendingCombatSwingDefenderIndex,
                m_dwPendingCombatSwingEventId,
                reason ? reason : "");
        }
        m_bPreemptedSwingAwaitingMotionEnd = true;
        return;
    }

    const uint32_t eventId = m_dwPendingCombatSwingEventId;
    CObjCHAR* pDefender = g_pObjMGR->Get_CharOBJ(m_iPendingCombatSwingDefenderIndex, true);
    ClearPendingCombatSwingPresentation();

    if (!pDefender) {
        return;
    }

    pDefender->PresentQueuedCombatDamageEvent(eventId, this, reason);
}

// A skill used mid-attack, on the local avatar. The server finishes the swing it
// is in (its SetCMD_Skill2* goes to CS_NEXT_STOP) and only then casts; so does the
// client -- but the avatar's attack motion self-loops on the client's own clock, a
// little behind the server's, so when the client's current swing ends the server
// has often already started (and applied, at frame 0) one more. Nothing would
// ever animate that swing, and because the avatar's hit frames and bullets pop the
// target's queue oldest-first, every later hit then presented the event before it:
// one skill cast = one swing of permanent presentation lag. Measured on the Rot
// Tracker (2026-09-29, Scout): 1 s -> 6 s over a fight, the 8 s hard cap sweeping
// hits silently, and the kill shown 6 s after the monster died.
//
// So before the cast begins, play the owed swings: one attack motion each, whose
// hit frame or bullet pops one queued event like any other swing. "Owed" is the
// avatar's hit-frame/impact events still queued on the defender of its last
// confirmed swing, minus its bullets already flying at it. Bounded: at most
// kOwedSwingBeforeCastMax swings and kOwedSwingBeforeCastMs per skill command,
// only when the command replaced an attack, and never out of range, on a dead
// defender, or while the avatar is dying; past those bounds the cast goes ahead
// and anything left is handled as before. Presentation only -- the server's
// timing, damage and cast are untouched.
static const int kOwedSwingBeforeCastMax = 2;
static const DWORD kOwedSwingBeforeCastMs = 3000;

bool
CObjCHAR::IsPlayingOwedSwingBeforeCast() {
    if (this != (CObjCHAR*)g_pAVATAR || m_iOwedSwingsBeforeCast == 0 || m_bOwedSwingBeforeCastClosed) {
        return false;
    }
    if (m_bCastingSTART || !m_nToDoSkillIDX) {
        return false;
    }
    switch (this->Get_COMMAND()) {
        case CMD_SKILL2SELF:
        case CMD_SKILL2OBJ:
        case CMD_SKILL2POS:
            return true;
    }
    return false;
}

bool
CObjCHAR::PlayOwedSwingBeforeCast(int iSkillIDX) {
    if (this != (CObjCHAR*)g_pAVATAR) {
        return false;
    }

    // An owed swing played below has finished (the skill command only runs again
    // once CS_BIT_INT is clear). Stand it down the way ProcCMD_ATTACK's refusal
    // branch does: CS_STOP also clears CS_BIT_CHK -- a motion left on its last
    // frame with frame checking on re-fires every action point on the next tick,
    // i.e. a second arrow -- and Attack_END releases m_bAttackSTART, the trail and
    // the animation rate (and clears m_bOwedSwingMotionPlaying). The next swing or
    // the cast replaces the motion. Done before any early-out, so it also runs for
    // a newer skill command that arrived while the swing was playing.
    if (m_bOwedSwingMotionPlaying && !(this->Get_STATE() & CS_BIT_INT)) {
        this->Set_STATE(CS_STOP);
        this->Attack_END();
    }

    // Mounted combat is played by the cart / castle gear; left as it was.
    if (this->GetPetMode() >= 0 || m_bOwedSwingBeforeCastClosed) {
        return false;
    }

    // Only a cast that interrupted an attack can owe a swing.
    if (this->Get_BECOMMAND() != CMD_ATTACK) {
        return false;
    }

    if (m_dwPendingCombatSwingEventId == 0 || m_iPendingCombatSwingDefenderIndex == 0) {
        return false;
    }

    CObjCHAR* pDefender = g_pObjMGR->Get_CharOBJ(m_iPendingCombatSwingDefenderIndex, true);
    if (!pDefender) {
        return false;
    }

    // Only what had arrived when the skill command applied: the server finished its
    // swing before casting, so every owed swing is older than the command. The
    // cast's own damage event arrives while the owed swings are still playing;
    // counting it played one swing too many, which then took that event and pushed
    // every later hit back a swing (a Rot Tracker fight, 2026-09-29: "owed 2" after
    // a swing had just popped one, the cap reached three times, lag back to 4 s).
    const int iQueued =
        pDefender->CountFramePresentedDamageFrom(this->Get_INDEX(), m_dwOwedSwingArrivedBy);
    const int iInFlight = g_pBltMGR->CountLiveBullets(this->Get_INDEX(), pDefender->Get_INDEX());
    const int iOwed = iQueued - iInFlight;

    // Nothing owed. Checked every frame until the cast starts, so a swing whose
    // CombatSwing lands a little late is still caught -- unless swings were
    // already played, in which case this command is settled.
    if (iOwed <= 0) {
        if (m_iOwedSwingsBeforeCast > 0) {
            LogString(LOG_DEBUG_,
                "CombatTrace owed swings settled before cast: attacker %d defender %d skill %d swings %d\n",
                this->Get_INDEX(),
                pDefender->Get_INDEX(),
                iSkillIDX,
                m_iOwedSwingsBeforeCast);
            m_bOwedSwingBeforeCastClosed = true;
        }
        return false;
    }

    const DWORD dwNow = g_GameDATA.GetGameTime();
    const char* szGiveUp = NULL;
    if (m_iOwedSwingsBeforeCast >= kOwedSwingBeforeCastMax) {
        szGiveUp = "swing cap";
    } else if (m_dwOwedSwingBeforeCastSince != 0
        && (dwNow - m_dwOwedSwingBeforeCastSince) >= kOwedSwingBeforeCastMs) {
        szGiveUp = "time cap";
    } else if (this->Get_HP() <= DEAD_HP || m_bPendingAuthoritativeDeath) {
        szGiveUp = "avatar dying";
    } else if (pDefender->Get_HP() <= DEAD_HP) {
        szGiveUp = "defender dead";
    } else if (!this->IsInRANGE(pDefender, this->Get_AttackRange())) {
        szGiveUp = "defender out of range";
    }

    if (szGiveUp) {
        LogString(LOG_DEBUG_,
            "CombatTrace owed swing not played before cast: attacker %d defender %d skill %d owed %d queued %d in_flight %d swings %d reason %s\n",
            this->Get_INDEX(),
            pDefender->Get_INDEX(),
            iSkillIDX,
            iOwed,
            iQueued,
            iInFlight,
            m_iOwedSwingsBeforeCast,
            szGiveUp);
        m_bOwedSwingBeforeCastClosed = true;
        return false;
    }

    if (m_dwOwedSwingBeforeCastSince == 0) {
        m_dwOwedSwingBeforeCastSince = dwNow;
    }
    ++m_iOwedSwingsBeforeCast;

    // Start_ATTACK's steps, aimed at the defender explicitly: m_iServerTarget is
    // already the skill's target (or none, for a self skill), and the action
    // frames fire at m_iActiveObject. The motion plays once (repeat 1) and, being
    // CS_ATTACK (CS_BIT_INT), holds Proc() until it ends; the skill command then
    // runs again and asks here first.
    this->Set_ModelDIR(pDefender->m_PosCUR);
    this->Set_STATE(CS_ATTACK);
    this->Attack_START(pDefender);
    m_iActiveObject = pDefender->Get_INDEX();
    this->Set_MOTION(this->GetANI_Attack(), 0, this->Get_fAttackSPEED(), true, 1);
    m_bOwedSwingMotionPlaying = true;

    LogString(LOG_DEBUG_,
        "CombatTrace owed swing played before cast: attacker %d defender %d skill %d owed %d queued %d in_flight %d swing %d\n",
        this->Get_INDEX(),
        pDefender->Get_INDEX(),
        iSkillIDX,
        iOwed,
        iQueued,
        iInFlight,
        m_iOwedSwingsBeforeCast);
    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : Constructor
//--------------------------------------------------------------------------------

CObjCHAR::CObjCHAR(): m_EndurancePack(this), m_ChangeActionMode(this), m_ObjVibration(this, 200) {
#ifdef __VIRTUAL_SERVER
    m_pRegenPOINT = NULL;
    m_pRegenListNODE = NULL;
#endif

    m_fScale = 1.0f;

    m_fHeightOfGround = 0.0f;
    m_hNodeMODEL = NULL;
    m_bReportedNoModelNODE = false;

    m_ppBoneEFFECT = NULL;
    m_hR_TRAIL = m_hL_TRAIL = NULL;

    for (short nP = 0; nP < MAX_BODY_PART; nP++) {
        m_phPartVIS[nP] = NULL;
        m_pppEFFECT[nP] = NULL;
        m_nEffectPointCNT[nP] = 0;
    }

    m_bProcEffectedSkill = false;
    m_iEffectedSkillIndex = 0;
    m_EffectedSkillList.clear();

    m_fAltitude = 0.0;

    m_iHP = 1;
    m_iMP = 1;
    m_iMaxHP = 1;
    m_iMaxMP = 1;

    m_dwLastRecoveryUpdateTime = g_GameDATA.GetGameTime();
    m_dwElapsedTime = 0;
    m_dwFrameElapsedTime = 0;

    m_bDead = false;

    m_pChangeVisibility = NULL;
    m_bStopDead = false;

    m_bIsVisible = true;

    m_hNodeGround = NULL;

    m_pCollision = new CObjCHAR_Collision; /// will be deleted in DeletCHAR()

    memset(&m_SummonMob, 0, sizeof(gsv_MOB_CHAR));
    m_bHaveSummonedMob = false; /// 소환해야될 몹이 있는가?

    m_bUseResetPosZ = false;
    m_fResetPosZ = 0;
    m_fModelSPEED = 0;

    m_iLastCastingSkill = 0;

    m_dwClanID = 0;
    m_wClanMarkBack = 0;
    m_wClanMarkCenter = 0;

    m_bFrameING = 0;
    m_ClanMarkUserDefined = 0;

    m_ReviseHP = 0;
    m_ReviseMP = 0;
    m_iAuthoritativeHP = 0;
    m_bHasAuthoritativeHP = false;
    m_dwHeldDrainHealSeq = 0;
    m_dwHeldDrainHealTime = 0;
    m_dwLastAuthoritativeDamageSeq = 0;
    m_dwLastAuthoritativeSyncSeq = 0;
    m_dwLastPresentedDamageEventId = 0;
    m_dwLastPresentedDamageSeq = 0;
    m_iPendingCombatHPCorrection = 0;
    m_bPendingAuthoritativeDeath = false;
    m_dwPendingAuthoritativeDeathTime = 0;
    m_dwPendingLethalSkillPayloadTime = 0;
    m_iPendingLethalSkillPayloadCaster = 0;
    m_iQueuedSkillStarts = 0;
    m_dwPendingCombatSwingEventId = 0;
    m_iPendingCombatSwingDefenderIndex = 0;
    m_bPendingCombatSwingProjectile = false;
    m_bPendingCombatSwingProjectileSpawned = false;
    m_dwPendingCombatSwingTime = 0;
    m_bPreemptedSwingAwaitingMotionEnd = false;
    m_bOwedHitReaction = false;
    m_iOwedSwingsBeforeCast = 0;
    m_dwOwedSwingBeforeCastSince = 0;
    m_bOwedSwingBeforeCastClosed = false;
    m_dwOwedSwingArrivedBy = 0;
    m_bOwedSwingMotionPlaying = false;
    m_wTracedCommand = 0xFFFF;
    m_vTracedPos = D3DXVECTOR3(0.0f, 0.0f, 0.0f);
    m_bTracedPosValid = false;
    m_bQueueGateBypass = false;
    m_iPendingMountedAttackTarget = 0;
    m_dwPendingMountedAttackTime = 0;

    //-------------------------------------------------------------------------------
    //조성현
    m_bDisguise = false;

    //--------------------------------------------------------------------------------
    ///박지호
    //카트 변수들 초기화
    m_iPetType = -1;
    m_pObjCART = NULL;
    m_pRideUser = NULL;

    m_bUseCartSkill = FALSE;
    m_IsRideUser = FALSE;

    m_saveSpeed = 0.0f;

    m_iPetType = -1;
    m_iRideIDX = 0;
    m_skCartIDX = 0;

    //아로아 상태변수 초기화
    m_IsAroa = 0;
    m_IsCartVA = 0;
    //--------------------------------------------------------------------------------
    m_AruaAddMoveSpeed = 0;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : Destructor
//--------------------------------------------------------------------------------

CObjCHAR::~CObjCHAR() {
    // 엔진에 등록된 HNODE들 삭제.
    this->DeleteCHAR();

    ClearExternalEffect();
    m_EndurancePack.ClearEntityPack();
    SAFE_DELETE(m_pCollision);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 회복을 위한 타이머 리셋
//--------------------------------------------------------------------------------
void
CObjCHAR::ClearTimer() {
    m_dwLastRecoveryUpdateTime = g_GameDATA.GetGameTime();
    m_dwElapsedTime = 0;
    m_dwFrameElapsedTime = 0;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 죽거나, 파괴시에 모든 내부의 리스트 정리
//--------------------------------------------------------------------------------

void
CObjCHAR::ClearAllEntityList() {
    /// proc all effect of skill
    ProcEffectedSkill();

    /// clear all damage list
    ClearAllDamage();

    /// drop field item list
    DropFieldItemFromList();

    /// clear all command
    ClearAllCommand();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 외부에서 등록시킨 이펙트 리스트들 정리
//--------------------------------------------------------------------------------

void
CObjCHAR::ClearExternalEffect() {
    classDLLNODE<CEffect*>* pNode;
    pNode = m_ExternalEffectLIST.GetHeadNode();
    while (pNode) {
        /// 이펙트만 지우고 이펙트의 부모처리는 안한다. 왜냐? 내가 부모니까..
        g_pEffectLIST->Del_EFFECT(pNode->DATA, false);

        m_ExternalEffectLIST.DeleteNFree(pNode);
        pNode = m_ExternalEffectLIST.GetHeadNode();
    }

    m_ExternalEffectLIST.ClearList();

    DeleteWeatherEffect();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param CEffect* pEffect 지울 이펙트
/// @brief  : 외부 이펙트 등록
//--------------------------------------------------------------------------------

void
CObjCHAR::AddExternalEffect(CEffect* pEffect) {
    m_ExternalEffectLIST.AllocNAppend(pEffect);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CEffect* pEffect 지울 이펙트
/// @brief  : 외부에서 등록된 이펙트 지움
//--------------------------------------------------------------------------------

void
CObjCHAR::DeleteExternalEffect(CEffect* pEffect) {
    if (pEffect == NULL)
        return;

    classDLLNODE<CEffect*>* pNode;
    pNode = m_ExternalEffectLIST.GetHeadNode();
    while (pNode) {
        if (pNode->DATA == pEffect) {
            m_ExternalEffectLIST.DeleteNFree(pNode);
            return;
        }
        pNode = m_ExternalEffectLIST.GetNextNode(pNode);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  D3DVECTOR &PosSCR 얻어올 스크린좌표( 아웃풋 )
/// @brief  : 현재 캐릭터 위치의 스크린 좌표를 얻어옴
//--------------------------------------------------------------------------------

void
CObjCHAR::GetScreenPOS(D3DVECTOR& PosSCR) {
    // 모델의 좌표에 키를 더한 위치를 이름출력 위치로 설정
    float fOverheadZ = GetOverheadZ();
    ::worldToScreen(m_PosCUR.x, m_PosCUR.y, fOverheadZ, &PosSCR.x, &PosSCR.y, &PosSCR.z);

    AdjustLabelForModelSize(fOverheadZ, PosSCR);

    StabilizeLabelPOS(PosSCR);
}

/// The anchor is one point above the model's origin, at its full height. Two things
/// follow from the model having a size around that point (Goblin Guardian's antlers):
///
/// - Height on screen. When the camera is lower than the top of a tall monster, the
///   top of its near side projects higher on screen than the anchor, so horns or a
///   head in front came up through the name and bar. The label is lifted to where
///   the top of the near side projects, when that is higher. A camera above the
///   model's top (every player, most monsters) sees no change.
/// - Depth. Overhead labels (name, HP bar, bubble, shop sign) are sprites drawn
///   depth-tested against the scene (init_sprite_state turns z test on). The depth
///   is taken from the anchor moved toward the camera by the model's size, so the
///   monster's own body never covers its label while a wall or a hill between the
///   camera and the monster still does.
///
/// x stays the anchor's.
void
CObjCHAR::AdjustLabelForModelSize(float fOverheadZ, D3DVECTOR& PosSCR) {
    /// Stay this far from the eye: the avatar camera's near plane is 1 m.
    const float kNearMarginCm = 150.0f;

    if (!m_hNodeMODEL || !g_pCamera)
        return;

    float fEye[3];
    if (!::getCameraEye(g_pCamera->GetZHANDLE(), fEye))
        return;

    /// Horizontal half extent of the model's box (cm), floored at half its
    /// height in case the box is missing or unscaled.
    float fSize = ::getVisibleRadius(m_hNodeMODEL, 0);
    if (fSize < m_fStature * 0.5f)
        fSize = m_fStature * 0.5f;
    if (fSize <= 0.0f)
        return;

    float fDX = fEye[0] - m_PosCUR.x;
    float fDY = fEye[1] - m_PosCUR.y;
    float fDZ = fEye[2] - fOverheadZ;

    float fX, fY, fZ;

    /// Lift: the top of the near side, at the anchor's height.
    float fHorz = sqrtf(fDX * fDX + fDY * fDY);
    if (fDZ < 0.0f && fHorz > kNearMarginCm) {
        float fReach = fSize;
        if (fReach > fHorz - kNearMarginCm)
            fReach = fHorz - kNearMarginCm;
        float fScale = fReach / fHorz;
        ::worldToScreen(m_PosCUR.x + fDX * fScale,
            m_PosCUR.y + fDY * fScale,
            fOverheadZ,
            &fX,
            &fY,
            &fZ);
        if (fY < PosSCR.y)
            PosSCR.y = fY;
    }

    /// Depth: the anchor pulled toward the eye.
    float fDist = sqrtf(fDX * fDX + fDY * fDY + fDZ * fDZ);
    if (fDist <= kNearMarginCm)
        return;

    float fPull = fSize;
    if (fPull > fDist - kNearMarginCm)
        fPull = fDist - kNearMarginCm;

    float fScale = fPull / fDist;
    ::worldToScreen(m_PosCUR.x + fDX * fScale,
        m_PosCUR.y + fDY * fScale,
        fOverheadZ + fDZ * fScale,
        &fX,
        &fY,
        &fZ);

    if (fZ < 0.0f)
        fZ = 0.0f;
    if (fZ < PosSCR.z)
        PosSCR.z = fZ;
}

/// NPC의 경우 STB에 강제로 높이가 들어가 있으면 그 높이를 사용한다.
/// The STB height (LIST_NPC col 42, absolute cm) may only lift the anchor above the
/// measured model, never pull it inside: it ignores NPC_SCALE, so a scaled-up row
/// (Evil Fairy 270 at scale 200, Hebarn 550 at 150, Mega Drake 100 at 400) drew its
/// name and HP bar in the monster's chest. Rows set *above* the model -- flyers that
/// hover through animation, which the bind-pose height cannot see -- are unchanged.
/// The damage digits share this anchor: they used Get_CurPOS().z + m_fStature, which
/// ignored both col 42 and the model's altitude, so flyers took their hits mid-body.
float
CObjCHAR::GetOverheadZ() {
    float fStature = m_fStature;
    if (IsNPC()) {
        float fStbHeight = (float)NPC_HEIGHT(m_nCharIdx);
        if (fStature < fStbHeight)
            fStature = fStbHeight;
    }

    float fBaseZ = m_hNodeMODEL ? ::getPositionZ(m_hNodeMODEL) : m_PosCUR.z;
    return fBaseZ + fStature;
}

/// worldToScreen floors to whole pixels so text stays sharp, but the follow camera
/// keeps easing for a second or two after the player stops, and every time the
/// exact position crosses a pixel boundary the floor flips between two values:
/// names, clan rows, shop signs and bubbles visibly shake on the spot. Hold the
/// last returned pixel and move only when the position has really moved past it,
/// trailing by one pixel; a back-and-forth between two neighbouring pixels then
/// never shows. Every overhead piece starts from here, so they stay in step.
void
CObjCHAR::StabilizeLabelPOS(D3DVECTOR& PosSCR) {
    /// An anchor older than this belongs to an earlier sighting (off screen,
    /// hidden, warped): take the new position as is.
    const DWORD kLabelHoldExpireMs = 200;

    DWORD dwNow = g_GameDATA.GetGameTime();
    if (!m_bLabelScrValid || dwNow - m_dwLabelScrTime > kLabelHoldExpireMs) {
        m_fLabelScrX = PosSCR.x;
        m_fLabelScrY = PosSCR.y;
        m_bLabelScrValid = true;
    } else {
        float fDX = PosSCR.x - m_fLabelScrX;
        if (fDX > 1.0f)
            m_fLabelScrX = PosSCR.x - 1.0f;
        else if (fDX < -1.0f)
            m_fLabelScrX = PosSCR.x + 1.0f;

        float fDY = PosSCR.y - m_fLabelScrY;
        if (fDY > 1.0f)
            m_fLabelScrY = PosSCR.y - 1.0f;
        else if (fDY < -1.0f)
            m_fLabelScrY = PosSCR.y + 1.0f;
    }
    m_dwLabelScrTime = dwNow;

    PosSCR.x = m_fLabelScrX;
    PosSCR.y = m_fLabelScrY;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  HNODE hLinkNODE 링크할 대상의 노드 핸들
/// @param  short nDummyIDX 링크할 더미 인덱스
/// @brief  : 입력받은 노드를 입력받은 더미인덱스에 해당하는 더미에 링크시킨다.
//--------------------------------------------------------------------------------

int
ResolveDummyIDX(HNODE hModel, int nDummyIDX, int nCharNO) {
    if (!hModel)
        return -1;

    int iDummyCnt = ::getNumDummies(hModel);
    if (iDummyCnt <= 0)
        return -1;

    if (nDummyIDX >= 0 && nDummyIDX < iDummyCnt)
        return nDummyIDX;

    static std::set<std::pair<int, int>> s_Reported;
    if (s_Reported.insert(std::make_pair(nCharNO, nDummyIDX)).second) {
        LOG_WARN("Dummy index {} requested on char_no {} which has only {} dummies; "
                 "linked to last dummy {} instead",
            nDummyIDX,
            nCharNO,
            iDummyCnt,
            iDummyCnt - 1);
    }

    return iDummyCnt - 1;
}

bool
CObjCHAR::LinkDummy(HNODE hLinkNODE, short nDummyIDX) {
    int iDummyIDX = ResolveDummyIDX(m_hNodeMODEL, nDummyIDX, Get_CharNO());
    if (iDummyIDX < 0)
        return false;

    return (0 != ::linkDummy(m_hNodeMODEL, hLinkNODE, iDummyIDX));
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  HNODE hLinkNODE 링크할 대상의 노드 핸들
/// @brief  : 입력받은 노드를 마지막 더미에 링크 시킴
//--------------------------------------------------------------------------------

bool
CObjCHAR::Link2LastDummy(HNODE hLinkNODE) {
    /*
        int iDummyCnt = ::getNumDummies( m_hNodeMODEL );
        // 마지막 더미에...
        if ( iDummyCnt > 0 )
            m_iLastDummyIDX = iDummyCnt - 1;
    */
    return (0 != ::linkDummy(m_hNodeMODEL, hLinkNODE, m_iLastDummyIDX));
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 현재 캐릭터를 씬에 넣는다. ( 모든 하위 오브젝트 포함 )
//--------------------------------------------------------------------------------

void
CObjCHAR::InsertToScene(void) {
    if (m_bIsVisible || !m_hNodeMODEL || !m_pCharMODEL)
        return;

    m_bIsVisible = true;

    ::insertToScene(m_hNodeMODEL); // CObjCHAR::InsertToScene

    //----------------------------------------------------------------------------------------------------
    /// @brief CHILD의InsertToScene제거
    //----------------------------------------------------------------------------------------------------
    // for (short nP=0; nP<MAX_BODY_PART; nP++)
    //{
    //	CMODEL<CCharPART> *pCharPART = m_pCharMODEL->GetCharPART( nP );

    //	if ( pCharPART  )
    //	{
    //		short nI;

    //		if ( m_pppEFFECT[ nP ] )
    //		{
    //			for (nI=0; nI<pCharPART->m_nDummyPointCNT; nI++)
    //			{
    //				if ( m_pppEFFECT[ nP ][ nI ] )
    //				{
    //					m_pppEFFECT[ nP ][ nI ]->InsertToScene ();
    //				}
    //			}
    //		}

    //		for (nI=0; nI<pCharPART->m_nPartCNT; nI++)
    //		{
    //			if ( m_phPartVIS[ nP ][ nI ] )
    //			{
    //				::insertToScene( m_phPartVIS[ nP ][ nI ] );		// CObjCHAR::InsertToScene
    //			}
    //		}
    //	}
    //}

    //
    //// 뼈대 효과.
    // if ( m_ppBoneEFFECT )
    //{
    //	for (nP=0; nP<m_pCharMODEL->GetBoneEffectCNT(); nP++)
    //		m_ppBoneEFFECT[ nP ]->InsertToScene ();
    //}

    //// 검잔상 효과.
    // for (nP=0; nP<2; nP++)
    //{
    //	if ( m_hTRAIL[ nP ] )
    //		::insertToScene( m_hTRAIL[ nP ] );
    //}
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  bool bIncludeEFFECT 이펙트가 포함되었는가?
/// @brief  : 씬에서 제거한다. ( 하위 오브젝트 포함 )
//--------------------------------------------------------------------------------

void
CObjCHAR::RemoveFromScene(bool bIncludeEFFECT) {
    if (!m_bIsVisible)
        return;

    m_bIsVisible = false;
    ::removeFromScene(m_hNodeMODEL); // CObjCHAR::RemoveFromScene

    //----------------------------------------------------------------------------------------------------
    /// @brief CHILD의removeFromScene제거
    //----------------------------------------------------------------------------------------------------
    // for (short nP=0; nP<MAX_BODY_PART; nP++)
    //{
    //	CMODEL<CCharPART> *pCharPART = m_pCharMODEL->GetCharPART( nP );

    //	if ( pCharPART  )
    //	{
    //		short nI;
    //		if ( bIncludeEFFECT && m_pppEFFECT[ nP ] )
    //		{
    //			for (nI=0; nI<pCharPART->m_nDummyPointCNT; nI++)
    //				if ( m_pppEFFECT[ nP ][ nI ] ) {
    //					m_pppEFFECT[ nP ][ nI ]->RemoveFromScene ();
    //				}
    //		}

    //		for (nI=0; nI<pCharPART->m_nPartCNT; nI++) {
    //			if ( m_phPartVIS[ nP ][ nI ] ) {
    //				::removeFromScene( m_phPartVIS[ nP ][ nI ] );	// CObjCHAR::RemoveFromScene
    //			}
    //		}
    //	}
    //}

    // if ( bIncludeEFFECT )
    //{
    //	// 뼈대 효과.
    //	if ( m_ppBoneEFFECT )
    //	{
    //		for (nP=0; nP<m_pCharMODEL->GetBoneEffectCNT(); nP++)
    //		{
    //			if( m_ppBoneEFFECT[ nP ] )
    //				m_ppBoneEFFECT[ nP ]->RemoveFromScene ();
    //		}
    //	}

    //	for (nP=0; nP<2; nP++) {
    //		if ( m_hTRAIL[ nP ] )
    //			::removeFromScene( m_hTRAIL[ nP ] );
    //	}
    //}
}

/*override*/ D3DXVECTOR3&
CObjCHAR::Get_CurPOS() {
    m_PosCUR.z = ::getPositionZ(m_hNodeMODEL);

    return m_PosCUR;
}

/*override*/ void
CObjCHAR::SetEffectedSkillFlag(bool bResult) {
    m_bProcEffectedSkill = bResult;
}

/*override*/ bool
CObjCHAR::bCanActionActiveSkill() {
    return m_bProcEffectedSkill;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CEffect *pEffect 링크할 이펙트
/// @param  short nPartIDX	 링크할 캐릭터 파트
/// @param  short nPointIDX  링크할 캐릭터 파트의 포인터 인덱스
/// @brief  : 이펙트를 캐릭터의 특정 파트에 속한 특정 포인터오브젝트에 링크한다.
//--------------------------------------------------------------------------------

bool
CObjCHAR::LinkEffectToPOINT(CEffect* pEffect, short nPartIDX, short nPointIDX) {
    CMODEL<CCharPART>* pCharPART;
    pCharPART = m_pCharMODEL->GetCharPART(nPartIDX);

    if (pCharPART && (!pCharPART->m_pDummyPoints || nPointIDX >= pCharPART->m_nDummyPointCNT)) {
        _ASSERT(FALSE);

        return false;
    }

    pEffect->Transform(pCharPART->m_pDummyPoints[nPointIDX].m_Transform);
    pEffect->LinkNODE(m_phPartVIS[nPartIDX][pCharPART->m_pDummyPoints[nPointIDX].m_nParent]);

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CEffect *pEffect 링크할 이펙트
/// @param  int iPointNO  링크할 더미 포인터 인덱스
/// @brief  : 이펙트를 캐릭터의 특정 더미에 링크
//--------------------------------------------------------------------------------

bool
CObjCHAR::LinkEffectToDUMMY(CEffect* pEffect, short nDummyIDX) {
    int iDummyIDX = ResolveDummyIDX(m_hNodeMODEL, nDummyIDX, Get_CharNO());
    if (iDummyIDX < 0)
        return false;

    pEffect->LinkDUMMY(this->GetZMODEL(), iDummyIDX);

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CMODEL<CCharPART> *pCharPART 캐릭터의 특정파트( 오른손이나, 왼손 무기가 되겠지? )
/// @param  nPartIDX 바디 파트 인덱스( 오른손 무기, 왼손무기 의 인덱스만 들어와야된다 )
/// @param  bool bLinkBONE		본에 링크 할것인가?
/// @param  int iColorNO		검잔상 칼라 번호
/// @param  int iDuration		지속시간?
/// @param  int iBaseDummyIDX	오른손, 왼손 구분을 위한 베이스 본 인덱스
/// @brief  : 양손에 무기를 들수 있으므로 두개설정 가능하다.
//--------------------------------------------------------------------------------

void
CObjCHAR::LoadTRAIL(CMODEL<CCharPART>* pCharPART,
    short nPartIDX,
    bool bLinkBONE,
    int iColorNO,
    int iDuration,
    int iBaseDummyIDX) {
    if (pCharPART->m_nDummyPointCNT < 3)
        return;

    short nTrailIDX = nPartIDX - BODY_PART_WEAPON_R;
    _ASSERT(nTrailIDX >= 0 && nTrailIDX < 2);

    m_hTRAIL[nTrailIDX] = ::loadTrail(NULL, // ZSTRING pName,
        10, // float fDistancePerPoint,
        iDuration, // int iDurationInMilliSecond,
        1, // int bUseCurve,
        g_GameDATA.m_TrailTexture.Get(), // ZSTRING pTexturePath,
        g_dwCOLOR[iColorNO], // D3DCOLOR,
        // 0, 0, 0,								// float fSP_X, float fSP_Y, float fSP_Z,
        pCharPART->m_pDummyPoints[0 + iBaseDummyIDX].m_Transform,
        // 0, 0, 100 );							// float fEP_X, float fEP_Y, float fEP_Z );
        pCharPART->m_pDummyPoints[1 + iBaseDummyIDX].m_Transform);

    if (m_hTRAIL[nTrailIDX]) {
        ::controlTrail(m_hTRAIL[nTrailIDX], 0); // stop !!

        //----------------------------------------------------------------------------------------------------
        /// @brief CHILD의InsertToScene제거
        //----------------------------------------------------------------------------------------------------
        // if ( m_bIsVisible )		// 현재 보이면..
        //	::insertToScene( m_hTRAIL[ nTrailIDX ] );
    }

    if (bLinkBONE) {
        ::linkDummy(m_hNodeMODEL, m_hTRAIL[nTrailIDX], nTrailIDX + DUMMY_IDX_R_HAND);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  nPartIDX 바디 파트 인덱스( 오른손 무기, 왼손무기 의 인덱스만 들어와야된다 )
/// @brief  : 검잔상 해제
//--------------------------------------------------------------------------------

void
CObjCHAR::UnloadTRAIL(short nPartIDX) {
    short nTrailIDX = nPartIDX - BODY_PART_WEAPON_R;

    _ASSERT(nTrailIDX >= 0 && nTrailIDX < 2);

    if (m_hTRAIL[nTrailIDX]) {
        ::controlTrail(m_hTRAIL[nTrailIDX], 0); // stop !!
        ::unlinkNode(m_hTRAIL[nTrailIDX]);
        ::unloadTrail(m_hTRAIL[nTrailIDX]);
        m_hTRAIL[nTrailIDX] = NULL;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 캐릭터에 붙는 효과( 모델제작상 캐릭터 툴에서 제작된)를 링크
//--------------------------------------------------------------------------------

void
CObjCHAR::Link_EFFECT(void) {
    short nP;

    for (nP = 0; nP < MAX_BODY_PART; nP++) {
        if (NULL == m_pppEFFECT[nP])
            continue;

        CMODEL<CCharPART>* pCharPART = m_pCharMODEL->GetCharPART(nP);
        _ASSERT(pCharPART);

        for (short nI = 0; nI < pCharPART->m_nDummyPointCNT; nI++) {
            if (NULL != m_pppEFFECT[nP][nI])
                m_pppEFFECT[nP][nI]->LinkNODE(
                    m_phPartVIS[nP][pCharPART->m_pDummyPoints[nI].m_nParent]);
        }
    }

    for (nP = 0; nP < 2; nP++) {
        if (m_hTRAIL[nP]) {
            ::linkDummy(m_hNodeMODEL, m_hTRAIL[nP], nP + DUMMY_IDX_R_HAND);
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 캐릭터에 붙는 효과( 모델제작상 캐릭터 툴에서 제작된)를 언 링크
//--------------------------------------------------------------------------------

void
CObjCHAR::Unlink_EFFECT(void) {
    short nP;

    for (nP = 0; nP < 2; nP++) {
        if (m_hTRAIL[nP]) {
            ::unlinkNode(m_hTRAIL[nP]);
        }
    }
    for (nP = 0; nP < MAX_BODY_PART; nP++) {
        if (NULL == m_pppEFFECT[nP])
            continue;

        // 아이템이 바뀌면서 이펙트가 먼저 생성된다.
        // set part model이 호출되기전에 pCharPART가 바뀐 아이템으로
        // 설정되지 않아 뻑~
        for (short nI = 0; nI < m_nEffectPointCNT[nI]; nI++) {
            if (NULL != m_pppEFFECT[nP][nI])
                m_pppEFFECT[nP][nI]->UnlinkNODE();
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CMODEL<CCharPART> *pCharPART 이펙트를 추가할 캐릭터의 파트
/// @param  short nPartIDX	   파트 인덱스
/// @param  short nPointIDX	   파트의 포인터 인덱스
/// @param  t_HASHKEY HashEffectFILE  이펙트파일의 해쉬키
/// @param  bool bLinkNODE			  링크할것인가?
/// @brief  : 캐릭터에 붙는 효과( 모델제작상 캐릭터 툴에서 제작된)를 추가
///	@bug    : 04/4/28 g_pEffectLIST->Add_EFFECT(.., false ) 였는데.. g_pEffectLIST->Del_EFFECT 로
///삭제를 의뢰했다..
/// @bug    : 04/4/28 링크할때 Rotation은 안하네?
//--------------------------------------------------------------------------------

void
CObjCHAR::Add_EFFECT(CMODEL<CCharPART>* pCharPART,
    short nPartIDX,
    short nPointIDX,
    t_HASHKEY HashEffectFILE,
    bool bLinkNODE) {
    if (NULL == pCharPART)
        return;

    if (nPointIDX >= pCharPART->m_nDummyPointCNT)
        return;

    if (m_pppEFFECT[nPartIDX]) {
        // 기존 포인트의 효과 삭제...
        /// g_pEffectLIST->Del_EFFECT( m_pppEFFECT[ nPartIDX ][ nPointIDX ] );
        SAFE_DELETE(m_pppEFFECT[nPartIDX][nPointIDX]);
        m_pppEFFECT[nPartIDX][nPointIDX] = NULL;
    } else {
        m_nEffectPointCNT[nPartIDX] = pCharPART->m_nDummyPointCNT;
        m_pppEFFECT[nPartIDX] = new CEffect*[pCharPART->m_nDummyPointCNT];
        for (short nI = 0; nI < pCharPART->m_nDummyPointCNT; nI++)
            m_pppEFFECT[nPartIDX][nI] = NULL;
    }

    m_pppEFFECT[nPartIDX][nPointIDX] = g_pEffectLIST->Add_EFFECT(HashEffectFILE);
    if (m_pppEFFECT[nPartIDX][nPointIDX]) {
#ifdef _DEBUG
        if (!pCharPART->m_pDummyPoints || nPointIDX >= pCharPART->m_nDummyPointCNT) {
            _ASSERT(FALSE);
        }
#endif

        m_pppEFFECT[nPartIDX][nPointIDX]->Transform(
            pCharPART->m_pDummyPoints[nPointIDX].m_Transform);

        if (m_bIsVisible)
            m_pppEFFECT[nPartIDX][nPointIDX]->InsertToScene();

        if (bLinkNODE && m_phPartVIS[nPartIDX])
            m_pppEFFECT[nPartIDX][nPointIDX]->LinkNODE(
                m_phPartVIS[nPartIDX][pCharPART->m_pDummyPoints[nPointIDX].m_nParent]);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  short nPartIDX	   파트 인덱스
/// @param  short nPointIDX	   파트의 포인터 인덱스
/// @param  t_HASHKEY HashEffectFILE  이펙트파일의 해쉬키
/// @brief  : 캐릭터에 붙는 효과( 모델제작상 캐릭터 툴에서 제작된)를 추가
///	@bug    : 내부에서 Add_EFFECT( CMODEL<CCharPART> *pCharPART, short nPartIDX, short nPointIDX,
/// t_HASHKEY HashEffectFILE, bool bLinkNODE ) 함수 호출
//--------------------------------------------------------------------------------

void
CObjCHAR::Add_EFFECT(short nPartIDX, short nPointIDX, t_HASHKEY HashEffectFILE) {
    CMODEL<CCharPART>* pCharPART;
    pCharPART = m_pCharMODEL->GetCharPART(nPartIDX);
    this->Add_EFFECT(pCharPART, nPartIDX, nPointIDX, HashEffectFILE);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  short nPartIDX	   파트 인덱스
/// @brief  : 캐릭터에 붙는 효과( 모델제작상 캐릭터 툴에서 제작된)를 삭제
///	@bug    : /// @Bug AddEffect( .. , false ) 버그..
//--------------------------------------------------------------------------------

void
CObjCHAR::Del_EFFECT(short nPartIDX) {
    CMODEL<CCharPART>* pCharPART;
    /// NULL on an object whose Create() failed -- DeleteCHAR calls this for every
    /// body part, including on the destructor pass. The array below still has to
    /// be freed in that case; only the per-dummy walk needs the model.
    pCharPART = m_pCharMODEL ? m_pCharMODEL->GetCharPART(nPartIDX) : NULL;
    if (pCharPART) {
        if (m_pppEFFECT[nPartIDX]) {
            for (short nT = 0; nT < pCharPART->m_nDummyPointCNT; nT++) {
                /// g_pEffectLIST->Del_EFFECT( m_pppEFFECT[ nPartIDX ][ nT ] );
                if (m_pppEFFECT[nPartIDX][nT]) {
                    // Unregister before the delete: the budget holds raw CEffect*
                    // and would otherwise keep a dangling record for every item
                    // swap. A no-op for effects that were never registered, so
                    // it is safe on the weapon path too.
                    CBoneEffectBudget::Instance().Unregister(m_pppEFFECT[nPartIDX][nT]);
                    delete m_pppEFFECT[nPartIDX][nT];
                    m_pppEFFECT[nPartIDX][nT] = NULL;
                }
                m_pppEFFECT[nPartIDX][nT] = NULL;
            }
        }
    }

    SAFE_DELETE_ARRAY(m_pppEFFECT[nPartIDX]);

    switch (nPartIDX) {
        case BODY_PART_WEAPON_R:
        case BODY_PART_WEAPON_L:
            this->UnloadTRAIL(nPartIDX);
            break;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  short nPartIDX	   파트 인덱스
/// @param  short nItemNo	   파트의 아이템 인덱스
/// @param  bool bLinkNODE	   링크할꺼냐?
/// @brief  : 캐릭터에 붙는 효과를 생성
///				무기의 잔상, 또한 특별한 옵션에 의해 무기또는 특정 부위에 효과를 붙여야할때..
//--------------------------------------------------------------------------------

void
CObjCHAR::New_EFFECT(short nPartIdx, short nItemNo, bool bLinkNODE) {
    // 아이템에 붙은 기본 효과 삭제.
    this->Del_EFFECT(nPartIdx);

    CMODEL<CCharPART>* pCharPART = g_DATA.Get_CharPartMODEL(nPartIdx,
        nItemNo,
        this->IsFemale()); // m_pMD_CharPART[ nPartIdx ]->GetMODEL( nItemNo );
    if (NULL == pCharPART)
        return;

    short nEffectIDX = 0;
    switch (nPartIdx) {
        case BODY_PART_WEAPON_R: {
            nEffectIDX = WEAPON_DEFAULT_EFFECT(nItemNo);

            if (EFFECT_TRAIL_NORMAL(nEffectIDX)) {
                this->LoadTRAIL(pCharPART,
                    BODY_PART_WEAPON_R,
                    bLinkNODE,
                    EFFECT_TRAIL_NORMAL(nEffectIDX),
                    EFFECT_TRAIL_DURATION(nEffectIDX));

                /// 양손 이도류 무기일경우..
                if ((pCharPART->m_nDummyPointCNT > 2)
                    && ((WEAPON_TYPE(nItemNo) == 251) || (WEAPON_TYPE(nItemNo) == 252)))
                    this->LoadTRAIL(pCharPART,
                        BODY_PART_WEAPON_L,
                        bLinkNODE,
                        EFFECT_TRAIL_NORMAL(nEffectIDX),
                        EFFECT_TRAIL_DURATION(nEffectIDX),
                        2);
            }
        } break;
        case BODY_PART_WEAPON_L:
            // nEffectIDX = SUBWPN_DEFAULT_EFFECT( nItemNo );
            if (EFFECT_TRAIL_NORMAL(nEffectIDX)) {
                this->LoadTRAIL(pCharPART,
                    BODY_PART_WEAPON_L,
                    bLinkNODE,
                    EFFECT_TRAIL_NORMAL(nEffectIDX),
                    EFFECT_TRAIL_DURATION(nEffectIDX));
            }
            break;
        default:
            // Everything that is not a weapon takes its effect from the model
            // itself rather than from the item tables.
            this->New_ModelDummyEFFECT(pCharPART, nPartIdx, bLinkNODE);
            return;
    }

    if (nEffectIDX) {
        t_HASHKEY EffectHASH;
        for (short nP = 0; nP < EFFECT_POINT_CNT; nP++) {
            EffectHASH = g_pEffectLIST->Get_IndexHashKEY(EFFECT_POINT(nEffectIDX, nP));
            if (EffectHASH)
                this->Add_EFFECT(pCharPART, nPartIdx, nP, EffectHASH, bLinkNODE);
        }
    }

    // A weapon's own dummy points may carry an effect too (a spinning piece of
    // a custom weapon, import-glb-weapon.py --spin). Retail weapon dummies are
    // trail and gem anchors with no effect key, so this changes nothing for
    // them; a point that does name an effect takes that slot over from the
    // item-table effect above (Add_EFFECT replaces an occupied slot).
    this->New_ModelDummyEFFECT(pCharPART, nPartIdx, bLinkNODE);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CMODEL<CCharPART> *pCharPART 해당 파트의 모델
/// @param  short nPartIdx  파트 인덱스
/// @param  bool bLinkNODE  링크할꺼냐?
/// @brief  : 모델의 더미포인트에 붙은 효과를 생성( 예: 날개의 파티클 )
//--------------------------------------------------------------------------------

void
CObjCHAR::New_ModelDummyEFFECT(CMODEL<CCharPART>* pCharPART, short nPartIdx, bool bLinkNODE) {
    // A ZSC dummy point carries an effect key, and CMODEL<CCharPART>::Load has
    // always read it into m_uiEftKEY -- but on the avatar side nothing ever
    // consumed it. The only consumer in the tree is CObjFIXED (braziers and the
    // like); the character equivalent, CCharPartEffect::CreatePartEffect, was
    // commented out in its entirety by the original team. Retail data never
    // needed it: LIST_WEAPON.ZSC has 2074 dummy points and one effect, and
    // LIST_SUBWPN has 66 dummy points and none. Imported cosmetic backs do use
    // it, so this is what finally reads the field.
    if (NULL == pCharPART || NULL == pCharPART->m_pDummyPoints)
        return;

    for (short nP = 0; nP < pCharPART->m_nDummyPointCNT; nP++) {
        const t_HASHKEY EffectHASH = pCharPART->m_pDummyPoints[nP].m_uiEftKEY;
        if (0 == EffectHASH)
            continue;

        this->Add_EFFECT(pCharPART, nPartIdx, nP, EffectHASH, bLinkNODE);

        CEffect* pEffect = m_pppEFFECT[nPartIdx] ? m_pppEFFECT[nPartIdx][nP] : NULL;
        if (NULL == pEffect)
            continue;

        // Add_EFFECT places the effect by position only. A point marked
        // POINT_EFFECT_ORIENTED also wants its rotation and scale: a magic circle
        // stood upright behind the back, wings of light turned to face out.
        CPointPART& Point = pCharPART->m_pDummyPoints[nP];
        if (POINT_EFFECT_ORIENTED == Point.m_nEffectType) {
            pEffect->Rotation(Point.m_Rotate);
            pEffect->Scale(Point.m_Scale);
        }

        // These are passive, bone-attached, looping cosmetics -- exactly what
        // CBoneEffectBudget is for, and the reason it is safe to switch this
        // path on at all. Budgeting them means a crowd wearing the same wings
        // degrades to a cheaper particle tier instead of multiplying emitters.
        pEffect->SetParticleBatchRenderHint(true);
        CBoneEffectBudget::Instance().Register(this, pEffect, EffectHASH, nP);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  char *szName 이름( 내부세어 생성 오더번호를 붙여 고유한 이름을 생성한다. )
/// @param  int iPartIDX 파트 인덱스
/// @brief  : 특정 부위 생성
//--------------------------------------------------------------------------------

void
CObjCHAR::CreateSpecificPART(char* szName, int iPartIDX) {
    m_phPartVIS[iPartIDX] = m_pCharMODEL->CreatePART(szName, m_hNodeMODEL, iPartIDX);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  int iPartIDX 파트 인덱스
/// @param  HNODE *pVIS  파트를 구성하는 부분들의 visiable 노드 배열
/// @brief  : 특정 부위 삭제
//--------------------------------------------------------------------------------

void
CObjCHAR::DeleteSpecificPART(short nPartIdx, HNODE* pVIS) {
    m_pCharMODEL->DeletePART(nPartIdx, pVIS);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  char *szName 이름
/// @brief  : 캐릭터 각파트 생성, 내부에서 각파트별로 CreateSpecificPART 생성
//--------------------------------------------------------------------------------

void
CObjCHAR::CreatePARTS(char* szName) {
    m_pCharMODEL->ClearRenderUnitParts();

    // npc 무기땜에 MAX_BODY_PART까지 ...
    for (short nP = 0; nP < MAX_BODY_PART; nP++) {
        CreateSpecificPART(szName, nP);
        // m_phPartVIS[ nP ] = m_pCharMODEL->CreatePART( szName, m_hNodeMODEL, nP );
    }

    // 케릭터 신장.
    m_fStature = ::getModelHeight(this->m_hNodeMODEL);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  bool bDelEFFECT 이펙트도 지우냐?
/// @brief  : 캐릭터 각 파트 삭제
//--------------------------------------------------------------------------------

void
CObjCHAR::DeletePARTS(bool bDelEFFECT) {
    this->RemoveFromScene(bDelEFFECT);

    if (this->m_hNodeMODEL) {
        // addRenderUnit된것들 삭제.
        ::clearRenderUnit(this->m_hNodeMODEL);
    }

    // loadVisible된것들 삭제.
    for (short nP = 0; nP < MAX_BODY_PART; nP++) {
        DeleteSpecificPART(nP, m_phPartVIS[nP]);
        // m_pCharMODEL->DeletePART( nP, m_phPartVIS[ nP ] );
        m_phPartVIS[nP] = NULL;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  char *szName 모델 이름
/// @brief  : 캐릭터의 엔진모델노드 생성.
//--------------------------------------------------------------------------------

bool
CObjCHAR::LoadModelNODE(char* szName) {
    /// Three steps, timed separately for the frame-spike log because they have
    /// different fixes: the skeleton and motion are lazy per-type file loads that
    /// could be warmed before the spawn, while loadModel is per-instance engine
    /// work that warming cannot touch. Inert unless FRAME_SPIKE_LOG_MS is set.
    const bool bTimeStep = FrameProfiler::IsSpikeLogEnabled();
    LARGE_INTEGER qpfStep, tStep0, tStep1;
    if (bTimeStep) {
        ::QueryPerformanceFrequency(&qpfStep);
        ::QueryPerformanceCounter(&tStep0);
    }
    HNODE hSkel = this->Get_SKELETON();
    if (bTimeStep) {
        ::QueryPerformanceCounter(&tStep1);
        FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_SKEL,
            (double)(tStep1.QuadPart - tStep0.QuadPart) * 1000.0 / (double)qpfStep.QuadPart);
        tStep0 = tStep1;
    }
    if (hSkel == NULL) {
        /// WARN, not DEBUG: this is the usual reason a character ends up alive with
        /// no model node (CObjMOB::Change_CHAR unloads the old model and returns
        /// early when Create() fails), and at debug level it was filtered out
        /// entirely -- leaving the engine's subject-less "interface: getPosition()
        /// failed" as the only symptom.
        LOG_WARN("Character model creation failed: no skeleton for \"{}\"",
            szName ? szName : "?");
        return false;
    }

    const bool bMotionOk = this->Set_CurMOTION(this->Get_MOTION(0)); // default stop motion ..
    if (bTimeStep) {
        ::QueryPerformanceCounter(&tStep1);
        FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_MOTION,
            (double)(tStep1.QuadPart - tStep0.QuadPart) * 1000.0 / (double)qpfStep.QuadPart);
        tStep0 = tStep1;
    }
    if (!bMotionOk) {
        /// WARN for the same reason as the skeleton failure above: a caller that
        /// already unloaded the old model (CObjMOB::Change_CHAR) leaves the object
        /// alive with m_hNodeMODEL NULL when this returns false.
        LOG_WARN("Character model creation failed: no motion for \"{}\"",
            szName ? szName : "?");
        return false;
    }

    m_hNodeMODEL = ::loadModel(szName, hSkel, this->Get_ZMOTION(), 1.0f);
    if (bTimeStep) {
        ::QueryPerformanceCounter(&tStep1);
        FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_LOADMODEL,
            (double)(tStep1.QuadPart - tStep0.QuadPart) * 1000.0 / (double)qpfStep.QuadPart);
    }
    if (m_hNodeMODEL) {
        /// Re-arm the one-shot warning: an object that regains a model and loses it
        /// again later is worth reporting a second time.
        m_bReportedNoModelNODE = false;

        ::setCollisionLevel(m_hNodeMODEL, 4);

        // 기본 지형에서 캐릭터 중심점 높이
        m_fHeightOfGround = ::getPositionZ(this->m_hNodeMODEL);
        m_iLastDummyIDX = ::getNumDummies(m_hNodeMODEL) - 1;

        ::setScale(m_hNodeMODEL, m_fScale, m_fScale, m_fScale);
        ::setPosition(m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);

        return true;
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 엔진모델노드가 없는 객체를 한 번만 보고한다.
//--------------------------------------------------------------------------------

bool
CObjCHAR::HasModelNODEorReport(const char* szWhere) {
    if (m_hNodeMODEL)
        return true;

    /// Once per object, not once per frame. A character that loses its model node
    /// keeps it lost -- nothing re-creates it -- so this is otherwise a per-frame
    /// log for the life of the process. The 2026-09-12 Karkia session wrote 32,107
    /// "interface: getPosition() failed" lines from three such objects.
    if (!m_bReportedNoModelNODE) {
        m_bReportedNoModelNODE = true;

        /// Bound the row before naming it: m_nCharIdx is only meaningful for NPC/MOB
        /// objects, and NPC_NAME indexes a table with no range check of its own.
        const int iCharIdx = m_nCharIdx;
        const bool bNamed = (iCharIdx > 0 && (size_t)iCharIdx < g_TblNPC.row_count);

        LOG_WARN("Character object has no engine model node at {}: client_idx {}, type {}, "
                 "char_no {} ({}). It will be skipped by every per-frame model path.",
            szWhere ? szWhere : "?",
            (int)m_nIndex,
            (int)Get_TYPE(),
            iCharIdx,
            bNamed ? NPC_NAME(iCharIdx) : "?");
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 캐릭터의 엔진모델노드 삭제. 외부에서 등록된 모든 이펙트 들도 삭제
//--------------------------------------------------------------------------------

void
CObjCHAR::UnloadModelNODE() {
    /// 외부에서 등록된 이펙트들도 다 삭제..
    ClearExternalEffect();

    if (m_hNodeMODEL) {
        ::unloadModel(m_hNodeMODEL);
        m_hNodeMODEL = NULL;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param char *szName			이름
/// @param CCharMODEL *pMODEL	캐릭터 모델 정보를 관리할.. 모델클래스
/// @param short nCharPartCNT	캐릭터 파트 카운트
/// @param D3DVECTOR &Position	생성할 캐릭터 위치
/// @brief  : 캐릭터 생성
///				1. 캐릭터 모델노드 생성
///				2. 캐릭터 파트들 생성
///				3. 본 이펙트( 캐릭터 툴에서 설정된 ) 생성
//--------------------------------------------------------------------------------

bool
CObjCHAR::CreateCHAR(char* szName,
    CCharMODEL* pMODEL,
    short nCharPartCNT,
    const D3DVECTOR& Position) {
    m_bIsVisible = false;

    m_PosBORN = Position;
    m_PosCUR = Position;
    m_pCharMODEL = pMODEL;

    if (pMODEL == NULL || nCharPartCNT <= 0)
        return false;

    /// Spawn-step timing for the frame-spike log. A single GSV_NPC_CHAR /
    /// GSV_MOB_CHAR packet measured 5-27 ms and this is where that time goes;
    /// which step dominates decides whether the fix is warming the asset ahead of
    /// time or making the per-instance work cheaper.
    /// Inert unless [VIDEO] FRAME_SPIKE_LOG_MS is set.
    const bool bTimeSpawn = FrameProfiler::IsSpikeLogEnabled();
    LARGE_INTEGER qpf, t0, t1;
    if (bTimeSpawn) {
        ::QueryPerformanceFrequency(&qpf);
        FrameProfiler::NoteSpawn();
    }
    /// LoadModelNODE times its own three sub-steps.
    const bool bModelNode = this->LoadModelNODE(szName);
    if (bTimeSpawn)
        ::QueryPerformanceCounter(&t0);

    if (bModelNode) {
        this->CreatePARTS(szName);
        if (bTimeSpawn) {
            ::QueryPerformanceCounter(&t1);
            FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_PARTS,
                (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)qpf.QuadPart);
            t0 = t1;
        }

        m_ppBoneEFFECT = m_pCharMODEL->CreateBoneEFFECT(m_hNodeMODEL, this);
        if (bTimeSpawn) {
            ::QueryPerformanceCounter(&t1);
            FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_BONEFX,
                (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)qpf.QuadPart);
            t0 = t1;
        }

        this->InsertToScene();

        this->SetCMD_STOP();

        DropFromSky(Position.x, Position.y);
        if (bTimeSpawn) {
            ::QueryPerformanceCounter(&t1);
            FrameProfiler::NoteSpawnStep(FrameProfiler::SPAWN_REST,
                (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)qpf.QuadPart);
        }
        return true;
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 캐릭터 삭제
///				1. 본 이펙트( 캐릭터 툴에서 설정된 ) 삭제
///				2. 캐릭터 파트들 삭제
///				3. 캐릭터 모델노드 삭제
///				4. 엔진 객체 삭제( visiable )
//--------------------------------------------------------------------------------

void
CObjCHAR::DeleteCHAR(void) {
    this->RemoveFromScene();

    /// m_pCharMODEL can be NULL on an object whose Create() failed: CreateCHAR
    /// assigns it before the part-count check, and CObjMOB::Change_CHAR leaves a
    /// failed object alive. DeleteBoneEFFECT takes its argument by reference and
    /// nulls m_ppBoneEFFECT, so a second DeleteCHAR (the destructor always runs
    /// one) is now a no-op instead of a double free.
    if (m_pCharMODEL)
        m_pCharMODEL->DeleteBoneEFFECT(m_ppBoneEFFECT);
    else
        SAFE_DELETE_ARRAY(m_ppBoneEFFECT);

    short nP;
    for (nP = 0; nP < MAX_BODY_PART; nP++)
        this->Del_EFFECT(nP);

    this->DeletePARTS();
    this->UnloadModelNODE();

    for (short nI = 0; nI < MAX_BODY_PART; nI++) {
        SAFE_DELETE_ARRAY(m_phPartVIS[nI]);
    }

    if (m_ClanMarkUserDefined) {
        m_ClanMarkUserDefined->Release();
        m_ClanMarkUserDefined = NULL;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  t_HASHKEY HashMOTION 모션의 해쉬키
/// @param  float fMoveSpeed	 이동 속도
/// @param  int iRepeatCnt		 반복카운트
/// @brief  : 유져모션 세팅
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_UserMOITON(t_HASHKEY HashMOTION, float fMoveSpeed, int iRepeatCnt) {
    tagMOTION* pMotion = g_MotionFILE.KEY_GetMOTION(HashMOTION);

    Set_UserMOITON(pMotion, fMoveSpeed, iRepeatCnt);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  tagMOTION* pMotion   모션.
/// @param  float fMoveSpeed	 이동 속도
/// @param  int iRepeatCnt		 반복카운트
/// @brief  : 유져모션 세팅
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_UserMOITON(tagMOTION* pMotion, float fMoveSpeed, int iRepeatCnt) {
    // 현재 진행중인 모션과 같을경우 모션이 업데이트 되지 않으므로
    // 이동 속도 설정을 Chg_CurMOTION밖으로 꺼냄..
    this->Set_ModelSPEED(fMoveSpeed);

    if (this->Chg_CurMOTION(pMotion)) {

#ifndef __VIRTUAL_SERVER
        _ASSERT(fMoveSpeed >= 0.f && fMoveSpeed < 2000.f);
#endif

        ::attachMotion(this->m_hNodeMODEL, this->Get_ZMOTION());
        ::setAnimatableSpeed(this->m_hNodeMODEL, 1.0f);
        ::setRepeatCount(this->GetZMODEL(), iRepeatCnt);

        // 본 애니가 없는 경우에도 메쉬 애니가 있을수 있나????
        this->m_pCharMODEL->SetMeshMOTION(m_phPartVIS, this->Get_ActionIDX());
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  short nActionIdx 모션의 해쉬키
/// @param  float fMoveSpeed	 이동 속도
/// @param  float fAniSpeed		 반복카운트
/// @param  float bool bAttackMotion	 반복카운트
/// @brief  : 모션 세팅
/// @bug 첨에 여기에 공격시작 사운드 넣었다가.. 프레임에 정보를 넣고 정확한 프레임에서 시작하게
/// 옮겼다.
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_MOTION(short nActionIdx,
    float fMoveSpeed,
    float fAniSpeed,
    bool bAttackMotion,
    int iRepeatCnt) {

    if (!bAttackMotion && m_bAttackSTART) {
        Attack_END();
    }

    // A skill release replaced while its payload still waits for the release's
    // action frame: say what replaced it. The ended-cast sweep presents the payload
    // either way (ProcTimeOutEffectedSkill); this names the path that cut it.
    if (m_nDoingSkillIDX && m_pCurMOTION && Log::level_enabled(Rose::Common::LogLevel::Debug)
        && this->Get_MOTION(nActionIdx) != m_pCurMOTION && IsRemoteSkillCaster()
        && HasParkedSkillPayload(m_nDoingSkillIDX)) {
        LogString(LOG_DEBUG_,
            "CombatTrace skill release replaced before its action frame: caster %d skill %d frame %d of %d new_action %d attack %d state 0x%x command %s queue %d\n",
            this->Get_INDEX(),
            m_nDoingSkillIDX,
            m_iCurMotionFRAME,
            (int)m_pCurMOTION->m_wTotalFrame,
            (int)nActionIdx,
            bAttackMotion ? 1 : 0,
            (unsigned int)Get_STATE(),
            CommandName(Get_COMMAND()),
            m_CommandQueue.GetCommandCount());
    }

    const bool bMotionChanged = this->Chg_CurMOTION(this->Get_MOTION(nActionIdx));
    if (bMotionChanged) {

#ifndef __VIRTUAL_SERVER
//		_ASSERT( fMoveSpeed >= 0.f && fMoveSpeed < 2000.f );
#endif

        this->Set_ModelSPEED(fMoveSpeed);

        ::attachMotion(this->m_hNodeMODEL, this->Get_ZMOTION());
        ::setAnimatableSpeed(this->m_hNodeMODEL, fAniSpeed);
        ::setRepeatCount(this->m_hNodeMODEL, iRepeatCnt);

        // 본 애니가 없는 경우에도 메쉬 애니가 있을수 있나????
        this->m_pCharMODEL->SetMeshMOTION(m_phPartVIS, this->Get_ActionIDX());
    } else if (bAttackMotion) {
        // Same motion pointer, new swing. Chg_CurMOTION returns false here, so the
        // rate and repeat count above were skipped -- and between two swings of a
        // remote attacker the refusal branch of ProcCMD_ATTACK has called Attack_END(),
        // which resets the animatable rate to 1.0 without replacing the motion. The
        // restart below then replayed the swing at 1.0x whatever Get_fAttackSPEED()
        // said: a third of an avatar's swings (three attack clips picked at random)
        // and every standing second-and-later swing of a monster (one clip). Re-arm
        // the playback for every swing start; the server's Set_MOTION does the same
        // for m_fCurAniSPEED so a buff takes effect on the next swing on both sides.
        // Scoped to attack motions so move/stop playback is unchanged.
        ::setAnimatableSpeed(this->m_hNodeMODEL, fAniSpeed);
        ::setRepeatCount(this->m_hNodeMODEL, iRepeatCnt);
    }

    ::controlAnimatable(this->m_hNodeMODEL, 0);
    ::controlAnimatable(this->m_hNodeMODEL, 1);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  D3DXVECTOR3& Pos 갱신할 위치
/// @brief  : 현재위치 갱신
//--------------------------------------------------------------------------------

void
CObjCHAR::ResetCUR_POS(D3DXVECTOR3& Pos) {
    CGameOBJ::Set_CurPOS(Pos);
    ::setPositionVec3(m_hNodeMODEL, m_PosCUR);
}

bool
CObjCHAR::Skill_START(CObjCHAR* pTarget) {
    if (m_nActiveSkillIDX) {
        /// 근접 즉시 발동 스킬은 검잔상 발동 )
        if (SKILL_TYPE(m_nActiveSkillIDX) == SKILL_ACTION_IMMEDIATE) {
            // 검잔상 시작.
            for (short nI = 0; nI < 2; nI++) {
                if (m_hTRAIL[nI]) {
                    ::controlTrail(m_hTRAIL[nI], 0); // stop & clear
                    ::controlTrail(m_hTRAIL[nI], 1); // start
                }
            }
        }

        return true;
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CObjCHAR *pTarget 타겟 오브젝트
/// @brief  : 공격 시작.. 검잔상 애니매이션 시작..
//--------------------------------------------------------------------------------

bool
CObjCHAR::Attack_START(CObjCHAR* pTarget) {
    /*
    // 무기 붙이기 / 검잔상...
    CObjCHAR *pTarget = g_pObjMGR->Get_CharOBJ( this->m_iTargetObject );
    int iBulletIDX = Get_BulletNO ();
    if ( pTarget && iBulletIDX ) {
        g_pBltMGR->Add_BULLET( this, pTarget, iBulletIDX );
    }
    */

    // 검잔상 시작.
    for (short nI = 0; nI < 2; nI++) {
        if (m_hTRAIL[nI]) {
            ::controlTrail(m_hTRAIL[nI], 0); // stop & clear
            ::controlTrail(m_hTRAIL[nI], 1); // start
        }
    }

    m_bAttackSTART = true;
    m_iActiveObject = g_pObjMGR->Get_ClientObjectIndex(m_iServerTarget);

    _ASSERT(m_iServerTarget == g_pObjMGR->Get_ServerObjectIndex(m_iActiveObject));

    /// 지속 속성중 공격시작하면 풀려야 되는것들
    m_EndurancePack.ClearStateByAttack();

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  bool bStopTrail 검잔상 정지?
/// @brief  : 공격 끝.
//--------------------------------------------------------------------------------

void
CObjCHAR::Attack_END(bool bStopTrail) {
    // 기본 애니메이션 속도 복귀.
    ::setAnimatableSpeed(GetZMODEL(), 1.0);

    // 검잔상 효과 모션정지..
    if (bStopTrail) {
        for (short nI = 0; nI < 2; nI++) {
            if (m_hTRAIL[nI]) {
                ::controlTrail(m_hTRAIL[nI], 3); // no spawn
            }
        }
    }

    m_bAttackSTART = false;
    m_bOwedSwingMotionPlaying = false;

    // The attack motion is gone. A swing that a skill command pre-empted while
    // this motion was still running (see PresentPreemptedCombatSwing) has just lost
    // its hit frame, so present it now. m_bAttackSTART is already false here, so
    // the re-entered call takes the present branch. Mounted swings are tracked on
    // the rider while the mount plays the motion.
    CObjCHAR* pTracker = this;
    if (this->IsPET()) {
        pTracker = ((CObjCART*)this)->GetParent();
    }
    if (pTracker && pTracker->m_bPreemptedSwingAwaitingMotionEnd) {
        pTracker->PresentPreemptedCombatSwing("attack motion replaced");
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CObjCHAR *pTarget 타겟 오브젝트
/// @brief  : 캐스팅 동작시작..( 스킬의 시작을 표시한다. ) 아주 중요../
///				유져일경우는 타이머를 세팅한다. 스킬의 딜레이가 있기때문에.
//--------------------------------------------------------------------------------

bool
CObjCHAR::Casting_START(CObjCHAR* pTarget) {
    SetCastingState(true);
    /// m_bProcEffectedSkill = false;

    //--------------------------------------------------------------------------------
    /// 유져일경우는 타이머를 세팅한다.
    //--------------------------------------------------------------------------------
    // if( this->IsA( OBJ_USER ) )
    //{
    //	/// 타이머 설정
    //	CSkillSlot* pSkillSlot = g_pAVATAR->GetSkillSlot();
    //	CSkill* pSkill = pSkillSlot->GetSkillBySkillIDX( m_nToDoSkillIDX );
    //	if( pSkill )
    //	{
    //		pSkill->SetSkillDelayTime( SKILL_RELOAD_TIME( m_nToDoSkillIDX ) * 200 );
    //	}
    //}

    /// 지속 속성중 공격시작하면 풀려야 되는것들
    if (SKILL_TYPE(m_nToDoSkillIDX) == SKILL_ACTION_IMMEDIATE
        || SKILL_TYPE(m_nToDoSkillIDX) == SKILL_ACTION_FIRE_BULLET
        || SKILL_TYPE(m_nToDoSkillIDX) == SKILL_ACTION_SELF_DAMAGE) {
        m_EndurancePack.ClearStateByAttack();
    }

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 캐스팅 동작끝..( 스킬의 끝을 표시한다. ) 아주 중요../
//--------------------------------------------------------------------------------

void
CObjCHAR::Casting_END() {
    /// 현재 활성화된 스킬이 있다면.. 캐스팅 상태 유지..
    SetCastingState(false);
    m_nActiveSkillIDX = 0;
    m_nToDoSkillIDX = 0;
    m_bSkillAimActive = false;
    m_dwCastHoldSince = 0; // a hold the cast ended under (HoldMobCastEnd)
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 무브 시작
//--------------------------------------------------------------------------------
void
CObjCHAR::MoveStart() {
    /// 이동과 동시에 자동으로 풀려야 하는것들..
    m_EndurancePack.ClearStateByMove();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 총알번호를 구한다.
//--------------------------------------------------------------------------------

int
CObjCHAR::Get_BulletNO() {
    short nWeaponItem = Get_R_WEAPON();
    if (nWeaponItem)
        return WEAPON_BULLET_EFFECT(nWeaponItem);

    return 0;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 죽는 처리..( 강제로 캐스팅을 끝내는 루틴이 들어갔다.. 이것도 상당히 중요 )
///				m_nActiveSkillIDX 도 리셋.. 죽었을경우.. 이 플래그가 세팅되어 있으면. Casting_End 가
///무효해진다.
//--------------------------------------------------------------------------------

void
CObjCHAR::Dead() {
    if (Get_HP() <= DEAD_HP) {
        SetCastingState(false);
        return;
    }

    // This character is about to be interrupted into its death motion, so any
    // attack it had in flight will never reach a hit frame. Drain the combat
    // damage it already queued on the avatar so the server-applied HP folds into
    // the avatar's next presented hit instead of leaving the bars desynced.
    // (See client CLAUDE.md — Combat Presentation System.)
    if (g_pAVATAR && this != g_pAVATAR) {
        g_pAVATAR->DrainQueuedCombatDamageFromAttacker(this);
    }

    // A corpse owes nothing: drop the swing bookkeeping so the orphan sweep in
    // Proc() does not chase an event the drain above already took, and clear the
    // owed flinch *before* clearing the swing -- ClearPendingCombatSwingPresentation
    // would otherwise try to play it, and HP is still above DEAD_HP right here.
    m_bOwedHitReaction = false;
    ClearPendingCombatSwingPresentation();

    //----------------------------------------------------------------------------------------------------
    /// 아바타가 죽을경우
    //----------------------------------------------------------------------------------------------------
    if (this->Is_AVATAR()) {
        CObjAVT* pAVT = (CObjAVT*)this;
        /// Pet 상태라면 내린다.
        if (GetPetMode() >= 0) {
            pAVT->DeleteCart(false);

            //----------------------------------------------------------------------------------------------------
            /// 죽을때 팻의 파괴 이펙트 출력..
            //----------------------------------------------------------------------------------------------------
            if (pAVT->IsVisible()) {
                int iEffectNO = PAT_DEAD_EFFECT(pAVT->m_sBodyIDX.m_nItemNo);
                int iSoundNO = PAT_DEAD_SOUND(pAVT->m_sBodyIDX.m_nItemNo);

                this->ShowEffectOnCharByIndex(iEffectNO, iSoundNO);
            }

            m_btMoveMODE = MOVE_MODE_RUN;
            pAVT->Update_SPEED();
        } else {
            //----------------------------------------------------------------------------------------------------
            /// 캐릭터 죽을때의 이펙트 출력
            //----------------------------------------------------------------------------------------------------
            SE_CharDie(this->Get_INDEX());
        }

        /// 개인상점 관련 리셋..
        if (pAVT->IsPersonalStoreMode()) {
            pAVT->SetPersonalStoreTitle(NULL);
            g_UIMed.SubPersonalStoreIndex(this->Get_INDEX());
        }

        /// 만약 내가 죽은 거라면..
        if (this->IsA(OBJ_USER)) {
            ((CObjUSER*)pAVT)->ClearSummonedMob();
            g_itMGR.ChangeState(IT_MGR::STATE_DEAD);
        }
    }

    //----------------------------------------------------------------------------------------------------
    /// 몹이 죽을경우 이펙트 출력
    //----------------------------------------------------------------------------------------------------
    if (this->IsA(OBJ_MOB)) {
        /// SE_MobDie( this->Get_INDEX() );
        int iMobDeadEffect = NPC_DEAD_EFFECT(this->Get_CharNO());
        int iSoundIDX = NPC_DIE_SOUND(this->Get_CharNO());
        this->ShowEffectOnCharByIndex(iMobDeadEffect, iSoundIDX);
    }

    Set_HP(DEAD_HP);
    SetCMD_DIE();

    m_nActiveSkillIDX = 0;
    SetCastingState(false);

    m_EndurancePack.ClearEntityPack();
    ClearAllEntityList();

    // 루프방지.
    ::setRepeatCount(m_hNodeMODEL, 1);
    // 죽은넘은 클릭 안되게...

    if (this->Is_AVATAR() == false) {
        /// 2004-11-26 죽은놈도 클릭되게...
        ::setCollisionLevel(m_hNodeMODEL, 0);
    }

    ::setModelBlinkCloseMode(this->GetZMODEL(), true);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param int iSkillIDX 스킬 인덱스
/// @param gsv_DAMAGE_OF_SKILL EffectedSkill 스킬 결과 정보
/// @param bool bDamageOfSkill	데미지 결과인가?( 범위데미지 스킬의 경우.. )
/// @brief  : 스킬결과를 액션프레임에 수행하기 위해 짱박아 둔다.
//--------------------------------------------------------------------------------

void
CObjCHAR::PushEffectedSkillToList(int iSkillIDX,
    gsv_DAMAGE_OF_SKILL EffectedSkill,
    int iCasterINT,
    bool bDamageOfSkill,
    bool bDamageEventAlreadyQueued,
    bool bWaitForProjectileImpact) {
    stEFFECT_OF_SKILL steffectOfSkill;

    steffectOfSkill.m_dwCreateTime = g_GameDATA.GetGameTime();
    steffectOfSkill.iSkillIDX = iSkillIDX;
    steffectOfSkill.bDamageOfSkill = bDamageOfSkill;
    steffectOfSkill.bDamageEventAlreadyQueued = bDamageEventAlreadyQueued;
    steffectOfSkill.bWaitForProjectileImpact = bWaitForProjectileImpact;
    steffectOfSkill.iCasterINT = iCasterINT;
    // Captured at packet receive (this call runs synchronously from the recv
    // handler), so the deferred conversion at the caster's action frame keeps the
    // source packet's arrival order rather than the later present-time order.
    steffectOfSkill.arrival_seq = NextHPAuthoritySeq();

    steffectOfSkill.EffectOfSkill = EffectedSkill;

    if (bWaitForProjectileImpact) {
        for (std::vector<stEFFECT_OF_SKILL>::iterator it = m_EffectedSkillList.begin();
             it != m_EffectedSkillList.end();
             ++it) {
            if (it->iSkillIDX != iSkillIDX
                || it->EffectOfSkill.m_wObjectIDX != EffectedSkill.m_wObjectIDX
                || !it->bWaitForProjectileImpact) {
                continue;
            }

            if (bDamageOfSkill || !it->bDamageOfSkill) {
                *it = steffectOfSkill;
                LogString(LOG_DEBUG_,
                    "CombatTrace projectile payload replaced: caster %d target %d skill %d damage_queued %d damage %d success_bits %d\n",
                    this->Get_INDEX(),
                    static_cast<int>(EffectedSkill.m_wObjectIDX),
                    iSkillIDX,
                    bDamageEventAlreadyQueued ? 1 : 0,
                    EffectedSkill.m_wDamage,
                    static_cast<int>(EffectedSkill.m_btSuccessBITS));
            } else {
                // The damage payload arrived first with success_bits cleared:
                // type-3 (SKILL_ACTION_IMMEDIATE) gun skills send the status in
                // a SEPARATE EFFECT_OF_SKILL packet (Skill_START_03_04_05 ->
                // Skill_ChangeIngSTATUS). Fold its success bits into the queued
                // damage entry so the bullet-impact drain
                // (ProcEffectOfSkillInDamageOfSkill -> ApplyEffectOfSkill) still
                // calls AddEnduranceEntity and builds the status aura. Without
                // this the status payload was dropped and Poison Fang showed DoT
                // ticks but no green poison aura.
                it->EffectOfSkill.m_btSuccessBITS |= EffectedSkill.m_btSuccessBITS;
                if (it->iCasterINT == 0)
                    it->iCasterINT = iCasterINT;
                LogString(LOG_DEBUG_,
                    "CombatTrace projectile status folded into damage payload: caster %d target %d skill %d success_bits %d\n",
                    this->Get_INDEX(),
                    static_cast<int>(EffectedSkill.m_wObjectIDX),
                    iSkillIDX,
                    static_cast<int>(it->EffectOfSkill.m_btSuccessBITS));
            }
            return;
        }
    }

    m_EffectedSkillList.push_back(steffectOfSkill);

    if (bWaitForProjectileImpact) {
        LogString(LOG_DEBUG_,
            "CombatTrace projectile payload queued: caster %d target %d skill %d damage_of_skill %d damage_queued %d damage %d success_bits %d\n",
            this->Get_INDEX(),
            static_cast<int>(EffectedSkill.m_wObjectIDX),
            iSkillIDX,
            bDamageOfSkill ? 1 : 0,
            bDamageEventAlreadyQueued ? 1 : 0,
            EffectedSkill.m_wDamage,
            static_cast<int>(EffectedSkill.m_btSuccessBITS));
    }
}

void
CObjCHAR::RegisterPendingProjectileSkill(int iServerTarget, int iSkillIDX) {
    if (iServerTarget <= 0 || iSkillIDX <= 0) {
        return;
    }

    for (std::vector<stPENDING_PROJECTILE_SKILL>::iterator it = m_PendingProjectileSkillList.begin();
         it != m_PendingProjectileSkillList.end();
         ++it) {
        if (it->iServerTarget == iServerTarget && it->iSkillIDX == iSkillIDX) {
            it->m_dwCreateTime = g_GameDATA.GetGameTime();
            return;
        }
    }

    stPENDING_PROJECTILE_SKILL pending;
    pending.m_dwCreateTime = g_GameDATA.GetGameTime();
    pending.iServerTarget = iServerTarget;
    pending.iSkillIDX = iSkillIDX;
    m_PendingProjectileSkillList.push_back(pending);

    LogString(LOG_DEBUG_,
        "CombatTrace projectile cast registered: caster %d target %d skill %d bullet %d\n",
        this->Get_INDEX(),
        iServerTarget,
        iSkillIDX,
        SKILL_BULLET_NO(iSkillIDX));
}

bool
CObjCHAR::ConsumePendingProjectileSkill(int iServerTarget, int iSkillIDX) {
    for (std::vector<stPENDING_PROJECTILE_SKILL>::iterator it = m_PendingProjectileSkillList.begin();
         it != m_PendingProjectileSkillList.end();
         ++it) {
        if (it->iServerTarget == iServerTarget && it->iSkillIDX == iSkillIDX) {
            m_PendingProjectileSkillList.erase(it);
            return true;
        }
    }
    return false;
}

void
CObjCHAR::ClearPendingProjectileSkill(int iServerTarget, int iSkillIDX) {
    for (std::vector<stPENDING_PROJECTILE_SKILL>::iterator it = m_PendingProjectileSkillList.begin();
         it != m_PendingProjectileSkillList.end();) {
        if ((iServerTarget == 0 || it->iServerTarget == iServerTarget)
            && (iSkillIDX == 0 || it->iSkillIDX == iSkillIDX)) {
            it = m_PendingProjectileSkillList.erase(it);
        } else {
            ++it;
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 타임아웃 시간이 지난 스킬결과를 처리한다.
//--------------------------------------------------------------------------------
const int SKILL_PROC_LIMIT = 1000 * 10;

// Grace before a skill payload whose cast is demonstrably over is resolved, matching
// kOrphanedDamageGraceMs on the DamageEvent side. Anything shorter races a cast that
// is merely slow to reach its action frame; anything longer is indistinguishable from
// the old 10 s timeout the player experienced as a phantom hit.
static const DWORD kAbandonedSkillPayloadGraceMs = 3000;

// A remote cast that ended before its action frame drained its payload is
// presented -- digit, hit effect, sound -- if the payload is younger than this,
// rather than folded silently at kAbandonedSkillPayloadGraceMs. Past it, a digit
// would read as a hit that did not happen, so the silent fold stays.
static const DWORD kEndedCastPresentMs = 1500;

// Is the cast that queued this payload still capable of reaching its action frame?
//
// Every abort path leaves m_EffectedSkillList untouched -- SetCMD_MOVE (the chase
// packet the server sends when the player runs away) silently replaces CMD_SKILL2OBJ
// without even calling Casting_END(), and SetCMD_STOP / SetCMD_ATTACK / target death
// clear the skill indices but not the list. So the payload has to be swept, and this
// is the liveness test that decides when. Deliberately generous: every term here
// costs at most a deferred sweep, while a false negative throws away a hit that was
// about to present normally.
bool
CObjCHAR::IsSkillCastStillLive(int iSkillIDX) {
    // The casting or skill motion is playing. (Proc() already returns early on
    // CS_BIT_INT before it reaches the sweep, so this is belt-and-braces -- but it
    // keeps the predicate correct independent of where it is called from.)
    if (this->Get_STATE() & CS_BIT_INT) {
        return true;
    }

    // Queued or in-flight cast. m_nDoingSkillIDX is set when the skill motion starts
    // and cleared by Proc() when the motion loop ends -- and that clear runs earlier
    // in the same Proc() than this sweep, so it is an exact "motion still playing".
    if (m_nActiveSkillIDX || m_nToDoSkillIDX || m_nDoingSkillIDX == iSkillIDX) {
        return true;
    }

    // A command waiting in the queue may still be the cast: SetCMD_Skill2OBJ pushes
    // instead of applying when CanApplyCommand() is false.
    if (m_CommandQueue.IsEmpty() == false) {
        return true;
    }

    // Still under a skill command -- which covers the whole cast, including the
    // casting-repeat loop that waits on the server result (ProcCMD_Skill2OBJECT is
    // only reached from these three).
    //
    // Deliberately not m_bCastingSTART: SetCMD_MOVE replaces CMD_SKILL2OBJ without
    // calling Casting_END(), so an abandoned cast leaves that flag latched true for
    // the life of the object and the payload would never be swept at all. The
    // command is the honest signal.
    switch (this->Get_COMMAND()) {
        case CMD_SKILL2SELF:
        case CMD_SKILL2OBJ:
        case CMD_SKILL2POS:
            return true;
    }

    return false;
}

bool
CObjCHAR::HasParkedSkillPayload(int iSkillIDX) {
    for (std::vector<stEFFECT_OF_SKILL>::iterator it = m_EffectedSkillList.begin();
         it != m_EffectedSkillList.end();
         ++it) {
        if (it->iSkillIDX == iSkillIDX && !it->bWaitForProjectileImpact) {
            return true;
        }
    }
    return false;
}

bool
CObjCHAR::IsRemoteSkillCaster() {
    return !this->IsLocalAvatarAttacker() && !this->IsPET() && this->GetPetMode() < 0;
}

// Resolve a skill payload that will never reach an action frame, without presenting
// a hit: no floating digit, no SKILL_HIT_EFFECT, no SKILL_HIT_SOUND. The server has
// already applied the damage, so the authoritative HP is folded into the defender's
// shadow and the visible bar converges through the normal reconciliation -- the same
// contract DiscardQueuedCombatDamageEvent honours for an interrupted normal swing.
//
// A lethal payload is the exception and is presented in full: dropping it silently
// would leave the defender visually alive with the server considering it dead.
void
CObjCHAR::ResolveEffectedSkillSilently(stEFFECT_OF_SKILL* pEffectOfSkill, const char* reason) {
    const gsv_DAMAGE_OF_SKILL& SkillDamage = pEffectOfSkill->EffectOfSkill;
    const int iSkillIDX = pEffectOfSkill->iSkillIDX;
    const int iObjIDX = SkillDamage.m_wObjectIDX;

    CObjCHAR* pDefender = g_pObjMGR->Get_ClientCharOBJ(iObjIDX, true);
    if (pDefender == NULL) {
        LogString(LOG_DEBUG_,
            "CombatTrace skill payload dropped (no target): caster %d target %d skill %d damage %d reason %s\n",
            this->Get_INDEX(),
            iObjIDX,
            iSkillIDX,
            SkillDamage.m_wDamage,
            reason ? reason : "");
        return;
    }

    uniDAMAGE Damage;
    Damage.m_wDamage = SkillDamage.m_wDamage;
    const bool bLethal = (Damage.m_wACTION & DMG_ACT_DEAD) != 0;
    // m_wVALUE is a bitfield, so it cannot bind to the non-const reference
    // LogString's variadic template deduces for a non-const lvalue.
    const int iDamageVALUE = Damage.m_wVALUE;

    if (pEffectOfSkill->bDamageOfSkill && bLethal) {
        LogString(LOG_DEBUG_,
            "CombatTrace lethal skill payload presented on cancel: caster %d target %d skill %d damage %d hp_after %d reason %s\n",
            this->Get_INDEX(),
            iObjIDX,
            iSkillIDX,
            iDamageVALUE,
            SkillDamage.m_iHP_AFTER,
            reason ? reason : "");
        ProcOneEffectedSkill(pEffectOfSkill);
        return;
    }

    if (pEffectOfSkill->bDamageOfSkill) {
        // Fold the checkpoint only -- SetAuthoritativeHPFromDamageEvent is lower-only
        // by default, so a payload the bar has already passed is a no-op rather than a
        // rollback. Only hp_after and defender_seq are read.
        Rose::Combat::DamageEvent Checkpoint;
        Checkpoint.hp_after = SkillDamage.m_iHP_AFTER;
        Checkpoint.defender_seq = pEffectOfSkill->arrival_seq;

        pDefender->SetAuthoritativeHPFromDamageEvent(Checkpoint);
        pDefender->DeferCombatHPDriftIfIdle(reason ? reason : "skill payload cancelled");

        // The status half still has to land: the server applied the debuff whether or
        // not the client ever animated the swing.
        ProcEffectOfSkillInDamageOfSkill(iSkillIDX, iObjIDX, pDefender, pEffectOfSkill);
    } else {
        ApplyEffectOfSkill(iSkillIDX, iObjIDX, pDefender, pEffectOfSkill);
    }

    LogString(LOG_DEBUG_,
        "CombatTrace skill payload cancelled: caster %d target %d skill %d type %d damage %d hp_after %d age %u reason %s\n",
        this->Get_INDEX(),
        iObjIDX,
        iSkillIDX,
        SKILL_TYPE(iSkillIDX),
        iDamageVALUE,
        SkillDamage.m_iHP_AFTER,
        (unsigned int)(g_GameDATA.GetGameTime() - pEffectOfSkill->m_dwCreateTime),
        reason ? reason : "");
}

void
CObjCHAR::ResolveAbandonedPayload(stEFFECT_OF_SKILL* pEffectOfSkill, const char* reason) {
    const int iSkillIDX = pEffectOfSkill->iSkillIDX;
    const int iObjIDX = pEffectOfSkill->EffectOfSkill.m_wObjectIDX;

    if (pEffectOfSkill->bWaitForProjectileImpact) {
        ClearPendingProjectileSkill(iObjIDX, iSkillIDX);
    }

    if (pEffectOfSkill->bDamageOfSkill && pEffectOfSkill->bDamageEventAlreadyQueued) {
        // The damage half is a DamageEvent already queued on the defender, which the
        // caller's discard resolves (and presents if lethal). Only the status half
        // is still owed.
        CObjCHAR* pDefender = g_pObjMGR->Get_ClientCharOBJ(iObjIDX, true);
        if (pDefender) {
            ProcEffectOfSkillInDamageOfSkill(iSkillIDX, iObjIDX, pDefender, pEffectOfSkill);
        }
        LogString(LOG_DEBUG_,
            "SkillStatusTrace abandoned cast status applied: caster %d target %d skill %d success_bits %d reason %s\n",
            this->Get_INDEX(),
            iObjIDX,
            iSkillIDX,
            (int)pEffectOfSkill->EffectOfSkill.m_btSuccessBITS,
            reason ? reason : "");
        return;
    }

    // Fold the HP checkpoint and apply the status, no digit (a lethal payload is
    // presented in full so the defender still dies).
    ResolveEffectedSkillSilently(pEffectOfSkill, reason);
}

int
CObjCHAR::ResolveAbandonedCastPayloads(int iSkillIDX, const char* reason) {
    // Take every matching payload out first and resolve afterwards: a lethal one is
    // presented, and Dead() -> ClearAllEntityList() -> ProcEffectedSkill() erases
    // from this list, which would invalidate an iterator held across the resolve.
    std::vector<stEFFECT_OF_SKILL> abandoned;
    for (std::vector<stEFFECT_OF_SKILL>::iterator it = m_EffectedSkillList.begin();
         it != m_EffectedSkillList.end();) {
        if (it->iSkillIDX == iSkillIDX) {
            abandoned.push_back(*it);
            it = m_EffectedSkillList.erase(it);
        } else {
            ++it;
        }
    }
    if (m_EffectedSkillList.empty()) {
        SetEffectedSkillFlag(false);
    }
    for (size_t i = 0; i < abandoned.size(); ++i) {
        ResolveAbandonedPayload(&abandoned[i], reason);
    }
    LogString(LOG_DEBUG_,
        "SkillStatusTrace abandoned cast payloads resolved: caster %d skill %d count %d reason %s\n",
        this->Get_INDEX(),
        iSkillIDX,
        (int)abandoned.size(),
        reason ? reason : "");
    return (int)abandoned.size();
}

void
CObjCHAR::ProcTimeOutEffectedSkill() {
    stEFFECT_OF_SKILL* pEffectOfSkill = NULL;
    DWORD dwElapsedTime = 0;

    std::vector<stEFFECT_OF_SKILL>::iterator begin = m_EffectedSkillList.begin();
    for (; begin != m_EffectedSkillList.end();) {
        pEffectOfSkill = &(*begin);

        dwElapsedTime = g_GameDATA.GetGameTime() - pEffectOfSkill->m_dwCreateTime;

        const bool bCastEnded = !pEffectOfSkill->bWaitForProjectileImpact
            && !IsSkillCastStillLive(pEffectOfSkill->iSkillIDX);

        // A remote cast that ended without its action frame draining the payload:
        // cut by the caster's own next order (Crowned Asper King, 2026-10-08: its
        // swing replaced the release of a self-cast 3042 at frame 1 of 16, five
        // frames before the hit, and 297 damage was folded silently 3.8 s later),
        // or a skill motion that carries no action frame at all. The payload is only
        // ever parked while its cast is live (Recv_gsv_DAMAGE_OF_SKILL), so a cast
        // that is over now has just ended. Present it while that is still the
        // moment -- the player sees the number with the cast, never a bar drop with
        // no cause -- and leave older ones to the silent fold below. One per call
        // and return: a lethal payload reaches Dead(), which may touch this list.
        if (bCastEnded && dwElapsedTime < kEndedCastPresentMs && IsRemoteSkillCaster()) {
            stEFFECT_OF_SKILL EffectOfSkill = *pEffectOfSkill;
            m_EffectedSkillList.erase(begin);
            if (m_EffectedSkillList.empty()) {
                SetEffectedSkillFlag(false);
            }
            uniDAMAGE Damage;
            Damage.m_wDamage = EffectOfSkill.EffectOfSkill.m_wDamage;
            const int iDamageVALUE = Damage.m_wVALUE; // bitfield: see ResolveEffectedSkillSilently
            LogString(LOG_DEBUG_,
                "CombatTrace ended cast payload presented: caster %d target %d skill %d type %d damage %d hp_after %d age %u\n",
                this->Get_INDEX(),
                static_cast<int>(EffectOfSkill.EffectOfSkill.m_wObjectIDX),
                EffectOfSkill.iSkillIDX,
                SKILL_TYPE(EffectOfSkill.iSkillIDX),
                EffectOfSkill.bDamageOfSkill ? iDamageVALUE : 0,
                EffectOfSkill.EffectOfSkill.m_iHP_AFTER,
                (unsigned int)dwElapsedTime);
            ProcOneEffectedSkill(&EffectOfSkill);
            return;
        }

        // The cast is over and the action frame never came. Resolving here rather
        // than at SKILL_PROC_LIMIT is the whole fix for the phantom hit: a payload
        // left to the 10 s timeout used to be presented in full, digit and sound and
        // all, long after the monster had disengaged.
        const bool bCastAbandoned = bCastEnded && dwElapsedTime >= kAbandonedSkillPayloadGraceMs;

        if (dwElapsedTime > SKILL_PROC_LIMIT || bCastAbandoned) {
            const bool bTimedOutWaitingForProjectile = pEffectOfSkill->bWaitForProjectileImpact;
            if (bTimedOutWaitingForProjectile) {
                int iObjIDX = pEffectOfSkill->EffectOfSkill.m_wObjectIDX;
                CObjCHAR* pChar = g_pObjMGR->Get_ClientCharOBJ(iObjIDX, true);
                if (pChar) {
                    pChar->DiscardQueuedCombatDamageFromAttacker(this);
                }
                LogString(LOG_DEBUG_,
                    "CombatTrace projectile timeout discard: caster %d target %d skill %d damage_queued %d damage %d\n",
                    this->Get_INDEX(),
                    iObjIDX,
                    pEffectOfSkill->iSkillIDX,
                    pEffectOfSkill->bDamageEventAlreadyQueued ? 1 : 0,
                    pEffectOfSkill->EffectOfSkill.m_wDamage);
                // The bullet never landed, but the server applied the status: the
                // hit is dropped (discarded above), the status half still lands.
                // Copy and erase before resolving, as the branch below does.
                stEFFECT_OF_SKILL EffectOfSkill = *pEffectOfSkill;
                begin = m_EffectedSkillList.erase(begin);
                ResolveAbandonedPayload(&EffectOfSkill, "projectile timeout");
            } else {
                // Never ProcOneEffectedSkill() here. Whether we got here by the 3 s
                // abandon test or by the 10 s timeout, the caster's action frame is
                // not coming -- presenting a digit, a hit effect and a hit sound at
                // this point puts a hit on screen that the player can see did not
                // happen. Fold the HP instead and let reconciliation carry the bar.
                //
                // Take a copy and drop the entry *before* resolving: the lethal branch
                // presents the hit, which can kill the defender, and Dead() ->
                // ClearAllEntityList() -> ProcEffectedSkill() erases from this very
                // list when the defender is also the caster (a self-damage skill).
                // That would leave `begin` dangling.
                stEFFECT_OF_SKILL EffectOfSkill = *pEffectOfSkill;
                begin = m_EffectedSkillList.erase(begin);
                ResolveEffectedSkillSilently(&EffectOfSkill,
                    bCastAbandoned ? "cast abandoned" : "skill payload timeout");
            }
            // (The _DEBUG MessageBox that used to fire here is gone: a non-projectile
            // payload outliving its action frame is now a handled, expected case that
            // this function resolves, not a programming error worth a modal box.)
        } else
            ++begin;
    }
}

//----------------------------------------------------------------------------------------------------
/// @param
/// @brief /// Damage of skill 에 실려오는 스킬적용결과 반영..
//----------------------------------------------------------------------------------------------------

void
CObjCHAR::ProcEffectOfSkillInDamageOfSkill(int iSkillIDX,
    int iObjIDX,
    CObjCHAR* pChar,
    stEFFECT_OF_SKILL* pEffectOfSkill) {
    int iSkillType = SKILL_TYPE(iSkillIDX);

    switch (iSkillType) {
        case SKILL_ACTION_SELF_AND_TARGET: {
            if (this->IsA(OBJ_USER)) {
                for (int i = 0; i < SKILL_INCREASE_ABILITY_CNT; i++) {
                    if ((0x01 << i) & pEffectOfSkill->EffectOfSkill.m_btSuccessBITS) {
                        int iAbilityType = SKILL_INCREASE_ABILITY(iSkillIDX, i);
                        /// Same amount the server gives (Skill_START_19): scaled by our own INT
                        switch (iAbilityType) {
                            case AT_HP:
                                g_pAVATAR->Add_HP(CCal::Get_SkillAdjustVALUE(
                                    g_pAVATAR, iSkillIDX, i, g_pAVATAR->Get_INT()));
                                break;
                            case AT_MP:
                                g_pAVATAR->Add_MP(CCal::Get_SkillAdjustVALUE(
                                    g_pAVATAR, iSkillIDX, i, g_pAVATAR->Get_INT()));
                                break;

                            case AT_STAMINA:
                                g_pAVATAR->AddCur_STAMINA(
                                    SKILL_INCREASE_ABILITY_VALUE(iSkillIDX, i));
                                break;
                        }
                    }
                }
            } else {
                // Another caster (a monster) announced its post-drain HP in an effect
                // packet on itself (Recv_gsv_EFFECT_OF_SKILL); the drain lands here.
                this->RevealDrainHeal();
            }
        } break;

        default:
            ApplyEffectOfSkill(iSkillIDX, iObjIDX, pChar, pEffectOfSkill);
            break;
    }
}

//----------------------------------------------------------------------------------------------------
/// @param
/// @brief 실제로 캐릭터에 스킬 적용..
//----------------------------------------------------------------------------------------------------

void
CObjCHAR::ApplyEffectOfSkill(int iSkillIDX,
    int iObjIDX,
    CObjCHAR* pEffectedChar,
    stEFFECT_OF_SKILL* pEffectOfSkill) {
    // Pairs with the server's "SkillStatusTrace applied": a status the server put
    // on a character but the client never shows (a DoT ticking with no icon) is a
    // server line with no client line for the same skill and target.
    LogString(LOG_DEBUG_,
        "SkillStatusTrace client effect: caster %d target %d skill %d type %d success_bits %d avatar %d\n",
        this->Get_INDEX(),
        pEffectedChar ? pEffectedChar->Get_INDEX() : -1,
        iSkillIDX,
        SKILL_TYPE(iSkillIDX),
        (int)pEffectOfSkill->EffectOfSkill.m_btSuccessBITS,
        pEffectedChar == g_pAVATAR ? 1 : 0);

    if (pEffectOfSkill->EffectOfSkill.m_btSuccessBITS
        == 0) /// 적용 효과후 바로 삭제..즉 스킬 적용 실패다
    {
        /// 내가 적용한 스킬일경우에만 스킬 적용 실패 메시지를 표시한다.
        int iClientObjIndex =
            g_pObjMGR->Get_ClientObjectIndex(pEffectOfSkill->EffectOfSkill.m_wSpellObjIDX);
        if (iClientObjIndex == g_pAVATAR->Get_INDEX()) {
            /// AddMsgToChatWND( STR_SKILL_APPLY_FAILED, g_dwRED ,CChatDLG::CHAT_TYPE_SYSTEM);
            ;
        }
    } else {
        ///스킬이 지속형일 경우 최대 2개의 상태까지 바뀔수 있으므로
        for (int i = 0; i < 2; i++) {
            if ((0x01 << i) & pEffectOfSkill->EffectOfSkill.m_btSuccessBITS) {
                int iStateIndex = 0;

                /// 지속형이 아닌 단순 능력치 상승형..
                /*if( SKILL_TYPE( iSkillIDX ) != SKILL_ACTION_SELF_BOUND &&
                    SKILL_TYPE( iSkillIDX ) != SKILL_ACTION_TARGET_BOUND )*/
                {
                    iStateIndex = SKILL_STATE_STB(iSkillIDX, i);

                    /// 유리상태 해지, 불리상태 해지 등의 상태 해제 스킬들
                    if (iStateIndex && STATE_TYPE(iStateIndex) > ING_CHECK_END) {
                        pEffectedChar->ProcFlushStateSkill(iStateIndex);
                        continue;
                    }
                }

                if (iStateIndex != 0)
                /// 지속형 스킬이라면..
                /*if( SKILL_TYPE( iSkillIDX ) == SKILL_ACTION_SELF_BOUND_DURATION ||
                    SKILL_TYPE( iSkillIDX ) == SKILL_ACTION_TARGET_BOUND_DURATION ||
                    SKILL_TYPE( iSkillIDX ) == SKILL_ACTION_SELF_STATE_DURATION ||
                    SKILL_TYPE( iSkillIDX ) == SKILL_ACTION_TARGET_STATE_DURATION )*/
                {
                    /// 일단 유져일경우만 속성객체 추가..
                    // if( pChar->IsA( OBJ_USER ) )
                    if (pEffectedChar->AddEnduranceEntity(iSkillIDX,
                            iStateIndex,
                            SKILL_DURATION(iSkillIDX),
                            ENDURANCE_TYPE_SKILL)) {
                        // The payload may have waited on its caster for an action
                        // frame; the server's countdown started when it was sent, so
                        // the entity's clock starts at the packet's arrival.
                        CEnduranceProperty* pEntity =
                            pEffectedChar->m_EndurancePack.GetEntityByStateType(
                                STATE_TYPE(iStateIndex));
                        if (pEntity) {
                            pEntity->BackdateStartTime(
                                g_GameDATA.GetGameTime() - pEffectOfSkill->m_dwCreateTime);
                        }
                    }
                    LogString(LOG_DEBUG_,
                        "SkillStatusTrace client applied: target %d skill %d slot %d state %d state_type %d duration %d\n",
                        pEffectedChar->Get_INDEX(),
                        iSkillIDX,
                        i,
                        iStateIndex,
                        STATE_TYPE(iStateIndex),
                        SKILL_DURATION(iSkillIDX));

                    /// 상태 타입..
                    int iStateType = STATE_TYPE(iStateIndex);
                    /// 상태 번호가 1,2 번인경우에는 LIST_STATUS.STB 의 값을 참고하고
                    if (iStateType == ING_INC_HP || iStateType == ING_INC_MP
                        || iStateType == ING_POISONED)
                        pEffectedChar->m_EndurancePack.SetStateValue(iStateType,
                            STATE_APPLY_ABILITY_VALUE(iStateIndex, i));
                    else {
                        int iIncValue = 0;
                        /// 04/4/24
                        if (pEffectedChar->IsA(OBJ_USER)) {
                            iIncValue = CCal::Get_SkillAdjustVALUE(pEffectedChar,
                                iSkillIDX,
                                i,
                                pEffectOfSkill->iCasterINT);
                        } else {
                            iIncValue = 1;

                            /// 유져가 아닐경우 알수가 없다. 몬스터일경우에는 공속, 이속만
                            /// 계산해본다.
                            if (pEffectedChar->IsA(OBJ_MOB)) {
                                int iAbilityValue = 0;
                                switch (SKILL_INCREASE_ABILITY(iSkillIDX, i)) {
                                    case AT_SPEED:
                                        iAbilityValue = pEffectedChar->stats.move_speed;
                                        break;
                                    case AT_ATK_SPD:
                                        iAbilityValue = pEffectedChar->stats.attack_speed;
                                        break;
                                }

                                iIncValue = (short)(iAbilityValue
                                        * SKILL_CHANGE_ABILITY_RATE(iSkillIDX, i) / 100.f
                                    + SKILL_INCREASE_ABILITY_VALUE(iSkillIDX, i));
                            }

                            //--------------------------------------------------------------------------------------------
                            /// 다른 아바타일경우.. MAX_HP는 고려를 한다..
                            if (pEffectedChar->IsA(OBJ_AVATAR)) {
                                int iAbilityValue = 0;
                                switch (SKILL_INCREASE_ABILITY(iSkillIDX, i)) {
                                    case AT_MAX_HP:
                                        iAbilityValue = pEffectedChar->Get_MaxHP();
                                        break;
                                }

                                iIncValue = (short)(iAbilityValue
                                        * SKILL_CHANGE_ABILITY_RATE(iSkillIDX, i) / 100.f
                                    + SKILL_INCREASE_ABILITY_VALUE(iSkillIDX, i)
                                        * (pEffectOfSkill->iCasterINT + 300) / 315.f);
                            }
                            //--------------------------------------------------------------------------------------------
                        }

                        pEffectedChar->m_EndurancePack.SetStateValue(iStateType, iIncValue);

                        /// 상태스킬이 걸릴경우 AVATAR 의 경우는 능력치 업데이트..
                        if (pEffectedChar->IsA(OBJ_USER)) {
                            ((CObjUSER*)pEffectedChar)->UpdateAbility();
                        }
                    }

                } else if (SKILL_TYPE(iSkillIDX) == SKILL_ACTION_SELF_BOUND
                    || SKILL_TYPE(iSkillIDX) == SKILL_ACTION_TARGET_BOUND) {
                    /// hp 는 계산식 적용..
                    int iIncValue = CCal::Get_SkillAdjustVALUE(pEffectedChar,
                        iSkillIDX,
                        i,
                        pEffectOfSkill->iCasterINT);

                    switch (SKILL_INCREASE_ABILITY(iSkillIDX, i)) {
                        case AT_HP:
                            // The packet's post-heal HP was applied to the shadow at
                            // receive (ReceiveHealCheckpoint); this action frame is
                            // where the player sees it. The locally derived amount is
                            // only the fallback for a payload without a checkpoint.
                            if (pEffectOfSkill->EffectOfSkill.m_iHP_AFTER <= 0
                                || !pEffectedChar->RevealAuthoritativeHPRaise(
                                    "heal action frame")) {
                                pEffectedChar->Add_HP(iIncValue);
                            }
                            break;
                        case AT_MP:
                            pEffectedChar->Add_MP(iIncValue);
                            break;
                        case AT_STAMINA:
                            /// 상태스킬이 걸릴경우 AVATAR 의 경우는 능력치 업데이트..
                            if (pEffectedChar->IsA(OBJ_USER)) {
                                ((CObjUSER*)pEffectedChar)
                                    ->AddCur_STAMINA(SKILL_INCREASE_ABILITY_VALUE(iSkillIDX, i));
                            }
                            break;
                        default:
                            g_itMGR.AppendChatMsg("몰르는거네 추가해라..",
                                IT_MGR::CHAT_TYPE_SYSTEM);
                            break;
                    }
                }
            }
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param stEFFECT_OF_SKILL*	pEffectOfSkill 스킬 결과 하나 처리..
/// @brief  : 스킬 결과 처리
//--------------------------------------------------------------------------------

void
CObjCHAR::ProcOneEffectedSkill(stEFFECT_OF_SKILL* pEffectOfSkill) {
    int iSkillIDX = pEffectOfSkill->iSkillIDX;
    int iObjIDX = pEffectOfSkill->EffectOfSkill.m_wObjectIDX;

    CObjCHAR* pChar = g_pObjMGR->Get_ClientCharOBJ(iObjIDX, true);

    if (pChar == NULL)
        return;

    /*
     *	범위 마법의 경우 m_nResultVALUE 가 데미지 이다.
     */
    if (pEffectOfSkill->bDamageOfSkill) {
        D3DXVECTOR3 pos = pChar->Get_CurPOS();

        if (!pEffectOfSkill->bDamageEventAlreadyQueued) {
            pChar->ConvertDamageOfSkillToDamage(pEffectOfSkill->EffectOfSkill,
                pEffectOfSkill->arrival_seq);
            pChar->PresentImmediateCombatDamage(this);
        } else {
            LogString(LOG_DEBUG_,
                "CombatTrace projectile status/effect applied after queued damage: caster %d target %d skill %d damage %d success_bits %d\n",
                this->Get_INDEX(),
                iObjIDX,
                iSkillIDX,
                pEffectOfSkill->EffectOfSkill.m_wDamage,
                static_cast<int>(pEffectOfSkill->EffectOfSkill.m_btSuccessBITS));
        }

        /// Damage of skill 에 실려오는 스킬적용결과 반영..
        ProcEffectOfSkillInDamageOfSkill(iSkillIDX, iObjIDX, pChar, pEffectOfSkill);

        if (!IsAreaSkillMiss(pEffectOfSkill->EffectOfSkill)) {
            pChar->ShowSkillHitFeedback(iSkillIDX);
        }

    } else /// 지속성이거나.. 상태를 바꾸는 스킬..
    {
        ApplyEffectOfSkill(iSkillIDX, iObjIDX, pChar, pEffectOfSkill);
    }
}

//--------------------------------------------------------------------------------
/// A skill's hit on this character: its hit effect (SKILL_HIT_EFFECT) and hit sound
/// (SKILL_HIT_SOUND, only with an effect, as it always was). Shown after the damage
/// is presented, by ProcOneEffectedSkill at the caster's action frame and by
/// Recv_gsv_DAMAGE_OF_SKILL for a payload that arrives after it.
//--------------------------------------------------------------------------------
void
CObjCHAR::ShowSkillHitFeedback(int iSkillIDX) {
    if (!this->IsVisible()) {
        return;
    }

    int iEffectIDX = SKILL_HIT_EFFECT(iSkillIDX);
    if (!iEffectIDX) {
        return;
    }

    CEffect* pHitEFT = g_pEffectLIST->Add_EffectWithIDX(iEffectIDX, true);
    if (pHitEFT) {
        if (SKILL_HIT_EFFECT_LINKED_POINT(iSkillIDX) == INVALID_DUMMY_POINT_NUM) {
            pHitEFT->LinkNODE(this->GetZMODEL());
        } else {
            this->LinkDummy(pHitEFT->GetZNODE(), SKILL_HIT_EFFECT_LINKED_POINT(iSkillIDX));
        }

        pHitEFT->SetParentCHAR(this);
        this->AddExternalEffect(pHitEFT);

        pHitEFT->UnlinkVisibleWorld();
        pHitEFT->InsertToScene();
    }

    if (SKILL_HIT_SOUND(iSkillIDX)) {
        if (this->IsUSER()) { // 자기 아바타인 경우에는 안3D 모드로 출력.
            g_pSoundLIST->IDX_PlaySound(SKILL_HIT_SOUND(iSkillIDX));
        } else {
            g_pSoundLIST->IDX_PlaySound3D(SKILL_HIT_SOUND(iSkillIDX), this->Get_CurPOS());
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 보관된 모든 스킬결과들을 이벤트 프레임에 처리한다.
//--------------------------------------------------------------------------------

bool
CObjCHAR::ProcEffectedSkill(bool bProjectileImpact,
    int iProjectileSkillIDX,
    int iProjectileTargetObjIDX) {
    bool bResult = false;

    std::vector<stEFFECT_OF_SKILL>::iterator begin = m_EffectedSkillList.begin();
    for (; begin != m_EffectedSkillList.end();) {
        stEFFECT_OF_SKILL* pEffectOfSkill = &(*begin);

        if (bProjectileImpact) {
            if (!pEffectOfSkill->bWaitForProjectileImpact) {
                ++begin;
                continue;
            }
            if (iProjectileSkillIDX && pEffectOfSkill->iSkillIDX != iProjectileSkillIDX) {
                ++begin;
                continue;
            }
            // Another target's payload waits for its own projectile -- unless it is a
            // status-only payload of this same skill: that is the skill's splash. A
            // type-3 skill with SKILL_SCOPE hits one target but the server spreads its
            // status to every enemy around it (Skill_ChangeIngSTATUS), and no projectile
            // ever flies at those, so they sat until the 10 s projectile timeout
            // (Photon Cannon's Accuracy Down, 2026-10-17). They land with the shot.
            if (iProjectileTargetObjIDX
                && pEffectOfSkill->EffectOfSkill.m_wObjectIDX != iProjectileTargetObjIDX
                && (pEffectOfSkill->bDamageOfSkill || !iProjectileSkillIDX
                    || SKILL_SCOPE(iProjectileSkillIDX) <= 0)) {
                ++begin;
                continue;
            }
        } else {
            if (pEffectOfSkill->bWaitForProjectileImpact) {
                ++begin;
                continue;
            }
        }

        ProcOneEffectedSkill(pEffectOfSkill);
        if (bProjectileImpact && pEffectOfSkill->bWaitForProjectileImpact) {
            ClearPendingProjectileSkill(pEffectOfSkill->EffectOfSkill.m_wObjectIDX,
                pEffectOfSkill->iSkillIDX);
            LogString(LOG_DEBUG_,
                "CombatTrace projectile impact consumed skill payload: caster %d target %d skill %d damage_queued %d\n",
                this->Get_INDEX(),
                pEffectOfSkill->EffectOfSkill.m_wObjectIDX,
                pEffectOfSkill->iSkillIDX,
                pEffectOfSkill->bDamageEventAlreadyQueued ? 1 : 0);
        }
        bResult = true;
        begin = m_EffectedSkillList.erase(begin);
    }

    if (m_EffectedSkillList.empty()) {
        SetEffectedSkillFlag(false);
    }
    return bResult;
}

// Process-wide arrival-order counter for HP-authoritative packets. The client is
// single-threaded for packet processing, so a strictly increasing value assigned in
// processing order reflects causal (TCP) arrival order across all defenders.
static uint32_t s_dwHPAuthoritySeq = 0;

uint32_t
CObjCHAR::NextHPAuthoritySeq() {
    return ++s_dwHPAuthoritySeq;
}

uint32_t
CObjCHAR::CurrentHPAuthoritySeq() {
    return s_dwHPAuthoritySeq;
}

void
CObjCHAR::PushCombatDamageEvent(const Rose::Combat::DamageEvent& event) {
    Rose::Combat::DamageEvent queuedEvent = event;
    queuedEvent.queued_at_ms = g_GameDATA.GetGameTime();
    // Immediate paths (FlatBuffer DamageEvent/CombatSwing, legacy melee) queue at
    // receive time, so stamp the arrival order here. Deferred skill hits set
    // arrival_seq at receive (carried through ConvertDamageOfSkillToDamage) and are
    // left untouched.
    if (queuedEvent.arrival_seq == 0) {
        queuedEvent.arrival_seq = NextHPAuthoritySeq();
    }
    m_CombatDamageQueue.push(queuedEvent);

    // Only the local player's monster crowd changes presentation timing. Count
    // confirmed attacks (including misses) even when their queue entries drain.
    if (this == g_pAVATAR && this->Get_HP() > DEAD_HP
        && (queuedEvent.presentation_kind == Rose::Combat::DamagePresentationKind::MeleeHitFrame
            || queuedEvent.presentation_kind == Rose::Combat::DamagePresentationKind::ProjectileImpact)) {
        CObjCHAR* pAttacker = g_pObjMGR->Get_CharOBJ(queuedEvent.attacker_id, false);
        if (pAttacker && pAttacker->IsA(OBJ_MOB)) {
            m_CombatCrowdTracker.observe(queuedEvent.attacker_id, queuedEvent.queued_at_ms);
            UpdateCombatCrowdState(queuedEvent.queued_at_ms);
        }
    }

    // Damage-meter tap: observation only. The meter copies what it needs and
    // never mutates the event, the queue, or any presentation state.
    CDamageMeter::GetInstance().OnCombatDamageEvent(queuedEvent, this);

    // The server has already committed a lethal hit on the local avatar. If the
    // presentation animation is destroyed before its hit frame (dropped swing
    // command, lost projectile, despawned attacker), no future event will fold
    // this death in -- arm the Proc() pending-death backstop now. Normal hit
    // frame presentation clears the flag well before the timeout fires.
    if (queuedEvent.lethal || queuedEvent.hp_after <= DEAD_HP) {
        if (this == g_pAVATAR) {
            // A lethal legacy skill payload that was tracked at receive has now
            // become a queued event; has_live_lethal_pending() covers it from here.
            if (m_iPendingLethalSkillPayloadCaster != 0
                && (int)queuedEvent.attacker_id == m_iPendingLethalSkillPayloadCaster) {
                ClearPendingLethalSkillPayload();
            }
            MarkPendingAuthoritativeDeath("lethal event queued");
        } else {
            m_bDead = true;
        }
    }
}

Rose::Combat::PresentationResult
CObjCHAR::PopCombatDamageEvent(int iAttacker, Rose::Combat::DamageEvent& event) {
    if (!m_CombatDamageQueue.pop_for_attacker(iAttacker, event)) {
        LogString(LOG_DEBUG_,
            "CombatTrace queued presentation miss: attacker %d target %d queue %d\n",
            iAttacker,
            this->Get_INDEX(),
            static_cast<int>(m_CombatDamageQueue.size()));
        return Rose::Combat::PresentationResult::NoEvent;
    }
    LogString(LOG_DEBUG_,
        "CombatTrace queued presentation pop: attacker %d target %d event %u seq %u kind %d damage %d hp_after %d\n",
        iAttacker,
        this->Get_INDEX(),
        event.event_id,
        event.defender_seq,
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after);
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

void
CObjCHAR::SetAuthoritativeHP(int hp) {
    m_iAuthoritativeHP = hp;
    m_bHasAuthoritativeHP = true;
}

void
CObjCHAR::SetAuthoritativeHPFromDamageEvent(const Rose::Combat::DamageEvent& event,
    bool bAllowRaise) {
    // Damage checkpoints normally only ever *lower* the shadow HP. hp_after is an
    // absolute snapshot from the instant the server applied the hit, and a queued
    // event's presentation is deferred to an animation/impact frame, so a stale
    // checkpoint that was allowed to raise HP would undo real damage -- and the
    // out-of-order drain-on-death path relies on lower-only to stay safe.
    //
    // The caller opts out of that rule only for a checkpoint it knows is fresh
    // (presented synchronously at receive, no deferral window). Without an upward
    // path the shadow HP cannot follow server-side healing that carries no sync of
    // its own -- potions, most visibly -- and every subsequent tick folds the
    // visible bar back down to the pre-heal value.
    if (!bAllowRaise && m_bHasAuthoritativeHP && event.hp_after > m_iAuthoritativeHP) {
        return;
    }

    SetAuthoritativeHP(event.hp_after);
    m_dwLastAuthoritativeDamageSeq = event.defender_seq;

    if (!bAllowRaise) {
        return;
    }

    // A checkpoint the caller vouched for is the newest authoritative HP the client
    // holds, so everything that arrived before it is older and may have been
    // superseded -- stamp the supersession clock the same way Reconcile_HP does.
    //
    // This is deliberately NOT conditional on the checkpoint having raised
    // m_iAuthoritativeHP. Queued events do not touch the shadow until they present,
    // so during a deferral window the shadow still holds the *pre-hit* HP and a
    // fresher checkpoint routinely reads as "lowering" against it while still being
    // above the queued hit's own checkpoint. Healing is detected checkpoint-against-
    // checkpoint by the `m_iAuthoritativeHP > event.hp_after` clause of
    // bStaleHealedCheckpoint at the older event's presentation, which is the only
    // moment both values are known: a later checkpoint sitting above an earlier one
    // can only mean the server healed in between. Gating the stamp on the shadow
    // instead missed exactly that case (authority 600, queued hit 400, heal back to
    // 600, tick 550 -> reads as lowering, never stamps, hit snaps the bar to 400).
    //
    // Stamp the event's own arrival order rather than a fresh counter so
    // supersession stays exact regardless of when the checkpoint is presented, and
    // never move the stamp backwards.
    if (event.arrival_seq > m_dwLastAuthoritativeSyncSeq) {
        m_dwLastAuthoritativeSyncSeq = event.arrival_seq;
    }
}

void
CObjCHAR::SetVisibleHPFromPresentation(int hp) {
    this->Set_HP(hp);
}

void
CObjCHAR::MarkPendingAuthoritativeDeath(const char* reason) {
    if (this->Get_HP() <= DEAD_HP) {
        m_bPendingAuthoritativeDeath = false;
        m_dwPendingAuthoritativeDeathTime = 0;
        return;
    }

    // Stamp only on the rising edge. The server can re-assert HP=0 every frame
    // (repeated SET_HPnMP while dead); resetting the clock on each call would keep
    // pushing the backstop timeout out forever and it would never fire.
    if (!m_bPendingAuthoritativeDeath) {
        m_dwPendingAuthoritativeDeathTime = g_GameDATA.GetGameTime();
    }
    m_bPendingAuthoritativeDeath = true;
    m_iPendingCombatHPCorrection = 0;
    LogString(LOG_DEBUG_,
        "Combat HP death correction deferred (%s): target %d visible hp %d authoritative hp %d queue %d last event %u seq %u crowd %d active attackers %d queued melee damage %lld max hp %d\n",
        reason ? reason : "unknown",
        this->Get_INDEX(),
        this->Get_HP(),
        m_iAuthoritativeHP,
        static_cast<int>(m_CombatDamageQueue.size()),
        m_dwLastPresentedDamageEventId,
        m_dwLastPresentedDamageSeq,
        m_CombatCrowdTracker.active() ? 1 : 0,
        static_cast<int>(m_CombatCrowdTracker.attacker_count()),
        static_cast<long long>(m_CombatDamageQueue.deferred_melee_damage(DEAD_HP)),
        this->Get_MaxHP());
}

void
CObjCHAR::ClearPendingAuthoritativeDeath() {
    m_bPendingAuthoritativeDeath = false;
    m_dwPendingAuthoritativeDeathTime = 0;
    ClearPendingLethalSkillPayload();
}

// The legacy skill path delivers a kill two steps apart: GSV_DAMAGE_OF_SKILL is
// received now, but its payload waits in the CASTER's m_EffectedSkillList until
// that caster's action frame (Terrasaurus King's Charge: 2 s). The FlatBuffer path
// arms pending death when the event is queued, i.e. at receive; the legacy path
// only did so when the payload was finally converted into a queued event. In the
// gap the server had already committed our death, so every hit frame of ours
// found no event and Hitted()'s NoEvent branch stayed silent -- the "phantom
// hits" the pending-dead MISS digit exists to replace. Arm it at receive, and
// remember the payload so the two places that must not act on a pending death
// while a real lethal presentation is still coming (the Proc() backstop and the
// backlog fold in ApplyPresentedCombatDamage) can see it before it is queued.
static const DWORD kLethalSkillPayloadHardCapMs = 6000; // == kStaleLethalSwingHardCapMs

void
CObjCHAR::MarkPendingLethalSkillPayload(CObjCHAR* pCaster) {
    if (this != g_pAVATAR || this->Get_HP() <= DEAD_HP) {
        return;
    }

    m_dwPendingLethalSkillPayloadTime = g_GameDATA.GetGameTime();
    m_iPendingLethalSkillPayloadCaster = pCaster ? pCaster->Get_INDEX() : 0;
    MarkPendingAuthoritativeDeath("lethal skill payload received");
    LogString(LOG_DEBUG_,
        "CombatTrace lethal skill payload pending: target %d caster %d visible hp %d\n",
        this->Get_INDEX(),
        m_iPendingLethalSkillPayloadCaster,
        this->Get_HP());
}

void
CObjCHAR::ClearPendingLethalSkillPayload() {
    m_dwPendingLethalSkillPayloadTime = 0;
    m_iPendingLethalSkillPayloadCaster = 0;
}

bool
CObjCHAR::HasLiveLethalSkillPayloadPending(DWORD now) const {
    if (m_dwPendingLethalSkillPayloadTime == 0) {
        return false;
    }
    if ((now - m_dwPendingLethalSkillPayloadTime) >= kLethalSkillPayloadHardCapMs) {
        return false;
    }
    CObjCHAR* pCaster = g_pObjMGR->Get_CharOBJ(m_iPendingLethalSkillPayloadCaster, true);
    return pCaster && pCaster->Get_HP() > DEAD_HP;
}

void
CObjCHAR::PresentPendingAuthoritativeDeath(CObjCHAR* pAtkOBJ, const char* reason) {
    if (this->Get_HP() <= DEAD_HP) {
        ClearPendingAuthoritativeDeath();
        return;
    }

    if (!m_bPendingAuthoritativeDeath && (!m_bHasAuthoritativeHP || m_iAuthoritativeHP > DEAD_HP)) {
        return;
    }

    uniDAMAGE rawDamage;
    rawDamage.m_wDamage = 0;
    rawDamage.m_wACTION |= DMG_ACT_DEAD;

    LogString(LOG_DEBUG_,
        "Combat HP death correction presented (%s): target %d attacker %d visible hp %d authoritative hp %d\n",
        reason ? reason : "unknown",
        this->Get_INDEX(),
        pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
        this->Get_HP(),
        m_iAuthoritativeHP);

    ClearPendingAuthoritativeDeath();
    m_iPendingCombatHPCorrection = 0;
    ApplyPresentedCombatFeedback(pAtkOBJ, rawDamage.m_wDamage, 0, true);
}

bool
CObjCHAR::ShouldSuppressOutgoingDamageForPendingDeath(CObjCHAR* pFromOBJ) const {
    if (!g_pAVATAR || !g_pAVATAR->HasPendingAuthoritativeDeath() || !pFromOBJ) {
        return false;
    }

    if (pFromOBJ == g_pAVATAR) {
        return true;
    }

    if (pFromOBJ->IsPET()) {
        CObjCART* pCart = (CObjCART*)pFromOBJ;
        return pCart->GetParent() == g_pAVATAR;
    }

    return false;
}

void
CObjCHAR::ApplyPresentedCombatFeedback(CObjCHAR* pAtkOBJ,
    uint32_t rawDamage,
    int damageValue,
    bool lethal) {
    if (this->Get_HP() <= DEAD_HP) {
        return;
    }

    if (IsA(OBJ_USER)) {
        g_pAVATAR->SetBattleTime(g_GameDATA.GetGameTime());
    }

    if (pAtkOBJ && pAtkOBJ->IsA(OBJ_USER)) {
        g_pAVATAR->SetBattleTime(g_GameDATA.GetGameTime());
    }

    uniDAMAGE Damage;
    Damage.m_wDamage = rawDamage;
    Damage.m_wVALUE = max(0, damageValue);

    if (lethal) {
        Damage.m_wACTION |= DMG_ACT_DEAD;
        this->Do_DeadAI(pAtkOBJ, Damage.m_wVALUE);

        m_bStopDead = (pAtkOBJ == this);
        this->Dead();
        if (m_bStopDead && (this->IsA(OBJ_USER) == false)) {
            m_pChangeVisibility = new CChangeVisibility(this, 5000, true);
            m_bStopDead = false;
        }

        if (pAtkOBJ) {
            if (g_pAVATAR && g_pAVATAR->Get_INDEX() == pAtkOBJ->Get_INDEX()) {
                switch (this->Get_TYPE()) {
                    case OBJ_MOB:
                        sprintf(g_MsgBuf, F_STR_SUCCESS_HUNT, this->Get_NAME());
                        break;

                    case OBJ_AVATAR:
                        sprintf(g_MsgBuf, F_STR_WIN_PVP, this->Get_NAME());
                        break;
                }

                g_itMGR.AppendChatMsg(g_MsgBuf, IT_MGR::CHAT_TYPE_SYSTEM);
            }

            if (pAtkOBJ->m_iServerTarget
                == g_pObjMGR->Get_ServerObjectIndex(this->Get_INDEX())) {
                pAtkOBJ->m_iServerTarget = 0;
            }

            pAtkOBJ->Do_KillAI(this, Damage.m_wVALUE);

#if defined(_GBC)
            if (GetPetMode() < 0) {
                Set_ModelDIR(pAtkOBJ->Get_CurPOS());
            }
#else
            Set_ModelDIR(pAtkOBJ->Get_CurPOS());
#endif

            if (this->IsA(OBJ_USER) == true && pAtkOBJ->IsA(OBJ_MOB)) {
                if (!(pAtkOBJ->m_EndurancePack.GetStateFlag() & ING_DEC_LIFE_TIME)) {
                    g_pAVATAR->Set_PenalEXP(3);
                }
            }
        }

        CDelayedExp::GetSingleton().GetExp(this->Get_INDEX());

        if (!m_FieldItemList.empty()) {
            DropFieldItemFromList();
        }

        return;
    }

    this->Do_DamagedAI(pAtkOBJ, Damage.m_wVALUE);

    // No hit reaction -- deliberately removed, mirroring CObjCHAR::Apply_DAMAGE on
    // the server. See the client CLAUDE.md "Hit reactions are gone" note for the
    // measurements; the short version is that it was a one-way, illegible mechanic
    // whose only mechanical effect was to make the staggered target attack sooner.
    //
    // The two sides MUST stay in agreement. A flinch on one side only desynchronises
    // the attack cadence between server and client, which is exactly the shape of the
    // client-only poison-tick stagger this removal also disposes of.
    //
    // Everything else about getting hit is unchanged: damage digit, hit effect, hit
    // sound and StartVibration() all still fire from Hitted().
}

void
CObjCHAR::ApplyPresentedCombatDamage(CObjCHAR* pAtkOBJ, Rose::Combat::DamageEvent& event) {
    // Heal-in-flight guard. This event's hp_after was the authoritative HP at the
    // instant the server applied the hit, but presentation is deferred to the
    // animation/impact frame. If a later authoritative sync (heal, potion, regen)
    // arrived in that window AND raised HP above the checkpoint, the checkpoint is
    // stale: dropping the bar to it would overshoot down and snap back up on the
    // next sync. Detect via arrival order (TCP-ordered, single-threaded receive) and
    // honor the fresher authoritative HP instead. Only fires when the fresher value
    // is higher than the checkpoint, so normal "no sync yet" hits are untouched and
    // later-and-lower syncs keep flowing through the existing checkpoint fold.
    // A monster's held drain heal (ReceiveDrainHealCheckpoint): a hit the server
    // applied before the heal presents against its own checkpoint -- no guard, no
    // floor, the shadow left at the healed value -- and RevealDrainHeal raises the
    // bar when the drain lands. Always false for players and the avatar, so the two
    // tests below are unchanged for them.
    const bool bBeforeHeldDrainHeal = IsBeforeHeldDrainHeal(event);
    const bool bStaleHealedCheckpoint =
        !bBeforeHeldDrainHeal
        && m_bHasAuthoritativeHP
        && event.arrival_seq != 0
        && m_dwLastAuthoritativeSyncSeq > event.arrival_seq
        && m_iAuthoritativeHP > event.hp_after;
    // Any later authoritative checkpoint (sync or status tick) was taken after the
    // server applied this hit, so it already includes it -- whichever way it moved.
    // The heal case above is one instance; the other is a DoT tick landing while a
    // deferred skill hit waits for its caster's action frame: the tick pins the bar
    // to the lower truth, and the hit then took its digit off again (Rot Tracker,
    // 2026-09-29: 459 - 541 = -82 while the server had the player alive).
    const bool bSupersededCheckpoint =
        !bBeforeHeldDrainHeal
        && m_bHasAuthoritativeHP
        && event.arrival_seq != 0
        && m_dwLastAuthoritativeSyncSeq > event.arrival_seq;

    // StatusTick is the one checkpoint that may raise the shadow HP. It is produced
    // only by Give_STATUS_DAMAGE and presented synchronously in recv_damage_event,
    // so it never waits on an animation frame and is fresh by construction. Letting
    // it raise pins the bar to server truth in both directions during a DoT, which
    // is what keeps potion healing visible while poisoned: the server applies potion
    // HP between syncs, and poison also suppresses the natural-regen sync that used
    // to be the only thing carrying that healing to the client.
    const bool bFreshCheckpoint =
        event.presentation_kind == Rose::Combat::DamagePresentationKind::StatusTick;

    if (bBeforeHeldDrainHeal) {
        LogString(LOG_DEBUG_,
            "CombatTrace hit before held drain heal: target %d event %u arrival %u hp_after %d held hp %d visible hp %d\n",
            this->Get_INDEX(),
            event.event_id,
            event.arrival_seq,
            event.hp_after,
            m_iAuthoritativeHP,
            this->Get_HP());
    } else if (!bStaleHealedCheckpoint) {
        SetAuthoritativeHPFromDamageEvent(event, bFreshCheckpoint);
    } else {
        LogString(LOG_DEBUG_,
            "Combat HP heal-in-flight guard: target %d event %u seq %u arrival %u last sync %u stale hp_after %d fresher authoritative hp %d visible hp %d\n",
            this->Get_INDEX(),
            event.event_id,
            event.defender_seq,
            event.arrival_seq,
            m_dwLastAuthoritativeSyncSeq,
            event.hp_after,
            m_iAuthoritativeHP,
            this->Get_HP());
    }
    m_dwLastPresentedDamageEventId = event.event_id;
    m_dwLastPresentedDamageSeq = event.defender_seq;

    const int visibleBefore = this->Get_HP();
    const int displayDamage = max(0, static_cast<int>(event.damage_value));

    // Pending authoritative death is normally folded into the next incoming hit
    // (a death announced by a stat sync has no consumer of its own). Not when the
    // killing blow itself is still queued behind this event, though: then this is
    // simply the earlier swing of a two-swing backlog, and folding here shows the
    // death at the wrong HP with the wrong digit (2026-09-14, Terrasaurus King:
    // event 116 for 477 presented death from a visible 843 while the real 619
    // killing blow, event 119, sat queued for its hit frame one second later).
    // The lethal event keeps its own presentation; the stale-lethal fallback and
    // the Proc() backstop still cover it if that consumer never fires.
    const bool bLethalStillQueued = this == g_pAVATAR
        && (m_CombatDamageQueue.has_lethal_pending(DEAD_HP)
            || HasLiveLethalSkillPayloadPending(g_GameDATA.GetGameTime()));
    bool lethal = event.lethal || event.hp_after <= DEAD_HP
        || ((m_bPendingAuthoritativeDeath || (m_bHasAuthoritativeHP && m_iAuthoritativeHP <= DEAD_HP))
            && displayDamage > 0 && !bLethalStillQueued);
    if (bLethalStillQueued && !lethal && m_bPendingAuthoritativeDeath) {
        LogString(LOG_DEBUG_,
            "CombatTrace pending death left to queued lethal event: target %d event %u seq %u damage %d hp_after %d visible hp %d\n",
            this->Get_INDEX(),
            event.event_id,
            event.defender_seq,
            displayDamage,
            event.hp_after,
            visibleBefore);
    }

    if (displayDamage <= 0 && !lethal) {
        return;
    }

    int hpDelta = displayDamage;
    int hpAfterDelta = visibleBefore;
    if (lethal) {
        hpDelta = max(hpDelta, visibleBefore - DEAD_HP);
        m_iPendingCombatHPCorrection = 0;
    } else if (hpDelta > 0) {
        // A hit the server did not call lethal leaves at least 1 HP on the bar.
        // DEAD_HP is -30000, so the old DEAD_HP + 1 floor let a double-counted digit
        // show a living player at a negative bar.
        hpAfterDelta = max(1, visibleBefore - hpDelta);
    }

    if (!m_CombatDamageQueue.has_pending_damage()) {
        // For a stale-healed checkpoint the freshest truth is the later sync's HP,
        // not the event's outdated hp_after. The overshoot-clamp below then raises
        // the visible bar to it (digit still shows the full hit).
        int authoritativeTargetHP = bStaleHealedCheckpoint ? m_iAuthoritativeHP : event.hp_after;
        if (m_bHasAuthoritativeHP) {
            authoritativeTargetHP = min(authoritativeTargetHP, m_iAuthoritativeHP);
        }

        if (authoritativeTargetHP <= DEAD_HP) {
            if (!lethal) {
                LogString(LOG_DEBUG_,
                    "Combat HP correction folded lethal checkpoint: visible hp %d post delta hp %d authoritative hp %d event %u seq %u\n",
                    visibleBefore,
                    hpAfterDelta,
                    authoritativeTargetHP,
                    event.event_id,
                    event.defender_seq);
            }
            lethal = true;
            hpDelta = max(hpDelta, visibleBefore - DEAD_HP);
            m_iPendingCombatHPCorrection = 0;
        } else if (!lethal && hpDelta > 0) {
            if (hpAfterDelta > authoritativeTargetHP) {
                const int foldedCorrection = hpAfterDelta - authoritativeTargetHP;
                hpDelta += foldedCorrection;
                hpAfterDelta = authoritativeTargetHP;
                m_iPendingCombatHPCorrection = 0;
                LogString(LOG_DEBUG_,
                    "Combat HP correction folded checkpoint: visible hp %d post delta hp %d authoritative hp %d correction %d event %u seq %u\n",
                    visibleBefore,
                    hpAfterDelta,
                    authoritativeTargetHP,
                    foldedCorrection,
                    event.event_id,
                    event.defender_seq);
            } else if (hpAfterDelta < authoritativeTargetHP) {
                const int overshoot = authoritativeTargetHP - hpAfterDelta;
                hpAfterDelta = authoritativeTargetHP;
                m_iPendingCombatHPCorrection = 0;
                LogString(LOG_DEBUG_,
                    "Combat HP correction clamped overshoot: visible hp %d post delta hp %d authoritative hp %d overshoot %d event %u seq %u\n",
                    visibleBefore,
                    hpAfterDelta,
                    authoritativeTargetHP,
                    overshoot,
                    event.event_id,
                    event.defender_seq);
            } else {
                m_iPendingCombatHPCorrection = 0;
            }
        }
    }

    // Heal-in-flight visible floor (independent of queue state). The overshoot-clamp
    // above only raises the bar to the fresher authoritative HP when the queue is
    // otherwise empty. With another hit still in flight (multi-hit skill, or a melee
    // swing queued alongside the skill) that block is skipped, so a stale-healed
    // checkpoint would still dip the bar by this digit and snap back up on the next
    // reconcile -- the exact artifact the guard exists to prevent. The guard already
    // proved a later sync superseded this checkpoint and raised HP above it, so hold
    // the visible bar at the fresher authoritative HP now. Bounded by visibleBefore so
    // a damage presentation never visibly heals; digit is unchanged; lethal already
    // forced death above.
    // Same floor for any superseded checkpoint (see bSupersededCheckpoint): the later
    // checkpoint already counts this hit, so the bar may not go below it.
    if (bSupersededCheckpoint && !lethal && m_bHasAuthoritativeHP) {
        const int floorHP = min(visibleBefore, m_iAuthoritativeHP);
        if (hpAfterDelta < floorHP) {
            LogString(LOG_DEBUG_,
                "Combat HP superseded-checkpoint floor: target %d event %u arrival %u last sync %u visible hp %d post delta hp %d floor %d\n",
                this->Get_INDEX(),
                event.event_id,
                event.arrival_seq,
                m_dwLastAuthoritativeSyncSeq,
                visibleBefore,
                hpAfterDelta,
                floorHP);
            hpAfterDelta = floorHP;
        }
    }

    uniDAMAGE displayedDamage;
    displayedDamage.m_wDamage = event.raw_damage;
    displayedDamage.m_wVALUE = displayDamage;
    if (lethal) {
        displayedDamage.m_wACTION |= DMG_ACT_DEAD;
    }
    event.raw_damage = displayedDamage.m_wDamage;
    event.lethal = lethal;

    this->ApplyPresentedCombatFeedback(pAtkOBJ, event.raw_damage, displayDamage, lethal);

    if (!lethal) {
        this->SetVisibleHPFromPresentation(hpAfterDelta);
    } else {
        ClearPendingAuthoritativeDeath();
    }

    DeferCombatHPDriftIfIdle("damage presentation");
}

Rose::Combat::PresentationResult
CObjCHAR::PresentImmediateCombatDamage(CObjCHAR* pAtkOBJ) {
    Rose::Combat::DamageEvent event;
    if (!m_CombatDamageQueue.pop_immediate(event)) {
        LogString(LOG_DEBUG_,
            "CombatTrace immediate presentation skipped: attacker %d target %d queue %d\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            static_cast<int>(m_CombatDamageQueue.size()));
        return Rose::Combat::PresentationResult::NoEvent;
    }

    if (event.presentation_kind == Rose::Combat::DamagePresentationKind::ProjectileImpact) {
        PushCombatDamageEvent(event);
        LogString(LOG_DEBUG_,
            "CombatTrace immediate presentation blocked projectile event: attacker %d target %d event %u damage %d\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            event.event_id,
            event.damage_value);
        return Rose::Combat::PresentationResult::NoEvent;
    }

    LogString(LOG_DEBUG_,
        "CombatTrace immediate presentation pop: attacker %d target %d event %u seq %u kind %d damage %d hp_after %d\n",
        pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
        this->Get_INDEX(),
        event.event_id,
        event.defender_seq,
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after);
    ApplyPresentedCombatDamage(pAtkOBJ, event);
    CreateImmediateDigitEffect(event.raw_damage);
    PresentImmediateCriticalHitFeedback(pAtkOBJ, event.raw_damage);
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

Rose::Combat::PresentationResult
CObjCHAR::PresentQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ) {
    Rose::Combat::DamageEvent event;
    const int iAttacker = pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0;
    if (!m_CombatDamageQueue.pop_for_attacker(iAttacker, event)) {
        LogString(LOG_DEBUG_,
            "CombatTrace confirmed presentation miss: attacker %d target %d queue %d\n",
            iAttacker,
            this->Get_INDEX(),
            static_cast<int>(m_CombatDamageQueue.size()));
        return Rose::Combat::PresentationResult::NoEvent;
    }

    LogString(LOG_DEBUG_,
        "CombatTrace confirmed presentation pop: attacker %d target %d event %u seq %u kind %d damage %d hp_after %d\n",
        iAttacker,
        this->Get_INDEX(),
        event.event_id,
        event.defender_seq,
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after);
    if (pAtkOBJ) {
        pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
    }
    ApplyPresentedCombatDamage(pAtkOBJ, event);
    CreateImmediateDigitEffect(event.raw_damage);
    PresentImmediateCriticalHitFeedback(pAtkOBJ, event.raw_damage);
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

// Crowd mode follows recent confirmed monster attacks, independently of the
// queue. Update from Proc too: the one-second exit delay must run with no hits.
void
CObjCHAR::UpdateCombatCrowdState(DWORD now) {
    if (this != g_pAVATAR) {
        return;
    }

    const bool wasActive = m_CombatCrowdTracker.active();
    if (this->Get_HP() <= DEAD_HP) {
        m_CombatCrowdTracker.clear();
    } else {
        m_CombatCrowdTracker.update(now, [](uint32_t attacker) {
            CObjCHAR* pAttacker = g_pObjMGR->Get_CharOBJ(attacker, false);
            return pAttacker && pAttacker->IsA(OBJ_MOB) && !pAttacker->IsPresentedDead();
        });
    }

    if (wasActive != m_CombatCrowdTracker.active()) {
        LogString(LOG_DEBUG_,
            "CombatTrace crowd drain %s: target %d active attackers %d queued attackers %d queue %d visible hp %d max hp %d queued melee damage %lld target damage %d recent ms %u exit ms %u\n",
            m_CombatCrowdTracker.active() ? "opened" : "closed",
            this->Get_INDEX(),
            static_cast<int>(m_CombatCrowdTracker.attacker_count()),
            static_cast<int>(m_CombatDamageQueue.deferred_attacker_count()),
            static_cast<int>(m_CombatDamageQueue.size()),
            this->Get_HP(),
            this->Get_MaxHP(),
            static_cast<long long>(m_CombatDamageQueue.deferred_melee_damage(DEAD_HP)),
            Rose::Combat::CombatCrowdDrainBudget::target_damage(this->Get_MaxHP()),
            Rose::Combat::CombatCrowdTracker::kRecentAttackMs,
            Rose::Combat::CombatCrowdTracker::kExitDelayMs);
    }
}

int
CObjCHAR::DrainCrowdedCombatDamage() {
    const DWORD now = g_GameDATA.GetGameTime();
    UpdateCombatCrowdState(now);
    if (this != g_pAVATAR || !m_CombatCrowdTracker.active()) {
        return 0;
    }

    const int visibleBefore = this->Get_HP();
    const int maxHP = this->Get_MaxHP();
    const int64_t damageBefore = m_CombatDamageQueue.deferred_melee_damage(DEAD_HP);
    Rose::Combat::CombatCrowdDrainBudget budget;
    Rose::Combat::DamageEvent event;
    while (this->Get_HP() > DEAD_HP
        && budget.can_drain(m_CombatDamageQueue.deferred_melee_damage(DEAD_HP), maxHP)
        && m_CombatDamageQueue.pop_oldest_deferred_melee(DEAD_HP, event)) {
        CObjCHAR* pAtkOBJ = g_pObjMGR->Get_CharOBJ(event.attacker_id, false);
        if (pAtkOBJ) {
            pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
        }

        LogString(LOG_DEBUG_,
            "CombatTrace crowd drain pop: attacker %d target %d event %u seq %u damage %d hp_after %d age %u attackers %d queue %d\n",
            event.attacker_id,
            this->Get_INDEX(),
            event.event_id,
            event.defender_seq,
            event.damage_value,
            event.hp_after,
            (unsigned int)(now - event.queued_at_ms),
            static_cast<int>(m_CombatCrowdTracker.attacker_count()),
            static_cast<int>(m_CombatDamageQueue.size()));

        // Use the existing presenter for healing-order and HP reconciliation.
        // Extra hits get digits only, without stripping buffs or duplicating hit
        // effects/sounds. Zero-damage entries advance checkpoints silently, under
        // a separate work cap; they cannot consume all six positive digit slots.
        ApplyPresentedCombatDamage(pAtkOBJ, event);
        if (event.damage_value > 0) {
            CreateImmediateDigitEffect(event.raw_damage);
        }
        budget.record(event.damage_value);
    }

    if (budget.events() > 0) {
        LogString(LOG_DEBUG_,
            "CombatTrace crowd drain batch: target %d active attackers %d events %d digits %d queued damage before %lld after %lld target damage %d visible hp before %d after %d authoritative hp %d queue %d\n",
            this->Get_INDEX(),
            static_cast<int>(m_CombatCrowdTracker.attacker_count()),
            budget.events(),
            budget.damage_digits(),
            static_cast<long long>(damageBefore),
            static_cast<long long>(m_CombatDamageQueue.deferred_melee_damage(DEAD_HP)),
            Rose::Combat::CombatCrowdDrainBudget::target_damage(maxHP),
            visibleBefore,
            this->Get_HP(),
            m_iAuthoritativeHP,
            static_cast<int>(m_CombatDamageQueue.size()));
    }
    return budget.events();
}

int
CObjCHAR::DiscardQueuedProjectileDamageFromAttacker(CObjCHAR* pAtkOBJ, const char* reason) {
    Rose::Combat::DamageEvent event;
    const int iAttacker = pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0;
    int iDiscarded = 0;
    while (m_CombatDamageQueue.discard_for_attacker_kind(iAttacker,
        Rose::Combat::DamagePresentationKind::ProjectileImpact,
        &event)) {
        ++iDiscarded;
        if (pAtkOBJ) {
            pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
        }
        if (this != g_pAVATAR && this->Get_HP() > DEAD_HP
            && (event.lethal || event.hp_after <= DEAD_HP)) {
            ApplyPresentedCombatDamage(pAtkOBJ, event);
            CreateImmediateDigitEffect(event.raw_damage);
        } else {
            // The avatar's own death stays on the pending-death path: with this
            // event gone has_live_lethal_pending() is false and the Proc() backstop
            // presents it after its ordinary 1.5 s grace instead of the 6 s cap.
            SetAuthoritativeHPFromDamageEvent(event);
        }
        LogString(LOG_DEBUG_,
            "CombatTrace queued projectile damage released: attacker %d target %d damage %d hp_after %d event %u seq %u reason %s\n",
            iAttacker,
            this->Get_INDEX(),
            event.damage_value,
            event.hp_after,
            event.event_id,
            event.defender_seq,
            reason ? reason : "");
    }
    if (iDiscarded) {
        DeferCombatHPDriftIfIdle(reason ? reason : "projectile cast abandoned");
    }
    return iDiscarded;
}

Rose::Combat::PresentationResult
CObjCHAR::DiscardQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ) {
    Rose::Combat::DamageEvent event;
    const int iAttacker = pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0;
    if (!m_CombatDamageQueue.discard_for_attacker(iAttacker, &event)) {
        return Rose::Combat::PresentationResult::NoEvent;
    }

    if (pAtkOBJ) {
        pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
    }

    if (this != g_pAVATAR
        && this->Get_HP() > DEAD_HP
        && (event.lethal || event.hp_after <= DEAD_HP)) {
        LogString(LOG_DEBUG_,
            "CombatTrace lethal queued projectile damage presented on discard: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u\n",
            iAttacker,
            this->Get_INDEX(),
            static_cast<int>(event.presentation_kind),
            event.damage_value,
            event.hp_after,
            event.event_id,
            event.defender_seq);
        ApplyPresentedCombatDamage(pAtkOBJ, event);
        CreateImmediateDigitEffect(event.raw_damage);
        return Rose::Combat::CombatPresentationQueue::result_for(event);
    }

    SetAuthoritativeHPFromDamageEvent(event);
    DeferCombatHPDriftIfIdle("projectile damage discarded");
    LogString(LOG_DEBUG_,
        "CombatTrace queued projectile damage discarded without impact: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u\n",
        iAttacker,
        this->Get_INDEX(),
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after,
        event.event_id,
        event.defender_seq);
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

// By-id sibling of PresentQueuedCombatDamageFromAttacker: the caller knows exactly
// which event it owes (the attacker's pending confirmed swing) and is presenting it
// outside a hit frame. Everything downstream is the normal presentation path --
// ApplyPresentedCombatDamage handles the checkpoint fold, the lethal branch and
// the avatar's pending-death bookkeeping, so a pre-empted killing blow presents the
// death here the same way a hit frame would.
Rose::Combat::PresentationResult
CObjCHAR::PresentQueuedCombatDamageEvent(uint32_t eventId, CObjCHAR* pAtkOBJ, const char* reason) {
    Rose::Combat::DamageEvent event;
    if (!m_CombatDamageQueue.discard_event(eventId, &event)) {
        LogString(LOG_DEBUG_,
            "CombatTrace pre-empted swing present missed event: attacker %d target %d event %u reason %s queue %d\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            eventId,
            reason ? reason : "",
            static_cast<int>(m_CombatDamageQueue.size()));
        return Rose::Combat::PresentationResult::NoEvent;
    }

    if (pAtkOBJ) {
        pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
    }

    LogString(LOG_DEBUG_,
        "CombatTrace pre-empted swing presented: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u reason %s\n",
        pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
        this->Get_INDEX(),
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after,
        event.event_id,
        event.defender_seq,
        reason ? reason : "");
    ApplyPresentedCombatDamage(pAtkOBJ, event);
    CreateImmediateDigitEffect(event.raw_damage);
    PresentImmediateCriticalHitFeedback(pAtkOBJ, event.raw_damage);
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

Rose::Combat::PresentationResult
CObjCHAR::DiscardQueuedCombatDamageEvent(uint32_t eventId, CObjCHAR* pAtkOBJ, const char* reason) {
    Rose::Combat::DamageEvent event;
    if (!m_CombatDamageQueue.discard_event(eventId, &event)) {
        LogString(LOG_DEBUG_,
            "CombatTrace queued damage discard missed event: attacker %d target %d event %u reason %s queue %d\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            eventId,
            reason ? reason : "",
            static_cast<int>(m_CombatDamageQueue.size()));
        return Rose::Combat::PresentationResult::NoEvent;
    }

    if (pAtkOBJ) {
        pAtkOBJ->ClearPendingCombatSwingPresentation(event.event_id);
    }

    if (this == g_pAVATAR && (event.lethal || event.hp_after <= DEAD_HP)) {
        SetAuthoritativeHPFromDamageEvent(event);
        MarkPendingAuthoritativeDeath(reason ? reason : "queued lethal damage discarded");
        PresentPendingAuthoritativeDeath(pAtkOBJ,
            reason ? reason : "queued lethal damage discarded");
        LogString(LOG_DEBUG_,
            "CombatTrace lethal avatar queued damage presented on exact discard: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u reason %s\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            static_cast<int>(event.presentation_kind),
            event.damage_value,
            event.hp_after,
            event.event_id,
            event.defender_seq,
            reason ? reason : "");
        return Rose::Combat::CombatPresentationQueue::result_for(event);
    }

    if (this != g_pAVATAR
        && this->Get_HP() > DEAD_HP
        && (event.lethal || event.hp_after <= DEAD_HP)) {
        LogString(LOG_DEBUG_,
            "CombatTrace lethal queued damage presented on exact discard: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u reason %s\n",
            pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
            this->Get_INDEX(),
            static_cast<int>(event.presentation_kind),
            event.damage_value,
            event.hp_after,
            event.event_id,
            event.defender_seq,
            reason ? reason : "");
        ApplyPresentedCombatDamage(pAtkOBJ, event);
        CreateImmediateDigitEffect(event.raw_damage);
        return Rose::Combat::CombatPresentationQueue::result_for(event);
    }

    SetAuthoritativeHPFromDamageEvent(event);
    DeferCombatHPDriftIfIdle(reason ? reason : "queued damage discarded");
    LogString(LOG_DEBUG_,
        "CombatTrace queued damage discarded without presentation: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u reason %s\n",
        pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0,
        this->Get_INDEX(),
        static_cast<int>(event.presentation_kind),
        event.damage_value,
        event.hp_after,
        event.event_id,
        event.defender_seq,
        reason ? reason : "");
    return Rose::Combat::CombatPresentationQueue::result_for(event);
}

void
CObjCHAR::DrainQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ, bool bAllowDeathPresentation) {
    const int iAttacker = pAtkOBJ ? pAtkOBJ->Get_INDEX() : 0;
    // Dead()/Del_Object call here even with no queued damage. Forget membership
    // before the slot can be reused by a monster that never attacked the avatar.
    m_CombatCrowdTracker.forget(iAttacker);
    UpdateCombatCrowdState(g_GameDATA.GetGameTime());
    Rose::Combat::DamageEvent event;
    int iDrained = 0;
    bool bLethalOrphan = false;

    // An attacker that dies mid-swing never reaches its hit frame, so the server
    // damage it already queued on us would orphan in the queue forever. A lingering
    // entry keeps has_pending_damage() true, which gates off BOTH reconciliation
    // paths (DeferCombatHPDriftIfIdle and the checkpoint fold in
    // ApplyPresentedCombatDamage). Remove the orphan(s) so the next presented hit
    // can fold the lost HP back in.
    while (m_CombatDamageQueue.discard_for_attacker(iAttacker, &event)) {
        ++iDrained;
        SetAuthoritativeHPFromDamageEvent(event);
        if (event.lethal || event.hp_after <= DEAD_HP) {
            bLethalOrphan = true;
        }
        LogString(LOG_DEBUG_,
            "CombatTrace queued damage drained on attacker death: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u\n",
            iAttacker,
            this->Get_INDEX(),
            static_cast<int>(event.presentation_kind),
            event.damage_value,
            event.hp_after,
            event.event_id,
            event.defender_seq);
    }

    if (iDrained == 0) {
        return;
    }

    // Mutual death: the dead attacker's orphaned hit was lethal to the local
    // avatar. The attacker is being interrupted into its death motion this very
    // frame and will never reach a hit frame, so no future incoming hit can fold
    // our death in. Present the mutual death now (we already hold the authoritative
    // lethal event and the killer object) instead of stranding the avatar
    // pending-dead / frozen. If this is somehow not reached, the Proc() backstop
    // timeout still catches it.
    //
    // The caller opts out when it is tearing the attacker object down
    // (CObjectMANAGER::Del_Object). Presenting a death from inside object
    // destruction would re-enter Dead() -> ClearAllEntityList() on a half-deleted
    // world; the Proc() pending-death backstop -- already armed by
    // PushCombatDamageEvent when the lethal event was queued -- presents it a frame
    // later instead.
    if (bLethalOrphan && this == g_pAVATAR && bAllowDeathPresentation) {
        MarkPendingAuthoritativeDeath("attacker died mid-swing");
        PresentPendingAuthoritativeDeath(pAtkOBJ, "attacker died mid-swing");
    } else {
        if (bLethalOrphan && this == g_pAVATAR) {
            MarkPendingAuthoritativeDeath("attacker object destroyed mid-swing");
        }
        DeferCombatHPDriftIfIdle("attacker died mid-swing");
    }
}

void
CObjCHAR::DeferCombatHPDriftIfIdle(const char* reason) {
    if (!m_bHasAuthoritativeHP || m_CombatDamageQueue.has_pending_damage()) {
        return;
    }

    const int visibleHP = this->Get_HP();
    if (visibleHP <= m_iAuthoritativeHP) {
        return;
    }

    const int correctionValue = visibleHP - m_iAuthoritativeHP;
    if (correctionValue <= 0) {
        return;
    }

    if (m_iPendingCombatHPCorrection == correctionValue) {
        return;
    }

    m_iPendingCombatHPCorrection = correctionValue;

    LogString(LOG_DEBUG_,
        "Combat HP correction deferred (%s): visible hp %d authoritative hp %d pending correction %d queue %d last event %u seq %u\n",
        reason ? reason : "unknown",
        visibleHP,
        m_iAuthoritativeHP,
        m_iPendingCombatHPCorrection,
        static_cast<int>(m_CombatDamageQueue.size()),
        m_dwLastPresentedDamageEventId,
        m_dwLastPresentedDamageSeq);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 모든 데이지 처리( 죽거나.. 뭐 그런 상황에서.. 정리 )
//--------------------------------------------------------------------------------

void
CObjCHAR::ClearAllDamage() {
    m_CombatDamageQueue.clear();
    m_iPendingCombatHPCorrection = 0;
    ClearPendingAuthoritativeDeath();
    m_iQueuedSkillStarts = 0;
    // Death / revive resets combat presentation wholesale; a flinch deferred behind
    // a swing that no longer exists must not survive into the next life.
    m_bOwedHitReaction = false;
    // Recent attackers and the exit timer must not survive death/revive/zone reset.
    m_CombatCrowdTracker.clear();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  WORD wDamage 적용 데미지
/// @brief  : 타격치 바로 표시
//--------------------------------------------------------------------------------

void
CObjCHAR::CreateImmediateDigitEffect(int wDamage) {
    /// 타격수치 바로적용.. 적당한 장소가 없다 일단 여기에..
    uniDAMAGE Damage;
    Damage.m_wDamage = wDamage;
    D3DXVECTOR3 pos = this->Get_CurPOS();
    g_UIMed.CreateDamageDigit(Damage.m_wVALUE,
        pos.x,
        pos.y,
        GetOverheadZ(),
        this->IsA(OBJ_USER));
}

void
CObjCHAR::SetPendingMountedAttackTarget(int iServerTarget, DWORD dwTime) {
    m_iPendingMountedAttackTarget = iServerTarget;
    m_dwPendingMountedAttackTime = dwTime;
}

void
CObjCHAR::ClearPendingMountedAttackTarget() {
    m_iPendingMountedAttackTarget = 0;
    m_dwPendingMountedAttackTime = 0;
}

bool
CObjCHAR::HasPendingMountedAttackTarget(int iServerTarget, DWORD dwNow, DWORD dwWindow) const {
    if (m_iPendingMountedAttackTarget != iServerTarget || m_dwPendingMountedAttackTime == 0) {
        return false;
    }

    return (dwNow - m_dwPendingMountedAttackTime) < dwWindow;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  gsv_DAMAGE_OF_SKILL stDamageOfSkill damage of kill 정보
/// @brief  : Damage_of_Skill => 일반 데미지로 전환저장..
//--------------------------------------------------------------------------------

void
CObjCHAR::ConvertDamageOfSkillToDamage(gsv_DAMAGE_OF_SKILL stDamageOfSkill, uint32_t arrivalSeq) {
    uniDAMAGE Damage;
    Damage.m_wDamage = stDamageOfSkill.m_wDamage;

    CObjCHAR* pAtkOBJ;

    pAtkOBJ = g_pObjMGR->Get_ClientCharOBJ(stDamageOfSkill.m_wSpellObjIDX, false);

    if (pAtkOBJ) {
        // Same id space as the server's swings -- see kClientSyntheticEventIdBase.
        // This is the counter that was observed colliding: legacy skill hits were
        // numbered 1, 2, 3 ... while live server swing ids sat in the same range.
        static uint32_t s_LegacySkillDamageEventId =
            Rose::Combat::kClientSyntheticEventIdBase + 5000000;

        Rose::Combat::DamageEvent event;
        event.event_id = s_LegacySkillDamageEventId++;
        event.defender_seq = event.event_id;
        event.attacker_id = g_pObjMGR->Get_ClientObjectIndex(stDamageOfSkill.m_wSpellObjIDX);
        event.defender_id = this->Get_INDEX();
        event.skill_id = stDamageOfSkill.m_nSkillIDX;
        event.raw_damage = stDamageOfSkill.m_wDamage;
        event.damage_value = Damage.m_wVALUE;
        event.hp_after = (Damage.m_wACTION & DMG_ACT_DEAD) ? DEAD_HP : stDamageOfSkill.m_iHP_AFTER;
        // arrivalSeq != 0 for deferred hits (captured at receive); 0 lets
        // PushCombatDamageEvent stamp it now for immediate skill paths.
        event.arrival_seq = arrivalSeq;
        event.presentation_kind =
            IsProjectilePresentedSkillDamage(stDamageOfSkill.m_nSkillIDX)
            ? Rose::Combat::DamagePresentationKind::ProjectileImpact
            : Rose::Combat::DamagePresentationKind::Immediate;
        event.lethal = (Damage.m_wACTION & DMG_ACT_DEAD) != 0;
        PushCombatDamageEvent(event);
        LogString(LOG_DEBUG_,
            "CombatTrace skill damage queued: caster %d target %d skill %d type %d bullet %d kind %d damage %d hp_after %d event %u\n",
            static_cast<int>(stDamageOfSkill.m_wSpellObjIDX),
            static_cast<int>(stDamageOfSkill.m_wObjectIDX),
            static_cast<int>(stDamageOfSkill.m_nSkillIDX),
            SKILL_TYPE(stDamageOfSkill.m_nSkillIDX),
            SKILL_BULLET_NO(stDamageOfSkill.m_nSkillIDX),
            static_cast<int>(event.presentation_kind),
            event.damage_value,
            event.hp_after,
            event.event_id);
        return;
    }
}

bool
CObjCHAR::IsProjectilePresentedSkillDamage(int iSkillIDX) {
    // Target-bound (instant + duration) and target-state-duration skills —
    // e.g. Fire Ring (TYPE_09 defense-down), single-target buffs/debuffs —
    // are drained at the caster's action frame in cobjchar_actionframe.cpp
    // (ActionSkill, frame 24: SKILL_ACTION_TARGET_BOUND* → ProcEffectedSkill()
    // without bProjectileImpact; a frame 25 also drains, via
    // ProcImmediateSkillHit()). BULLET_NO on those rows refers to the effect
    // graphic ID, not a tracked CBulletDIRECTION — no bullet impact event
    // is ever produced, so an entry queued with bWaitForProjectileImpact=true
    // is skipped at action frame and orphaned forever, and the debuff /
    // buff never lands client-side.
    //
    // Restrict projectile-impact gating to skills that genuinely launch a
    // tracked projectile: FIRE_BULLET / ENFORCE_BULLET, SELF_AND_TARGET
    // (rare cross-applies that do fire), and the IMMEDIATE / Twin-Shot edge
    // case where the melee fire animation has no action frame 25 hit moment.
    const int iSkillType = SKILL_TYPE(iSkillIDX);
    return Rose::Combat::is_projectile_presented_skill(iSkillType, SKILL_BULLET_NO(iSkillIDX));
}

bool
CObjCHAR::IsAreaSkillMiss(const gsv_DAMAGE_OF_SKILL& stDamageOfSkill) {
    const int iSkillType = SKILL_TYPE(stDamageOfSkill.m_nSkillIDX);
    if (iSkillType != SKILL_ACTION_AREA_TARGET && iSkillType != SKILL_ACTION_SELF_DAMAGE) {
        return false;
    }
    return stDamageOfSkill.m_Damage.m_wVALUE == 0 && stDamageOfSkill.m_btSuccessBITS == 0;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 아이템 드랍..
//--------------------------------------------------------------------------------

void
CObjCHAR::DropFieldItemFromList() {
    for (int i = 0; i < m_FieldItemList.size(); i++) {
        // gsv_ADD_FIELDITEM& ItemInfo = m_FieldItemList[ i ];

        /// The same field item reaches the client twice on a skill kill, by two
        /// different routes. Apply_DAMAGE activates the drop and inserts it into
        /// the zone, so AddObjectToSector announces it as gsv_ADD_FIELDITEM; that
        /// very same CObjITEM is then handed to Send_gsv_DAMAGE_OF_SKILL, which
        /// appends it inline as a tag_DROPITEM and lands here.
        ///
        /// The sector broadcast wins the race -- it goes out at insertion, while
        /// this list is only drained when the death animation presents -- so the
        /// object already exists by the time we get here. Building a second one
        /// makes Set_EmptySlot repoint m_nServer2ClientOBJ at it and orphan the
        /// first: still drawn, no longer reachable by server index, so it can
        /// never be picked up or removed. That is two identical items, one of
        /// which loots and one of which is permanent.
        ///
        /// Recv_gsv_ADD_FIELDITEM guards the mirror-image case (announced twice
        /// by the sector path). This is that guard for the inline-drop route.
        /// Auto-attack kills never reach it: Send_gsv_DAMAGE2Sector has no
        /// callers, so the FlatBuffer path carries no inline drop and announces
        /// once -- which is why this reproduced only on skill kills.
        CObjITEM* pExisting =
            g_pObjMGR->Get_ClientItemOBJ(m_FieldItemList[i].m_wServerItemIDX);
        if (pExisting) {
            pExisting->m_wOwnerServerObjIDX = m_FieldItemList[i].m_wOwnerObjIDX;
            pExisting->m_wRemainTIME = ITEM_OBJ_LIVE_TIME;
            continue;
        }

        int iItemOBJ = g_pObjMGR->Add_GndITEM(m_FieldItemList[i].m_wServerItemIDX,
            m_FieldItemList[i].m_ITEM,
            m_FieldItemList[i].m_PosCUR,
            this->m_PosCUR.z,
            true);

        if (iItemOBJ) {
            CObjITEM* pITEM = (CObjITEM*)g_pObjMGR->Get_OBJECT(iItemOBJ);
            pITEM->m_wOwnerServerObjIDX = m_FieldItemList[i].m_wOwnerObjIDX;
            pITEM->m_wRemainTIME = ITEM_OBJ_LIVE_TIME;

            pITEM->InsertToScene();

            // m_pRecvPacket->m_gsv_ADD_FIELDITEM.m_wOwnerObjIDX;
            // m_pRecvPacket->m_gsv_ADD_FIELDITEM.m_wRemainTIME;

            tagITEM sITEM = m_FieldItemList[i].m_ITEM;

            /*if ( sITEM.m_cType != ITEM_TYPE_MONEY )
                AddMsgToChatWND(CStr::Printf ("아이템 %s 드롭 Type: %d, NO: %d ",
                                                        ITEM_NAME( sITEM.m_cType, sITEM.m_nItemNo ),
                                                        sITEM.m_cType, sITEM.m_nItemNo ), g_dwBLUE
            ,CChatDLG::CHAT_TYPE_SYSTEM); else AddMsgToChatWND(CStr::Printf ("돈 드롭 %d ",
            sITEM.m_nItemNo), g_dwBLUE ,CChatDLG::CHAT_TYPE_SYSTEM);*/
        }
    }

    m_FieldItemList.clear();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 총알에 맞았을때 스킬처리..
//--------------------------------------------------------------------------------

bool
CObjCHAR::ProcessSkillHit(CObjCHAR* pFromOBJ, int iSkillIDX) {
    if (pFromOBJ == NULL)
        return false;

    const int iServerTarget = g_pObjMGR->Get_ServerObjectIndex(this->Get_INDEX());
    const bool bHadRegisteredCast = pFromOBJ->ConsumePendingProjectileSkill(iServerTarget,
        iSkillIDX);
    LogString(LOG_DEBUG_,
        "CombatTrace projectile impact: caster %d target %d skill %d registered_cast %d\n",
        pFromOBJ->Get_INDEX(),
        iServerTarget,
        iSkillIDX,
        bHadRegisteredCast ? 1 : 0);
    return pFromOBJ->ProcEffectedSkill(true, iSkillIDX, iServerTarget);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 몹 소환.. ( 현재는 소환몹은 프레임에 않맞추고 바로 생성.. 서버와 명령 동기화 문제
///				서버에서는 생성된 몹에 공격명령을 내릴수 있는데 클라이언트에서는 아직생성 되지
///않았으므로..
//--------------------------------------------------------------------------------

void
CObjCHAR::SetSummonMobInfo(gsv_MOB_CHAR& MobInfo) {
    memcpy(&m_SummonMob, &MobInfo, sizeof(gsv_MOB_CHAR));
    m_bHaveSummonedMob = true;

    SetEffectedSkillFlag(true);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param
/// @brief  : 몹 소환.. ( 현재는 소환몹은 프레임에 않맞추고 바로 생성.. 서버와 명령 동기화 문제
///				서버에서는 생성된 몹에 공격명령을 내릴수 있는데 클라이언트에서는 아직생성 되지
///않았으므로..
//--------------------------------------------------------------------------------

void
CObjCHAR::SummonMob() {
    if (m_bHaveSummonedMob) {
        D3DVECTOR PosCUR;

        PosCUR.x = m_SummonMob.m_PosCUR.x;
        PosCUR.y = m_SummonMob.m_PosCUR.y;
        PosCUR.z = 0.0f;

        short nCObj;

        if (NPC_TYPE(m_SummonMob.m_nCharIdx) != 999) {
            nCObj = g_pObjMGR->Add_MobCHAR(m_SummonMob.m_wObjectIDX,
                m_SummonMob.m_nCharIdx,
                PosCUR,
                m_SummonMob.m_nQuestIDX,
                m_SummonMob.m_btMoveMODE);
            if (g_pNet->Recv_tag_ADD_CHAR(nCObj, &m_SummonMob)) {
                short nOffset = sizeof(gsv_MOB_CHAR);
                g_pNet->Recv_tag_ADJ_STATUS(nOffset, &m_SummonMob);
            }
        }
    }

    m_bHaveSummonedMob = false;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @param  CObjCHAR *pFromOBJ 공격자
/// @param  int iEffectIDX		총알번호
/// @param  int iSkillIDX		스킬일경우.. 스킬번호
/// @param  bool bIsSkillEffect	이것이 스킬에 의한 매직인가?
/// @param  bool bIsBulletHit
/// @brief  : 맞았을때의 행동 처리.. 데미지를 준다던지. 이펙트를 출력한다던지.
/// @todo Reg_DAMAGE를 검색해서 타격의 종류를 판단해야...
//--------------------------------------------------------------------------------

bool
CObjCHAR::Hitted(CObjCHAR* pFromOBJ,
    int iEffectIDX,
    int iSkillIDX,
    bool bIsSkillEffect,
    bool bIsBulletHit,
    bool bJustEffect) {
    if (NULL == pFromOBJ)
        return true;

//-------------------------------------------------------------------------
///박지호::공격자가 유저인자를 판단한다.
#define HIT_AROA_EFF 1613

    BOOL IsAcceptAroa = FALSE;

    D3DXVECTOR3 pos = this->Get_CurPOS();

    bool bAllowHitFeedback = bJustEffect;
    uniDAMAGE stDmage;
    stDmage.m_wDamage = 0;

    if (!bJustEffect) {
        if (bIsSkillEffect) {
            if (!IsProjectilePresentedSkillDamage(iSkillIDX)) {
                /// 총알이 맞았을경우.. bIsSkillEffect가 세팅되어 아래를 처리해준다.
                ProcessSkillHit(pFromOBJ, iSkillIDX);
                return true;
            }
        }

        Rose::Combat::DamageEvent damageEvent;
        Rose::Combat::PresentationResult presentation =
            PopCombatDamageEvent(pFromOBJ->Get_INDEX(), damageEvent);

        if (presentation == Rose::Combat::PresentationResult::NoEvent) {
            // Normally this is silent on purpose: an unbacked hit frame usually means the
            // client does not know what happened yet, and inventing a result there is the
            // false-MISS regression.
            //
            // A committed-dead attacker is the one case where it is not ambiguous. The
            // server cannot run Attack_START on a corpse, and any swing it sent earlier is
            // already delivered -- same socket, and the lethal packet was sent after it, so
            // ordering guarantees it arrived first. Once we hold that attacker's death,
            // this swing certainly never happened, and the honest rendering is a miss. The
            // alternative -- drawing nothing while the animation swings, or freezing the
            // attacker mid-fight -- both read to the player as a bug.
            //
            // Digit only, then out. Falling through would run ClearStateByHitted(), which
            // strips the defender's active states: a swing that never happened must not
            // cancel the player's buffs. No damage, no HP change, no hit effect, no sound,
            // no vibration, and nothing reaches the damage meter (it taps
            // PushCombatDamageEvent, and there is no event here).
            if (pFromOBJ->IsPresentedDead()) {
                LogString(LOG_DEBUG_,
                    "CombatTrace phantom swing presented as miss: attacker %d target %d\n",
                    pFromOBJ->Get_INDEX(),
                    this->Get_INDEX());

                g_UIMed.CreateDamageDigit(0,
                    pos.x,
                    pos.y,
                    GetOverheadZ(),
                    this->IsA(OBJ_USER));
                return true;
            }

            // The mirror image: the *avatar* (or its mount) swinging while it is
            // pending authoritative death. The server committed our death before it
            // sent the lethal packet, and every swing of ours it did run was sent
            // before that on the same socket -- so a hit frame of ours arriving now
            // with nothing queued is a swing the server never ran. Since the death
            // now waits for the killer's real hit frame / projectile impact, this
            // window is up to a couple of seconds of the player visibly connecting
            // with no digit at all, which reads as "my attacks stopped reaching the
            // monster". Present it as the miss it is. Digit only, then out: no
            // damage, no HP change, no hit effect, no sound, nothing to the meter --
            // and no ClearStateByHitted(), which would strip the target's buffs for a
            // swing that never happened.
            if (ShouldSuppressOutgoingDamageForPendingDeath(pFromOBJ)) {
                LogString(LOG_DEBUG_,
                    "CombatTrace pending-dead avatar swing presented as miss: attacker %d target %d\n",
                    pFromOBJ->Get_INDEX(),
                    this->Get_INDEX());

                g_UIMed.CreateDamageDigit(0,
                    pos.x,
                    pos.y,
                    GetOverheadZ(),
                    this->IsA(OBJ_USER));
            }
            return true;
        }

        pFromOBJ->ClearPendingCombatSwingPresentation(damageEvent.event_id);

        const bool bSuppressOutgoingForPendingDeath =
            ShouldSuppressOutgoingDamageForPendingDeath(pFromOBJ);
        const bool bMutualDeathWhilePending =
            bSuppressOutgoingForPendingDeath
            && (damageEvent.lethal || damageEvent.hp_after <= DEAD_HP);
        if (bSuppressOutgoingForPendingDeath && !bMutualDeathWhilePending) {
            LogString(LOG_DEBUG_,
                "CombatTrace outgoing damage suppressed by pending authoritative death: attacker %d target %d event %u damage %d hp_after %d\n",
                pFromOBJ->Get_INDEX(),
                this->Get_INDEX(),
                damageEvent.event_id,
                damageEvent.damage_value,
                damageEvent.hp_after);

            g_UIMed.CreateDamageDigit(0,
                pos.x,
                pos.y,
                GetOverheadZ(),
                this->IsA(OBJ_USER));
            return true;
        }

        // Hits that fell behind are folded into this one: one digit, one bar drop
        // (see FoldLaggingHits) -- the local player's own hits on any target, and
        // hits taken by the local player from an attacker that is a swing behind.
        if (pFromOBJ->IsLocalAvatarAttacker()) {
            if (g_GameDATA.GetGameTime() - damageEvent.queued_at_ms >= kOwnHitFoldAgeMs
                && FoldLaggingHits(pFromOBJ, damageEvent, 0, "own")) {
                presentation = Rose::Combat::CombatPresentationQueue::result_for(damageEvent);
            }
        } else if (this == g_pAVATAR && !m_CombatCrowdTracker.active()
                   && g_GameDATA.GetGameTime() - damageEvent.queued_at_ms >= kIncomingHitLagMs
                   && FoldLaggingHits(pFromOBJ, damageEvent, 0, "incoming")) {
            presentation = Rose::Combat::CombatPresentationQueue::result_for(damageEvent);
        }

        if (bIsSkillEffect) {
            ProcessSkillHit(pFromOBJ, iSkillIDX);
        }

        m_EndurancePack.ClearStateByHitted();
        bAllowHitFeedback = presentation != Rose::Combat::PresentationResult::PresentedMiss;
        ApplyPresentedCombatDamage(pFromOBJ, damageEvent);
        stDmage.m_wDamage = damageEvent.raw_damage;
        stDmage.m_wVALUE = max(0, damageEvent.damage_value);

        g_UIMed.CreateDamageDigit(stDmage.m_wVALUE,
            pos.x,
            pos.y,
            GetOverheadZ(),
            this->IsA(OBJ_USER));

        /// 타격시 흔들림..
        if (stDmage.m_wVALUE) {
            if (this->GetPetMode() < 0)
                this->StartVibration();
            else {
                //박 지호::펫 모드에서 흔들림 설정
                m_IsCartVA = GetPetMode() ? TRUE : FALSE;
            }
        }

        if (bMutualDeathWhilePending && g_pAVATAR) {
            g_pAVATAR->PresentPendingAuthoritativeDeath(this, "mutual death");
        }

        if (stDmage.m_wACTION & DMG_ACT_CRITICAL) {
            PresentCriticalHitFeedback(pFromOBJ, iEffectIDX);
        }

        // Crowd drain, paced by this hit frame. One digit per hit frame cannot keep
        // up once enough attackers are queued, and the visible bar then trails the
        // server silently -- the player is never shown a fifth of the health they
        // are losing, and death arrives with the bar still reading a quarter full.
        //
        // Deliberately hung off a hit frame rather than off Proc(): something just
        // visibly connected, so the extra digits read as that hit landing hard
        // rather than as numbers from nowhere. Never into a corpse -- a lethal
        // presentation above has already run Dead().
        if (this->Get_HP() > DEAD_HP) {
            DrainCrowdedCombatDamage();
        }
    }

    ///
    ///	Miss 일경우는 찍지 않는다.
    ///

    // if( stDmage.m_wVALUE <= 0 )
    //	return true;

    // 타격 효과.
    if (!bAllowHitFeedback) {
        return true;
    }

    if (this->IsVisible()) {
        // short nEffectIDX = WEAPON_DEFAULT_EFFECT( pFromOBJ->Get_R_WEAPON() );
        if (iEffectIDX) {
            int iHitEffect = iEffectIDX;

            /// skill 로부터의 타격은 직접 file_effect 에서
            /// 일반공격은 무기테이블.. 즉 List_Effect 에서..
            if (!bIsSkillEffect)
                iHitEffect = EFFECT_HITTED_NORMAL(iEffectIDX);

            /// 총알아 맞아서 터질경우....
            if (bIsSkillEffect && bIsBulletHit) {
                iHitEffect = SKILL_HIT_EFFECT(iSkillIDX);

                if (iHitEffect) {
                    ///아로아 이펙트
                    ChangeHittedEffect(pFromOBJ, IsAcceptAroa, iHitEffect);

                    CEffect* pHitEFT = g_pEffectLIST->Add_EffectWithIDX(iHitEffect, true);
                    if (pHitEFT) {
                        if (SKILL_HIT_EFFECT_LINKED_POINT(iSkillIDX) == INVALID_DUMMY_POINT_NUM)
                            pHitEFT->LinkNODE(this->GetZMODEL());
                        else
                            this->LinkDummy(pHitEFT->GetZNODE(),
                                SKILL_HIT_EFFECT_LINKED_POINT(iSkillIDX));

                        /// pHitEFT->SetParentCHAR( this );
                        /// AddExternalEffect( pHitEFT );

                        pHitEFT->UnlinkVisibleWorld();
                        pHitEFT->InsertToScene();
                    }
                }
            } else
            // 일반 적인경우..
            {
                if (iHitEffect) {
                    ///아로아 이펙트
                    ChangeHittedEffect(pFromOBJ, IsAcceptAroa, iHitEffect);

                    CEffect* pHitEFT = g_pEffectLIST->Add_EffectWithIDX(iHitEffect, true);
                    if (pHitEFT) {
                        pHitEFT->LinkNODE(this->GetZMODEL());

                        /// pHitEFT->SetParentCHAR( this );
                        /// AddExternalEffect( pHitEFT );

                        pHitEFT->UnlinkVisibleWorld();
                        pHitEFT->InsertToScene();
                    }
                }
            }

            //----------------------------------------------------------------------------------------------------
            /// @brief Hit sound 출력
            //----------------------------------------------------------------------------------------------------
            int iHitSound = 0;
            if (!bIsSkillEffect) {
                iHitSound = EFFFCT_HIT_SND_IDX(iEffectIDX);
            } else {
                iHitSound = SKILL_HIT_SOUND(iSkillIDX);
            }

            if (iHitSound) {
                g_pSoundLIST->IDX_PlaySound3D(iHitSound, Get_CurPOS());
            }
            //----------------------------------------------------------------------------------------------------
        }
    }

#ifdef __VIRTUAL_SERVER
    g_pNet->Send_cli_DAMAGE(pFromOBJ, this, stDmage.m_wDamage);
#endif
    return true;
}

//--------------------------------------------------------------------------------
/// A critical hit's feedback: the camera shake when the local avatar takes it, and
/// the critical hit effect of the attacker's weapon (LIST_EFFECT row iEffectIDX).
///
/// The effect draws a fixed height above its anchor (about chest height on a
/// character). Anchored at the feet, it sat deep inside a tall monster, where the
/// mesh hid it (the Giant Fiery Snapper), and on a mid-sized one (Baby Desert Asper)
/// right on top of the damage digit, which spawns at the head. So a monster's crit
/// is anchored at the digit (GetOverheadZ) and always draws just above it, whatever
/// the monster's size (2026-10-16). Avatars keep the feet anchor, where the effect
/// lands at the chest, below their digit; past kCritEffectTallStature they too move.
//--------------------------------------------------------------------------------
void
CObjCHAR::PresentCriticalHitFeedback(CObjCHAR* pFromOBJ, int iEffectIDX) {
    /// Taller than any avatar: an avatar this tall (a castle gear) moves up too.
    const float kCritEffectTallStature = 250.f;

    /// 카메라 진동..
    if (IsA(OBJ_USER)) {
        D3DXVECTOR3 vMin(-10, -10, -10), vMax(10, 10, 50);
        ::shakeCamera(g_pCamera->GetZHANDLE(),
            vMin,
            vMax,
            200); // 카메라 흔들림.
    }

    if (!iEffectIDX) {
        return;
    }

    int iCriticalEffect = EFFECT_HITTED_CRITICAL(iEffectIDX);

    ///아로아 이펙트
    ChangeHittedEffect(pFromOBJ, FALSE, iCriticalEffect);

    CEffect* pHitEFT = g_pEffectLIST->Add_EffectWithIDX(iCriticalEffect, true);
    if (pHitEFT) {
        D3DXVECTOR3 pos = this->Get_CurPOS();
        const float fOverheadZ = GetOverheadZ();
        if (IsA(OBJ_MOB) || fOverheadZ - pos.z > kCritEffectTallStature) {
            pos.z = fOverheadZ; // CreateDamageDigit's anchor
        }
        pHitEFT->SetPOSITION(pos);
        pHitEFT->InsertToScene();
    }
}

//--------------------------------------------------------------------------------
/// Critical feedback for a hit presented without an attack frame. Skill damage is
/// shown by PresentImmediateCombatDamage / PresentQueuedCombatDamageFromAttacker,
/// which only drew the digit, so a critical skill (a katar Hawker or Raider's,
/// calculation.cpp Is_KatarSkillCRITICAL, 2026-10-16) looked like any other hit.
/// The effect is the attacker's weapon critical, as on its normal swings.
//--------------------------------------------------------------------------------
void
CObjCHAR::PresentImmediateCriticalHitFeedback(CObjCHAR* pFromOBJ, uint32_t uRawDamage) {
    if (!pFromOBJ || !(uRawDamage & DMG_BIT_CRITICAL)) {
        return;
    }

    int iEffectIDX = pFromOBJ->Get_RWeapon() ? WEAPON_DEFAULT_EFFECT(pFromOBJ->Get_RWeapon()) : 0;
    if (!iEffectIDX && pFromOBJ->IsA(OBJ_MOB)) {
        iEffectIDX = NPC_HAND_HIT_EFFECT(pFromOBJ->Get_CharNO());
    }
    PresentCriticalHitFeedback(pFromOBJ, iEffectIDX);
}

//--------------------------------------------------------------------------------
/// class : ChangeHittedEffect
/// 박지호: 아로아 및 카트 스킬 이펙트를 설정한다.
//--------------------------------------------------------------------------------
void
CObjCHAR::ChangeHittedEffect(CObjCHAR* pAttackObj, BOOL bA, int& hitIDX) {

    /*
        //카트 스킬 이펙트
        if(pAttackObj->GetUseCartSkill())
        {
            hitIDX = SKILL_HIT_EFFECT(pAttackObj->GetCartSKIDX());
            pAttackObj->GetUseCartSkill() = FALSE;
        }
    */
    //아로아 이펙트
    if (bA) {
        CObjCHAR* pTg = pAttackObj;

        //펫이라면...
        if (pAttackObj->IsPET()) {
            CObjCART* pCart = (CObjCART*)pAttackObj;
            if (pCart)
                pTg = pCart->GetParent();
        }

        if (pTg && bA && pTg->SetAroaState())
            hitIDX = HIT_AROA_EFF;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 공격 거리를 구한다. 스킬에 의한공격이라면 스킬테이블에서 무기에 의한 일반 공격이라면
/// 무기테이블에서
//--------------------------------------------------------------------------------

int
CObjCHAR::Get_AttackRange() {
    /// 스킬에 공격 거리가 입력되어 있다면 스킬거리 아니면 무기 거리..
    if (this->m_nToDoSkillIDX > 0) {
        if (this->m_nToDoSkillIDX < g_SkillList.Get_SkillCNT()) {
            if (SKILL_DISTANCE(this->m_nToDoSkillIDX)) {
                return SKILL_DISTANCE(this->m_nToDoSkillIDX);
            }
        } else
            assert(0 && "Get_AttackRange Failed[ ToDoSkillIDX is invalid ]");
    }

    if (Get_R_WEAPON()) {
        return WEAPON_ATTACK_RANGE(Get_R_WEAPON()) + (Get_SCALE() * 120);
    }

    // Default attack range...
    return (Def_AttackRange() + (Get_SCALE() * 120));
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_EMOTION(short nEmotionIDX) {
    ;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjCHAR::Special_ATTACK() {
    // CObjCHAR *pTarget = Get_TARGET ();

    ;
    ;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 워프.. 현재 위치를 갱신하고 워프.. 지형갱신..
//--------------------------------------------------------------------------------

void
CObjCHAR::Warp_POSITION(float fX, float fY) {
    SetCMD_STOP();

    m_PosCUR.x = fX;
    m_PosCUR.y = fY;

    g_pTerrain->SetCenterPosition(fX, fY);

    DropFromSky(fX, fY);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 하늘과 충돌.. 그위치로..
//--------------------------------------------------------------------------------

void
CObjCHAR::SetServerZ(float fZ, bool bPlace) {
    if (fZ <= -32767.f || !(this->IsA(OBJ_MOB) || this->IsA(OBJ_NPC))) {
        return;
    }
    constexpr DWORD STALE_MS = 1000;
    // More than a step (Nav::STEP_CM) off the server's floor is never right: the follow lost a
    // flight of stairs. It was 300 cm, and a Starlight Lounge monster walking home stayed at the
    // hall's height, 1.6-1.9 m under the stage and the tiers, until it was placed again
    // (2026-10-30). Moves send their start floor and stops their floor, so the next corner or
    // the stop puts it back.
    constexpr float RESYNC_CM = 135.f;
    const DWORD dwNow = ::timeGetTime();
    if (bPlace || !this->HasNavRefZ() || dwNow - m_dwNavRefTIME > STALE_MS
        || fabsf(fZ - m_fNavRefZ) > RESYNC_CM) {
        m_fNavRefZ = fZ;
        m_dwNavRefTIME = dwNow;
        if (bPlace && m_hNodeMODEL) {
            m_PosCUR.z = fZ + m_fAltitude;
            ::setPosition(m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);
            ::savePrevPosition(m_hNodeMODEL);
        }
    }
}

void
CObjCHAR::DropFromSky(float fX, float fY) {
    m_PosCUR.x = fX;
    m_PosCUR.y = fY;
    m_PosCUR.z = ::g_pTerrain->GetHeightTop(fX, fY);

    ::setPosition(m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);
    ::savePrevPosition(m_hNodeMODEL);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 모델을 특정방향으로 회전.
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_ModelDIR(t_POSITION& PosToView, bool bImmediate) {
    ::setModelDirectionByPosition(this->m_hNodeMODEL, PosToView.x, PosToView.y);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 모델을 특정방향으로 회전.
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_ModelDIR(float fAngleDegree, bool bImmediate) {
    ::setModelDirection(this->m_hNodeMODEL, fAngleDegree, bImmediate);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 모델을 특정방향으로 회전.
//--------------------------------------------------------------------------------

void
CObjCHAR::Add_ModelDIR(float fAngleDegree) {
    float fDir = ::getModelDirection(this->m_hNodeMODEL);

    ::setModelDirection(this->m_hNodeMODEL, fAngleDegree + fDir, true);
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 이동 마무리..
//--------------------------------------------------------------------------------

void
CObjCHAR::Move_COMPLETED() {
    m_PosGOTO.z = m_PosCUR.z;
    m_PosCUR = m_PosGOTO;

    ::setPosition(this->m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);

    this->adjusted_move_speed = this->stats.move_speed;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief : 이동시 시작 위치의 높이값을 서버에서 받아온 값으로 설정하여 높이를 맞춘다.
//--------------------------------------------------------------------------------

void
CObjCHAR::Reset_Position() {
    return;

    /// m_PosCUR.z = m_PosGOTO.z; // 목표 지점의 z 값이 실은 시작 위치의 높이 값이다.
    ///::setPositionVec3( this->m_hNodeMODEL, m_PosCUR );
}

void
CObjCHAR::RecoverHP(short nRecoverMODE) {
    int iRecoverHP = Get_RecoverHP(nRecoverMODE);
    int iAruaAddHP = (m_IsAroa) ? iRecoverHP >> 1 : 0;

    Add_HP(iRecoverHP + iAruaAddHP);

    //	_RPT2( _CRT_WARN,"RecoverHP:%d, AruaAddHP:%d\n", iRecoverHP, iAruaAddHP );

    int iReviseConstHP =
        iRecoverHP; // Get_MaxHP() / 30;///매틱마다 서버와의 차이를 줄이기 위한 보정값
    if (iReviseConstHP < 10)
        iReviseConstHP = 10;

    if (m_ReviseHP > 0) {
        if (m_ReviseHP > iReviseConstHP) {
            Add_HP(iReviseConstHP);
            _RPT1(_CRT_WARN, "Add Revise HP %d\n", iReviseConstHP);
            m_ReviseHP -= iReviseConstHP;
        } else {
            Add_HP(m_ReviseHP);
            _RPT1(_CRT_WARN, "Add Revise HP %d\n", m_ReviseHP);
            m_ReviseHP = 0;
        }
    } else if (m_ReviseHP < 0) {
        if (abs(m_ReviseHP) > iReviseConstHP) {
            Add_HP(-iReviseConstHP);
            _RPT1(_CRT_WARN, "Add Revise HP %d\n", -iReviseConstHP);
            m_ReviseHP += iReviseConstHP;
        } else {
            Add_HP(m_ReviseHP);
            _RPT1(_CRT_WARN, "Add Revise HP %d\n", m_ReviseHP);
            m_ReviseHP = 0;
        }
    }

    int iMaxHP = Get_MaxHP();
    if (Get_HP() > Get_MaxHP())
        Set_HP(Get_MaxHP());
}

void
CObjCHAR::RecoverMP(short nRecoverMODE) {
    int iRecoverMP = Get_RecoverMP(nRecoverMODE);
    int iAruaAddMP = (m_IsAroa) ? iRecoverMP >> 1 : 0;

    Add_MP(iRecoverMP + iAruaAddMP);

    int iReviseConstMP =
        iRecoverMP; // Get_MaxMP() / 30;///매틱마다 서버와의 차이를 줄이기 위한 보정값
    if (iReviseConstMP < 10)
        iReviseConstMP = 10;

    if (m_ReviseMP > 0) {
        if (m_ReviseMP > iReviseConstMP) {
            Add_MP(iReviseConstMP);
            m_ReviseMP -= iReviseConstMP;
        } else {
            Add_MP(m_ReviseMP);
            m_ReviseMP = 0;
        }
    } else if (m_ReviseMP < 0) {
        if (abs(m_ReviseMP) > iReviseConstMP) {
            Add_MP(-iReviseConstMP);
            m_ReviseMP += iReviseConstMP;
        } else {
            Add_MP(m_ReviseMP);
            m_ReviseMP = 0;
        }
    }

    if (Get_MP() > Get_MaxMP())
        Set_MP(Get_MaxMP());
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 캐릭터 높이 갱신. 각종 충돌이 여기서 처리된다.
//--------------------------------------------------------------------------------

void
CObjCHAR::Adjust_HEIGHT() {
    m_pCollision->UpdateHeight(this);
}

//----------------------------------------------------------------------------------------------------
/// @param
/// @brief 특정 액션 중간에 장비를 교체했을시( 특히 무기 ) 바뀐 장비에 맞는 모션으로 교체
//----------------------------------------------------------------------------------------------------

void
CObjCHAR::UpdateMotionByChangingEquip() {
    if (this->IsA(OBJ_AVATAR) || this->IsA(OBJ_USER)) {
        CObjAVT* pAvt = (CObjAVT*)this;
        /// 무기를 바꿀께 있다면..
        if (pAvt->GetUpdateMotionFlag() || pAvt->GetChangeWeaponR() || pAvt->GetChangeWeaponL()) {
            /// 새로운 모션 세팅을 위한 세로운 명령 세팅
            switch (pAvt->Get_COMMAND()) {
                case CMD_STOP: {
                    pAvt->SetCMD_STOP();
                } break;
                case CMD_MOVE: {
                    // pAvt->SetCMD_MOVE( pAvt->m_PosGOTO.x, pAvt->m_PosGOTO.y, pAvt->m_bRunMODE );
                    pAvt->Set_MOTION(pAvt->GetANI_Move(),
                        pAvt->m_fCurMoveSpeed,
                        pAvt->m_fRunAniSPEED);
                } break;
                case CMD_ATTACK: {
                    pAvt->SetCMD_ATTACK(pAvt->m_iServerTarget);
                    // pAvt->Set_MOTION( pAvt->GetANI_Attack(), pAvt->m_fCurMoveSpeed,
                    // pAvt->m_fRunAniSPEED );
                } break;
                case CMD_DIE:
                    break;
                case CMD_PICK_ITEM:
                    break;
                case CMD_SKILL2SELF:
                    break;
                case CMD_SKILL2OBJ:
                    break;
                case CMD_SKILL2POS:
                    break;
                case CMD_RUNAWAY:
                    break;
            }

            // pAvt->Update ();

            /// if pCHAR is my avatar, update ability
            if (pAvt->IsA(OBJ_USER)) {
                ((CObjUSER*)pAvt)->UpdateAbility();
            }

            pAvt->SetChangeWeaponR(0);
            pAvt->SetChangeWeaponL(0);

            pAvt->SetUpdateMotionFlag(false);
        }
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 캐릭터 처리함수
/// @todo 테스트 코드 빼라...//if (this->Get_TYPE() != OBJ_MOB )
/// @todo View list 고쳐라..
//--------------------------------------------------------------------------------

int
CObjCHAR::Proc(void) {
    /*
     *
     * for debugging...
     *
     */

    // if( m_iCastingStartTime != NULL )
    //{
    //	if( ( g_GameDATA.GetGameTime() - m_iCastingStartTime ) > SKILL_PROC_LIMIT )
    //	{
    //		///Casting_END();
    //		assert( 0 && "Casting time expired" );
    //	}
    //}

#if defined(_GBC)
    //--------------------------------------------------------------------------------
    //박지호::카트 뒷자석에 유저를 탑승 시켰다면 카트위치를 2인승 유저에게 업데이터 한다.
    if (this->GetPetMode() > -1) {
        if (m_pObjCART->m_pRideUser) {
            float Pos1[3] = {0};

            // 2인승 더미 위치값을 가져온다.
            ::getDummyPosition(m_pObjCART->GetZMODEL(), 10, Pos1);
            // 2인승 유저 위치 업데이터
            m_pObjCART->m_pRideUser->Set_CurPOS(D3DXVECTOR3(Pos1[0], Pos1[1], Pos1[2]));
        }
    }
//--------------------------------------------------------------------------------
#endif

    // Jump detector -- Debug only, monsters in the local fight only. Compares this
    // frame's position with the last one, whatever moved it since (a packet handler,
    // Adj_MoveSPEED's snap, the engine node read back, collision), and names any
    // move no walk or run could make in one frame (8 m/s is 13 cm a frame at 60 fps).
    // Written for a Rot Tracker that covered 15 m in under a second with no snap
    // line to explain it (2026-09-29).
    if (Log::level_enabled(Rose::Common::LogLevel::Debug) && IsCombatTraceSubject()) {
        static const int kJumpLogCm = 300;
        if (m_bTracedPosValid) {
            const int iJump = CD3DUtil::distance((int)m_vTracedPos.x,
                (int)m_vTracedPos.y,
                (int)m_PosCUR.x,
                (int)m_PosCUR.y);
            if (iJump >= kJumpLogCm) {
                const D3DXVECTOR3 vAvatarPos = g_pAVATAR->Get_CurPOS();
                LogString(LOG_DEBUG_,
                    "CombatTrace position jumped: obj %d jump %d dist_avatar %d -> %d dist_goto %d command %s state 0x%x move_speed %d cur_speed %.0f frame_ms %u\n",
                    this->Get_INDEX(),
                    iJump,
                    CD3DUtil::distance((int)m_vTracedPos.x, (int)m_vTracedPos.y, (int)vAvatarPos.x, (int)vAvatarPos.y),
                    CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)vAvatarPos.x, (int)vAvatarPos.y),
                    CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)m_PosGOTO.x, (int)m_PosGOTO.y),
                    CommandName(Get_COMMAND()),
                    (unsigned int)Get_STATE(),
                    (int)this->stats.move_speed,
                    m_fCurMoveSpeed,
                    (unsigned int)g_GameDATA.GetElapsedFrameTime());
            }
        }
        m_vTracedPos = m_PosCUR;
        m_bTracedPosValid = true;
    } else {
        m_bTracedPosValid = false;
    }

    //--------------------------------------------------------------------------------
    /// 오브젝트 바이브레이션 업데이트.~~ 흔들자~~
    //--------------------------------------------------------------------------------
    m_ObjVibration.Proc();

    //--------------------------------------------------------------------------------
    /// 외부 데코레이션들 업데이트
    //--------------------------------------------------------------------------------
    m_EndurancePack.Update();

    //--------------------------------------------------------------------------------
    /// visibility 변화
    /// 캐릭터 사망시 아예 모션이 업데이트 안되는경우가 있다.. 이것이 아래 코드와 연관이 있는가?
    /// -04/5/25
    //--------------------------------------------------------------------------------
    if (m_pChangeVisibility != NULL) {
        /// if expired?
        if (m_pChangeVisibility->ProcessVisibility(g_GameDATA.GetElapsedFrameTime()) == false) {
            delete m_pChangeVisibility;
            m_pChangeVisibility = NULL;

            return 0;
        }

        assert(!(this->IsA(OBJ_USER)) && " 뭐냥 유젼데 왠 비져비리티? ");

        return 1;
    }

    //--------------------------------------------------------------------------------
    /// Update check frame
    //--------------------------------------------------------------------------------
    DWORD dwCurrentTime = g_GameDATA.GetGameTime();
    UpdateCombatCrowdState(dwCurrentTime);
    m_dwFrameElapsedTime = dwCurrentTime
        - m_dwLastRecoveryUpdateTime; /// 이전프레임에서 현재 프레임 사이에 흐른시간을 더해준다.
    m_dwLastRecoveryUpdateTime = dwCurrentTime;

    // "Can this deferred event still be presented?" -- shared by the avatar's
    // pending-death backstop and the defender-side orphaned-damage sweep below, so
    // there is exactly one definition of a live presentation vehicle.
    auto fnPresentationStillLive = [](const Rose::Combat::DamageEvent& event) -> bool {
        CObjCHAR* pAtkOBJ = g_pObjMGR->Get_CharOBJ(event.attacker_id, true);
        if (!pAtkOBJ) {
            return false;
        }

        // Still holding this exact event as its pending swing -- including a
        // projectile already in flight, whose timing belongs to the bullet rather
        // than to the attack motion.
        if (pAtkOBJ->HasPendingCombatSwingEvent(event.event_id)) {
            return true;
        }
        if (pAtkOBJ->IsPET()) {
            CObjCHAR* pRider = ((CObjCART*)pAtkOBJ)->GetParent();
            if (pRider && pRider->HasPendingCombatSwingEvent(event.event_id)) {
                return true;
            }
        }

        // A projectile's timing belongs to the bullet, not to the attack motion, so
        // an idle attacker proves nothing -- and a skill projectile arrives as a
        // FlatBuffer DamageEvent, which never records a pending swing to check
        // against. The attacker still existing is all we can ask; the hard cap is
        // what bounds it.
        if (event.presentation_kind
            == Rose::Combat::DamagePresentationKind::ProjectileImpact) {
            return true;
        }

        // Otherwise: an attacker that is still swinging keeps producing hit frames,
        // and the queue drains oldest-first, so an older event of its own is still
        // reachable. The hard cap bounds this -- an attacker that swings forever at
        // somebody else must not pin an event here for good.
        return pAtkOBJ->Get_COMMAND() == CMD_ATTACK
            || (pAtkOBJ->GetCombatSwingMotionOBJ()->Get_STATE() & CS_BIT_ATTACK) != 0;
    };

    // Slow attack motions (cart / castle gear weapons, low attack speed) and
    // projectile flight put a killer's hit frame legitimately later than the
    // pending-death grace. Deferring a death behind a live presentation is bounded
    // by this cap so a consumer that never fires still resolves. Shared by the
    // avatar backstop and the spectator stale-lethal fallback below.
    static const DWORD kStaleLethalSwingHardCapMs = 6000;

    // Pending-authoritative-death backstop. The avatar can be flagged dead by the
    // server (Reconcile_HP(DEAD_HP)) or by a mid-swing kill, yet present nothing if
    // no incoming hit ever arrives to fold the death in -- e.g. a no-attacker kill
    // (DoT, fall damage) or an attacker that despawned/went out of range. Layer 1
    // (mutual-death-on-kill in DrainQueuedCombatDamageFromAttacker) handles the
    // common case instantly; this is the catch-all so the player is never left
    // alive-client / dead-server and frozen. Wrap-safe DWORD subtraction.
    //
    // It must NOT fire while the death is still going to be presented by its own
    // killer. PushCombatDamageEvent arms this flag for every lethal deferred event,
    // and those have a real consumer coming: the killer's hit frame, or the bullet
    // impact. Measured 2026-09-14 against a ranged monster: every shot landed ~2 s
    // after its CombatSwing was received (wind-up plus flight), so a flat 1.5 s
    // timer presented the death first -- with attacker 0, before the arrow had
    // even been fired; the now-dead avatar then made the monster drop its attack
    // (no-target branch of ProcCMD_ATTACK -> SetCMD_STOP), so the shot never
    // appeared at all. Melee kills hit the same race whenever the hit frame is past
    // 1.5 s (measured swing->hit-frame latency: median 1 s, 23% at 2 s or more).
    // So while the queue holds a lethal deferred event whose presentation vehicle
    // is still live, defer -- exactly the spectator stale-lethal rule below --
    // bounded by the same hard cap. The moment the event leaves the queue (impact
    // presented it, or the discard paths presented the death themselves) or its
    // attacker can no longer present it, the 1.5 s grace applies again at once. A
    // pending death with nothing queued (DoT / fall via Reconcile_HP) is unchanged.
    static const DWORD kPendingAuthoritativeDeathTimeoutMs = 1500;
    if (this == g_pAVATAR
        && m_bPendingAuthoritativeDeath
        && m_dwPendingAuthoritativeDeathTime != 0
        && this->Get_HP() > DEAD_HP
        && (dwCurrentTime - m_dwPendingAuthoritativeDeathTime)
            >= kPendingAuthoritativeDeathTimeoutMs
        && !m_CombatDamageQueue.has_live_lethal_pending(dwCurrentTime,
            kStaleLethalSwingHardCapMs,
            DEAD_HP,
            fnPresentationStillLive)
        && !HasLiveLethalSkillPayloadPending(dwCurrentTime)) {
        PresentPendingAuthoritativeDeath(NULL, "pending death timeout");
    }

    // Orphan sweep. A confirmed swing is presented at the attacker's hit frame, so
    // if the attack motion is destroyed before it gets there (stop / move / target
    // change / death, or a flinch that slipped past the deferral above) nothing
    // will ever consume the event the server already applied. A lingering entry
    // keeps has_pending_damage() true, which gates off BOTH reconciliation paths,
    // so the defender's bar silently drifts behind until something else folds it in.
    // Resolve it through the same path sleep/faint uses.
    //
    // The grace window matters: StartConfirmedCombatSwing queues the event and then
    // calls SetCMD_ATTACK, which pushes onto m_CommandQueue instead of applying when
    // CanApplyCommand() is false (the attacker is casting, or its own command queue
    // has not drained). During that window the attack motion legitimately does not
    // exist yet, and cancelling would throw away a swing that is about to be
    // presented normally.
    // (m_dwPendingCombatSwingTime is stamped whenever the event id is set, so the
    // id being non-zero is the only liveness check needed -- do not also test the
    // stamp against 0, which is a legitimate tick value.)
    //
    // The motion state must be read off GetCombatSwingMotionOBJ(), not off `this`:
    // a mounted rider tracks the swing but never plays it, so testing the rider
    // cancelled *every* mounted swing at the grace boundary. Castle gear hit
    // frames land at 0.70-1.17 s (51-frame motions, action points at frames
    // 21-35), straddling the old 1000 ms window -- which is why it presented as
    // intermittent phantom swings rather than as no mounted damage at all.
    //
    // 3000 ms, not 1000: castle gear was not the only thing straddling it.
    // Measured over a real session (client.log, CombatTrace "combat swing received"
    // paired with "queued presentation pop" by event id), the client's own
    // swing-to-hit-frame latency for ordinary monsters ran to a **median of 1 s,
    // with 23% of swings at 2 s or more and a maximum of 3 s** -- attack motions are
    // long, the client presents a full swing behind the server's cadence when a
    // packet lands while CanApplyCommand() is false, and monsters reposition between
    // swings so the state test below reads "not attacking" mid-sequence. At 1000 ms
    // this sweep raced legitimate swings and won: the event was discarded, then the
    // real hit frame arrived ~1 s later to an empty queue and Hitted() presented
    // *nothing* -- no digit, no hit effect, no sound. On screen that is a monster
    // visibly connecting for free, standing right next to you. Server HP was still
    // correct (the discard folds it into the shadow, and the next real hit
    // reconciles the bar), so it was a pure presentation loss and easy to misread as
    // a dodge.
    //
    // A non-empty command queue is an *exact* liveness signal for the case the grace
    // only approximates -- SetCMD_ATTACK went to m_CommandQueue and the motion has
    // not started yet -- so a queued command defers the cancel outright. Both are
    // wanted: the queue term catches the deterministic case, the wider grace covers
    // the between-swings reposition it cannot see.
    //
    // Widening is safe now in a way it was not before: the defender-side
    // orphaned-damage sweep further down resolves anything this misses (3 s grace,
    // 8 s hard cap), so this no longer has to be the safety net -- and its resolution
    // is a silent HP fold either way, so being later costs nothing visible.
    static const DWORD kOrphanedSwingGraceMs = 3000;
    if (m_dwPendingCombatSwingEventId != 0
        && !(m_bPendingCombatSwingProjectile && m_bPendingCombatSwingProjectileSpawned)
        && (dwCurrentTime - m_dwPendingCombatSwingTime) >= kOrphanedSwingGraceMs) {
        CObjCHAR* pSwingMotionOBJ = this->GetCombatSwingMotionOBJ();
        if (!(pSwingMotionOBJ->Get_STATE() & CS_BIT_ATTACK)
            && pSwingMotionOBJ->Get_COMMAND() != CMD_ATTACK
            && pSwingMotionOBJ->m_CommandQueue.IsEmpty()) {
            // Only fires on an actual cancel, so it is free in the common case --
            // and it is the line that separates "the swing really was interrupted"
            // from "we cancelled a swing that was still coming" if a silent
            // unpresented hit is ever reported again.
            LogString(LOG_DEBUG_,
                "CombatTrace swing motion cancelled: attacker %d motion obj %d defender %d event %u age %u state 0x%x command %d\n",
                this->Get_INDEX(),
                pSwingMotionOBJ->Get_INDEX(),
                m_iPendingCombatSwingDefenderIndex,
                m_dwPendingCombatSwingEventId,
                (unsigned int)(dwCurrentTime - m_dwPendingCombatSwingTime),
                (unsigned int)pSwingMotionOBJ->Get_STATE(),
                pSwingMotionOBJ->Get_COMMAND());
            CancelInterruptedCombatSwingPresentation("swing motion cancelled");
        }
    }

    // Slow attack motions (cart / castle gear weapons, low attack speed) put the
    // killer's hit frame legitimately later than the stale grace window. While the
    // attacker is alive, still in its attack command, and still holds this exact
    // event as its pending confirmed swing, the hit frame is coming -- defer the
    // stale pop instead of killing the defender mid-swing. Mounted swings key the
    // event to the cart but track the pending swing on the rider, so check both.
    // The hard cap (kStaleLethalSwingHardCapMs, above) keeps the fallback alive
    // for swings whose consumer never fires.
    auto fnSwingStillPending = [](const Rose::Combat::DamageEvent& event) -> bool {
        CObjCHAR* pAtkOBJ = g_pObjMGR->Get_CharOBJ(event.attacker_id, true);
        if (!pAtkOBJ || pAtkOBJ->Get_HP() <= DEAD_HP
            || pAtkOBJ->Get_COMMAND() != CMD_ATTACK) {
            return false;
        }
        if (pAtkOBJ->HasPendingCombatSwingEvent(event.event_id)) {
            return true;
        }
        if (pAtkOBJ->IsPET()) {
            CObjCHAR* pRider = ((CObjCART*)pAtkOBJ)->GetParent();
            if (pRider && pRider->HasPendingCombatSwingEvent(event.event_id)) {
                return true;
            }
        }
        return false;
    };

    if (this != g_pAVATAR && this->Get_HP() > DEAD_HP) {
        Rose::Combat::DamageEvent staleDeathEvent;
        if (m_CombatDamageQueue.pop_stale_lethal(dwCurrentTime,
                kPendingAuthoritativeDeathTimeoutMs,
                kStaleLethalSwingHardCapMs,
                DEAD_HP,
                fnSwingStillPending,
                staleDeathEvent)) {
            CObjCHAR* pAtkOBJ = g_pObjMGR->Get_CharOBJ(staleDeathEvent.attacker_id, true);
            LogString(LOG_DEBUG_,
                "CombatTrace stale lethal event presented: kind %d attacker %d target %d event %u seq %u damage %d hp_after %d queue %d\n",
                static_cast<int>(staleDeathEvent.presentation_kind),
                staleDeathEvent.attacker_id,
                this->Get_INDEX(),
                staleDeathEvent.event_id,
                staleDeathEvent.defender_seq,
                staleDeathEvent.damage_value,
                staleDeathEvent.hp_after,
                static_cast<int>(m_CombatDamageQueue.size()));
            ApplyPresentedCombatDamage(pAtkOBJ, staleDeathEvent);
            CreateImmediateDigitEffect(staleDeathEvent.raw_damage);
        }
    }

    // Orphaned *non-lethal* damage sweep, defender side. Every cancellation path
    // for a deferred event lives on the attacker: the hit frame consumes it,
    // Dead() drains it, the swing sweep above cancels it. All three need the
    // attacker object to still exist and to still be tracking that exact event.
    // None of that holds when the attacker simply goes away -- it walked out of our
    // sectors (gsv_SUB_OBJECT -> CObjectMANAGER::Del_Object), the zone changed
    // (CObjectMANAGER::Clear), or it had two swings in flight and only the newest
    // one was ever tracked in m_dwPendingCombatSwingEventId.
    //
    // A stranded entry is not a cosmetic leak. has_pending_damage() gates BOTH
    // reconciliation paths -- the checkpoint fold in ApplyPresentedCombatDamage and
    // DeferCombatHPDriftIfIdle -- so one of them disables HP convergence for this
    // character for the rest of its life: every later hit then moves the bar by its
    // own digit alone and the client/server drift only accumulates. That is why the
    // drain-on-death machinery could be correct in isolation and still look broken
    // in a real session.
    //
    // Resolve exactly like a discarded projectile: fold the server-applied HP into
    // the shadow silently. No digit, no hit effect, no hit feedback -- the damage
    // was never presented and inventing it late would be a phantom hit.
    // The liveness predicate (fnPresentationStillLive) is defined above the
    // pending-death backstop, which shares it.
    static const DWORD kOrphanedDamageGraceMs = 3000;
    static const DWORD kOrphanedDamageHardCapMs = 8000;

    if (this->Get_HP() > DEAD_HP) {
        Rose::Combat::DamageEvent orphanEvent;
        bool bSweptOrphan = false;
        while (m_CombatDamageQueue.pop_stale_orphan(dwCurrentTime,
            kOrphanedDamageGraceMs,
            kOrphanedDamageHardCapMs,
            DEAD_HP,
            fnPresentationStillLive,
            orphanEvent)) {
            CObjCHAR* pAtkOBJ = g_pObjMGR->Get_CharOBJ(orphanEvent.attacker_id, false);
            if (pAtkOBJ) {
                pAtkOBJ->ClearPendingCombatSwingPresentation(orphanEvent.event_id);
            }

            bSweptOrphan = true;
            SetAuthoritativeHPFromDamageEvent(orphanEvent);
            LogString(LOG_DEBUG_,
                "CombatTrace orphaned damage swept: attacker %d target %d kind %d damage %d hp_after %d event %u seq %u age %u visible hp %d queue %d\n",
                orphanEvent.attacker_id,
                this->Get_INDEX(),
                static_cast<int>(orphanEvent.presentation_kind),
                orphanEvent.damage_value,
                orphanEvent.hp_after,
                orphanEvent.event_id,
                orphanEvent.defender_seq,
                (unsigned int)(dwCurrentTime - orphanEvent.queued_at_ms),
                this->Get_HP(),
                static_cast<int>(m_CombatDamageQueue.size()));
        }

        if (bSweptOrphan) {
            DeferCombatHPDriftIfIdle("orphaned damage swept");
        }
    }

    g_pObjMGR->AddViewObject(m_nIndex);

    //--------------------------------------------------------------------------------
    /// 거리에 따른 오브젝트들의 관리( 엔진에 등록 혹은 뺀다.. )
    /// 2004/3/17 클라이언트 차원에서 거리에 따른 모델의 관리는 불필요하다. 서버에서 난라온건 다
    /// 관리해준다. 필요할경우 LOD 적용이 반영된다. 2004/7/8 InsertToScene/removeFromScene 등은
    /// 필요없다 서버에서 받는데로 추가하고 삭제하라..
    //--------------------------------------------------------------------------------
    bool bInViewfrustum = false;
    /// int iDistance = CD3DUtil::distance ((int)g_GameDATA.m_PosCENTER.x,
    /// (int)g_GameDATA.m_PosCENTER.y, (int)m_PosCUR.x, (int)m_PosCUR.y); if ( iDistance <
    /// 8*4*nGRID_SIZE )
    {
        /// this->InsertToScene ();

        // char name & chatting message
        if (::inViewfrustum(this->GetZMODEL())) // 뷰프러스텀 안에 있으면 참, 없으면 거짓
        {
            bInViewfrustum = true;
            if (this->Get_TYPE() != OBJ_MOB) {
                g_pViewMSG->AddObjIDX(m_nIndex);
            }
        }
    } /*else
    {
        this->RemoveFromScene ();
    }*/

    //--------------------------------------------------------------------------------
    /// 뷰프러스텀 안에 있는 오브젝트들만 높이값 변경(부하 많이 먹기 때문)
    //--------------------------------------------------------------------------------
    if (bInViewfrustum) // 뷰프러스텀 안에 있는 오브젝트들만 높이값 변경(부하 많이 먹기 때문)
    {
        /// 내가 누군가에에 링크되어있다면.. 충돌처리 안함..
        //조성현 캐릭터 변신할때...
        // if(m_bDisguise)
        //{
        //	::setScale(this->m_hNodeMODEL, 1.0f, 1.0f, 1.0f);
        //}

        if (this->IsChild() == false)
            Adjust_HEIGHT();

        //조성현 캐릭터 변신할때...
        // if(m_bDisguise)
        //{
        //	::setLightingRecursive(this->GetZMODEL(), g_GameDATA.m_hCharacterLight2);
        //	::setVisibilityRecursive(this->GetZMODEL(), 0.15f);
        //	::setScale(this->GetZMODEL(), 0.7f, 0.7f, 0.7f);
        //	::setVisibleGlowRecursive( this->GetZMODEL(), 2, 0.2f, 0.5f, 0.945f );
        //}

    } else {

#if (1) /// 현재, 이동 시작시 높이 보정이 되기 때문에, 높이 보정 필요 없음.
        /// getPosition() writes ZZ_INFINITE (1e9) into the out-parameter when the
        /// node is NULL and its return value is ignored here, so an object without a
        /// model would otherwise hand 1e9 to the distance test below -- and, through
        /// Adjust_HEIGHT, to CTERRAIN::GetPATCH as an array index.
        if (this->HasModelNODEorReport("CObjCHAR::Proc"))
            ::getPosition(this->m_hNodeMODEL, (float*)m_PosCUR);
        // m_PosCUR.z = g_pAVATAR->Get_CurPOS().z; // 안보이는 캐릭터의 높이는 주인공 아바타의
        // 높이에 맞춤.

        /// 아바타 이거나( 카트를 탄상태가 아닌), 내가 카드일경우에만..
        /// if ( ( this->Is_AVATAR() && ( this->GetPetMode() < 0 ) ) ||
        ///	this->IsPET() )
        {
            D3DXVECTOR3 vAvatarPos = g_pAVATAR->Get_CurPOS();
            float fDistanceSquare2D = (vAvatarPos.x - m_PosCUR.x) * (vAvatarPos.x - m_PosCUR.x)
                + (vAvatarPos.y - m_PosCUR.y) * (vAvatarPos.y - m_PosCUR.y);
            const float fMinDistanceSquare2D = 4000.0f * 4000.0f;
            // 아주 가까운 거리에 있을 경우에만 높이 조정
            if (fDistanceSquare2D < fMinDistanceSquare2D) {
                Adjust_HEIGHT();
                //	// 이동 중일 거라는 가정이 성립한다면, 현재 위치가 바른 위치이다.
                //	//m_PosCUR.z = g_pTerrain->GetHeightTop(m_PosCUR.x, m_PosCUR.y);
                //	::setPosition (m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);
            }
        }
#endif
    }

    //--------------------------------------------------------------------------------
    /// 모션 프레임이 끝났는가?
    //--------------------------------------------------------------------------------
    m_bFrameING = this->ProcMotionFrame();

    // A remote caster's spent skill motion gives way to what comes next (see
    // EndSpentSkillMotion). Not for the local player, a rider or a mount, whose
    // skill flow is their own. A queued cast does not count as waiting: the server
    // plays its own release to the end before starting the next cast, so a cut
    // ran the client ahead and the start watchdog abandoned the cast (fairy 535,
    // 20:47:34: cut at frame 46, start 6 s later, the cast landed unanimated).
    if (m_bFrameING && !this->IsLocalAvatarAttacker() && !this->IsPET()
        && this->GetPetMode() < 0
        && this->EndSpentSkillMotion(
            !m_CommandQueue.IsEmpty() && !m_CommandQueue.HasAnySkillCommand())) {
        m_bFrameING = false;
    }

    //--------------------------------------------------------------------------------
    // 모션 루프가 끝났다.
    //--------------------------------------------------------------------------------
    if (!m_bFrameING) {
        //--------------------------------------------------------------------------------
        /// 항상 ActionSkillIDX 를 스킬 액션 시작시 DoingSkill 에 등록시키고 모션이 끝나면 리셋..(
        /// 모션프레임에서 스킬번호를 참조해야하기 때문에 )
        //--------------------------------------------------------------------------------
        // The release played to its end and its payload is still parked: its action
        // frame never drained it (no such frame in the clip, or a frame the handler
        // ignored). The sibling of "skill release replaced before its action frame".
        if (m_nDoingSkillIDX && Log::level_enabled(Rose::Common::LogLevel::Debug)
            && IsRemoteSkillCaster() && HasParkedSkillPayload(m_nDoingSkillIDX)) {
            LogString(LOG_DEBUG_,
                "CombatTrace skill release ended with its payload parked: caster %d skill %d frames %d state 0x%x command %s\n",
                this->Get_INDEX(),
                m_nDoingSkillIDX,
                m_pCurMOTION ? (int)m_pCurMOTION->m_wTotalFrame : -1,
                (unsigned int)Get_STATE(),
                CommandName(Get_COMMAND()));
        }
        m_nDoingSkillIDX = 0;

//박지호::카트 공격시 캐릭터를 않힌다.
#if defined(_GBC)
        Set_SitMode();
#endif
        // { added by zho 2003-12-17
        // 검잔상 중지
        for (short nI = 0; nI < 2; nI++) {
            if (m_hTRAIL[nI]) {
                ::controlTrail(m_hTRAIL[nI], 3); // 점차 사라짐.
            }
        }

        //--------------------------------------------------------------------------------
        /// 장비교체에 따른 적당한 모션 교체..
        //--------------------------------------------------------------------------------
        UpdateMotionByChangingEquip();

    } else if (Get_STATE() & CS_BIT_INT) // 이동작중에는 암거두 할수 없다.
    {
        return 1;
    }

    //--------------------------------------------------------------------------------
    /// 큐에 쌓인 명령 소진...
    /// CanApplyCommand 가 false 일때는 적용이 불가능하다.
    /// 현재는 m_bCastingSTART = true 일때만이다.
    //--------------------------------------------------------------------------------
    ProcQueuedCommand();

    //--------------------------------------------------------------------------------
    /// 캐스팅을 위한 틀별한 처리
    /// Skill_START 에서 m_bCastingSTART = true 로 만든다.
    /// 그러나 마지막 스킬액션이 끝난 시점을 알수 없으므로.. 일단
    /// 이것에 의존한다.
    /// 04/5/28 - Skill 시전( DO_SKILL 함수 ) 를 리팩토링 하면서 없어짐.( 필요가 없게 되었다. )
    //--------------------------------------------------------------------------------
    /// Casting_END ();

    //--------------------------------------------------------------------------------
    /// Effect_Of_Skill 타임아웃 체크
    //--------------------------------------------------------------------------------
    ProcTimeOutEffectedSkill();

    /// if current hp <= 0 do CMD die
    if (Get_HP() == 0) {
        _ASSERT(0 && "/// if current hp <= 0 do CMD die");
        this->SetCMD_DIE();
    }

    // Remote command trace -- Debug only, monsters in the local fight only
    // (IsCombatTraceSubject): each change of command with what the monster is
    // doing, and its queue drops named after it (CObjCommandManager). A monster
    // that stands still here while the server has it swinging (Rot Tracker,
    // 2026-09-29: attack orders arriving mid-cast, the cast released, then five
    // swings and no animation) reads as the command it fell into and the orders
    // it lost on the way.
    if (Log::level_enabled(Rose::Common::LogLevel::Debug)) {
        static const WORD kUntracedCommand = 0xFFFF;
        // The avatar is traced too (its own hit lag, 2026-09-29): its command
        // changes and queue drops, with the distance to its target.
        const bool bTraceAvatar = this == (CObjCHAR*)g_pAVATAR;
        const bool bTraceSubject = IsCombatTraceSubject() || bTraceAvatar;
        m_CommandQueue.SetTraceOwner(bTraceSubject ? this->Get_INDEX() : 0);
        if (Get_COMMAND() != m_wTracedCommand
            && (bTraceSubject || m_wTracedCommand != kUntracedCommand)) {
            // Distances in cm: to the avatar, and left to the move destination. A
            // run reads as a steady change across lines; a jump as a big change
            // with no "position snapped forward" line to explain it.
            const D3DXVECTOR3 vAvatarPos = g_pAVATAR ? g_pAVATAR->Get_CurPOS() : m_PosCUR;
            CObjCHAR* pTraceTarget = (CObjCHAR*)this->Get_TARGET();
            const int iDistTarget = pTraceTarget
                ? CD3DUtil::distance((int)m_PosCUR.x,
                      (int)m_PosCUR.y,
                      (int)pTraceTarget->m_PosCUR.x,
                      (int)pTraceTarget->m_PosCUR.y)
                : -1;
            LogString(LOG_DEBUG_,
                "CombatTrace %s command: obj %d %s -> %s state 0x%x target %d todo %d active %d casting %d result %d queue %d dist_avatar %d dist_goto %d dist_target %d%s\n",
                bTraceAvatar ? "avatar" : "remote",
                this->Get_INDEX(),
                m_wTracedCommand == kUntracedCommand ? "untraced" : CommandName(m_wTracedCommand),
                CommandName(Get_COMMAND()),
                (unsigned int)Get_STATE(),
                Get_TargetIDX(),
                m_nToDoSkillIDX,
                m_nActiveSkillIDX,
                m_bCastingSTART ? 1 : 0,
                bCanActionActiveSkill() ? 1 : 0,
                m_CommandQueue.GetCommandCount(),
                CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)vAvatarPos.x, (int)vAvatarPos.y),
                CD3DUtil::distance((int)m_PosCUR.x, (int)m_PosCUR.y, (int)m_PosGOTO.x, (int)m_PosGOTO.y),
                iDistTarget,
                bTraceSubject ? "" : " (leaves trace)");
        }
        m_wTracedCommand = bTraceSubject ? Get_COMMAND() : kUntracedCommand;
    }

    switch (Get_COMMAND()) {
        case CMD_DIE:
            return this->IsUSER();

        case CMD_SIT:
            return ProcCMD_SIT();

        case CMD_STOP:
            return ProcCMD_STOP();

        case CMD_MOVE:
            return ProcCMD_MOVE();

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

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: Set_SitMode()
///       : 카트가 공격할때 아바타를 앉친다
///
//--------------------------------------------------------------------------------
void
CObjCHAR::Set_SitMode(void) {

    if (this->GetPetMode() > 0) {
        //		if(this->m_pObjCART->Get_COMMAND() == CMD_ATTACK)
        this->Set_MOTION(this->m_pObjCART->GetRideAniPos());
    }
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: ProcCMD_Skill2OBJECT_PET()
///       : 펫 상태의 타켓스킬의 설정한다.
///
//--------------------------------------------------------------------------------
int
CObjCHAR::ProcCMD_Skill2OBJECT_PET() {

    CObjCHAR* pTarget = CSkillManager::GetSkillTarget(m_iServerTarget,
        (this->m_nToDoSkillIDX) ? this->m_nToDoSkillIDX : this->m_nActiveSkillIDX);

    if (pTarget) {
        //-----------------------------------------------------------------------------------------
        /// 아직 스킬 캐스팅을 시작하지 않았다면..
        //-----------------------------------------------------------------------------------------
        if (!m_bCastingSTART) {
            int iAttackRange = this->Get_AttackRange();

            //타켓 정보를 설정한다.
            m_pObjCART->m_PosGOTO = pTarget->Get_CurPOS();
            m_pObjCART->Set_TargetIDX(m_iServerTarget);

            if (m_pObjCART->Goto_TARGET(pTarget, iAttackRange) == false) {
                m_pObjCART->SetCMD_MOVE(pTarget->Get_CurPOS(), TRUE);
                return 1;
            } else {
                m_pObjCART->Set_STATE(CS_STOP);
                m_pObjCART->m_fCurMoveSpeed = 0;

                Set_STATE(CS_STOP);
                m_fCurMoveSpeed = 0;
            }

            if (!bCanStartSkill()) {
                // Pet
                m_pObjCART->Set_STATE(CS_STOP);
                m_pObjCART->m_fCurMoveSpeed = 0;

                //아바타
                Set_STATE(CS_STOP);
                m_fCurMoveSpeed = 0;
                /// this->Set_MOTION( this->GetANI_Casting() );
                return 1;
            }

            m_pObjCART->Set_ModelDIR(pTarget->m_PosCUR);
        }

        m_pObjCART->Set_ModelDIR(pTarget->m_PosCUR);

        //-----------------------------------------------------------------------------------------
        /// 타겟이 죽어버렸다...
        //-----------------------------------------------------------------------------------------
        if (pTarget->m_bDead) {
            SetEffectedSkillFlag(true);
        }

        //스킬 타입을 가져와서 카트가 스킬을 발동할지  체크한다.
        int sType = SKILL_TYPE(this->m_nToDoSkillIDX);

        ///카트::캐스팅 / 실제동작 적용...
        if (sType == -1) {
            m_pObjCART->m_nToDoSkillIDX = this->m_nToDoSkillIDX;

            if (m_pObjCART->m_SkillActionState == 0)
                m_pObjCART->m_SkillActionState = 1;

            m_pObjCART->Do_SKILL(this->Get_TargetIDX(), pTarget);
        }
        ///아바타::캐스팅 / 실제동작 적용...
        else {
            this->Do_SKILL(this->Get_TargetIDX(), pTarget);
        }

    }

    else {
        SetEffectedSkillFlag(true);
        m_nActiveSkillIDX = 0;
        Casting_END();
    }

    return 1;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: SetNewCommandAfterSkill_PET()
///       : 펫 상태의 타켓스킬의 설정한다.
///
//--------------------------------------------------------------------------------
void
CObjCHAR::SetNewCommandAfterSkill_PET(int iSkillNO) {

    switch (SKILL_ACTION_MODE(iSkillNO)) {
        case SA_STOP: {
            m_pObjCART->Set_COMMAND(CMD_STOP);
            this->Set_COMMAND(CMD_STOP);

            break;
        }

        case SA_ATTACK: {
            CObjCHAR* pTarget = reinterpret_cast<CObjCHAR*>(this->Get_TargetOBJ());
            // g_pObjMGR->Get_ClientCharOBJ(this->m_iServerTarget,false);

            if (pTarget) {
                /// 나일경우 PVP존이 아닌존에서 유져공격명령은 취소한다.
                if (this->IsA(OBJ_USER) && pTarget->IsUSER()) {
                    if (!g_pTerrain->is_pvp_zone() || !g_pAVATAR->is_pvp_enabled()
                        || !pTarget->is_pvp_enabled()) {
                        m_pObjCART->Set_COMMAND(CMD_STOP);
                        this->Set_COMMAND(CMD_STOP);
                    }
                } else {
                    // 죽을때 까지 공격 !!!
                    m_pObjCART->Start_ATTACK(pTarget);
                    m_pObjCART->Set_COMMAND(CMD_ATTACK);
                    this->Set_COMMAND(CMD_ATTACK);
                }
            } else {
                m_pObjCART->Set_COMMAND(CMD_STOP);
                this->Set_COMMAND(CMD_STOP);
            }

            break;
        }

        case SA_RESTORE: {
            //이전 공격으로 설정
            this->Set_COMMAND(this->Get_BECOMMAND());
            this->Set_BECOMMAND(CMD_STOP);

            if (m_pObjCART->Get_COMMAND() == CMD_ATTACK) {
                CObjCHAR* pTarget = (CObjCHAR*)(this->Get_TargetOBJ());
                // g_pObjMGR->Get_ClientCharOBJ(this->m_iServerTarget,false);

                if (pTarget) {
                    /// 나일경우 PVP존이 아닌존에서 유져공격명령은 취소한다.
                    if (this->IsA(OBJ_USER) && pTarget->IsUSER()) {
                        if (!g_pTerrain->is_pvp_zone() || !g_pAVATAR->is_pvp_enabled()
                            || !pTarget->is_pvp_enabled()) {
                            m_pObjCART->Set_COMMAND(CMD_STOP);
                            this->Set_COMMAND(CMD_STOP);
                        }
                    }
                    // 아니면 공격을 시도한다.
                    else {
                        m_pObjCART->Start_ATTACK(pTarget);
                        m_pObjCART->Set_COMMAND(CMD_ATTACK);
                        this->Set_COMMAND(CMD_ATTACK);
                    }
                }
            }
        }
    }
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: SetRideUser()
///       : 2인승을 한다.
///
//--------------------------------------------------------------------------------
BOOL
CObjCHAR::SetRideUser(WORD irideIDX) {
    //펫모드...
    if (this->GetPetMode() < 0)
        return FALSE;

    //카트생성...
    if (this->m_pObjCART == NULL)
        return FALSE;

    m_iRideIDX = g_pObjMGR->Get_ClientObjectIndex(irideIDX);

    CObjAVT* pTarget = g_pObjMGR->Get_CharAVT(m_iRideIDX, false);
    if (pTarget == NULL)
        return FALSE;

    //펫 모드 설정
    pTarget->SetPetType(this->GetPetMode());
    pTarget->m_pObjCART = this->m_pObjCART;
    pTarget->m_IsRideUser = TRUE;

    //카트에 탑승을 한다.
    this->m_pObjCART->Create(pTarget);

    pTarget->Set_COMMAND(CMD_STOP);
    pTarget->Set_STATE(CS_STOP);

    //아바타 무기 및 날개는 안보이도록 설정
    int iVisibilityPart[3] = {BODY_PART_KNAPSACK, BODY_PART_WEAPON_R, BODY_PART_WEAPON_L};

    for (register int i = 0; i < 3; i++) {
        CMODEL<CCharPART>* pCharPART = pTarget->m_pCharMODEL->GetCharPART(iVisibilityPart[i]);
        if (pCharPART) {
            short nI;

            for (nI = 0; nI < pCharPART->m_nPartCNT; nI++) {
                if (pTarget->m_phPartVIS[iVisibilityPart[i]][nI]) {
                    ::setVisibilityRecursive(pTarget->m_phPartVIS[iVisibilityPart[i]][nI], 0.0f);
                }
            }
        }
    }

    return TRUE;
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: ReleaseRideUser()
///       : 2인승을 해제한다.
///
//--------------------------------------------------------------------------------
void
CObjCHAR::ReleaseRideUser(void) {

    if (m_iRideIDX == 0)
        return;

    CObjAVT* pTarget = g_pObjMGR->Get_CharAVT(m_iRideIDX, false);
    if (pTarget == NULL)
        return;

    m_iRideIDX = 0;

    //펫 모드 설정
    pTarget->SetPetType(-1);
    pTarget->m_pObjCART = NULL;
    pTarget->m_IsRideUser = FALSE;

    pTarget->Set_STATE(CS_STOP);
    pTarget->SetCMD_STOP();

    //아바타 무기 및 날개는 보이도록 설정
    int iVisibilityPart[3] = {BODY_PART_KNAPSACK, BODY_PART_WEAPON_R, BODY_PART_WEAPON_L};

    for (register int i = 0; i < 3; i++) {
        CMODEL<CCharPART>* pCharPART = pTarget->m_pCharMODEL->GetCharPART(iVisibilityPart[i]);
        if (pCharPART) {
            short nI;

            for (nI = 0; nI < pCharPART->m_nPartCNT; nI++) {
                if (pTarget->m_phPartVIS[iVisibilityPart[i]][nI]) {
                    ::setVisibilityRecursive(pTarget->m_phPartVIS[iVisibilityPart[i]][nI], 1.0f);
                }
            }
        }
    }
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: ReleaseRideUser()
///       : 카트 보조에 탑승 했다면 자신은 뛰어 내린다.
///
//--------------------------------------------------------------------------------
void
CObjCHAR::ReleaseRideUser(WORD irideIDX) {

    // m_iRideIDX = g_pObjMGR->Get_ClientObjectIndex(irideIDX);
    CObjAVT* pTarget = g_pObjMGR->Get_CharAVT(irideIDX, false);
    if (pTarget == NULL)
        return;

    pTarget->m_pObjCART->UnLinkChild(1);

    //부모의 연결해제
    pTarget->m_pObjCART->GetParent()->m_iRideIDX = 0;
    pTarget->m_pObjCART->GetParent()->m_pRideUser = NULL;
    //펫 모드 설정
    pTarget->SetPetType(-1);
    pTarget->m_pObjCART = NULL;
    pTarget->m_IsRideUser = FALSE;

    pTarget->Set_STATE(CS_STOP);
    // pTarget->SetCMD_STOP();

    //뛰어 내리는 모션을 설정한다.
    pTarget->Set_MOTION(SKILL_ANI_ACTION_TYPE(27), 0, 1, false, 1);

    //아바타 무기 및 날개는 보이도록 설정
    int iVisibilityPart[3] = {BODY_PART_KNAPSACK, BODY_PART_WEAPON_R, BODY_PART_WEAPON_L};

    for (register int i = 0; i < 3; i++) {
        CMODEL<CCharPART>* pCharPART = pTarget->m_pCharMODEL->GetCharPART(iVisibilityPart[i]);
        if (pCharPART) {
            short nI;

            for (nI = 0; nI < pCharPART->m_nPartCNT; nI++) {
                if (pTarget->m_phPartVIS[iVisibilityPart[i]][nI]) {
                    ::setVisibilityRecursive(pTarget->m_phPartVIS[iVisibilityPart[i]][nI], 1.0f);
                }
            }
        }
    }
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: Ride_Cansel_Motion()
///       : 탑승 거부 모션을 설정한다.
///
//--------------------------------------------------------------------------------
void
CObjCHAR::Ride_Cansel_Motion(void) {

    this->Set_COMMAND(CMD_STOP);
    this->SetCMD_STOP();

    this->Set_MOTION(453, 0, 1, false, 1);
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// class : Stop_Cart
/// 박지호: 카트를 정지 시킨다.
///
//--------------------------------------------------------------------------------
void
CObjCHAR::Stop_Cart(void) {

    if (!m_pObjCART)
        return;

    m_pObjCART->Set_COMMAND(CMD_STOP);
    m_pObjCART->SetCMD_STOP();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : queuing the command
///				현재 명령을 적용할수 있는가?
///				현재의 명령을 세팅할수 없는 상태를 파악하라..
//--------------------------------------------------------------------------------

bool
CObjCHAR::CanApplyCommand() {
    /// 캐스팅이 시작되었다면 적용할수 없음..
    /// 또 result_of_skill 을 받았다면.. 결국 현재 시전할 스킬이 끝나기 전에는 모든 명령을
    /// 큐에넣는다. 이미 서버에선 결과가 적용된거기때문에 클라이언트도 무조건 스킬을 시전해야된다.
    if (this->m_bCastingSTART && bCanActionActiveSkill()) {
        return false;
    }

    /// 현재 수행되어야할 명령큐가 비어있지 않다면 먼저 큐의 명령을 수행해야하므로..
    // Except for a command the queue itself is running (m_bQueueGateBypass, remote
    // objects only): with more still queued behind it, it used to re-queue itself
    // instead of applying.
    if (!m_bQueueGateBypass && this->m_CommandQueue.IsEmpty() == false) {
        return false;
    }

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  : 쌓여진 명령들을 수행한다.
///			  매프레임 수행해야하는가?
//--------------------------------------------------------------------------------

void
CObjCHAR::ProcQueuedCommand() {
    if (m_CommandQueue.IsEmpty())
        return;

    /// 현재 스킬관련 명령이 수행중이거나 수행해야될 스킬이 세팅되어 있다면 기다려라..
    if (this->m_bCastingSTART && bCanActionActiveSkill()) {
        return;
    }

    // A remote caster's held skill command waits for the swing it would have cut
    // (see OwesConfirmedSwingHitFrame). Not for the avatar: its queue is driven by
    // its own click-time flow. Only while a cast is actually queued: a move or an
    // attack the server sent does not wait behind an owed swing (it replaced the
    // held cast, or arrived after it had run).
    if (this != (CObjCHAR*)g_pAVATAR && m_CommandQueue.HasAnySkillCommand()
        && OwesConfirmedSwingHitFrame(g_GameDATA.GetGameTime())) {
        return;
    }

    /// 일단 제일 마지막껏만 수행
    bool bSkillCommand = false;
    CObjCommand* pCommand = m_CommandQueue.PopLastCommand(bSkillCommand);

    if (pCommand) {
        if (!bSkillCommand && Log::level_enabled(Rose::Common::LogLevel::Debug)
            && IsCombatTraceSubject()) {
            LogString(LOG_DEBUG_,
                "CombatTrace queued command executed: obj %d type %s queue %d\n",
                this->Get_INDEX(),
                CObjCommandManager::TypeName(pCommand->GetType()),
                m_CommandQueue.GetCommandCount());
        }

        // A remote object's queue runs in order: the popped command applies even
        // with more queued behind it (a cast, then the move the server sent after
        // it), instead of re-queuing itself. The avatar keeps the old gate.
        m_bQueueGateBypass = this != (CObjCHAR*)g_pAVATAR;
        pCommand->Execute(this);
        m_bQueueGateBypass = false;

        /// Skill 명령이고 이미 Result 를 받은 명령이라면..
        if (bSkillCommand) {
            if (pCommand->bGetResultOfSkil()) {
                SetEffectedSkillFlag(true);
            }
        }
    
    // A remote caster's queued cast whose GSV_SKILL_START already arrived while it
    // was waiting: grant the start now. m_bCanStartSkill is one flag per object and
    // the previous cast's action (ProcSkillAction -> SetStartSkill(false)) clears
    // it, so a start received mid-queue was lost and the popped cast waited in
    // CS_STOP for a packet that had already come -- the boss's Fireball at
    // 16:14:48 never launched and the avatar died by the 6 s timeout.
    if (pCommand && bSkillCommand && this != (CObjCHAR*)g_pAVATAR && m_iQueuedSkillStarts > 0) {
        --m_iQueuedSkillStarts;
        SetStartSkill(true);
        LogString(LOG_DEBUG_,
            "CombatTrace queued skill start granted: caster %d todo %d remaining %d\n",
            this->Get_INDEX(),
            m_nToDoSkillIDX,
            m_iQueuedSkillStarts);
    } else if (pCommand && bSkillCommand && this != (CObjCHAR*)g_pAVATAR) {
        LogString(LOG_DEBUG_,
            "CombatTrace queued skill command popped without a start: caster %d todo %d start_flag %d\n",
            this->Get_INDEX(),
            m_nToDoSkillIDX,
            bCanStartSkill() ? 1 : 0);
    }
}
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

// A command that could not apply (a cast is running with its result in, or the queue
// is not empty) waits here. PopCommand only ever executes *validated* commands and
// deletes the rest, and only skill commands were ever validated (GSV_SKILL_START) --
// a rule written for the avatar's own click flow. For a remote object that meant
// every move / attack / stop the server sent while its queue was busy was thrown
// away: the Rot Tracker's run home (its leash) arrived mid-cast, was dropped, and
// the monster stood by the player while the server's copy ran 23 m away -- until
// the next move found it more than a second behind and Adj_MoveSPEED jumped it
// there (2026-09-29, twice in one fight). Remote objects now validate their
// queued commands too, so the newest one (PushCommand keeps only one non-skill
// command) runs as soon as the queue drains. The avatar keeps the old rule.
void
CObjCHAR::QueueNonSkillCommand(CObjCommand* pCommand) {
    if (this != (CObjCHAR*)g_pAVATAR) {
        pCommand->SetValid(true);
    }
    m_CommandQueue.PushCommand(pCommand);
}

/*override*/ void
CObjCHAR::PushCommandSit() {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_SIT);

    if (pCommand) {
        ((CObjSitCommand*)pCommand)->SetCMD_SIT();

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandStand() {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_STAND);

    if (pCommand) {
        ((CObjStandCommand*)pCommand)->SetCMD_STAND();

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandStop() {
    // A remote caster whose cast is held in the queue (behind an owed swing, see
    // OwesConfirmedSwingHitFrame) and is not casting yet: stop now, and leave the
    // queue alone. Queued, the stop would erase the held cast (PushCommand drops
    // result-less skill commands) -- and it is usually this client's own stop, a
    // chase arriving in range, re-issued every frame while the hold lasted (~90 in
    // two seconds on the Rot Tracker, the cast lost). The cast still runs when the
    // hold ends and replaces the stop motion.
    if (this != (CObjCHAR*)g_pAVATAR && !m_bCastingSTART && m_CommandQueue.HasAnySkillCommand()
        && !m_bQueueGateBypass) {
        m_bQueueGateBypass = true;
        this->SetCMD_STOP();
        m_bQueueGateBypass = false;
        return;
    }

    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_STOP);

    if (pCommand) {
        ((CObjStopCommand*)pCommand)->SetCMD_STOP();

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandMove(const D3DVECTOR& PosTO, BYTE btRunMODE) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_MOVE);

    if (pCommand) {
        ((CObjMoveCommand*)pCommand)->SetCMD_MOVE(PosTO, btRunMODE);

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandMove(WORD wSrvDIST, const D3DVECTOR& PosTO, int iServerTarget) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_MOVE);

    if (pCommand) {
        ((CObjMoveCommand*)pCommand)->SetCMD_MOVE(wSrvDIST, PosTO, iServerTarget);

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandAttack(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosTO) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_ATTACK);

    if (pCommand) {
        ((CObjAttackCommand*)pCommand)->SetCMD_ATTACK(iServerTarget, wSrvDIST, PosTO);

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandDie() {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_DIE);

    if (pCommand) {
        ((CObjDieCommand*)pCommand)->SetCMD_DIE();

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandToggle(BYTE btTYPE) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_TOGGLE);

    if (pCommand) {
        ((CObjToggleCommand*)pCommand)->SetCMD_TOGGLE(btTYPE);

        QueueNonSkillCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandSkill2Self(short nSkillIDX) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_Skill2SELF);

    if (pCommand) {
        ((CObjSkill2SelfCommand*)pCommand)->SetCMD_Skill2SELF(nSkillIDX);
        // Remote caster (anyone but the avatar). Valid at push: PopCommand deletes
        // an unvalidated skill command, and GSV_SKILL_START -- the avatar-flow
        // validator -- can arrive after an owed swing has already popped the queue
        // (a held Fireball was popped and deleted a second before its start packet;
        // it never played and its damage was eaten by the next melee hit frame).
        // NOT marked as "result received": PushCommand erases older result-less
        // skill commands, and that is wanted -- the server's newest skill command
        // replaces its previous one (SetCMD_Skill2OBJ is single-valued). Two
        // queued skill commands used to deadlock here: a popped command re-queued
        // itself while the queue was non-empty (CanApplyCommand), so neither ever
        // applied (the boss's Charge and Fireball, superseded within the same
        // second, reshuffled forever and the fireball damage landed on a melee
        // frame). ProcQueuedCommand's m_bQueueGateBypass has stopped that churn
        // since 2026-09-29; newest-wins stays the intended rule regardless.
        // The start permission for the new command is counted from its own
        // SKILL_START, so forget starts that belonged to the command just dropped.
        if (this != (CObjCHAR*)g_pAVATAR) {
            pCommand->SetValid(true);
            m_iQueuedSkillStarts = 0;
        }

        m_CommandQueue.PushCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandSkill2Obj(WORD wSrvDIST,
    const D3DVECTOR& PosTO,
    int iServerTarget,
    short nSkillIDX) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_Skill2OBJ);

    if (pCommand) {
        ((CObjSkill2ObjCommand*)pCommand)
            ->SetCMD_Skill2OBJ(wSrvDIST, PosTO, iServerTarget, nSkillIDX);
        // Remote caster (anyone but the avatar). Valid at push: PopCommand deletes
        // an unvalidated skill command, and GSV_SKILL_START -- the avatar-flow
        // validator -- can arrive after an owed swing has already popped the queue
        // (a held Fireball was popped and deleted a second before its start packet;
        // it never played and its damage was eaten by the next melee hit frame).
        // NOT marked as "result received": PushCommand erases older result-less
        // skill commands, and that is wanted -- the server's newest skill command
        // replaces its previous one (SetCMD_Skill2OBJ is single-valued). Two
        // queued skill commands used to deadlock here: a popped command re-queued
        // itself while the queue was non-empty (CanApplyCommand), so neither ever
        // applied (the boss's Charge and Fireball, superseded within the same
        // second, reshuffled forever and the fireball damage landed on a melee
        // frame). ProcQueuedCommand's m_bQueueGateBypass has stopped that churn
        // since 2026-09-29; newest-wins stays the intended rule regardless.
        // The start permission for the new command is counted from its own
        // SKILL_START, so forget starts that belonged to the command just dropped.
        if (this != (CObjCHAR*)g_pAVATAR) {
            pCommand->SetValid(true);
            m_iQueuedSkillStarts = 0;
        }

        m_CommandQueue.PushCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

/*override*/ void
CObjCHAR::PushCommandSkill2Pos(const D3DVECTOR& PosGOTO, short nSkillIDX) {
    CObjCommand* pCommand = m_CommandQueue.GetObjCommand(OBJECT_COMMAND_Skill2POS);

    if (pCommand) {
        ((CObjSkill2PosCommand*)pCommand)->SetCMD_Skill2POS(PosGOTO, nSkillIDX);
        // Remote caster (anyone but the avatar). Valid at push: PopCommand deletes
        // an unvalidated skill command, and GSV_SKILL_START -- the avatar-flow
        // validator -- can arrive after an owed swing has already popped the queue
        // (a held Fireball was popped and deleted a second before its start packet;
        // it never played and its damage was eaten by the next melee hit frame).
        // NOT marked as "result received": PushCommand erases older result-less
        // skill commands, and that is wanted -- the server's newest skill command
        // replaces its previous one (SetCMD_Skill2OBJ is single-valued). Two
        // queued skill commands used to deadlock here: a popped command re-queued
        // itself while the queue was non-empty (CanApplyCommand), so neither ever
        // applied (the boss's Charge and Fireball, superseded within the same
        // second, reshuffled forever and the fireball damage landed on a melee
        // frame). ProcQueuedCommand's m_bQueueGateBypass has stopped that churn
        // since 2026-09-29; newest-wins stays the intended rule regardless.
        // The start permission for the new command is counted from its own
        // SKILL_START, so forget starts that belonged to the command just dropped.
        if (this != (CObjCHAR*)g_pAVATAR) {
            pCommand->SetValid(true);
            m_iQueuedSkillStarts = 0;
        }

        m_CommandQueue.PushCommand(pCommand);
    } else
        assert(0 && " GetObjCommand failed ");
}

//----------------------------------------------------------------------------------------------------
/// @param
/// @brief Start vibration
//----------------------------------------------------------------------------------------------------

void
CObjCHAR::StartVibration() {
    m_ObjVibration.StartVibration();
}

//--------------------------------------------------------------------------------
/// class : CObjCHAR
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjCHAR::Set_HP(int iHP) {
    if (iHP == DEAD_HP)
        m_iHP = iHP;
    else {
        if (iHP <= 0)
            m_iHP = 1;
        else
            m_iHP = iHP;
    }
}
void
CObjCHAR::Set_MP(int iMP) {
    m_iMP = iMP;
}

int
CObjCHAR::Add_HP(int iAdd) {
    m_iHP += iAdd;

    if (m_iHP <= 0) {
        LogString(LOG_DEBUG_, "Caution : HP < 0 @CObjCHAR::Add_HP");
        m_iHP = 1;
    }

    if (m_iHP > Get_MaxHP())
        m_iHP = Get_MaxHP();
    return m_iHP;
}

int
CObjCHAR::Sub_HP(int iSub) {
    m_iHP -= iSub;
    if (m_iHP <= 0)
        m_iHP = 1;

    return m_iHP;
}

//----------------------------------------------------------------------------------------------------
/// @brief 캐릭터 위에 이펙트를 붙인다.
//----------------------------------------------------------------------------------------------------
void
CObjCHAR::ShowEffectOnCharByIndex(int iEffectIDX, int iSountIDX, bool bWeatherEffect) {
    if (iEffectIDX) {
        if (this->IsVisible()) {
            CEffect* pEffect = g_pEffectLIST->Add_EffectWithIDX(iEffectIDX, true);
            if (pEffect) {
                pEffect->LinkNODE(this->GetZMODEL());

                pEffect->SetParentCHAR(this);

                if (!bWeatherEffect)
                    this->AddExternalEffect(pEffect);
                else
                    this->AddWeatherEffect(pEffect);

                pEffect->InsertToScene();
            }
        }
    }

    if (iSountIDX) {
        g_pSoundLIST->IDX_PlaySound3D(iSountIDX, Get_CurPOS());
    }
}

void
CObjCHAR::ShowEffectOnCharByHash(int iEffectHash, int iSoundIDX, bool bWeatherEffect) {
    if (iEffectHash) {
        if (this->IsVisible()) {
            CEffect* pEffect = g_pEffectLIST->Add_EFFECT((t_HASHKEY)iEffectHash, true);
            pEffect->LinkNODE(this->GetZMODEL());

            pEffect->SetParentCHAR(this);

            if (!bWeatherEffect)
                this->AddExternalEffect(pEffect);
            else
                this->AddWeatherEffect(pEffect);

            pEffect->InsertToScene();
        }
    }

    if (iSoundIDX) {
        g_pSoundLIST->IDX_PlaySound3D(iSoundIDX, Get_CurPOS());
    }
}

void
CObjCHAR::AddWeatherEffect(CEffect* pEffect) {
    m_WeatherEffectLIST.AllocNAppend(pEffect);
}

void
CObjCHAR::DeleteWeatherEffect() {
    classDLLNODE<CEffect*>* pNode;
    pNode = m_WeatherEffectLIST.GetHeadNode();
    while (pNode) {
        /// 이펙트만 지우고 이펙트의 부모처리는 안한다. 왜냐? 내가 부모니까..
        g_pEffectLIST->Del_EFFECT(pNode->DATA, false);

        m_WeatherEffectLIST.DeleteNFree(pNode);
        pNode = m_WeatherEffectLIST.GetHeadNode();
    }

    m_WeatherEffectLIST.ClearList();
}

void
CObjCHAR::SetClanMark(WORD wMarkBack, WORD wMarkCenter) {
    m_wClanMarkBack = wMarkBack;
    m_wClanMarkCenter = wMarkCenter;
    if (m_ClanMarkUserDefined) {
        m_ClanMarkUserDefined->Release();
        m_ClanMarkUserDefined = NULL;
    }
}

void
CObjCHAR::SetClan(DWORD dwClanID,
    WORD wMarkBack,
    WORD wMarkCenter,
    const char* pszName,
    int iLevel,
    BYTE btClanPos) {
    // assert( pszName && dwClanID );
    if (pszName && dwClanID) {

        m_dwClanID = dwClanID;
        m_wClanMarkBack = wMarkBack;
        m_wClanMarkCenter = wMarkCenter;
        m_iClanLevel = iLevel;
        m_strClanName = pszName;
        m_strClanName.erase(remove(m_strClanName.begin(), m_strClanName.end(), ' '),
            m_strClanName.end());
        m_btClanPos = btClanPos;
    }
}

BYTE
CObjCHAR::GetClanPos() {
    return m_btClanPos;
}

void
CObjCHAR::SetClanPos(BYTE btPos) {
    m_btClanPos = btPos;
}

DWORD
CObjCHAR::GetClanID() {
    return m_dwClanID;
}

WORD
CObjCHAR::GetClanMarkBack() {
    return m_wClanMarkBack;
}

WORD
CObjCHAR::GetClanMarkCenter() {
    return m_wClanMarkCenter;
}

const char*
CObjCHAR::GetClanName() {
    return m_strClanName.c_str();
}

void
CObjCHAR::ResetClan() {
    m_dwClanID = 0;
    m_btClanPos = 0;
    m_wClanMarkBack = 0;
    m_wClanMarkCenter = 0;

    if (m_ClanMarkUserDefined) {
        m_ClanMarkUserDefined->Release();
        m_ClanMarkUserDefined = NULL;
    }
}
void
CObjCHAR::SetClanLevel(int iLevel) {
    m_iClanLevel = iLevel;
}
int
CObjCHAR::GetClanLevel() {
    return m_iClanLevel;
}

void
CObjCHAR::SetUserDefinedClanMark(CClanMarkUserDefined* pUserDefinedClanMark) {
    assert(pUserDefinedClanMark);
    m_ClanMarkUserDefined = pUserDefinedClanMark;
    pUserDefinedClanMark->AddRef();
}

///현재 서버와 클라이언트와 HP양이 틀린경우 그 값을 저장한다.
void
CObjCHAR::SetReviseHP(int hp) {
    m_ReviseHP = hp;
}

void
CObjCHAR::Reconcile_HP(int hp) {
    ReceiveAuthoritativeHP(hp);

    if (hp >= Get_HP()) {
        m_iPendingCombatHPCorrection = 0;
        ClearPendingAuthoritativeDeath();
        Set_HP(hp);
        return;
    }

    if (hp <= DEAD_HP && g_pAVATAR == this) {
        MarkPendingAuthoritativeDeath("hp reconciliation");
        return;
    }

    DeferCombatHPDriftIfIdle("hp reconciliation");
}

void
CObjCHAR::ReceiveAuthoritativeHP(int hp) {
    // Every authoritative HP sync (UpdateStats / GSV_SET_HPnMP / a heal checkpoint)
    // advances the arrival stamp. A damage event queued before this sync now has an
    // older arrival_seq and its hp_after checkpoint is treated as superseded in
    // ApplyPresentedCombatDamage.
    m_dwLastAuthoritativeSyncSeq = NextHPAuthoritySeq();
    SetAuthoritativeHP(hp);

    // The server reporting HP above DEAD_HP means it now considers this character
    // alive, which retires any death it announced earlier. Revive is exactly that
    // and nothing else signals it: Recv_cli_REVIVE_REQ sets HP to 30% of max and
    // teleports, and our server never sends GSV_REVIVE_REPLY at all (the client
    // handler for it only records a zone id).
    //
    // This has to run *before* the `hp >= Get_HP()` branch below. A revive
    // routinely lands under the stale visible bar -- if the death was never
    // presented the bar still shows pre-death HP, so a 30%-of-max revive compares
    // as a decrease, fell through to the drift path, and left
    // m_bPendingAuthoritativeDeath set. That flag makes
    // ShouldSuppressOutgoingDamageForPendingDeath blank every hit the avatar (or
    // its cart) lands, so the player revived and then missed everything until some
    // incoming hit happened to clear it.
    //
    // Any queued damage goes too: it was aimed at the character that just died,
    // and a queued lethal event would otherwise present that same death again at
    // the next hit frame. ClearAllDamage covers the queue, the drift correction
    // and the flag together.
    if (hp > DEAD_HP && m_bPendingAuthoritativeDeath) {
        ClearAllDamage();
    }
}

void
CObjCHAR::ReceiveHealCheckpoint(int hp) {
    // A direct heal used to be presented purely locally: the client re-derived the
    // amount and Add_HP'd the visible bar at the caster's action frame, and nothing
    // ever raised the shadow HP. The next hit's checkpoint then sat above the stale
    // shadow, the fold dragged the bar back to the pre-heal value, and only a later
    // regen sync (none at full HP) put it right. The server now ships the post-heal
    // HP in the effect packet; this is the same contract as the SET_HPnMP that
    // follows a potion, applied at receive so it is fresh by construction and
    // TCP-ordered against every queued hit -- older hits are caught by the
    // heal-in-flight guard, newer ones fold to their own lower checkpoints.
    //
    // What differs from Reconcile_HP is only that the visible raise waits for the
    // heal animation (RevealAuthoritativeHPRaise at the action frame). A checkpoint
    // *below* the visible bar means a queued older hit outweighs the heal; that is
    // the ordinary lower path.
    const int visibleBefore = Get_HP();
    ReceiveAuthoritativeHP(hp);

    if (hp < visibleBefore) {
        DeferCombatHPDriftIfIdle("heal checkpoint");
    }

    LogString(LOG_DEBUG_,
        "CombatTrace heal checkpoint received: target %d hp_after %d visible hp %d seq %u queue %d\n",
        this->Get_INDEX(),
        hp,
        visibleBefore,
        m_dwLastAuthoritativeSyncSeq,
        static_cast<int>(m_CombatDamageQueue.size()));
}

bool
CObjCHAR::RevealAuthoritativeHPRaise(const char* reason) {
    if (!m_bHasAuthoritativeHP) {
        return false;
    }

    const int visibleBefore = Get_HP();
    if (m_iAuthoritativeHP <= visibleBefore) {
        // Already revealed -- by a regen sync that arrived in between, or by a
        // newer hit whose overshoot clamp lifted the bar to the healed checkpoint.
        // Never lower here: a lower shadow is a queued hit's business.
        LogString(LOG_DEBUG_,
            "CombatTrace heal reveal no-op (%s): target %d visible hp %d authoritative hp %d\n",
            reason ? reason : "unknown",
            this->Get_INDEX(),
            visibleBefore,
            m_iAuthoritativeHP);
        return true;
    }

    m_iPendingCombatHPCorrection = 0;
    ClearPendingAuthoritativeDeath();
    Set_HP(m_iAuthoritativeHP);

    LogString(LOG_DEBUG_,
        "CombatTrace heal revealed (%s): target %d visible hp %d -> %d queue %d\n",
        reason ? reason : "unknown",
        this->Get_INDEX(),
        visibleBefore,
        m_iAuthoritativeHP,
        static_cast<int>(m_CombatDamageQueue.size()));
    return true;
}

namespace {
// A held drain heal is revealed by its drain within ~1.5 s (cast release to hit
// frame); past this the hold lapses and the presenter's usual rules apply again.
constexpr DWORD kHeldDrainHealMs = 3000;
} // namespace

void
CObjCHAR::ReceiveDrainHealCheckpoint(int hp) {
    // A monster's drain (Necromancer's Soul Siphon, 2026-10-24): the server sends the
    // caster's post-heal HP right after the damage payload. Taken like a Cure
    // checkpoint, the hits the player landed just before it -- still queued on this
    // monster, presented before the drain's action frame -- met the heal-in-flight
    // guard and were floored at the healed HP: the heal vanished into a hit that
    // barely moved the bar, and the reveal found nothing to raise. Held instead,
    // those hits present against their own checkpoints (IsBeforeHeldDrainHeal) and
    // RevealDrainHeal raises the bar when the drain lands. Monsters only.
    if (!this->IsA(OBJ_MOB)) {
        return;
    }
    const int visibleBefore = Get_HP();
    ReceiveAuthoritativeHP(hp);
    m_dwHeldDrainHealSeq = m_dwLastAuthoritativeSyncSeq;
    m_dwHeldDrainHealTime = g_GameDATA.GetGameTime();

    LogString(LOG_DEBUG_,
        "CombatTrace drain heal checkpoint held: target %d hp_after %d visible hp %d seq %u queue %d\n",
        this->Get_INDEX(),
        hp,
        visibleBefore,
        m_dwHeldDrainHealSeq,
        static_cast<int>(m_CombatDamageQueue.size()));
}

bool
CObjCHAR::IsBeforeHeldDrainHeal(const Rose::Combat::DamageEvent& event) {
    // Only while the hold is the latest authoritative word: a later sync or status
    // tick supersedes it, and then the ordinary rules are right again.
    return m_dwHeldDrainHealSeq != 0
        && this->IsA(OBJ_MOB)
        && event.arrival_seq != 0
        && event.arrival_seq < m_dwHeldDrainHealSeq
        && m_dwLastAuthoritativeSyncSeq == m_dwHeldDrainHealSeq
        && g_GameDATA.GetGameTime() - m_dwHeldDrainHealTime < kHeldDrainHealMs;
}

void
CObjCHAR::RevealDrainHeal() {
    if (!this->IsA(OBJ_MOB)) {
        return;
    }
    m_dwHeldDrainHealSeq = 0;
    RevealAuthoritativeHPRaise("drain action frame");
}

bool
CObjCHAR::IsDirectHealPayload(int iSkillIDX, int btSuccessBITS) {
    const int iSkillType = SKILL_TYPE(iSkillIDX);
    if (iSkillType != SKILL_ACTION_SELF_BOUND && iSkillType != SKILL_ACTION_TARGET_BOUND) {
        return false;
    }

    for (int i = 0; i < 2; i++) {
        if (!((0x01 << i) & btSuccessBITS)) {
            continue;
        }
        if (SKILL_STATE_STB(iSkillIDX, i) != 0) {
            continue;
        }
        if (SKILL_INCREASE_ABILITY(iSkillIDX, i) == AT_HP) {
            return true;
        }
    }
    return false;
}

///현재 서버와 클라이언트와 MP양이 틀린경우 그 값을 저장한다.
void
CObjCHAR::SetReviseMP(int mp) {
    m_ReviseMP = mp;
}
//-----------------------------------------------------------------------------
/// @brief 아루아 상태일경우 추가 능력치 계산관련: 2005/7/13 - nAvy
//-----------------------------------------------------------------------------
void
CObjCHAR::Calc_AruaAddAbility() {}

//-----------------------------------------------------------------------------
/// @brief 엔진에 공격속도변경시 이용되는 메쏘드			: 2005/7/13 - nAvy
//-----------------------------------------------------------------------------
float
CObjCHAR::Get_fAttackSPEED() {
    // Reached by CObjAVT / CObjUSER only (CObjMOB, CObjNPC and CObjCART override).
    //
    // For an avatar, stats.attack_speed is the server's total_attack_speed(): weapon,
    // passives, the server base, running buffs *and* the goddess effect are already in
    // it. It arrives through gsv_AVT_CHAR.m_nPsvAtkSpeed, gsv_SPEED_CHANGED and
    // UpdateStats, all of which the server fills from total_attack_speed() (the 2005
    // "passive only" wire comments were wrong). Adding m_EndurancePack's INC/DEC_ATK_SPD
    // and the goddess term on top -- what this did until 2026-09-19 -- counted every
    // attack-speed buff twice, so a buffed player saw their own swings faster than the
    // server actually ran them. Same rule as stats.move_speed, which the client also
    // applies verbatim. The server owns the cadence; the client only animates it.
    //
    // CObjMOB keeps its STB + endurance-delta version because the server never syncs a
    // monster's speed.
    const int iR = this->GetOri_ATKSPEED();
    return (iR > 30) ? (iR / 100.f) : 0.3f;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @brief  : 몹 생성 순서를 .. static
//--------------------------------------------------------------------------------

DWORD CObjMOB::m_dwCreateOrder = 0;

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @brief  : constructor
//--------------------------------------------------------------------------------

CObjMOB::CObjMOB() {
    m_nQuestIDX = 0;

    m_iMobAniSkill = MOB_ANI_CASTION01;
    m_dwNextShoutTime = 0;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @brief  : destructor
//--------------------------------------------------------------------------------

CObjMOB::~CObjMOB() {
    /*
    if ( m_nQuestIDX ) {
        g_pEventLIST->Del_EVENT (xxx);
    }
    */
    //	LogString (LOG_DEBUG_, "   CObjMOB::~CObjMOB ( charNo:%d, %s ), Obj:%d  \n", m_nCharIdx,
    // Get_NAME(), m_nIndex );
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param CGameOBJ *pSourOBJ
/// @param short nEventIDX
/// @brief  : 몹에 설정된 이벤트 처리..( NPC의 대화 이벤트 등 )
//--------------------------------------------------------------------------------

bool
CObjMOB::Check_EVENT(CGameOBJ* pSourOBJ, short nEventIDX) {
    CGameOBJ* pGameObj = pSourOBJ;
    /// Pet 라면 부모를 체크
    if (pSourOBJ->IsPET()) {
        pGameObj = (CGameOBJ*)((CObjCART*)pSourOBJ)->GetParent();
    }

    // A daily quest board has no dialog: the server sends its quests and opens the UI2
    // board window (CDailyQuests, RoseRmlDailyBoard).
    if (pGameObj->IsA(OBJ_USER) && this->Get_CharNO() == DAILY_BOARD_NPC) {
        CDailyQuests::Instance().SetClickedBoard(this->Get_INDEX());
        g_pNet->Send_cli_DAILY_QUEST(DAILY_CLI_OPEN, this->Get_INDEX(), 0, 0);
        return true;
    }

    if (pGameObj->IsA(OBJ_USER) && m_nQuestIDX) {
        return g_pEventLIST->Run_EVENT(this->Get_INDEX(), m_nQuestIDX, nEventIDX);
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  : CObjCHAR *pAtk
/// @brief  : 사망시 발생 이벤트..
//--------------------------------------------------------------------------------

void
CObjMOB::Do_DeadEvent(CObjCHAR* pAtk) {
    QF_doQuestTrigger(NPC_DESC(m_nCharIdx));
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 몹 생성
//--------------------------------------------------------------------------------

bool
CObjMOB::Create(short nCharIdx, const D3DVECTOR& Position, short nQuestIDX, bool bRunMODE) {
    char* szName = CStr::Printf(NAME_MOB_MODEL, NPC_NAME(nCharIdx), this->m_dwCreateOrder++);

    CCharMODEL* pMODEL = g_MOBandNPC.GetMODEL(nCharIdx);

    m_nCharIdx = nCharIdx;
    m_fScale = NPC_SCALE(nCharIdx) / 100.f;
    /// GetMODEL returns NULL for a row that has no model at all; GetPartCNT() was
    /// called on it unguarded. CreateCHAR itself handles a NULL model, so all this
    /// needs is to not dereference it on the way in.
    if (CObjCHAR::CreateCHAR(szName, pMODEL, pMODEL ? pMODEL->GetPartCNT() : 0, Position)) {
        this->m_iHP = NPC_HP(m_nCharIdx);
        this->m_iMaxHP = NPC_HP(m_nCharIdx) * NPC_LEVEL(m_nCharIdx);

        if (this->m_iHP < 0)
            g_pCApp->ErrorBOX("ERROR:: HP <= 0 !!!", (char*)NPC_NAME(nCharIdx));

        this->m_bRunMODE = bRunMODE;
        this->m_fRunAniSPEED = 1.0f;
        //		this->m_fAtkAniSPEED  = (NPC_ATK_SPEED( m_nCharIdx ) / 100.f);

        // this->Adjust_HEIGHT ();

        // EVENT ...
        m_nQuestIDX = nQuestIDX;

        this->New_EFFECT(BODY_PART_WEAPON_R, NPC_R_WEAPON(m_nCharIdx));
        this->New_EFFECT(BODY_PART_WEAPON_L, NPC_L_WEAPON(m_nCharIdx));

        //----------------------------------------------------------------------------------------------------
        /// Glow effect
        //----------------------------------------------------------------------------------------------------
        unsigned int iColor = NPC_GLOW_COLOR(nCharIdx);
        if (iColor) {
            D3DXCOLOR color = CGameUtil::GetRGBFromString(iColor);
            ::setVisibleGlowRecursive(this->GetZMODEL(), 2, color.r, color.g, color.b);
        }

        this->stats.move_speed = NPC_RUN_SPEED(m_nCharIdx);
        this->stats.attack_speed = NPC_ATK_SPEED(m_nCharIdx);

        this->stats.attack_power = NPC_ATK(m_nCharIdx);
        this->stats.hit_rate = NPC_HIT(m_nCharIdx);

        return true;
    }

    LogString(LOG_DEBUG_, "MOB Char create failed .. %d: %s \n", nCharIdx, NPC_NAME(nCharIdx));

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 도망..
//--------------------------------------------------------------------------------

void
CObjMOB::Run_AWAY(int iDistance) {
    D3DVECTOR pos;

    pos.x = RANDOM(iDistance * 2) - iDistance;
    pos.y = RANDOM(iDistance * 2) - iDistance;
    pos.x += m_PosBORN.x;
    pos.y += m_PosBORN.y;

    this->SetCMD_MOVE(pos, true);
    this->Set_COMMAND(CMD_RUNAWAY);
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 캐릭터 변경..( 그래서 모델노드는 안지우나? )
//--------------------------------------------------------------------------------

/// A failed change must not leave the object alive with no model. DeleteCHAR()
/// has already torn the old character down by the time Create() is attempted, so
/// returning false here used to strand a CObjCHAR that every per-frame model path
/// then skipped -- a nameless, unclickable, invisible monster that flooded the log
/// with "getVisibility() failed" and corrupted the heap at zone teardown.
///
/// The usual cause is data, not code: any AI Change_CHAR action naming a monster
/// that is missing from LIST_NPC (Karkia's Ghost Seed asked for 2734-2738, none of
/// which were imported). Fall back to the character we were already showing; only
/// if *that* cannot be rebuilt is the object genuinely unpresentable, and then it
/// is better to say so loudly than to keep a broken object in the world.
bool
CObjMOB::Change_CHAR(int nCharIDX) {
    const short nPrevCharIdx = m_nCharIdx;

    this->DeleteCHAR();

    D3DVECTOR PosBORN = Get_BornPOSITION();

    if (!this->Create(nCharIDX, m_PosCUR, m_nQuestIDX, m_bRunMODE)) {
        LOG_WARN("Change_CHAR to npc {} failed; restoring npc {} (client_idx {})",
            nCharIDX,
            (int)nPrevCharIdx,
            (int)m_nIndex);

        this->DeleteCHAR();
        if (nPrevCharIdx == nCharIDX
            || !this->Create(nPrevCharIdx, m_PosCUR, m_nQuestIDX, m_bRunMODE)) {
            LOG_WARN("Change_CHAR could not restore npc {} either (client_idx {}); "
                     "the object has no model and must be removed",
                (int)nPrevCharIdx,
                (int)m_nIndex);
            return false;
        }

        m_PosBORN = PosBORN;
        return false;
    }

    m_PosBORN = PosBORN;
    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 구현사항 없음
//--------------------------------------------------------------------------------

bool
CObjMOB::Create_PET(int nCharIDX) {
#ifdef __VIRTUAL_SERVER
    return (g_pObjMGR->Add_MobCHAR(0, nCharIDX, m_PosCUR, 0, true) ? true : false);
#else
    return false;
#endif
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 인공지능 메세지..
//--------------------------------------------------------------------------------

void
CObjMOB::Say_MESSAGE(char* szMessage) {
    // AddMsgToChatWND (CStr::Printf("%s> %s", this->Get_NAME (), szMessage ), g_dwBLACK );
    g_UIMed.AddChatMsg(g_pObjMGR->Get_ServerObjectIndex(this->Get_INDEX()), szMessage, g_dwRED);
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 지속형의 변경수치 적용을 위해서 현재 적용되어있는 능력수치( 패시브 스킬 포함 )
//--------------------------------------------------------------------------------

int
CObjMOB::Get_DefaultAbilityValue(int iType) {
    switch (iType) {
        case AT_SPEED:
        case AT_ATK_SPD:
            return 1;

        case AT_MAX_HP: {
            return this->m_iMaxHP;
        } break;

        case AT_MAX_MP: {
            return this->m_iMaxMP;
        } break;

        default:
            return 1;
    }

    return 1;
}

//--------------------------------------------------------------------------------
/// class : CObjMOB
/// @param  :
/// @brief  : 공격 거리.. 스킬사용중이면 스킬테이블에서 아니면 NPC 테이블이겠지..
//--------------------------------------------------------------------------------

int
CObjMOB::Get_AttackRange() {
    /// 스킬에 공격 거리가 입력되어 있다면 스킬거리 아니면 무기 거리..
    if (this->m_nToDoSkillIDX > 0) {
        if (this->m_nToDoSkillIDX < g_SkillList.Get_SkillCNT()) {
            if (SKILL_DISTANCE(this->m_nToDoSkillIDX)) {
                return SKILL_DISTANCE(this->m_nToDoSkillIDX);
            }
        } else
            assert(0 && "Get_AttackRange Failed[ ToDoSkillIDX is invalid ]");
    }

    /// 스킬에 공격 거리가 입력되어 있다면 스킬거리 아니면 무기 거리..
    // if ( this->m_nToDoSkillIDX && SKILL_DISTANCE( this->m_nToDoSkillIDX ) )
    //{
    //	return SKILL_DISTANCE( this->m_nToDoSkillIDX );
    //}

    // Default attack range...
    return (Def_AttackRange() + (Get_SCALE() * 120));
}

//------------------------------------------------------------------------------------------------
/// 몬스터 정지시 사운드 출력..
/// An idle monster's shout (LIST_NPC col 30). Retail rolled 20% at the end of every idle loop
/// with no spacing, so a pack turned it into a constant drone. Now a monster shouts at most
/// once every kShoutMonsterGapMs (+ random), all monsters together at most once every
/// kShoutAnyGapMs (+ random), and only within the sound's own attenuation range: DirectSound
/// stops attenuating past its max distance, so a monster 200 m away played at the same 20%
/// volume as one at 50 m.
//------------------------------------------------------------------------------------------------
namespace {
const DWORD kShoutMonsterGapMs = 15000;
const DWORD kShoutMonsterJitterMs = 15000;
const DWORD kShoutAnyGapMs = 4000;
const DWORD kShoutAnyJitterMs = 3000;
DWORD s_dwNextAnyShoutTime = 0;
} // namespace

void
CObjMOB::PlayStopSound() {
    const DWORD dwNow = g_GameDATA.GetGameTime();
    // 0 = no shout yet (a plain signed compare against 0 fails once uptime passes 24.8 days)
    if (m_dwNextShoutTime && (int)(dwNow - m_dwNextShoutTime) < 0)
        return;
    if (s_dwNextAnyShoutTime && (int)(dwNow - s_dwNextAnyShoutTime) < 0)
        return;

    if (g_pAVATAR) {
        const D3DVECTOR& vAvatar = g_pAVATAR->Get_CurPOS();
        const float fDX = m_PosCUR.x - vAvatar.x;
        const float fDY = m_PosCUR.y - vAvatar.y;
        if (fDX * fDX + fDY * fDY > SOUND_DEFAULT_MAX_DISTANCE * SOUND_DEFAULT_MAX_DISTANCE)
            return;
    }

    int iIndex = NPC_NORMAL_EFFECT_SOUND(this->Get_CharNO());
    if (!g_pSoundLIST->IDX_PlaySound3D(iIndex, this->Get_CurPOS()))
        return;

    m_dwNextShoutTime = dwNow + kShoutMonsterGapMs + RANDOM(kShoutMonsterJitterMs);
    s_dwNextAnyShoutTime = dwNow + kShoutAnyGapMs + RANDOM(kShoutAnyJitterMs);
}

/*override*/ int
CObjMOB::Proc() {
    int iResult = CObjCHAR::Proc();

    //--------------------------------------------------------------------------------
    // 모션 루프가 끝났다.
    //--------------------------------------------------------------------------------
    if (this->Get_COMMAND() == CMD_STOP) {
        if (!m_bFrameING) {
            if (RANDOM(100) < 20)
                PlayStopSound();
        }
    }

    return iResult;
}

//--------------------------------------------------------------------------------
// 05.05.19 icarus:: WOW방식의 퀘스트 노출 시스템 적용을 위해 추가..
CObjNPC::CObjNPC() {
    m_nQuestSignal = -1;
    m_dwQuestSignalTIME = 0;
}

void
CObjNPC::SetEventValue(int iEventValue) {
    m_iEventSTATUS = iEventValue;
}

int
CObjNPC::GetEventValue() {
    return m_iEventSTATUS;
}

// Overhead quest icon refresh: quest packets flip g_pAVATAR->m_bQuestUpdate
// (reset after the char loop in ProcOBJECT), while the periodic tick catches
// conditions with no packet of their own (fetch-item counts, level checks).
#define QUEST_SIGNAL_REFRESH_MS 2000

int
CObjNPC::Proc() {
    // a daily quest board: "!" a quest to take, "?" one to turn in here (CDailyQuests)
    if (this->Get_CharNO() == DAILY_BOARD_NPC && g_pAVATAR && g_pTerrain) {
        m_nQuestSignal = CDailyQuests::Instance().BoardSignal((short)g_pTerrain->GetZoneNO());
        return CObjMOB::Proc();
    }

    if (m_nQuestIDX > 0 && g_pAVATAR) {
        DWORD dwNow = g_GameDATA.GetGameTime();

        if (m_nQuestSignal < 0 || g_pAVATAR->m_bQuestUpdate
            || dwNow - m_dwQuestSignalTIME >= QUEST_SIGNAL_REFRESH_MS) {
            m_nQuestSignal = g_pEventLIST->GetNpcQuestSignal(this->Get_INDEX(), m_nQuestIDX);
            m_dwQuestSignalTIME = dwNow;
        }
    }

    return CObjMOB::Proc();
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : constructor
//--------------------------------------------------------------------------------

CObjAVT::CObjAVT() {
    //	m_fScale  = 0.5;
    m_dwSitTIME = 0;
    m_bIsFemale = false;
    m_bRunMODE = true;

    m_pCharMODEL = &m_CharMODEL; // Init ..

    m_iExpression = 0;

    m_iDoChangeWeaponR = 0;
    m_iDoChangeWeaponL = 0;
    m_iCon = 1;
    m_iRecoverHP = 1;
    m_iRecoverMP = 1;

    m_iLevel = 1;

    ::ZeroMemory(m_sPartItemIDX, sizeof(tagPartITEM) * MAX_BODY_PART);

    ///
    /// Personal store
    ///
    m_bPersonalStoreMode = false;
    m_pObjPersonalStore = NULL;

    ///
    /// pet
    ///
    ::ZeroMemory(m_sPetPartItemIDX, sizeof(tagPartITEM) * MAX_RIDING_PART);
    // m_iPetType			= 0;
    // m_pObjCART			= NULL;
    m_btWeightRate = 0;

    m_pWeaponJemEffect = 0;
    m_nStamina = 0; ///최소값으로 셋팅
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : destructor
//--------------------------------------------------------------------------------

CObjAVT::~CObjAVT() {
    DeleteCart();

    //--------------------------------------------------------------------------------
    /// 재밍,재련관련 효과 지우기.
    //--------------------------------------------------------------------------------
    DeleteGemmingEffect();
    DeleteGreadEffect();

    if (m_pObjPersonalStore) {
        delete m_pObjPersonalStore;
        m_pObjPersonalStore = NULL;
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 파트 조각 세팅( 세팅만 )
//--------------------------------------------------------------------------------

void
CObjAVT::SetPartITEM(short nPartIdx, short nItemNo) {
    this->New_EFFECT(nPartIdx, nItemNo, false);

    m_sPartItemIDX[nPartIdx].m_nItemNo = nItemNo;

    /// 아이템이 비워지는거라면 모든 데이터 클리어.
    if (nItemNo == 0) {
        m_sPartItemIDX[nPartIdx].m_bHasSocket = false;
        m_sPartItemIDX[nPartIdx].m_cGrade = 0;
        m_sPartItemIDX[nPartIdx].m_nGEM_OP = 0;
    }

    // g_pSoundLIST->IDX_PlaySound( SOUND_EQUIP_ITEM  );
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : ** 엔진 좌표가 넘어와야 한다.
///				아바자 생성
//--------------------------------------------------------------------------------

bool
CObjAVT::Create(const D3DVECTOR& Position, BYTE btCharRACE) {
    m_btRace = btCharRACE;
    m_bIsFemale = btCharRACE & 0x01;
    m_CharMODEL.Set_SEX(m_bIsFemale);

    for (short nItemIDX, nI = 0; nI < MAX_BODY_PART; nI++) {
        nItemIDX = m_sPartItemIDX[nI].m_nItemNo;

        /// 머리카락이라면 모자와 어울리는 머리카락으로 교체.
        if (nI == BODY_PART_HAIR) {
            nItemIDX += HELMET_HAIR_TYPE(m_sPartItemIDX[BODY_PART_HELMET].m_nItemNo);
        }

        /// 얼굴이라면 현재의 표정 얼굴로 교체..
        if (nI == BODY_PART_FACE) {
            nItemIDX += GetCharExpression();
        }

        this->m_CharMODEL.SetPartMODEL(nI, nItemIDX);
        // this->New_EFFECT( nI, nItemIDX );
    }

    D3DVECTOR charPos = Position;
    charPos.z = g_pTerrain->GetHeightTop(Position.x, Position.y);

    if (CObjCHAR::CreateCHAR((char*)m_Name.c_str(), &m_CharMODEL, MAX_BODY_PART, charPos)) {
        // stats.attack_speed is server-authoritative. A remote avatar arrives with
        // gsv_AVT_CHAR.m_nPsvAtkSpeed already written by Recv_gsv_AVT_CHAR (which runs
        // *before* Add_AvtCHAR -> Create), and the local avatar gets UpdateStats right
        // after JOIN_ZONE. This used to overwrite both unconditionally with
        // 1500 / (WEAPON_ATTACK_SPEED(BODY_PART_WEAPON_R) + 5) -- but BODY_PART_WEAPON_R
        // is the slot index (8), not an item number, so it read LIST_WEAPON row 8
        // (Elven Sword, speed 10) and put every player on exactly 100 = 1.0x until a
        // GSV_SPEED_CHANGED happened to arrive for them. Observers saw everyone swing
        // at "normal speed" (2026-09-19). Only seed when nothing has been synced yet,
        // and then from the weapon actually equipped, like the server's update_speed().
        if (this->stats.attack_speed == 0) {
            this->stats.attack_speed = (uint16_t)(1500.f
                / (WEAPON_ATTACK_SPEED(this->GetPartITEM(BODY_PART_WEAPON_R)) + 5));
        }

        m_iHP = 100;

        // SetPartITEM에서 생성된 효과 link
        this->Link_EFFECT();

        // 케릭터 신장.
        m_fStature = ::getModelHeight(this->m_hNodeMODEL);

        // Part effects for everything already worn when the avatar is built.
        // This used to cover only the two weapon slots (trails), and the per-part
        // call in the loop above was commented out. Equipping in game goes through
        // SetPartITEM(short, short), which calls New_EFFECT, but the initial load
        // (Set_EquipITEM for the local avatar, SetAllPARTS for remote ones) only
        // stores the index -- so a back item with a ZSC dummy effect (Phoenix
        // Wings) showed nothing until it was taken off and put back on. Run the
        // same New_EFFECT for every slot, with the hair/face index resolved the
        // way SetPartMODEL above resolved it, so the effect lookup sees the same
        // model the part was built from. It has to run after CreateCHAR because
        // New_EFFECT links to m_phPartVIS, which only exists from then on.
        for (short nItemIDX, nI = 0; nI < MAX_BODY_PART; nI++) {
            nItemIDX = m_sPartItemIDX[nI].m_nItemNo;
            if (nI == BODY_PART_HAIR) {
                nItemIDX += HELMET_HAIR_TYPE(m_sPartItemIDX[BODY_PART_HELMET].m_nItemNo);
            }
            if (nI == BODY_PART_FACE) {
                nItemIDX += GetCharExpression();
            }
            this->New_EFFECT(nI, nItemIDX);
        }

        CreateGemmingEffect();
        CreateGradeEffect();

        return true;
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 클래스 내부에 설정된 아바타 정보를 이용해서, 업데이트 한다.
//--------------------------------------------------------------------------------

void
CObjAVT::Update(bool bUpdateBONE) {
    // 0. 효과 unlink  :: DeletePARTS에서 삭제되면서 엔진에서 자동으로 unlink ??
    this->Unlink_EFFECT();

    // 1. 지우기
    // addRenderUnit 된것들은 clearRenderUnit ( HNODE hVisible ); 로 삭제
    // loadVisible 된것등은 unloadVisible로 삭제...
    this->DeletePARTS(false);

    //--------------------------------------------------------------------------------
    /// 재밍,재련관련 효과 지우기.
    //--------------------------------------------------------------------------------
    DeleteGemmingEffect();
    DeleteGreadEffect();

    if (bUpdateBONE) {
        m_pCharMODEL->UnlinkBoneEFFECT(m_ppBoneEFFECT);

        this->UnloadModelNODE();
        this->LoadModelNODE((char*)m_Name.c_str());
        if (m_bIsVisible) {
            ::insertToScene(m_hNodeMODEL);
            ::setPosition(this->m_hNodeMODEL, m_PosCUR.x, m_PosCUR.y, m_PosCUR.z);
        }

        m_pCharMODEL->LinkBoneEFFECT(m_hNodeMODEL, m_ppBoneEFFECT);
    }

    // 2. 데이타 설정.
    for (short nItemIDX, nI = 0; nI < MAX_BODY_PART; nI++) {
        nItemIDX = m_sPartItemIDX[nI].m_nItemNo;

        if (nI == BODY_PART_HAIR) {
            nItemIDX += HELMET_HAIR_TYPE(m_sPartItemIDX[BODY_PART_HELMET].m_nItemNo);
        }

        /// 얼굴이라면 현재의 표정 얼굴로 교체..
        if (nI == BODY_PART_FACE) {
            nItemIDX += GetCharExpression();
        }

        this->m_CharMODEL.SetPartMODEL(nI, nItemIDX);
    }

    // 4. 모델 설정.
    this->CreatePARTS((char*)m_Name.c_str());

    this->InsertToScene();

    // 5. 효과 relink
    this->Link_EFFECT();

    //----------------------------------------------------------------------------------------------------
    /// @brief 재밍, 재련관련 이펙트 생성
    //----------------------------------------------------------------------------------------------------

    // 2005. 06. 15 박 지호
    Set_RareITEM_Glow();

    CreateGemmingEffect();
    CreateGradeEffect();

// 6. 무기가 바뀌어 현재 진행중 모션이 틀려 질경우...
#pragma message("TODO:: change motion ..." __FILE__)

    // 케릭터 신장. // 여긴 이상함 검잔상이나 기타 오브젝트의 높이도 구함.. InsertToScene 안으로
    // 옮기자..
    m_fStature = ::getModelHeight(this->m_hNodeMODEL);

    /// 카트를 타고 있다면..
    if (GetPetMode() >= 0) {
        this->UpdatePet();
    }

    /// CheckVisibiliey
    m_EndurancePack.UpdateVisibility();
}

//----------------------------------------------------------------------------------------------------
/// @brief 재밍, 재련관련 이펙트..
//----------------------------------------------------------------------------------------------------
const int iWeaponAttachedEffectDummyNO = 2;
void
CObjAVT::CreateGemmingEffect() {
    //----------------------------------------------------------------------------------------------------
    /// @brief 재밍이나 재련관련.. 붙었다면 효과를 붙여라..
    //----------------------------------------------------------------------------------------------------

    for (int i = BODY_PART_WEAPON_R; i <= BODY_PART_WEAPON_L; i++) {
        int iPartIdx = i;
        int iItemIDX = m_sPartItemIDX[iPartIdx].m_nItemNo;
        if (iItemIDX == 0)
            continue;

        if (m_sPartItemIDX[iPartIdx].m_bHasSocket && m_sPartItemIDX[iPartIdx].m_nGEM_OP > 300) {
            int iEffectIDX = 0;

            iEffectIDX = GEMITEM_ATTACK_EFFECT(m_sPartItemIDX[iPartIdx].m_nGEM_OP);
            if (iEffectIDX) {
                /// List_Effect 에는 4개까지 효과를 박을수 있지만.. 하나만..
                int iStartPointNO = 0;
                switch (iPartIdx) {
                    case BODY_PART_WEAPON_R:
                        iStartPointNO = WEAPON_GEMMING_POSITION(iItemIDX);
                        break;

                    case BODY_PART_WEAPON_L:
                        iStartPointNO = SUBWPN_GEMMING_POSITION(iItemIDX);
                        break;
                }

                for (int i = 0; i < 1; i++) {
                    int iEffect = EFFECT_POINT(iEffectIDX, i);

                    m_pWeaponJemEffect = g_pEffectLIST->Add_EffectWithIDX(iEffect);
                    if (m_pWeaponJemEffect) {
                        CMODEL<CCharPART>* pCharPART =
                            g_DATA.Get_CharPartMODEL(iPartIdx, iItemIDX, this->IsFemale());

                        if (pCharPART && m_phPartVIS[iPartIdx]
                            && iStartPointNO < pCharPART->m_nDummyPointCNT
                            && m_phPartVIS[iPartIdx][pCharPART->m_pDummyPoints[iStartPointNO + i]
                                                         .m_nParent]) {
                            m_pWeaponJemEffect->Rotation(
                                pCharPART->m_pDummyPoints[iStartPointNO + i].m_Rotate);
                            m_pWeaponJemEffect->Transform(
                                pCharPART->m_pDummyPoints[iStartPointNO + i].m_Transform);
                            m_pWeaponJemEffect->LinkNODE(
                                m_phPartVIS[iPartIdx][pCharPART->m_pDummyPoints[iStartPointNO + i]
                                                          .m_nParent]);
                        } else {
                            g_pEffectLIST->Del_EFFECT(m_pWeaponJemEffect);
                        }
                    }
                }

                /*m_pWeaponJemEffect = g_pEffectLIST->Add_EffectWithIDX( iEffectIDX );
                if ( m_pWeaponJemEffect )
                {
                    CMODEL<CCharPART> *pCharPART = g_DATA.Get_CharPartMODEL( iPartIdx, iItemIDX,
                this->IsFemale() );

                    if( iWeaponAttachedEffectDummyNO < pCharPART->m_nDummyPointCNT )
                    {
                        m_pWeaponJemEffect->Transform( pCharPART->m_pDummyPoints[
                iWeaponAttachedEffectDummyNO ].m_Transform ); m_pWeaponJemEffect->Rotation(
                pCharPART->m_pDummyPoints[ iWeaponAttachedEffectDummyNO ].m_Rotate );
                        m_pWeaponJemEffect->LinkNODE( m_phPartVIS[ iPartIdx ][
                pCharPART->m_pDummyPoints[ iWeaponAttachedEffectDummyNO ].m_nParent ] ); }else
                    {
                        g_pEffectLIST->Del_EFFECT( m_pWeaponJemEffect );
                    }
                }*/
            }
        }
    }
}

//----------------------------------------------------------------------------------------------------
/// @brief 재밍, 재련관련 이펙트..
//----------------------------------------------------------------------------------------------------
void
CObjAVT::DeleteGemmingEffect() {
    if (m_pWeaponJemEffect) {
        m_pWeaponJemEffect->UnlinkNODE();

        g_pEffectLIST->Del_EFFECT(m_pWeaponJemEffect);
        m_pWeaponJemEffect = NULL;
    }
}

void
CObjAVT::Set_RareITEM_Glow(void) {
    return;
}

void
CObjAVT::CreateGradeEffect() {
    CMODEL<CCharPART>* pCharPART = NULL;

    for (int i = 0; i < MAX_BODY_PART; i++) {
        int iItemIDX = m_sPartItemIDX[i].m_nItemNo;
        if (iItemIDX == 0)
            continue;

        if (m_sPartItemIDX[i].m_cGrade != 0) {
            //----------------------------------------------------------------------------------------------------
            /// Glow effect
            //----------------------------------------------------------------------------------------------------
            unsigned int iColor = ITEMGRADE_GLOW_COLOR(m_sPartItemIDX[i].m_cGrade);
            if (iColor) {
                D3DXCOLOR color = CGameUtil::GetRGBFromString(iColor);

                /// Skinning 되는 오브젝트가 아니라면..
                if (m_pCharMODEL) {
                    if (m_pCharMODEL->m_RenderUnitPart[i].empty()) {
                        pCharPART = g_DATA.Get_CharPartMODEL(i, iItemIDX, this->IsFemale());
                        if (pCharPART) {
                            for (int j = 0; j < pCharPART->m_nPartCNT; j++) {
                                if (m_phPartVIS[i] && m_phPartVIS[i][j])
                                    ::setVisibleGlow(m_phPartVIS[i][j],
                                        ZZ_GLOW_TEXTURE,
                                        color.r,
                                        color.g,
                                        color.b);
                            }
                        }
                    } else {
                        /// 스키닝 되는 오브젝트일 경우..
                        std::list<int>::iterator begin = m_pCharMODEL->m_RenderUnitPart[i].begin();
                        for (; begin != m_pCharMODEL->m_RenderUnitPart[i].end(); ++begin) {
                            int iRenderUnitIndex = *begin;
                            ::setVisibleRenderUnitGlow(this->GetZMODEL(),
                                iRenderUnitIndex,
                                ZZ_GLOW_TEXTURE,
                                color.r,
                                color.g,
                                color.b);
                            //::setVisibleGlow( this->GetZMODEL(), ZZ_GLOW_SIMPLE, 1.0f, 1.0f, 1.0f
                            //);
                        }
                    }
                }
            }
        }
    }
}

//----------------------------------------------------------------------------------------------------
/// @brief 재밍, 재련관련 이펙트..
//----------------------------------------------------------------------------------------------------
void
CObjAVT::DeleteGreadEffect() {}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 총알 번호를 구한다. 장거리 무기의 경우.. 현재 세팅된 총알에 따라서 판단
//--------------------------------------------------------------------------------

/*override*/ int
CObjAVT::Get_BulletNO() {
    tagITEM sItem;
    sItem.m_cType = ITEM_TYPE_WEAPON;
    sItem.m_nItemNo = Get_R_WEAPON();

    int iBulletNo = 0;
    int iShotType = sItem.GetShotTYPE();

    /// 총알소모 안하는 마법 무기
    if (iShotType >= MAX_SHOT_TYPE) {
        switch (WEAPON_TYPE(sItem.m_nItemNo)) {
            case WEAPON_ITEM_NOT_USE_BULLET: {
                iBulletNo = WEAPON_BULLET_EFFECT(sItem.m_nItemNo);
                return iBulletNo;
            } break;
        }
    }

    if (iShotType < MAX_SHOT_TYPE && m_ShotData[iShotType].m_nItemNo)
        iBulletNo = NATURAL_BULLET_NO(m_ShotData[iShotType].m_nItemNo);

    return iBulletNo;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 현재 액션과 무기에 맞는 모션을 구한다.
//--------------------------------------------------------------------------------

tagMOTION*
CObjAVT::Get_MOTION(short nActionIdx) {
    int iActionIdx = m_ChangeActionMode.GetAdjustedActionIndex(nActionIdx);

    // 오른손 무기 종류에따라...
    short nWeaponTYPE = WEAPON_MOTION_TYPE(this->m_sRWeaponIDX.m_nItemNo);

    short nFileIDX = FILE_MOTION(nWeaponTYPE, iActionIdx);

    if (0 == nFileIDX) {
        // 모션이 없으면 맨손 모션으로 대체..
        nFileIDX = FILE_MOTION(0, nActionIdx);
    }

    tagMOTION* pMOTION = g_MotionFILE.IDX_GetMOTION(nFileIDX, m_bIsFemale);
    if (pMOTION) {
        pMOTION->m_nActionIdx = nActionIdx;
    }
    return pMOTION;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 앉기 서기보드 토글
//--------------------------------------------------------------------------------

bool
CObjAVT::ToggleSitMODE() {
    if (this->Get_COMMAND() == CMD_SIT) {
        this->SetCMD_STAND();
    } else {
        // 클라이언트는 무조건 앉힌다.
        m_dwSitTIME = 0;
        this->SetCMD_SIT();
    }
    ::setRepeatCount(m_hNodeMODEL, 1);

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  : float fAdjRate : 현재 보정된 이동속도의 디폴트 속도에 대한 비율..
/// @brief  : 뛰기 걷기 모드 토글
///				m_bRunMODE 변수의 상태에 따라 속도 계산시 default speed가 틀려진다.
///             이걸 이전에는 함수 내부에서 구현했으나 이제는 밖에서..
//--------------------------------------------------------------------------------

bool
CObjAVT::ToggleRunMODE() {
    if (Get_STATE() == CS_MOVE) {
        this->adjusted_move_speed = this->stats.move_speed;

        this->Set_CurMOTION(this->Get_MOTION(this->GetANI_Move()));
        this->Set_ModelSPEED(this->adjusted_move_speed);

        ::attachMotion(this->m_hNodeMODEL, this->Get_ZMOTION());
        ::setAnimatableSpeed(this->m_hNodeMODEL, (m_bRunMODE) ? this->m_fRunAniSPEED : 1.0f);

        return true;
    }

    return false;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 현재 펫모드
//--------------------------------------------------------------------------------

int
CObjAVT::GetPetMode() {
    if (m_pObjCART)
        return m_pObjCART->GetCartType();
    return -1;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 현재 펫모드
//--------------------------------------------------------------------------------

bool
CObjAVT::CanAttackPetMode() {
    int iPetMode = this->GetPetMode();
    if (iPetMode > 0) {
        /// Pet mode 일 경우에는..
        /*switch( iPetMode )
        {
            case PET_TYPE_CART01:
                return false;
            case PET_TYPE_CASTLE_GEAR01:
                return true;
        }*/
        //----------------------------------------------------------------------------------------------------
        /// @brief Pet 의 타입이 아니라 공격거리가 있냐 없냐로 공격가능여부 판정..
        //----------------------------------------------------------------------------------------------------

        // Battle carts / castle gears equip their weapon to RIDE_PART_ARMS
        // (slot 4 = m_sWeaponIDX). The legacy non-_GBC branch read slot 3
        // (m_sAbilIDX = ability enhancement), which is never a weapon, so
        // CanAttackPetMode always returned false and the attack command
        // fell through to a plain move.
        if (PAT_ITEM_ATK_RANGE(this->m_sWeaponIDX.m_nItemNo) <= 0)
            return false;
    }

    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjAVT::SetCMD_PET_MOVE(const D3DVECTOR& PosTO, BYTE btRunMODE) {
    if (m_pObjCART) {
        // Since CObjCART handles movement when in a cart, we need to ensure it
        // uses the correct movement speed.
        m_pObjCART->stats.move_speed = this->stats.move_speed;
        m_pObjCART->SetCMD_MOVE(PosTO, btRunMODE);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjAVT::SetCMD_PET_MOVE(WORD wSrvDIST, const D3DVECTOR& PosTO, int iServerTarget) {
    if (m_pObjCART) {
        // Since CObjCART handles movement when in a cart, we need to ensure it
        // uses the correct movement speed.
        m_pObjCART->stats.move_speed = this->stats.move_speed;
        m_pObjCART->SetCMD_MOVE(wSrvDIST, PosTO, iServerTarget);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjAVT::SetCMD_PET_STOP(void) {
    if (m_pObjCART) {
        m_pObjCART->SetCMD_STOP();
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjAVT::SetCMD_PET_ATTACK(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosTO) {
    if (m_pObjCART) {
        m_pObjCART->stats.move_speed = this->stats.move_speed;
        m_pObjCART->adjusted_move_speed = this->stats.move_speed;
        m_pObjCART->m_bRunMODE = true;
        m_pObjCART->m_btMoveMODE = MOVE_MODE_DRIVE;
        m_pObjCART->SetCMD_ATTACK(iServerTarget, wSrvDIST, PosTO);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  :
//--------------------------------------------------------------------------------

void
CObjAVT::RideCartToggle(bool bRide) {
    if (bRide == false) {
        if (GetPetMode() >= 0) {
            /// 내리기
            DeleteCart(true);
        } else {
            /// 타기
            CreateCartFromMyData(true);
        }

    } else {
        /// 현재 카트를 탄상태가 아닐경우에만 타기
        if (GetPetMode() < 0)
            CreateCartFromMyData(true);
    }

    //버프 지움.
    this->m_EndurancePack.ClearStateByDriveCart();
}

//-------------------------------------------------------------------------------------------------
#define CHECK_TIME 1500

int
CObjAVT::Proc() {
    m_dwElapsedTime += m_dwFrameElapsedTime;

    if (GetPetMode() && m_pObjCART && SetCartVA()) {
        m_pObjCART->m_ObjVibration.StartVibration();
        SetCartVA() = FALSE;
    }

    if (GetPetMode() && m_pObjCART)
        m_pObjCART->m_ObjVibration.Proc();

    { m_ChangeActionMode.Proc(); }

    return CObjCHAR::Proc();
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 총알 데이터 설정
//--------------------------------------------------------------------------------

void
CObjAVT::SetShotData(int i, int iItemNo) {
    if (i < 0 || i >= MAX_SHOT_TYPE)
        return;

    m_ShotData[i].m_nItemNo = iItemNo;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 지속형의 변경수치 적용을 위해서 현재 적용되어있는 능력수치( 패시브 스킬 포함 )
//--------------------------------------------------------------------------------

int
CObjAVT::Get_DefaultAbilityValue(int iType) {
    switch (iType) {
        case AT_SPEED: {
            return Rose::GameStaticConfig::DEFAULT_WALK_SPEED;
        } break;

        case AT_ATK_SPD: {
            return this->GetOri_ATKSPEED();
        } break;

        case AT_MAX_HP: {
            return this->m_iMaxHP;
        } break;

        case AT_MAX_MP: {
            return this->m_iMaxMP;
        } break;

        default:
            return 1;
    }

    return 1;
}

/*override*/ int
CObjAVT::GetANI_Stop() {
    if (m_pObjCART)
        return GetANI_Ride();
    return AVT_ANI_STOP1;
}
/*override*/ int
CObjAVT::GetANI_Move() {
    return m_bRunMODE ? AVT_ANI_RUN : AVT_ANI_WALK;
}
/*override*/ int
CObjAVT::GetANI_Attack() {
    return (AVT_ANI_ATTACK + RANDOM(3));
}
/*override*/ int
CObjAVT::GetANI_Die() {
    if (m_bStopDead)
        return AVT_ANI_STOP1;
    return AVT_ANI_DIE;
}
/*override*/ int
CObjAVT::GetANI_Hit() {
    return AVT_ANI_HIT;
}
/*override*/ int
CObjAVT::GetANI_Casting() {
    return SKILL_ANI_CASTING(m_nActiveSkillIDX);
}
/*override*/ int
CObjAVT::GetANI_CastingRepeat() {
    return SKILL_ANI_CASTING_REPEAT(m_nActiveSkillIDX);
} /// 루프동작은 캐스팅동작으로 사용..
/*override*/ int
CObjAVT::GetANI_Skill() {
    return SKILL_ANI_ACTION_TYPE(m_nActiveSkillIDX);
}
/*override*/ int
CObjAVT::GetANI_Sitting() {
    return AVT_ANI_SITTING;
}
/*override*/ int
CObjAVT::GetANI_Standing() {
    return AVT_ANI_STANDUP;
}
/*override*/ int
CObjAVT::GetANI_Sit() {
    return AVT_ANI_SIT;
}
/*override*/ int
CObjAVT::GetANI_Ride() {
    return (m_pObjCART) ? m_pObjCART->GetRideAniPos() : 0;
}
/*override*/ int
CObjAVT::GetANI_PickITEM() {
    return AVT_ANI_PICKITEM;
}

//----------------------------------------------------------------------------------------------------
/// @param
/// @brief
//----------------------------------------------------------------------------------------------------
WORD
CObjAVT::GetPetState() {
    if (m_pObjCART)
        return m_pObjCART->Get_STATE();

    return 0;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 현재 내부에 설정된 데이터로 카트 생성
//--------------------------------------------------------------------------------

bool
CObjAVT::CreateCartFromMyData(bool bShowEffect) {
    if (m_sEngineIDX.m_nItemNo && PAT_ITEM_TYPE(m_sEngineIDX.m_nItemNo) == TUNING_PART_BODY_MOUNT) {
        this->SetPetType(PAT_ITEM_PART_TYPE(m_sEngineIDX.m_nItemNo));
    } else if (m_sBodyIDX.m_nItemNo) {
        this->SetPetType(PAT_ITEM_PART_TYPE(m_sBodyIDX.m_nItemNo));
    } else {
        return false;
    }
    
    bool bResult = CreateCart(m_iPetType,
        m_sEngineIDX.m_nItemNo,
        m_sBodyIDX.m_nItemNo,
        m_sLegIDX.m_nItemNo,
        m_sAbilIDX.m_nItemNo,
        m_sWeaponIDX.m_nItemNo);

    int iVisibilityPart[3] = {BODY_PART_KNAPSACK, BODY_PART_WEAPON_R, BODY_PART_WEAPON_L};
    for (int i = 0; i < 3; i++) {
        CMODEL<CCharPART>* pCharPART = m_pCharMODEL->GetCharPART(iVisibilityPart[i]);
        if (pCharPART) {
            short nI;

            for (nI = 0; nI < pCharPART->m_nPartCNT; nI++) {
                if (m_phPartVIS[iVisibilityPart[i]][nI]) {
                    ::setVisibilityRecursive(m_phPartVIS[iVisibilityPart[i]][nI], 0.0f);
                }
            }
        }
    }

    if (bShowEffect) {
        int iEffectNO = PAT_RIDE_EFFECT(m_sBodyIDX.m_nItemNo);
        int iSoundNO = PAT_RIDE_SOUND(m_sBodyIDX.m_nItemNo);

        this->ShowEffectOnCharByIndex(iEffectNO, iSoundNO);
    }

    return bResult;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 카드 생성. 인자로 각 파트 정보를 받는다.
//--------------------------------------------------------------------------------
bool
CObjAVT::CreateCart(unsigned int iPetType,
    int iEnginePart,
    int iBodyPart,
    int iLegPart,
    int iAbilIPart,
    int iWeaponPart) {
    if (iEnginePart == 0) {
        return false;
    }

    switch (iPetType) {
        case PET_TYPE_CART01:
        case PET_TYPE_CASTLE_GEAR01:
            if (iBodyPart == 0 || iLegPart == 0) {
                return false;
            }
            break;
    }
    
    m_ObjVibration.EndVibration();

    m_iPetType = iPetType;

    if (m_pObjCART != NULL) {
        delete m_pObjCART;
        m_pObjCART = NULL;
    }

    m_pObjCART = g_pObjMGR->Add_CartCHAR(iPetType, this, 0);
    if (m_pObjCART == NULL) {
        assert(0 && "Create cart failed");
        return false;
    }
    
    SetPetParts(RIDE_PART_BODY, iEnginePart, false);
    SetPetParts(RIDE_PART_ENGINE, iBodyPart, false);
    SetPetParts(RIDE_PART_LEG, iLegPart, false);
    SetPetParts(RIDE_PART_ABIL, iAbilIPart, false);
    SetPetParts(RIDE_PART_ARMS, iWeaponPart, false);

    if (m_pObjCART->Create(this, m_iPetType, this->Get_CurPOS()) == false) {
        g_pObjMGR->Del_Object(m_pObjCART);
        return false;
    }
    
    D3DXVECTOR3 pos(0.0f, 0.0f, 0.0f);
    ResetCUR_POS(pos);
    ::savePrevPosition(m_hNodeMODEL);

    m_pObjCART->stats.move_speed = this->stats.move_speed;
    m_pObjCART->adjusted_move_speed = this->stats.move_speed;
    m_pObjCART->m_bRunMODE = true;
    m_pObjCART->m_btMoveMODE = MOVE_MODE_DRIVE;

    this->Set_ModelDIR(0.0f);

    SetCMD_STOP();

    this->m_btMoveMODE = MOVE_MODE_DRIVE;
    
    return true;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 카트 제거
//--------------------------------------------------------------------------------

void
CObjAVT::DeleteCart(bool bShowEffect) {
    if (m_pObjCART) {
        float fDir = ::getModelDirection(m_pObjCART->GetZMODEL());
        this->Set_ModelDIR(fDir);

//박지호
#if defined(_GBC)
        //운전자 (2인승 중이라면)
        if (GetRideUserIndex()) {
            // 20050901 홍근 2인승 카트 보조석 탑승자가 내렸을 경우 State를 Normal로 바꿔준다.
            CObjAVT* oSrc =
                g_pObjMGR->Get_ClientCharAVT(g_pObjMGR->Get_ServerObjectIndex(GetRideUserIndex()),
                    true);
            if (oSrc) {
                if (!strcmp(oSrc->Get_NAME(), g_pAVATAR->Get_NAME())) {
                    g_pAVATAR->Set_Block_CartRide(false);
                }
            }

            m_pObjCART->UnLinkChild();

            //실제 오브젝트 매니져 리스트에서 카트 객체를 삭제함.
            if (m_pObjCART) {
                g_pObjMGR->Del_Object(m_pObjCART);
                m_pObjCART = NULL;
            }

            SetCMD_STOP();

            goto CHAR_VISIBLE;
        }
        // 2인승 탑승자
        else if (IsRideUser()) {
            if (m_pObjCART) {
                ReleaseRideUser(m_pObjCART->GetParent()->GetRideUserIndex());

                // 20050901 홍근 2인승 카트 보조석 탑승자가 내렸을 경우 State를 Normal로 바꿔준다.
                if (!strcmp(this->Get_NAME(), g_pAVATAR->Get_NAME())) {
                    g_pAVATAR->Set_Block_CartRide(false);
                }

                return;
            }
        }
        //혼자 타고 있다면...
        else {
            m_pObjCART->UnLinkChild();
        }
#else
        m_pObjCART->UnLinkChild();
#endif

        if (m_pObjCART) {
            g_pObjMGR->Del_Object(m_pObjCART);
            m_pObjCART = NULL;
        }

        SetCMD_STOP();

        this->m_btMoveMODE = this->m_bRunMODE;

        //----------------------------------------------------------------------------------------------------
        /// 카트를 탈때는 무기, 날개는 안보이게
        //----------------------------------------------------------------------------------------------------
        /*if( m_phPartVIS[ BODY_PART_KNAPSACK ] )
            ::setVisibility( *m_phPartVIS[ BODY_PART_KNAPSACK ], 1.0f );
        if( m_phPartVIS[ BODY_PART_WEAPON_R ] )
            ::setVisibility( *m_phPartVIS[ BODY_PART_WEAPON_R ], 1.0f );
        if( m_phPartVIS[ BODY_PART_WEAPON_L ] )
            ::setVisibility( *m_phPartVIS[ BODY_PART_WEAPON_L ], 1.0f );*/
    CHAR_VISIBLE:
        int iVisibilityPart[3] = {BODY_PART_KNAPSACK, BODY_PART_WEAPON_R, BODY_PART_WEAPON_L};
        for (int i = 0; i < 3; i++) {
            CMODEL<CCharPART>* pCharPART = m_pCharMODEL->GetCharPART(iVisibilityPart[i]);
            if (pCharPART) {
                short nI;

                for (nI = 0; nI < pCharPART->m_nPartCNT; nI++) {
                    if (m_phPartVIS[iVisibilityPart[i]][nI]) {
                        ::setVisibilityRecursive(m_phPartVIS[iVisibilityPart[i]][nI], 1.0f);
                    }
                }
            }
        }

        //----------------------------------------------------------------------------------------------------
        /// 내릴때의 효과출력..
        //----------------------------------------------------------------------------------------------------
        if (bShowEffect) {
            int iEffectNO = PAT_GETOFF_EFFECT(m_sBodyIDX.m_nItemNo);
            int iSoundNO = PAT_GETOFF_SOUND(m_sBodyIDX.m_nItemNo);

            this->ShowEffectOnCharByIndex(iEffectNO, iSoundNO);
        }
    }
}

///--------------------------------------------------------------------------------
/// class : CObjCHAR
/// 박지호: Process_JOIN_RIDEUSER()
///       : 운전자가 존 워프시 2인승 탑승자를 해제한다.
///
//--------------------------------------------------------------------------------
void
CObjAVT::Process_JOIN_RIDEUSER(void) {

    if (this->GetPetMode() < 0)
        return;

    DeleteCart(true);
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 카트 파트정보세팅
//--------------------------------------------------------------------------------

void
CObjAVT::SetPetParts(unsigned int iPetPartIDX, unsigned int iItemIDX, bool bJustInfo) {
    if (iPetPartIDX >= MAX_RIDING_PART)
        return;

    m_sPetPartItemIDX[iPetPartIDX].m_nItemNo = iItemIDX;

    if (bJustInfo == false) {
        if (m_pObjCART == NULL)
            return;

        m_pObjCART->SetPetParts(iPetPartIDX, iItemIDX);
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  :
/// @brief  : 카트 파트 변경등 발생시 카트 업데이트
//--------------------------------------------------------------------------------

void
CObjAVT::UpdatePet() {
    if (m_pObjCART) {
        DeleteCart();
        CreateCartFromMyData();
    }
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @param  : 새로운 소지 아이템 무게비율
//--------------------------------------------------------------------------------

void
CObjAVT::SetWeightRate(BYTE btWeightRate) {
    m_btWeightRate = btWeightRate;
}

//--------------------------------------------------------------------------------
/// class : CObjAVT
/// @return : 현재 소지 아이템 비율
//--------------------------------------------------------------------------------

BYTE
CObjAVT::GetWeightRate() {
    return m_btWeightRate;
}

//-------------------------------------------------------------------------------------------
/// @brief 모든 개인상점을 열고 닫는 시작점..
/// 개인상점 전용 모델을 보여주기위해 일련의 작업들을 한다.
//-------------------------------------------------------------------------------------------
void
CObjAVT::SetPersonalStoreTitle(char* strTitle, int iPersonalStoreType) {
    if (strTitle == NULL) {
        if (m_phPartVIS[0] == NULL)
            m_pCharMODEL->ClearRenderUnitParts();

        // loadVisible된것들 삭제.
        for (short nP = 0; nP < MAX_BODY_PART; nP++) {
            if (m_phPartVIS[nP] == NULL)
                CreateSpecificPART((char*)m_Name.c_str(), nP);
        }

        this->CreateGemmingEffect();
        this->CreateGradeEffect();

        m_bPersonalStoreMode = false;

        if (m_pObjPersonalStore) {
            m_pObjPersonalStore->UnlinkVisibleWorld();
            /// m_pObjPersonalStore->RemoveFromScene();
            delete m_pObjPersonalStore;
            m_pObjPersonalStore = NULL;
        }
        return;
    }

    m_pObjPersonalStore = new CObjTREE();

    /// D3DXVECTOR3 vPos = this->Get_CurPOS();
    D3DXVECTOR3 vPos(0.0f, 0.0f, 0.0f);
    const int iPersonalStoreNO = 260;
    if (m_pObjPersonalStore->Create(
            g_DATA.m_ModelFieldITEM.GetMODEL(iPersonalStoreNO + iPersonalStoreType),
            vPos)) {
        //-------------------------------------------------------------------------------------------
        /// 모든 캐릭터 파트들 삭제
        //-------------------------------------------------------------------------------------------
        ::clearRenderUnit(this->m_hNodeMODEL);
        for (short nP = 0; nP < MAX_BODY_PART; nP++) {
            DeleteSpecificPART(nP, m_phPartVIS[nP]);
            // m_pCharMODEL->DeletePART( nP, m_phPartVIS[ nP ] );
            m_phPartVIS[nP] = NULL;
        }

        m_pObjPersonalStore->LinkToModel(this->GetZMODEL());
    } else {
        delete m_pObjPersonalStore;
        m_pObjPersonalStore = NULL;
    }

    m_bPersonalStoreMode = true;
    m_strPersonalStoreTitle = std::string(strTitle);
}

const char*
CObjAVT::GetPersonalStoreTitle() {
    return m_strPersonalStoreTitle.c_str();
}

bool
CObjAVT::IsPersonalStoreMode() {
    return m_bPersonalStoreMode;
}

/// 장비 교체시 장비에 걸려있던 속성 해제..
void
CObjAVT::ClearRWeaponSkillEffect() {
    this->m_EndurancePack.ClearRWeaponSkillEffect();
}

void
CObjAVT::ClearLWeaponSkillEffect(bool bAll) {
    this->m_EndurancePack.ClearLWeaponSkillEffect(bAll);
}

//----------------------------------------------------------------------------------------------------
/// @brief 팻모드 상태일때는 팻의 좌표를 리턴하고, 일반적일때는 내 좌표를 리턴함
//----------------------------------------------------------------------------------------------------
const D3DVECTOR&
CObjAVT::GetWorldPos() {
    if (GetPetMode() > 0) {
        if (m_pObjCART) {
            return m_pObjCART->Get_CurPOS();
        }
    }

    return Get_CurPOS();
}

//----------------------------------------------------------------------------------------------------
/// @brief 모델에 등록된 renderUnit외의것들에 대한 충돌판정.. (아바타일경우만)
//----------------------------------------------------------------------------------------------------
bool
CObjAVT::IsIntersectAccessory(float& fCurDistance) {
    /// 개인상점 대표모델
    if (this->m_pObjPersonalStore) {
        return m_pObjPersonalStore->IsIntersectForCamera(fCurDistance);
    }
    return false;
}
//----------------------------------------------------------------------------------------------------
/// @brief 파티멤버의 자동 HP회복을 위한 Stamina 관련 Method
///		   CObjUSER의 경우 CUserDATA::GetCur_STAMINA를 호출한다. 주의할것
//----------------------------------------------------------------------------------------------------
short
CObjAVT::GetStamina() {
    return m_nStamina;
}
void
CObjAVT::SetStamina(short nStamina) {
    m_nStamina = nStamina;
}

//----------------------------------------------------------------------------------------------------
/// @brief m_dwSubFLAG 플래그에 따란 특수한 상태로의 전환
//----------------------------------------------------------------------------------------------------

void
CObjAVT::ChangeSpecialState(DWORD dwSubFLAG) {
    m_dwSubFLAG = dwSubFLAG;

    if (m_dwSubFLAG & FLAG_SUB_HIDE) {
        ::setVisibilityRecursive(this->GetZMODEL(), 0.0f);
    }
    //곽홍근::투명
    else if (!(m_dwSubFLAG & FLAG_SUB_HIDE)) {
        ::setVisibilityRecursive(this->GetZMODEL(), 1.0f);
    }

    if (m_dwSubFLAG & static_cast<uint32_t>(StatusEffectFlag::Goddess)) {
        m_EndurancePack.add_goddess_entity();
    } else {
        m_EndurancePack.remove_goddess_entity();
    }

    if (this->IsA(OBJ_USER)) {
        static_cast<CObjUSER*>(this)->UpdateAbility();
    }
}

//----------------------------------------------------------------------------------------------------
/// @brief 클릭할수 있는 객체인가?
//----------------------------------------------------------------------------------------------------
bool
CObjAVT::CanClickable() {
    if (m_dwSubFLAG & FLAG_SUB_HIDE)
        return false;

    if (::getVisibility(this->GetZMODEL()) < 0.1)
        return false;

    return true;
}

//----------------------------------------------------------------------------------------------------
/// @brief virtual From CObjAI   : 추가  2005/7/13 - nAvy
//----------------------------------------------------------------------------------------------------
int
CObjAVT::GetOri_MaxHP() {
    return m_iMaxHP;
}

///////////////////////////////////////////////////////////////////////////////////////////
// 2005. 6. 20	박 지호
//
// 여신소환 연출 클래스
///////////////////////////////////////////////////////////////////////////////////////////

CGoddessMgr goddessMgr;
//생성자
CGoddessMgr::CGoddessMgr() {

    Init();
}

//소멸자
CGoddessMgr::~CGoddessMgr() {

    //	Release();
}

//초기화
BOOL
CGoddessMgr::Init(void) {

    m_IsUse = FALSE;
    m_IsAvata = FALSE;

    m_dwAvata = 0;
    m_Count = 0;

    return TRUE;
}

//메모리 해제
void
CGoddessMgr::Release(void) {

    //리스트 해제
    //-----------------------------------------------------------------------------------
    GODDESSSTR* pGds = NULL;
    for (GODLIST itr = m_list.begin(); itr != m_list.end(); itr++) {
        pGds = &(itr->second);
        if (pGds == NULL)
            continue;

        Release_List(pGds);
    }

    m_list.clear();
    m_Count = 0;
    //------------------------------------------------------------------------------------

    Init();
}

//하나의 리스트만 삭제한다.
void
CGoddessMgr::Release_List(GODDESSSTR* pGDS) {

    delete pGDS->pGODModel;
    delete pGDS->pSprModel;

    for (register int i = 0; i < 2; i++) {
        delete pGDS->pEffect[i];
        pGDS->pEffect[i] = NULL;
        pGDS->hParticle[i] = NULL;
    }

    pGDS->pGODModel = NULL;
    pGDS->pSprModel = NULL;

    pGDS->hGoddess = NULL;
    pGDS->hSprite = NULL;
}

//허용국가 체크
BOOL
CGoddessMgr::Permission_Country(void) {
    return TRUE;
}

//여신,요정 객체를 로드한다.
BOOL
CGoddessMgr::Register_God_And_Sprite(void) {

    if (m_IsUse)
        return TRUE;

    return (m_IsUse = TRUE);
}

//랜더링 오브젝트 객체를 등록한다.
BOOL
CGoddessMgr::Register_RenderObj(GODDESSSTR& gds) {

    //아바타 객체를 가져온다.
    CObjAVT* pCHAR = g_pObjMGR->Get_ClientCharAVT(gds.idxMaster, TRUE);
    if (pCHAR == NULL)
        return FALSE;

    //아바타 상태 설정
    pCHAR->SetAroaState() = gds.bEnable;

    //
    pCHAR->Calc_AruaAddAbility();

    //자신이라면 아바타 정보를 저장한다.
    m_IsAvata = (lstrcmp(pCHAR->Get_NAME(), g_pAVATAR->Get_NAME()) ? FALSE : TRUE);

    char* ParticlName[] = {"3Ddata\\Effect\\_arua_ghost01.eft",
        "3Ddata\\Effect\\end_effect_02.eft"};

    for (register int i = 0; i < 2; i++) {
        if (gds.pEffect[i] != NULL) {
            delete gds.pEffect[i];
            gds.pEffect[i] = NULL;
        }

        DWORD hKey = CStr::GetHASH(ParticlName[i]);

        gds.pEffect[i] = g_pEffectLIST->Add_EFFECT(hKey);
        if (gds.pEffect[i] == NULL) {
            _ASSERT(gds.pEffect[i]);
            return FALSE;
        }

        gds.pEffect[i]->LinkNODE(pCHAR->GetZMODEL());
        gds.hParticle[i] = gds.pEffect[i]->GetZNODE();
    }

    //여신 로드
    if (gds.pGODModel == NULL) {
        gds.pGODModel = new CObjMOB;
        if (gds.pGODModel == NULL) {
            _ASSERT(gds.pGODModel);
            return FALSE;
        }

        D3DXVECTOR3 cpos = pCHAR->Get_CurPOS();
        if (!gds.pGODModel->Create(939, cpos, 0, TRUE)) {
            LogString(LOG_DEBUG_, "Create Goddess Model Data\n");
            delete gds.pGODModel;
            gds.pGODModel = NULL;
        }

        gds.hGoddess = gds.pGODModel->GetZMODEL();
        ::setRepeatCount(gds.hGoddess, 1);
        ::setAnimatableFrame(gds.hGoddess, 0);
        ::controlAnimatable(gds.hGoddess, 0);
    }

    //요정 로드
    if (gds.pSprModel == NULL) {
        gds.pSprModel = new CObjMOB;
        if (gds.pSprModel == NULL) {
            _ASSERT(gds.pSprModel);
            return FALSE;
        }

        D3DXVECTOR3 cpos = pCHAR->Get_CurPOS();

        if (!gds.pSprModel->Create(940, cpos, 0, FALSE)) {
            LogString(LOG_DEBUG_, "Create Sprite Model Data\n");
            delete gds.pSprModel;
            gds.pSprModel = NULL;
        }

        gds.hSprite = gds.pSprModel->GetZMODEL();
    }

    ::controlAnimatable(gds.hGoddess, 0);
    ::setVisibilityRecursive(gds.hGoddess, 0.0f);
    ::setVisibilityRecursive(gds.hSprite, 0.0f);

    return TRUE;
}

void
CGoddessMgr::Set_GDSData(GODDESSSTR& gds, BOOL bonOff, BOOL bPrograss) {

    if (bPrograss) {
        if (bonOff)
            gds.god_State = GOD_SPRITE_EFFECT;
        else
            gds.god_State = GOD_NONE;
    } else {
        if (bonOff)
            gds.god_State = GOD_APPEAR_PARTCLE;
        else
            gds.god_State = GOD_END_EFFECT;
    }
}

//여신 소환 on/off 를 처리한다.
BOOL
CGoddessMgr::SetProcess(DWORD bonOff, WORD idx, BOOL bPrograss) {

    //국가 코드  체크
    if (!Permission_Country())
        return TRUE;

    GODDESSSTR Gds, *pGds = NULL;

    BOOL bOnOff = bonOff ? 1 : 0;

    // Old list
    //-------------------------------------------------------------------
    GODLIST itr = m_list.find(idx);

    if (itr != m_list.end()) {
        itr->second.bEnable = bOnOff;
        itr->second.sTick = GetTickCount();

        Set_GDSData(itr->second, bOnOff, bPrograss);

        if (!Register_RenderObj(itr->second))
            return FALSE;

        pGds = &(itr->second);

        goto SET_EFF;
    }
    //--------------------------------------------------------------------

    // New list
    //--------------------------------------------------------------------
    //처음에 OFF 라면 리스트를 생성할 필요가 없음.
    if (bOnOff == FALSE)
        return TRUE;

    Gds.Init();

    Gds.bEnable = bOnOff;
    Gds.sTick = GetTickCount();
    Gds.idxMaster = idx;

    Set_GDSData(Gds, bOnOff, bPrograss);

    if (!Register_RenderObj(Gds))
        return FALSE;

    m_list[idx] = Gds;
    m_Count = m_list.size();

    pGds = &Gds;
//--------------------------------------------------------------------

//이펙트 랜더링 세팅
SET_EFF:

    if (m_IsAvata)
        m_dwAvata = bonOff;

    //요정 모드라면 보이게 만든다.
    if (pGds->god_State == GOD_SPRITE_EFFECT) {
        pGds->fviewSpr = 1.0f;
        ::setVisibilityRecursive(pGds->hSprite, 1.0f);
    }

    //파티클 애니메이션만 설정 설정
    if (pGds->god_State == GOD_APPEAR_PARTCLE) {
        pGds->pEffect[0]->StartEffect();
        pGds->fviewGODD = 0.0f;
    } else
        pGds->pEffect[0]->StopEffect();

    if (pGds->god_State == GOD_END_EFFECT) {
        pGds->pEffect[1]->StartEffect();
        pGds->fviewSpr = 1.0f;
    } else
        pGds->pEffect[1]->StopEffect();

    return TRUE;
}

void
CGoddessMgr::Update(void) {

    //국가 코드  체크
    if (!Permission_Country())
        return;

#define TIME_GOD_ACCEPT 9100
#define TIME_APPEAR_GODDESS 3000

    if (m_Count == 0)
        return;

    CObjAVT* pCHAR = NULL;
    DWORD curTick = 0, tempTick = 0;
    D3DXVECTOR3 tPos = D3DXVECTOR3(0, 0, 0);

    BOOL IsBeginList = FALSE;
    GODLIST preNode;

    float fRot[4] = {0};
    int t1 = 0, t2 = 0;

    for (GODLIST itr = m_list.begin(); itr != m_list.end(); ++itr) {

        GODDESSSTR* gds = &(itr->second);
        if (gds == NULL)
            continue;

        //	if(gds->god_State == GOD_NONE)
        //		continue;

        //아바타 객체를 가져온다.
        pCHAR = g_pObjMGR->Get_ClientCharAVT(gds->idxMaster, TRUE);
        if ((pCHAR == NULL) || (gds->god_State == GOD_NONE)) {
            Release_List(&(itr->second));
            if (itr != m_list.begin()) {
                preNode = --itr;
                ++itr;
                IsBeginList = FALSE;
            } else
                IsBeginList = TRUE;

            m_list.erase(itr);

            if (!(m_Count = m_list.size()))
                break;

            //리스트의 구간이 아니라면 Begin 리스트 이다
            if (IsBeginList)
                itr = m_list.begin();
            else
                itr = preNode;

            continue;
        }

        //아바타의 좌표
        D3DXVECTOR3 cPos = tPos = pCHAR->Get_CurPOS();

        //아바타 회전
        ::getRotationQuad(pCHAR->GetZMODEL(), fRot);

        // step1 :  파티클 이펙트 출력
        if (gds->god_State == GOD_APPEAR_PARTCLE) {
            curTick = GetTickCount();
            tempTick = (curTick - gds->sTick);

            //여신 캐릭터 출력 유무
            if (tempTick >= TIME_APPEAR_GODDESS) {
                if (gds->fviewGODD == 0) {
                    ::setRepeatCount(gds->hGoddess, 1);
                    ::setAnimatableFrame(gds->hGoddess, 0);
                    ::controlAnimatable(gds->hGoddess, 1);
                }

                //여신 캐릭터를 나타나게 한다.
                if (ProcessVisible(gds->fviewGODD, 0.0008f) == 1)
                    gds->god_State = GOD_APPEAR_GODDESS;

                ::setRotationQuat(gds->hGoddess, fRot);
                ::setPosition(gds->hGoddess, tPos.x, tPos.y, tPos.z);
                ::setVisibilityRecursive(gds->hGoddess, gds->fviewGODD);
            }
        }

        // step2 : 파티클 & 여신 이펙트 출력
        if (gds->god_State == GOD_APPEAR_GODDESS) {
            curTick = GetTickCount();
            tempTick = (curTick - gds->sTick);

            //일정한 시전이펙트가 끝나면 요정 트래킹모드로 전환한다.
            if (tempTick >= TIME_GOD_ACCEPT) {
                //여신 캐릭터를 나타나게 한다.
                t1 = ProcessVisible(gds->fviewGODD, -0.0009f);
                t2 = ProcessVisible(gds->fviewSpr, 0.001f);

                if ((t1 == 0) && (t2 == 1)) {
                    gds->god_State = GOD_SPRITE_EFFECT;
                    ::controlAnimatable(gds->hGoddess, 0);
                }

                //요정
                ::setRotationQuat(gds->hSprite, fRot);
                ::setPosition(gds->hSprite, tPos.x, tPos.y, tPos.z);
                ::setVisibilityRecursive(gds->hSprite, gds->fviewSpr);
            }

            //여신
            ::setRotationQuat(gds->hGoddess, fRot);
            ::setPosition(gds->hGoddess, tPos.x, tPos.y, tPos.z);
            ::setVisibilityRecursive(gds->hGoddess, gds->fviewGODD);
        }

        // step3 : 요정 트래킹 모드
        if (gds->god_State == GOD_SPRITE_EFFECT) {
            ::setRotationQuat(gds->hSprite, fRot);
            ::setPosition(gds->hSprite, tPos.x, tPos.y, tPos.z);
        }

        // step4 ; 요정을 사라지게 한다.
        if (gds->god_State == GOD_END_EFFECT) {

            if (ProcessVisible(gds->fviewSpr, -0.001f) == 0)
                gds->god_State = GOD_NONE;

            ::setRotationQuat(gds->hSprite, fRot);
            ::setPosition(gds->hSprite, tPos.x, tPos.y, tPos.z);
            ::setVisibilityRecursive(gds->hSprite, gds->fviewSpr);
        }
    }
}

// Visible 처리를 한다.
int
CGoddessMgr::ProcessVisible(float& fv, float fseq) {

    float fdelta = g_GameDATA.GetElapsedFrameTime();

    fv += (fseq * fdelta);

    if (fv > 1.0f) {
        fv = 1.0f;
        return 1;
    }

    if (fv < 0.0f) {
        fv = 0.0f;
        return 0;
    }

    return -1;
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
