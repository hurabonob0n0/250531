#include "Client_pch.h"
#include "BulletPath.h"
#include "GameInstance.h"
#include "Terrain.h"
#include "Tank.h"
#include "Network_Manager.h"
#include "FMOD_Manager.h"
#include "OfflineMatch.h"

CBulletPath::CBulletPath() : CRenderObject()
{
}

CBulletPath::CBulletPath(CBulletPath& rhs) : CRenderObject(rhs)
{
}

HRESULT CBulletPath::Initialize_Prototype()
{
	__super::Initialize_Prototype();

	return S_OK;
}

HRESULT CBulletPath::Initialize(void* pArg)
{
	m_RG = CRenderer::RG_BULLETPATH; // 바꿔야함.

	BulletPathstr* Info = (BulletPathstr*)pArg;
	OwnerTankIndex = Info->OwnerTankIndex;
	m_Dir = Info->Dir * 150.f;
	m_Pos1 = Info->Pos;
	m_Pos2 = Info->Pos;
	static unsigned long long s_NextSmokeHoleId = 1;
	m_SmokeHoleId = s_NextSmokeHoleId++;
	XMMATRIX mat = XMMatrixTranslation(XMVectorGetX(Info->Pos), XMVectorGetY(Info->Pos), XMVectorGetZ(Info->Pos));

	__super::Initialize(&mat);

	CVIBuffer_Geos::BASIC_SUBMESHES cylinder = CVIBuffer_Geos::BASIC_SUBMESHES::BS_CYLINDER;
	m_VIBuffer = (CVIBuffer_Geos*)m_GameInstance->Get_Component("VIBuffer_GeosCom", &cylinder);

	//m_VIBuffer = (CVIBuffer_Geos*)m_GameInstance->Get_Component("VIBuffer_GeosCom");
	m_Terrain = (CTerrain*)m_GameInstance->GetGameObject("Terrain", 0);
	return S_OK;
}


void CBulletPath::Tick(float fTimeDelta)
{
	//m_fDeltaTime += fTimeDelta;
	m_fDeltaTime += fTimeDelta;

	m_fYSpeed -= 6.8 * fTimeDelta;

	const XMVECTOR vPrev = m_Pos2;
	m_Pos2 += m_Dir * fTimeDelta + XMVectorSet(0.f, m_fYSpeed * fTimeDelta, 0.f, 0.f);

	// 7주차: 연막을 지나가면 지나간 선분 둘레를 잠깐 비운다 (연막 밖이면 렌더러가 무시, 같은 포탄은 터널 하나로 이어 붙인다)
	if (!isCollision)
	{
		_float3 a, b;
		XMStoreFloat3(&a, vPrev);
		XMStoreFloat3(&b, m_Pos2);
		m_GameInstance->Get_MainRenderer()->Add_SmokeHole(m_SmokeHoleId, a, b, 1.3f);
	}



	if (m_fDeltaTime >= m_fAddBulletTime && BulletDatas.size() < 1000 && !isCollision)
	{
		BulletDatas.push_back(CreateBulletTrailInstance(m_Pos1, m_Pos2));
		for (int i = 0; i < BulletDatas.size(); ++i)
		{
			BulletDatas[i].ObjPad2 += m_fDeltaTime;
		}
		m_Pos1 = m_Pos2;
		m_fDeltaTime = 0.f;
	}
	else if (m_fDeltaTime >= m_fAddBulletTime && BulletDatas.size() < 1000 && isCollision)
	{
		for (int i = 0; i < BulletDatas.size(); ++i)
		{
			BulletDatas[i].ObjPad2 += m_fDeltaTime;
		}
		m_fDeltaTime = 0.f;
	}


	if (isCollision)
		m_fCollisionDeltatime += fTimeDelta;


	if (BulletDatas.size() >= 1000)
		isDead = true;
}

