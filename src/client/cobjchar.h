#pragma once

#include "IO_Model.h"
#include "CModelCHAR.h"
#include "Common\CObjAI.h"
#include "rose/io/stb.h"
#include "rose/combat/combat_presentation.h"
#include "common\IO_AI.h"
#include "NET_Prototype.h"
#include "Interface/CEnduranceProperty.h"
#include "GameProc/CDayNNightProc.h"
#include "GameProc/Objvibration.h"
#include "util/cd3dutil.h"

#include "ObjectCommand/ObjCommand.h"

#include <VECTOR>
#include <numeric>

#ifdef __VIRTUAL_SERVER
    #include "Common\\CRegenAREA.h"
#endif

#ifndef __SERVER
    #include "GameProc\changeactionmode.h"
#endif

#include "rose/common/pvp_state_types.h"

using namespace Rose::Common;

#define QUEST_EVENT_ON_DEAD 0

const int INVALID_DUMMY_POINT_NUM = 999;

/// Resolve a requested dummy index against the model's real dummy count.
///
/// Returns the index to link to, or -1 when the model has no dummies at all.
/// The engine appends one extra root-bone dummy (`_p1`) to every skeleton, so
/// `getNumDummies()` is the authored count + 1 and a valid index is `< count`,
/// never `<= count`. An out-of-range request falls back to that LAST dummy --
/// the same attach point `CObjCHAR::Link2LastDummy()` uses for bullet impacts --
/// and logs once per (char_no, index). LIST_SKILL authors hit effects against
/// dummy 3 (Blood Attack, Twin/Triple Shot); four monster skeletons ship only
/// two dummies (Ikaness Soldier/Sweeper, Executor Kera, Leprechaun), and the
/// old `count >= index` test let index 3 through to an engine assert followed by
/// an out-of-bounds read (crash of 2026-09-17).
int ResolveDummyIDX(HNODE hModel, int nDummyIDX, int nCharNO = -1);

///
/// Damage class
///
struct tagDAMAGE {
    short m_nTargetObjIDX;
    int m_wDamage;
};

class CChangeVisibility;
class CObjCHAR_Collision;
class CObjFIXED;
class CClanMarkUserDefined;
//박지호
class CObjCART;
class CObjAVT;
///
///	CObjCHAR class inherited from COjbAI
/// This is base class of AVATA, MOB class.
///

class CObjCHAR: public CObjAI {
public:
    PvpState pvp_state = PvpState::NoPvp;

    bool is_pvp_enabled();

protected:
    int m_iHP;
    int m_iMP;
    int m_iMaxHP;
    int m_iMaxMP;

    CChangeVisibility* m_pChangeVisibility;
    bool m_bStopDead; /// Stop 상태로 사망..( 즉 죽는 모션으로의 전환이 없다. )

public:
    float m_fHeightOfGround; // 기본 지형에서 캐릭터 중심점 높이( 상대 높이 )
    bool m_bDead; /// 서버로부터 Dead damage 를 받았는가?
    /// 설정상의 고도( 비행유닛의 고도 )
    float m_fAltitude;

    /// The floor a monster or an NPC walks on (pathfinding Phase 6): seeded by the server (its
    /// spawn packet, the start of each move, a stop) and followed frame by frame with the step
    /// rule the server uses, so one under a bridge stays under it. -32768 when the server sent
    /// none: drawn on GetHeightTop as before. Avatars never have one.
    float m_fNavRefZ = -32768.f;
    DWORD m_dwNavRefTIME = 0; ///< when the follow last moved m_fNavRefZ (timeGetTime)
    bool HasNavRefZ() const { return m_fNavRefZ > -32767.f; }
    /// The server's floor for this character (-32768: none). It replaces the followed one when
    /// none is held yet, when that one is stale (not followed for a second: out of view) or more
    /// than 3 m off, and always with bPlace (a spawn, which is also drawn there at once).
    void SetServerZ(float fZ, bool bPlace = false);

protected:
    CObjCHAR_Collision* m_pCollision; // 충돌 정보
    float m_fStature; // 신장(키)
    float m_fScale;

    /// The overhead label anchor GetScreenPOS last returned (see StabilizeLabelPOS).
    float m_fLabelScrX = 0.0f;
    float m_fLabelScrY = 0.0f;
    DWORD m_dwLabelScrTime = 0;
    bool m_bLabelScrValid = false;
    void StabilizeLabelPOS(D3DVECTOR& PosSCR);
    HNODE m_hNodeGround; // 밟고 있는 오브젝트의 엔진 핸들

    bool m_bUseResetPosZ; // Z값을 새로 갱신할 지 여부.
    float m_fResetPosZ; // 새로 갱신할 Z값. 다음 높이 계산 때, 이 값으로 갱신되어야 한다.
    float m_fModelSPEED; // 모델 이동 속도.

    /// 팀정보..
    int m_iTeamInfo; // 팀 정보

    void Add_EFFECT(CMODEL<CCharPART>* pCharPART,
        short nPartIDX,
        short nPointIDX,
        t_HASHKEY HashEffectFILE,
        bool bLinkNODE = true);
    void LoadTRAIL(CMODEL<CCharPART>* pCharPART,
        short nPartIDX,
        bool bLinkBONE,
        int iColorNO,
        int iDuration,
        int iBaseDummyIdx = 0);
    void UnloadTRAIL(short nPartIDX);

    CAI_OBJ* AI_FindFirstOBJ(int iDistance);
    CAI_OBJ* AI_FindNextOBJ();

    bool m_bFrameING;

protected:
    CCharMODEL* m_pCharMODEL;

    CEffect** m_ppBoneEFFECT;
    short m_nEffectPointCNT[MAX_BODY_PART];
    CEffect** m_pppEFFECT[MAX_BODY_PART]; // 기본 효과.

    int m_iLastDummyIDX;

    HNODE m_hNodeMODEL;
    /// Model nodes..

    union {
        HNODE* m_phPartVIS[MAX_BODY_PART];
        struct {
            // 순서는 t_CharPART에 따라서...
            HNODE* m_phFaceVIS;
            HNODE* m_phHairVIS;
            HNODE* m_phHelmetVIS;

            HNODE* m_phArmorVIS;
            HNODE* m_phGauntletVIS;
            HNODE* m_phBootsVIS;

            HNODE* m_phGoggleVIS;
            HNODE* m_phKnapsackVIS;

            HNODE* m_phRWeaponVIS;
            HNODE* m_phLWeaponVIS;
        };
    };

    /// Nodes of Trailes..
    union {
        HNODE m_hTRAIL[2]; // right=0, left=1
        struct {
            HNODE m_hR_TRAIL;
            HNODE m_hL_TRAIL;
        };
    };

    union {
        short m_nCharIdx; // NPC, MOB 번호
        bool m_bIsFemale; // 아바타: 남자0, 여자 1
        BYTE m_btRace; // 종족...
    };

    int GetCurrentFrame() { return ::getMotionFrame(this->m_hNodeMODEL); }
    void ActionEVENT(int iActionIDX);

    DWORD m_dwLastRecoveryUpdateTime; /// HP와 MP가 자동 회복되어진 이전 시간
    DWORD m_dwFrameElapsedTime; /// 이전 처리에서.. 흐른시간..
    DWORD m_dwElapsedTime; /// 이전 처리에서.. 흐른시간..

public:
    void ClearTimer();

    CObjCHAR_Collision* GetCollisionUtility() { return m_pCollision; }

private:
    ///
    ///	Process action frame..
    ///
    void ActionSpecialFrame(int iActionIDX);

    void ActionInFighting(int iActionIDX);
    void ActionBow(int iActionIDX);
    void ActionGun(int iActionIDX);
    void ActionSkill(int iActionIDX);
    void ActionImmediateSkill(int iActionIDX);

    /// The normal-attack hit moment (frame 21), also reached from a bow/gun fire
    /// frame when the attacker has no bullet to fire.
    void PresentNormalAttackHitFrame(CObjCHAR* pTarget);
    /// Frame 22/23 with nothing to fire: present the queued swing as a melee hit
    /// (remote attackers only). Returns true when it presented.
    bool PresentFirelessRangedFrame(CObjCHAR* pTarget, int iActionIDX);

    /// The melee-skill hit moment, shared by action frame 25 (authored, avatar
    /// motions) and by ActionSkill()'s SKILL_ACTION_IMMEDIATE case on frame 24
    /// (what most mob skill motions actually carry).
    void ProcImmediateSkillHit();

    void FireEffectBullet(CObjCHAR* pTarget, int iBulletIDX, bool bDummy, int iSkillIDX);

    /// 44,64,75, 45,65,75 처리..
    void ShowCastingEffect(int iActionIDX);
    void ActionSkillCastingFrame(int iCastingOrder);
    /// 연타공격 효과( 더미.. )
    void RepeatedlyHitEffect(int iHitOrder);

    enum {
        LEFT_WEAPON = 0,
        RIGHT_WEAPON,
    };

public:
    void Adjust_HEIGHT(void);
    void ResetCUR_POS(D3DXVECTOR3& Pos);

    /// @brief 서버에서 받은 높이값으로 다음번 Adjust_Height()에서 갱신되는 높이값 설정.
    /// @param bUseResetPosZ 갱신 높이값을 사용할지 여부. 높이값을 설정할 때에는 true, 초기화할
    /// 때에는 false를 입력한다.
    /// @param fPosZ 새로 갱신될 높이값.
    /// @see GetResetPosZ()
    void SetResetPosZ(bool bUseResetPosZ, float fPosZ) {
        if (m_bUseResetPosZ = bUseResetPosZ) { // = 오타아님.
            m_fResetPosZ = fPosZ;
        }
    }

    /// @brief 서버에서 받은 높이값이 있는지의 여부 및 그 높이값을 얻는다.
    /// @param fResetPosZ 새로 변경할 높이 값
    /// @return 유효하다면 true, 유효하지 않다면 false 를 리턴
    /// @see SetResetPosZ()
    bool GetResetPosZ(float& fResetPosZ) {
        if (m_bUseResetPosZ) {
            fResetPosZ = m_fResetPosZ;
            return true;
        }
        return false;
    }

    bool LoadModelNODE(char* szName);
    void UnloadModelNODE();

    /// Set once HasModelNODEorReport() has warned about this object, so a
    /// permanently broken object costs one log line instead of one per frame.
    bool m_bReportedNoModelNODE;

