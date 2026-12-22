// CRenderer — 렌더 그룹, 프레임 순서(Render), 생성·해제
// 기능별 구현은 Renderer_*.cpp 에 있다: GpuDriven, HiZ, Lighting, PostProcess, Ssao, Environment, Smoke, Particles, Profile, Debug
#include "Renderer_Internal.h"

// Renderer_Internal.h 에 선언한 공용 상태의 정의 (설명은 헤더에)
namespace RendererState
{
    int   DebugMode      = 0;
    float BloomThreshold = BLOOM_THRESHOLD_DEFAULT;
    int   BloomDebugView = 0;
    int   BloomMethod    = 1;
    bool  SsaoEnabled    = true;
    bool  HiZEnabled     = true;
    float BloomIntensity = BLOOM_INTENSITY_DEFAULT;
    int   TonemapMode    = TONEMAP_MODE_DEFAULT;
    int   RenderPath     = RENDER_PATH_DEFAULT;

    bool  ShowGBufferThumbnails = true;
    UINT  s_LastCullCount[2] = {};
    UINT  s_LastArgCount = 0;
    bool  FreezeCulling = false;
    _float4x4 FrozenViewProj[CULL_PASS_COUNT];
    bool  GpuCulling = true;
    bool  HideUI = false;
    int   SmokeView = 0;
    UINT  PointLightCount = 0;

    LARGE_INTEGER s_QpcFreq = {};
    LARGE_INTEGER s_FrameCpuStart = {};
    double s_SumCpuMs = 0.0, s_SumRenderMs = 0.0, s_SumBuildMs = 0.0;
    UINT   s_TimedFrames = 0;
}
using namespace RendererState;

static const wchar_t* RenderPathNames[RP_END] = { L"Forward", L"Deferred (fullscreen loop)", L"Deferred (light rect)" };

// 창 제목 표시용 (CMainApp::CalculateFrameStats)
const wchar_t* CRenderer::Get_RenderPathName()
{
    return RenderPathNames[RenderPath];
}

static double QpcToMs(const LARGE_INTEGER& from, const LARGE_INTEGER& to)
{
    return static_cast<double>(to.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(s_QpcFreq.QuadPart);
}

CRenderer::CRenderer(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList, class CGameInstance* pGameInstance) : CComponent(pDevice, pCommandList)
{
    m_GameInstance = pGameInstance;
    Safe_AddRef(m_GameInstance);
}

CRenderer::CRenderer(CRenderer& rhs) : CComponent(rhs)
{
}

void CRenderer::AddtoRenderObjects(RENDERGROUP RG, CRenderObject* pRenderObject)
{
    Safe_AddRef(pRenderObject);
    m_vRenderObjects[RG].push_back(pRenderObject);
}

void CRenderer::ResetRenderObjects()
{
    for (auto& pRenderObject : m_vRenderObjects[RG_PRIORITY]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_PRIORITY].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_NONLIGHT]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_NONLIGHT].clear();


    for (auto& pRenderObject : m_vRenderObjects[RG_NONBLEND]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_NONBLEND].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_BLEND]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_BLEND].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_UI]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_UI].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_BULLETPATH]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_BULLETPATH].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_SKINNED]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_SKINNED].clear();

    for (auto& pRenderObject : m_vRenderObjects[RG_SUBMIT]) {
        Safe_Release(pRenderObject);
    }
    m_vRenderObjects[RG_SUBMIT].clear();

    m_SubmittedInstances.clear();
    for (auto& passRanges : m_ArgRanges)
        for (auto& range : passRanges)
            range = ARG_RANGE{};
    m_ArgTotal = ARG_RANGE{};
    for (auto& range : m_CullRanges)
        range = ARG_RANGE{};
}

void CRenderer::ChangePSO(const string& PSOName)
{
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO(PSOName));
}

void CRenderer::Resize_RenderGroups()
{
    for (int i = 0; i < (int)RG_BULLETPATH; ++i)
    {
        m_vRenderObjects[i].reserve(1000);
    }
}

HRESULT CRenderer::Initialize_Prototype()
{
    __super::Initialize_Prototype();
    Resize_RenderGroups();
    m_SubmittedInstances.reserve(MAX_OBJECT_DATA);
    if (FAILED(Create_CommandSignatures()))
        return E_FAIL;
    return S_OK;
}

HRESULT CRenderer::Initialize(void* pArg)
{
    __super::Initialize(pArg);
    
    return S_OK;
}

