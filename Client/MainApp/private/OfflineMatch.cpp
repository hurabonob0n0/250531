#include "Client_pch.h"
#include "OfflineMatch.h"
#include "GameInstance.h"
#include "Tank.h"
#include "Terrain.h"
#include "BulletPath.h"
#include "ClientPacketHandler.h"
#include "Network_Manager.h"
#include "UI_VICTORY.h"
#include "UI_DEFEAT.h"

namespace
{
    /* 처음 스폰 위치. 플레이어(10, 10)에서 약 400m - 사거리(320) 밖에서 시작해서 드론으로 먼저 찾을 수 있게 */
    const _float2 AI_START_POS[] = { { -153.f, 369.f }, { 153.f, 369.f }, { 369.f, 153.f }, { -369.f, 153.f } };

    /* 리스폰 후보 = 맵 가장자리 RESPAWNPOS 1~4 (z 가 + 쪽). 점령 구역까지 다시 달려와야 한다 */
    const _float2 AI_RESPAWN_POS[] = { { 369.f, 153.f }, { 153.f, 369.f }, { -153.f, 369.f }, { -369.f, 153.f } };

    float Wrap180(float fDeg)
    {
        while (fDeg > 180.f)  fDeg -= 360.f;
        while (fDeg < -180.f) fDeg += 360.f;
        return fDeg;
    }

    /* fFrom 을 fTo 쪽으로 최대 fMaxStep 만큼 (각도, 짧은 쪽) */
    float RotateToward(float fFrom, float fTo, float fMaxStep)
    {
        const float fDiff = Wrap180(fTo - fFrom);
        if (fabsf(fDiff) <= fMaxStep)
            return fTo;
        return fFrom + (fDiff > 0.f ? fMaxStep : -fMaxStep);
    }

    float YawDeg(float dx, float dz) { return XMConvertToDegrees(atan2f(dx, dz)); }

    /* 프로젝트가 C++14 라 std::clamp(C++17) 가 없다 */
    float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
}

COfflineMatch* COfflineMatch::Get_Instance()
{
    static COfflineMatch s_Instance;
    return &s_Instance;
}

#pragma region 시작

void COfflineMatch::Begin(int iAICount)
{
    m_pTerrain = dynamic_cast<CTerrain*>(CGameInstance::Get_Instance()->GetGameObject("Terrain", 0));

    m_Tanks.clear();
    m_Tanks.resize(size_t(1 + iAICount));
    m_Tanks[0].isBlue = true;                   // 플레이어
    m_Tanks[0].isAI = false;

    for (int i = 1; i <= iAICount; ++i)
    {
        m_Tanks[i].isBlue = false;
        m_Tanks[i].isAI = true;
        Spawn_AI(i, -1);
    }

    m_Projectiles.clear();
    m_fBlueGauge = m_fRedGauge = 0.f;
    m_iLastSentBlue = m_iLastSentRed = 0;
    m_isRoundOver = false;
    m_isActive = true;

    ClientPacketHandler::Apply_Capture(0, 0);
}

void COfflineMatch::Spawn_AI(int iTank, int iRespawnSlot)
{
    TANKSTATE& T = m_Tanks[iTank];

    const _float2 vStart = (iRespawnSlot < 0)
        ? AI_START_POS[(iTank - 1) % _countof(AI_START_POS)]
        : AI_RESPAWN_POS[iRespawnSlot % _countof(AI_RESPAWN_POS)];

    T.vPos = _float3(vStart.x, Ground(vStart.x, vStart.y), vStart.y);
    T.fYaw = YawDeg(-vStart.x, -vStart.y);      // 맵 중앙(점령 구역)을 보고 시작
    T.fTurretYaw = T.fYaw;
    T.fPosin = 0.f;
    T.fSpeed = 0.f;
    T.iHP = 100;
    T.isSpawned = true;
    T.fRespawnTimer = 0.f;
    T.fFireTimer = AI_FIRST_SHOT_DELAY + Rand01() * 2.f;   // 보자마자 쏘지 않게
    T.fThinkTimer = 0.f;

    if (CTank* pTank = Get_Tank(iTank))
        pTank->set_Spawn(true);

    Pick_Goal(iTank);
    Push_AIState(iTank);
}