    void Link_EFFECT(void);
    void Unlink_EFFECT(void);

    void New_EFFECT(short nPartIdx, short nItemNo, bool bLinkNODE = true);

    /// Spawn the cosmetic effects an equipment model carries on its own ZSC dummy
    /// points (a wing trail, say). Weapons get their effect from the item tables
    /// instead, so this covers every other part.
    void New_ModelDummyEFFECT(CMODEL<CCharPART>* pCharPART, short nPartIdx, bool bLinkNODE);

    void CreateSpecificPART(char* szName, int iPartIDX);
    void DeleteSpecificPART(short nPartIdx, HNODE* pVIS);

    void CreatePARTS(char* szName);
    void DeletePARTS(bool bDelEFFECT = true);

    bool
    CreateCHAR(char* szName, CCharMODEL* pMODEL, short nCharPartCNT, const D3DVECTOR& Position);
    void DeleteCHAR(void); // avatar, mob 삭제

    void SetTeamInfo(int iTeamInfo) { m_iTeamInfo = iTeamInfo; }

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CGameObj virtual functions
    /// <

    /*override*/ virtual bool IsInViewFrustum() { return (0 != ::inViewfrustum(GetZMODEL())); }
    /*override*/ bool IsIntersect(float& fCurDistance) {
        return CGameOBJ::IsIntersect(m_hNodeMODEL, fCurDistance);
    }
    /*override*/ void InsertToScene(void);
    /*override*/ void RemoveFromScene(bool bIncludeEFFECT = true);

    /*override*/ D3DXVECTOR3& Get_CurPOS();
    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CObjAI virtual functions
    /// <

    /*override*/ void SetEffectedSkillFlag(bool bResult);
    /*override*/ bool bCanActionActiveSkill();
    /*override*/ void SetStartSkill(bool bResult) { m_bCanStartSkill = bResult; }
    /*override*/ bool bCanStartSkill() {
        return m_bCanStartSkill;
    } /// 서버로 부터 캐스팅 스타트 패킷을 받았는가?

    /*override*/ virtual int Get_MaxHP() { return 1; }
    /*override*/ virtual int Get_MaxMP() { return 1; }

    /*override*/ virtual int Get_HP() { return m_iHP; }
    /*override*/ virtual int Get_MP() { return m_iMP; }

    /*override*/ virtual void Set_HP(int iHP);
    /*override*/ virtual void Set_MP(int iMP);

    /*override*/ bool SetCMD_ATTACK(int iServerTarget) {
        return CObjAI::SetCMD_ATTACK(iServerTarget);
    }

    /*override*/ bool IsInRANGE(CObjCHAR* pT, int iRange) {
        return CD3DUtil::distance((int)m_PosCUR.x,
                   (int)m_PosCUR.y,
                   (int)pT->m_PosCUR.x,
                   (int)pT->m_PosCUR.y)
            <= iRange;
    }

    /*override*/ void Adj_MoveSPEED(WORD wSrvDIST, const D3DVECTOR& PosGOTO);
    /*override*/ void Adj_AniSPEED(float fAniSpeed);
    /*override*/ virtual int Get_AttackRange();
    /*override*/ void Set_MOTION(short nActionIdx,
        float fMoveSpeed = 0,
        float fAniSpeed = 1.0f,
        bool bAttackMotion = false,
        int iRepeatCnt = 0);
    /*override*/ void Move_COMPLETED();

    /*override*/ void Reset_Position();

    ///
    /// concerned command
    ///
    /*override*/ virtual void
    SetCMD_ATTACK(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosGOTO);
    void SetCombatAttackIntent(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosGOTO);
    void StartConfirmedCombatSwing(int iServerTarget,
        WORD wSrvDIST,
        const D3DVECTOR& PosGOTO,
        const Rose::Combat::DamageEvent& event);
    void MarkPendingCombatSwingProjectileSpawned();
    bool HasPendingCombatSwingEvent(uint32_t eventId) const {
        return eventId != 0 && m_dwPendingCombatSwingEventId == eventId;
    }
    uint32_t GetPendingCombatSwingEventId() const { return m_dwPendingCombatSwingEventId; }
    DWORD GetPendingCombatSwingTime() const { return m_dwPendingCombatSwingTime; }
    /// The confirmed swing this object owes a hit frame for, following the mounted
    /// split: a cart / castle gear plays the attack motion while the rider tracks
    /// the swing (see GetCombatSwingMotionOBJ).
    uint32_t GetTrackedCombatSwingEventId();
    /// Is this attacker the local player's own -- the avatar itself, or the cart /
    /// castle gear it is riding? Those keep the legacy self-repeating attack
    /// animation, because their attack command is player-driven and starts before
    /// any server round-trip. Everything else animates one swing per server swing.
    bool IsLocalAvatarAttacker();
    /// A monster in the local player's fight -- targeting the avatar, or the
    /// avatar's own target. The only remote objects whose command flow, queue
    /// drops and position snaps are traced (Debug level only).
    bool IsCombatTraceSubject();
    /// Fold pFromOBJ's lagging hits on this character into the one being presented
    /// (event): its hit-frame/impact events queued at least dwMinAgeMs. szWho names
    /// the case in the trace ("own", "incoming"). Returns true when anything was folded.
    bool FoldLaggingHits(CObjCHAR* pFromOBJ,
        Rose::Combat::DamageEvent& event,
        DWORD dwMinAgeMs,
        const char* szWho);
    bool IsPresentedDead() const;
    /// Does this attacker still owe a hit frame for a confirmed melee swing the
    /// server already applied? True from the moment the swing is queued until the
    /// defender presents (or discards) that exact event. Projectile swings are
    /// excluded -- the bullet owns their timing, not the attack motion.
    bool HasUnconsumedConfirmedSwing();
    /// The object that actually plays a confirmed swing's attack motion. Mounted
    /// combat splits one swing across two objects, so anything asking "is the
    /// attack motion still alive?" must ask this instead of the tracker.
    CObjCHAR* GetCombatSwingMotionOBJ();
    void ClearPendingCombatSwingPresentation(uint32_t eventId = 0);
    void CancelInterruptedCombatSwingPresentation(const char* reason);
    /// The attacker's OWN next command (a skill cast) is replacing the motion that
    /// owed a hit frame. The server applied that swing at frame 0, so the honest
    /// rendering is to present it now rather than fold it silently -- see
    /// PresentQueuedCombatDamageEvent. No-op when nothing is owed, and a swing whose
    /// projectile already spawned is left to the bullet.
    void PresentPreemptedCombatSwing(const char* reason);
    /// Does this attacker still owe a hit frame for a confirmed swing that the
    /// defender is holding, within the orphan-sweep grace? A remote caster's skill
    /// command is held in m_CommandQueue while this is true, so the swing plays out
    /// (animation + digit at its hit frame) before the cast starts.
    bool OwesConfirmedSwingHitFrame(DWORD now);
    /// Local avatar only. A skill used mid-attack: the server finishes the swing it
    /// is in before it casts, but the avatar's attack loop runs on its own clock a
    /// little behind the server's, so the client can reach the cast owing a swing
    /// the server already applied. Play that swing first (one attack motion, whose
    /// hit frame or bullet presents it), then let the cast go. Returns true while a
    /// swing was started and the cast must wait. Bounded per skill command.
    bool PlayOwedSwingBeforeCast(int iSkillIDX);
    /// An owed swing is playing and the skill command it precedes is still pending
    /// (not cast yet, not replaced). Only then; false for every other object.
    bool IsPlayingOwedSwingBeforeCast();
    /// Called when a skill command is applied; starts a new bound for the above.
    void ResetOwedSwingBeforeCast() {
        m_iOwedSwingsBeforeCast = 0;
        m_dwOwedSwingBeforeCastSince = 0;
        m_bOwedSwingBeforeCastClosed = false;
        // Only events that had arrived when the command applied can be owed swings.
        m_dwOwedSwingArrivedBy = CurrentHPAuthoritySeq();
    }
    /// Release every ProjectileImpact event this attacker queued on us because its
    /// cast was abandoned before a bullet could spawn (see the remote-cast watchdog
    /// in CObjAI::ProcCMD_Skill2OBJECT). Same resolution as
    /// DiscardQueuedCombatDamageFromAttacker, projectile events only.
    int DiscardQueuedProjectileDamageFromAttacker(CObjCHAR* pAtkOBJ, const char* reason);
    /// GSV_SKILL_START packets received for a remote caster while its skill command
    /// was still queued. m_bCanStartSkill is a single flag that the *current* cast's
    /// action clears, so a start that arrived for the queued cast used to be lost;
    /// count them instead and grant the flag when the queued command executes.
    void OnRemoteSkillStartWhileQueued() { ++m_iQueuedSkillStarts; }
    /// Set by PresentPreemptedCombatSwing when the attack motion was still running
    /// at the time of the skill command: the hit frame may yet consume the swing,
    /// so the presentation waits for either that frame or Attack_END (the motion
    /// being replaced). Cleared with the pending swing.
    bool m_bPreemptedSwingAwaitingMotionEnd;
    /// Play a hit reaction that was deferred so an in-flight confirmed swing could
    /// reach its hit frame first. No-op when nothing is owed.
    void ResolveOwedHitReaction();
    /*override*/ bool Attack_START(CObjCHAR* pTarget);
    /*override*/ bool Skill_START(CObjCHAR* pTarget);
    /*override*/ bool Casting_START(CObjCHAR* pTarget);
    /*override*/ void Casting_END();
    /*override*/ void Attack_END(bool bStopTrail = true);
    /*override*/ void MoveStart();

    ///*override*/void			SetCMD_SIT (void);
    ///*override*/void			SetCMD_STAND (void);
    ///*override*/void			SetCMD_MOVE (tPOINTF &PosFROM, tPOINTF &PosTO, int iServerTarget);
    ///*override*/void			SetCMD_DIE ();
    ///*override*/bool			SetCMD_TOGGLE (BYTE btTYPE);

    //
    ///*override*/void			SetCMD_STOP ();
    ///*override*/void			SetCMD_MOVE (float fPosX, float fPosY, BYTE btRunMODE);
    ///*override*/void			SetCMD_RUNnATTACK(int iTargetObjTAG)

    ///*override*/void			SetCMD_Skill2SELF (short nSkillIDX);
    ///*override*/bool			SetCMD_Skill2OBJ (int iServerTarget, short nSkillIDX);
    ///*override*/void			SetCMD_Skill2POS (tPOINTF &PosGOTO, short nSkillIDX);