void CBulletPath::LateTick(float fTimeDelta){

	const bool wasCollision = isCollision;

	// 탱크에 닿으면 궤적을 거기서 멈춘다 (판정과 폭발은 서버 / 싱글은 COfflineMatch 가 한다)
	if (m_GameInstance->GetLayerSize("Tank") > 1)
	{
		if (CheckCollisionWithTank()) {
			isCollision = true;
		}
	}

	if (CheckCollisionWithTerrain())
	{
		isCollision = true;
	}

	// 예전 싱글플레이 경로: 서버가 없으면 처음 땅에 닿은 순간 여기서 직접 폭발시켰다.
	// 이제 싱글은 COfflineMatch 가 서버처럼 판정해서 폭발시키므로, 그게 꺼져 있을 때만 쓴다(안 그러면 두 번 터진다)
	// m_Pos2 는 충돌 뒤에도 계속 움직이므로 충돌한 그 프레임에만 처리한다
	if (!wasCollision && isCollision && !Network_Manager::GetInstance()->isConnected()
		&& !COfflineMatch::Get_Instance()->Is_Active())
	{
		const float x = XMVectorGetX(m_Pos2);
		const float z = XMVectorGetZ(m_Pos2);
		if (x > -2000.f && x < 2000.f && z > -2000.f && z < 2000.f)	// 맵 밖으로 나간 포탄은 터뜨리지 않는다
		{
			// 이번 프레임에 땅 밑으로 조금 파고든 위치라 지면 높이로 올린다
			Spawn_Explosion(XMVectorSet(x, m_Terrain->Get_Terrain_Heights(x, z), z, 1.f));
		}
	}

	if (m_fCollisionDeltatime > 5.f)
		isDead = true;

	__super::LateTick(fTimeDelta);
}

void CBulletPath::Render()
{
	for (int i = 0; i < BulletDatas.size(); ++i)
	{
		m_GameInstance->Get_Current_FrameResource()->m_InstanceCB->CopyData(i, BulletDatas[i]);
	}
	GETCOMMANDLIST->SetGraphicsRootShaderResourceView(6, m_GameInstance->Get_Current_FrameResource()->m_InstanceCB->Resource()->GetGPUVirtualAddress());
	(CVIBuffer_Geos*)m_VIBuffer->Render((int)BulletDatas.size()); // 인스턴싱용으로 바꿔야함.
}

InstanceData CBulletPath::CreateBulletTrailInstance(const XMVECTOR& oldPos, const XMVECTOR& newPos)
{
	InstanceData data;

	// 1. Look 벡터 계산 (현재 위치 - 이전 위치)
	XMVECTOR look = XMVectorSubtract(newPos, oldPos);

	// 2. 궤적 조각의 길이(Scale) 계산
	float distance = XMVectorGetX(XMVector3Length(look));
	look = XMVector3Normalize(look); // Look 벡터 정규화

	// 3. Right, Up 벡터 계산
	XMVECTOR up, right;
	XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

	// Look 벡터가 World Up 벡터와 거의 평행한 경우 (수직으로 쏘는 경우)
	if (XMVectorGetX(XMVector3Dot(look, worldUp)) > 0.999f || XMVectorGetX(XMVector3Dot(look, worldUp)) < -0.999f)
	{
		// 다른 기준 벡터(예: World Forward)를 사용
		XMVECTOR worldForward = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
		right = XMVector3Normalize(XMVector3Cross(look, worldForward));
		up = XMVector3Normalize(XMVector3Cross(right, look));
	}
	else
	{
		right = XMVector3Normalize(XMVector3Cross(worldUp, look));
		up = XMVector3Normalize(XMVector3Cross(look, right));
	}

	// 4. World 행렬 생성
	XMMATRIX worldMatrix = XMMatrixIdentity();

	// 각 축 벡터를 행렬에 설정 (회전)
	worldMatrix.r[0] = right;
	worldMatrix.r[1] = up;
	worldMatrix.r[2] = look;
	worldMatrix.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);

	// 스케일 행렬 생성 (궤적 두께 0.1, 길이는 distance)
	// Z축으로 길어지도록 설정합니다. VIBuffer의 정육면체 모델이 Z축을 바라보도록 제작되어야 합니다.
	XMMATRIX scaleMatrix = XMMatrixScaling(0.1f, 0.1f, distance);

	// 위치 행렬 생성 (두 위치의 중간 지점)
	XMVECTOR midPoint = XMVectorScale(XMVectorAdd(oldPos, newPos), 0.5f);
	XMMATRIX translationMatrix = XMMatrixTranslationFromVector(midPoint);


	// 최종 World 행렬: Scale -> Rotate -> Translate 순서로 곱셈
	worldMatrix = XMMatrixMultiply(scaleMatrix, worldMatrix);
	worldMatrix = XMMatrixMultiply(XMMatrixRotationX(XMConvertToRadians(90.f)), worldMatrix);
	worldMatrix = XMMatrixMultiply(worldMatrix, translationMatrix);

	// HLSL은 기본적으로 column-major 이므로, 행렬을 전치(Transpose)해서 저장합니다.
	XMStoreFloat4x4(&data.World, XMMatrixTranspose(worldMatrix));

	return data;
}

