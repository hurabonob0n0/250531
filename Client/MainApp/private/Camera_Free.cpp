#include "Client_pch.h"
#include "Camera_Free.h"
#include "GameInstance.h"
#include "Client_Globals.h"
#include "Terrain.h"
#include "Network_Manager.h"
#include "StateMgr.h"
CCamera_Free::CCamera_Free() : CCamera()
{
}

CCamera_Free::CCamera_Free(CCamera_Free& rhs) : CCamera(rhs)
{
}

HRESULT CCamera_Free::Initialize_Prototype()
{
	__super::Initialize_Prototype();

	return S_OK;
}

HRESULT CCamera_Free::Initialize(void* pArg)
{
	__super::Initialize(pArg);

	Set_RenderGroup(CRenderer::RG_PRIORITY);

	m_CBBindingCom = (CBBinding*)m_GameInstance->Get_Component("CBBindingCom", nullptr);

	//m_CBBindingCom->Set_MaterialIndex(m_GameInstance->Add_Texture("SkyBox", CTexture::Create(L"../bin/Models/SkyBox/desertcube1024.dds"), CTextureMgr::TT_TEXTURECUBE));
	m_CBBindingCom->Set_MaterialIndex(m_GameInstance->Add_Texture("SkyBox", L"../bin/Models/SkyBox/desertcube1024.dds", CTextureMgr::TT_TEXTURECUBE));

	CVIBuffer_Geos::BASIC_SUBMESHES BS = CVIBuffer_Geos::BS_SPHERE;

	m_VIBuffer = (CVIBuffer_Geos*)m_GameInstance->Get_Component("VIBuffer_GeosCom", &BS);


	if (Network_Manager::GetInstance()->isConnected()) {
		m_TankTransform = (CTransform*)m_GameInstance->Get_Object_Component("Tank", Network_Manager::GetInstance()->GetMyTankIndex(), "TransformCom");
		Safe_AddRef(m_TankTransform);

		m_Tank = (CTank*)m_GameInstance->GetGameObject("Tank", Network_Manager::GetInstance()->GetMyTankIndex());
		Safe_AddRef(m_Tank);
	}
	else {
		m_TankTransform = (CTransform*)m_GameInstance->Get_Object_Component("Tank", 0, "TransformCom");
		Safe_AddRef(m_TankTransform);

		m_Tank = (CTank*)m_GameInstance->GetGameObject("Tank", 0);
		Safe_AddRef(m_Tank);

	}
	m_Distance_TPS = 20.f;

	m_fYRot_TPS = 0.f;

	m_fXRot_TPS = XMConvertToRadians(12.f);		// 8주차: 0 이면 카메라가 탱크 원점 높이(지면 근처)라 조금만 울퉁불퉁해도 땅에 닿는다

	m_Distance_FPS = 50.f;

	m_fXRot_FPS = 0.f;

	m_fYRot_FPS = 0.f;

	m_TransformCom->Set_State(CTransform::STATE_POSITION, XMVectorSet(0.f, 0.f, -15.f, 1.f));

	m_Terrain = (CTerrain*)m_GameInstance->GetGameObject("Terrain", 0);

	if (Network_Manager::GetInstance()->MyPosMode == POS_POSU)
		m_PS = FPS;

	return S_OK;
}