    /// 모델을 타겟 위치를 바라보도록 회전.
    /*override*/ void Set_ModelDIR(t_POSITION& PosToView, bool bImmediate = false);
    /*override*/ void Set_ModelDIR(float fAngleDegree, bool bImmediate = false);

    /// 모델의 이동 속도를 변경한다.
    /*override*/ void Set_ModelSPEED(float fMoveSpeed) {
        m_fModelSPEED = fMoveSpeed;
        ::setModelMoveVelocity(m_hNodeMODEL, m_fModelSPEED);
    }
    /// 모델의 이동 속도를 얻어온다.
    /*override*/ float Get_ModelSPEED() { return m_fModelSPEED; }

    /*override*/ virtual float Get_fAttackSPEED();

    /*override*/ DWORD GetIngDurationStateFLAG() {
        return m_EndurancePack.GetStateFlag();
    }; /// 현재 지속 상태 플레그값을 얻는다.
    /*override*/ short GetIngDurationStateSKILL(eING_TYPE eTYPE) {
        return 0;
    }; /// 현재 지속 상태에 적용된 스킬번호

    /*override*/ virtual void RecoverHP(short nRecoverMODE);
    /*override*/ virtual void RecoverMP(short nRecoverMODE);

    /*override*/ virtual void Do_DeadEvent(CObjCHAR* pTarget){};

    /*override*/ virtual void SetMotionRepeatCount(int iRepeatCount) {
        ::setRepeatCount(GetZMODEL(), iRepeatCount);
    };

protected:
    CChangeActionMode m_ChangeActionMode;

public:
    /*override*/ void ChangeActionMode(int iActionMode) {
        return m_ChangeActionMode.ChangeActionMode(iActionMode);
    }

    /*override*/ virtual int GetPetMode() { return -1; }

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CAI_OBJ virtual functions
    /// <

    /*override*/ int Get_TeamNO() { return m_iTeamInfo; } /// 서버에서 받은 팀번호
    /*override*/ BYTE Is_DAY() {
        return g_DayNNightProc.IsDay();
    } /// 존 시간을 체크 저녁시간보다 작은가?
    /*override*/ int Get_ZoneTIME() {
        return g_DayNNightProc.GetZoneTime();
    } /// 존 시간을 체크 저녁시간보다 작은가?

    /*override*/ float Get_CurXPOS() { return m_PosCUR.x; }
    /*override*/ float Get_CurYPOS() { return m_PosCUR.y; }
    /*override*/ float Get_CurZPOS() { return m_PosCUR.z; }
    /*override*/ float Get_BornXPOS() { return m_PosBORN.x; }
    /*override*/ float Get_BornYPOS() { return m_PosBORN.y; }

    /*override*/ int Get_RANDOM(int iMod) { return (rand() % iMod); }
    /*override*/ float Get_MoveDISTANCE() { return CD3DUtil::distance(m_PosBORN, m_PosCUR); }
    /*override*/ float Get_DISTANCE(CAI_OBJ* pObj) {
        return CD3DUtil::distance(m_PosCUR, ((CObjCHAR*)pObj)->m_PosCUR);
    }
    /*override*/ void Special_ATTACK();
    /*override*/ void Set_EMOTION(short nEmotionIDX);

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    /// 모든 내부의 리스트 정리
    void ClearAllEntityList();

    /////////////////////////////////////////////////////////////////////////////////
    /// 외부에서 붙여진 이펙트들..
    classDLLIST<CEffect*> m_ExternalEffectLIST;

    classDLLIST<CEffect*> m_WeatherEffectLIST;

public:
    void AddExternalEffect(CEffect* pEffect);
    void DeleteExternalEffect(CEffect* pEffect);

    void ClearExternalEffect();

    /// 날씨
    void AddWeatherEffect(CEffect* pEffect);
    void DeleteWeatherEffect();

    /////////////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////////////
    /// Skill result effect 등록리스트
private:
    struct stEFFECT_OF_SKILL {
        DWORD m_dwCreateTime;
        int iSkillIDX;
        bool bDamageOfSkill;
        bool bDamageEventAlreadyQueued;
        bool bWaitForProjectileImpact;
        int iCasterINT; /// 시전자의 INT 계산식에 필요
        uint32_t arrival_seq; /// receive-time HP-authority stamp (see NextHPAuthoritySeq)

        gsv_DAMAGE_OF_SKILL
            EffectOfSkill; /// damage_of_skill 이 effect_of_skill 을 상속받았으므로 편이를 위해서
    };

    std::vector<stEFFECT_OF_SKILL> m_EffectedSkillList;
    int m_iEffectedSkillIndex;
    bool m_bProcEffectedSkill;
    bool m_bCanStartSkill;

    struct stPENDING_PROJECTILE_SKILL {
        DWORD m_dwCreateTime;
        int iServerTarget;
        int iSkillIDX;
    };

    std::vector<stPENDING_PROJECTILE_SKILL> m_PendingProjectileSkillList;

public:
    /*void								SetEffectedSkillIndex( int iEffectedSkillIdx )
    {
        m_iEffectedSkillIndex = iEffectedSkillIdx;
        m_bProcEffectedSkill = true;
    }*/
    void PushEffectedSkillToList(int iSkillIDX,
        gsv_DAMAGE_OF_SKILL EffectedSkill,
        int iCasterINT,
        bool bDamageOfSkill = false,
        bool bDamageEventAlreadyQueued = false,
        bool bWaitForProjectileImpact = false);
    void ProcTimeOutEffectedSkill();
    bool ProcEffectedSkill(bool bProjectileImpact = false,
        int iProjectileSkillIDX = 0,
        int iProjectileTargetObjIDX = 0);
    void ProcOneEffectedSkill(stEFFECT_OF_SKILL* pEffectOfSkill);
    /// A skill's hit effect and hit sound on this character (after its damage is shown).
    void ShowSkillHitFeedback(int iSkillIDX);

    /// Can the cast that queued a payload for iSkillIDX still reach its action
    /// frame? False means the payload is stranded and must be swept.
    bool IsSkillCastStillLive(int iSkillIDX);
    /// Is a non-projectile payload for iSkillIDX still waiting on this caster's
    /// action frame? (Trace support for a release that never drained it.)
    bool HasParkedSkillPayload(int iSkillIDX);
    /// A remote caster whose casts are presented by its own skill motions -- not
    /// the local player or a mount/rider, whose skill flow is their own.
    bool IsRemoteSkillCaster();

    /// Retire a stranded skill payload: fold the server's HP checkpoint and apply
    /// the status half, but present no damage digit, hit effect or hit sound. A
    /// lethal payload is presented in full instead, so the defender still dies.
    void ResolveEffectedSkillSilently(stEFFECT_OF_SKILL* pEffectOfSkill, const char* reason);
    /// A cast that will never play on this client (its GSV_SKILL_START never came,
    /// or its projectile never launched): retire what it parked for iSkillIDX with
    /// no hit presented, but still apply the status half -- the server applied the
    /// debuff whether or not we saw the cast, and a status with no icon is a DoT
    /// ticking out of nowhere. Returns how many payloads were retired.
    int ResolveAbandonedCastPayloads(int iSkillIDX, const char* reason);
    void ResolveAbandonedPayload(stEFFECT_OF_SKILL* pEffectOfSkill, const char* reason);
    void RegisterPendingProjectileSkill(int iServerTarget, int iSkillIDX);
    bool ConsumePendingProjectileSkill(int iServerTarget, int iSkillIDX);
    void ClearPendingProjectileSkill(int iServerTarget, int iSkillIDX);