bool CBulletPath::CheckCollisionWithTerrain()
{
	float x = XMVectorGetX(m_Pos2);
	float z = XMVectorGetZ(m_Pos2);

	if (x < -2000.f || x > 2000.f || z < -2000.f || z > 2000.f)
		return true;

	float terrainY = m_Terrain->Get_Terrain_Heights(x, z);

	float bulletY = XMVectorGetY(m_Pos2);

	return (bulletY <= terrainY);
}

bool CBulletPath::CheckCollisionWithTank()
{

	int targetTankIndex = (OwnerTankIndex == 0) ? 1 : 0;

	// 상대 탱크 가져오기
	CTank* pTank = dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", targetTankIndex));
	if (!pTank) return false;

	const int tankCount = m_GameInstance->GetLayerSize("Tank");
	if (tankCount <= 1) return false;

	constexpr float R = 5.0f;
	constexpr float R2 = R * R;

	// 탱크 월드 행렬에서 위치 추출
	for (int i = 0; i < tankCount; ++i)
	{
		if (i == OwnerTankIndex && OwnerTankIndex >= 0)  // 내(발사자) 탱크 제외
			continue;

		CTank* pTank = dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", i));
		if (!pTank || !pTank->_isSpawn) continue;	// 파괴되어 숨겨진 탱크(싱글 AI)에 궤적이 걸리지 않게


		// 탱크 중심 위치
		XMMATRIX tankWorld;
		tankWorld = pTank->Get_WorldMatrix();
		XMFLOAT4X4 m; XMStoreFloat4x4(&m, tankWorld);
		XMVECTOR tankPos = XMVectorSet(m._41, m._42, m._43, 1.0f);

		// 총알 현재 위치와의 거리 제곱
		XMVECTOR d = XMVectorSubtract(m_Pos2, tankPos);
		float distSq = XMVectorGetX(XMVector3LengthSq(d));

		if (distSq <= R2)
		{
			return true; // 충돌!
		}
	}

	return false; // 충돌 없음

}

/*----------------------------------------------------------------------------
	발사 / 폭발 연출 (싱글플레이와 네트워크 공용)
	점광원 색은 1 을 넘는다 (HDR). 톤매핑 전 HDR RT 에서 Bloom bright pass 에 걸려 번져 보인다
	밝기는 CLightMgr 가 Duration 동안 (1 - t)^2 로 줄인다
----------------------------------------------------------------------------*/
void CBulletPath::Add_MuzzleFlashLight(_fvector vPos)
{
	CLightMgr::POINTLIGHT_DESC desc;
	XMStoreFloat3(&desc.Position, vPos);
	desc.Color = XMFLOAT3(2.4f, 1.4f, 0.5f);	// 주황빛 섬광 (12/2: 6/3.5/1.2, 반경 20 은 너무 과해서 줄임)
	desc.Radius = 14.f;
	desc.Duration = 10.f;						// 짧게 번쩍
	CGameInstance::Get_Instance()->Add_PointLight(desc);
}

