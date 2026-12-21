#include "Client_pch.h"
#include "Tank.h"
#include "Client_Defines.h"
#include "GameInstance.h"
#include "ClientPacketHandler.h"
#include "Network_Manager.h"
#include "UIReloading.h"
#include "UISelectPos.h"
#include "BulletPath.h"
#include "Drone.h"
#include "AirDrop.h"
#include "FMOD_Manager.h"
#include "Camera_Free.h"
#include "Terrain.h"
#include "OfflineMatch.h"



static inline AudioVec3 ToAudio(const XMFLOAT3& v) { return AudioVec3(v.x, v.y, v.z); }
static inline AudioVec3 ToAudio(const XMVECTOR& v) { XMFLOAT3 t; XMStoreFloat3(&t, v); return ToAudio(t); }

/*  이 클라가 서버로 상태를 올리는 주기. 렌더 프레임과 무관하다.
	서버 틱이 60Hz 라 그보다 자주 보내봐야 다음 틱 전에 덮여서 그냥 버려진다.
	30Hz 로 둔 것은 여유(틱 하나를 놓쳐도 다음 게 곧 온다)와 트래픽 사이의 타협이고,
	수신측 보간이 들어간 뒤라 화면에서는 165Hz 와 구분되지 않는다.
	(나머지 네트워크 상수는 Update_NetInterpolation 위의 익명 namespace 에 있다) */
static const float NET_SEND_INTERVAL = 1.f / 30.f;



CTank::CTank() : CRenderObject()
{
	_isSpawn = true;
}

CTank::CTank(CTank& rhs) : CRenderObject(rhs)
{
	_isSpawn = true;
}

void CTank::Set_Team(int Team)
{

	m_VIBuffer->Set_Team(Team);
}

