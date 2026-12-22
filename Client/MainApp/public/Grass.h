#pragma once
#include "Client_Defines.h"
#include "RenderObject.h"

BEGIN(Client)

/* 6주차 풀숲.
   덤불(풀잎 12장짜리 메시 하나) 수십만 개를 작전 구역(반지름 300m 원) 안 풀밭에 흩어 놓는다.
   - 덤불 위치·크기·방향은 로딩 때 한 번 정하고 CRenderer::Submit_Static 으로 GPU 에 올린다 (정적 오브젝트 GPU 상주).
     매 프레임 CPU 가 하는 일은 탱크 위치를 눌림 도장(GrassStamper)으로 넘기는 것뿐이다.
   - 바람·눌림은 인스턴스 데이터를 고치지 않는다: 정점 셰이더가 시간·위치로 바람을 계산하고,
     눌림 맵(Compute, Trample.hlsl)을 읽어 풀잎을 눕힌다. 그래서 풀이 흔들려도 GPU 상주로 둘 수 있다.
   - 멀리 있는 덤불은 컬링 CS 의 거리 컷(MaxDistance)으로 빼고, 그 전에 VS 가 풀잎을 줄여 페이드한다.
   G 키: 풀 켜기/끄기 (비교 측정용) */
class CGrass : public CRenderObject
{
public:
	CGrass();
	CGrass(CGrass& rhs);
	virtual ~CGrass() = default;

public:
	virtual HRESULT Initialize_Prototype();
	virtual HRESULT Initialize(void* pArg);
	virtual void Tick(float fTimeDelta);
	virtual void LateTick(float fTimeDelta);
	virtual void Render();

private:
	void Scatter_Clumps();		// 덤불 배치 (고정 씨앗)
	void Register_Static();		// 덤불 전부 Submit_Static
	void Submit_Stampers(float fTimeDelta);	// 탱크 → 눌림 도장

private:
	class CVIBuffer_GrassClump*	m_ClumpBuffer = nullptr;
	class CVIBuffer_GrassClump*	m_ClumpBufferFar = nullptr;		// 9주차 먼 단계 (넓은 풀잎 7장)
	class CTerrain*				m_Terrain = nullptr;
	_uint						m_MaterialIndex = 0;

	vector<ObjectData>			m_Clumps;			// 정적 등록할 덤불 (다시 등록할 때 계산을 안 되풀이하려고 보관)
	_float4						m_ClumpLocalSphere = {};
	bool						m_Visible = true;
	bool						m_StaticDirty = true;

	vector<_float2>				m_PrevTankPos;		// 전진/후진 판별 (눕는 방향)

public:
	void Free() override;
	static CGrass* Create();
	CRenderObject* Clone(void* pArg);
};

END