void CBulletPath::Add_ExplosionLight(_fvector vPos)
{
	CLightMgr::POINTLIGHT_DESC desc;
	// 지면에 딱 붙이면 바닥 노멀과 거의 평행해 N·L 이 작아진다 → 조금 띄워서 주변 땅을 비추게
	XMStoreFloat3(&desc.Position, XMVectorAdd(vPos, XMVectorSet(0.f, 3.f, 0.f, 0.f)));
	desc.Color = XMFLOAT3(4.0f, 2.0f, 0.6f);	// 머즐보다 크고 오래 (12/2: 10/5/1.5, 반경 40 은 너무 과해서 줄임)
	desc.Radius = 28.f;
	desc.Duration = 10.f;
	CGameInstance::Get_Instance()->Add_PointLight(desc);
}

// 9주차 전투 이펙트 -------------------------------------------------------------------------
// 예전: 8x8 스프라이트 시트 한 장(Effect.dds)을 40배 빌보드로 + 연기 빌보드 3장.
// 지금: 엔진 파티클(CRenderer::Emit_Particle) 여러 층을 겹친다. 층마다 수명·속도·항력이 달라 시간에 따라 모양이 바뀐다
//   발사 : 섬광 → 앞으로 뿜는 불길 → 포구 제퇴기 옆 불길 → 불꽃 튐 → 앞·옆으로 퍼지는 연기 (몇 초 남음)
//   폭발 : 섬광 → 불덩이 → 불꽃 튐 → 흙 줄기·흙덩이 → 파편 → 땅을 따라 퍼지는 먼지 고리 → 위로 오르는 연기 기둥
namespace
{
	unsigned int s_FxRand = 0x9E3779B9u;
	float Rand01()
	{
		s_FxRand ^= s_FxRand << 13; s_FxRand ^= s_FxRand >> 17; s_FxRand ^= s_FxRand << 5;
		return static_cast<float>(s_FxRand & 0xFFFFFF) / 16777216.f;
	}
	float RandRange(float a, float b) { return a + (b - a) * Rand01(); }
	_vector RandUnit()			// 구 위 균일
	{
		const float z = RandRange(-1.f, 1.f);
		const float a = RandRange(0.f, XM_2PI);
		const float r = sqrtf(fmaxf(0.f, 1.f - z * z));
		return XMVectorSet(r * cosf(a), z, r * sinf(a), 0.f);
	}
	_vector RandHemisphereUp(float upBias)	// 위쪽 반구, upBias 가 클수록 위로 모인다
	{
		_vector v = RandUnit();
		v = XMVectorSetY(v, fabsf(XMVectorGetY(v)) + upBias);
		return XMVector3Normalize(v);
	}
	_vector ConeDir(_fvector axis, float spread)	// axis 주변 원뿔 (spread = 대략 반각 라디안)
	{
		return XMVector3Normalize(XMVectorAdd(axis, XMVectorScale(RandUnit(), spread)));
	}
	_float3 F3(_fvector v) { _float3 f; XMStoreFloat3(&f, v); return f; }

