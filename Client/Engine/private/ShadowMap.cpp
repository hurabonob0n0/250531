#include "ShadowMap.h"
#include "Engine_Config.h"
#include "GameInstance.h"

IMPLEMENT_SINGLETON(CShadowMap)

CShadowMap::CShadowMap()
{
}

void CShadowMap::Initialize()
{
	CGameInstance* pGameInstance = CGameInstance::Get_Instance();
	m_Device = pGameInstance->Get_Device();

	mhGpuSrv = pGameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SHADOWMAP);	// 엔진 예약 구간 0번 (Engine_Config.h)
	for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
		mhCpuDsv[i] = CD3DX12_CPU_DESCRIPTOR_HANDLE(pGameInstance->DepthStencilView(), 1 + i, pGameInstance->Get_DSVSize());	// DSV 힙 0 = 메인 깊이, 1 + i = 캐스케이드 i

	S = XMMatrixIdentity();
	Create_Resources();
}

void CShadowMap::Resize(UINT size)
{
	if (size == m_Size || size < 256)
		return;
	CGameInstance::Get_Instance()->Flush_CommandQueue();	// 앞 프레임들이 아직 이 자원을 읽고 있을 수 있다
	Safe_Release(m_Resource);
	m_Size = size;
	Create_Resources();
}

void CShadowMap::Create_Resources()
{
	CGameInstance* pGameInstance = CGameInstance::Get_Instance();

	// 8주차 CSM: 캐스케이드마다 배열 한 장
	D3D12_RESOURCE_DESC texDesc;
	ZeroMemory(&texDesc, sizeof(D3D12_RESOURCE_DESC));
	texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	texDesc.Alignment = 0;
	texDesc.Width = m_Size;
	texDesc.Height = m_Size;
	texDesc.DepthOrArraySize = SHADOW_CASCADE_COUNT;
	texDesc.MipLevels = 1;
	texDesc.Format = DXGI_FORMAT_R24G8_TYPELESS;		// DSV 는 D24_UNORM_S8_UINT, SRV 는 R24_UNORM_X8_TYPELESS 로 읽는다
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

	D3D12_CLEAR_VALUE optClear;
	optClear.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	optClear.DepthStencil.Depth = 1.0f;
	optClear.DepthStencil.Stencil = 0;

	m_Device->CreateCommittedResource(
		&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
		D3D12_HEAP_FLAG_NONE,
		&texDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		&optClear,
		IID_PPV_ARGS(&m_Resource));

	// SRV: 배열 전체 (셰이더는 Texture2DArray gShadowMap 의 칸 = 캐스케이드 번호)
	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
	srvDesc.Texture2DArray.MostDetailedMip = 0;
	srvDesc.Texture2DArray.MipLevels = 1;
	srvDesc.Texture2DArray.FirstArraySlice = 0;
	srvDesc.Texture2DArray.ArraySize = SHADOW_CASCADE_COUNT;
	srvDesc.Texture2DArray.PlaneSlice = 0;
	srvDesc.Texture2DArray.ResourceMinLODClamp = 0.0f;
	m_Device->CreateShaderResourceView(m_Resource, &srvDesc, pGameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SHADOWMAP));

	// DSV: 캐스케이드마다 한 장씩
	for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
	{
		D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
		dsvDesc.Flags = D3D12_DSV_FLAG_NONE;
		dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
		dsvDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
		dsvDesc.Texture2DArray.MipSlice = 0;
		dsvDesc.Texture2DArray.FirstArraySlice = i;
		dsvDesc.Texture2DArray.ArraySize = 1;
		m_Device->CreateDepthStencilView(m_Resource, &dsvDesc, mhCpuDsv[i]);
	}

	mViewport = { 0.0f, 0.0f, (float)m_Size, (float)m_Size, 0.0f, 1.0f };
	mScissorRect = { 0, 0, (int)m_Size, (int)m_Size };
}

void CShadowMap::Late_Update()
{
	/* 7주차까지: 탱크를 중심으로 ±200 상자 하나 (lightPos = 탱크 - 600 x lightDir).
	   8주차 CSM: 카메라 절두체를 따라가야 해서 카메라가 PassCBSetting 에서 Update_Cascades 를 부른다 */
}