#pragma endregion

#pragma region 매 프레임

void COfflineMatch::Tick(float fTimeDelta)
{
    if (!m_isActive)
        return;

    const float dt = min(fTimeDelta, 0.1f);     // 창을 끌거나 멈췄다 돌아온 프레임에 포탄이 순간이동하지 않게

    /* 플레이어 탱크에서 '원점이 지면에서 얼마나 떠 있나'와 스케일을 재서 AI 행렬에 쓴다.
       PhysX 차체 원점이 어디인지 하드코딩하지 않으려는 것. 공중에 있을 때 값은 버린다 */
    if (Is_Alive(0))
    {
        const _matrix World = Get_Tank(0)->Get_WorldMatrix();
        const float fScale = XMVectorGetX(XMVector3Length(World.r[0]));
        if (fScale > 1e-4f)
            m_fTankScale = fScale;

        const _vector vPos = World.r[3];
        const float fAbove = XMVectorGetY(vPos) - Ground(XMVectorGetX(vPos), XMVectorGetZ(vPos));
        if (fAbove > -1.f && fAbove < 4.f)
            m_fRideHeight += (fAbove - m_fRideHeight) * min(1.f, dt * 0.5f);
    }

    Update_Respawn(dt);

    for (int i = 1; i < (int)m_Tanks.size(); ++i)
    {
        if (!m_Tanks[i].isSpawned)
            continue;
        Update_AI(i, dt);
        Push_AIState(i);
    }

    Update_Projectiles(dt);

    if (m_isRoundOver)
    {
        m_fRoundOverTimer += dt;
        if (m_fRoundOverTimer >= 5.f)
            Reset_Round();
    }
    else
        Update_Capture(dt);
}

#pragma endregion

#pragma region 포탄 / 폭탄 (Room::Detect_Bullet_*, Detect_Bomb_*)

void COfflineMatch::Add_Bullet(int iOwnerTank, _fvector vPos, _fvector vDir)
{
    if (!m_isActive || iOwnerTank < 0 || iOwnerTank >= (int)m_Tanks.size())
        return;

    PROJECTILE P;
    XMStoreFloat3(&P.vPos, vPos);
    XMStoreFloat3(&P.vVel, XMVector3Normalize(vDir) * BULLET_SPEED);
    P.iOwner = iOwnerTank;
    P.isBlue = m_Tanks[iOwnerTank].isBlue;
    m_Projectiles.push_back(P);
}

void COfflineMatch::Request_AirDrop(int iOwnerTank, int iArea)
{
    if (!m_isActive || iArea < 1 || iArea > 9)
        return;

    /* Room::CreateBomb 과 같은 배치: 구역을 3x3 으로 나누고, 두 줄 × 6개, 고도 200 ~ 300 (x 에 따라) */
    const float fMinX = -500.f + 333.f * float((iArea - 1) % 3);
    const float fMinZ = -500.f + 333.f * float((iArea - 1) / 3);
    const float fMaxX = fMinX + 333.f;
    const float fMaxZ = fMinZ + 333.f;

    const float PAD = 10.f, Z_OFFSET = 40.f, BASE_ALT = 200.f, RAMP_ALT = 100.f;
    const float fLeftX = fMinX + PAD, fRightX = fMaxX - PAD;
    const float fCenterZ = (fMinZ + fMaxZ) * 0.5f;

    for (int iLine = 0; iLine < 2; ++iLine)
    {
        const float zLine = fCenterZ + (iLine == 0 ? -Z_OFFSET : Z_OFFSET);
        for (int i = 0; i < 6; ++i)
        {
            const float x = fLeftX + (fRightX - fLeftX) * (float(i) / 5.f);
            const float tGlobal = Clampf((x + 500.f) / 1000.f, 0.f, 1.f);

            PROJECTILE B;
            B.vPos = _float3(x, BASE_ALT + RAMP_ALT * tGlobal, zLine);
            B.vVel = _float3(0.f, -BOMB_SPEED, 0.f);
            B.iOwner = iOwnerTank;
            B.isBlue = m_Tanks[iOwnerTank].isBlue;
            B.isBomb = true;
            m_Projectiles.push_back(B);
        }
    }

    ClientPacketHandler::Apply_AirDrop(static_cast<uint8>(iArea));
}