	void Emit_MuzzleFX(CRenderer* R, _fvector vPos, _fvector vDirIn)
	{
		using P = CRenderer::PARTICLE_DESC;
		const _vector dir = XMVector3Normalize(vDirIn);
		_vector side = XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), dir);
		side = (XMVectorGetX(XMVector3LengthSq(side)) < 1e-4f) ? XMVectorSet(1.f, 0.f, 0.f, 0.f) : XMVector3Normalize(side);
		const _vector up = XMVector3Cross(dir, side);

		// 섬광 두 장 (포구, 포구 앞 1.6m). 0.1초 안에 사라진다
		for (int i = 0; i < 2; ++i)
		{
			P d;
			d.Type = CRenderer::PT_FLASH;
			d.Position = F3(XMVectorAdd(vPos, XMVectorScale(dir, i * 1.6f)));
			d.Size0 = i == 0 ? 4.2f : 3.0f; d.Size1 = d.Size0 * 1.3f;
			d.Life = i == 0 ? 0.09f : 0.07f;
			d.Color = { 14.f, 9.f, 4.2f, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI);
			R->Emit_Particle(d);
		}
		// 앞으로 뿜는 불길: 빠르게 나가 항력으로 금방 멈추고 식는다
		for (int i = 0; i < 10; ++i)
		{
			P d;
			d.Type = CRenderer::PT_FIRE;
			d.Position = F3(vPos);
			d.Velocity = F3(XMVectorScale(ConeDir(dir, 0.18f), RandRange(18.f, 48.f)));
			d.Drag = 11.f;
			d.Size0 = RandRange(0.4f, 0.8f); d.Size1 = RandRange(1.8f, 2.8f);
			d.Life = RandRange(0.16f, 0.3f);
			d.Color = { 1.4f, 1.4f, 1.4f, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-3.f, 3.f);
			R->Emit_Particle(d);
		}
		// 포구 제퇴기: 양옆으로 빠지는 불길과 연기
		for (int s = -1; s <= 1; s += 2)
		{
			const _vector sd = XMVector3Normalize(XMVectorAdd(XMVectorScale(side, static_cast<float>(s)), XMVectorScale(dir, 0.25f)));
			for (int i = 0; i < 3; ++i)
			{
				P d;
				d.Type = CRenderer::PT_FIRE;
				d.Position = F3(vPos);
				d.Velocity = F3(XMVectorScale(ConeDir(sd, 0.2f), RandRange(10.f, 20.f)));
				d.Drag = 12.f;
				d.Size0 = 0.4f; d.Size1 = RandRange(1.2f, 1.8f);
				d.Life = RandRange(0.12f, 0.2f);
				d.Color = { 1.2f, 1.2f, 1.2f, 1.f };
				R->Emit_Particle(d);
			}
			for (int i = 0; i < 4; ++i)
			{
				P d;
				d.Type = CRenderer::PT_SMOKE;
				d.Position = F3(vPos);
				d.Velocity = F3(XMVectorAdd(XMVectorScale(ConeDir(sd, 0.35f), RandRange(5.f, 11.f)), XMVectorScale(up, 0.6f)));
				d.Drag = 2.4f; d.Gravity = -0.03f;
				d.Size0 = RandRange(0.6f, 1.0f); d.Size1 = RandRange(3.5f, 5.f);
				d.Life = RandRange(1.8f, 3.2f);
				d.Delay = 0.03f;
				const float g = RandRange(0.4f, 0.5f);			// 사막 흙먼지가 섞인 회갈색
				d.Color = { g, g * 0.94f, g * 0.85f, 0.45f };
				d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-0.6f, 0.6f);
				R->Emit_Particle(d);
			}
		}
		// 앞으로 퍼지는 연기: 포구 바로 앞에 많이, 멀리 갈수록 적게 (속도를 제곱 분포로) → 덩어리가 끊기지 않고 이어진 구름
		for (int i = 0; i < 24; ++i)
		{
			P d;
			d.Type = CRenderer::PT_SMOKE;
			const float k = Rand01();
			d.Position = F3(XMVectorAdd(vPos, XMVectorScale(dir, RandRange(0.f, 1.5f))));
			d.Velocity = F3(XMVectorAdd(XMVectorScale(ConeDir(dir, 0.35f), 3.f + 19.f * k * k), XMVectorScale(RandUnit(), 1.8f)));
			d.Drag = 2.2f; d.Gravity = -0.03f;
			d.Size0 = RandRange(0.9f, 1.5f); d.Size1 = RandRange(3.8f, 6.f);
			d.Life = RandRange(2.4f, 4.5f);
			d.Delay = RandRange(0.02f, 0.08f);
			const float g = RandRange(0.4f, 0.52f);
			d.Color = { g, g * 0.94f, g * 0.85f, 0.5f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-0.5f, 0.5f);
			R->Emit_Particle(d);
		}
		// 불꽃 튐
		for (int i = 0; i < 14; ++i)
		{
			P d;
			d.Type = CRenderer::PT_SPARK;
			d.Position = F3(vPos);
			d.Velocity = F3(XMVectorScale(ConeDir(dir, 0.25f), RandRange(35.f, 80.f)));
			d.Drag = 1.6f; d.Gravity = 1.f;
			d.Size0 = d.Size1 = RandRange(0.05f, 0.09f);
			d.Stretch = 0.03f;
			d.Life = RandRange(0.25f, 0.55f);
			d.Color = { 1.f, 1.f, 1.f, 1.f };
			R->Emit_Particle(d);
		}
	}

	void Emit_ExplosionFX(CRenderer* R, _fvector vPos)
	{
		using P = CRenderer::PARTICLE_DESC;
		const _vector up = XMVectorSet(0.f, 1.f, 0.f, 0.f);
		const _vector center = XMVectorAdd(vPos, XMVectorScale(up, 0.6f));

		// 섬광
		{
			P d;
			d.Type = CRenderer::PT_FLASH;
			d.Position = F3(XMVectorAdd(vPos, XMVectorScale(up, 1.2f)));
			d.Size0 = 13.f; d.Size1 = 18.f;
			d.Life = 0.14f;
			d.Color = { 16.f, 10.f, 4.5f, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI);
			R->Emit_Particle(d);
		}
		// 불덩이: 반구로 터져 나가다 항력으로 멈추고 살짝 떠오르며 식는다 (식은 부분은 그을음)
		for (int i = 0; i < 16; ++i)
		{
			P d;
			d.Type = CRenderer::PT_FIRE;
			const _vector v = RandHemisphereUp(0.35f);
			d.Position = F3(XMVectorAdd(center, XMVectorScale(v, RandRange(0.f, 1.2f))));
			d.Velocity = F3(XMVectorScale(v, RandRange(6.f, 17.f)));
			d.Drag = 4.5f; d.Gravity = -0.12f;
			d.Size0 = RandRange(1.2f, 2.2f); d.Size1 = RandRange(4.5f, 7.f);
			d.Life = RandRange(0.55f, 0.95f);
			d.Delay = RandRange(0.f, 0.05f);
			d.Color = { 1.25f, 1.25f, 1.25f, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-1.5f, 1.5f);
			R->Emit_Particle(d);
		}
		// 위로 솟는 불기둥 (버섯 줄기)
		for (int i = 0; i < 5; ++i)
		{
			P d;
			d.Type = CRenderer::PT_FIRE;
			d.Position = F3(center);
			d.Velocity = F3(XMVectorScale(ConeDir(up, 0.25f), RandRange(9.f, 16.f)));
			d.Drag = 2.8f; d.Gravity = -0.1f;
			d.Size0 = 1.5f; d.Size1 = RandRange(4.f, 5.5f);
			d.Life = RandRange(0.75f, 1.0f);
			d.Delay = RandRange(0.02f, 0.08f);
			d.Color = { 1.1f, 1.1f, 1.1f, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI);
			R->Emit_Particle(d);
		}
		// 불꽃 튐: 사방으로 튀어 중력으로 떨어진다
		for (int i = 0; i < 44; ++i)
		{
			P d;
			d.Type = CRenderer::PT_SPARK;
			d.Position = F3(center);
			d.Velocity = F3(XMVectorScale(RandHemisphereUp(0.25f), RandRange(14.f, 46.f)));
			d.Drag = 0.9f; d.Gravity = 1.f;
			d.Size0 = d.Size1 = RandRange(0.06f, 0.12f);
			d.Stretch = 0.035f;
			d.Life = RandRange(0.6f, 1.5f);
			d.Color = { 1.f, 1.f, 1.f, 1.f };
			R->Emit_Particle(d);
		}
		// 흙 줄기: 위로 뿜는 흙을 속도 방향으로 늘여서
		for (int i = 0; i < 26; ++i)
		{
			P d;
			d.Type = CRenderer::PT_DIRT;
			const _vector v = XMVector3Normalize(XMVectorAdd(up, XMVectorScale(XMVectorSetY(RandUnit(), 0.f), 0.65f)));
			d.Position = F3(XMVectorAdd(vPos, XMVectorScale(XMVectorSetY(RandUnit(), 0.f), 0.8f)));
			d.Velocity = F3(XMVectorScale(v, RandRange(11.f, 27.f)));
			d.Drag = 0.7f; d.Gravity = 1.f;
			d.Size0 = RandRange(0.5f, 0.9f); d.Size1 = RandRange(1.2f, 2.f);
			d.Stretch = 0.05f;
			d.Life = RandRange(1.0f, 1.7f);
			const float b = RandRange(0.8f, 1.15f);
			d.Color = { 0.15f * b, 0.11f * b, 0.075f * b, 0.95f };
			R->Emit_Particle(d);
		}
		// 흙덩이 구름 (뭉친 흙먼지)
		for (int i = 0; i < 16; ++i)
		{
			P d;
			d.Type = CRenderer::PT_DIRT;
			const _vector v = RandHemisphereUp(0.8f);
			d.Position = F3(XMVectorAdd(vPos, XMVectorScale(v, 1.f)));
			d.Velocity = F3(XMVectorScale(v, RandRange(5.f, 12.f)));
			d.Drag = 1.6f; d.Gravity = 0.55f;
			d.Size0 = RandRange(1.5f, 2.5f); d.Size1 = RandRange(4.f, 6.f);
			d.Life = RandRange(1.3f, 2.2f);
			d.Delay = 0.03f;
			const float b = RandRange(0.85f, 1.2f);
			d.Color = { 0.2f * b, 0.155f * b, 0.11f * b, 0.85f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-0.8f, 0.8f);
			R->Emit_Particle(d);
		}
		// 파편 (돌·흙 조각): 돌면서 날아가 떨어진다
		for (int i = 0; i < 28; ++i)
		{
			P d;
			d.Type = CRenderer::PT_DEBRIS;
			d.Position = F3(center);
			d.Velocity = F3(XMVectorScale(RandHemisphereUp(0.5f), RandRange(8.f, 24.f)));
			d.Drag = 0.25f; d.Gravity = 1.f;
			d.Size0 = d.Size1 = RandRange(0.12f, 0.32f);
			d.Life = RandRange(1.3f, 2.4f);
			const float b = RandRange(0.7f, 1.3f);
			d.Color = { 0.07f * b, 0.06f * b, 0.05f * b, 1.f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-14.f, 14.f);
			R->Emit_Particle(d);
		}
		// 땅을 따라 퍼지는 먼지 고리 (폭풍)
		for (int i = 0; i < 20; ++i)
		{
			P d;
			d.Type = CRenderer::PT_DUST;
			const float a = XM_2PI * (i + Rand01() * 0.6f) / 20.f;
			const _vector out = XMVectorSet(cosf(a), 0.f, sinf(a), 0.f);
			d.Position = F3(XMVectorAdd(XMVectorAdd(vPos, XMVectorScale(out, 1.5f)), XMVectorScale(up, 0.5f)));
			d.Velocity = F3(XMVectorAdd(XMVectorScale(out, RandRange(10.f, 17.f)), XMVectorScale(up, RandRange(0.5f, 1.5f))));
			d.Drag = 2.6f; d.Gravity = -0.02f;
			d.Size0 = RandRange(1.5f, 2.5f); d.Size1 = RandRange(6.f, 8.5f);
			d.Life = RandRange(2.6f, 4.0f);
			d.Delay = RandRange(0.02f, 0.06f);
			const float b = RandRange(0.9f, 1.1f);
			d.Color = { 0.46f * b, 0.39f * b, 0.3f * b, 0.55f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-0.4f, 0.4f);
			R->Emit_Particle(d);
		}
		// 위로 오르는 연기 기둥: 불덩이가 식은 뒤 남는 짙은 회갈색 연기
		for (int i = 0; i < 18; ++i)
		{
			P d;
			d.Type = CRenderer::PT_SMOKE;
			d.Position = F3(XMVectorAdd(vPos, XMVectorAdd(XMVectorScale(up, RandRange(1.f, 4.f)), XMVectorScale(XMVectorSetY(RandUnit(), 0.f), 1.5f))));
			d.Velocity = F3(XMVectorAdd(XMVectorScale(up, RandRange(2.f, 6.f)), XMVectorScale(XMVectorSetY(RandUnit(), 0.f), 1.6f)));
			d.Drag = 0.7f; d.Gravity = -0.05f;
			d.Size0 = RandRange(2.5f, 4.f); d.Size1 = RandRange(8.f, 12.f);
			d.Life = RandRange(4.f, 7.f);
			d.Delay = RandRange(0.2f, 0.6f);
			const float g = RandRange(0.17f, 0.3f);
			d.Color = { g, g * 0.94f, g * 0.88f, 0.7f };
			d.Rotation = RandRange(0.f, XM_2PI); d.Spin = RandRange(-0.3f, 0.3f);
			R->Emit_Particle(d);
		}
	}
}

