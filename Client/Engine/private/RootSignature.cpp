#include "RootSignature.h"
#include "GameInstance.h"

CRootSignature* CRootSignature::Push(D3D12_ROOT_PARAMETER_TYPE paramType, UINT shaderRegister, UINT registerSpace, D3D12_SHADER_VISIBILITY visibility, UINT num32BitValues)
{
	assert(paramType != D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE);

	D3D12_ROOT_PARAMETER rootParam{};

	rootParam.ParameterType = paramType;
	rootParam.ShaderVisibility = visibility;

	if (num32BitValues > 0) {
		rootParam.Constants.Num32BitValues = num32BitValues;
		rootParam.Constants.ShaderRegister = shaderRegister;
		rootParam.Constants.RegisterSpace = registerSpace;
	}
	else {
		rootParam.Descriptor.ShaderRegister = shaderRegister;
		rootParam.Descriptor.RegisterSpace = registerSpace;
	}

	mParams.push_back(rootParam);

	return this;
}

CRootSignature* CRootSignature::PushTable(D3D12_DESCRIPTOR_RANGE_TYPE rangeType, UINT shaderRegister, UINT registerSpace, UINT numDescriptors, D3D12_SHADER_VISIBILITY visibility)
{
	D3D12_DESCRIPTOR_RANGE range{};

	range.RangeType = rangeType;
	range.NumDescriptors = numDescriptors;
	range.BaseShaderRegister = shaderRegister;
	range.RegisterSpace = registerSpace;
	range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	mRanges.push_back(range);


	D3D12_ROOT_PARAMETER rootParam{};

	rootParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParam.DescriptorTable.NumDescriptorRanges = 1;
	rootParam.DescriptorTable.pDescriptorRanges = &mRanges.back();
	rootParam.ShaderVisibility = visibility;

	mParams.push_back(rootParam);

	return this;
}

CRootSignature* CRootSignature::CreateDefaultGraphicsRootSignature1()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);

	// slot 1: PassCB (b1)
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);


	D3D12_ROOT_SIGNATURE_FLAGS rootSignatureFlags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters = mParams.size();
	rootSignatureDesc.pParameters = mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers = nullptr;
	rootSignatureDesc.Flags = rootSignatureFlags;

	ID3DBlob* signatureBlob;
	ID3DBlob* errBlob;

	D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);

	GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;

}