void CCamera_Free::Tick(float fTimeDelta)
{
	/*if (m_GameInstance->Mouse_Down(2))
	{
		_uint CamIndex = 0;
		m_GameInstance->AddObject("Ping", "Ping", &CamIndex);
	}*/

	//__super::Tick(fTimeDelta);
	if (m_GameInstance->Key_Down(VK_PAUSE))
		m_isPaused = !m_isPaused;

	if (!m_isPaused) {
		if (Network_Manager::GetInstance()->MyPosMode == POS_MASTER) {

			if (m_GameInstance->Mouse_Down(1))
			{

				if (Network_Manager::GetInstance()->MyControlTarget != CONTROL_DRONE) {
					if (m_PS == FPS) {
						Network_Manager::GetInstance()->MyControlTarget = CONTROL_TANK;
						CStateMgr::Set_GameMode(GM_TPS);
						m_PS = TPS;

					}

					else if (m_PS == TPS) {
						m_PS = FPS;
						Network_Manager::GetInstance()->MyControlTarget = CONTROL_POSIN;
						CStateMgr::Set_GameMode(GM_FPS);
					}
				}
			}
		}

		switch (m_PS)
		{
		case Client::CCamera_Free::FPS:
			if (Network_Manager::GetInstance()->MyControlTarget == CONTROL_POSIN)
				Tick_For_FPS(fTimeDelta);
			break;
		case Client::CCamera_Free::TPS:
			Tick_For_TPS(fTimeDelta);
			break;

		default:
			break;
		}

	}

	ApplyCameraShake(fTimeDelta);

}

void CCamera_Free::LateTick(float fTimeDelta)
{
	m_RendererCom->AddtoRenderObjects(m_RG, this);

	_float3 Pos;

	XMStoreFloat3(&Pos, m_TransformCom->Get_State(CTransform::STATE_POSITION));

	float terrainY = m_Terrain->Get_Terrain_Heights(Pos.x, Pos.z);

	if (Pos.y <= terrainY)
		Pos.y = terrainY + 2.f;

	m_TransformCom->Set_State(CTransform::STATE_POSITION, XMVectorSet(Pos.x, Pos.y, Pos.z, 1.f));


	XMMATRIX world = XMMatrixScaling(5000.f, 5000.f, 5000.f);
	_matrix textransform = m_TexCoordTransformCom->Get_WorldMatrix();

	m_CBBindingCom->Set_CBIndex();
	m_CBBindingCom->Set_WorldMatrix(world);
	m_CBBindingCom->Set_TexCoordMatrix(textransform);
	m_CBBindingCom->Update_CBView();

	PassCBSetting();

	//__super::LateTick(fTimeDelta);
}

void CCamera_Free::Render()
{
	CD3DX12_GPU_DESCRIPTOR_HANDLE skyTexDescriptor = m_GameInstance->Get_TextureGpuHandle(m_CBBindingCom->Get_MaterialIndex());	// 여기서 MaterialIndex 는 텍스처 인덱스. 힙 칸 = 16 + 인덱스
	GETCOMMANDLIST->SetGraphicsRootDescriptorTable(3, skyTexDescriptor);

	m_CBBindingCom->Set_On_Shader();

	m_VIBuffer->Render();
}