// Handle_S_BULLET_ADD 와 같은 연출 + 머즐 플래시 점광원
void CBulletPath::Spawn_Shot(uint8 ownerTankIndex, _fvector vPos, _fvector vDir)
{
	CGameInstance* pGameInstance = CGameInstance::Get_Instance();

	CBulletPath::BulletPathstr bps;
	bps.OwnerTankIndex = ownerTankIndex;
	bps.Dir = vDir;
	bps.Pos = vPos;
	pGameInstance->AddObject("BulletPath", "BulletPath", &bps);

	const float PosX = XMVectorGetX(vPos);
	const float PosY = XMVectorGetY(vPos);
	const float PosZ = XMVectorGetZ(vPos);

	// 9주차: 예전 연기 빌보드 3장 → 파티클 발사 이펙트
	if (CRenderer* pRenderer = pGameInstance->Get_MainRenderer())
		Emit_MuzzleFX(pRenderer, vPos, vDir);

	auto* FM = FMOD_Manager::Get_Instance();
	AudioVec3 p{ PosX, PosY, PosZ };
	AudioVec3 v{ 0, 0, 0 };
	FMOD::Channel* ch = nullptr;
	if (FM->Play3D_ReturnChannel("Tank_Shot", p, v, &ch, /*volume=*/0.4f, /*paused=*/false) && ch) {
		float pitch = 0.98f + (rand() / (float)RAND_MAX) * (1.02f - 0.98f);
		ch->setPitch(pitch);
	}

	Add_MuzzleFlashLight(vPos);
}