CRootSignature* CRootSignature::CreateDefaultGraphicsRootSignature()
{
	// slot 0: ObjectCB (b0)
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);

	// slot 1: PassCB (b1)
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);

	// slot 2: MaterialBuffer (StructuredBuffer<Material> at t0, space1)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 1, D3D12_SHADER_VISIBILITY_ALL);

	// slot 3: CubeMap Texture (t0, space0)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 4: ShadowMap Texture (t1, space0)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 5: Texture2D gTextureMaps[500] (t2~, space0). MAX_TEXTURE_COUNT 와 셰이더 배열 크기를 맞출 것. 테이블 시작은 힙 SRV_ENGINE_RESERVED 칸
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, MAX_TEXTURE_COUNT, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 6: StructuredBuffer<InstanceBuffer> at t1, space1
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 1, 1, D3D12_SHADER_VISIBILITY_ALL);
	
	// slot 7: Root Constant (b2)
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 2, 0, D3D12_SHADER_VISIBILITY_ALL, 1);

	// slot 8: 점광원 개수 (b3). Forward 경로의 Default/PosNor PS 가 점광원을 돌 때 쓴다
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 3, 0, D3D12_SHADER_VISIBILITY_PIXEL, 1);

	// slot 9: 점광원 StructuredBuffer (t2, space1). 루트 SRV (CLightMgr 가 FrameResource 버퍼에 올린 것)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 2, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 10: 본 팔레트 StructuredBuffer<float4x4> (t3, space1). 루트 SRV, 정점 셰이더만 (3주차 스키닝)
	// 캐릭터마다 FrameResource 버퍼 안의 자기 구간 주소를 건다 → 디스크립터를 만들 필요가 없다
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 3, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 11: 탱크 궤도 리그 StructuredBuffer<float> (t4, space1). 루트 SRV, 정점 셰이더만
	// 링크 핀 경로 + 정점별 경로 위치. 모든 탱크가 같은 버퍼 하나를 쓴다 (CGameInstance::Create_TrackRigBuffer)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 4, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 12: 오브젝트 데이터 StructuredBuffer<ObjectData> (t5, space1). 루트 SRV, 정점 셰이더만 (GPU 주도 렌더링 1단계)
	// FrameResource 의 m_ObjectBuffer 전체를 건다. PS 에 필요한 값(머티리얼 인덱스 등)은 VS 가 넘겨준다
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 5, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 13: 루트 상수 (b4) 1개 = gObjectBase. Draw 마다 이번 인스턴스들의 첫 칸
	// (SV_InstanceID 는 StartInstanceLocation 과 상관없이 0 부터라서 따로 넘긴다. 나중에 ExecuteIndirect 인자로도 바꿀 수 있는 자리)
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 4, 0, D3D12_SHADER_VISIBILITY_VERTEX, 1);

	// slot 14: 탱크 궤도 변형 데이터 StructuredBuffer<TrackDeform> (t6, space1). 루트 SRV, 정점 셰이더만
	// ObjectData.ExtraIndex 가 칸 번호. FrameResource 의 m_TrackDeformBuffer 전체를 건다 (CRenderer::Bind_ObjectBuffer)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 6, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 15: 보이는 오브젝트 칸 번호 StructuredBuffer<uint> gVisibleObjects (t7, space1). 루트 SRV, 정점 셰이더만 (GPU 주도 렌더링 3단계)
	// 컬링 CS 가 채운다. VS 는 gObjectData[gVisibleObjects[gObjectBase + SV_InstanceID]] 로 읽는다
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 7, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 16: 지면 상수 (b5) 12개 = 바람 방향·세기, 그리는 거리, 눌림 맵 위치·크기, 시간 (6주차. 풀 VS + 지형 PS 의 바퀴 자국이 읽는다)
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 5, 0, D3D12_SHADER_VISIBILITY_ALL, 12);

	// slot 17: 풀 눌림 맵 StructuredBuffer<float4> gTrample (t8, space1). 루트 SRV, 정점 셰이더만. CRenderer 의 Default 힙 버퍼 하나를 모든 프레임이 같이 쓴다
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 8, 1, D3D12_SHADER_VISIBILITY_VERTEX);

	// slot 18: 바퀴 자국 맵 Texture2D gTrackMarks (t9, space1). 텍스처라 루트 SRV 를 못 쓰고 테이블(힙 엔진 칸 SRV_SLOT_TRACKMARK). 지형 PS 만
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 9, 1, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	auto staticSamplers = GetStaticSamplers();

	D3D12_ROOT_SIGNATURE_FLAGS rootSignatureFlags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= mParams.size();
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = staticSamplers.size();
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= rootSignatureFlags;

	ID3DBlob* signatureBlob;
	ID3DBlob* errBlob;

	D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);

	GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// 포스트프로세스(풀스크린 삼각형) 패스용. 입력 텍스처 하나 + 작은 상수 몇 개면 충분해서 DefaultRS 와 따로 만든다
// HDR 복사, bright pass, 가우시안 블러, 합성/톤매핑이 모두 이 RS 를 쓴다
CRootSignature* CRootSignature::CreatePostProcessRootSignature()
{
	// slot 0: 입력 텍스처 (t0). HDR RT, Bloom 핑퐁 RT 의 SRV 를 패스마다 바꿔 끼운다
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 1: 루트 상수 (b0) 4개. 임계값, 블러 방향, Bloom 강도/노출/톤매핑 모드 같은 패스별 값
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_PIXEL, 4);

	// slot 2: 두 번째 입력 텍스처 (t1). 합성 패스에서 Bloom 결과를 읽는다
	// slot 0 테이블을 2칸으로 늘리는 대신 따로 둔 이유: 입력이 하나뿐인 패스(Bloom B 를 읽는 세로 블러 등)에서
	// 테이블 두 번째 칸이 아직 아무 뷰도 안 만든 힙 칸(엔진 4번)을 가리키게 되는 상황을 피하려고
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// 정적 샘플러는 DefaultRS 와 같은 s0~s6 (Common.hlsl 과 레지스터 번호 일치)
	auto staticSamplers = GetStaticSamplers();

	// 정점 버퍼를 안 쓰므로 ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT 플래그가 필요 없다
	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : PostProcess RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// Deferred 라이팅 패스용 (풀스크린 삼각형). 셰이더가 Common.hlsl 을 그대로 include 하도록 레지스터를 DefaultRS 와 맞췄다
