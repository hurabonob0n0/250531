#include "Camera.h"
#include "GameInstance.h"

CCamera::CCamera() : CRenderObject()
{
}

CCamera::CCamera(CCamera& rhs) : CRenderObject(rhs)
{
}

HRESULT CCamera::Initialize_Prototype()
{
	__super::Initialize_Prototype();

	return S_OK;
}

HRESULT CCamera::Initialize(void* pArg)
{
	__super::Initialize(pArg);

	return S_OK;
}

void CCamera::Tick(float fTimeDelta)
{
	if (m_GameInstance->Key_Down(VK_PAUSE))
		m_isPaused = !m_isPaused;

	if (!m_isPaused) {

		m_Speed += (float)m_GameInstance->Get_Mouse_Scroll() * 0.1f;

		if (m_GameInstance->Key_Pressing('W'))
			m_TransformCom->Go_Straight(fTimeDelta* m_Speed);

		if (m_GameInstance->Key_Pressing('S'))
			m_TransformCom->Go_Backward(fTimeDelta * m_Speed);

		if (m_GameInstance->Key_Pressing('A'))
			m_TransformCom->Go_Left(fTimeDelta * m_Speed);

		if (m_GameInstance->Key_Pressing('D'))
			m_TransformCom->Go_Right(fTimeDelta * m_Speed);

		m_TransformCom->Turn({ 0.f,1.f,0.f,0.f }, fTimeDelta * (float)m_GameInstance->Get_Mouse_XDelta());

		m_TransformCom->Turn(m_TransformCom->Get_State(CTransform::STATE_RIGHT), fTimeDelta * (float)m_GameInstance->Get_Mouse_YDelta());

		__super::Tick(fTimeDelta);

	}


}

void CCamera::LateTick(float fTimeDelta)
{
	XMMATRIX proj = XMMatrixPerspectiveFovLH(
		XMConvertToRadians(60.0f), // Field of View (radian 단위)
		1.7777,               // Aspect ratio = width / height
		1.f,                     // Near clipping plane
		10000.f                       // Far clipping plane
	);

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
	pc.AmbientLight = { 0.25f, 0.25f, 0.25f, 1.0f };
	pc.Lights[0].Direction = { 0.57735f, -0.57735f, 0.57735f };
	pc.Lights[0].Strength = { 0.6f, 0.6f, 0.6f };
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

	/* The terrain culls chunks and picks its LOD from this. */
	m_GameInstance->Set_CameraViewProj(viewProj, m_TransformCom->Get_State(CTransform::STATE_POSITION));

	auto currPassCB = m_GameInstance->Get_Current_FrameResource()->m_PassCB;
	currPassCB->CopyData(0, pc);
}

void CCamera::Render()
{

}

CCamera* CCamera::Create()
{
	CCamera* pCamera = new CCamera;
	pCamera->Initialize_Prototype();
	return pCamera;
}

CCamera* CCamera::Clone(void* pArg)
{
	CCamera* pInstance = new CCamera(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}

void CCamera::Free()
{
	__super::Free();
}