void COfflineMatch::Update_Projectiles(float fTimeDelta)
{
    /* 서버는 60Hz 고정이다. 프레임이 느리면 한 번에 크게 움직여 탱크(반경 5)를 뚫고 지나갈 수 있으니 쪼갠다 */
    const int   iSteps = max(1, (int)ceilf(fTimeDelta * 60.f));
    const float h = fTimeDelta / iSteps;

    for (PROJECTILE& P : m_Projectiles)
    {
        for (int s = 0; s < iSteps && !P.isDead; ++s)
        {
            if (!P.isBomb)
                P.vVel.y -= GRAVITY * h;
            P.vPos.x += P.vVel.x * h;
            P.vPos.y += P.vVel.y * h;
            P.vPos.z += P.vVel.z * h;

            if (fabsf(P.vPos.x) > 1900.f || fabsf(P.vPos.z) > 1900.f)
            {
                P.isDead = true;                // 맵 밖 - 아무 일도 없이 사라진다 (Normal_Potan 과 같음)
                break;
            }

            const _vector vP = XMLoadFloat3(&P.vPos);

            /* 탱크: 포탄은 적 팀만, 폭탄은 누구든 (서버와 같음) */
            for (int t = 0; t < (int)m_Tanks.size(); ++t)
            {
                if (!Is_Alive(t))
                    continue;
                if (!P.isBomb && m_Tanks[t].isBlue == P.isBlue)
                    continue;
                if (XMVectorGetX(XMVector3LengthSq(vP - Get_TankPos(t))) > HIT_RADIUS * HIT_RADIUS)
                    continue;

                CBulletPath::Spawn_Explosion(vP);
                P.isDead = true;
                Damage_Tank(t, P.iOwner);
                break;
            }
            if (P.isDead)
                break;

            /* 지형 */
            const float fGround = Ground(P.vPos.x, P.vPos.z);
            if (P.vPos.y <= fGround)
            {
                CBulletPath::Spawn_Explosion(XMVectorSet(P.vPos.x, fGround, P.vPos.z, 1.f));
                P.isDead = true;
            }
        }
    }

    m_Projectiles.erase(std::remove_if(m_Projectiles.begin(), m_Projectiles.end(),
        [](const PROJECTILE& P) { return P.isDead; }), m_Projectiles.end());
}

void COfflineMatch::Damage_Tank(int iTarget, int iShooter)
{
    TANKSTATE& T = m_Tanks[iTarget];
    T.iHP = max(0, T.iHP - DAMAGE);

    const int iMe = Network_Manager::GetInstance()->GetMyTankIndex();

    if (iTarget == iMe)
        ClientPacketHandler::Apply_TankDamaged();       // HP -25, 화면 흔들림 (S_TANK_DAMAGED)
    else if (iShooter == iMe)
        ClientPacketHandler::Apply_TankHit();           // 명중 표시 (S_TANK_HIT)

    if (T.iHP > 0)
        return;

    T.isSpawned = false;
    T.fRespawnTimer = 0.f;

    if (iTarget == iMe)
    {
        ClientPacketHandler::Apply_TankDead(static_cast<uint8>(iTarget));   // 리스폰 선택 UI (S_TANK_DEAD)
    }
    else
    {
        /* AI 파괴: 큰 폭발 두 번 + 탱크 숨김 (CTank::LateTick 이 _isSpawn 이 꺼진 남의 탱크를 그리지 않는다) */
        const _vector vPos = Get_TankPos(iTarget);
        CBulletPath::Spawn_Explosion(vPos + XMVectorSet(0.f, 1.5f, 0.f, 0.f));
        CBulletPath::Spawn_Explosion(vPos + XMVectorSet(1.5f, 2.5f, -1.f, 0.f));
        if (CTank* pTank = Get_Tank(iTarget))
            pTank->set_Spawn(false);

        if (iShooter == iMe)
            ClientPacketHandler::Apply_TankKill();      // 킬 표시 + 소리 (S_TANK_KILL)
    }
}