void CCamera_Free::PassCBSetting()
{

	XMMATRIX proj;
	if (m_PS == TPS)
	{
		 proj = XMMatrixPerspectiveFovLH(
			XMConvertToRadians(60.0f), // Field of View (radian 단위)
			1.7777,               // Aspect ratio = width / height
			1.f,                     // Near clipping plane
			10000.f                       // Far clipping plane
		);
	}
	else if (m_PS == FPS)
	{
		proj = XMMatrixPerspectiveFovLH(
			XMConvertToRadians(m_Distance_FPS), // Field of View (radian 단위)
			1.7777,               // Aspect ratio = width / height
			0.01f,                     // Near clipping plane
			10000.f                       // Far clipping plane
		);
	}

	PassConstants pc{};

	XMMATRIX view = m_TransformCom->Get_WorldMatrix_Inverse();//XMLoadFloat4x4(&mView);
	//XMMATRIX view = m_TransformCom->Get_WorldMatrix();

	XMMATRIX viewProj = XMMatrixMultiply(view, proj);
	XMMATRIX invView = XMMatrixInverse(nullptr, view);
	XMMATRIX invProj = XMMatrixInverse(&XMMatrixDeterminant(proj), proj);
	XMMATRIX invViewProj = XMMatrixInverse(&XMMatrixDeterminant(viewProj), viewProj);

	XMStoreFloat4x4(&pc.View, XMMatrixTranspose(view));
	XMStoreFloat4x4(&pc.InvView, XMMatrixTranspose(invView));
	XMStoreFloat4x4(&pc.Proj, XMMatrixTranspose(proj));
	XMStoreFloat4x4(&pc.InvProj, XMMatrixTranspose(invProj));
	XMStoreFloat4x4(&pc.ViewProj, XMMatrixTranspose(viewProj));
	XMStoreFloat4x4(&pc.InvViewProj, XMMatrixTranspose(invViewProj));
	//XMStoreFloat4x4(&pc.ShadowTransform, XMMatrixTranspose(m_GameInstance->m_ShadowMap->S));
	// 8주차 CSM: 이번 프레임 카메라로 캐스케이드를 맞추고(그림자 패스 PassCB 1~3 칸도 여기서 채운다) 메인 PassCB 에 행렬·분할 깊이를 넣는다
	m_GameInstance->m_ShadowMap->Update_Cascades(view, proj);
	m_GameInstance->m_ShadowMap->Fill_PassConstants(pc);
	XMStoreFloat3(&pc.EyePosW, m_TransformCom->Get_State(CTransform::STATE_POSITION));
	pc.RenderTargetSize = XMFLOAT2((float)1920, (float)1080);
	pc.InvRenderTargetSize = XMFLOAT2(1.0f / 1920, 1.0f / 1080);
	pc.NearZ = 1.0f;
	pc.FarZ = 10000.0f;
	/*pc.AmbientLight = { 0.25f, 0.25f, 0.25f, 1.0f };*/
	pc.AmbientLight = { 0.1f, 0.1f, 0.1f, 1.0f };
	pc.Lights[0].Direction = { 0.57735f, -0.57735f, 0.57735f };
	pc.Lights[0].Strength = { 0.6f, 0.6f, 0.6f };
	//pc.Lights[0].Strength = { 0.3f, 0.3f, 0.3f };
	pc.Lights[1].Direction = { -0.57735f, -0.57735f, 0.57735f };
	pc.Lights[1].Strength = { 0.1f, 0.1f, 0.1f };
	pc.Lights[2].Direction = { 0.0f, -0.707f, -0.707f };
	pc.Lights[2].Strength = { 0.1f, 0.1f, 0.1f };

	//XMStoreFloat4x4(&pc.View, XMMatrixTranspose(view));
	//XMStoreFloat4x4(&pc.InvView, XMMatrixTranspose(invView));
	//XMStoreFloat4x4(&pc.Proj, XMMatrixTranspose(proj));
	//XMStoreFloat4x4(&pc.ViewProj, XMMatrixTranspose(viewProj));
	//XMVECTOR vec = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	//XMStoreFloat3(&pc.EyePosW, m_TransformCom->Get_State(CTransform::STATE_POSITION));
	//XMStoreFloat4x4(&pc.ShadowTransform, XMMatrixTranspose(m_GameInstance->m_ShadowMap->S));
	////XMStoreFloat4x4(&pc.ShadowTransform, m_GameInstance->m_ShadowMap->S);
	//pc.AmbientLight = { 0.25f, 0.25f, 0.25f, 1.0f };
	//pc.Lights[0].Direction = { 0.57735f, -0.57735f, 0.57735f };
	//pc.Lights[0].Strength = { 0.6f, 0.6f, 0.6f };
	//pc.Lights[1].Direction = { -0.57735f, -0.57735f, 0.57735f };
	//pc.Lights[1].Strength = { 0.3f, 0.3f, 0.3f };
	//pc.Lights[2].Direction = { 0.0f, -0.707f, -0.707f };
	//pc.Lights[2].Strength = { 0.15f, 0.15f, 0.15f };

	/* 지형이 이 값으로 청크를 절두체 컬링하고 LOD를 고른다. */
	m_GameInstance->Set_CameraViewProj(viewProj, m_TransformCom->Get_State(CTransform::STATE_POSITION));

	auto currPassCB = m_GameInstance->Get_Current_FrameResource()->m_PassCB;
	currPassCB->CopyData(0, pc);
}