HRESULT CTank::Initialize_Prototype()
{


	__super::Initialize_Prototype();

	matindex = CGameInstance::Get_Instance()->Get_Mat_Size();

	MaterialData mat{};
	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glacis_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Glacis_Plate_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glacis_D", L"../bin/Models/TankDDS/M1A2_Glacis_Plate_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glacis_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Glacis_Plate_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glacis_N", L"../bin/Models/TankDDS/M1A2_Glacis_Plate_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Glacis", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glass_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Glass_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glass_D", L"../bin/Models/TankDDS/M1A2_Glass_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glass_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Glass_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Glass_N", L"../bin/Models/TankDDS/M1A2_Glass_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Glass", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Fence_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Fences_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Fence_D", L"../bin/Models/TankDDS/M1A2_Fences_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Fence_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Fences_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Fence_N", L"../bin/Models/TankDDS/M1A2_Fences_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Fence", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Wheels_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Wheels_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Wheels_D", L"../bin/Models/TankDDS/M1A2_Wheels_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Wheels_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Wheels_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Wheels_N", L"../bin/Models/TankDDS/M1A2_Wheels_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Wheels", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Turret_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Turret_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Turret_D", L"../bin/Models/TankDDS/M1A2_Turret_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Turret_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Turret_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Turret_N", L"../bin/Models/TankDDS/M1A2_Turret_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Turret", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_W_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_W_Base_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_W_D", L"../bin/Models/TankDDS/M1A2_W_Base_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_W_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_W_Base_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_W_N", L"../bin/Models/TankDDS/M1A2_W_Base_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_W", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Sprocket_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Sprocket_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Sprocket_D", L"../bin/Models/TankDDS/M1A2_Sprocket_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Sprocket_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Sprocket_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Sprocket_N", L"../bin/Models/TankDDS/M1A2_Sprocket_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Sprocket", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Tracks_D", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Tracks_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Tracks_D", L"../bin/Models/TankDDS/M1A2_Tracks_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Tracks_N", CTexture::Create(L"../bin/Models/TankDDS/M1A2_Tracks_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_Tracks_N", L"../bin/Models/TankDDS/M1A2_Tracks_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_Tracks", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M250_D", CTexture::Create(L"../bin/Models/TankDDS/M2-50_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M250_D", L"../bin/Models/TankDDS/M2-50_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M250_N", CTexture::Create(L"../bin/Models/TankDDS/M2-50_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M250_N", L"../bin/Models/TankDDS/M2-50_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_M250", mat);

	//mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M240P_D", CTexture::Create(L"../bin/Models/TankDDS/M240P_Base_color.dds"));
	mat.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M240P_D", L"../bin/Models/TankDDS/M240P_Base_color.dds");
	//mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M240P_N", CTexture::Create(L"../bin/Models/TankDDS/M240P_Normal.dds"));
	mat.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("Tank_M240P_N", L"../bin/Models/TankDDS/M240P_Normal.dds");
	CGameInstance::Get_Instance()->Add_Material("Tank_M240P", mat);

	Load_TrackRig();	/* 궤도 링크 이동용 리그 (모든 탱크가 같은 GPU 버퍼를 쓴다) */

	return S_OK;
}

HRESULT CTank::Initialize(void* pArg)
{
	m_RG = CRenderer::RG_NONBLEND;

	__super::Initialize(pArg);

	//CModel* pModel = (CModel*)m_GameInstance->Get_Component("ModelCom");
	m_VIBuffer = (CModel*)m_GameInstance->Get_Component("ModelCom");

	m_VIBuffer->Set_MatOffsets(matindex);

	/* 바퀴 본 행렬이 매 프레임 PhysX 값으로 덮이기 전인 '지금' 쉴 때 위치를 받아둬야 한다.
	   LateTick 에서 부르면 이미 덮인 뒤라 값이 전부 0 이 된다. */
	Ready_Track_Sag();

	m_pPhysicsEngine = MyPhysicsEngine::CMyPhysicsEngine::Get_Instance();

	Set_Team(1);
	//set_Spawn(false);
	is_RespawnArea_choiced = false;
	Initialize_For_PosinQuad();

	return S_OK;
}

void CTank::Initialize_For_PosinQuad()
{
	m_CBBindingQuad = (CBBinding*)m_GameInstance->Get_Component("CBBindingCom", nullptr);
	MaterialData mat{};

	//mat.DiffuseMapIndex = m_GameInstance->Add_Texture("Posin", CTexture::Create(L"../bin/Models/FinalUI/cross.dds"));
	mat.DiffuseMapIndex = m_GameInstance->Add_Texture("Posin", L"../bin/Models/FinalUI/cross.dds");

	m_CBBindingQuad->Set_MaterialIndex(m_GameInstance->Add_Material("PosinMat", mat));

	m_VIBufferQuad = (CVIBuffer_Quad*)m_GameInstance->Get_Component("VIBuffer_QuadCom");

	m_QuadWorldTransform = (CTransform*)m_GameInstance->Get_Component("TransformCom", nullptr);

	m_QuadTexTransform = (CTransform*)m_GameInstance->Get_Component("TransformCom", nullptr);
}

void CTank::Tick(float fTimeDelta)
{
	if (_myPlayer) {
		Update_TestPointLights();
		Update_SmokeThrow();
		UpdateAirDropCooldown(fTimeDelta);
		_shootTimer += fTimeDelta;

		if (!_isSpawn)
		{
			_respawnTimer += fTimeDelta;
			if (_respawnTimer >= 5.f)
			{
				if(Network_Manager::GetInstance()->MyPosMode != POS_POSU)
					setRespawn();
			}
			return;
		}


		switch (Network_Manager::GetInstance()->MyPosMode) {
		case POS_MASTER: {
			
			Master_Pos_KeyInput();

		}
			 break;
		case POS_DRIVER: {

			Driver_Pos_KeyInput();

		}
			break;
		case POS_POSU: {

			POSU_Pos_KeyInput();

		}
			break;
		default:
			break;

		}

	}
	
}


void CTank::LateTick(float fTimeDelta)
{

	/* 남의 탱크가 파괴된 동안은 그리지 않는다 (싱글플레이 AI. 멀티의 남의 탱크는 _isSpawn 이 늘 true 라 그대로) */
	if (!_myPlayer && !_isSpawn)
		return;

	/* 렌더 그룹 등록(__super::LateTick)은 맨 끝으로 옮겼다: 이번 프레임 뼈 행렬이 다 나온 뒤에 제출해야 해서 */

	/*  ★ 반드시 Set_Tank_Element_from_ServerData() 보다 먼저 부를 것.
		그 함수가 m_TransformCom / m_fPotapRotation 을 읽어 뼈에 꽂으므로,
		여기서 이번 프레임 값을 만들어 두지 않으면 보간이 한 프레임 늦게 반영된다.  */
	Update_NetInterpolation(fTimeDelta);

	if (_myPlayer) {

		/*  송신 주기를 렌더 프레임에서 떼어낸다.
			예전엔 프레임마다 보냈는데(165fps = 초당 165번) 서버는 60Hz 로 도니
			보낸 것의 2/3 는 다음 틱 전에 덮여 그냥 버려졌다.
			수신측 보간이 들어갔으므로 30Hz 로 낮춰도 화면에서 티가 나지 않는다.
			★ 발사(SendShootDataToServer)는 여기 걸지 말 것 - 그건 주기적 상태가
			   아니라 사건이라, 늦추면 그대로 조작 지연이 된다.                   */
		m_fNetSendTimer += fTimeDelta;

		const bool isSendTurn = (m_fNetSendTimer >= NET_SEND_INTERVAL);
		if (isSendTurn)
		{
			m_fNetSendTimer -= NET_SEND_INTERVAL;

			/* 프레임이 크게 밀렸다면 밀린 만큼 몰아 보내지 않는다(따라잡아도 의미 없는 과거 상태다) */
			if (m_fNetSendTimer > NET_SEND_INTERVAL)
				m_fNetSendTimer = 0.f;
		}

		const bool isSendable = Network_Manager::GetInstance()->isConnected() && isSendTurn;

		switch (Network_Manager::GetInstance()->MyPosMode) {
		case POS_MASTER: {
			RotPotap_And_Posin(fTimeDelta);
			Set_Tank_Element_from_Engine();
			Tick_For_Posin_Image(fTimeDelta);
			ErrorRespawn();

			if (Network_Manager::GetInstance()->MyControlTarget != CONTROL_DRONE) {
				if (m_GameInstance->Mouse_Down(1)) {
					m_isFPS = !m_isFPS;
				}
			}
			if (isSendable)
				SendMyStateToServer();

		}
					   break;
		case POS_DRIVER: {
			Set_Tank_Element_from_Engine();
			ErrorRespawn();
			if (isSendable)
				SendPosData();

		}
					   break;
		case POS_POSU: {

			Set_Tank_Element_from_ServerData();
			Tick_For_Posin_Image(fTimeDelta);
			RotPotap_And_Posin(fTimeDelta);
			if (isSendable)
				SendPosinData();

		}
					 break;
		default:
			break;

		}
	}
	else {

		Set_Tank_Element_from_ServerData();

	}



	UpdateAudio(fTimeDelta);

	/* 뼈 행렬(m_VIBuffer->Update)이 위 Set_Tank_Element_* 에서 끝났으니 여기서 그리기 방식을 고른다 */
	if (Is_PosinImageView())
		__super::LateTick(fTimeDelta);		// 예전 경로: RG_NONBLEND → Render() (포신 조준 화면, 팀원 코드 그대로)
	else
		Submit_Meshes();					// 오브젝트 버퍼 + ExecuteIndirect

}

bool CTank::Is_PosinImageView() const
{
	if (!_myPlayer)
		return false;

	const auto PosMode = Network_Manager::GetInstance()->MyPosMode;
	return (PosMode == POS_MASTER || PosMode == POS_POSU)
		&& Network_Manager::GetInstance()->MyControlTarget == CONTROL_POSIN;
}

void CTank::Submit_Meshes()
{
	/* Render() 의 평소 경로와 같은 메시: 0~54 중 6~12, 15~21 제외. 궤도 메시는 CModel 이 변형 값도 같이 넘긴다 */
	for (_uint i = 0; i < 55; ++i)
	{
		if ((i >= 6 && i <= 12) || (i >= 15 && i <= 21))
			continue;
		m_VIBuffer->Submit_Mesh(m_RendererCom, i);
	}
}



void CTank::Render()
{

	if (_myPlayer) {

		switch (Network_Manager::GetInstance()->MyPosMode) {
		case POS_MASTER:
		{
			if (Network_Manager::GetInstance()->MyControlTarget==CONTROL_POSIN) {

				/* 이 탱크는 RG_NONBLEND(LateTick) 와 RG_UI(Tick_For_Posin_Image) 둘 다에 등록돼 있다.
				   [수정 전] 호출 횟수를 셌다: 한 프레임에 그림자 1 + 메인 1 + UI 1 = 3번이라고 보고 1·2번째는 포신, 3번째는 조준 사각형.
				   8주차 CSM 으로 그림자 패스가 캐스케이드마다 3번 돌면서 한 프레임 5번이 됐고, 세는 순서가 프레임마다 밀려
				   3프레임 주기로 포신이 빠지거나 UI 패스에 그려지고 조준 사각형이 씬에 그려졌다(포신이 깜빡이고 반투명해 보임).
				   → 지금 어느 그룹을 그리는 중인지 렌더러에 묻는다 */
				if (m_RendererCom->Is_RenderingUI())
					Render_For_Posin_Image();		// RG_UI: 조준 사각형
				else
					m_VIBuffer->Render(50);			// RG_NONBLEND: 그림자 캐스케이드마다 + 메인 패스 (포신만)
			}
			else
			{
				for (int i = 0; i < 55; ++i)
				{
					if (!((i >= 6 && i <= 12) || (i >= 15 && i <= 21)))
					{
						m_VIBuffer->Render(i);
					}
				}
			}


		}
			break;
		case POS_DRIVER:
		{
			for (int i = 0; i < 55; ++i)
			{
				if (!((i >= 6 && i <= 12) || (i >= 15 && i <= 21)))
				{
					m_VIBuffer->Render(i);
				}
			}
		}
			break;
		case POS_POSU:
		{
			if (Network_Manager::GetInstance()->MyControlTarget == CONTROL_POSIN) {
				Render_For_Posin_Image();
			}
			else {
				for (int i = 0; i < 55; ++i)
				{
					if (!((i >= 6 && i <= 12) || (i >= 15 && i <= 21)))
					{
						m_VIBuffer->Render(i);
					}
				
				}
			}
		}
			break;
		default:
			break;
		}

	}
	else {

		for (int i = 0; i < 55; ++i)
		{
			if (!((i >= 6 && i <= 12) || (i >= 15 && i <= 21)))
			{
				m_VIBuffer->Render(i);
			}
		}
	}

}

void CTank::Set_PotapRotation(float fDegree)
{
	m_fCamPotapRot = fDegree;
}

void CTank::Set_PoSinpRotation(float fDegree)
{
	m_fCamPosinRot = fDegree;
}

void CTank::Set_Other_PotapRotation(float fDegree)
{
	m_fPotapRotation = fDegree;
}

void CTank::Set_Other_PoSinpRotation(float fDegree)
{
	m_fPosinRotation = fDegree;
}


void CTank::Set_Potap_For_Driver(float fDegree) {
	
	m_fPotapRotation = fDegree;
}

void CTank::Set_Posin_For_Driver(float fDegree)
{
	m_fPosinRotation = fDegree;
}

void CTank::Set_ShotDir(XMVECTOR Vec)
{
	vShotDir = Vec;
}

void CTank::Set_ShotMatrix(_matrix mat)
{
	ShotMatrix = mat;
}

void CTank::Respawn()
{
	if (_respawnTimer >= 5.f) {
		_respawnTimer = 0.f;

		_isSpawn = true;
	}

}

void CTank::Free()
{
	__super::Free();
	Safe_Release(m_VIBuffer);
	Safe_Release(m_CBBindingQuad);
	Safe_Release(m_VIBufferQuad);
	Safe_Release(m_QuadWorldTransform);
	Safe_Release(m_QuadTexTransform);
}

CTank* CTank::Create()
{
	CTank* pInstance = new CTank;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CRenderObject* CTank::Clone(void* pArg)
{
	CTank* pInstance = new CTank(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}

void CTank::OnSpawnAudio()
{
	if (!_myPlayer) {
		// 혹시 복제/상태 전환으로 남아있던 채널 정리
		if (_engineCh) { _engineCh->stop(); _engineCh = nullptr; }
		if (_trackCh) { _trackCh->stop();  _trackCh = nullptr; }
		return;
	}

	if (_engineCh && _trackCh) return; // 이미 생성됨

	// 현재 위치
	_vector posV = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	XMFLOAT3 cur; XMStoreFloat3(&cur, posV);
	AudioVec3 p{ cur.x, cur.y, cur.z };
	AudioVec3 v{ 0,0,0 };

	// 엔진/궤도 루프 채널 생성(0 볼륨으로 시작 후 UpdateAudio에서 조절)
	if (!_engineCh)
		FMOD_Manager::Get_Instance()->Play3D_ReturnChannel("Tank_Engine_Sound", p, v, &_engineCh, 0.0f, false);
	if (!_trackCh)
		FMOD_Manager::Get_Instance()->Play3D_ReturnChannel("Tank_Track_Sound", p, v, &_trackCh, 0.0f, false);

}

void CTank::OnDespawnAudio()
{
	if (_engineCh) { _engineCh->stop(); _engineCh = nullptr; }
	if (_trackCh) { _trackCh->stop();  _trackCh = nullptr; }
}

void CTank::UpdateAudio(float dt)
{
	if (!_myPlayer || !_isSpawn) return;

	// 내 오디오 채널이 아직 없으면 생성(최초 1회)
	if (!_engineCh || !_trackCh) OnSpawnAudio();

	


	if (Network_Manager::GetInstance()->MyPosMode == POS_POSU && _useNetMix)
	{
		_netHoldT += dt;
		if (_netHoldT > 0.25f) {
			_useNetMix = false;
		}
		else {
			AudioVec3 p = ToAudio(m_TransformCom->Get_State(CTransform::STATE_POSITION));
			FMOD_VECTOR fp{ p.x,p.y,p.z }, fv{ 0,0,0 };
			if (_engineCh) { _engineCh->set3DAttributes(&fp, &fv); _engineCh->setVolume(_netEngVol); _engineCh->setPitch(_netEngPit); }
			if (_trackCh) { _trackCh->set3DAttributes(&fp, &fv); _trackCh->setVolume(_netTrkVol); _trackCh->setPitch(_netTrkPit); }
			return;
		}
	}
	else {

		bool anyDrive = (m_TankConsrolState.leftThrust || m_TankConsrolState.rightThrust ||
			m_TankConsrolState.leftReverse || m_TankConsrolState.rightReverse);
		SetIsMoving(anyDrive);
		SetRpmInput01(anyDrive ? 1.0f : 0.0f);

		// 2) RPM 스무딩
		float target = _rpmInput;
		const float up = _rpmRise * dt;
		const float down = _rpmFall * dt;

		if (_rpmSm < target) {
			_rpmSm = (std::min)(_rpmSm + up, target);     // 상승: target을 넘지 않게
		}
		else if (_rpmSm > target) {
			_rpmSm = (std::max)(_rpmSm - down, target);   // 감속: target 밑으로 떨어지지 않게
		}

		// 3) 현재 3D 위치/속도 적용
		AudioVec3 p = ToAudio(m_TransformCom->Get_State(CTransform::STATE_POSITION));
		AudioVec3 v = AudioVec3(0, 0, 0); // 물리 속도 벡터가 있으면 대입
		if (_engineCh) { FMOD_VECTOR fp{ p.x,p.y,p.z }, fv{ v.x,v.y,v.z }; _engineCh->set3DAttributes(&fp, &fv); }
		if (_trackCh) { FMOD_VECTOR fp{ p.x,p.y,p.z }, fv{ v.x,v.y,v.z }; _trackCh->set3DAttributes(&fp, &fv); }

		// 4) 엔진: 볼륨/피치는 RPM 기반
		//if (_engineCh) {
		//	float enginevol = _engineVolBase + _engineVolGain * _rpmSm;                         // 0.35 ~ 0.80
		//	float pitch = _enginePitchLo + (_enginePitchHi - _enginePitchLo) * _rpmSm;      // 0.95 ~ 1.30
		//	_engineCh->setVolume(enginevol);
		//	_engineCh->setPitch(pitch);
		//}

		//// 5) 궤도: 움직일 때만 들리게(볼륨/피치도 RPM 기반)
		//if (_trackCh) {
		//	float moveGate = _isMoving ? 1.0f : 0.0f;
		//	float drive = moveGate * (0.25f + 0.75f * _rpmSm); // 이동 중 최소 볼륨 보장
		//	float vol = (_trackVolBase + _trackVolGain * drive) * _trackMixGain;
		//	float pitch = _trackPitchLo + (_trackPitchHi - _trackPitchLo) * _rpmSm;


		//	_trackCh->setVolume(vol);
		//	_trackCh->setPitch(pitch);
		//}

		float engVol = _engineVolBase + _engineVolGain * _rpmSm;
		float engPit = _enginePitchLo + (_enginePitchHi - _enginePitchLo) * _rpmSm;

		float moveGate = _isMoving ? 1.0f : 0.0f;
		float drive = moveGate * (0.25f + 0.75f * _rpmSm);
		float trkVol = (_trackVolBase + _trackVolGain * drive) * _trackMixGain;
		float trkPit = _trackPitchLo + (_trackPitchHi - _trackPitchLo) * _rpmSm;

		if (_engineCh) { _engineCh->setVolume(engVol); _engineCh->setPitch(engPit); }
		if (_trackCh) { _trackCh->setVolume(trkVol); _trackCh->setPitch(trkPit); }

		if (!Network_Manager::GetInstance()->isConnected()) return;

		auto sendBuffer = ClientPacketHandler::Make_C_SOUND(engVol, engPit, trkVol, trkPit); // 숫자 그대로
		Network_Manager::GetInstance()->Send(sendBuffer);

	}

}

void CTank::SetSoundData(float engVol, float engPit, float trkVol, float trkPit)
{

	_netEngVol = engVol;
	_netEngPit = engPit;
	_netTrkVol = trkVol;
	_netTrkPit = trkPit;
	_useNetMix = true;
	_netHoldT = 0.f;
}


void CTank::RotPotap_And_Posin(float fTimeDelta)
{

	if (m_fPotapRotation <= m_fCamPotapRot - 0.5f)
		m_fPotapRotation += 20.f * fTimeDelta;
	else if (m_fPotapRotation >= m_fCamPotapRot + 0.5f)
		m_fPotapRotation -= 20.f * fTimeDelta;
	else
		m_fPotapRotation = m_fCamPotapRot;

	if (m_fPosinRotation <= m_fCamPosinRot - 0.5f)
		m_fPosinRotation += 20.f * fTimeDelta;
	else if (m_fPosinRotation >= m_fCamPosinRot + 0.5f)
		m_fPosinRotation -= 20.f * fTimeDelta;
	else
		m_fPosinRotation = m_fCamPosinRot;
}

void CTank::Request_Air_Drop()
{

	if (!_airdropMode) return;     // 모드일 때만 입력 처리
	if (!_airdropReady) return;    // 쿨타임 중 차단

	for (uint8 slot = 1; slot <= 9; ++slot)
	{
		char key = '0' + slot; // '1'~'9'
		if (m_GameInstance->Key_Down(key))
		{
			if (Network_Manager::GetInstance()->isConnected())
			{
				auto sendBuffer = ClientPacketHandler::Make_C_AIRDROP(slot); // 숫자 그대로
				Network_Manager::GetInstance()->Send(sendBuffer);
			}
			else	// 싱글플레이: 서버의 CreateBomb 을 COfflineMatch 가 대신한다 (폭격기 + 폭탄 12개)
				COfflineMatch::Get_Instance()->Request_AirDrop(Network_Manager::GetInstance()->GetMyTankIndex(), slot);

			// 쿨타임 시작
			_airdropReady = false;
			_airdropTimer = 0.f;

			// TODOUI: 성공 효과, 알림 등
			Exit_AirDropMode(); // 1회 선택 후 모드 종료
			break;
		}
	}

	// 취소 키(ESC)로 모드 종료 옵션
	if (m_GameInstance->Key_Down(27)) { // 27 == ESC
		Exit_AirDropMode();
	}
}

void CTank::Enter_Air_DropMode()
{
	if (CanEnterAirDropMode()) {
		Start_AirDropMode();
		// UI가 떠 있는 동안 숫자키 입력을 받음
		Request_Air_Drop();
	}
	else {
		// TODOUI: 쿨타임 남았거나 조건 미충족 메시지
		// 예) 남은 쿨타임 표시도 가능: AIRDROP_COOLDOWN_SEC - _airdropTimer
	}

}

void CTank::UpdateAirDropCooldown(float dt)
{
	if (_airdropReady) return;
	_airdropTimer += dt;
	if (_airdropTimer >= AIRDROP_COOLDOWN_SEC) {
		_airdropTimer = 0.f;
		_airdropReady = true;
		// TODOUI: UI에 "에어드랍 준비 완료" 같은 표시 가능
	}
}

bool CTank::CanEnterAirDropMode() const
{
	if (!_isSpawn) return false;
	/* 예전엔 오프라인이면 쿨타임 없이 true 였다(UI 확인용). 이제 싱글에서도 폭탄이 실제로 떨어지므로 쿨타임을 지킨다 */
	if (!_airdropReady) return false;
	//if (Network_Manager::GetInstance()->MyControlTarget != CONTROL_POSIN) return false;
	return true;
}

void CTank::Start_AirDropMode()
{
	_airdropMode = true;
	((CUI_AirDrop*)(CGameInstance::Get_Instance()->GetGameObject("UI", UI_AIRDROP)))->set_render();
	// TODOUI: 에어드랍 영역 선택 UI 켜기
}

void CTank::Exit_AirDropMode()
{
	_airdropMode = false;
	((CUI_AirDrop*)(CGameInstance::Get_Instance()->GetGameObject("UI", UI_AIRDROP)))->set_render_off();
	// TODOUI: 에어드랍 선택 UI 끄기
}

void CTank::Master_Pos_KeyInput()
{
	if (Network_Manager::GetInstance()->MyControlTarget == CONTROL_TANK) {
		if (m_GameInstance->Key_Down('M')) {
			_respawnTimer = 0.f;
			_isSpawn = false;
		}

		if (m_GameInstance->Key_Down('W'))
			m_TankConsrolState.leftThrust = true;

		if (m_GameInstance->Key_Down('S'))
			m_TankConsrolState.leftBrake = true;

		if (m_GameInstance->Key_Down('R'))
			m_TankConsrolState.rightThrust = true;

		if (m_GameInstance->Key_Down('F'))
			m_TankConsrolState.rightBrake = true;

		if (m_GameInstance->Key_Down('X'))
			m_TankConsrolState.leftReverse = true;

		if (m_GameInstance->Key_Down('V'))
			m_TankConsrolState.rightReverse = true;

		if (m_GameInstance->Key_Up('W'))
			m_TankConsrolState.leftThrust = false;

		if (m_GameInstance->Key_Up('S'))
			m_TankConsrolState.leftBrake = false;

		if (m_GameInstance->Key_Up('R'))
			m_TankConsrolState.rightThrust = false;

		if (m_GameInstance->Key_Up('F'))
			m_TankConsrolState.rightBrake = false;

		if (m_GameInstance->Key_Up('X'))
			m_TankConsrolState.leftReverse = false;

		if (m_GameInstance->Key_Up('V'))
			m_TankConsrolState.rightReverse = false;


	}
	else if (Network_Manager::GetInstance()->MyControlTarget == CONTROL_POSIN) {

		if (m_GameInstance->Mouse_Down(0)) {

			if (_shootTimer >= SHOOT_INTERVAL)
			{
				if (Network_Manager::GetInstance()->isConnected()) {
					SendShootDataToServer(); // 실제 슈팅
					((CUIReloading*)m_GameInstance->GetGameObject("UI", UI_RELOADING))->Set_Reloading();
					dynamic_cast<CCamera_Free*>(m_GameInstance->GetGameObject("Camera", 0))->StartShake(0.7f, 0.7f, 40.f);
					
				}
				else {
					Shoot_Offline();	// 싱글플레이: 서버 없이 바로 발사
				}
				_shootTimer = 0.f; // 타이머 초기화
			}


		}
		if (m_GameInstance->Key_Down('T')) {
			Enter_Air_DropMode();
		}
		// 모드 활성 중이면 숫자 입력 처리
		if (_airdropMode) {
			Request_Air_Drop(); // 한 번 선택되면 Exit_AirDropMode()에서 빠져나감
		}
	}
	
	m_pPhysicsEngine->Set_Tank_ControlState(m_TankConsrolState);

	const bool anyDrive =
		m_TankConsrolState.leftThrust || m_TankConsrolState.rightThrust ||
		m_TankConsrolState.leftReverse || m_TankConsrolState.rightReverse;

	SetIsMoving(anyDrive);                 // 궤도 소리 on/off 기준
	SetRpmInput01(anyDrive ? 1.0f : 0.0f);// 엔진/궤도 RPM 타깃(0~1, UpdateAudio에서 스무딩)

}

void CTank::Driver_Pos_KeyInput()
{

	if (m_GameInstance->Key_Down('W'))
		m_TankConsrolState.leftThrust = true;

	if (m_GameInstance->Key_Down('S'))
		m_TankConsrolState.leftBrake = true;

	if (m_GameInstance->Key_Down('R'))
		m_TankConsrolState.rightThrust = true;

	if (m_GameInstance->Key_Down('F'))
		m_TankConsrolState.rightBrake = true;

	if (m_GameInstance->Key_Down('X'))
		m_TankConsrolState.leftReverse = true;

	if (m_GameInstance->Key_Down('V'))
		m_TankConsrolState.rightReverse = true;

	if (m_GameInstance->Key_Up('W'))
		m_TankConsrolState.leftThrust = false;

	if (m_GameInstance->Key_Up('S'))
		m_TankConsrolState.leftBrake = false;

	if (m_GameInstance->Key_Up('R'))
		m_TankConsrolState.rightThrust = false;

	if (m_GameInstance->Key_Up('F'))
		m_TankConsrolState.rightBrake = false;

	if (m_GameInstance->Key_Up('X'))
		m_TankConsrolState.leftReverse = false;

	if (m_GameInstance->Key_Up('V'))
		m_TankConsrolState.rightReverse = false;


	m_pPhysicsEngine->Set_Tank_ControlState(m_TankConsrolState);


	const bool anyDrive =
		m_TankConsrolState.leftThrust || m_TankConsrolState.rightThrust ||
		m_TankConsrolState.leftReverse || m_TankConsrolState.rightReverse;

	SetIsMoving(anyDrive);                 // 궤도 소리 on/off 기준
	SetRpmInput01(anyDrive ? 1.0f : 0.0f);// 엔진/궤도 RPM 타깃(0~1, UpdateAudio에서 스무딩)
}

void CTank::POSU_Pos_KeyInput()
{
	if (Network_Manager::GetInstance()->MyControlTarget == CONTROL_POSIN) {

		if (m_GameInstance->Mouse_Down(0)) {
			if (_shootTimer >= SHOOT_INTERVAL)
			{
				if (Network_Manager::GetInstance()->isConnected()) {
					SendShootDataToServer();
					((CUIReloading*)m_GameInstance->GetGameObject("UI", UI_RELOADING))->Set_Reloading();
					dynamic_cast<CCamera_Free*>(m_GameInstance->GetGameObject("Camera", 0))->StartShake(0.7f, 0.7f, 40.f);
				}
				else {
					Shoot_Offline();	// 싱글플레이: 서버 없이 바로 발사
				}

				_shootTimer = 0.f;
			}

		}

		if (m_GameInstance->Key_Down('T')) {
			Enter_Air_DropMode();
		}
		// 모드 활성 중이면 숫자 입력 처리
		if (_airdropMode) {
			Request_Air_Drop(); // 한 번 선택되면 Exit_AirDropMode()에서 빠져나감
		}
	}
}

void CTank::Set_Tank_Element_from_Engine()
{
	PxMat44 pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_CHASSIS);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y, pxMat.column3.z, pxMat.column3.w)
	);

	_float4x4 matworld;
	XMStoreFloat4x4(&matworld, mat);

	m_TransformCom->Set_WorldMatrix(matworld);

#pragma region Wheel

	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_FIRST_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L1Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_SECOND_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R1Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_THIRD_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L2Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_FOURTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R2Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_FIFTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L3Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_SIXTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R3Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_LEFT_SEVENTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L4Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_FIRST_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R4Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_SECOND_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L5Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_THIRD_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R5Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_FOURTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L6Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_FIFTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R6Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_SIXTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX L7Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);

	pxMat = m_pPhysicsEngine->Get_Tank_Transform(MyPhysicsEngine::CMyPhysicsEngine::TC_RIGHT_SEVENTH_WHEEL);

	// PxMat44은 row-major 이므로 열 단위로 XMVECTOR를 생성
	XMMATRIX R7Mat = XMMATRIX(
		XMVectorSet(pxMat.column0.x, pxMat.column0.y + 0.15f, pxMat.column0.z, pxMat.column0.w),
		XMVectorSet(pxMat.column1.x, pxMat.column1.y + 0.15f, pxMat.column1.z, pxMat.column1.w),
		XMVectorSet(pxMat.column2.x, pxMat.column2.y + 0.15f, pxMat.column2.z, pxMat.column2.w),
		XMVectorSet(pxMat.column3.x, pxMat.column3.y + 0.15f, pxMat.column3.z, pxMat.column3.w)
	);
