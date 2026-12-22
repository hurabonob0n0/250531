#pragma once
#include "Base.h"

BEGIN(Engine)

class CRootSignature : public CBase
{
private:
	CRootSignature() {
		constexpr int kMaxRangeSize = 32;
		mRanges.reserve(kMaxRangeSize);
	};
	virtual ~CRootSignature() = default;

public:
	ID3D12RootSignature* Get() const { return m_RootSignature; }

public:
	CRootSignature* Push(D3D12_ROOT_PARAMETER_TYPE paramType, UINT shaderRegister, UINT registerSpace, D3D12_SHADER_VISIBILITY visibility, UINT num32BitValues = 0);
	CRootSignature* PushTable(D3D12_DESCRIPTOR_RANGE_TYPE rangeType, UINT shaderRegister, UINT registerSpace, UINT numDescriptors, D3D12_SHADER_VISIBILITY visibility);

public:
	CRootSignature* CreateDefaultGraphicsRootSignature1();

public:
	CRootSignature* CreateDefaultGraphicsRootSignature();
	// post process (fullscreen pass): slot 0 = SRV table t0 (input), slot 1 = root constants b0 (4 x 32bit), slot 2 = SRV table t1 (second input), static samplers s0~s6
	CRootSignature* CreatePostProcessRootSignature();
	// deferred lighting pass: slot 0 = G-Buffer+depth table (t0~t4, space2), 1 = PassCB b1, 2 = materials (t0, space1),
	// 3 = cube map t0, 4 = shadow map t1, 5 = root constant b2 (debug mode), 6 = root constant b3 (point light count),
	// 7 = root SRV t2 space1 (point lights, same register as DefaultRS slot 9). Slots 1~4 match DefaultRS so the same binding helpers work
	CRootSignature* CreateDeferredLightingRootSignature();
	// GPU-driven step 3 frustum culling (compute): slot 0 = root constants b0 (planes 6 x float4 + first, count, enabled, pad = 28),
	// 1 = root SRV t0 (cull instances), 2 = root UAV u0 (indirect args, raw), 3 = root UAV u1 (visible object indices)
	CRootSignature* CreateCullRootSignature();
	CRootSignature* CreateCullDebugRootSignature();	// debug view of culling bounding spheres (graphics)
	CRootSignature* CreateTrampleRootSignature();		// week 6 grass: trample map compute (recover + tank footprints)
	CRootSignature* CreateSmokeRootSignature();			// week 7 volumetric smoke: raymarch + composite (graphics, fullscreen)
	CRootSignature* CreateParticleRootSignature();		// 9주차 전투 이펙트 파티클 (빌보드 인스턴스, 깊이·연막을 읽어 직접 가린다)
	CRootSignature* CreateSmokeCarveRootSignature();	// week 7: tanks carve / push the smoke (compute, every frame)
	CRootSignature* CreateSmokeNoiseRootSignature();	// week 7: tileable 3D noise, generated once (compute)
	// week 8 compute bloom chain: slot 0 = root constants b0 (8), 1 = SRV table t0, 2 = SRV table t1, 3 = UAV table u0, static samplers s0~s6
	CRootSignature* CreateBloomComputeRootSignature();
	// week 8 SSAO (compute): slot 0 = PassCB b1, 1 = depth t0 space3, 2 = normal t1 space3, 3 = AO in t2 space3, 4 = AO out u0 space3, 5 = root constants b0 space3 (8)
	CRootSignature* CreateSsaoRootSignature();
	 
	vector<D3D12_ROOT_PARAMETER>	mParams{};
	vector<D3D12_DESCRIPTOR_RANGE>	mRanges{};

private:
	ID3D12RootSignature* m_RootSignature = nullptr;

public:
	static CRootSignature* Create();
	void Free();
};

END