void CRenderer::Render()
{
    LARGE_INTEGER renderBegin;
    QueryPerformanceCounter(&renderBegin);      // [측정] Render 기록 시간
    Handle_ShadowKeys();        // 8주차: 그림자맵을 새로 만들 수 있어서 커맨드를 기록하기 전에
    if (m_StaticDirty)
        Build_StaticDraws();    // 6주차: 정적 오브젝트가 등록·삭제된 프레임에만 (GPU 대기). 측정 구간 밖
    LARGE_INTEGER buildBegin, buildEnd;
    QueryPerformanceCounter(&buildBegin);       // [측정] 제출 정리 시간
    Run_Submitters();           // RG_SUBMIT (지형): 카메라·그림자 행렬이 다 정해진 지금 컬링해서 제출
    Build_IndirectDraws();      // 오브젝트들이 제출한 인스턴스 → 오브젝트 버퍼 + 인자 템플릿 + 컬링 입력 (그림자/메인 패스가 같이 쓴다)
    QueryPerformanceCounter(&buildEnd);
    if (s_QpcFreq.QuadPart != 0)
        s_SumBuildMs += QpcToMs(buildBegin, buildEnd);

#pragma region ShadowPass
    m_GameInstance->Reset_CommandList_and_Allocator(m_GameInstance->GetPSO("ShadowPSO"));
    Read_GpuTimers();           // 8주차: 이 프레임 칸에 남은 3프레임 전 GPU 시간
    Read_CullStats();           // 8주차: 같은 칸의 메인 패스 통과/가림 개수
    Begin_GpuTimer(GT_FRAME);
    Begin_GpuTimer(GT_COMPUTE);
    Upload_StaticBuffers();     // 6주차: 정적 버퍼를 새로 만든 프레임에만 스테이징 → Default 힙 복사
    Dispatch_Culling();         // 3단계: 그래픽 패스보다 먼저 GPU 가 보이는 인스턴스만 인자 버퍼에 남긴다 (PSO 는 바로 아래서 다시 건다)
    Dispatch_GrassTrample();    // 6주차: 풀 눌림 맵 회복 + 탱크 발자국 (풀 VS 가 읽기 전에)
    Prepare_Smoke();            // 7주차: 연막 노이즈(처음 한 번) + 새로 터진 연막의 복셀 복사
    End_GpuTimer(GT_COMPUTE);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowPSO"));
    BeginGpuEvent(m_CommandList, L"Shadow");
    Begin_GpuTimer(GT_SHADOW);
    m_GameInstance->Set_DescriptorHeap();
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DefaultRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(5, m_GameInstance->Get_TextureTableGpuHandle());	// gTextureMaps[0] = 힙 SRV_ENGINE_RESERVED 칸
    //m_GameInstance->Set_ViewPort_and_ScissorRect();
    CShadowMap* pShadow = m_GameInstance->m_ShadowMap;
    m_CommandList->RSSetViewports(1, &pShadow->mViewport);
    m_CommandList->RSSetScissorRects(1, &pShadow->mScissorRect);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pShadow->m_Resource,
        D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_STATE_DEPTH_WRITE));     // 배열 전체 (모든 캐스케이드)
    // slot 10 본 팔레트: 캐릭터가 Render() 에서 자기 구간 주소로 바꿔 건다. 여기서는 비어 있지 않게 버퍼 시작만 걸어 둔다
    m_CommandList->SetGraphicsRootShaderResourceView(10, m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0));
    Bind_TrackRig();
    Bind_ObjectBuffer();
    m_GameInstance->Set_ShadowPass(true);
    // 8주차 CSM: 캐스케이드마다 (배열 한 장 DSV, PassCB 1 + i 칸 = 그 캐스케이드 빛 행렬, 그 캐스케이드로 컬링한 인자)
    for (int c = 0; c < SHADOW_CASCADE_COUNT; ++c)
    {
        static const wchar_t* cascadeNames[3] = { L"Shadow Cascade 0", L"Shadow Cascade 1", L"Shadow Cascade 2" };
        CScopedGpuEvent cascadeEvent(m_CommandList, cascadeNames[c % 3]);
        m_CommandList->ClearDepthStencilView(pShadow->mhCpuDsv[c],
            D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);
        m_CommandList->OMSetRenderTargets(0, nullptr, false, &pShadow->mhCpuDsv[c]);
        m_GameInstance->Set_CurrentFramePBMats(1 + c);
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowPSO"));
        Render_NonBlend();          // PassNum 2 동안은 목록을 비우지 않아서 캐스케이드마다 다시 그릴 수 있다
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowSkinnedPSO"));   // 스키닝 캐릭터도 그림자를 드리운다
        Render_Skinned();
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowInstancedPSO")); // 오브젝트 버퍼 + ExecuteIndirect (나무, 탱크, 지형)
        Render_Instanced(IP_DEFAULT, static_cast<INSTANCE_PASS>(IPASS_SHADOW0 + c));
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowInstancedSkinnedPSO")); // 캐릭터
        Render_Instanced(IP_SKINNED, static_cast<INSTANCE_PASS>(IPASS_SHADOW0 + c));
    }
    m_GameInstance->Set_ShadowPass(false);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pShadow->m_Resource,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_GENERIC_READ));
    End_GpuTimer(GT_SHADOW);
    EndGpuEvent(m_CommandList);
