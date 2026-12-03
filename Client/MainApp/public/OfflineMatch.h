#pragma once
#include "Client_Defines.h"
#include "Engine_Defines.h"     // BEGIN/END, _float3, _fvector (다른 헤더는 RenderObject.h 를 통해 받는다)

/* 싱글플레이 적 AI 탱크 수 (빨강). 탱크 인덱스 1 ~ 이 값 */
#define OFFLINE_AI_TANK_COUNT   1

BEGIN(Client)

class CTank;
class CTerrain;

/*===========================================================================
    COfflineMatch : 싱글플레이용 '로컬 서버'

    멀티플레이에서 서버(Server/GameServer/Room.cpp)가 하던 게임 규칙을 클라 안에서 돌린다.
      - 포탄 비행과 판정  : 속도 150, 중력 6.8, 적 탱크 반경 5 / 지형 (Detect_Bullet_*)
      - 피격·파괴         : 한 발 25, HP 100 → 4발에 파괴 (Tank::Damage)
      - 점령              : 원점 반경 300 안의 탱크 수 × 초당 100/180, 100 이면 승리 (UpdateCaptureGauge. 서버는 초당 1/3)
      - 에어드롭          : 구역(1~9)에 폭탄 12개, 초속 50 낙하, 팀 구분 없이 반경 5 (CreateBomb, Detect_Bomb_*)
      - 승패 뒤 초기화    : 서버는 3초 뒤 ResetRoom. 여기선 5초 뒤 게이지와 적을 되돌린다
    결과는 서버 패킷 대신 ClientPacketHandler::Apply_* 와 CBulletPath::Spawn_* 로 바로 화면에 낸다.
    → 같은 순간에 같은 함수가 불리므로 싱글과 멀티의 연출·UI·HP 처리가 같다.

    적 탱크(AI)는 PhysX 차량이 아니다(물리 엔진이 탱크 1대만 굴린다).
    멀티의 '남의 탱크'처럼 Set_OtherPlayerState 로 위치·포탑을 넣고, 지형 높이와 기울기에 붙인다.
    AI: 점령 구역으로 이동 → 구역 안에서 배회, 플레이어가 사거리 안이면 포탑을 돌리고 탄도 계산해서 사격

    탱크 인덱스: 0 = 플레이어(파랑), 1..N = AI(빨강)
===========================================================================*/
class COfflineMatch final
{
public:
    static COfflineMatch* Get_Instance();

    void Begin(int iAICount);           // MainApp 이 오프라인 탱크를 다 만든 뒤 한 번
    void Tick(float fTimeDelta);        // MainApp::Update 에서 매 프레임 (오브젝트 Tick 뒤, LateTick 앞)
    bool Is_Active() const { return m_isActive; }

    /* 플레이어 쪽에서 부르는 것 (멀티에서는 이 자리에서 패킷을 보낸다) */
    void Add_Bullet(int iOwnerTank, _fvector vPos, _fvector vDir);   // C_SHOT
    void Request_AirDrop(int iOwnerTank, int iArea);                  // C_AIRDROP
    void On_PlayerRespawn();                                          // C_RESPAWN_TANK

private:
    COfflineMatch() = default;

    struct TANKSTATE
    {
        bool    isBlue = true;
        bool    isAI = false;
        int     iHP = 100;
        bool    isSpawned = true;
        float   fRespawnTimer = 0.f;

        /* AI 만 쓴다 */
        _float3 vPos = { 0.f, 0.f, 0.f };   // 지면 기준 위치 (y 는 매 프레임 지형에서 다시 구함)
        float   fYaw = 0.f;                 // 차체 방향 (도, atan2(x, z))
        float   fSpeed = 0.f;
        _float2 vGoal = { 0.f, 0.f };
        float   fThinkTimer = 0.f;
        float   fTurretYaw = 0.f;           // 포탑 월드 방향 (도)
        float   fPosin = 0.f;               // 포신 (도, 아래가 +)
        float   fFireTimer = 0.f;
    };

    struct PROJECTILE
    {
        _float3 vPos;
        _float3 vVel;
        int     iOwner = 0;
        bool    isBlue = true;
        bool    isBomb = false;             // 폭탄은 팀 구분 없이 맞는다
        bool    isDead = false;
    };

    /* 규칙 */
    void Update_Projectiles(float fTimeDelta);
    void Update_Capture(float fTimeDelta);
    void Update_Respawn(float fTimeDelta);
    void Damage_Tank(int iTarget, int iShooter);
    void On_TeamWin(bool isBlueWinner);
    void Reset_Round();

    /* AI */
    void Update_AI(int iTank, float fTimeDelta);
    void Pick_Goal(int iTank);
    void Push_AIState(int iTank);
    void Spawn_AI(int iTank, int iRespawnSlot);
    bool Solve_Elevation(float fHorizontal, float fHeight, float& fOutRadian) const;

    /* 도움 */
    CTank*      Get_Tank(int iTank) const;
    _vector     Get_TankPos(int iTank) const;
    bool        Is_Alive(int iTank) const;
    float       Ground(float x, float z) const;
    float       Rand01();

private:
    bool                    m_isActive = false;
    std::vector<TANKSTATE>  m_Tanks;
    std::vector<PROJECTILE> m_Projectiles;
    CTerrain*               m_pTerrain = nullptr;

    float   m_fBlueGauge = 0.f;
    float   m_fRedGauge = 0.f;
    int     m_iLastSentBlue = 0;
    int     m_iLastSentRed = 0;
    bool    m_isRoundOver = false;
    float   m_fRoundOverTimer = 0.f;

    float   m_fRideHeight = 0.9f;           // 탱크 원점이 지면에서 얼마나 떠 있나. 플레이어 탱크에서 재서 맞춘다
    float   m_fTankScale = 1.f;             // 플레이어 탱크 월드 행렬의 스케일 (AI 행렬도 같게)
    unsigned int m_iSeed = 20261202u;

    /* 서버와 같은 값 (Room.h, Normal_Potan.h, AirDrop_Bomb.h, Tank.cpp) */
    static constexpr float  BULLET_SPEED = 150.f;
    static constexpr float  GRAVITY = 6.8f;
    static constexpr float  BOMB_SPEED = 50.f;
    static constexpr float  HIT_RADIUS = 5.f;
    static constexpr int    DAMAGE = 25;
    static constexpr float  CAPTURE_RADIUS = 300.f;
    /* 서버는 100/300 (탱크 1대가 5분 서 있어야 승리). 싱글은 너무 길어서 90초로 줄였다 (12/2) */
    static constexpr float  GAUGE_PER_TANK_PER_SEC = 100.f / 180.f;

    /* AI 튜닝 */
    static constexpr float  AI_MAX_SPEED = 9.f;         // m/s
    static constexpr float  AI_TURN_RATE = 45.f;        // 도/초 (차체)
    static constexpr float  AI_TURRET_RATE = 30.f;      // 도/초 (포탑)
    static constexpr float  AI_FIRE_RANGE = 320.f;
    static constexpr float  AI_DETECT_RANGE = 250.f;    // 이 안이면 플레이어를 쫓아 돌아 들어간다
    static constexpr float  AI_FIRE_INTERVAL = 8.f;     // 재장전 8~11초 (12/2: 4~6초는 너무 어려웠다. 플레이어는 3초)
    static constexpr float  AI_FIRST_SHOT_DELAY = 5.f;  // 스폰 뒤 첫 발까지 5~7초
    static constexpr float  AI_RESPAWN_SEC = 8.f;
};

END