#pragma endregion


	_vector forward = m_TransformCom->Get_State(CTransform::STATE_LOOK);
	float yaw = atan2(XMVectorGetX(forward), XMVectorGetZ(forward));
	//float yawDeg = XMConvertToDegrees(yaw);

	XMMATRIX matPotap = XMMatrixRotationY(XMConvertToRadians(m_fPotapRotation - XMConvertToDegrees(yaw)));

	XMMATRIX matPosin = XMMatrixRotationY(XMConvertToRadians(m_fPosinRotation));

	//if(m_fPosinRotation  )

	/*XMMATRIX matPosinforDir = XMMatrixRotationX(-m_fPosinRotation);

	_vector worldforward = XMVectorSet(0, 0, 1, 0);
	worldforward = XMVector4Transform(worldforward, m_TransformCom->Get_WorldMatrix());
	worldforward = XMVector4Transform(worldforward, matPotap);
	worldforward = XMVector4Transform(worldforward, matPosinforDir);*/

	/*XMFLOAT3 vRight;
	XMFLOAT3 vUp;*/

	m_VIBuffer->Set_Transform_Matrix(0, mat); // Chassis
	m_VIBuffer->Set_Transform_Matrix(1, matPotap); // Potap
	//m_VIBuffer->Set_Transform_Matrix(2, matPosin);


	/* 바퀴 14개 + 궤도 2개를 여기서 한 번에 놓는다.
	   예전에는 PhysX 월드행렬을 그대로 썼는데, 그러면 바퀴가 궤도 안쪽으로 밀린다.
	   자세한 건 Update_Wheels_And_Track 주석 참고. */
	const _matrix PhysXWheelMatrices[14] =
	{
		L1Mat, L2Mat, L3Mat, L4Mat, L5Mat, L6Mat, L7Mat,
		R1Mat, R2Mat, R3Mat, R4Mat, R5Mat, R6Mat, R7Mat,
	};
	Update_Wheels_And_Track(mat, PhysXWheelMatrices);



	//   m_VIBuffer->Set_Transform_Matrix(0, m_TransformCom->Get_WorldMatrix()); // Chassis
	   //m_VIBuffer->Set_Transform_Matrix(1, m_TransformCom->Get_WorldMatrix()); // Potap

	m_VIBuffer->Invalidate_Bones();

	m_VIBuffer->Multiply_Mesh_Combined_Matrix(50, matPosin);
	m_VIBuffer->Multiply_Mesh_Combined_Matrix(51, matPosin);
	m_VIBuffer->Multiply_Mesh_Combined_Matrix(29, matPosin);

	m_VIBuffer->Update();
}