// Handle_S_WEAPON_HIT 와 같은 연출 + 폭발 점광원
void CBulletPath::Spawn_Explosion(_fvector vPos)
{
	// 9주차: 예전 스프라이트 시트 빌보드 → 파티클 폭발 이펙트
	if (CRenderer* pRenderer = CGameInstance::Get_Instance()->Get_MainRenderer())
		Emit_ExplosionFX(pRenderer, vPos);

	// 7주차: 폭발이 연막을 밀어낸다 (반지름 5.5m 구멍, 3초 동안 다시 메워짐)
	_float3 blast;
	XMStoreFloat3(&blast, vPos);
	CGameInstance::Get_Instance()->Get_MainRenderer()->Add_SmokeHole(0, blast, blast, 5.5f);

	auto* FM = FMOD_Manager::Get_Instance();
	AudioVec3 p{ XMVectorGetX(vPos), XMVectorGetY(vPos), XMVectorGetZ(vPos) };
	AudioVec3 v{ 0, 0, 0 };
	FMOD::Channel* ch = nullptr;
	if (FM->Play3D_ReturnChannel("Explosion", p, v, &ch, /*volume=*/2.f, /*paused=*/false) && ch) {
		float pitch = 0.97f + (rand() / (float)RAND_MAX) * (1.03f - 0.97f);
		ch->setPitch(pitch);
	}

	Add_ExplosionLight(vPos);
}

void CBulletPath::Free()
{
	Safe_Release(m_VIBuffer);

	__super::Free();
}

CBulletPath* CBulletPath::Create()
{
	CBulletPath* pInstance = new CBulletPath;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CRenderObject* CBulletPath::Clone(void* pArg)
{
	CBulletPath* pInstance = new CBulletPath(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}