// slot 1, 2 번호도 DefaultRS 와 같게 둬서 Set_CurrentFramePBMats(0) (PassCB = slot 1, 머티리얼 = slot 2) 를 그대로 쓴다
CRootSignature* CRootSignature::CreateDeferredLightingRootSignature()
{
	// slot 0: G-Buffer 4장 + 깊이 (t0~t4, space2). 힙 엔진 칸 4~8 이 붙어 있어서 테이블 하나로 끝난다
	//         space2 로 둔 이유: space0 의 t0(큐브맵), t1(그림자맵), t2~(gTextureMaps) 와 겹치지 않게
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 2, GBUFFER_COUNT + 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 1: PassCB (b1). 조명, 카메라 위치, 역 ViewProj, 그림자 행렬
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);

	// slot 2: 머티리얼 버퍼 (t0, space1). 라이팅 셰이더는 안 쓰지만 Set_CurrentFramePBMats 가 slot 2 에 SRV 를 걸기 때문에 자리를 맞춘다
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 1, D3D12_SHADER_VISIBILITY_ALL);

	// slot 3: 큐브맵 (t0). 반사
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 4: 그림자맵 (t1)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);

	// slot 5: 루트 상수 (b2) 1개 = gDebugMode. 0 조명 결과, 1 노멀, 2 그림자, 3 알베도, 4 광택, 5 발광, 6 깊이
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 2, 0, D3D12_SHADER_VISIBILITY_ALL, 1);

	// slot 6: 루트 상수 (b3) 1개 = 이번 프레임 점광원 개수
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 3, 0, D3D12_SHADER_VISIBILITY_PIXEL, 1);

	// slot 7: 점광원 StructuredBuffer (t2, space1). 루트 SRV 라 디스크립터 힙 칸이 필요 없다 (FrameResource 업로드 버퍼 주소를 바로 건다)
	//         조명 영역 패스는 VS 에서도 읽는다 (조명 위치/반경으로 화면 사각형 계산) → visibility ALL
	//         레지스터는 DefaultRS slot 9 와 같다 (Common.hlsl 의 gPointLights 하나를 Forward/Deferred 가 같이 쓴다)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 2, 1, D3D12_SHADER_VISIBILITY_ALL);

	// slot 8: 8주차 SSAO 결과 (t5, space2). 엔진 칸이 G-Buffer 와 떨어져 있어서 slot 0 테이블에 못 붙이고 따로
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 5, 2, 1, D3D12_SHADER_VISIBILITY_PIXEL);
	// slot 9: 8주차 SSAO 켬/끔 (b0, space2) 루트 상수 1개
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2, D3D12_SHADER_VISIBILITY_PIXEL, 1);

	auto staticSamplers = GetStaticSamplers();

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : DeferredLighting RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// GPU 주도 렌더링 3단계: 절두체 컬링 CS. 전부 루트 인자라 디스크립터 힙이 필요 없다
CRootSignature* CRootSignature::CreateCullRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_ALL, 32);	// slot 0: b0 평면 6개 + first, count, enabled, flag base + 카메라 위치(거리 컷)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 1: t0 컬링 인스턴스
	Push(D3D12_ROOT_PARAMETER_TYPE_UAV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 2: u0 간접 인자 (raw, InstanceCount 에 InterlockedAdd)
	Push(D3D12_ROOT_PARAMETER_TYPE_UAV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 3: u1 보이는 오브젝트 칸 번호
	Push(D3D12_ROOT_PARAMETER_TYPE_UAV, 2, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 4: u2 인스턴스별 컬링 결과 (디버그 보기용)
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 1, 0, D3D12_SHADER_VISIBILITY_ALL, 20);	// slot 5: b1 8주차 Hi-Z (지난 프레임 ViewProj, 화면 크기, 단계 수, 플래그). 전체 63 DWORD (한도 64)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_ALL);			// slot 6: t1 8주차 Hi-Z 전체 단계
	Push(D3D12_ROOT_PARAMETER_TYPE_UAV, 3, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 7: u3 8주차 메인 패스 통과/가림 개수

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : Cull RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

CRootSignature* CRootSignature::CreateCullDebugRootSignature()
{
	// 경계 구 디버그 보기 (CRenderer::Render_CullDebug, CullDebug.hlsl). 그리기 PSO 지만 정점 버퍼 없이 SV_VertexID 로 선을 만든다
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_VERTEX, 36);	// slot 0: b0 ViewProj, 고정한 절두체의 InvViewProj, first, count, mode, pad
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 0, D3D12_SHADER_VISIBILITY_VERTEX);						// slot 1: t0 컬링 인스턴스 (경계 구)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 1, 0, D3D12_SHADER_VISIBILITY_VERTEX);						// slot 2: t1 컬링 결과 (1 보임 / 0 잘림)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : CullDebug RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// 풀 눌림 맵 Compute (6주차, Shaders1/Trample.hlsl). 맵 전체를 회복시키고 탱크 발자국을 찍는다
// 9주차 전투 이펙트 파티클. 정점 버퍼 없이 SV_VertexID(6) x 인스턴스(파티클). DSV 를 안 걸고 PS 가 씬 깊이로 직접 가린다(부드러운 파티클)
CRootSignature* CRootSignature::CreateParticleRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 0: b1 PassCB (카메라, 해, 앰비언트)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 4, D3D12_SHADER_VISIBILITY_ALL);						// slot 1: t0 space4 파티클 (FrameResource m_ParticleBuffer). VS·PS 둘 다 읽는다
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 4, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 2: t1 space4 씬 깊이
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 4, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 3: t2 space4 연막 결과 (a = 투과율)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 4, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 4: t3 space4 연막 앞·뒤 거리
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 4, D3D12_SHADER_VISIBILITY_PIXEL, 4);		// slot 5: b0 space4 (연막 있음, 시간, 0, 0)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;			// 텍스처는 Load 로만 읽고 모양은 셰이더가 노이즈로 만든다
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : Particle RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);
	return this;
}