#pragma endregion

#pragma region 점령 / 승패 / 리스폰 (Room::UpdateCaptureGauge, OnTeamWin, ResetRoom)

void COfflineMatch::Update_Capture(float fTimeDelta)
{
    int iBlue = 0, iRed = 0;
    for (int t = 0; t < (int)m_Tanks.size(); ++t)
    {
        if (!Is_Alive(t))
            continue;
        const _vector vPos = Get_TankPos(t);
        const float x = XMVectorGetX(vPos), z = XMVectorGetZ(vPos);
        if (x * x + z * z > CAPTURE_RADIUS * CAPTURE_RADIUS)
            continue;
        (m_Tanks[t].isBlue ? iBlue : iRed)++;
    }

    m_fBlueGauge += iBlue * GAUGE_PER_TANK_PER_SEC * fTimeDelta;
    m_fRedGauge += iRed * GAUGE_PER_TANK_PER_SEC * fTimeDelta;

    /* 서버처럼 정수가 올라갈 때만 알린다 */
    const int iBlueInt = (int)m_fBlueGauge, iRedInt = (int)m_fRedGauge;
    if (iBlueInt > m_iLastSentBlue || iRedInt > m_iLastSentRed)
    {
        m_iLastSentBlue = iBlueInt;
        m_iLastSentRed = iRedInt;
        ClientPacketHandler::Apply_Capture(static_cast<uint8>(min(iBlueInt, 100)), static_cast<uint8>(min(iRedInt, 100)));
    }

    if (m_fBlueGauge >= 100.f)
        On_TeamWin(true);
    else if (m_fRedGauge >= 100.f)
        On_TeamWin(false);
}

void COfflineMatch::On_TeamWin(bool isBlueWinner)
{
    m_isRoundOver = true;
    m_fRoundOverTimer = 0.f;
    ClientPacketHandler::Apply_GameResult(m_Tanks[0].isBlue == isBlueWinner);
}

void COfflineMatch::Reset_Round()
{
    m_isRoundOver = false;
    m_fBlueGauge = m_fRedGauge = 0.f;
    m_iLastSentBlue = m_iLastSentRed = 0;
    ClientPacketHandler::Apply_Capture(0, 0);

    CGameInstance* pGameInstance = CGameInstance::Get_Instance();
    if (auto* pUI = dynamic_cast<CUI_VICTORY*>(pGameInstance->GetGameObject("UI", UI_VICTORY)))
        pUI->set_render_off();
    if (auto* pUI = dynamic_cast<CUI_DEFEAT*>(pGameInstance->GetGameObject("UI", UI_DEFEAT)))
        pUI->set_render_off();

    for (int i = 1; i < (int)m_Tanks.size(); ++i)
        Spawn_AI(i, -1);

    if (Is_Alive(0))
    {
        m_Tanks[0].iHP = 100;
        Network_Manager::GetInstance()->ReSpawn();
    }
}

void COfflineMatch::Update_Respawn(float fTimeDelta)
{
    for (int i = 1; i < (int)m_Tanks.size(); ++i)
    {
        TANKSTATE& T = m_Tanks[i];
        if (T.isSpawned)
            continue;
        T.fRespawnTimer += fTimeDelta;
        if (T.fRespawnTimer >= AI_RESPAWN_SEC)
            Spawn_AI(i, int(Rand01() * 4.f) % 4);
    }
    /* 플레이어 리스폰은 CTank::setRespawn 의 원래 흐름(5초 + 위치 선택) → On_PlayerRespawn */
}

void COfflineMatch::On_PlayerRespawn()
{
    if (m_Tanks.empty())
        return;
    m_Tanks[0].iHP = 100;
    m_Tanks[0].isSpawned = true;
}

#pragma endregion

#pragma region AI