/*  F7 : 스키닝 캐릭터를 옆에서 따라가는 고정 카메라 (시연 영상 촬영용).
	마우스를 무시하고 매 프레임 캐릭터 오른쪽 방향으로 일정 거리에 둬서, 걷기 동작이 항상 옆모습으로 보이게 한다.
	캐릭터가 없으면(.skm 없음) 아무 일도 안 한다.
	캐릭터 월드 행렬에는 스케일(~0.01)이 들어 있으므로 RIGHT 는 정규화하고, POSITION 은 이동 성분이라 그대로 쓴다. */
static bool  s_bOrbitCharacter = false;
static const float CHARACTER_CAM_DISTANCE = 5.f;
static const float CHARACTER_CAM_HEIGHT   = 1.6f;	// 발 기준 카메라 높이
static const float CHARACTER_CAM_TARGET_Y = 2.3f;	// 발 기준 바라보는 높이. 머리(1.8)보다 위를 봐서 화면 가운데 조준선 UI 가 캐릭터를 가리지 않게

/*  F8 : 렌더링 스크린샷용 고정 카메라. 0 끔 → 1 탱크 3/4 근접 → 2 탱크 뒤 높은 곳에서 앞쪽 점광원 영역 내려다보기
	→ 3 탱크 오른쪽 옆에서 낮게 궤도 보기(README 궤도 GIF) → 4 (8주차) 해 쪽을 보는 역광 구도(Bloom 스크린샷)
	→ 5 (9주차) 오른쪽 뒤에서 앞쪽을 보는 발사·폭발 촬영 구도 → 0. 포수 모드(우클릭)에서도 쓸 수 있다
	탱크 월드 행렬에도 스케일이 있으므로 LOOK/RIGHT 는 수평으로 눌러 정규화한다. */
static int   s_iShowcaseCam = 0;

/* 위치를 지형 위로 올린 다음 target 을 보게 한다.
   LateTick 의 바닥 검사(+1)는 회전을 그대로 두고 높이만 바꾸므로, 여기서 먼저 올려야 구도가 안 틀어진다 */
static void Place_Camera(CTransform* pTransform, CTerrain* pTerrain, _fvector vPos, _fvector vTarget, float fMinAboveGround)
{
	_vector vCam = vPos;
	if (pTerrain)
	{
		const float fGround = pTerrain->Get_Terrain_Heights(XMVectorGetX(vCam), XMVectorGetZ(vCam)) + fMinAboveGround;
		if (XMVectorGetY(vCam) < fGround)
			vCam = XMVectorSetY(vCam, fGround);
	}
	_float4x4 ident;
	XMStoreFloat4x4(&ident, XMMatrixIdentity());
	pTransform->Set_WorldMatrix(ident);
	pTransform->Set_State(CTransform::STATE_POSITION, vCam);
	pTransform->Look_At(vTarget);
}