#pragma endregion ShadowPass

    --PassNum;

#pragma region Normal Pass
    //m_GameInstance->Reset_CommandList_and_Allocator(m_GameInstance->GetPSO("SkyPSO"));
    // [수정 전] 메인 패스를 백버퍼에 바로 그렸다
    //m_GameInstance->Set_BackBuffer_and_DSV();

    Handle_DebugKeys();
    Update_StatusConsole();
    m_GameInstance->Set_DescriptorHeap();

    // 0) 점광원을 이번 프레임 FrameResource 버퍼에 올린다 (Forward 는 DefaultRS slot 9, Deferred 는 라이팅 RS slot 7 로 같은 버퍼를 읽는다)
    //    프레임 리소스마다 버퍼가 따로라 GPU 가 아직 읽고 있는 이전 프레임 버퍼를 덮어쓰지 않는다
    PointLightCount = m_GameInstance->m_LightMgr->Upload(m_GameInstance->Get_Current_FrameResource()->m_PointLightBuffer, MAX_POINT_LIGHTS);

    // 1) 씬을 HDR RT 에 그린다. 끝나면 HDR RT 는 RENDER_TARGET 상태
    //    L 키로 렌더 경로 순환 (같은 화면이 나와야 정상. 조명 수별 비교 측정용)
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    if (RenderPath == RP_FORWARD)
        Render_Scene_Forward();
    else
        Render_Scene_Deferred();
    Render_CullDebug();         // Z 키: 컬링 경계 구 / Q 키로 고정한 절두체 (HDR RT 에 선으로)
    Render_DebugLines();        // 8주차: Add_DebugLine 으로 모은 선 (캐릭터 뼈 F11)
    Build_HiZ();                // 8주차: 이 프레임 깊이로 Hi-Z → 다음 프레임 메인 패스 가림 컬링

    BeginGpuEvent(m_CommandList, L"PostProcess (Bloom + Tonemap)");
    Begin_GpuTimer(GT_POST);

    // 2) HDR RT 를 다 그렸으니 셰이더가 읽을 수 있는 상태로
    //    8주차: Compute Bloom 이 읽으니 PIXEL 과 NON_PIXEL 읽기 상태를 같이 (합성 PS 도 그대로 읽는다)
    Begin_GpuTimer(GT_BLOOM);
    D3D12_GPU_DESCRIPTOR_HANDLE bloomSrv{};
    if (BloomMethod == 1)
    {
        pHDR->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        bloomSrv = Render_BloomCS(pHDR, BloomDebugView == 1);
    }
    else
    {
        pHDR->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        // 2-1) Bloom bright pass: HDR(전체 해상도) → Bloom A(절반 해상도), 임계값 넘는 밝기만
        //      PostProcessRS 로 바꾸면 DefaultRS 바인딩은 무효가 된다 (UI 앞에서 다시 건다)
        CRenderTarget* pBloomA = m_GameInstance->m_BloomTarget[0];
        pBloomA->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
        pBloomA->Bind_as_Output(m_CommandList);     // 뷰포트/시저 = 절반 해상도, DSV 없음
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BrightPassPSO"));
        m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("PostProcessRS"));
        m_CommandList->SetGraphicsRootDescriptorTable(0, pHDR->Get_SRV());
        const float brightParams[4] = { BloomThreshold, 0.f, 0.f, 0.f };
        m_CommandList->SetGraphicsRoot32BitConstants(1, 4, brightParams, 0);
        m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_CommandList->DrawInstanced(3, 1, 0, 0);    // 화면 전체를 덮으므로 Clear 불필요
        pBloomA->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // 2-2) 분리형 가우시안 핑퐁: 가로 A → B, 세로 B → A. 최종 Bloom 은 A 에 남는다
        //      읽는 RT 는 PIXEL_SHADER_RESOURCE, 쓰는 RT 는 RENDER_TARGET. 같은 RT 를 읽으면서 쓸 수는 없어서 2장이 필요
        //      B 키 보기 1(bright pass 결과)에서는 블러를 건너뛴다
        CRenderTarget* pBloomB = m_GameInstance->m_BloomTarget[1];
        if (BloomDebugView != 1)
        {
            m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BlurPSO"));   // RS 는 PostProcessRS 그대로
            const float texelW = 1.0f / static_cast<float>(pBloomA->Get_Width());
            const float texelH = 1.0f / static_cast<float>(pBloomA->Get_Height());

            for (int i = 0; i < BLOOM_BLUR_ITERATIONS; ++i)
            {
                // 가로: A 읽기 → B 쓰기
                pBloomB->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
                pBloomB->Bind_as_Output(m_CommandList);
                m_CommandList->SetGraphicsRootDescriptorTable(0, pBloomA->Get_SRV());
                const float horizontal[4] = { texelW, 0.f, 0.f, 0.f };
                m_CommandList->SetGraphicsRoot32BitConstants(1, 4, horizontal, 0);
                m_CommandList->DrawInstanced(3, 1, 0, 0);
                pBloomB->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

                // 세로: B 읽기 → A 쓰기
                pBloomA->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
                pBloomA->Bind_as_Output(m_CommandList);
                m_CommandList->SetGraphicsRootDescriptorTable(0, pBloomB->Get_SRV());
                const float vertical[4] = { 0.f, texelH, 0.f, 0.f };
                m_CommandList->SetGraphicsRoot32BitConstants(1, 4, vertical, 0);
                m_CommandList->DrawInstanced(3, 1, 0, 0);
                pBloomA->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
        }
        bloomSrv = pBloomA->Get_SRV();
    }
    End_GpuTimer(GT_BLOOM);

    // 3) 백버퍼로 전환 (PRESENT → RENDER_TARGET, 클리어, 백버퍼 + 메인 DSV 바인딩)
    //    복사 패스가 화면 전체를 덮으므로 백버퍼 클리어는 사실상 필요 없지만 기존 함수를 그대로 쓴다
    //    깊이는 지우지 않는다: G-Buffer 썸네일이 이번 프레임 깊이를 읽는다 (이 뒤 패스는 전부 깊이 테스트를 안 한다)
    m_GameInstance->Set_BackBuffer_and_DSV(false);

    // 4) 최종 합성: HDR + Bloom → 노출 → 톤매핑 → 백버퍼 (R8G8B8A8_UNORM, 0~1)
    //    HDR(R16G16B16A16_FLOAT)과 백버퍼는 포맷이 달라 CopyResource 를 못 쓴다 → 셰이더로 그린다
    //    Set_BackBuffer_and_DSV 가 뷰포트를 화면 크기로 되돌려 둔 상태
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("PostProcessRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(0, pHDR->Get_SRV());       // t0 씬
    m_CommandList->SetGraphicsRootDescriptorTable(2, bloomSrv);    // t1 Bloom (절반 해상도, 선형 샘플로 늘림)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (BloomDebugView == 0)
    {
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CompositePSO"));
        const float compositeParams[4] = { BloomIntensity, TONEMAP_EXPOSURE, static_cast<float>(TonemapMode), 0.f };
        m_CommandList->SetGraphicsRoot32BitConstants(1, 4, compositeParams, 0);
    }
    else
    {
        // B 키 디버그 보기: Bloom 결과를 톤매핑 없이 그대로 화면 크기로 늘려 그린다
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CopyToBackBufferPSO"));
        m_CommandList->SetGraphicsRootDescriptorTable(0, bloomSrv);
    }
    m_CommandList->DrawInstanced(3, 1, 0, 0);
    End_GpuTimer(GT_POST);
    EndGpuEvent(m_CommandList);

    // 4-1) G-Buffer 썸네일 (H 키, Deferred 경로만)
    Begin_GpuTimer(GT_UI);
    if (ShowGBufferThumbnails && RenderPath != RP_FORWARD)
        Render_GBufferThumbnails();

    // 5) UI 는 톤매핑 영향을 받지 않게 백버퍼에 직접 그린다
    //    루트시그니처를 바꾸면 이전 바인딩이 전부 무효가 되므로 DefaultRS 를 다시 바인딩한다
    Bind_DefaultRS_for_MainPass();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("UIPSO"));
    Render_UI();
    End_GpuTimer(GT_UI);
    End_GpuTimer(GT_FRAME);
    Resolve_GpuTimers();        // Present 가 커맨드 리스트를 닫기 전에
    
    // [측정] Present 직전까지가 CPU 작업 (Present 안의 ExecuteCommandLists·스왑 대기는 뺀다)
    if (s_QpcFreq.QuadPart != 0 && s_FrameCpuStart.QuadPart != 0)
    {
        LARGE_INTEGER cpuEnd;
        QueryPerformanceCounter(&cpuEnd);
        s_SumCpuMs += QpcToMs(s_FrameCpuStart, cpuEnd);
        s_SumRenderMs += QpcToMs(renderBegin, cpuEnd);
        ++s_TimedFrames;
    }

    m_GameInstance->Present();

    PassNum = 2;