/*===========================================================================
	궤도 구부리기

	메쉬 번호는 Model.cpp 의 s_ParentOfMesh 표와 같은 순서다.
	왼쪽 바퀴는 앞에서 뒤로 24, 26, 28, 30, 32, 34, 36 이고
	오른쪽은 46, 37, 35, 33, 44, 48, 42 다 (Tank.cpp 의 L1~L7 / R1~R7 순서와 동일).
	궤도는 38(왼쪽 Chain_01), 39(오른쪽 Chain_02).
===========================================================================*/
namespace
{
	const _uint TRACK_MESH[2] = { 38, 39 };
	const _uint WHEEL_MESH[2][7] =
	{
		{ 24, 26, 28, 30, 32, 34, 36 },		/* 왼쪽  : 앞 -> 뒤 */
		{ 46, 37, 35, 33, 44, 48, 42 },		/* 오른쪽: 앞 -> 뒤 */
	};

	/* 궤도 메쉬 로컬공간에서 윗런의 높이(z). +z 가 아래쪽이라 윗런이 제일 작은 값이다.
	   M1A2 궤도 메쉬를 실측한 값이고, 모델을 바꾸면 다시 재야 한다.
	   (바닥런은 0.81 인데, 바퀴 축 높이는 바퀴 본에서 직접 구하므로 상수가 필요 없다) */
	const float TRACK_TOP_RUN_Z = -0.38f;

	/* 바퀴 회전 · 궤도 링크 이동 (12/2) */
	const _uint END_WHEEL_MESH[2][2] = { { 4, 14 }, { 3, 13 } };	/* [좌/우][앞 유동륜 Wheel_029·028, 뒤 구동륜 Sprocket] */
	const float ROAD_WHEEL_RADIUS = 0.33f;	/* 로드휠·유동륜 메시 지름 0.66 (실측) */
	const float SPROCKET_RADIUS   = 0.37f;	/* 구동륜 메시 지름 0.74 (실측) */
	const float TRACK_HALF_WIDTH  = 1.62f;	/* 좌우 궤도 중심의 x (모델 바퀴 x = ±1.61 ~ 1.63) */

	/* TankTrackRig.bin 에서 읽은 궤도별 정보. 버퍼는 모든 탱크가 같이 쓴다 (CGameInstance 소유) */
	struct TRACKRIG
	{
		bool	isReady = false;
		_uint	iLinkCount[2] = {};
		float	fPitch[2] = {};
		_uint	iBase[2] = {};		/* gTrackRig 안에서 이 궤도가 시작하는 float 번호 */
	};
	TRACKRIG g_TrackRig;

	float Frac(float x) { return x - floorf(x); }
}

/*  궤도 리그(링크 핀 경로 + 정점별 경로 위치)를 읽어 GPU 버퍼로 올린다. 굽는 도구: Client/Tools/TrackRigBaker
	파일이 없으면 궤도는 예전처럼 서 있고(링크 이동만 꺼짐) 바퀴는 그대로 돈다. */
void CTank::Load_TrackRig()
{
	static bool s_isTried = false;
	if (s_isTried)
		return;
	s_isTried = true;

	std::ifstream fin("../bin/Models/Tank/TankTrackRig.bin", std::ios::binary);
	if (!fin.is_open())
	{
		OutputDebugStringA("[Tank] TankTrackRig.bin not found - track links will not move (run Client/Tools/TrackRigBaker)\n");
		return;
	}

	char		szMagic[4] = {};
	uint32_t	iVersion = 0, iTrackCount = 0;
	fin.read(szMagic, 4);
	fin.read(reinterpret_cast<char*>(&iVersion), 4);
	fin.read(reinterpret_cast<char*>(&iTrackCount), 4);
	if (!fin || memcmp(szMagic, "TRIG", 4) != 0 || iVersion != 1 || iTrackCount != 2)
		return;

	/* 궤도마다 [원본 경로 (x, z) × 링크 수][고른 경로 × 링크 수][정점마다 경로 위치] 를 이어 붙인다 (Common.hlsl 과 같은 배치) */
	std::vector<float> Data;
	TRACKRIG Rig;
	for (uint32_t t = 0; t < iTrackCount; ++t)
	{
		uint32_t iMesh = 0, iLinks = 0, iVertices = 0;
		float fPitch = 0.f;
		fin.read(reinterpret_cast<char*>(&iMesh), 4);
		fin.read(reinterpret_cast<char*>(&iLinks), 4);
		fin.read(reinterpret_cast<char*>(&fPitch), 4);
		fin.read(reinterpret_cast<char*>(&iVertices), 4);

		const int iSide = (iMesh == TRACK_MESH[0]) ? 0 : (iMesh == TRACK_MESH[1]) ? 1 : -1;
		if (!fin || iSide < 0 || iLinks < 4 || fPitch <= 0.f)
			return;

		Rig.iBase[iSide] = static_cast<_uint>(Data.size());
		Rig.iLinkCount[iSide] = iLinks;
		Rig.fPitch[iSide] = fPitch;

		const size_t iOld = Data.size();
		const size_t iCount = size_t(iLinks) * 4 + iVertices;
		Data.resize(iOld + iCount);
		fin.read(reinterpret_cast<char*>(Data.data() + iOld), std::streamsize(iCount * sizeof(float)));
	}
	if (!fin)
		return;

	if (FAILED(CGameInstance::Get_Instance()->Create_TrackRigBuffer(Data.data(), Data.size() * sizeof(float))))
		return;

	Rig.isReady = true;
	g_TrackRig = Rig;
}