    void ProcEffectOfSkillInDamageOfSkill(int iSkillIDX,
        int iObjIDX,
        CObjCHAR* pChar,
        stEFFECT_OF_SKILL* pEffectOfSkill);
    void ApplyEffectOfSkill(int iSkillIDX,
        int iObjIDX,
        CObjCHAR* pChar,
        stEFFECT_OF_SKILL* pEffectOfSkill);
    /////////////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////////////
    /// Server-authored combat damage presentation queue
private:
    Rose::Combat::CombatPresentationQueue m_CombatDamageQueue;

public:
    bool HasQueuedCombatDamageEvent(uint32_t eventId) const {
        return m_CombatDamageQueue.has_event(eventId);
    }
    /// Events from this attacker still waiting on a hit frame or projectile impact.
    int CountFramePresentedDamageFrom(uint32_t attackerIndex, uint32_t arrivedBy) const {
        return static_cast<int>(
            m_CombatDamageQueue.count_frame_presented_for_attacker(attackerIndex, arrivedBy));
    }
    void PushCombatDamageEvent(const Rose::Combat::DamageEvent& event);
    Rose::Combat::PresentationResult PopCombatDamageEvent(int iAttacker, Rose::Combat::DamageEvent& event);
    Rose::Combat::PresentationResult PresentImmediateCombatDamage(CObjCHAR* pAtkOBJ);
    Rose::Combat::PresentationResult PresentQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ);
    Rose::Combat::PresentationResult DiscardQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ);
    /// Present one exact queued event now, outside any hit frame: digit, HP,
    /// feedback, death. Used when the presentation vehicle is being replaced by the
    /// attacker itself (see PresentPreemptedCombatSwing).
    Rose::Combat::PresentationResult PresentQueuedCombatDamageEvent(uint32_t eventId,
        CObjCHAR* pAtkOBJ,
        const char* reason);
    Rose::Combat::PresentationResult DiscardQueuedCombatDamageEvent(uint32_t eventId,
        CObjCHAR* pAtkOBJ,
        const char* reason);
    /// Drain every combat event this attacker queued on us that can no longer be
    /// presented (attacker died before its hit frame). Folds the lost HP into the
    /// reconciliation drift so the next presented hit absorbs it silently.
    void DrainQueuedCombatDamageFromAttacker(CObjCHAR* pAtkOBJ,
        bool bAllowDeathPresentation = true);
    /// Update recent monster membership without changing HP or presenting hits.
    void UpdateCombatCrowdState(DWORD now);
    /// Present bounded extra melee damage at a real hit frame while in a crowd.
    int DrainCrowdedCombatDamage();
    void ApplyPresentedCombatDamage(CObjCHAR* pAtkOBJ, Rose::Combat::DamageEvent& event);
    void ApplyPresentedCombatFeedback(CObjCHAR* pAtkOBJ,
        uint32_t rawDamage,
        int damageValue,
        bool lethal);
    void SetAuthoritativeHP(int hp);
    /// bAllowRaise is only ever true for a checkpoint that is presented
    /// synchronously at packet receive, where hp_after cannot have been
    /// superseded. Every deferred / discard path must leave it false.
    void SetAuthoritativeHPFromDamageEvent(const Rose::Combat::DamageEvent& event,
        bool bAllowRaise = false);
    void SetVisibleHPFromPresentation(int hp);
    void DeferCombatHPDriftIfIdle(const char* reason);
    bool HasPendingAuthoritativeDeath() const { return m_bPendingAuthoritativeDeath; }
    void MarkPendingAuthoritativeDeath(const char* reason);
    void ClearPendingAuthoritativeDeath();
    /// A lethal legacy GSV_DAMAGE_OF_SKILL payload for the avatar was received but
    /// still sits in the caster's m_EffectedSkillList waiting for its action frame.
    /// Flags pending death at receive (so our own hit frames present MISS at once)
    /// and records the caster so the backstop and the backlog fold treat that
    /// payload as a live lethal presentation until it becomes a queued event.
    void MarkPendingLethalSkillPayload(CObjCHAR* pCaster);
    void ClearPendingLethalSkillPayload();
    bool HasLiveLethalSkillPayloadPending(DWORD now) const;
    void PresentPendingAuthoritativeDeath(CObjCHAR* pAtkOBJ, const char* reason);
    bool ShouldSuppressOutgoingDamageForPendingDeath(CObjCHAR* pFromOBJ) const;

    /// 모든 데이지 처리( 죽거나.. 뭐 그런 상황에서.. 정리 )
    void ClearAllDamage();

    /// 타격치 바로 표시
    void CreateImmediateDigitEffect(int wDamage);

    /// A critical hit's camera shake and weapon critical effect (LIST_EFFECT row
    /// iEffectIDX); drawn at the damage digit on a tall target.
    void PresentCriticalHitFeedback(CObjCHAR* pFromOBJ, int iEffectIDX);
    /// The same for a hit presented without an attack frame (skill damage).
    void PresentImmediateCriticalHitFeedback(CObjCHAR* pFromOBJ, uint32_t uRawDamage);

    /// Damage_of_Skill => 일반 데미지로 전환저장..
    /// arrivalSeq carries the receive-time HP-authority stamp for deferred skill
    /// hits; 0 means "stamp now" (immediate paths) and is filled in by
    /// PushCombatDamageEvent.
    void ConvertDamageOfSkillToDamage(gsv_DAMAGE_OF_SKILL stDamageOfSkill, uint32_t arrivalSeq = 0);
    static bool IsProjectilePresentedSkillDamage(int iSkillIDX);
    /// True for an area skill (type 7/17) payload that landed nothing: no damage, no
    /// status. The server sends one when a monster's area skill misses; it shows its
    /// MISS digit but no hit effect or hit sound.
    static bool IsAreaSkillMiss(const gsv_DAMAGE_OF_SKILL& stDamageOfSkill);

    /// Monotonic client-side arrival-order counter for HP-authoritative packets.
    /// Used to detect a sync/heal that supersedes a deferred damage checkpoint.
    static uint32_t NextHPAuthoritySeq();
    /// The last stamp handed out, without taking a new one.
    static uint32_t CurrentHPAuthoritySeq();
    /////////////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////////////
    /// 필드아이템 드랍 등록리스트( 혹시 한번에 여러개 떨어뜨릴지 몰라서 벡터로서 )
private:
    std::vector<tag_DROPITEM> m_FieldItemList;

public:
    void PushFieldItemToList(tag_DROPITEM& wDamage) { m_FieldItemList.push_back(wDamage); }
    void DropFieldItemFromList();
    /////////////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////////////
    /// 지속성 Entity 등록
public:
    CEndurancePack m_EndurancePack; /// 초기화 리스트 이용 꼭..

public:
    bool AddEnduranceEntity(int iEntityIDX, int iStatusSTBNO, int iEnduranceTime, int iEntityType) {
        return m_EndurancePack.AddEntity(iEntityIDX, iStatusSTBNO, iEnduranceTime, iEntityType);
    }

    int GetEnduranceEntityCount() { return m_EndurancePack.GetEntityCount(); }
    int GetEnduranceStateSTBNO(int Index) {
        CEnduranceProperty* pEntity = m_EndurancePack.GetEntity(Index);
        if (pEntity == NULL)
            return 0;

        return pEntity->GetStateSTBNO();
    }

    /// 유리상태 해지, 불리상태 해지 등..
    int ProcFlushStateSkill(int iStateTableIndex) {
        return m_EndurancePack.ProcFlushStateSkill(iStateTableIndex);
    }
    /////////////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////////////
    /// 몹 소환 관련
    /// 액션 프레임에 맞추가 위해 저장해 둔다.
private:
    gsv_MOB_CHAR m_SummonMob;
    bool m_bHaveSummonedMob; /// 소환해야될 몹이 있는가?

public:
    void SetSummonMobInfo(gsv_MOB_CHAR& MobInfo);
    void SummonMob();

    /////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////////////
    /// queuing the command
    //////////////////////////////////////////////////////////////////////////////////////////////////

    CObjCommandManager m_CommandQueue;

    /// 현재 명령을 적용할수 있는가?
    /*override*/ virtual bool CanApplyCommand();
    void ProcQueuedCommand();

    void ClearAllCommand() { m_CommandQueue.ClearCommand(); }

    /// Push a move / attack / stop / sit / stand / die / toggle; a remote object's is
    /// validated so it runs when the queue drains (see the definition).
    void QueueNonSkillCommand(CObjCommand* pCommand);
    /*override*/ virtual void PushCommandSit();
    /*override*/ virtual void PushCommandStand();
    /*override*/ virtual void PushCommandStop();
    /*override*/ virtual void PushCommandMove(const D3DVECTOR& PosTo, BYTE btRunMODE);
    /*override*/ virtual void
    PushCommandMove(WORD wSrvDIST, const D3DVECTOR& PosTO, int iServerTarget);
    /*override*/ virtual void
    PushCommandAttack(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosTO);
    /*override*/ virtual void PushCommandDie();
    /*override*/ virtual void PushCommandToggle(BYTE btTYPE);
    /*override*/ virtual void PushCommandSkill2Self(short nSkillIDX);
    /*override*/ virtual void
    PushCommandSkill2Obj(WORD wSrvDIST, const D3DVECTOR& PosTO, int iServerTarget, short nSkillIDX);
    /*override*/ virtual void PushCommandSkill2Pos(const D3DVECTOR& PosGOTO, short nSkillIDX);

    //////////////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////////////
    /// Object Vibration
    //////////////////////////////////////////////////////////////////////////////////////////////////
public:
    CObjvibration m_ObjVibration;

public:
    void StartVibration();

    //////////////////////////////////////////////////////////////////////////////////////////////////

#ifdef __VIRTUAL_SERVER
    CRegenPOINT* m_pRegenPOINT;
    classDLLNODE<CObjCHAR*>* m_pRegenListNODE;
#endif

    //////////////////////////////////////////////////////////////////////////////////////////
    /// > CObjCHAR virtual functions
    /// >

    // default npc skeleton
    virtual HNODE Get_SKELETON() { return m_pCharMODEL->GetZSKEL(); }

    virtual bool Check_EVENT(CGameOBJ* pSourOBJ, short nEventIDX = -1) { return false; }

    virtual bool IsFemale() = 0;
    virtual short IsMagicDAMAGE() = 0;

    virtual tagMOTION* Get_MOTION(short nActionIdx) = 0 { *(int*)0 = 10; };

    virtual int Add_HP(int iAdd);
    virtual int Add_MP(int iAdd) { return (m_iMP += iAdd); }

    virtual int Sub_HP(int iSub);
    virtual int Sub_MP(int iSub) { return (m_iMP -= iSub); }

    virtual void Add_EXP(short nExp) = 0 { *(int*)0 = 10; };
    virtual short GetOri_ATKSPEED() = 0 { *(int*)0 = 10; };

    /// 아바타의 경우 현재 소모중인 총알에 영향을 받는다.
    virtual int Get_BulletNO();

    /// 특정 좌표로 이동하여 높이 보정. 높이는 현재 좌표 위에 놓인 오브젝트 중 가장 높은 위치
    virtual void DropFromSky(float fX, float fY);

    virtual int Get_INT() {
        return 0;
    } /// !!!Cal 클래스에서 CObjCHAR 의 맴버로 접근하는부분이 있어 이것만..

    /// 지속형의 변경수치 적용을 위해서 현재 적용되어있는 능력수치( 패시브 스킬 포함 )
    virtual int Get_DefaultAbilityValue(int iType) { return 1; };

    /// Value of a stat *before* duration buffs are folded in. Percentage skill
    /// effects must use this: taking a percentage of the already-buffed stat
    /// makes a buff compound with itself on every recast. Mirrors the server's
    /// CObjAVT::Get_BaseAbilityValue -- keep the two in sync or the magnitude
    /// shown here drifts from the one the server actually applies.
    virtual int Get_BaseAbilityValue(int iType) { return Get_DefaultAbilityValue(iType); }

    ///
    /// 루프를 돌리는 상태의 경우라도 이 플래그의 상태에따라 모션 리셋( STOP, MOVE... )
    ///
    virtual void SetUpdateMotionFlag(bool bUpdate) {}
    virtual bool GetUpdateMotionFlag() { return false; }

    ///
    /// 내가 누군가에게 링크가 되었는가?
    ///
    virtual bool IsChild() { return false; }

    //----------------------------------------------------------------------------------------------------
    /// @brief 각 오브젝트 타입마다 추가 처리사항들이 조금씩 있다.
    //----------------------------------------------------------------------------------------------------
    virtual int Proc(void);

    //----------------------------------------------------------------------------------------------------
    /// @brief 캐릭터 위에 이펙트를 붙인다.
    //----------------------------------------------------------------------------------------------------
    virtual void
    ShowEffectOnCharByIndex(int iEffectIDX, int iSoundIDX = 0, bool bWeatherEffect = false);
    virtual void ShowEffectOnCharByHash(int iHash, int iSoundIDX = 0, bool bWeatherEffect = false);

    /// >
    /// > End
    //////////////////////////////////////////////////////////////////////////////////////////

    /// 모델을 타겟 위치를 바라보도록 회전.
    void Add_ModelDIR(float fAngleDegree);

    D3DXVECTOR3 Get_GotoPOSITION() { return m_PosGOTO; }
    D3DXVECTOR3 Get_BornPOSITION() { return m_PosBORN; }

    float Get_DISTANCE(t_POSITION PosBASE) { return CD3DUtil::distance(m_PosCUR, PosBASE); }

