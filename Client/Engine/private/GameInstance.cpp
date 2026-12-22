#include "GameInstance.h"

IMPLEMENT_SINGLETON(CGameInstance)

CGameInstance::CGameInstance() : m_Graphic_Dev(CGraphic_Dev::Get_Instance()),m_FrameResourceMgr(CFrameResourceMgr::Get_Instance())
{
}

void CGameInstance::Initialize(WindowInfo& windowInfo, CRawInput* pRawInput)
{
	//ID3D12Debug* debugController;
	//D3D12GetDebugInterface(IID_PPV_ARGS(&debugController));
	//debugController->EnableDebugLayer();



	//InputDev
	m_Input_Dev = pRawInput;
	Safe_AddRef(m_Input_Dev);

	//GraphicDev
	m_Graphic_Dev->Initialize(windowInfo);

	//RandomMgr
	m_RandomMgr = CRandom_Manager::Get_Instance();
	m_RandomMgr->Tick();
	
	//FrameResourceMgr + GraphicDev
	m_FrameResourceMgr->Initialize(m_Graphic_Dev->Get_Device(), m_Graphic_Dev->Get_CommandList(), m_Graphic_Dev->Get_CommandQueue(), g_NumFrameResources);
	m_Graphic_Dev->OnResize();
	m_FrameResourceMgr->Flush_CommandQueue();
	m_FrameResourceMgr->Reset_CommandList_and_Allocator(nullptr);

	//ComponentMgr
	m_ComponentMgr = CComponentMgr::Get_Instance();
	m_ComponentMgr->AddPrototype("CBBindingCom", CBBinding::Create(Get_Device(), Get_CommandList(), m_FrameResourceMgr));

	//RootSignatureMgr
	m_RootSignatureMgr = CRootSignatureMgr::Get_Instance();
	m_RootSignatureMgr->Register("DefaultRS", CRootSignature::Create()->CreateDefaultGraphicsRootSignature());
	m_RootSignatureMgr->Register("PostProcessRS", CRootSignature::Create()->CreatePostProcessRootSignature());
	m_RootSignatureMgr->Register("DeferredLightingRS", CRootSignature::Create()->CreateDeferredLightingRootSignature());
	m_RootSignatureMgr->Register("CullRS", CRootSignature::Create()->CreateCullRootSignature());	// GPU 주도 렌더링 3단계 (compute)
	m_RootSignatureMgr->Register("CullDebugRS", CRootSignature::Create()->CreateCullDebugRootSignature());	// 3단계 경계 구 디버그 보기
	m_RootSignatureMgr->Register("TrampleRS", CRootSignature::Create()->CreateTrampleRootSignature());		// 6주차 풀 눌림 맵 (compute)
	m_RootSignatureMgr->Register("SmokeRS", CRootSignature::Create()->CreateSmokeRootSignature());			// 7주차 볼류메트릭 연막
	m_RootSignatureMgr->Register("ParticleRS", CRootSignature::Create()->CreateParticleRootSignature());	// 9주차 전투 이펙트 파티클
	m_RootSignatureMgr->Register("SmokeNoiseRS", CRootSignature::Create()->CreateSmokeNoiseRootSignature());	// 7주차 연막 노이즈 (compute, 한 번)
	m_RootSignatureMgr->Register("SmokeCarveRS", CRootSignature::Create()->CreateSmokeCarveRootSignature());	// 7주차 탱크가 연막을 헤침 (compute, 매 프레임)
	m_RootSignatureMgr->Register("BloomCSRS", CRootSignature::Create()->CreateBloomComputeRootSignature());	// 8주차 Compute Bloom 체인
	m_RootSignatureMgr->Register("SSAORS", CRootSignature::Create()->CreateSsaoRootSignature());				// 8주차 SSAO (compute)

	//ShaderMgr
	m_ShaderMgr = CShader_Mgr::Get_Instance();
	m_ShaderMgr->AddShader("DefaultVS", CShader::ST_VS, L"../bin/Shaders1/Default.hlsl", nullptr);
	m_ShaderMgr->AddShader("DefaultPS", CShader::ST_PS, L"../bin/Shaders1/Default.hlsl", nullptr);

	m_ShaderMgr->AddShader("SkyVS", CShader::ST_VS, L"../bin/Shaders1/Sky.hlsl", nullptr);
	m_ShaderMgr->AddShader("SkyPS", CShader::ST_PS, L"../bin/Shaders1/Sky.hlsl", nullptr);

	m_ShaderMgr->AddShader("PosNorVS", CShader::ST_VS, L"../bin/Shaders1/Default3.hlsl", nullptr);
	m_ShaderMgr->AddShader("PosNorPS", CShader::ST_PS, L"../bin/Shaders1/Default3.hlsl", nullptr);

	m_ShaderMgr->AddShader("EffectVS", CShader::ST_VS, L"../bin/Shaders/Effect.hlsl", nullptr);
	m_ShaderMgr->AddShader("EffectPS", CShader::ST_PS, L"../bin/Shaders/Effect.hlsl", nullptr);

	m_ShaderMgr->AddShader("UIVS", CShader::ST_VS, L"../bin/Shaders/UI.hlsl", nullptr);
	m_ShaderMgr->AddShader("UIPS", CShader::ST_PS, L"../bin/Shaders/UI.hlsl", nullptr);

	m_ShaderMgr->AddShader("ShadowVS", CShader::ST_VS, L"../bin/Shaders1/Shadows.hlsl", nullptr);
	m_ShaderMgr->AddShader("ShadowPS", CShader::ST_PS, L"../bin/Shaders1/Shadows.hlsl", nullptr);

	m_ShaderMgr->AddShader("BulletPathVS", CShader::ST_VS, L"../bin/Shaders1/BulletInstance.hlsl", nullptr);
	m_ShaderMgr->AddShader("BulletPathPS", CShader::ST_PS, L"../bin/Shaders1/BulletInstance.hlsl", nullptr);

	m_ShaderMgr->AddShader("PostProcessVS", CShader::ST_VS, L"../bin/Shaders1/PostProcess.hlsl", nullptr);
	m_ShaderMgr->AddShader("CopyToBackBufferPS", CShader::ST_PS, L"../bin/Shaders1/PostProcess.hlsl", nullptr);
	// 같은 파일에서 진입점만 다르게: CShader 는 진입점 이름을 "PS" 로 고정하므로 #define 으로 고른다
	{
		static const D3D_SHADER_MACRO brightPassDefines[] = { { "BRIGHT_PASS", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("BrightPassPS", CShader::ST_PS, L"../bin/Shaders1/PostProcess.hlsl", brightPassDefines);
		static const D3D_SHADER_MACRO blurDefines[] = { { "BLUR", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("BlurPS", CShader::ST_PS, L"../bin/Shaders1/PostProcess.hlsl", blurDefines);
		static const D3D_SHADER_MACRO compositeDefines[] = { { "COMPOSITE", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("CompositePS", CShader::ST_PS, L"../bin/Shaders1/PostProcess.hlsl", compositeDefines);
	}
	// Deferred: G-Buffer 기록 PS 는 기존 셰이더 파일에 GBUFFER 를 정의해서 컴파일 (VS 는 기존 DefaultVS / PosNorVS 그대로)
	{
		static const D3D_SHADER_MACRO gbufferDefines[] = { { "GBUFFER", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("GBufferPS", CShader::ST_PS, L"../bin/Shaders1/Default.hlsl", gbufferDefines);
		m_ShaderMgr->AddShader("GBufferPosNorPS", CShader::ST_PS, L"../bin/Shaders1/Default3.hlsl", gbufferDefines);
		m_ShaderMgr->AddShader("DeferredLightingVS", CShader::ST_VS, L"../bin/Shaders1/DeferredLighting.hlsl", nullptr);
		m_ShaderMgr->AddShader("DeferredLightingPS", CShader::ST_PS, L"../bin/Shaders1/DeferredLighting.hlsl", nullptr);
		static const D3D_SHADER_MACRO lightVolumeDefines[] = { { "POINT_LIGHT_VOLUME", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("DeferredPointLightVS", CShader::ST_VS, L"../bin/Shaders1/DeferredLighting.hlsl", lightVolumeDefines);
		m_ShaderMgr->AddShader("DeferredPointLightPS", CShader::ST_PS, L"../bin/Shaders1/DeferredLighting.hlsl", lightVolumeDefines);
		static const D3D_SHADER_MACRO thumbnailDefines[] = { { "GBUFFER_THUMBNAIL", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("GBufferThumbnailPS", CShader::ST_PS, L"../bin/Shaders1/DeferredLighting.hlsl", thumbnailDefines);
	}
	// 스키닝 (3주차): 정점 셰이더만 SKINNED 로 따로 컴파일한다 (뼈 인덱스/가중치 입력 + 팔레트 가중합)
	// 픽셀 셰이더는 VS 출력 구조가 같아서 DefaultPS / GBufferPS / ShadowPS 를 그대로 쓴다
	{
		static const D3D_SHADER_MACRO skinnedDefines[] = { { "SKINNED", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("SkinnedVS", CShader::ST_VS, L"../bin/Shaders1/Default.hlsl", skinnedDefines);
		m_ShaderMgr->AddShader("ShadowSkinnedVS", CShader::ST_VS, L"../bin/Shaders1/Shadows.hlsl", skinnedDefines);
	}
	// GPU 주도 렌더링 1단계: 오브젝트 상수를 StructuredBuffer(slot 12)에서 gObjectData[gObjectBase + SV_InstanceID] 로 읽는 VS.
	// 스키닝과 같은 방식으로 VS 만 따로 컴파일하고 PS 는 그대로 쓴다 (PS 는 b0 대신 VS 가 넘긴 ObjInfo / MaterialIndex 를 읽는다)
	{
		static const D3D_SHADER_MACRO objectBufferDefines[] = { { "OBJECT_BUFFER", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("InstancedVS", CShader::ST_VS, L"../bin/Shaders1/Default.hlsl", objectBufferDefines);
		m_ShaderMgr->AddShader("ShadowInstancedVS", CShader::ST_VS, L"../bin/Shaders1/Shadows.hlsl", objectBufferDefines);
		m_ShaderMgr->AddShader("InstancedPosNorVS", CShader::ST_VS, L"../bin/Shaders1/Default3.hlsl", objectBufferDefines);	// 드론·제트기

		// 캐릭터: 스키닝 + 오브젝트 버퍼 (팔레트 첫 칸 = ObjectData.ExtraIndex)
		static const D3D_SHADER_MACRO skinnedObjectBufferDefines[] = { { "SKINNED", "1" }, { "OBJECT_BUFFER", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("InstancedSkinnedVS", CShader::ST_VS, L"../bin/Shaders1/Default.hlsl", skinnedObjectBufferDefines);
		m_ShaderMgr->AddShader("ShadowInstancedSkinnedVS", CShader::ST_VS, L"../bin/Shaders1/Shadows.hlsl", skinnedObjectBufferDefines);
	}
	// GPU 주도 렌더링 3단계: 인스턴스 절두체 컬링 (Compute)
	m_ShaderMgr->AddShader("CullCS", CShader::ST_CS, L"../bin/Shaders1/Cull.hlsl", nullptr);
	m_ShaderMgr->AddShader("CullDebugVS", CShader::ST_VS, L"../bin/Shaders1/CullDebug.hlsl", nullptr);
	m_ShaderMgr->AddShader("CullDebugPS", CShader::ST_PS, L"../bin/Shaders1/CullDebug.hlsl", nullptr);
	m_ShaderMgr->AddShader("DebugLineVS", CShader::ST_VS, L"../bin/Shaders1/DebugLine.hlsl", nullptr);	// 8주차 디버그 선 (뼈)
	m_ShaderMgr->AddShader("ParticleVS", CShader::ST_VS, L"../bin/Shaders1/Particle.hlsl", nullptr);	// 9주차 전투 이펙트 파티클
	m_ShaderMgr->AddShader("ParticlePS", CShader::ST_PS, L"../bin/Shaders1/Particle.hlsl", nullptr);
	m_ShaderMgr->AddShader("DebugLinePS", CShader::ST_PS, L"../bin/Shaders1/DebugLine.hlsl", nullptr);
	// 6주차 풀숲: 덤불 메시의 풀잎을 정점 셰이더가 휘게 만든다 (바람 + 눌림 맵). PS 는 DefaultPS / GBufferPS 그대로
	{
		static const D3D_SHADER_MACRO grassDefines[] = { { "OBJECT_BUFFER", "1" }, { "GRASS", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("GrassVS", CShader::ST_VS, L"../bin/Shaders1/Default.hlsl", grassDefines);
		m_ShaderMgr->AddShader("TrampleCS", CShader::ST_CS, L"../bin/Shaders1/Trample.hlsl", nullptr);
		static const D3D_SHADER_MACRO trackDefines[] = { { "TRACK_MARKS", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("TrackMarkCS", CShader::ST_CS, L"../bin/Shaders1/Trample.hlsl", trackDefines);	// 바퀴 자국 찍기
	}
	{
		// 7주차 볼류메트릭 연막
		static const D3D_SHADER_MACRO compositeDefines[] = { { "SMOKE_COMPOSITE", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("SmokeVS", CShader::ST_VS, L"../bin/Shaders1/Smoke.hlsl", nullptr);
		m_ShaderMgr->AddShader("SmokePS", CShader::ST_PS, L"../bin/Shaders1/Smoke.hlsl", nullptr);
		m_ShaderMgr->AddShader("SmokeCompositePS", CShader::ST_PS, L"../bin/Shaders1/Smoke.hlsl", compositeDefines);
		m_ShaderMgr->AddShader("SmokeNoiseCS", CShader::ST_CS, L"../bin/Shaders1/SmokeNoise.hlsl", nullptr);
		m_ShaderMgr->AddShader("SmokeCarveCS", CShader::ST_CS, L"../bin/Shaders1/SmokeCarve.hlsl", nullptr);
	}
	{
		// 8주차 Compute Bloom 체인 (BloomCS.hlsl 한 파일, 매크로로 패스 선택)
		static const D3D_SHADER_MACRO prefilterDefines[] = { { "PREFILTER", "1" }, { nullptr, nullptr } };
		static const D3D_SHADER_MACRO downDefines[] = { { "DOWNSAMPLE", "1" }, { nullptr, nullptr } };
		static const D3D_SHADER_MACRO blurHDefines[] = { { "BLUR_H", "1" }, { nullptr, nullptr } };
		static const D3D_SHADER_MACRO blurVDefines[] = { { "BLUR_V", "1" }, { nullptr, nullptr } };
		static const D3D_SHADER_MACRO upDefines[] = { { "UPSAMPLE", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("BloomPrefilterCS", CShader::ST_CS, L"../bin/Shaders1/BloomCS.hlsl", prefilterDefines);
		m_ShaderMgr->AddShader("BloomDownCS", CShader::ST_CS, L"../bin/Shaders1/BloomCS.hlsl", downDefines);
		m_ShaderMgr->AddShader("BloomBlurHCS", CShader::ST_CS, L"../bin/Shaders1/BloomCS.hlsl", blurHDefines);
		m_ShaderMgr->AddShader("BloomBlurVCS", CShader::ST_CS, L"../bin/Shaders1/BloomCS.hlsl", blurVDefines);
		m_ShaderMgr->AddShader("BloomUpCS", CShader::ST_CS, L"../bin/Shaders1/BloomCS.hlsl", upDefines);
		// 8주차 SSAO
		static const D3D_SHADER_MACRO aoBlurHDefines[] = { { "BLUR_H", "1" }, { nullptr, nullptr } };
		static const D3D_SHADER_MACRO aoBlurVDefines[] = { { "BLUR_V", "1" }, { nullptr, nullptr } };
		m_ShaderMgr->AddShader("SsaoCS", CShader::ST_CS, L"../bin/Shaders1/SSAO.hlsl", nullptr);
		m_ShaderMgr->AddShader("HiZCS", CShader::ST_CS, L"../bin/Shaders1/HiZ.hlsl", nullptr);		// 8주차 Hi-Z
		m_ShaderMgr->AddShader("SsaoBlurHCS", CShader::ST_CS, L"../bin/Shaders1/SSAO.hlsl", aoBlurHDefines);
		m_ShaderMgr->AddShader("SsaoBlurVCS", CShader::ST_CS, L"../bin/Shaders1/SSAO.hlsl", aoBlurVDefines);
	}

	//PSOMgr
	// 렌더타겟 포맷 기준으로 PSO 를 두 묶음으로 나눈다 (PSO 의 RTVFormats 는 실제 바인딩한 RT 포맷과 같아야 한다)
	//   HDR RT (HDR_FORMAT)          : Default, Sky, PosNor, Effect, Ping, BulletPath  → SetRTVFormat(HDR_FORMAT)
	//   백버퍼 (R8G8B8A8_UNORM, 기본) : UI, CopyToBackBuffer
	//   RT 없음                      : Shadow
	m_PSOMgr = CPSOMgr::Get_Instance();

	m_PSOMgr->AddPSO("DefaultPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("DefaultVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("DefaultPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		SetRTVFormat(HDR_FORMAT)->
		Create_PSO());

	m_PSOMgr->AddPSO("SkyPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_POS_NOR_TEX)->
		SetVS(m_ShaderMgr->GetShaderObj("SkyVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("SkyPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		SetForSkyBox()->
		SetRTVFormat(HDR_FORMAT)->
		Create_PSO());

	m_PSOMgr->AddPSO("PosNorPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("PosNorVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("PosNorPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		SetRTVFormat(HDR_FORMAT)->
		Create_PSO());

	m_PSOMgr->AddPSO("EffectPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("EffectVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("EffectPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		set_Disable_Depth_Write()->
		set_Blend_Enable()->
		SetRTVFormat(HDR_FORMAT)->
		Create_PSO());

	m_PSOMgr->AddPSO("UIPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("UIVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("UIPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		set_Blend_Enable()->
		set_Disable_Depth_Write()->
		set_Disable_Depth_Test()->
		Create_PSO());

	m_PSOMgr->AddPSO("PingPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("EffectVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("EffectPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		set_Blend_Enable()->
		set_Disable_Depth_Write()->
		set_Disable_Depth_Test()->
		SetRTVFormat(HDR_FORMAT)->		// RG_BLEND 안에서 Ping 이 ChangePSO 로 바꿔 쓰므로 HDR RT 기준
		Create_PSO());			//그리는 순서는 유아이보다 먼저 그리는 방법은 PosinImage처럼

	m_PSOMgr->AddPSO("ShadowPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("ShadowVS"))->
		SetPS(nullptr)->	// 8주차: 깊이만 쓴다 (ShadowPS 는 ALPHA_TEST 없이 샘플링만 하던 빈 셰이더)
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		setForShadow()->
		Create_PSO());

	m_PSOMgr->AddPSO("BulletPathPSO", CPSO::Create()->
		SetInputLayout(CPSO::IT_MESH)->
		SetVS(m_ShaderMgr->GetShaderObj("BulletPathVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("BulletPathPS"))->
		SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
		set_Blend_Enable()->
		set_Disable_Depth_Write()->
		SetRTVFormat(HDR_FORMAT)->
		Create_PSO());

	// HDR RT → 백버퍼 풀스크린 복사 (톤매핑 전 임시). 정점 버퍼 없음, 깊이 안 씀
	// DSV 포맷은 기본값(D24S8) 그대로: 백버퍼 패스에서 메인 DSV 를 같이 바인딩해 두기 때문
	m_PSOMgr->AddPSO("CopyToBackBufferPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("PostProcessVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("CopyToBackBufferPS"))->
		SetRS(m_RootSignatureMgr->Get("PostProcessRS"))->
		set_Disable_Depth_Test()->
		set_Disable_Depth_Write()->
		set_Cull_None()->
		Create_PSO());

	// HDR + Bloom 합성 + 톤매핑 → 백버퍼. 복사 PSO 와 같은 설정에 PS 만 다르다 (복사 PSO 는 B 키 디버그 보기에 계속 쓴다)
	m_PSOMgr->AddPSO("CompositePSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("PostProcessVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("CompositePS"))->
		SetRS(m_RootSignatureMgr->Get("PostProcessRS"))->
		set_Disable_Depth_Test()->
		set_Disable_Depth_Write()->
		set_Cull_None()->
		Create_PSO());

	// Bloom bright pass: HDR RT(전체 해상도) → Bloom A(절반 해상도, HDR_FORMAT). 깊이 버퍼 없음
	m_PSOMgr->AddPSO("BrightPassPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("PostProcessVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("BrightPassPS"))->
		SetRS(m_RootSignatureMgr->Get("PostProcessRS"))->
		SetRTVFormat(HDR_FORMAT)->
		SetNoDepthStencil()->
		set_Cull_None()->
		Create_PSO());

	// Bloom 분리형 가우시안 (가로/세로 공용, 방향은 루트 상수로). Bloom A ↔ B 핑퐁
	m_PSOMgr->AddPSO("BlurPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("PostProcessVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("BlurPS"))->
		SetRS(m_RootSignatureMgr->Get("PostProcessRS"))->
		SetRTVFormat(HDR_FORMAT)->
		SetNoDepthStencil()->
		set_Cull_None()->
		Create_PSO());

	// Deferred G-Buffer 패스: 같은 정점 셰이더, PS 만 G-Buffer 4장(MRT)에 쓰는 버전. 깊이는 평소처럼 쓴다
	{
		const DXGI_FORMAT gbufferFormats[GBUFFER_COUNT] = {
			GBUFFER_FORMAT_ALBEDO, GBUFFER_FORMAT_NORMAL, GBUFFER_FORMAT_MATERIAL, GBUFFER_FORMAT_EMISSIVE };

		m_PSOMgr->AddPSO("GBufferPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("DefaultVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferPosNorPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("PosNorVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPosNorPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());
	}

	// Deferred 라이팅 패스: G-Buffer + 깊이를 읽어 HDR RT 에 조명 결과를 쓴다. 풀스크린 삼각형, 깊이 버퍼 안 묶음
	// (깊이를 SRV 로 읽는 중이라 DSV 로 동시에 묶을 수 없다)
	m_PSOMgr->AddPSO("DeferredLightingPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("DeferredLightingVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("DeferredLightingPS"))->
		SetRS(m_RootSignatureMgr->Get("DeferredLightingRS"))->
		SetRTVFormat(HDR_FORMAT)->
		SetNoDepthStencil()->
		set_Cull_None()->
		Create_PSO());

	// Deferred 점광원 영역 패스: 점광원 하나 = 화면 사각형 하나(인스턴스). 결과를 HDR RT 에 더한다
	m_PSOMgr->AddPSO("DeferredPointLightPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("DeferredPointLightVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("DeferredPointLightPS"))->
		SetRS(m_RootSignatureMgr->Get("DeferredLightingRS"))->
		SetRTVFormat(HDR_FORMAT)->
		SetNoDepthStencil()->
		set_Cull_None()->
		set_Blend_Additive()->
		Create_PSO());

	// G-Buffer 썸네일 (H 키): 백버퍼 왼쪽 위에 G-Buffer 를 작게 그린다. 백버퍼 포맷(기본 R8G8B8A8_UNORM), 깊이 버퍼 안 묶음
	m_PSOMgr->AddPSO("GBufferThumbnailPSO", CPSO::Create()->
		SetNoInputLayout()->
		SetVS(m_ShaderMgr->GetShaderObj("DeferredLightingVS"))->
		SetPS(m_ShaderMgr->GetShaderObj("GBufferThumbnailPS"))->
		SetRS(m_RootSignatureMgr->Get("DeferredLightingRS"))->
		SetNoDepthStencil()->
		set_Cull_None()->
		Create_PSO());

	// 스키닝 PSO 3개 (3주차). 입력 레이아웃만 VTXANIMMESH 로 다르고 나머지는 짝이 되는 일반 PSO 와 같다
	//   SkinnedPSO        : Forward 경로 (DefaultPSO 짝)
	//   GBufferSkinnedPSO : Deferred 기하 패스 (GBufferPSO 짝)
	//   ShadowSkinnedPSO  : 그림자 패스 (ShadowPSO 짝). 그림자도 움직이는 포즈로 찍혀야 하니까
	{
		const DXGI_FORMAT gbufferFormats[GBUFFER_COUNT] = {
			GBUFFER_FORMAT_ALBEDO, GBUFFER_FORMAT_NORMAL, GBUFFER_FORMAT_MATERIAL, GBUFFER_FORMAT_EMISSIVE };

		m_PSOMgr->AddPSO("SkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("SkinnedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("DefaultPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormat(HDR_FORMAT)->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferSkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("SkinnedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());

		m_PSOMgr->AddPSO("ShadowSkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("ShadowSkinnedVS"))->
			SetPS(nullptr)->	// 8주차: 깊이만 쓴다 (ShadowPS 는 ALPHA_TEST 없이 샘플링만 하던 빈 셰이더)
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			setForShadow()->
			Create_PSO());
	}

	// 오브젝트 버퍼 인스턴싱 PSO 3개 (GPU 주도 렌더링, CRenderer::Render_Instanced 의 ExecuteIndirect). VS 만 OBJECT_BUFFER 버전이고 나머지는 짝 PSO 와 같다
	//   InstancedPSO        : Forward 경로 (DefaultPSO 짝)
	//   GBufferInstancedPSO : Deferred 기하 패스 (GBufferPSO 짝)
	//   ShadowInstancedPSO  : 그림자 패스 (ShadowPSO 짝)
	{
		const DXGI_FORMAT gbufferFormats[GBUFFER_COUNT] = {
			GBUFFER_FORMAT_ALBEDO, GBUFFER_FORMAT_NORMAL, GBUFFER_FORMAT_MATERIAL, GBUFFER_FORMAT_EMISSIVE };

		m_PSOMgr->AddPSO("InstancedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("DefaultPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormat(HDR_FORMAT)->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferInstancedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());

		m_PSOMgr->AddPSO("ShadowInstancedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("ShadowInstancedVS"))->
			SetPS(nullptr)->	// 8주차: 깊이만 쓴다 (ShadowPS 는 ALPHA_TEST 없이 샘플링만 하던 빈 셰이더)
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			setForShadow()->
			Create_PSO());

		// IP_POSNOR (드론·제트기): PosNorPSO / GBufferPosNorPSO 짝. 그림자 패스에는 원래 안 그린다
		m_PSOMgr->AddPSO("InstancedPosNorPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedPosNorVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("PosNorPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormat(HDR_FORMAT)->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferInstancedPosNorPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedPosNorVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPosNorPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());

		// IP_SKINNED (캐릭터): SkinnedPSO / GBufferSkinnedPSO / ShadowSkinnedPSO 짝
		m_PSOMgr->AddPSO("InstancedSkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedSkinnedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("DefaultPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormat(HDR_FORMAT)->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferInstancedSkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("InstancedSkinnedVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			Create_PSO());

		// GPU 주도 렌더링 3단계: 컬링 Compute PSO
		m_PSOMgr->AddPSO("CullPSO", CPSO::Create()->Create_ComputePSO(
			m_RootSignatureMgr->Get("CullRS"), m_ShaderMgr->GetShaderObj("CullCS")));

		// 경계 구 디버그 보기: 선, 정점 버퍼 없음, HDR RT 에 깊이 테스트만 (쓰기 안 함)
		// 8주차 디버그 선: CullDebugRS 재사용, 깊이 테스트 끔 (몸 안의 뼈도 보이게)
		// 9주차 전투 이펙트 파티클: 프리멀티플라이드 알파 한 패스, DSV 없음 (PS 가 깊이로 직접 가림)
		m_PSOMgr->AddPSO("ParticlePSO", CPSO::Create()->
			SetNoInputLayout()->
			SetVS(m_ShaderMgr->GetShaderObj("ParticleVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("ParticlePS"))->
			SetRS(m_RootSignatureMgr->Get("ParticleRS"))->
			SetRTVFormat(HDR_FORMAT)->
			SetNoDepthStencil()->
			set_Cull_None()->
			set_Blend_Premultiplied()->
			Create_PSO());

		m_PSOMgr->AddPSO("DebugLinePSO", CPSO::Create()->
			SetNoInputLayout()->
			SetLineTopology()->
			SetVS(m_ShaderMgr->GetShaderObj("DebugLineVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("DebugLinePS"))->
			SetRS(m_RootSignatureMgr->Get("CullDebugRS"))->
			SetRTVFormat(HDR_FORMAT)->
			set_Cull_None()->
			set_Disable_Depth_Write()->
			set_Disable_Depth_Test()->
			Create_PSO());

		m_PSOMgr->AddPSO("CullDebugPSO", CPSO::Create()->
			SetNoInputLayout()->
			SetLineTopology()->
			SetVS(m_ShaderMgr->GetShaderObj("CullDebugVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("CullDebugPS"))->
			SetRS(m_RootSignatureMgr->Get("CullDebugRS"))->
			SetRTVFormat(HDR_FORMAT)->
			set_Cull_None()->
			set_Disable_Depth_Write()->
			Create_PSO());

		m_PSOMgr->AddPSO("ShadowInstancedSkinnedPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_ANIM_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("ShadowInstancedSkinnedVS"))->
			SetPS(nullptr)->	// 8주차: 깊이만 쓴다 (ShadowPS 는 ALPHA_TEST 없이 샘플링만 하던 빈 셰이더)
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			setForShadow()->
			Create_PSO());

		// IP_GRASS (6주차 풀숲): 정점 셰이더만 GRASS, 양면(풀잎은 얇은 판)이라 컬링 끔. 그림자는 드리우지 않는다 (받기만)
		m_PSOMgr->AddPSO("GrassPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("GrassVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("DefaultPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormat(HDR_FORMAT)->
			set_Cull_None()->
			Create_PSO());

		m_PSOMgr->AddPSO("GBufferGrassPSO", CPSO::Create()->
			SetInputLayout(CPSO::IT_MESH)->
			SetVS(m_ShaderMgr->GetShaderObj("GrassVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("GBufferPS"))->
			SetRS(m_RootSignatureMgr->Get("DefaultRS"))->
			SetRTVFormats(GBUFFER_COUNT, gbufferFormats)->
			set_Cull_None()->
			Create_PSO());

		// 풀 눌림 맵: 회복 + 탱크 발자국 (Compute)
		m_PSOMgr->AddPSO("TramplePSO", CPSO::Create()->Create_ComputePSO(
			m_RootSignatureMgr->Get("TrampleRS"), m_ShaderMgr->GetShaderObj("TrampleCS")));
		// 바퀴 자국 맵 (Compute, 같은 RS)
		m_PSOMgr->AddPSO("TrackMarkPSO", CPSO::Create()->Create_ComputePSO(
			m_RootSignatureMgr->Get("TrampleRS"), m_ShaderMgr->GetShaderObj("TrackMarkCS")));

		// 7주차 볼류메트릭 연막: (1) 레이마칭 → 절반 해상도 RT (rgb 산란광, a 투과율)  (2) 깊이 맞춰 올려서 HDR RT 에 합성
		// 9주차: 두 번째 출력 = 연막 앞·뒤 거리 (파티클이 연막 뒤에 있는지 본다)
		const DXGI_FORMAT smokeFormats[2] = { HDR_FORMAT, DXGI_FORMAT_R16G16_FLOAT };
		m_PSOMgr->AddPSO("SmokeRaymarchPSO", CPSO::Create()->
			SetNoInputLayout()->
			SetVS(m_ShaderMgr->GetShaderObj("SmokeVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("SmokePS"))->
			SetRS(m_RootSignatureMgr->Get("SmokeRS"))->
			SetRTVFormats(2, smokeFormats)->
			SetNoDepthStencil()->
			set_Cull_None()->
			Create_PSO());
		m_PSOMgr->AddPSO("SmokeCompositePSO", CPSO::Create()->
			SetNoInputLayout()->
			SetVS(m_ShaderMgr->GetShaderObj("SmokeVS"))->
			SetPS(m_ShaderMgr->GetShaderObj("SmokeCompositePS"))->
			SetRS(m_RootSignatureMgr->Get("SmokeRS"))->
			SetRTVFormat(HDR_FORMAT)->
			SetNoDepthStencil()->
			set_Cull_None()->
			set_Blend_Transmittance()->
			Create_PSO());
		m_PSOMgr->AddPSO("SmokeNoisePSO", CPSO::Create()->Create_ComputePSO(
			m_RootSignatureMgr->Get("SmokeNoiseRS"), m_ShaderMgr->GetShaderObj("SmokeNoiseCS")));
		m_PSOMgr->AddPSO("SmokeCarvePSO", CPSO::Create()->Create_ComputePSO(
			m_RootSignatureMgr->Get("SmokeCarveRS"), m_ShaderMgr->GetShaderObj("SmokeCarveCS")));
	}
	{
		// 8주차 Compute Bloom 체인
		const char* names[5][2] = { { "BloomPrefilterPSO", "BloomPrefilterCS" }, { "BloomDownPSO", "BloomDownCS" },
			{ "BloomBlurHPSO", "BloomBlurHCS" }, { "BloomBlurVPSO", "BloomBlurVCS" }, { "BloomUpPSO", "BloomUpCS" } };
		for (auto& n : names)
			m_PSOMgr->AddPSO(n[0], CPSO::Create()->Create_ComputePSO(m_RootSignatureMgr->Get("BloomCSRS"), m_ShaderMgr->GetShaderObj(n[1])));
		// 8주차 SSAO
		m_PSOMgr->AddPSO("HiZPSO", CPSO::Create()->Create_ComputePSO(m_RootSignatureMgr->Get("BloomCSRS"), m_ShaderMgr->GetShaderObj("HiZCS")));
		const char* aoNames[3][2] = { { "SsaoPSO", "SsaoCS" }, { "SsaoBlurHPSO", "SsaoBlurHCS" }, { "SsaoBlurVPSO", "SsaoBlurVCS" } };
		for (auto& n : aoNames)
			m_PSOMgr->AddPSO(n[0], CPSO::Create()->Create_ComputePSO(m_RootSignatureMgr->Get("SSAORS"), m_ShaderMgr->GetShaderObj(n[1])));
	}

	//Renderer
	m_MainRenderer = CRenderer::Create(Get_Device(),Get_CommandList(),this);
	m_ComponentMgr->AddPrototype("RendererCom", m_MainRenderer);

	//ObjectMgr
	m_ObjectMgr = CObjectMgr::Get_Instance();

	//MaterialMgr
	m_MaterialMgr = CMaterialMgr::Get_Instance();
	m_MaterialMgr->Resize();

	//TextureMgr
	m_TextureMgr = CTextureMgr::Get_Instance();
	m_TextureMgr->Resize_TexMap();
	m_TextureMgr->Make_DescriptorHeap();
	m_TextureMgr->Add_DefaultTexture();	// 텍스처 인덱스 0 = 분홍. MainApp 텍스처보다 먼저 등록해야 실제 텍스처가 1번부터 된다

	m_ShadowMap = CShadowMap::Get_Instance();
	m_ShadowMap->Initialize();

	m_LightMgr = CLightMgr::Create();

	// HDR 씬 렌더타겟 (Bloom 1단계). 백버퍼와 같은 해상도, RTV/SRV 는 엔진 예약 칸에 만든다
	// 클리어 값 = Clear() 에서 쓰는 색. 메인 패스는 스카이가 먼저 화면 전체를 덮으므로 검정이면 충분
	{
		const FLOAT hdrClearColor[4] = { 0.f, 0.f, 0.f, 1.f };
		m_HDRTarget = CRenderTarget::Create(Get_ClientWidth(), Get_ClientHeight(), HDR_FORMAT, hdrClearColor,
			Get_EngineRtv(RTV_SLOT_HDR),
			Get_EngineSrvCpuHandle(SRV_SLOT_HDR),
			Get_EngineSrvGpuHandle(SRV_SLOT_HDR));

		// Bloom 핑퐁 RT 2장 (절반 해상도). 블러는 넓게 퍼질수록 좋고 픽셀 수가 1/4 이라 싸다
		// A: bright pass 결과 → 세로 블러 결과(최종 bloom), B: 가로 블러 결과(중간)
		const UINT bloomWidth = (Get_ClientWidth() + 1) / 2;
		const UINT bloomHeight = (Get_ClientHeight() + 1) / 2;
		const UINT bloomRtv[2] = { RTV_SLOT_BLOOM_A, RTV_SLOT_BLOOM_B };
		const UINT bloomSrv[2] = { SRV_SLOT_BLOOM_A, SRV_SLOT_BLOOM_B };
		for (int i = 0; i < 2; ++i)
		{
			m_BloomTarget[i] = CRenderTarget::Create(bloomWidth, bloomHeight, HDR_FORMAT, hdrClearColor,
				Get_EngineRtv(bloomRtv[i]),
				Get_EngineSrvCpuHandle(bloomSrv[i]),
				Get_EngineSrvGpuHandle(bloomSrv[i]));
		}
	}

	// Deferred G-Buffer 4장 (전체 해상도). RTV 엔진 3~6, SRV 엔진 4~7
	// 라이팅 패스가 깊이 1(하늘)인 픽셀은 안 읽고, 나머지는 기하 패스가 매 프레임 덮어쓰므로 Clear 는 안 한다
	{
		const DXGI_FORMAT gbufferFormats[GBUFFER_COUNT] = {
			GBUFFER_FORMAT_ALBEDO, GBUFFER_FORMAT_NORMAL, GBUFFER_FORMAT_MATERIAL, GBUFFER_FORMAT_EMISSIVE };
		const FLOAT zeroColor[4] = { 0.f, 0.f, 0.f, 0.f };
		for (int i = 0; i < GBUFFER_COUNT; ++i)
		{
			m_GBuffer[i] = CRenderTarget::Create(Get_ClientWidth(), Get_ClientHeight(), gbufferFormats[i], zeroColor,
				Get_EngineRtv(RTV_SLOT_GBUFFER0 + i),
				Get_EngineSrvCpuHandle(SRV_SLOT_GBUFFER0 + i),
				Get_EngineSrvGpuHandle(SRV_SLOT_GBUFFER0 + i));
		}

		// 메인 깊이 버퍼에 SRV 추가 (그림자맵과 같은 방식: 리소스는 TYPELESS, DSV 는 D24_UNORM_S8_UINT, SRV 는 R24_UNORM_X8_TYPELESS)
		// 깊이 24비트만 읽고 스텐실 8비트는 버린다. 그래픽 장치가 OnResize 로 깊이 버퍼를 다시 만들면 이 SRV 도 다시 만들어야 한다
		D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
		depthSrv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
		depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		depthSrv.Texture2D.MostDetailedMip = 0;
		depthSrv.Texture2D.MipLevels = 1;
		Get_Device()->CreateShaderResourceView(Get_DepthStencilBuffer(), &depthSrv, Get_EngineSrvCpuHandle(SRV_SLOT_DEPTH));
	}

	m_Graphic_Dev->Execute_CommandList();

	m_FrameResourceMgr->Flush_CommandQueue();

	m_FrameResourceMgr->Reset_CommandList_and_Allocator(nullptr);

}

void CGameInstance::Update(CTimer* pTimer)
{
	m_FrameResourceMgr->BeginFrame();
	CRenderer::Mark_FrameCpuStart();	// [측정] 펜스 대기 뒤부터 CPU 작업 시간

	m_ObjectMgr->Update(pTimer->DeltaTime());
}

void CGameInstance::Late_Update(CTimer* pTimer)
{
	m_ShadowMap->Late_Update();

	m_LightMgr->Update(pTimer->DeltaTime());	// 수명 끝난 점광원 제거 (오브젝트 LateTick 에서 새로 넣은 건 이번 프레임에 바로 그려진다)
	
	m_ObjectMgr->LateUpdate(pTimer->DeltaTime());

	m_MaterialMgr->Update_Mats();
}

void CGameInstance::Draw()
{
	m_MainRenderer->Render();

	m_FrameResourceMgr->SignalAndAdvance();

	m_MainRenderer->ResetRenderObjects();
}

void CGameInstance::Free()
{
	//CGameInstance::Release();
}

/*  궤도 리그(링크 경로 + 정점별 경로 위치)를 GPU 버퍼 하나로 올린다. 모든 탱크가 같이 쓴다.
	초기화 중(커맨드 리스트가 열려 있을 때) 한 번 부른다. 복사 명령이 그 리스트에 기록되므로
	업로드 버퍼는 실행이 끝날 때까지 살아 있어야 해서 종료 때까지 들고 있는다(작다: 약 2.4MB).
	셰이더에서는 Common.hlsl 의 gTrackRig (StructuredBuffer<float>, t4 space1, DefaultRS slot 11) */
HRESULT CGameInstance::Create_TrackRigBuffer(const void* pData, UINT64 iByteSize)
{
	if (m_pTrackRigBuffer || !pData || iByteSize == 0)
		return E_FAIL;

	m_pTrackRigBuffer = d3dUtil::CreateDefaultBuffer(Get_Device(), Get_CommandList(), pData, iByteSize, &m_pTrackRigUpload);
	if (!m_pTrackRigBuffer)
		return E_FAIL;

	m_pTrackRigBuffer->SetName(L"TrackRig");
	return S_OK;
}

void CGameInstance::Release_Engine()
{
	m_FrameResourceMgr->Flush_CommandQueue();
	Safe_Release(m_MainRenderer); //Renderer만 삭제할 때, GameInstance를 릴리즈 해야 합니다.
	CGameInstance::Release();
	Safe_Release(m_ObjectMgr);
	Safe_Release(m_MainRenderer);
	Safe_Release(m_ComponentMgr);
	Safe_Release(m_ShaderMgr);
	Safe_Release(m_PSOMgr);
	Safe_Release(m_RootSignatureMgr);
	Safe_Release(m_FrameResourceMgr);
	// D3D 리소스를 가진 매니저는 Graphic_Dev(Device)보다 먼저 해제한다.
	// Graphic_Dev::Free()의 ReportLiveDeviceObjects에 정상 텍스처가 누수로 섞여 나오지 않게 하기 위함
	for (int i = 0; i < GBUFFER_COUNT; ++i)
		Safe_Release(m_GBuffer[i]);
	Safe_Release(m_LightMgr);
	Safe_Release(m_BloomTarget[0]);
	Safe_Release(m_BloomTarget[1]);
	Safe_Release(m_HDRTarget);
	Safe_Release(m_pTrackRigBuffer);
	Safe_Release(m_pTrackRigUpload);
	Safe_Release(m_ShadowMap);
	Safe_Release(m_TextureMgr);
	Safe_Release(m_MaterialMgr);
	Safe_Release(m_Graphic_Dev);
	Safe_Release(m_Input_Dev);
	//Safe_Release(m_TextureMgr);	// [수정 전 위치]
	//Safe_Release(m_MaterialMgr);	// [수정 전 위치]
	Safe_Release(m_RandomMgr);
}