/*  이번 프레임 좌우 궤도가 지나간 거리 = 차체 전진 거리 ± 회전각 × 궤도 반폭.
	제자리 선회면 두 궤도가 반대로 돈다. 위상은 [0, 1) 로만 들고 있어서 오래 달려도 float 정밀도가 줄지 않는다.
	★ 물리 바퀴 각도(DX12Lab 은 Jolt 바퀴 각도를 썼다)가 아니라 차체 이동량에서 구한다.
	  여기 PhysX 차량은 내 탱크 하나뿐이라, 이렇게 해야 남의 탱크와 싱글 AI 도 같은 코드로 바퀴가 돈다. */
void CTank::Update_Track_Motion(_fmatrix ChassisWorld)
{
	const _vector vPos  = ChassisWorld.r[3];
	const _vector vUp   = XMVector3Normalize(ChassisWorld.r[1]);
	const _vector vLook = XMVector3Normalize(ChassisWorld.r[2]);
	const float fScale  = XMVectorGetX(XMVector3Length(ChassisWorld.r[0]));

	const _vector vPrevPos  = XMLoadFloat3(&m_vPrevChassisPos);
	const _vector vPrevLook = XMLoadFloat3(&m_vPrevChassisLook);
	const bool wasReady = m_isTrackMotionReady;

	XMStoreFloat3(&m_vPrevChassisPos, vPos);
	XMStoreFloat3(&m_vPrevChassisLook, vLook);
	m_isTrackMotionReady = true;

	const _vector vDelta = vPos - vPrevPos;
	if (!wasReady || fScale < 1e-4f || XMVectorGetX(XMVector3Length(vDelta)) > 20.f)	// 첫 프레임 · 리스폰 순간이동
		return;

	const float fForward = XMVectorGetX(XMVector3Dot(vDelta, vLook)) / fScale;			// 모델 단위
	const float fTurn = atan2f(XMVectorGetX(XMVector3Dot(XMVector3Cross(vPrevLook, vLook), vUp)),
		XMVectorGetX(XMVector3Dot(vPrevLook, vLook)));								// + = 오른쪽으로 돎

	/* 오른쪽으로 돌면 바깥쪽인 왼쪽 궤도가 더 많이 간다 */
	const float fSide[2] = { fForward + fTurn * TRACK_HALF_WIDTH, fForward - fTurn * TRACK_HALF_WIDTH };

	for (int iSide = 0; iSide < 2; ++iSide)
	{
		m_fWheelSpin[iSide] = fmodf(m_fWheelSpin[iSide] + fSide[iSide] / ROAD_WHEEL_RADIUS, XM_2PI);
		if (g_TrackRig.isReady)
			m_fTrackPhase[iSide] = Frac(m_fTrackPhase[iSide] + fSide[iSide] / g_TrackRig.fPitch[iSide]);
	}
}

/*  바퀴를 차축(모델공간 X)으로 굴린다. 바퀴 메시 원점이 바퀴 중심(로컬 x, z = 0)이라 뼈 원점을 지나는 축으로 돌리면 된다.
	행 벡터 규칙: v × (쉴 때 회전) × RotX(각도) + 쉴 때 위치. 각도가 늘면 바퀴 윗면이 +z(앞)로 간다 = 전진할 때 구르는 방향 */
_matrix CTank::Spin_Wheel(_fmatrix RestMatrix, float fAngle) const
{
	_matrix Spun = RestMatrix;
	Spun.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);
	Spun = Spun * XMMatrixRotationX(fAngle);
	Spun.r[3] = RestMatrix.r[3];
	return Spun;
}

/*  유동륜·구동륜(부모 = 차체 뼈)은 뼈 변환을 바꿔 두면 Invalidate_Bones 가 차체와 곱한다 → 반드시 그 전에 부를 것.
	궤도 링크 상수: x 위상, y 링크 수, z 버퍼 안 시작 위치, w 켜기 */
void CTank::Apply_End_Wheels_And_Links()
{
	for (int iSide = 0; iSide < 2; ++iSide)
	{
		const float fIdlerAngle = m_fWheelSpin[iSide];
		const float fSprocketAngle = m_fWheelSpin[iSide] * (ROAD_WHEEL_RADIUS / SPROCKET_RADIUS);	// 같은 궤도 속도, 반지름이 다름

		m_VIBuffer->Set_Transform_Matrix(END_WHEEL_MESH[iSide][0] + 3, Spin_Wheel(XMLoadFloat4x4(&m_EndWheelRest[iSide][0]), fIdlerAngle));
		m_VIBuffer->Set_Transform_Matrix(END_WHEEL_MESH[iSide][1] + 3, Spin_Wheel(XMLoadFloat4x4(&m_EndWheelRest[iSide][1]), fSprocketAngle));

		m_VIBuffer->Set_TrackLink(TRACK_MESH[iSide], g_TrackRig.isReady
			? _float4(m_fTrackPhase[iSide], float(g_TrackRig.iLinkCount[iSide]), float(g_TrackRig.iBase[iSide]), 1.f)
			: _float4(0.f, 0.f, 0.f, 0.f));
	}
}

void CTank::Ready_Track_Sag()
{
	/* 바퀴 본 행렬은 매 프레임 PhysX 값으로 덮이므로, 덮이기 전인 지금 쉴 때 위치를 받아둔다. */
	for (int iSide = 0; iSide < 2; ++iSide)
	{
		const _matrix TrackBone = m_VIBuffer->Get_TransformMatrix(TRACK_MESH[iSide]);
		const _matrix TrackBoneInverse = XMMatrixInverse(nullptr, TrackBone);

		float fFrontX = 0.f, fRearX = 0.f, fWheelLineZ = 0.f;

		for (_uint i = 0; i < TRACK_WHEEL_COUNT; ++i)
		{
			const _matrix WheelBone = m_VIBuffer->Get_TransformMatrix(WHEEL_MESH[iSide][i]);
			const _vector vWheelModelPos = WheelBone.r[3];

			XMStoreFloat4x4(&m_WheelRestMatrix[iSide][i], WheelBone);

			/* 같은 바퀴가 궤도 메쉬 안에서는 어디쯤인지(로컬 x, 로컬 z) */
			const _vector vWheelTrackPos = XMVector3TransformCoord(vWheelModelPos, TrackBoneInverse);

			if (i == 0)
				fFrontX = XMVectorGetX(vWheelTrackPos);
			if (i == TRACK_WHEEL_COUNT - 1)
				fRearX = XMVectorGetX(vWheelTrackPos);

			fWheelLineZ += XMVectorGetZ(vWheelTrackPos) / TRACK_WHEEL_COUNT;
		}

		/* 바퀴 축 높이(fWheelLineZ)부터 아래로는 궤도가 바퀴를 100% 따라가야 바퀴를 품는다.
		   그 위(윗런 쪽)로만 서서히 0 으로 뺀다. */
		m_TrackParam[iSide] = _float4(fFrontX, fRearX, fWheelLineZ, TRACK_TOP_RUN_Z);

		/* 유동륜·구동륜도 쉴 때 행렬을 받아 둔다 (Apply_End_Wheels_And_Links 가 매 프레임 덮어쓰므로) */
		for (int k = 0; k < 2; ++k)
			XMStoreFloat4x4(&m_EndWheelRest[iSide][k], m_VIBuffer->Get_TransformMatrix(END_WHEEL_MESH[iSide][k]));
	}

	m_isTrackSagReady = true;
}

void CTank::Update_Wheels_And_Track(_fmatrix ChassisWorld, const _matrix* pPhysXWheelMatrices)
{
	if (!m_isTrackSagReady)
		return;

	/* PhysX 가 주는 바퀴 위치는 좌우로 x = ±1.3 인데(chassisDims.x 로 계산한다),
	   모델의 바퀴는 x = ±1.61 이고 궤도 폭도 거기에 맞춰져 있다.
	   그 값을 그대로 쓰면 바퀴가 궤도 안쪽으로 0.3칸 밀려 그려져서 궤도 밖으로 삐져나온다.

	   그래서 바퀴는 '모델 제자리'에 두고, PhysX 에서는 상하 이동량(서스펜션)만 가져온다.
	   궤도도 똑같은 값으로 구부리므로 둘이 절대 어긋나지 않는다. */
	const _matrix ChassisInverse = XMMatrixInverse(nullptr, ChassisWorld);

	Update_Track_Motion(ChassisWorld);

	for (int iSide = 0; iSide < 2; ++iSide)
	{
		float fSag[TRACK_WHEEL_COUNT] = {};

		for (_uint i = 0; i < TRACK_WHEEL_COUNT; ++i)
		{
			const _matrix RestMatrix = XMLoadFloat4x4(&m_WheelRestMatrix[iSide][i]);

			/* PhysX 바퀴를 차체 기준으로 되돌려서, 쉴 때보다 얼마나 오르내렸는지만 뽑는다. */
			const _vector vPhysXModelPos = XMVector3TransformCoord(
				pPhysXWheelMatrices[iSide * TRACK_WHEEL_COUNT + i].r[3], ChassisInverse);

			fSag[i] = XMVectorGetY(vPhysXModelPos) - XMVectorGetY(RestMatrix.r[3]);

			/* 송신용으로 같이 담아둔다(int8 한 칸 = 0.0031). */
			m_WheelSagWire[iSide * TRACK_WHEEL_COUNT + i] = QuantizeWheelSag(fSag[i]);

			/* 바퀴 = 모델 제자리에서 위아래로만 이동 + 차축으로 구름 */
			_matrix WheelMatrix = RestMatrix;
			WheelMatrix.r[3] = XMVectorSetY(WheelMatrix.r[3],
				XMVectorGetY(WheelMatrix.r[3]) + fSag[i]);
			WheelMatrix = Spin_Wheel(WheelMatrix, m_fWheelSpin[iSide]);

			m_VIBuffer->Set_Transform_Matrix(WHEEL_MESH[iSide][i] + 3, WheelMatrix * ChassisWorld);
		}

		m_VIBuffer->Set_TrackSag(TRACK_MESH[iSide],
			_float4(fSag[0], fSag[1], fSag[2], fSag[3]),
			_float4(fSag[4], fSag[5], fSag[6], 1.f),		/* w = 1 : 셰이더에서 켜기 */
			m_TrackParam[iSide]);
	}

	Apply_End_Wheels_And_Links();		/* 부르는 쪽(Set_Tank_Element_from_Engine)이 이 뒤에 Invalidate_Bones 한다 */
}