public:
    /// not overrided function
    int Get_RWeapon() { return Get_R_WEAPON(); }
    int Get_LWeapon() { return Get_L_WEAPON(); }

    CObjCHAR();
    virtual ~CObjCHAR();

    HNODE GetZMODEL() { return m_hNodeMODEL; }

    /// True while this object has a live engine model node.
    ///
    /// A character can outlive its model node -- CObjMOB::Change_CHAR unloads the
    /// old one and returns early if Create() fails, and CObjAVT::Update does the
    /// same on a failed reload -- and the object then sits in
    /// CObjectMANAGER::m_CharLIST being Proc'd every frame with m_hNodeMODEL NULL.
    /// Every engine accessor rejects a NULL handle, but getPosition() also writes
    /// ZZ_INFINITE (1e9) into the caller's out-parameter and its return value is
    /// ignored at every hot call site, so the 1e9 propagates into terrain indices.
    /// Test this before touching the model from any per-frame path.
    bool HasModelNODE() const { return m_hNodeMODEL != NULL; }

    /// As above, but reports the object once (never per frame) the first time it
    /// is found without a model. The engine's own "interface: getPosition() failed"
    /// has no subject and no rate limit; this names the object and logs once.
    bool HasModelNODEorReport(const char* szWhere);
    CMODEL<CCharPART>* GetPartMODEL(short nPartIDX) { return m_pCharMODEL->GetCharPART(nPartIDX); }
    int Get_CharNO() { return m_nCharIdx; }

    bool LinkDummy(HNODE hLinkNODE, short nDummyIDX);
    bool Link2LastDummy(HNODE hLinkNODE);
    int GetLastDummyIDX() { return m_iLastDummyIDX; }

    bool IsIntersect(HNODE hModel) { return (::intersectNode(m_hNodeMODEL, hModel) != 0); }

    void SetSCALE(float fScale) {
        m_fScale = fScale, ::setScale(m_hNodeMODEL, fScale, fScale, fScale);
    }
    float Get_SCALE() { return m_fScale; }

    void Rotate(D3DXQUATERNION& Rotate) {
        ::setQuaternion(m_hNodeMODEL, Rotate.w, Rotate.x, Rotate.y, Rotate.z);
    }
    /// NPC의 경우 STB에 강제로 높이가 들어가 있으면 그 높이를 사용한다.
    virtual void GetScreenPOS(D3DVECTOR& PosSCR);

    /// World z of the overhead anchor shared by the name label and the damage digits.
    float GetOverheadZ();

    /// Lifts the label to the projected top of the model's near side and pulls its
    /// depth toward the camera, so the model's own parts never cover its name / HP
    /// bar (see GetScreenPOS).
    void AdjustLabelForModelSize(float fOverheadZ, D3DVECTOR& PosSCR);

    bool LinkEffectToPOINT(CEffect* pEffect, short nPartIDX, short nPointIDX);
    bool LinkEffectToDUMMY(CEffect* pEffect, short nDummyIDX);

    void Add_EFFECT(short nPartIDX, short nPointIDX, t_HASHKEY HashEffectFILE);
    void Del_EFFECT(short nPartIDX);

    void Warp_POSITION(float fX, float fY);

    void Dead();
    bool ProcessSkillHit(CObjCHAR* pFromOBJ, int iSkillIDX);
    bool Hitted(CObjCHAR* pFromOBJ,
        int iEffectIDX,
        int iSkillIDX = 0,
        bool bIsSkillEffect = false,
        bool bIsBulletHit = false,
        bool bJustEffect = false);

    void Set_UserMOITON(t_HASHKEY HashMOTION, float fMoveSpeed, int iRepeatCnt = 0);
    void Set_UserMOITON(tagMOTION* pMotion, float fMoveSpeed, int iRepeatCnt = 0);

    void SetCollisionGroundNode(HNODE hNodeGroundIn) { m_hNodeGround = hNodeGroundIn; }
    HNODE GetCollisionGroundNode() {
        return m_hNodeGround;
    } // 바닥에 위치한 오브젝트의 엔진 핸들을 리턴함. 지형이나, 물 등은 제외된다. 없으면 0.

    //----------------------------------------------------------------------------------------------------
    /// @brief 특정 액션 중간에 장비를 교체했을시( 특히 무기 ) 바뀐 장비에 맞는 모션으로 교체
    //----------------------------------------------------------------------------------------------------
    void UpdateMotionByChangingEquip();

    //----------------------------------------------------------------------------------------------------
    /// @brief 내가 팻일 경우의 무기발사
    //----------------------------------------------------------------------------------------------------
    void FireBulletWithPetWeapon(CObjCHAR* pTarget);

private:
    int m_iLastCastingSkill;

public:
    void SetLastCastingSkill(int iSkillIDX) { m_iLastCastingSkill = iSkillIDX; }
    int GetLastCastingSkill() { return m_iLastCastingSkill; }

    //----------------------------------------------------------------------------------------------------
    /// @brief 클릭할수 있는 객체인가?
    //----------------------------------------------------------------------------------------------------
    virtual bool CanClickable() { return true; }

private:
    WORD m_dwClanID;
    WORD m_wClanMarkBack;
    WORD m_wClanMarkCenter;
    int m_iClanLevel;
    std::string m_strClanName;
    BYTE m_btClanPos;

    CClanMarkUserDefined* m_ClanMarkUserDefined;

public:
    void SetClan(DWORD dwClanID,
        WORD wMarkBack,
        WORD wMarkCenter,
        const char* pszName,
        int iLevel,
        BYTE btClanPos);
    DWORD GetClanID();
    WORD GetClanMarkBack();
    WORD GetClanMarkCenter();
    const char* GetClanName();
    BYTE GetClanPos();
    void SetClanPos(BYTE btPos);
    void ResetClan();
    void SetClanLevel(int iLevel);
    int GetClanLevel();
    void SetClanMark(WORD wMarkBack, WORD wMarkCenter);

    CClanMarkUserDefined* GetUserDefinedClanMark() { return m_ClanMarkUserDefined; }
    void SetUserDefinedClanMark(CClanMarkUserDefined*
            pUserDefinedClanMark); //{ m_ClanMarkUserDefined = pUserDefinedClanMark; }

    /// 서버와의 HP/MP 차이를 보정하기 위한 변수/함수
protected:
    int m_ReviseHP;
    int m_ReviseMP;
    int m_iAuthoritativeHP;
    bool m_bHasAuthoritativeHP;
    uint32_t m_dwLastAuthoritativeDamageSeq;
    // Arrival-order stamp of the most recent authoritative HP sync (Reconcile_HP:
    // UpdateStats / GSV_SET_HPnMP). A queued damage event whose arrival_seq is older
    // than this had its hp_after checkpoint superseded by a later sync (e.g. a heal
    // that landed while the hit was still deferred to its animation frame).
    uint32_t m_dwLastAuthoritativeSyncSeq;
    uint32_t m_dwLastPresentedDamageEventId;
    uint32_t m_dwLastPresentedDamageSeq;
    int m_iPendingCombatHPCorrection;
    bool m_bPendingAuthoritativeDeath;
    DWORD m_dwPendingAuthoritativeDeathTime; /// Tick when pending authoritative death was first flagged (0 = not pending). Backstop timeout source.
    DWORD m_dwPendingLethalSkillPayloadTime; /// Tick a lethal legacy skill payload for the avatar was received (0 = none).
    int m_iPendingLethalSkillPayloadCaster; /// Client index of that payload's caster.
    int m_iQueuedSkillStarts; /// Remote caster: SKILL_STARTs received while a skill command was queued.
    uint32_t m_dwPendingCombatSwingEventId;
    int m_iPendingCombatSwingDefenderIndex;
    bool m_bPendingCombatSwingProjectile;
    bool m_bPendingCombatSwingProjectileSpawned;
    /// Tick when the confirmed swing was recorded. SetCMD_ATTACK can defer the
    /// attack command into m_CommandQueue (CanApplyCommand() is false while the
    /// attacker is casting), so the attack motion does not necessarily exist yet
    /// -- the orphan sweep in Proc() waits out this grace before cancelling.
    DWORD m_dwPendingCombatSwingTime;
    /// A hit reaction was suppressed so an in-flight confirmed swing could reach
    /// its hit frame; play it once that swing resolves.
    bool m_bOwedHitReaction;
    /// PlayOwedSwingBeforeCast bookkeeping, per skill command (local avatar only).
    int m_iOwedSwingsBeforeCast;
    DWORD m_dwOwedSwingBeforeCastSince; /// Tick of the first owed swing played (0 = none yet).
    bool m_bOwedSwingBeforeCastClosed; /// Settled or given up; no more swings for this command.
    uint32_t m_dwOwedSwingArrivedBy; /// arrival_seq when the skill command applied.
    bool m_bOwedSwingMotionPlaying; /// Its attack motion is attached; cleared by Attack_END.
    WORD m_wTracedCommand; /// Last command the remote command trace logged (0xFFFF = not traced).
    D3DXVECTOR3 m_vTracedPos; /// Position at the previous frame, for the jump detector.
    bool m_bTracedPosValid;
    /// Remote objects: a command the queue itself is running applies even with more
    /// queued behind it (see ProcQueuedCommand / CanApplyCommand).
    bool m_bQueueGateBypass;
    /// Recent confirmed attackers, independent of the presentation queue.
    Rose::Combat::CombatCrowdTracker m_CombatCrowdTracker;
    int m_AruaAddMoveSpeed; /// 아루아 여신상태 일경우 증가되는 이동속도
    int m_iPendingMountedAttackTarget; /// Pending mounted attack target while command propagation catches up
    DWORD m_dwPendingMountedAttackTime; /// Timestamp of pending mounted attack
    /// A monster's drain heal, held until the drain is presented (monsters only; see
    /// ReceiveDrainHealCheckpoint). Arrival stamp of its checkpoint, 0 = none held.
    uint32_t m_dwHeldDrainHealSeq;
    DWORD m_dwHeldDrainHealTime; /// Tick it was received; the hold lapses after kHeldDrainHealMs.