// 7주차 볼류메트릭 연막. 레이마칭(절반 해상도)과 합성(전체 해상도) 두 패스가 같이 쓴다
// slot 1, 2 는 DefaultRS 와 같게 둬서 Set_CurrentFramePBMats(0) (PassCB = slot 1, 머티리얼 = slot 2) 를 그대로 쓴다
CRootSignature* CRootSignature::CreateSmokeRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 0, 3, D3D12_SHADER_VISIBILITY_ALL);						// slot 0: b0 space3 연막 상수 (FrameResource m_SmokeCB)
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 1: b1 PassCB (카메라, 역 ViewProj, 조명, 그림자 행렬)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 1, D3D12_SHADER_VISIBILITY_ALL);						// slot 2: t0 space1 머티리얼 (안 쓰지만 자리 맞춤)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 3, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 3: t0 space3 복셀 (Texture3D, 플러드 필 순위)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 4: t1 space3 노이즈 (Texture3D RGBA8)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 3, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 5: t2 space3 씬 깊이
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 3, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 6: t3 space3 레이마칭 결과 (합성 패스)
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 3, 0, D3D12_SHADER_VISIBILITY_PIXEL, 1);		// slot 7: b3 점광원 개수 (Common.hlsl cbPointLights)
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 2, 1, D3D12_SHADER_VISIBILITY_PIXEL);					// slot 8: t2 space1 점광원 (머즐 플래시·폭발이 연기를 비춘다)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 9: t1 그림자맵 (나무·탱크 그림자가 연기 속에 빛줄기로)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 3, 1, D3D12_SHADER_VISIBILITY_PIXEL);			// slot 10: t4 space3 파임/밀림 (Texture3D RGBA16F, 탱크가 헤친 자리)

	auto staticSamplers = GetStaticSamplers();
	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : Smoke RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);
	return this;
}