/* F8 고정 카메라 배치 (TPS, 그리고 9주차부터 포수 모드에서도: 발사·폭발을 밖에서 찍으려고) */
static void Place_ShowcaseCamera(CTransform* m_TransformCom, CTerrain* m_Terrain, CTransform* m_TankTransform)
{
	_vector vTank  = m_TankTransform->Get_State(CTransform::STATE_POSITION);
	_vector vLook  = XMVector3Normalize(XMVectorSetY(m_TankTransform->Get_State(CTransform::STATE_LOOK), 0.f));
	_vector vRight = XMVector3Normalize(XMVectorSetY(m_TankTransform->Get_State(CTransform::STATE_RIGHT), 0.f));
	_vector vUp    = XMVectorSet(0.f, 1.f, 0.f, 0.f);

	if (s_iShowcaseCam == 1)		// 탱크 앞쪽 비스듬히, 가까이
		Place_Camera(m_TransformCom, m_Terrain, vTank + vLook * 12.f + vRight * 9.f + vUp * 4.f, vTank + vUp * 1.5f, 2.f);
	else if (s_iShowcaseCam == 2)	// 탱크 뒤 높은 곳에서 앞쪽(테스트 점광원 ±150 영역)을 내려다봄
		Place_Camera(m_TransformCom, m_Terrain, vTank - vLook * 35.f + vUp * 28.f, vTank + vLook * 25.f, 5.f);
	else if (s_iShowcaseCam == 3)	// 탱크 오른쪽 옆, 궤도 높이에서 차체를 따라감 → 궤도 링크·바퀴 움직임이 화면에 고정돼 보임
		Place_Camera(m_TransformCom, m_Terrain, vTank + vRight * 9.f + vUp * 1.5f, vTank + vUp * 0.8f, 1.f);
	else if (s_iShowcaseCam == 5)	// 9주차: 탱크 오른쪽 뒤에서 앞쪽 40 m 를 본다 (포구 이펙트와 포탄이 떨어지는 곳이 한 화면에)
		Place_Camera(m_TransformCom, m_Terrain, vTank + vRight * 16.f - vLook * 8.f + vUp * 5.f, vTank + vLook * 38.f + vUp * 2.f, 2.f);
	else
	{
		// 8주차: 해 반대편에서 탱크 너머 해를 본다 (탱크가 역광 실루엣, 해는 화면 위쪽). 해 방향 = -빛 방향 (PassCBSetting 과 같은 값)
		_vector vSun = XMVector3Normalize(XMVectorSet(-0.57735f, 0.57735f, -0.57735f, 0.f));
		_vector vSunFlat = XMVector3Normalize(XMVectorSetY(vSun, 0.f));
		_vector vCam = vTank - vSunFlat * 16.f + vUp * 2.5f;
		_vector vAim = XMVector3Normalize(vSunFlat * cosf(XMConvertToRadians(17.f)) + vUp * sinf(XMConvertToRadians(17.f)));
		Place_Camera(m_TransformCom, m_Terrain, vCam, vCam + vAim * 10.f, 1.5f);
	}
}