#pragma endregion Normal Pass
}

// 메인 패스(씬, UI)가 쓰는 DefaultRS 와 패스 공통 바인딩
// SetGraphicsRootSignature 를 다시 부르면 루트 인자가 전부 초기화되므로, RS 를 바꿨다 돌아올 때마다 같이 다시 건다
void CRenderer::Bind_DefaultRS_for_MainPass()
{
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DefaultRS"));
    m_GameInstance->Set_CurrentFramePBMats(0);                                                      // slot 1 PassCB(메인 카메라), slot 2 머티리얼
    m_CommandList->SetGraphicsRootDescriptorTable(4, m_GameInstance->m_ShadowMap->mhGpuSrv);        // slot 4 그림자맵
    m_CommandList->SetGraphicsRootDescriptorTable(5, m_GameInstance->Get_TextureTableGpuHandle());  // slot 5 gTextureMaps[0] = 힙 SRV_ENGINE_RESERVED 칸
    m_CommandList->SetGraphicsRoot32BitConstant(7, DebugMode, 0);                                    // slot 7 디버그 모드
    // slot 8, 9 점광원 (Forward 의 Default/PosNor PS 만 읽는다). Deferred 경로에서는 0 개로 둬서 G-Buffer 패스가 계산하지 않게
    const UINT forwardPointLights = (RenderPath == RP_FORWARD) ? PointLightCount : 0;
    m_CommandList->SetGraphicsRoot32BitConstant(8, forwardPointLights, 0);
    m_CommandList->SetGraphicsRootShaderResourceView(9, m_GameInstance->Get_Current_FrameResource()->m_PointLightBuffer->Resource()->GetGPUVirtualAddress());
    // slot 10 본 팔레트 (스키닝 캐릭터가 Render() 에서 자기 구간으로 다시 건다)
    m_CommandList->SetGraphicsRootShaderResourceView(10, m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0));
    Bind_TrackRig();
    Bind_ObjectBuffer();
    Bind_GrassParams();     // 6주차: slot 16~18 (풀 VS, 지형 PS 의 바퀴 자국)
}

