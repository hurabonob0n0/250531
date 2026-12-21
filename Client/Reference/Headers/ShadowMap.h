#pragma once
#include "Base.h"

BEGIN(Engine)

/* 8주차 CSM (Cascaded Shadow Maps)
   - 자원: Texture2DArray (SHADOW_CASCADE_COUNT 장, SHADOWMAP_SIZE²), 장마다 DSV 하나, SRV 는 배열 전체 하나
   - 매 프레임 카메라가 PassCBSetting 에서 Update_Cascades(view, proj) 를 부른다:
       카메라 절두체를 뷰 깊이로 자른 구간마다 → 그 구간을 감싸는 구 → 빛 공간에서 구 중심을 텍셀 단위로 스내핑 → 직교 투영
       PassCB 1~3 칸(그림자 패스용 View/Proj)을 채운다
   - 메인 PassCB 에는 Fill_PassConstants 가 캐스케이드 행렬·분할 깊이·텍셀 크기를 넣는다 */
class ENGINE_DLL CShadowMap : public CBase
{
	DECLARE_SINGLETON(CShadowMap)

private:
	CShadowMap();
	virtual ~CShadowMap() = default;

public:
	void Initialize();
	void Set_My_Tank_Index(int Index) { myTankIndex = Index; }
	void Late_Update();		// 8주차부터 할 일 없음 (카메라가 Update_Cascades 를 부른다)

	void Update_Cascades(_fmatrix camView, CXMMATRIX camProj);
	void Fill_PassConstants(PassConstants& pc) const;
	_matrix Get_CascadeViewProj(int i) const { return XMLoadFloat4x4(&m_CascadeViewProj[i]); }
	float Get_CascadeSplit(int i) const { return m_CascadeSplits[i]; }
	float Get_CascadeRadius(int i) const { return m_CascadeRadius[i]; }
	bool Is_Ready() const { return m_bReady; }
	float Get_CascadeTexel(int i) const { return m_CascadeTexel[i]; }

	// 측정용 (F2 / F3): 캐스케이드 한 장 크기, PCF 반경. Resize 는 GPU 를 다 기다린 뒤 자원을 새로 만든다
	void Resize(UINT size);
	UINT Get_Size() const { return m_Size; }
	void Set_PCFRadius(int radius) { m_PCFRadius = radius; }
	int Get_PCFRadius() const { return m_PCFRadius; }

public:
	ID3D12Device* m_Device = nullptr;
	ID3D12GraphicsCommandList* m_CommandList = nullptr;

	ID3D12Resource* m_Resource = nullptr;		// Texture2DArray (R24G8_TYPELESS)

	CD3DX12_GPU_DESCRIPTOR_HANDLE mhGpuSrv;		// 배열 전체 SRV (Texture2DArray)
	CD3DX12_CPU_DESCRIPTOR_HANDLE mhCpuDsv[SHADOW_CASCADE_COUNT];	// 장마다 DSV

	D3D12_VIEWPORT mViewport;
	D3D12_RECT mScissorRect;

	XMMATRIX S;		// 캐스케이드 0 의 월드 → 텍스처 (옛 gShadowTransform 자리. VS 의 ShadowPosH 가 아직 쓴다)

	class CTransform* m_TankTransform = nullptr;

	int myTankIndex = 0;

private:
	_float4x4	m_CascadeViewProj[SHADOW_CASCADE_COUNT] = {};	// 빛 View x 직교 Proj (컬링, 그림자 패스)
	_float4x4	m_CascadeTex[SHADOW_CASCADE_COUNT] = {};		// 월드 → (u, v, 깊이) = ViewProj x T
	float		m_CascadeSplits[SHADOW_CASCADE_COUNT] = {};		// 캐스케이드 i 가 끝나는 뷰 깊이
	float		m_CascadeRadius[SHADOW_CASCADE_COUNT] = {};		// 구간을 감싸는 구 반지름
	float		m_CascadeTexel[SHADOW_CASCADE_COUNT] = {};		// 텍셀 하나의 월드 크기 = 2r / SHADOWMAP_SIZE
	float		m_ShadowFar = 0.f;
	bool		m_bReady = false;
	UINT		m_Size = SHADOWMAP_SIZE;
	int			m_PCFRadius = 1;		// 3x3

	void Create_Resources();

public:
	virtual void	Free();
};

END