void CCamera_Free::Tick_For_TPS(float fTimeDelta)
{
	if (m_GameInstance->Key_Down(VK_F7))
	{
		s_bOrbitCharacter = !s_bOrbitCharacter;
		s_iShowcaseCam = 0;
	}
	if (m_GameInstance->Key_Down(VK_F8))
	{
		s_iShowcaseCam = (s_iShowcaseCam + 1) % 6;
		s_bOrbitCharacter = false;
	}

	// Get_Object_Component 는 레이어가 비어 있으면 범위 밖 접근이라 크기부터 본다
	CTransform* pCharacterTransform = (s_bOrbitCharacter && m_GameInstance->GetLayerSize("Character") > 0)
		? (CTransform*)m_GameInstance->Get_Object_Component("Character", 0, "TransformCom")
		: nullptr;

	if (pCharacterTransform)
	{
		_vector vFeet  = pCharacterTransform->Get_State(CTransform::STATE_POSITION);
		_vector vSide  = pCharacterTransform->Get_State(CTransform::STATE_RIGHT);
		vSide = XMVector3Normalize(XMVectorSetY(vSide, 0.f));

		Place_Camera(m_TransformCom, m_Terrain,
			vFeet + vSide * CHARACTER_CAM_DISTANCE + XMVectorSet(0.f, CHARACTER_CAM_HEIGHT, 0.f, 0.f),
			vFeet + XMVectorSet(0.f, CHARACTER_CAM_TARGET_Y, 0.f, 0.f), 1.f);
		return;
	}

	if (s_iShowcaseCam != 0)
	{
		Place_ShowcaseCamera(m_TransformCom, m_Terrain, m_TankTransform);
		return;
	}

	m_fYRot_TPS += m_GameInstance->Get_Mouse_XDelta() * 0.005f;
	m_fXRot_TPS += m_GameInstance->Get_Mouse_YDelta() * 0.005f;
	//m_Distance_TPS -= (float)m_GameInstance->Get_Mouse_Scroll() * 0.005f;

	// 8주차 수정: 예전 클램프 ±85 는 '도'로 쓴 값인데 m_fXRot_TPS 는 라디안이라(Orbit_For_TPS 가 라디안으로 회전) 사실상 제한이 없었다
	//   → 카메라가 땅 밑으로 내려가거나 머리 위로 넘어가 뒤집혔다. 아래 -20°(올려다보기) ~ 위 80°(내려다보기)
	m_fXRot_TPS = max(XMConvertToRadians(-20.f), min(XMConvertToRadians(80.f), m_fXRot_TPS));

	_float4x4 mat;
	XMStoreFloat4x4(&mat, XMMatrixIdentity());

	m_TransformCom->Set_WorldMatrix(mat);

	// 8주차: 회전 중심을 탱크 원점(차체 아래쪽)이 아니라 포탑 위 2.5 m 로 올린다. 암이 차체 위에서 출발해야
	//   카메라를 당겨도 차체 밑으로 들어가지 않는다 (스프링 암의 소켓 오프셋)
	const float TPS_PIVOT_HEIGHT = 2.5f;
	_vector TankPos = m_TankTransform->Get_State(CTransform::STATE_POSITION) + XMVectorSet(0.f, TPS_PIVOT_HEIGHT, 0.f, 0.f);
	_vector myPos = XMVectorSet(0.f, 0.f, -m_Distance_TPS, 1.f);
	myPos += TankPos;

	m_TransformCom->Set_State(CTransform::STATE_POSITION, myPos);

	m_TransformCom->Orbit_For_TPS(TankPos, m_fYRot_TPS, m_fXRot_TPS);

	// 8주차: 스프링 암. 탱크 → 원하는 카메라 위치 선분을 따라 지형 높이를 샘플링해서 처음 막히는 곳 앞까지만 카메라를 둔다
	//   막히면 바로 당기고(벽 뒤가 한 프레임도 안 보이게), 풀리면 천천히 늘린다(언덕을 지날 때 카메라가 튀지 않게)
	//   예전에는 카메라가 언덕 뒤로 가면 지형 밑면(뒷면 컬링이라 투명)을 보거나 언덕에 가려 탱크가 안 보였다
	if (m_Terrain)
	{
		const _vector vWanted = m_TransformCom->Get_State(CTransform::STATE_POSITION);
		const _vector vArm = vWanted - TankPos;
		const float fWanted = XMVectorGetX(XMVector3Length(vArm));
		const _vector vDir = vArm / max(fWanted, 0.001f);

		const float TPS_GROUND_MARGIN = 0.8f;	// 카메라가 지면에서 띄울 높이 (근평면이 땅을 자르지 않게)
		const float TPS_MIN_ARM = 6.f;			// 이보다 가까이 당기지 않는다 (차체 길이 ~8 m, 차체 안으로 들어가지 않게)
		const int   TPS_ARM_STEPS = 48;			// 20 m 암에서 약 0.4 m 간격

		float fAllowed = fWanted;
		for (int i = 1; i <= TPS_ARM_STEPS; ++i)
		{
			const float d = fWanted * static_cast<float>(i) / TPS_ARM_STEPS;
			if (d < TPS_MIN_ARM)
				continue;
			const _vector p = TankPos + vDir * d;
			const float fGround = m_Terrain->Get_Terrain_Heights(XMVectorGetX(p), XMVectorGetZ(p)) + TPS_GROUND_MARGIN;
			if (XMVectorGetY(p) < fGround)
			{
				fAllowed = max(TPS_MIN_ARM, fWanted * static_cast<float>(i - 1) / TPS_ARM_STEPS);
				break;
			}
		}

		if (m_fArmLength_TPS < 0.f || fAllowed < m_fArmLength_TPS)
			m_fArmLength_TPS = fAllowed;
		else
			m_fArmLength_TPS += (fAllowed - m_fArmLength_TPS) * min(1.f, fTimeDelta * 4.f);

		// 최소 거리까지 당겨도 아직 땅 밑이면(급경사 바로 옆) 위로 올린다 (Place_Camera 와 같은 방식)
		_vector vCam = TankPos + vDir * m_fArmLength_TPS;
		const float fGround = m_Terrain->Get_Terrain_Heights(XMVectorGetX(vCam), XMVectorGetZ(vCam)) + TPS_GROUND_MARGIN;
		if (XMVectorGetY(vCam) < fGround)
			vCam = XMVectorSetY(vCam, fGround);

		m_TransformCom->Set_State(CTransform::STATE_POSITION, XMVectorSetW(vCam, 1.f));
		m_TransformCom->Look_At(TankPos);
	}
}