// slot 12 오브젝트 버퍼 (GPU 주도 렌더링 1단계). 이번 프레임 FrameResource 의 m_ObjectBuffer 전체를 건다
// 오브젝트는 LateTick 에서 Alloc_Objects 로 받은 칸에 데이터를 채우고, Render() 에서 slot 13 에 자기 첫 칸만 바꿔 건다
// 다른 오브젝트가 Draw 할 때 slot 13 이 쓰레기 값이 아니도록 0 으로 둔다
void CRenderer::Bind_ObjectBuffer()
{
    m_CommandList->SetGraphicsRootShaderResourceView(12, m_GameInstance->Get_Current_FrameResource()->Get_ObjectBufferAddress());
    m_CommandList->SetGraphicsRoot32BitConstant(13, 0, 0);
    m_CommandList->SetGraphicsRootShaderResourceView(14, m_GameInstance->Get_Current_FrameResource()->m_TrackDeformBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootShaderResourceView(15, m_GameInstance->Get_Current_FrameResource()->Get_VisibleBuffer()->GetGPUVirtualAddress());
}

// slot 11 궤도 리그 (탱크 궤도 링크 이동, Common.hlsl 의 TrackLinkMove). 모든 탱크가 같은 버퍼를 쓴다
// 리그 파일이 없어서 버퍼가 없으면 셰이더가 읽지 않지만(gTrackLink.w = 0), 루트 SRV 를 빈 주소로 두지 않으려고 아무 버퍼나 건다
void CRenderer::Bind_TrackRig()
{
    D3D12_GPU_VIRTUAL_ADDRESS rig = m_GameInstance->Get_TrackRigAddress();
    if (rig == 0)
        rig = m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0);
    m_CommandList->SetGraphicsRootShaderResourceView(11, rig);
}