/*===========================================================================
	네트워크 보간

	서버는 GAME_TICK_FPS(60) 로 S_ALL_TANK_STATE 를 보내고 화면은 165fps 로 돈다.
	받은 행렬을 그대로 Set_WorldMatrix 하면 같은 값을 2~3 프레임 붙들다가 튀어서
	원격 탱크가 뚝뚝 끊기고, 포수는 자기 차체를 서버에서 받으므로 화면 전체가 떨린다.

	여기서는 받은 값을 '목표' 로만 두고, 다음 패킷이 올 때까지 직전 값에서 목표까지
	나눠서 이동한다. 결과적으로 한 패킷 간격(≈16.7ms)만큼 과거를 그리게 되지만,
	그 대신 매 프레임 값이 갱신되므로 끊김이 사라진다.

	★ 외삽(t>1 로 계속 밀기)은 하지 않는다. 지형 위의 탱크를 미래로 밀면
	   땅이나 벽을 뚫고 들어갔다가 되돌아오는 게 더 눈에 띈다.
	   패킷이 끊긴 동안에는 마지막 값에 멈춰 있는 편이 낫다.
===========================================================================*/
namespace
{
	/* 패킷 간격의 허용 범위. 이 밖으로 나가면 순간적인 지터로 보고 잘라낸다. */
	const float NET_INTERVAL_MIN = 1.f / 120.f;
	const float NET_INTERVAL_MAX = 1.f / 15.f;

	/* 한 패킷 사이에 이만큼 튀면 이동이 아니라 순간이동(리스폰 등)으로 본다.
	   차체 길이가 9.6 이므로 그 5배. 최고속으로 달려도 한 틱에 이만큼은 못 간다. */
	const float NET_SNAP_DISTANCE = 50.f;

	/* 각도(도) 보간 - 포탑은 360도를 도므로 359 -> 1 을 짧은 쪽으로 돌려야 한다.
	   안 하면 한 바퀴 거꾸로 휙 도는 게 보인다. */
	float LerpAngleDegree(float fFrom, float fTo, float fRatio)
	{
		float fDiff = fTo - fFrom;

		while (fDiff > 180.f)	fDiff -= 360.f;
		while (fDiff < -180.f)	fDiff += 360.f;

		return fFrom + fDiff * fRatio;
	}
}

void CTank::Push_NetState(const _float4x4& World, float fPotap, float fPosin,
						  bool isChassis, bool isTurret)
{
	m_isNetChassis = isChassis;
	m_isNetTurret  = isTurret;

	FNetSnapshot New;
	New.fPotap = fPotap;
	New.fPosin = fPosin;

	_vector vScale, qRot, vPos;
	if (!XMMatrixDecompose(&vScale, &qRot, &vPos, XMLoadFloat4x4(&World)))
	{
		/* 분해가 안 되는 행렬(스케일 0 등)은 보간할 수 없다. 예전처럼 그대로 넣는다. */
		if (isChassis)
			m_TransformCom->Set_WorldMatrix(World);
		if (isTurret)
		{
			m_fPotapRotation = fPotap;
			m_fPosinRotation = fPosin;
		}
		m_isNetReady = false;
		return;
	}

	XMStoreFloat3(&New.vPos,   vPos);
	XMStoreFloat4(&New.qRot,   qRot);
	XMStoreFloat3(&New.vScale, vScale);

	/* 첫 패킷이거나 순간이동이면 보간하지 않고 그 자리에 놓는다. */
	bool isSnap = !m_isNetReady;

	if (!isSnap && isChassis)
	{
		const float fMoved = XMVectorGetX(XMVector3Length(
			XMLoadFloat3(&New.vPos) - XMLoadFloat3(&m_NetTarget.vPos)));

		if (fMoved > NET_SNAP_DISTANCE)
			isSnap = true;
	}

	if (isSnap)
	{
		m_NetPrev	 = New;
		m_NetTarget	 = New;
		m_NetDisplay = New;
		m_isNetReady = true;
	}
	else
	{
		/*  ★ 출발점은 '직전 목표' 가 아니라 '지금 화면에 그려지고 있는 값' 이다.
			두 가지가 이것 때문에 해결된다.
			 - 이전 보간이 덜 끝난 채 새 패킷이 오면, 직전 목표에서 출발할 경우
			   아직 가지도 않은 지점으로 순간이동했다가 다시 움직인다.
			 - 한 프레임에 패킷이 2개 도착하면(수신 큐가 밀렸을 때) 첫 번째 값은
			   화면에 한 번도 안 나오는데, 그걸 출발점으로 삼으면 뒤로 튄다.       */
		m_NetPrev	= m_NetDisplay;
		m_NetTarget	= New;

		/*  실제 도착 간격을 재서 평활한다. 서버 틱 지터 + 네트워크 지터가 있어
			1/60 로 고정하면 매번 조금씩 남거나 모자란다.
			단 같은 프레임에 두 번 들어온 경우(간격 0)는 표본이 아니므로 버린다.
			안 버리면 간격이 계속 짧아져서, 목표에 일찍 도착한 뒤 다음 패킷까지
			멈춰 있는 - 즉 지금 없애려는 그 끊김이 도로 생긴다.                  */
		if (m_fNetSinceRecv >= NET_INTERVAL_MIN)
		{
			const float fMeasured = min(m_fNetSinceRecv, NET_INTERVAL_MAX);
			m_fNetInterval = m_fNetInterval * 0.8f + fMeasured * 0.2f;
		}
	}

	m_fNetElapsed	= 0.f;
	m_fNetSinceRecv	= 0.f;
}

void CTank::Update_NetInterpolation(float fTimeDelta)
{
	if (!m_isNetReady)
		return;

	m_fNetSinceRecv	+= fTimeDelta;
	m_fNetElapsed	+= fTimeDelta;

	float fRatio = (m_fNetInterval > 0.f) ? (m_fNetElapsed / m_fNetInterval) : 1.f;
	if (fRatio > 1.f)
		fRatio = 1.f;			/* 외삽하지 않는다 - 위 주석 참고 */

	/* 회전은 성분을 각각 섞으면 안 된다. 직교성이 깨져 모델이 찌그러진다.
	   쿼터니언 구면보간을 쓴다(짧은 쪽으로 도는 것은 XMQuaternionSlerp 가 처리한다). */
	const _vector vPos = XMVectorLerp(
		XMLoadFloat3(&m_NetPrev.vPos), XMLoadFloat3(&m_NetTarget.vPos), fRatio);
	const _vector qRot = XMQuaternionSlerp(
		XMLoadFloat4(&m_NetPrev.qRot), XMLoadFloat4(&m_NetTarget.qRot), fRatio);
	const _vector vScale = XMVectorLerp(
		XMLoadFloat3(&m_NetPrev.vScale), XMLoadFloat3(&m_NetTarget.vScale), fRatio);

	XMStoreFloat3(&m_NetDisplay.vPos,   vPos);
	XMStoreFloat4(&m_NetDisplay.qRot,   qRot);
	XMStoreFloat3(&m_NetDisplay.vScale, vScale);

	m_NetDisplay.fPotap = LerpAngleDegree(m_NetPrev.fPotap, m_NetTarget.fPotap, fRatio);
	m_NetDisplay.fPosin = LerpAngleDegree(m_NetPrev.fPosin, m_NetTarget.fPosin, fRatio);

	/* 네트워크가 주는 부분만 돌려쓴다. 나머지는 이 클라가 직접 굴리고 있는 값이라
	   덮으면 자기 조작이 서버 왕복에 밀려 뭉개진다. */
	if (m_isNetChassis)
	{
		m_TransformCom->Set_WorldMatrix(
			XMMatrixScalingFromVector(vScale) *
			XMMatrixRotationQuaternion(qRot) *
			XMMatrixTranslationFromVector(vPos));
	}

	if (m_isNetTurret)
	{
		m_fPotapRotation = m_NetDisplay.fPotap;
		m_fPosinRotation = m_NetDisplay.fPosin;
	}
}