void CCamera_Free::Tick_For_FPS(float fTimeDelta)
{
	m_fYRot_FPS += m_GameInstance->Get_Mouse_XDelta() * 0.1f;
	m_fXRot_FPS += m_GameInstance->Get_Mouse_YDelta() * 0.1f;
	m_Distance_FPS -= (float)m_GameInstance->Get_Mouse_Scroll() * 0.005f;

	m_fXRot_FPS = max(-85.f, min(85.f, m_fXRot_FPS));

	m_TransformCom->Identity();

	_vector TankLook = XMVector4Normalize(m_TankTransform->Get_State(CTransform::STATE_LOOK));
	_vector TankRight = m_TankTransform->Get_State(CTransform::STATE_RIGHT);
	_vector TankUp = m_TankTransform->Get_State(CTransform::STATE_UP);
	_vector TankPos = m_TankTransform->Get_State(CTransform::STATE_POSITION);

	_vector BasePos = TankUp * 2.4f;// +TankLook * 1.4f;
	// 방향 벡터의 각 성분 가져오기
	float x = XMVectorGetX(TankLook);
	float y = XMVectorGetY(TankLook);
	float z = XMVectorGetZ(TankLook);

	// X축 회전값 (Pitch) 계산
	// pitch = asin(-y) 또는 asin(y) (좌표계에 따라 부호가 다를 수 있음)
	float pitch = asinf(y);

	// Y축 회전값 (Yaw) 계산
	float yaw = atan2f(x, z);
	_vector BaseLook = TankLook;//XMVector4Transform( XMVectorSet(0.f, 0.f, 1.f, 0.f),XMMatrixRotationX(pitch));

	_matrix matYaw = XMMatrixRotationAxis(TankUp,
		XMConvertToRadians(m_fYRot_FPS) + (3.141592 * 2 - yaw));

	_matrix matPitch = XMMatrixRotationAxis(TankRight,
		XMConvertToRadians(m_fXRot_FPS));

	// 4. 최종 회전 행렬 계산 (중요: Pitch를 먼저 곱하고 Yaw를 곱합니다)
	// 로컬 축 기준의 Pitch 변환이 먼저 적용되고, 그 결과가 Yaw 변환됩니다.
	_matrix matTotalRotation = matPitch * matYaw;

	BaseLook = XMVector3TransformCoord(BaseLook, matYaw);

	BasePos = BasePos + 1.55f * BaseLook;
	BasePos = TankPos + BasePos;
	XMVectorSetW(BasePos, 1.f);

	m_TransformCom->Set_State(CTransform::STATE_POSITION, BasePos);

	_vector vDir = XMVector3TransformNormal(TankLook, matTotalRotation);
	/*_vector vDir = XMVector3TransformNormal(XMVectorSet(0.f,0.f,1.f,0.f),
		XMMatrixRotationRollPitchYaw(XMConvertToRadians(m_fXRot_FPS) * 1.f, XMConvertToRadians(m_fYRot_FPS),0.f));*/
		/*BaseLook = XMVector4Transform(BaseLook, RotationMatrix);*/

		//m_TransformCom->Look_At(BasePos + BaseLook);
	m_TransformCom->Adjust_Axis(XMVector4Normalize(vDir));

	m_TransformCom->Go_Left(0.1f);

	_vector camPos = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	_vector camLook = XMVector3Normalize(m_TransformCom->Get_State(CTransform::STATE_LOOK));

	// 총알 스폰 위치: 카메라 방향 기준 정면 6.f 앞
	_vector muzzlePos = camPos + camLook * 6.f;

	// 총알용 행렬 구성
	_matrix matforBox = XMMatrixIdentity();
	matforBox.r[2] = camLook;       // Look 방향
	matforBox.r[3] = muzzlePos;     // 위치

	// 발사 정보 전달

	m_Tank->Set_ShotMatrix(matforBox);
	m_Tank->Set_PotapRotation(m_fYRot_FPS);
	m_Tank->Set_PoSinpRotation(m_fXRot_FPS);

	// 9주차 촬영용: 포수 모드에서도 F8 고정 카메라. 조준(포탑·포신 각)과 발사 위치는 위에서 이미 정했으므로 화면만 바꾼다
	if (m_GameInstance->Key_Down(VK_F8))
		s_iShowcaseCam = (s_iShowcaseCam + 1) % 6;
	if (s_iShowcaseCam != 0)
		Place_ShowcaseCamera(m_TransformCom, m_Terrain, m_TankTransform);

}