CRootSignature* CRootSignature::CreateSmokeCarveRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_ALL, 12);	// slot 0: b0 격자 원점·칸 크기·크기·슬롯·dt·헤치는 것 수·초기화
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 1: t0 헤치는 것 (SmokeCarver, FrameResource 업로드 버퍼)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 0, 1, D3D12_SHADER_VISIBILITY_ALL);				// slot 2: u0 파임/밀림 (RWTexture3D<float4>)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : SmokeCarve RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);
	return this;
}

CRootSignature* CRootSignature::CreateSmokeNoiseRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_ALL, 4);		// slot 0: b0 한 변 크기
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 0, 1, D3D12_SHADER_VISIBILITY_ALL);				// slot 1: u0 노이즈 (RWTexture3D)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : SmokeNoise RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);
	return this;
}

CRootSignature* CRootSignature::CreateTrampleRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_ALL, 8);	// slot 0: b0 맵 원점·텍셀 크기·폭, dt, 회복 속도, 누르는 것 수, 초기화
	Push(D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 1: t0 누르는 것 (GrassStamper, FrameResource 업로드 버퍼)
	Push(D3D12_ROOT_PARAMETER_TYPE_UAV, 0, 0, D3D12_SHADER_VISIBILITY_ALL);						// slot 2: u0 눌림 맵 (float4)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 1, D3D12_SHADER_VISIBILITY_ALL);				// slot 3: u1 바퀴 자국 맵 (RWTexture2D, 힙 엔진 칸 SRV_SLOT_TRACKMARK_UAV)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = 0;
	rootSignatureDesc.pStaticSamplers	= nullptr;
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : Trample RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// 8주차 Compute Bloom 체인 (BloomCS.hlsl). 패스마다 입력/출력 텍스처만 바꿔 끼운다
//   테이블을 1칸씩 따로 둔 이유: 엔진 칸 배치(단계마다 Down SRV, Down UAV, Temp SRV, Temp UAV)가 패스의 입력·출력 순서와 달라서
CRootSignature* CRootSignature::CreateBloomComputeRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 0, D3D12_SHADER_VISIBILITY_ALL, 8);	// slot 0: b0 입력 텍셀 크기, 출력 크기, 임계값, knee, scatter
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 0, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 1: t0 입력
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 2: t1 두 번째 입력 (업샘플: 작은 단계)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 0, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 3: u0 출력

	auto staticSamplers = GetStaticSamplers();	// s3 선형 클램프 (다운/업샘플)

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : BloomCompute RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

// 8주차 SSAO (Compute). SSAO.hlsl 은 PassCB 를 쓰려고 Common.hlsl 을 include 하고 자기 자원은 space3 에 둔다
CRootSignature* CRootSignature::CreateSsaoRootSignature()
{
	Push(D3D12_ROOT_PARAMETER_TYPE_CBV, 1, 0, D3D12_SHADER_VISIBILITY_ALL);					// slot 0: b1 PassCB (gView, gProj, gInvProj)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 3, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 1: t0 space3 깊이
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 2: t1 space3 G-Buffer 노멀
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 3, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 3: t2 space3 AO 입력 (블러)
	PushTable(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 3, 1, D3D12_SHADER_VISIBILITY_ALL);		// slot 4: u0 space3 AO 출력
	Push(D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 3, D3D12_SHADER_VISIBILITY_ALL, 8);	// slot 5: b0 space3 반지름·bias·대비·거리

	auto staticSamplers = GetStaticSamplers();

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.NumParameters		= static_cast<UINT>(mParams.size());
	rootSignatureDesc.pParameters		= mParams.data();
	rootSignatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
	rootSignatureDesc.pStaticSamplers	= staticSamplers.data();
	rootSignatureDesc.Flags				= D3D12_ROOT_SIGNATURE_FLAG_NONE;

	ID3DBlob* signatureBlob = nullptr;
	ID3DBlob* errBlob = nullptr;
	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errBlob);
	if (errBlob)
		OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
	if (SUCCEEDED(hr))
		GETDEVICE->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
	else
		MSG_BOX("Failed to Serialize : SSAO RootSignature");

	Safe_Release(signatureBlob);
	Safe_Release(errBlob);

	return this;
}

CRootSignature* CRootSignature::Create()
{
	CRootSignature* pInstance = new CRootSignature;
	return pInstance;
}

void CRootSignature::Free()
{
	Safe_Release(m_RootSignature);
}