void CRenderer::Render_Priority()
{
    for (auto& pGameObject : m_vRenderObjects[RG_PRIORITY])
    {
        pGameObject->Render();

        Safe_Release(pGameObject);
    }
    m_vRenderObjects[RG_PRIORITY].clear();
}

void CRenderer::Render_NonLight()
{
    for (auto& pGameObject : m_vRenderObjects[RG_NONLIGHT])
    {
        pGameObject->Render();

        Safe_Release(pGameObject);
    }

    m_vRenderObjects[RG_NONLIGHT].clear();
}

void CRenderer::Render_NonBlend()
{
    for (auto& pGameObject : m_vRenderObjects[RG_NONBLEND])
    {
        pGameObject->Render();
        //Safe_Release(pGameObject);
        if (PassNum == 1)
        {
            Safe_Release(pGameObject);
        }
    }
    if(PassNum == 1)
        m_vRenderObjects[RG_NONBLEND].clear();
}

// 스키닝 캐릭터. NonBlend 처럼 그림자 패스(PassNum 2)와 메인 패스(PassNum 1)에서 두 번 그리고, 메인 패스에서 목록을 비운다
// PSO 는 부르는 쪽이 패스에 맞게 건다 (ShadowSkinnedPSO / SkinnedPSO / GBufferSkinnedPSO)
void CRenderer::Render_Skinned()
{
    for (auto& pGameObject : m_vRenderObjects[RG_SKINNED])
    {
        pGameObject->Render();
        if (PassNum == 1)
            Safe_Release(pGameObject);
    }
    if (PassNum == 1)
        m_vRenderObjects[RG_SKINNED].clear();
}

void CRenderer::Render_Blend()
{
    for (auto& pGameObject : m_vRenderObjects[RG_BLEND])
    {
        pGameObject->Render();

        Safe_Release(pGameObject);
    }
    m_vRenderObjects[RG_BLEND].clear();
}

void CRenderer::Render_UI()
{
    m_bRenderingUI = true;          // 탱크 포신 조준 화면: 같은 Render() 가 여기서는 조준 사각형을 그린다
    for (auto& pGameObject : m_vRenderObjects[RG_UI])
    {
        if (!HideUI)                // 숨겨도 등록 때 AddRef 한 것은 똑같이 놓아야 한다
            pGameObject->Render();

        Safe_Release(pGameObject);
    }
    m_bRenderingUI = false;
    m_vRenderObjects[RG_UI].clear();
}

void CRenderer::Render_BulletPath()
{
    for (auto& pGameObject : m_vRenderObjects[RG_BULLETPATH])
    {
        pGameObject->Render();

        Safe_Release(pGameObject);
    }
    m_vRenderObjects[RG_BULLETPATH].clear();
}

CRenderer* CRenderer::Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList, CGameInstance* pInstance)
{
    CRenderer* pRenderer = new CRenderer(pDevice, pCommandList,pInstance);

    if (FAILED(pRenderer->Initialize_Prototype()))
    {
        MSG_BOX("Failed to create Renderer prototype.");
        Safe_Release(pRenderer);
    }

    return pRenderer;
}

CComponent* CRenderer::Clone(void* pArg)
{
    AddRef();
    return this;
}

void CRenderer::Free()
{
    ResetRenderObjects();
    Release_StaticBuffers();
    m_StaticInstances.clear();
    Safe_Release(m_TrampleBuffer);
    Safe_Release(m_TrackMarkTex);
    Release_Smoke();
    Safe_Release(m_InstancedCmdSignature);
    Safe_Release(m_HiZ);
    Safe_Release(m_CullStatsBuffer);
    Safe_Release(m_CullStatsZero);
    Safe_Release(m_CullStatsReadback);
    Release_Ssao();
    Release_BloomChain();
    Safe_Release(m_TimestampReadback);
    Safe_Release(m_TimestampHeap);
    __super::Free();
}