void CCamera_Free::StartShake(float duration, float amplitude, float frequency)
{
	if (m_IsShaking) return; // 이미 진행 중이면 무시

	m_IsShaking = true;
	m_ShakeTime = 0.f;
	m_ShakeDur = duration;
	m_ShakeAmp = amplitude;
	m_ShakeFreq = frequency;

	// 프레임마다 동일 결과 방지용 위상 시드(간단히 난수 대용)
	// (진짜 난수 쓰고 싶으면 std::mt19937 등 사용)
	m_ShakeSeed += 37.123f;
}

void CCamera_Free::ApplyCameraShake(float dt)
{
	if (!m_IsShaking)
		return;

	m_ShakeTime += dt;
	float t = m_ShakeTime / m_ShakeDur;
	if (t >= 1.f)
	{
		// 종료
		m_IsShaking = false;
		m_ShakeOfs = { 0,0,0 };
		return;
	}

	// 부드러운 감쇠(끝으로 갈수록 줄어듦)
	// (지수 감쇠 + (1-t) 가중, 취향에 맞게 조절)
	float decay = expf(-3.5f * t) * (1.f - t);

	// 간단한 2축/3축 신호(위상 분리)
	float w = m_ShakeFreq * (m_ShakeTime + m_ShakeSeed);
	float ox = sinf(w) * m_ShakeAmp * decay;
	float oy = cosf(w * 1.2f + 1.73f) * m_ShakeAmp * 0.6f * decay; // 수직은 살짝 약하게
	float oz = sinf(w * 0.8f + 3.11f) * m_ShakeAmp * 0.4f * decay; // 전후 흔들림은 더 약하게

	m_ShakeOfs = { ox, oy, oz };

	// 카메라-공간 오프셋을 월드 위치에 적용
	using namespace DirectX;
	XMVECTOR pos = m_TransformCom->Get_State(CTransform::STATE_POSITION);
	XMVECTOR right = XMVector3Normalize(m_TransformCom->Get_State(CTransform::STATE_RIGHT));
	XMVECTOR up = XMVector3Normalize(m_TransformCom->Get_State(CTransform::STATE_UP));
	XMVECTOR look = XMVector3Normalize(m_TransformCom->Get_State(CTransform::STATE_LOOK));

	XMVECTOR ofs =
		right * m_ShakeOfs.x +
		up * m_ShakeOfs.y +
		look * m_ShakeOfs.z;

	m_TransformCom->Set_State(CTransform::STATE_POSITION, pos + ofs);

}

void CCamera_Free::Free()
{
	Safe_Release(m_VIBuffer);
	Safe_Release(m_TankTransform);
	Safe_Release(m_Tank);
	Safe_Release(m_CBBindingCom);
	__super::Free();
}

CCamera_Free* CCamera_Free::Create()
{
	CCamera_Free* pInstance = new CCamera_Free;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CCamera_Free* CCamera_Free::Clone(void* pArg)
{
	CCamera_Free* pInstance = new CCamera_Free(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}