/*----------------------------------------------------------------------------
	캐스케이드 맞추기 (카메라 PassCBSetting 에서 매 프레임)
	1) 분할: practical split scheme. 로그 분할 C_log = n (F/n)^(i/N) 은 가까운 데에 해상도를 몰아 주고,
	   균등 분할 C_uni = n + (F-n) i/N 은 고르게 준다. lambda 로 섞는다
	2) 구간 [zn, zf] 을 감싸는 구: 대칭 절두체라 중심은 시선 축 위 깊이 c.
	   가까운 모서리와 먼 모서리까지 거리가 같은 c = (zn + zf)(1 + k) / 2, k = tanX² + tanY² (c > zf 면 zf 로)
	   → 반지름이 카메라 '방향'과 상관없다 (회전해도 그림자맵이 덮는 넓이가 안 바뀐다)
	3) 빛 View 는 방향만 있는 고정 행렬(원점에서 lightDir 를 봄). 구 중심을 빛 공간으로 옮겨 x, y 를 텍셀 크기 단위로 내림
	   → 카메라가 움직여도 그림자맵 격자가 월드에 고정 → 가장자리가 반 텍셀씩 흔들리는 떨림(shimmering)이 없다
	4) 직교 투영: x, y 는 중심 ± r, 깊이는 빛 쪽으로 SHADOW_CASTER_EXTEND 를 더 잡는다 (구간 밖에서 그림자를 드리우는 언덕)
----------------------------------------------------------------------------*/
void CShadowMap::Update_Cascades(_fmatrix camView, CXMMATRIX camProj)
{
	// 투영 행렬에서 시야각·near·far 를 꺼낸다 (LH 원근: _11 = 1/(a tanY), _22 = 1/tanY, _33 = f/(f-n), _43 = -n f/(f-n))
	XMFLOAT4X4 P;
	XMStoreFloat4x4(&P, camProj);
	const float tanX = 1.f / P._11;
	const float tanY = 1.f / P._22;
	const float camNear = -P._43 / P._33;
	const float camFar = P._43 / (1.f - P._33);
	const float k = tanX * tanX + tanY * tanY;

	const float splitNear = max(camNear, SHADOW_SPLIT_NEAR);
	m_ShadowFar = min(SHADOW_DISTANCE, camFar);

	for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
	{
		const float f = float(i + 1) / float(SHADOW_CASCADE_COUNT);
		const float logSplit = splitNear * powf(m_ShadowFar / splitNear, f);
		const float uniSplit = splitNear + (m_ShadowFar - splitNear) * f;
		m_CascadeSplits[i] = SHADOW_SPLIT_LAMBDA * logSplit + (1.f - SHADOW_SPLIT_LAMBDA) * uniSplit;
	}
	m_CascadeSplits[SHADOW_CASCADE_COUNT - 1] = m_ShadowFar;

	const XMVECTOR lightDir = XMVector3Normalize(XMVectorSet(0.57735f, -0.57735f, 0.57735f, 0.f));	// Camera_Free 의 Lights[0] 과 같게
	const XMMATRIX lightView = XMMatrixLookToLH(XMVectorZero(), lightDir, XMVectorSet(0.f, 1.f, 0.f, 0.f));
	const XMMATRIX invCamView = XMMatrixInverse(nullptr, camView);

	// NDC [-1,1]² → 텍스처 [0,1]² (y 뒤집기)
	const XMMATRIX T(
		0.5f, 0.0f, 0.0f, 0.0f,
		0.0f, -0.5f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.5f, 0.5f, 0.0f, 1.0f);

	CFrameResource* pFrame = CGameInstance::Get_Instance()->Get_Current_FrameResource();

	for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
	{
		const float zn = (i == 0) ? camNear : m_CascadeSplits[i - 1];
		const float zf = m_CascadeSplits[i];

		// (2) 구간을 감싸는 구 (뷰 공간 시선 축 위)
		float c = 0.5f * (zn + zf) * (1.f + k);
		if (c > zf)
			c = zf;
		float radius = sqrtf((zf - c) * (zf - c) + zf * zf * k);
		radius = ceilf(radius * 16.f) / 16.f;		// 실수 오차로 반지름이 프레임마다 바뀌면 텍셀 크기가 바뀌어 다시 떨린다
		const XMVECTOR centerW = XMVector3TransformCoord(XMVectorSet(0.f, 0.f, c, 1.f), invCamView);

		// (3) 빛 공간 중심을 텍셀 단위로 스내핑
		const float texel = 2.f * radius / float(m_Size);
		XMFLOAT3 centerLS;
		XMStoreFloat3(&centerLS, XMVector3TransformCoord(centerW, lightView));
		centerLS.x = floorf(centerLS.x / texel) * texel;
		centerLS.y = floorf(centerLS.y / texel) * texel;

		// (4) 직교 투영
		const float l = centerLS.x - radius, r = centerLS.x + radius;
		const float b = centerLS.y - radius, t = centerLS.y + radius;
		const float n = centerLS.z - radius - SHADOW_CASTER_EXTEND, fz = centerLS.z + radius;
		const XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(l, r, b, t, n, fz);
		const XMMATRIX viewProj = lightView * lightProj;

		XMStoreFloat4x4(&m_CascadeViewProj[i], viewProj);
		XMStoreFloat4x4(&m_CascadeTex[i], viewProj * T);
		m_CascadeRadius[i] = radius;
		m_CascadeTexel[i] = texel;
		if (i == 0)
			S = viewProj * T;

		// 그림자 패스용 PassCB (1 + i 칸): Shadows.hlsl 은 gViewProj 만 쓴다
		const XMMATRIX invView = XMMatrixInverse(nullptr, lightView);
		const XMMATRIX invProj = XMMatrixInverse(nullptr, lightProj);
		const XMMATRIX invViewProj = XMMatrixInverse(nullptr, viewProj);
		PassConstants pc{};
		XMStoreFloat4x4(&pc.View, XMMatrixTranspose(lightView));
		XMStoreFloat4x4(&pc.InvView, XMMatrixTranspose(invView));
		XMStoreFloat4x4(&pc.Proj, XMMatrixTranspose(lightProj));
		XMStoreFloat4x4(&pc.InvProj, XMMatrixTranspose(invProj));
		XMStoreFloat4x4(&pc.ViewProj, XMMatrixTranspose(viewProj));
		XMStoreFloat4x4(&pc.InvViewProj, XMMatrixTranspose(invViewProj));
		XMStoreFloat3(&pc.EyePosW, XMVector3TransformCoord(XMVectorSet(centerLS.x, centerLS.y, n, 1.f), invView));
		pc.RenderTargetSize = XMFLOAT2((float)m_Size, (float)m_Size);
		pc.InvRenderTargetSize = XMFLOAT2(1.0f / m_Size, 1.0f / m_Size);
		pc.NearZ = n;
		pc.FarZ = fz;
		pFrame->m_PassCB->CopyData(1 + i, pc);
	}

	// 지형 옛 경로·컬링 고정(Q)이 쓰는 '그림자 절두체'는 가장 넓은 마지막 캐스케이드로
	CGameInstance::Get_Instance()->Set_ShadowViewProj(XMLoadFloat4x4(&m_CascadeViewProj[SHADOW_CASCADE_COUNT - 1]));
	m_bReady = true;
}

void CShadowMap::Fill_PassConstants(PassConstants& pc) const
{
	XMStoreFloat4x4(&pc.ShadowTransform, XMMatrixTranspose(S));
	for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
		XMStoreFloat4x4(&pc.ShadowCascades[i], XMMatrixTranspose(XMLoadFloat4x4(&m_CascadeTex[i])));
	pc.CascadeSplits = XMFLOAT4(m_CascadeSplits[0], m_CascadeSplits[SHADOW_CASCADE_COUNT > 1 ? 1 : 0],
		m_CascadeSplits[SHADOW_CASCADE_COUNT > 2 ? 2 : 0], m_ShadowFar);
	pc.CascadeTexel = XMFLOAT4(m_CascadeTexel[0], m_CascadeTexel[SHADOW_CASCADE_COUNT > 1 ? 1 : 0],
		m_CascadeTexel[SHADOW_CASCADE_COUNT > 2 ? 2 : 0], 1.f / float(m_Size));
	pc.ShadowParams = XMFLOAT4(float(m_PCFRadius), 0.f, 0.f, 0.f);
}

void CShadowMap::Free()
{
	Safe_Release(m_Resource);
}