void COfflineMatch::Pick_Goal(int iTank)
{
    TANKSTATE& T = m_Tanks[iTank];
    const float fAngle = Rand01() * XM_2PI;

    /* 플레이어를 '발견'(AI_DETECT_RANGE 안)했을 때만 쫓는다. 그 전에는 점령 구역을 돌며 찾아다닌다.
       → 처음엔 서로 위치를 모르니 드론으로 먼저 찾는 쪽이 유리하다 */
    bool isPlayerSpotted = false;
    if (Is_Alive(0))
    {
        const _vector vPlayer = Get_TankPos(0);
        const float px = XMVectorGetX(vPlayer) - T.vPos.x, pz = XMVectorGetZ(vPlayer) - T.vPos.z;
        isPlayerSpotted = (px * px + pz * pz) < AI_DETECT_RANGE * AI_DETECT_RANGE;
    }

    if (isPlayerSpotted && Rand01() < 0.6f)
    {
        /* 플레이어를 70~130m 거리에서 돌아 들어간다 (점령 구역 안쪽으로 제한) */
        const _vector vPlayer = Get_TankPos(0);
        const float fDist = 70.f + Rand01() * 60.f;
        T.vGoal.x = XMVectorGetX(vPlayer) + cosf(fAngle) * fDist;
        T.vGoal.y = XMVectorGetZ(vPlayer) + sinf(fAngle) * fDist;
    }
    else
    {
        /* 점령 구역 안 아무 곳 */
        const float fDist = Rand01() * 180.f;
        T.vGoal.x = cosf(fAngle) * fDist;
        T.vGoal.y = sinf(fAngle) * fDist;
    }

    const float fLen = sqrtf(T.vGoal.x * T.vGoal.x + T.vGoal.y * T.vGoal.y);
    const float fMax = CAPTURE_RADIUS * 0.8f;
    if (fLen > fMax)
    {
        T.vGoal.x *= fMax / fLen;
        T.vGoal.y *= fMax / fLen;
    }
    T.fThinkTimer = 5.f + Rand01() * 4.f;
}