void CTank::Set_Tank_Element_from_ServerData()
{
	/*XMMATRIX matPotap = XMMatrixRotationY(m_fPotapRotation);

			XMMATRIX matPosin = XMMatrixRotationY(m_fPosinRotation);*/

	_vector forward = m_TransformCom->Get_State(CTransform::STATE_LOOK);
	float yaw = atan2(XMVectorGetX(forward), XMVectorGetZ(forward));
	//float yawDeg = XMConvertToDegrees(yaw);

	XMMATRIX matPotap = XMMatrixRotationY(XMConvertToRadians(m_fPotapRotation - XMConvertToDegrees(yaw)));

	XMMATRIX matPosin = XMMatrixRotationY(XMConvertToRadians(m_fPosinRotation));


	m_VIBuffer->Set_Transform_Matrix(0, m_TransformCom->Get_WorldMatrix()); // Chassis
	m_VIBuffer->Set_Transform_Matrix(1, matPotap); // Potap
	//m_VIBuffer->Set_Transform_Matrix(2, matPosin); // Posin

	/* 남의 탱크 · 싱글 AI 도 차체가 움직인 만큼 바퀴가 구르고 궤도가 돈다 (내 탱크와 같은 계산) */
	if (m_isTrackSagReady)
	{
		Update_Track_Motion(m_TransformCom->Get_WorldMatrix());
		Apply_End_Wheels_And_Links();		/* 유동륜·구동륜은 부모가 차체라 Invalidate_Bones 전에 */
	}

	//여기서 받은 데이터로 매트릭스 바꿔줌
	m_VIBuffer->Invalidate_Bones();

	/*  바퀴 14개 + 궤도.
		예전엔 여기서 바퀴를 '쉴 때 위치 × 월드행렬' 로만 놓아서, 남의 탱크는
		아무리 험한 지형을 달려도 서스펜션이 굳어 있었다(궤도도 마찬가지).
		이제 서버가 바퀴 높이를 int8 14개로 실어 보내므로 그걸 얹는다.

		★ 여기는 내 탱크의 Update_Wheels_And_Track 과 규약이 다르다.
		   저쪽은 Invalidate_Bones 앞에서 Set_Transform_Matrix(mesh + 3, ...) 을 쓰고,
		   여기는 뒤에서 Set_Combined_Matrix(mesh, ...) 를 쓴다.
		   둘 다 각자의 호출 순서에서 동작하는 것이니 섞지 말 것.               */
	const _matrix ChassisWorld = m_TransformCom->Get_WorldMatrix();

	for (int iSide = 0; iSide < 2; ++iSide)
	{
		float fSag[TRACK_WHEEL_COUNT] = {};

		for (_uint i = 0; i < TRACK_WHEEL_COUNT; ++i)
		{
			fSag[i] = DequantizeWheelSag(m_WheelSagWire[iSide * TRACK_WHEEL_COUNT + i]);

			const _uint iMesh = WHEEL_MESH[iSide][i];

			_matrix WheelMatrix = m_VIBuffer->Get_TransformMatrix(iMesh);
			WheelMatrix.r[3] = XMVectorSetY(WheelMatrix.r[3],
				XMVectorGetY(WheelMatrix.r[3]) + fSag[i]);
			WheelMatrix = Spin_Wheel(WheelMatrix, m_fWheelSpin[iSide]);

			m_VIBuffer->Set_Combined_Matrix(iMesh, WheelMatrix * ChassisWorld);
		}

		/* 궤도도 같은 값으로 구부린다(안 하면 바퀴만 움직이고 궤도가 남는다). */
		if (m_isTrackSagReady)
		{
			m_VIBuffer->Set_TrackSag(TRACK_MESH[iSide],
				_float4(fSag[0], fSag[1], fSag[2], fSag[3]),
				_float4(fSag[4], fSag[5], fSag[6], 1.f),
				m_TrackParam[iSide]);
		}
	}

	m_VIBuffer->Multiply_Mesh_Combined_Matrix(50, matPosin);
	m_VIBuffer->Multiply_Mesh_Combined_Matrix(51, matPosin);
	m_VIBuffer->Multiply_Mesh_Combined_Matrix(29, matPosin);

	((CModel*)m_VIBuffer)->Update();
}

void CTank::ErrorRespawn()
{
	_vector vCurPos = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	float y = XMVectorGetY(vCurPos);

	if (y < -60.f)
	{
		float safeX = XMVectorGetX(vCurPos);
		float safeZ = XMVectorGetZ(vCurPos);
		float safeY = 40.0f; // 안전한 높이

		// 물리 위치 재설정
		m_pPhysicsEngine->Set_Pos(safeX, safeY, safeZ);

		// Transform 동기화 (옵션, 프레임에 따라 자동 동기화 될 수도 있음)
		_vector safePos = XMVectorSet(safeX, safeY, safeZ, 1.0f);
		m_TransformCom->Set_State(CTransform::STATE_POSITION, safePos);

	}
}



void CTank::SendMyStateToServer()
{
	_float4x4 TempMat;
	XMStoreFloat4x4(&TempMat, m_TransformCom->Get_WorldMatrix());
	auto sendBuffer = ClientPacketHandler::Make_C_MOVE(TempMat, m_fPotapRotation, m_fPosinRotation, m_WheelSagWire);
	Network_Manager::GetInstance()->Send(sendBuffer);
}

void CTank::SendPosinData() {

	_float4x4 TempMat;
	XMStoreFloat4x4(&TempMat, m_TransformCom->Get_WorldMatrix());
	auto sendBuffer = ClientPacketHandler::Make_C_TANK_POSINMOVE(m_fPotapRotation, m_fPosinRotation);
	Network_Manager::GetInstance()->Send(sendBuffer);
}

void CTank::SendPosData() {

	_float4x4 TempMat;
	XMStoreFloat4x4(&TempMat, m_TransformCom->Get_WorldMatrix());
	auto sendBuffer = ClientPacketHandler::Make_C_TANK_POSMOVE(TempMat, m_WheelSagWire);
	Network_Manager::GetInstance()->Send(sendBuffer);
}

// 포구 위치 + 포신 방향. 멀티(서버로 보냄)와 싱글(바로 생성)이 같은 값을 쓰도록 분리
void CTank::Calc_ShotOriginAndDir(_vector& vPos, _vector& vDir)
{
	_vector forward = m_TransformCom->Get_State(CTransform::STATE_LOOK);
	float yaw = atan2(XMVectorGetX(forward), XMVectorGetZ(forward));

	// 1. 기준이 될 탱크의 순수 전방 벡터를 가져옵니다.
	_vector vBaseLook = XMVector3Normalize(m_TransformCom->Get_State(CTransform::STATE_LOOK));

	// 2. 포탑의 좌우 회전(Yaw) 행렬을 만듭니다.
	_matrix matYaw = XMMatrixRotationAxis(m_TransformCom->Get_State(CTransform::STATE_UP),
		XMConvertToRadians(m_fPotapRotation - XMConvertToDegrees(yaw)));

	// 3. 포신의 상하 회전(Pitch) 행렬을 만듭니다.
	_matrix matPitch = XMMatrixRotationAxis(m_TransformCom->Get_State(CTransform::STATE_RIGHT),
		XMConvertToRadians(m_fPosinRotation));

	// 4. 최종 회전 행렬 계산 (중요: Pitch를 먼저 곱하고 Yaw를 곱합니다)
	// 로컬 축 기준의 Pitch 변환이 먼저 적용되고, 그 결과가 Yaw 변환됩니다.
	_matrix matTotalRotation = matPitch * matYaw;

	// 5. 최종 방향 벡터를 계산합니다.
	// 방향 벡터에는 이동(Translation) 정보가 포함되면 안 되므로 XMVector3TransformNormal을 사용하는 것이 더 안전합니다.
	vDir = XMVector3TransformNormal(vBaseLook, matTotalRotation);

	vPos = m_TransformCom->Get_State(CTransform::STATE_POSITION) + m_TransformCom->Get_State(CTransform::STATE_UP) * 1.95f
		+ XMVector3TransformNormal(vBaseLook, matYaw) * 1.15f + vDir * 3.8f;
}

// 싱글플레이 발사: 서버가 S_BULLET_ADD 로 해 주던 일을 바로 한다 (포탄 궤적, 연기, 소리, 머즐 플래시 점광원)
// 땅에 닿으면 CBulletPath::LateTick 이 폭발과 폭발 점광원을 만든다
void CTank::Shoot_Offline()
{
	_vector vPos, vDir;
	Calc_ShotOriginAndDir(vPos, vDir);
	const int iMyTank = Network_Manager::GetInstance()->GetMyTankIndex();
	CBulletPath::Spawn_Shot(static_cast<uint8>(iMyTank), vPos, vDir);	// 궤적·연기·소리 (S_BULLET_ADD 연출)
	COfflineMatch::Get_Instance()->Add_Bullet(iMyTank, vPos, vDir);	// 판정 (서버의 C_SHOT 처리)

	if (auto* pReloading = dynamic_cast<CUIReloading*>(m_GameInstance->GetGameObject("UI", UI_RELOADING)))
		pReloading->Set_Reloading();
	if (auto* pCamera = dynamic_cast<CCamera_Free*>(m_GameInstance->GetGameObject("Camera", 0)))
		pCamera->StartShake(0.7f, 0.7f, 40.f);
}

/*----------------------------------------------------------------------------
	측정용 테스트 점광원 (P 키)
	누를 때마다 0 → 16 → 64 → 256 → 1024 개. 탱크 주변 300 x 300 범위의 지면 위에 고정으로 뿌린다
	난수 씨앗이 고정이라 같은 자리에서 누르면 매번 같은 배치 → Forward / Deferred(풀스크린) / Deferred(영역) 를
	L 키로 바꿔 가며 같은 조건으로 PIX 측정을 할 수 있다
----------------------------------------------------------------------------*/
/*----------------------------------------------------------------------------
	7주차 연막탄 (E 키): 탱크 앞 22m 지면에 터진다.
	렌더러가 그 둘레 복셀에서 플러드 필(지형에 막히면 열린 쪽으로) → 매 프레임 볼류메트릭 레이마칭
----------------------------------------------------------------------------*/
void CTank::Update_SmokeThrow()
{
	if (!m_GameInstance->Key_Down('E'))
		return;
	CTerrain* pTerrain = dynamic_cast<CTerrain*>(m_GameInstance->GetGameObject("Terrain", 0));
	if (pTerrain == nullptr)
		return;

	const float SMOKE_THROW_DISTANCE = 22.f;
	const _vector vPos = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	const _vector vLook = XMVector3Normalize(XMVectorSetY(m_TransformCom->Get_State(CTransform::STATE_LOOK), 0.f));
	_float3 center;
	XMStoreFloat3(&center, XMVectorAdd(vPos, XMVectorScale(vLook, SMOKE_THROW_DISTANCE)));
	center.y = pTerrain->Get_Terrain_Heights(center.x, center.z);

	m_GameInstance->Get_MainRenderer()->Spawn_Smoke(center,
		[pTerrain](float x, float z) { return pTerrain->Get_Terrain_Heights(x, z); });
}