public:
    void SetReviseHP(int hp);
    void SetReviseMP(int mp);
    void Reconcile_HP(int hp);
    /// The authority half of Reconcile_HP: stamp supersession, set the shadow HP
    /// and retire a pending death the server has just contradicted. Touches
    /// nothing visible.
    void ReceiveAuthoritativeHP(int hp);
    /// A direct heal's post-heal HP (gsv_EFFECT_OF_SKILL::m_iHP_AFTER), applied at
    /// packet receive exactly like the SET_HPnMP that follows a potion, except the
    /// visible raise is held for the caster's action frame
    /// (RevealAuthoritativeHPRaise). Queued hits then reconcile against the healed
    /// shadow: older ones hit the heal-in-flight guard, newer ones fold normally.
    void ReceiveHealCheckpoint(int hp);
    /// Raise the visible bar to the shadow HP if it sits below it. This is the
    /// presentation of a heal whose checkpoint was received earlier; it never
    /// lowers. Returns false when no authoritative HP is held (caller falls back
    /// to the legacy local Add_HP).
    bool RevealAuthoritativeHPRaise(const char* reason);
    /// A monster's own drain heal (type 19, an effect packet on itself). Same shadow
    /// update as ReceiveHealCheckpoint, but the hits the server applied before the
    /// heal still present against their own checkpoints -- they land on screen before
    /// the drain does -- so the bar dips with them and RevealDrainHeal raises it.
    /// Monsters only: nothing here runs for a player or the avatar.
    void ReceiveDrainHealCheckpoint(int hp);
    void RevealDrainHeal();
    bool IsBeforeHeldDrainHeal(const Rose::Combat::DamageEvent& event);
    /// True for a type 10/11 payload whose succeeded slot is a plain AT_HP change
    /// (no status row): the payloads that carry a meaningful m_iHP_AFTER heal.
    static bool IsDirectHealPayload(int iSkillIDX, int btSuccessBITS);
    void SetPendingMountedAttackTarget(int iServerTarget, DWORD dwTime);
    void ClearPendingMountedAttackTarget();
    bool HasPendingMountedAttackTarget(int iServerTarget, DWORD dwNow, DWORD dwWindow) const;

    void SHOW() { ::setVisibilityRecursive(GetZMODEL(), TRUE); }
    void HIDE() { ::setVisibilityRecursive(GetZMODEL(), FALSE); }

    //-----------------------------------------------------------------------------------
    //조성현
    bool m_bDisguise;

    //------------------------------------------------------------------------------------
    //박지호
    //카트 변수들...
    CObjCART* m_pObjCART; //카트 클래서
    CObjCHAR* m_pRideUser; // 2인승 플레이어

    int m_iPetType;
    short m_skCartIDX; //카트 스킬 이펙트 (현재 사용무)
    WORD m_iRideIDX; // 2인승 유저 인덱스

    float m_saveSpeed; //스피트 저장 변수

    BOOL m_bUseCartSkill;
    BOOL m_IsRideUser; // 2인승 탑승유무

    //아로아 여신상태
    BOOL m_IsAroa; //아로아 설정 유무
    BOOL m_IsCartVA; //카트 바이브레이션 (흔들기)

    void ChangeHittedEffect(CObjCHAR* pObj, BOOL bA, int& hitIDX);
    void SetNewCommandAfterSkill_PET(int iSkillNO);
    void Stop_Cart(void);
    void Ride_Cansel_Motion(void);

    void ReleaseRideUser(void);
    void ReleaseRideUser(WORD irideIDX);
    void Set_SitMode(void);

    int ProcCMD_Skill2OBJECT_PET();

    BOOL SetRideUser(WORD irideIDX = 0);

    short& GetCartSKIDX(void) { return m_skCartIDX; }

    BOOL& GetUseCartSkill(void) { return m_bUseCartSkill; }

    //내가 상대의 카트에 탑승 했는지 체크(TRUE: 탑승, FALSE: 아님)
    BOOL& IsRideUser(void) { return m_IsRideUser; }

    //나의 카트에 상대방을 탑승 시켰는지 체크(0: 아님, 숫자: 탑승 시킴)
    WORD GetRideUserIndex(void) { return m_iRideIDX; }

    //아로아 여신 상태설정 함수
    BOOL& SetAroaState(void) { return m_IsAroa; }

    BOOL& SetCartVA(void) { return m_IsCartVA; }

    float& SaveSpeed(void) { return m_saveSpeed; }
    //------------------------------------------------------------------------------------

    /// 최종진 : 아루아 여신 상태일경우의 추가 능력치 계산 함수
    virtual void Calc_AruaAddAbility();
};

///
///	MOB class inherited from COjbCHAR
///

class CObjMOB: public CObjCHAR {
protected:
    short m_nQuestIDX;

private:
    int m_iMobAniSkill;
    DWORD m_dwNextShoutTime; ///< earliest game time this monster may shout again (PlayStopSound)

public:
    static DWORD m_dwCreateOrder;

    CObjMOB();
    virtual ~CObjMOB();

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CGameObj virtual functions
    /// <

    /*override*/ virtual int Get_TYPE() { return OBJ_MOB; }
    /*override*/ char* Get_NAME() { return (char*)NPC_NAME(m_nCharIdx); }

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CAI_OBJ virtual functions
    /// <

    /*override*/ virtual void Say_MESSAGE(char* szMessage);
    /*override*/ virtual bool Change_CHAR(int nCharIDX);
    /*override*/ virtual bool Create_PET(int nCharIDX);
    /*override*/ virtual void Run_AWAY(int iDistance);

    /*override*/ virtual int Get_LEVEL() { return NPC_LEVEL(m_nCharIdx); }
    /*override*/ virtual int Get_DEF() { return NPC_DEF(m_nCharIdx); }
    /*override*/ virtual int Get_RES() { return NPC_RES(m_nCharIdx); }
    /*override*/ virtual int Get_CHARM() { return 0; }
    /*override*/ virtual int Get_AVOID() { return NPC_AVOID(m_nCharIdx); }
    /*override*/ virtual int Get_SENSE() { return Get_LEVEL(); } // LEVEL로 대체 !
    /*override*/ virtual int Get_GiveEXP() { return NPC_GIVE_EXP(m_nCharIdx); }
    /*override*/ virtual void Add_EXP(short nExp) { ; /* nop */ }
    /*override*/ virtual int Get_CRITICAL() { return (int)(this->Get_LEVEL() * 0.8); }

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CObjAI virtual functions
    /// <

    /*override*/ int Def_AttackRange() { return NPC_ATK_RANGE(m_nCharIdx); }

    /*override*/ int GetANI_Stop() { return MOB_ANI_STOP; }
    /*override*/ int GetANI_Move() { return (m_bRunMODE) ? MOB_ANI_RUN : MOB_ANI_MOVE; }
    /*override*/ int GetANI_Attack() { return MOB_ANI_ATTACK; }
    /*override*/ int GetANI_Die() {
        if (m_bStopDead)
            return MOB_ANI_STOP;
        return MOB_ANI_DIE;
    }
    /*override*/ int GetANI_Hit() { return MOB_ANI_HIT; }
    /*override*/ int GetANI_Casting() { return m_iMobAniSkill; } /// 캐스팅동작
    /*override*/ int GetANI_CastingRepeat() {
        return m_iMobAniSkill;
    } /// 루프동작은 캐스팅동작으로 사용..
    /*override*/ int GetANI_Skill() { return m_iMobAniSkill + 1; }

    /*override*/ int Get_MP() { return 32767; }
    /*override*/ int Get_R_WEAPON() { return NPC_R_WEAPON(m_nCharIdx); }
    /*override*/ int Get_L_WEAPON() { return 0; }
    /*override*/ virtual void RecoverHPnMP(short nRecoverMODE){};

    /// 최대 생명력
    void Set_MaxHP(int iMaxHP) { m_iMaxHP = iMaxHP; }
    /*override*/ int Get_MaxHP() { return m_iMaxHP; }
    /// 최대 마나
    /*override*/ int Get_MaxMP() { return 100; }

    /*override*/ int Get_AttackRange();

    /*override*/ void Do_StopAI(void) { g_AI_LIST.AI_Stop(NPC_AI_TYPE(m_nCharIdx), this); }
    /*override*/ void Do_AttackMoveAI(CObjCHAR* pTarget) {
        g_AI_LIST.AI_AttackMove(NPC_AI_TYPE(m_nCharIdx), this, pTarget);
    }
    /*override*/ void Do_DamagedAI(CObjCHAR* pTarget, int iDamage) {
        if (!(CMD_BIT_INT & this->Get_COMMAND()))
            g_AI_LIST.AI_Damaged(NPC_AI_TYPE(m_nCharIdx), this, pTarget, iDamage);
    }
    /*override*/ void Do_KillAI(CObjCHAR* pTarget, int iDamage) {
        g_AI_LIST.AI_Kill(NPC_AI_TYPE(m_nCharIdx), this, pTarget, iDamage);
    }
    /*override*/ void Do_DeadAI(CObjCHAR* pTarget, int iDamage) {
        g_AI_LIST.AI_Dead(NPC_AI_TYPE(m_nCharIdx), this, pTarget, iDamage);
    }

    /*override*/ virtual void Do_DeadEvent(CObjCHAR* pAtk);

    /*override*/ virtual float Get_fAttackSPEED() {
        int iR = GetOri_ATKSPEED() + m_EndurancePack.GetStateValue(ING_INC_ATK_SPD)
            - m_EndurancePack.GetStateValue(ING_DEC_ATK_SPD);
        return iR / 100.0f;
    }

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CObjCHAR virtual functions
    /// <

    /*override*/ bool Check_EVENT(CGameOBJ* pSourOBJ, short nEventIDX);

    /*override*/ bool IsFemale() { return false; }
    /*override*/ short IsMagicDAMAGE() { return NPC_IS_MAGIC_DAMAGE(m_nCharIdx); }

    /*override*/ tagMOTION* Get_MOTION(short nActionIdx = MOB_ANI_STOP) {
        return m_pCharMODEL->GetMOTION(nActionIdx);
    }

    /*override*/ short GetOri_ATKSPEED() { return NPC_ATK_SPEED(m_nCharIdx); }