void COfflineMatch::Update_AI(int iTank, float dt)
{
    TANKSTATE& T = m_Tanks[iTank];

    /* 1) 목표 지점 */
    float dx = T.vGoal.x - T.vPos.x;
    float dz = T.vGoal.y - T.vPos.z;
    float fGoalDist = sqrtf(dx * dx + dz * dz);

    T.fThinkTimer -= dt;
    if (T.fThinkTimer <= 0.f || fGoalDist < 8.f)
    {
        Pick_Goal(iTank);
        dx = T.vGoal.x - T.vPos.x;
        dz = T.vGoal.y - T.vPos.z;
        fGoalDist = sqrtf(dx * dx + dz * dz);
    }

    /* 2) 다른 탱크와 18m 안이면 밀어내는 힘을 더한다 (서로 겹쳐 지나가지 않게) */
    float fDirX = (fGoalDist > 1e-3f) ? dx / fGoalDist : 0.f;
    float fDirZ = (fGoalDist > 1e-3f) ? dz / fGoalDist : 0.f;
    for (int o = 0; o < (int)m_Tanks.size(); ++o)
    {
        if (o == iTank || !Is_Alive(o))
            continue;
        const _vector vOther = Get_TankPos(o);
        const float ox = T.vPos.x - XMVectorGetX(vOther);
        const float oz = T.vPos.z - XMVectorGetZ(vOther);
        const float fD = sqrtf(ox * ox + oz * oz);
        if (fD < 18.f && fD > 1e-3f)
        {
            const float fPush = (18.f - fD) / 18.f * 2.f;
            fDirX += ox / fD * fPush;
            fDirZ += oz / fD * fPush;
        }
    }

    /* 3) 차체: 방향을 돌리고, 많이 틀어져 있으면 천천히 */
    const float fDesiredYaw = YawDeg(fDirX, fDirZ);
    const float fYawDiff = Wrap180(fDesiredYaw - T.fYaw);
    T.fYaw = RotateToward(T.fYaw, fDesiredYaw, AI_TURN_RATE * dt);

    float fTargetSpeed = (fabsf(fYawDiff) < 35.f) ? AI_MAX_SPEED : 2.5f;
    if (fGoalDist < 15.f)
        fTargetSpeed *= fGoalDist / 15.f;
    const float fAccel = 4.f * dt;
    T.fSpeed += Clampf(fTargetSpeed - T.fSpeed, -fAccel, fAccel);

    const float fYawRad = XMConvertToRadians(T.fYaw);
    T.vPos.x = Clampf(T.vPos.x + sinf(fYawRad) * T.fSpeed * dt, -1800.f, 1800.f);
    T.vPos.z = Clampf(T.vPos.z + cosf(fYawRad) * T.fSpeed * dt, -1800.f, 1800.f);
    T.vPos.y = Ground(T.vPos.x, T.vPos.z);

    /* 4) 포탑: 플레이어가 사거리 안이면 조준, 아니면 진행 방향 */
    const bool isPlayerAlive = Is_Alive(0);
    const _vector vPlayer = Get_TankPos(0);
    const float px = XMVectorGetX(vPlayer) - T.vPos.x;
    const float pz = XMVectorGetZ(vPlayer) - T.vPos.z;
    const float fPlayerDist = sqrtf(px * px + pz * pz);
    // 촬영용 실행 인자 -nofire: AI 가 조준·사격을 안 한다 (연막·포탄 터널 같은 연출을 죽지 않고 찍으려고)
    static const bool s_isNoFire = wcsstr(GetCommandLineW(), L"-nofire") != nullptr;
    const bool isEngaging = isPlayerAlive && fPlayerDist < AI_FIRE_RANGE && !m_isRoundOver && !s_isNoFire;

    const float fAimYaw = isEngaging ? YawDeg(px, pz) : T.fYaw;
    T.fTurretYaw = RotateToward(T.fTurretYaw, fAimYaw, AI_TURRET_RATE * dt);

    /* 5) 포신: 탄도 공식으로 올려 각을 구하고, 차체가 그 방향으로 기울어진 만큼 빼 준다.
          포신 각은 차체 RIGHT 축 회전이라 + 가 아래쪽 (CTank::Calc_ShotOriginAndDir) */
    float fTargetPosin = 0.f;
    if (isEngaging)
    {
        const float fMuzzleY = T.vPos.y + m_fRideHeight + 1.95f;
        const float fTargetY = XMVectorGetY(vPlayer) + 1.f;
        float fElev = 0.f;
        if (Solve_Elevation(fPlayerDist, fTargetY - fMuzzleY, fElev))
        {
            const float fAimRad = XMConvertToRadians(T.fTurretYaw);
            const float fx = sinf(fAimRad) * 3.f, fz = cosf(fAimRad) * 3.f;
            const float fChassisPitch = atan2f(Ground(T.vPos.x + fx, T.vPos.z + fz) - Ground(T.vPos.x - fx, T.vPos.z - fz), 6.f);
            fTargetPosin = XMConvertToDegrees(fChassisPitch - fElev);
        }
    }
    T.fPosin = RotateToward(T.fPosin, Clampf(fTargetPosin, -20.f, 10.f), 15.f * dt);

    /* 6) 사격: 포탑이 거의 맞았고 장전이 끝났으면. 실제 포구와 방향은 탱크가 그리는 값에서 뽑는다 */
    T.fFireTimer -= dt;
    if (isEngaging && T.fFireTimer <= 0.f && fabsf(Wrap180(fAimYaw - T.fTurretYaw)) < 2.5f)
    {
        if (CTank* pTank = Get_Tank(iTank))
        {
            _vector vMuzzle, vDir;
            pTank->Calc_ShotOriginAndDir(vMuzzle, vDir);

            /* 사람처럼 조금 빗나가게 (150m 에서 ±3m 정도) */
            const _vector vRight = XMVector3Normalize(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), vDir));
            vDir = XMVector3Normalize(vDir
                + vRight * ((Rand01() - 0.5f) * 0.04f)
                + XMVectorSet(0.f, (Rand01() - 0.5f) * 0.012f, 0.f, 0.f));

            CBulletPath::Spawn_Shot(static_cast<uint8>(iTank), vMuzzle, vDir);     // S_BULLET_ADD 연출
            Add_Bullet(iTank, vMuzzle, vDir);
        }
        T.fFireTimer = AI_FIRE_INTERVAL + Rand01() * 3.f;
    }
}

/* 사거리 d, 높이차 h 를 속도 v, 중력 g 로 맞히는 낮은 탄도의 올려 각.
   tanθ = (v² - √(v⁴ - g(g d² + 2 h v²))) / (g d). 판별식이 음수면 사거리 밖 */