void CTank::Update_TestPointLights()
{
	if (!m_GameInstance->Key_Down('P'))
		return;

	static const int kCounts[] = { 0, 16, 64, 256, 1024 };
	m_TestLightStep = (m_TestLightStep + 1) % _countof(kCounts);
	const int count = kCounts[m_TestLightStep];

	const int TEST_LIGHT_GROUP = 1;
	m_GameInstance->Remove_PointLightGroup(TEST_LIGHT_GROUP);

	CTerrain* pTerrain = dynamic_cast<CTerrain*>(m_GameInstance->GetGameObject("Terrain", 0));
	_float3 center;
	XMStoreFloat3(&center, m_TransformCom->Get_State(CTransform::STATE_POSITION));

	static const XMFLOAT3 kPalette[6] = {
		{ 3.0f, 1.2f, 0.4f }, { 0.4f, 1.0f, 3.0f }, { 0.5f, 3.0f, 0.8f },
		{ 3.0f, 0.5f, 2.0f }, { 3.0f, 2.6f, 1.0f }, { 1.0f, 2.5f, 3.0f } };

	unsigned int seed = 20261124u;
	auto rand01 = [&seed]() {
		seed = seed * 1664525u + 1013904223u;	// LCG (Numerical Recipes)
		return static_cast<float>(seed >> 8) / 16777216.f;
	};

	for (int i = 0; i < count; ++i)
	{
		const float x = center.x + (rand01() * 2.f - 1.f) * 150.f;
		const float z = center.z + (rand01() * 2.f - 1.f) * 150.f;
		const float ground = pTerrain ? pTerrain->Get_Terrain_Heights(x, z) : center.y;

		CLightMgr::POINTLIGHT_DESC desc;
		desc.Position = XMFLOAT3(x, ground + 4.f, z);
		desc.Color = kPalette[i % 6];
		desc.Radius = 15.f + rand01() * 15.f;
		desc.Duration = 0.f;					// 꺼지지 않음 (다시 P 를 누르면 지움)
		desc.Group = TEST_LIGHT_GROUP;
		m_GameInstance->Add_PointLight(desc);
	}

	wchar_t msg[64];
	swprintf_s(msg, L"[Light] test point lights = %d\n", count);
	OutputDebugStringW(msg);
}

void CTank::SendShootDataToServer()
{
	_vector vPos, vDir;
	Calc_ShotOriginAndDir(vPos, vDir);

	// 최종 결과를 _float3로 저장 (기존과 동일)
	_float3 fPos, fDir;
	XMStoreFloat3(&fPos, vPos);
	XMStoreFloat3(&fDir, vDir);


	float data[6] = {
	   fPos.x, fPos.y, fPos.z,  // 위치
	   fDir.x, fDir.y, fDir.z   // 정규화된 방향
	};

	auto sendBuffer = ClientPacketHandler::Make_C_SHOT(fPos.x, fPos.y, fPos.z,
		fDir.x, fDir.y, fDir.z);
	Network_Manager::GetInstance()->Send(sendBuffer);


}

void CTank::PushBulletMatrix(const _matrix& mat)
{
	std::lock_guard<std::mutex> lock(BulletQueueMutex);
	BulletQueue.push(mat);
}

void CTank::PopAllBulletMatrix(std::function<void(const _matrix&)> processFunc)
{
	std::lock_guard<std::mutex> lock(BulletQueueMutex);
	while (!BulletQueue.empty())
	{
		const _matrix& mat = BulletQueue.front();
		processFunc(mat);
		BulletQueue.pop();
	}
}

void CTank::Set_OtherPlayerState(_float4x4 mat, float PotapRot, float PosinRot)
{
	/* 남의 탱크 - 차체도 포탑도 전부 서버가 준다. */
	Push_NetState(mat, PotapRot, PosinRot, true, true);
}


void CTank::Set_Posin(float PotapRot, float PosinRot)
{

	Set_PotapRotation(PotapRot);
	Set_PoSinpRotation(PosinRot);

}

void CTank::Set_DriverModeData(float PotapRot, float PosinRot) {
	/* 조종수 - 차체는 자기 PhysX 가 굴리고 포탑만 짝(포수)에게서 온다.
	   차체 인자는 쓰이지 않지만(isChassis=false) 스냅샷을 채워 두기 위해 현재 값을 넘긴다. */
	_float4x4 CurWorld;
	XMStoreFloat4x4(&CurWorld, m_TransformCom->Get_WorldMatrix());

	Push_NetState(CurWorld, PotapRot, PosinRot, false, true);
}


void CTank::Set_MyPos(float x, float y, float z)
{
	m_pPhysicsEngine->Set_Pos(x, y, z);

	_vector safePos = XMVectorSet(x, y, z, 1.0f);
	m_TransformCom->Set_State(CTransform::STATE_POSITION, safePos);


}

void CTank::Set_WheelSagFromServer(const int8* pWheelSag)
{
	if (!pWheelSag)
		return;

	memcpy(m_WheelSagWire, pWheelSag, sizeof(m_WheelSagWire));
}

void CTank::SetMyMatrix(_float4x4 mat) {

	/* 포수 - 포탑은 자기가 돌리고, 자기가 타고 있는 탱크의 '차체' 를 서버에서 받는다.
	   카메라가 이 차체에 붙어 있어서, 보간이 없으면 화면 전체가 60Hz 로 계단이 진다.  */
	Push_NetState(mat, 0.f, 0.f, true, false);
}


void CTank::Tick_For_Posin_Image(float fTimeDelta)
{
	m_RendererCom->AddtoRenderObjects(m_RGQuad, this);

	m_QuadWorldTransform->Identity();

	m_QuadWorldTransform->Set_Scale(CTransform::STATE_UP, 1.7777f);

	// 여기까지는 기본으로 해줘야 하는 것.

	float angleDiffX = m_fPotapRotation - m_fCamPotapRot;
	float angleDiffY = m_fCamPosinRot - m_fPosinRotation;

	//// 스케일링.
	//if (angleDiffX == 0.f && angleDiffY == 0.f) {
	//	m_fSameTime += fTimeDelta;
	//	if (m_fSameTime > 3.f)
	//		m_fSameTime = 3.f;
	//}
	//else
	//{
	//	/*m_fSameTime -= fTimeDelta;
	//	if (m_fSameTime < 0)
	//		m_fSameTime = 0.f;*/
	//	m_fSameTime = 0.f;
	//}

	//float fScale = 1.f - m_fSameTime * 0.29f;

	m_QuadWorldTransform->Set_Scale(0.05f);

	// 위치 바꾸기
	angleDiffX /= 30.f;
	angleDiffY /= 30.f;

	m_QuadWorldTransform->Set_State(CTransform::STATE_POSITION, XMVectorSet(angleDiffX, angleDiffY, 0, 1));

	m_QuadWorldTransform->Set_State(CTransform::STATE_LOOK, XMVectorSet(0.f, 0.f, 1.f, 0.f));

	m_CBBindingQuad->Set_World_TexCoord_And_Update(m_QuadWorldTransform, m_QuadTexTransform);
}

void CTank::Render_For_Posin_Image()
{
	m_CBBindingQuad->Set_On_Shader();

	m_VIBufferQuad->Render();
}

void CTank::CheckRespawnKeyInput()
{
	if (m_GameInstance->Key_Down('1')) Choiced_Pos = 1;
	else if (m_GameInstance->Key_Down('2')) Choiced_Pos = 2;
	else if (m_GameInstance->Key_Down('3')) Choiced_Pos = 3;
	else if (m_GameInstance->Key_Down('4')) Choiced_Pos = 4;
	else if (m_GameInstance->Key_Down('5')) Choiced_Pos = 5;
	else if (m_GameInstance->Key_Down('6')) Choiced_Pos = 6;
	else if (m_GameInstance->Key_Down('7')) Choiced_Pos = 7;
	else if (m_GameInstance->Key_Down('8')) Choiced_Pos = 8;

}

void CTank::setRespawn() {
	if (!is_RespawnArea_choiced) {
		CheckRespawnKeyInput();

		if (Choiced_Pos != 0)
		{
			is_RespawnArea_choiced = true;
		}
	}
	else {
		Network_Manager::GetInstance()->ReSpawn();
		((CUISelectPos*)m_GameInstance->GetGameObject("UI", UI_SELECT_POS))->set_render_off();
		_isSpawn = true;
		_respawnTimer = 0.f;
		is_RespawnArea_choiced = false;
		XMFLOAT3 respawnPosVec;

		switch (Choiced_Pos)
		{
		case 1: respawnPosVec = XMFLOAT3(RESPAWNPOS_1); break;
		case 2: respawnPosVec = XMFLOAT3(RESPAWNPOS_2); break;
		case 3: respawnPosVec = XMFLOAT3(RESPAWNPOS_3); break;
		case 4: respawnPosVec = XMFLOAT3(RESPAWNPOS_4); break;
		case 5: respawnPosVec = XMFLOAT3(RESPAWNPOS_5); break;
		case 6: respawnPosVec = XMFLOAT3(RESPAWNPOS_6); break;
		case 7: respawnPosVec = XMFLOAT3(RESPAWNPOS_7); break;
		case 8: respawnPosVec = XMFLOAT3(RESPAWNPOS_8); break;
		default: respawnPosVec = XMFLOAT3(0.f, 40.f, 0.f); break;
		}

		// 물리엔진 위치 설정
		m_pPhysicsEngine->Set_Pos(respawnPosVec.x, respawnPosVec.y, respawnPosVec.z);

		// Transform도 이동
		_vector respawnPos = XMVectorSet(respawnPosVec.x, respawnPosVec.y, respawnPosVec.z, 1.f);
		m_TransformCom->Set_State(CTransform::STATE_POSITION, respawnPos);

		_float4x4 TempMat;
		XMStoreFloat4x4(&TempMat, m_TransformCom->Get_WorldMatrix());
		if (Network_Manager::GetInstance()->isConnected()) {
			auto sendBuffer = ClientPacketHandler::Make_C_TANK_RESPAWN(TempMat, m_fPotapRotation, m_fPosinRotation);
			Network_Manager::GetInstance()->Send(sendBuffer);
		}
		else
			COfflineMatch::Get_Instance()->On_PlayerRespawn();	// 싱글플레이: 서버의 SetTankRespawn (HP 100, 다시 판정 대상)

		dynamic_cast<CDrone*>(CGameInstance::Get_Instance()->GetGameObject("Drone", Network_Manager::GetInstance()->GetMyTankIndex()))->Set_My_DronePos_OnTank(TempMat);
		Choiced_Pos = 0;
	}
}

void CTank::setRespawnForPosinMode()
{
	_isSpawn = true;
	Network_Manager::GetInstance()->ReSpawn();
}