    /// 지속형의 변경수치 적용을 위해서 현재 적용되어있는 능력수치( 패시브 스킬 포함 )
    virtual int Get_DefaultAbilityValue(int iType);

    /// <
    /// < End
    //////////////////////////////////////////////////////////////////////////////////////////

    bool Create(short nCharIdx, const D3DVECTOR& Position, short nQuestIDX, bool bRunMODE);

    void SetMobAniSkill(int iMobAniSkill = MOB_ANI_CASTION01) { m_iMobAniSkill = iMobAniSkill; }

    //------------------------------------------------------------------------------------------------
    /// 몬스터 정지시 사운드 출력..
    //------------------------------------------------------------------------------------------------
    void PlayStopSound();

    virtual int Proc();
};

///
///	Npc class inherited from COjbMOB
///

class CObjNPC: public CObjMOB {
private:
    int m_iEventSTATUS;

public:
    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CGameObj virtual functions
    /// <

    CObjNPC();

    virtual int Get_TYPE() { return OBJ_NPC; }
    virtual int Proc();
    /// <
    /// < end
    //////////////////////////////////////////////////////////////////////////////////////////

    void SetEventValue(int iEventValue);
    int GetEventValue();

    //-------------------------------------------------------------------------------------------------
    // 05.05.19 icarus:: 와우 스타일의 NPC 퀘스트 노출 작업...
public:
    // 서버에서 npc 추가 패킷을 받고 생성시 기본값 -1,
    // -1 = not evaluated yet; 0 = none; 1 = quest available; 3 = ready to turn in.
    // Evaluated in Proc() from the NPC's conversation quest options; drawn by
    // CNameBox::DrawNpcName (QUEST_EMOTICON_* sprites).
    short m_nQuestSignal;
    DWORD m_dwQuestSignalTIME;
    //	int				Proc (void);
};

class CObjCART;
///
///	Avata class
///

class CObjAVT: public CObjCHAR {
protected:
    CCharMODEL m_CharMODEL;

    /// 캐릭터 표정
    int m_iExpression;

    /// 캐릭터 파츠
    union {
        tagPartITEM m_sPartItemIDX[MAX_BODY_PART];
        // short	m_nPartItemIDX[ MAX_BODY_PART ];
        struct {
            // 순서는 t_CharPART에 따라서...
            tagPartITEM m_sFaceIDX; // short m_nFaceIDX;
            tagPartITEM m_sHairIDX; // short m_nHairIDX;
            tagPartITEM m_sHelmetIDX; // short m_nHelmetIDX;

            tagPartITEM m_sArmorIDX; // short m_nArmorIDX;
            tagPartITEM m_sGauntletIDX; // short m_nGauntletIDX;
            tagPartITEM m_sBootsIDX; // short m_nBootsIDX;

            tagPartITEM m_sGoggleIDX; // short m_nGoggleIDX;
            tagPartITEM m_sKnapsackIDX; // short m_nKnapsackIDX;

            tagPartITEM m_sRWeaponIDX; // short m_nRWeaponIDX;
            tagPartITEM m_sLWeaponIDX; // short m_nLWeaponIDX;
        };
    };

protected:
    std::string m_Name;
    int m_iLevel;

    DWORD m_dwSitTIME;
    short m_nPsvAtkSPEED;

    /// 교환할 무기가 세팅되면.. 모션이 끝난후에 바꾼다..
    int m_iDoChangeWeaponR;
    int m_iDoChangeWeaponL;
    bool m_bUpdateMotion;

    /// 현재 사용중인 총알 데이터..
    tagShotDATA m_ShotData[MAX_SHOT_TYPE];
    int m_iCon;
    int m_iRecoverHP;
    int m_iRecoverMP;

    ///아이템 소지 무게비율:
    BYTE m_btWeightRate;

    /// 스테미나
    short m_nStamina;

public:
    CObjAVT();
    virtual ~CObjAVT();

    void SetShotData(int i, int iItemNo);

    void Set_CON(int iCon) { m_iCon = iCon; }
    void Set_AddRecoverHP(int iRecoverHP) { m_iRecoverHP = iRecoverHP; }
    void Set_AddRecoverMP(int iRecoverMP) { m_iRecoverMP = iRecoverMP; }
    
public:
    /// 캐릭터 표정
    void SetCharExpression(int iFaceNo) { m_iExpression = iFaceNo; }
    int GetCharExpression() { return m_iExpression; }

    /// 교환할 무기가 세팅되면.. 모션이 끝난후에 바꾼다..
    void SetChangeWeaponR(int iWeaponNO) { m_iDoChangeWeaponR = iWeaponNO; }
    void SetChangeWeaponL(int iWeaponNO) { m_iDoChangeWeaponL = iWeaponNO; }
    int GetChangeWeaponR() { return m_iDoChangeWeaponR; }
    int GetChangeWeaponL() { return m_iDoChangeWeaponL; }

    /// 장비 교체시 장비에 걸려있던 속성 해제..
    void ClearRWeaponSkillEffect();
    void ClearLWeaponSkillEffect(bool bAll = false);

    ///
    /// 루프를 돌리는 상태의 경우라도 이 플래그의 상태에따라 모션 리셋( STOP, MOVE... )
    ///
    void SetUpdateMotionFlag(bool bUpdate) { m_bUpdateMotion = bUpdate; }
    bool GetUpdateMotionFlag() { return m_bUpdateMotion; }

    /// >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>
    /// > virtual function of CObjAVT
    /// >

    virtual void Update_SPEED() {
        m_fRunAniSPEED = Cal_RunAniSPEED(this->stats.move_speed);
    }
    /// Virtual function
    virtual void Update(bool bUpdateBONE = false);

    virtual void Set_SEX(BYTE btRace) {
        m_btRace = btRace;
        m_bIsFemale = btRace & 0x01;
        m_CharMODEL.Set_SEX(m_bIsFemale);
    }

    /// >
    /// > end
    /// >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CGameOBJ virtual functions
    /// <

    /*override*/ virtual int Get_TYPE() { return OBJ_AVATAR; }
    char* Get_NAME() { return (char*)m_Name.c_str(); }

    /// <
    /// < end
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CAI_OBJ virtual functions
    /// <

    /*override*/ virtual bool Is_SameTYPE(int ObjTYPE) {
        return (ObjTYPE == OBJ_AVATAR) || (ObjTYPE == OBJ_USER);
    }

    /*override*/ virtual int Get_LEVEL() { return m_iLevel; }
    /*override*/ virtual int Get_DEF() { return 1; }
    /*override*/ virtual int Get_RES() { return 1; }
    /*override*/ virtual int Get_CHARM() { return 1; }
    /*override*/ virtual int Get_AVOID() { return 1; }
    /*override*/ virtual int Get_SENSE() { return 1; }
    /*override*/ virtual int Get_GiveEXP() { return 1; }
    /*override*/ virtual void Add_EXP(short nExp) { ; /* nop */ }
    /*override*/ virtual int Get_CRITICAL() { return 1; }
    /// <
    /// < end
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CObjAI virtual functions
    /// <

    /*override*/ virtual int Get_CON() {
        return m_iCon;
    } // 유저일 경우 return pAVATAR->GetCur_CON();
    /*override*/ virtual int GetAdd_RecoverHP() {
        return m_iRecoverHP;
    } // 유저일 경우 return pAVATAR->m_btRecoverHP;
    /*override*/ virtual int GetAdd_RecoverMP() {
        return m_iRecoverMP;
    } // 유저일 경우 return pAVATAR->m_btRecoverHP;

    /*override*/ virtual short GetPsv_ATKSPEED(float fCurSpeed, short nRightWeaponItemNo) {
        return m_nPsvAtkSPEED;
    }
    /*override*/ int Def_AttackRange() { return WEAPON_ATTACK_RANGE(0); }

    /*override*/ int GetANI_Stop();
    /*override*/ int GetANI_Move();
    /*override*/ int GetANI_Attack();
    /*override*/ int GetANI_Die();
    /*override*/ int GetANI_Hit();
    /*override*/ int GetANI_Casting();
    /*override*/ int GetANI_CastingRepeat();
    /*override*/ int GetANI_Skill();
    /*override*/ int GetANI_Sitting();
    /*override*/ int GetANI_Standing();
    /*override*/ int GetANI_Sit();
    /*override*/ int GetANI_Ride();
    /*override*/ int GetANI_PickITEM();

    //	/*override*/int				Get_R_WEAPON ()			{	return this->m_nRWeaponIDX;
    //}
    //	/*override*/int				Get_L_WEAPON ()			{	return this->m_nLWeaponIDX;
    //}
    /*override*/ int Get_R_WEAPON() { return this->m_sRWeaponIDX.m_nItemNo; }
    /*override*/ int Get_L_WEAPON() { return this->m_sLWeaponIDX.m_nItemNo; }

    /*override*/ int Get_MaxHP() {
        return m_iMaxHP + m_EndurancePack.GetStateValue(ING_INC_MAX_HP);
    }
    /*override*/ int Get_MaxMP() {
        return m_iMaxMP + m_EndurancePack.GetStateValue(ING_INC_MAX_MP);
    }

    bool ToggleRunMODE() override;
    /*override*/ bool ToggleSitMODE();

    ///
    /// Check PET MODE
    /// if mode < 0, this char is normal mode
    /*override*/ virtual int GetPetMode();
    /*override*/ virtual bool CanAttackPetMode();
    /*override*/ virtual void SetCMD_PET_MOVE(const D3DVECTOR& PosTO, BYTE btRunMODE);
    /*override*/ virtual void
    SetCMD_PET_MOVE(WORD wSrvDIST, const D3DVECTOR& PosTO, int iServerTarget);
    /*override*/ virtual void SetCMD_PET_STOP(void);
    /*override*/ virtual void
    SetCMD_PET_ATTACK(int iServerTarget, WORD wSrvDIST, const D3DVECTOR& PosTO);

    /*override*/ virtual void RideCartToggle(bool bRide);

    /// <
    /// < end
    //////////////////////////////////////////////////////////////////////////////////////////

    //////////////////////////////////////////////////////////////////////////////////////////
    /// < Inherited from CObjCHAR virtual functions
    /// <

private:
    /*override*/ HNODE Get_SKELETON() { return g_DATA.Get_SKELETON(this->m_bIsFemale); }

public:
    /*override*/ bool IsFemale() { return m_bIsFemale; }
    /*override*/ short IsMagicDAMAGE() { return WEAPON_IS_MAGIC_DAMAGE(Get_R_WEAPON()); }