bool COfflineMatch::Solve_Elevation(float fHorizontal, float fHeight, float& fOutRadian) const
{
    const float v2 = BULLET_SPEED * BULLET_SPEED;
    const float fDisc = v2 * v2 - GRAVITY * (GRAVITY * fHorizontal * fHorizontal + 2.f * fHeight * v2);
    if (fDisc < 0.f || fHorizontal < 1.f)
        return false;
    fOutRadian = atanf((v2 - sqrtf(fDisc)) / (GRAVITY * fHorizontal));
    return true;
}

/* 지면 위치와 방향으로 월드 행렬을 만들어 '남의 탱크' 경로로 넣는다.
   지면 기울기(높이 차분)에 차체를 맞추고, 스케일은 플레이어 탱크와 같게 한다 */
void COfflineMatch::Push_AIState(int iTank)
{
    CTank* pTank = Get_Tank(iTank);
    if (!pTank)
        return;

    const TANKSTATE& T = m_Tanks[iTank];
    const float x = T.vPos.x, z = T.vPos.z, d = 2.5f;

    const _vector vUp = XMVector3Normalize(XMVectorSet(
        Ground(x - d, z) - Ground(x + d, z), 2.f * d, Ground(x, z - d) - Ground(x, z + d), 0.f));

    const float fYawRad = XMConvertToRadians(T.fYaw);
    const _vector vFwd0 = XMVectorSet(sinf(fYawRad), 0.f, cosf(fYawRad), 0.f);
    const _vector vLook = XMVector3Normalize(vFwd0 - XMVector3Dot(vFwd0, vUp) * vUp);
    const _vector vRight = XMVector3Normalize(XMVector3Cross(vUp, vLook));

    _matrix World;
    World.r[0] = vRight * m_fTankScale;
    World.r[1] = vUp * m_fTankScale;
    World.r[2] = vLook * m_fTankScale;
    World.r[3] = XMVectorSet(x, T.vPos.y + m_fRideHeight, z, 1.f);

    _float4x4 Mat;
    XMStoreFloat4x4(&Mat, World);
    pTank->Set_OtherPlayerState(Mat, T.fTurretYaw, T.fPosin);
}

#pragma endregion

#pragma region 도움

CTank* COfflineMatch::Get_Tank(int iTank) const
{
    /* GetGameObject 는 인덱스를 검사하지 않는다(범위 밖이면 그대로 터진다) */
    CGameInstance* pGameInstance = CGameInstance::Get_Instance();
    if (iTank < 0 || iTank >= pGameInstance->GetLayerSize("Tank"))
        return nullptr;
    return dynamic_cast<CTank*>(pGameInstance->GetGameObject("Tank", iTank));
}

_vector COfflineMatch::Get_TankPos(int iTank) const
{
    const TANKSTATE& T = m_Tanks[iTank];
    if (T.isAI)
        return XMVectorSet(T.vPos.x, T.vPos.y + m_fRideHeight, T.vPos.z, 1.f);

    CTank* pTank = Get_Tank(iTank);
    return pTank ? pTank->Get_WorldMatrix().r[3] : XMVectorZero();
}

bool COfflineMatch::Is_Alive(int iTank) const
{
    if (iTank < 0 || iTank >= (int)m_Tanks.size() || !m_Tanks[iTank].isSpawned)
        return false;

    /* 플레이어는 자기 흐름(M 키 자폭, 리스폰 대기)으로도 꺼질 수 있어서 탱크 쪽 상태도 본다 */
    if (!m_Tanks[iTank].isAI)
    {
        CTank* pTank = Get_Tank(iTank);
        return pTank && pTank->_isSpawn;
    }
    return true;
}

float COfflineMatch::Ground(float x, float z) const
{
    return m_pTerrain ? m_pTerrain->Get_Terrain_Heights(x, z) : 40.f;
}

float COfflineMatch::Rand01()
{
    m_iSeed = m_iSeed * 1664525u + 1013904223u;     // LCG (Numerical Recipes)
    return static_cast<float>(m_iSeed >> 8) / 16777216.f;
}

#pragma endregion