    /*override*/ tagMOTION* Get_MOTION(short nActionIdx = AVT_ANI_STOP1);

    /*override*/ short GetOri_ATKSPEED() { return this->stats.attack_speed; }
    virtual int GetOri_MaxHP();

    /*override*/ virtual int Get_BulletNO();

    /// 지속형의 변경수치 적용을 위해서 현재 적용되어있는 능력수치( 패시브 스킬 포함 )
    /*override*/ virtual int Get_DefaultAbilityValue(int iType);

    ///
    /// 내가 누군가에게 링크가 되었는가?
    ///
    /*override*/ virtual bool IsChild() { return ((m_pObjCART == NULL) ? false : true); }

    //----------------------------------------------------------------------------------------------------
    /// CObjCHAR 이 하는일말고 추가적으로 좀 할일이 있다.
    //----------------------------------------------------------------------------------------------------
    /*override*/ int Proc();

    void Set_MaxHP(int iMaxHP) { m_iMaxHP = iMaxHP; }

    short GetPartITEM(short nPartIdx) { return m_sPartItemIDX[nPartIdx].m_nItemNo; }
    void SetPartITEM(short nPartIdx, tagPartITEM& sITEM) { m_sPartItemIDX[nPartIdx] = sITEM; }
    void SetPartITEM(short nPartIdx, tagITEM& sITEM) {
        tagPartITEM sPartITEM;
        sPartITEM.m_nItemNo = sITEM.GetItemNO();
        sPartITEM.m_bHasSocket = sITEM.m_bHasSocket;
        sPartITEM.m_cGrade = sITEM.GetGrade();
        sPartITEM.m_nGEM_OP = sITEM.GetGemNO();
        m_sPartItemIDX[nPartIdx] = sPartITEM;
    }
    void SetPartITEM(short nPartIdx, short nItemNo);
    void SetAvataName(char* szName) { m_Name = szName; }
    void SetAllPARTS(tagPartITEM* pPartItemIDX) {
        ::CopyMemory(m_sPartItemIDX, pPartItemIDX, sizeof(tagPartITEM) * MAX_BODY_PART);
    }
    
    void set_costume(tagPartITEM* part_item) {
        for (int index = BODY_PART_HELMET; index < MAX_BODY_PART; index++) {
            if (!part_item[index].m_nItemNo) {
                continue;
            }
            this->SetPartITEM(index, part_item[index]);
        }
    }

    void SetAllPetPARTS(tagPartITEM* pPetPartItemIDX) {
        ::CopyMemory(m_sPetPartItemIDX, pPetPartItemIDX, sizeof(tagPartITEM) * MAX_RIDING_PART);
    }

    void SetAvtLevel(int iLevel) { m_iLevel = iLevel; }

    bool Create(const D3DVECTOR& Position, BYTE btCharRACE);

    //----------------------------------------------------------------------------------------------------
    /// @brief 재밍, 재련관련 이펙트..
    //----------------------------------------------------------------------------------------------------
    void CreateGemmingEffect();
    void DeleteGemmingEffect();

    //--------------------------------------------------------------------------------------------------------
    // 2005. 06.15 박 지호
    void Set_RareITEM_Glow(void);

    void CreateGradeEffect();
    void DeleteGreadEffect();
    void Process_JOIN_RIDEUSER(void);
    //--------------------------------------------------------------------------------------------------------

    //----------------------------------------------------------------------------------------------------
    /// 현재 좌표(m_PosCUR.x, m_PosCUR.y)의 높이를 리턴
    /// @pReachable 도달 가능한 위치인지의 여부. 이전 프레임의 위치로부터 도달가능하지 않다면, false
    /// 값이 세팅됨.
    /// @return 높이값. 도달 불가능한 위치라면, 가장 높은 오브젝트의 위치를 리턴.
    //----------------------------------------------------------------------------------------------------
    float GetHeight(bool* pReachable = NULL);

    //////////////////////////////////////////////////////////////////////////////////////////
    ///
    /// 개인상점 관련 데이터
    ///
    //////////////////////////////////////////////////////////////////////////////////////////
private:
    bool m_bPersonalStoreMode;
    std::string m_strPersonalStoreTitle;

public:
    void SetPersonalStoreTitle(char* strTitle, int iPersonalStoreType = 0);
    const char* GetPersonalStoreTitle();
    bool IsPersonalStoreMode();

    CObjFIXED* m_pObjPersonalStore;

    //////////////////////////////////////////////////////////////////////////////////////////
    ///
    /// 팻 시스템 관련 데이터..
    ///
    //////////////////////////////////////////////////////////////////////////////////////////

public:
    friend CObjCART;
    /// 팻 파츠..
    /// 물론.. CObjPET 내부에 이 데이터들은 존재한다.. 여기서일단 편의를 위해 관리해준다.

    union {
        tagPartITEM m_sPetPartItemIDX[MAX_RIDING_PART];
        struct {
            tagPartITEM m_sEngineIDX; // short			m_nEngineIDX;
            tagPartITEM m_sBodyIDX; // short			m_nBodyIDX;
            tagPartITEM m_sLegIDX; // short			m_nLegIDX;
            tagPartITEM m_sAbilIDX; // short			m_nAbilIDX;
            tagPartITEM m_sWeaponIDX; // short			m_nWeaponIDX;
        };
    };

    //	int						m_iPetType;
    //	CObjCART*				m_pObjCART;

    CEffect* m_pWeaponJemEffect;

public:
    void SetPetType(int iPetType) { m_iPetType = iPetType; }
    WORD GetPetState();

    bool CreateCartFromMyData(bool bShowEffect = false);
    bool CreateCart(unsigned int iPetType,
        int iEnginePart,
        int iBodyPart,
        int iLegPart,
        int iAbilIPart,
        int iWeaponPart = 0);
    void DeleteCart(bool bShowEffect = false);

    void SetPetParts(unsigned int iPetPartIDX, unsigned int iItemIDX, bool bJustInfo = true);
    void UpdatePet();

    void SetWeightRate(BYTE btWeightRate);
    BYTE GetWeightRate();
    //////////////////////////////////////////////////////////////////////////////////////////
    //////////////////////////////////////////////////////////////////////////////////////////

    //----------------------------------------------------------------------------------------------------
    /// @brief 팻모드 상태일때는 팻의 좌표를 리턴하고, 일반적일때는 내 좌표를 리턴함
    //----------------------------------------------------------------------------------------------------
    const D3DVECTOR& GetWorldPos();

    //----------------------------------------------------------------------------------------------------
    /// @brief 모델에 등록된 renderUnit외의것들에 대한 충돌판정.. (아바타일경우만)
    //----------------------------------------------------------------------------------------------------
    bool IsIntersectAccessory(float& fCurDistance);

    virtual short GetStamina();
    void SetStamina(short nStamina);

    //--------------------------------------------------------------------------------------
    /// 아바타의 스페셜한 상태
    //--------------------------------------------------------------------------------------
private:
    DWORD m_dwSubFLAG;

public:
    DWORD GetSpecialStateFLAG() { return m_dwSubFLAG; }
    void ChangeSpecialState(DWORD dwSubFLAG);

    //----------------------------------------------------------------------------------------------------
    /// @brief 클릭할수 있는 객체인가?
    //----------------------------------------------------------------------------------------------------
    virtual bool CanClickable();
};

//-------------------------------------------------------------------------------------------------

///////////////////////////////////////////////////////////////////////////////////////////
// 2005. 6. 20	박 지호
//
// 여신소환 연출 클래스
///////////////////////////////////////////////////////////////////////////////////////////

using namespace std;

typedef enum {
    GOD_NONE = 0,
    GOD_APPEAR_PARTCLE,
    GOD_APPEAR_GODDESS,
    GOD_SPRITE_EFFECT,
    GOD_END_EFFECT,
    MAX_GOD_EFFECT

} GOD_STATE;

typedef struct _tagGODDESSSTR {

    BOOL bEnable; // GOD SetUp 상태
    GOD_STATE god_State; // GOD 행동상태

    HNODE hGoddess;
    HNODE hSprite;

    WORD idxMaster; //연결될 캐릭터 오브젝트
    DWORD sTick, eTick; //출력에 관한 틱
    D3DXVECTOR3 cpos; //출력될 위치

    CObjMOB* pGODModel;
    CObjMOB* pSprModel;

    CEffect* pEffect[2];
    HNODE hParticle[2];

    float frame; //프레임

    float fviewGODD; //비지블
    float fviewSpr;

    void Init(void) {
        bEnable = FALSE;
        god_State = GOD_NONE;

        pGODModel = NULL;
        pSprModel = NULL;

        hGoddess = NULL;
        hSprite = NULL;

        for (int i = 0; i < 2; i++) {
            pEffect[i] = NULL;
            hParticle[i] = NULL;
        }

        idxMaster = 0;
        frame = 0;
        fviewGODD = 0;
        fviewSpr = 0;

        cpos = D3DXVECTOR3(0, 0, 0);

        sTick = eTick = 0;
    }

} GODDESSSTR, *LPGODDESSSTR;

typedef map<WORD, GODDESSSTR>::iterator GODLIST;
class CGoddessMgr {

    BOOL m_IsUse;
    DWORD m_Count;
    map<WORD, GODDESSSTR> m_list;

    DWORD m_dwAvata; //아바타 자신의 On/Off
    BOOL m_IsAvata;

public:
    CGoddessMgr();
    ~CGoddessMgr();

    BOOL Init(void);
    void Release(void);
    void Release_List(GODDESSSTR* pGDS);
    BOOL Permission_Country(void);

    BOOL Register_God_And_Sprite(void);
    BOOL Register_RenderObj(GODDESSSTR& gds);
    BOOL SetProcess(DWORD bonOff, WORD idx, BOOL bPrograss = FALSE);

    void Set_GDSData(GODDESSSTR& gds, BOOL bonOff, BOOL bPrograss);
    void Update(void);
    int ProcessVisible(float& fv, float fseq);

    BOOL& IsAvataAroa(void) { return m_IsAvata; }
    BOOL& IsGetUse(void) { return m_IsUse; }
    DWORD IsAvataState(void) { return m_dwAvata; }
};

extern CGoddessMgr goddessMgr;
