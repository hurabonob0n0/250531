// CRenderer — 장면 그리기: Forward 경로와 Deferred 경로(G-Buffer → 조명 → 점광원)
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// [Forward] 물체를 그리면서 조명까지 계산한다 (Default.hlsl PS 가 그림자, 노멀맵, 조명, 반사를 한 번에)
void CRenderer::Render_Scene_Forward()
{
    CScopedGpuEvent gpuEvent(m_CommandList, L"Forward Scene");
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    pHDR->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
    m_GameInstance->Set_ViewPort_and_ScissorRect();    // 그림자 패스가 바꿔 둔 뷰포트를 화면 크기로 되돌림
    pHDR->Clear(m_CommandList);
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, &dsv);
    Begin_GpuTimer(GT_SCENE);

    Bind_DefaultRS_for_MainPass();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SkyPSO"));
    Render_Priority();      // 카메라가 스카이를 그리면서 slot 3 에 큐브맵을 건다 (DefaultPS 반사가 이걸 쓴다)

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("PosNorPSO"));
    Render_NonLight();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("DefaultPSO"));
    Render_NonBlend();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SkinnedPSO"));
    Render_Skinned();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("InstancedPosNorPSO"));
    Render_Instanced(IP_POSNOR, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("InstancedPSO"));
    Render_Instanced(IP_DEFAULT, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("InstancedSkinnedPSO"));
    Render_Instanced(IP_SKINNED, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GrassPSO"));            // 6주차 풀숲
    Render_Instanced(IP_GRASS, IPASS_MAIN);
    End_GpuTimer(GT_SCENE);

    Begin_GpuTimer(GT_TRANSPARENT);         // Forward: 연기 + 반투명 (스카이는 위 씬 안)
    if (DebugMode == 0)
        Render_Smoke(PointLightCount);      // 7주차: 불투명·스카이 다음, 반투명 전

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("EffectPSO"));
    Render_Blend();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BulletPathPSO"));
    Render_BulletPath();
    if (DebugMode == 0)
        Render_Particles();                 // 9주차 전투 이펙트 (반투명 다음, 뒤→앞)
    End_GpuTimer(GT_TRANSPARENT);
}

// [Deferred]
//   (1) 기하 패스  : 불투명 물체 → G-Buffer 4장 + 깊이. 조명 계산 없음
//   (2) 라이팅 패스: 풀스크린 삼각형. 픽셀마다 G-Buffer 를 읽고 깊이로 월드 위치를 복원해 조명 → HDR RT
//   (3) Forward    : 스카이, 반투명(Effect/Ping/BulletPath)을 HDR RT 위에 그대로 그린다
//                    반투명은 G-Buffer 에 담을 수 없다 (픽셀당 표면 하나뿐이라)
void CRenderer::Render_Scene_Deferred()
{
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    CRenderTarget** ppGBuffer = m_GameInstance->m_GBuffer;
    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();

    // (1) 기하 패스 -------------------------------------------------------------
    // G-Buffer 는 Clear 하지 않는다: 하늘(깊이 1) 픽셀은 라이팅 패스가 안 읽고, 나머지는 여기서 전부 덮어쓴다
    D3D12_CPU_DESCRIPTOR_HANDLE gbufferRtv[GBUFFER_COUNT];
    for (int i = 0; i < GBUFFER_COUNT; ++i)
    {
        ppGBuffer[i]->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
        gbufferRtv[i] = ppGBuffer[i]->Get_RTV();
    }
    BeginGpuEvent(m_CommandList, L"Deferred G-Buffer");
    Begin_GpuTimer(GT_SCENE);
    m_GameInstance->Set_ViewPort_and_ScissorRect();
    m_CommandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);
    // RTV 4개 = PS 의 SV_Target0~3. 칸이 연속이 아니어도 되게 배열로 넘긴다 (RTsSingleHandleToDescriptorRange = FALSE)
    m_CommandList->OMSetRenderTargets(GBUFFER_COUNT, gbufferRtv, FALSE, &dsv);

    Bind_DefaultRS_for_MainPass();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferPosNorPSO"));
    Render_NonLight();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferPSO"));
    Render_NonBlend();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferSkinnedPSO"));
    Render_Skinned();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferInstancedPosNorPSO"));
    Render_Instanced(IP_POSNOR, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferInstancedPSO"));
    Render_Instanced(IP_DEFAULT, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferInstancedSkinnedPSO"));
    Render_Instanced(IP_SKINNED, IPASS_MAIN);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferGrassPSO"));     // 6주차 풀숲
    Render_Instanced(IP_GRASS, IPASS_MAIN);
    End_GpuTimer(GT_SCENE);
    EndGpuEvent(m_CommandList);

    // (2) 라이팅 패스 -----------------------------------------------------------
    // G-Buffer 와 깊이를 셰이더가 읽을 수 있게. 깊이는 DSV 로 묶은 채로 SRV 로 읽을 수 없어서 출력은 HDR RT 하나만 묶는다
    // 8주차: 깊이와 노멀(1번)은 SSAO Compute 도 읽어서 NON_PIXEL 읽기 상태를 같이 켠다
    const D3D12_RESOURCE_STATES depthReadState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    for (int i = 0; i < GBUFFER_COUNT; ++i)
        ppGBuffer[i]->Transition(m_CommandList, (i == 1) ? depthReadState : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, depthReadState));

    // (1-1) 8주차 SSAO: 깊이 + 노멀 → 절반 해상도 AO (Compute). 라이팅이 간접광에 곱한다
    const bool ssaoOn = SsaoEnabled;
    if (ssaoOn)
    {
        Begin_GpuTimer(GT_SSAO);
        Dispatch_Ssao();
        End_GpuTimer(GT_SSAO);
    }

    BeginGpuEvent(m_CommandList, L"Deferred Lighting (directional)");
    Begin_GpuTimer(GT_LIGHTING);
    pHDR->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
    pHDR->Bind_as_Output(m_CommandList);    // 화면 전체를 덮어쓰므로 Clear 불필요

    // 큐브맵(반사용): Forward 에서는 카메라가 스카이를 그리며 slot 3 에 걸어 줬지만, 라이팅은 스카이보다 먼저라 직접 찾는다
    static const _uint skyTexIndex = m_GameInstance->Find_Texture("SkyBox");

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("DeferredLightingPSO"));
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DeferredLightingRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(0, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_GBUFFER0));   // t0~t4 space2
    m_GameInstance->Set_CurrentFramePBMats(0);                                                                      // slot 1 PassCB, slot 2 머티리얼
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_TextureGpuHandle(skyTexIndex));          // t0 큐브맵
    m_CommandList->SetGraphicsRootDescriptorTable(4, m_GameInstance->m_ShadowMap->mhGpuSrv);                       // t1 그림자맵
    m_CommandList->SetGraphicsRoot32BitConstant(5, DebugMode, 0);                                                   // b2 디버그 보기

    // 동적 점광원 (Render() 시작에서 업로드한 버퍼)
    //   경로 1: 이 풀스크린 패스 안에서 모든 픽셀이 모든 점광원을 돈다 → b3 = 개수
    //   경로 2: 여기서는 0 개, 아래 영역 패스에서 점광원마다 덮는 사각형만 그린다
    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    const UINT fullscreenPointLights = (RenderPath == RP_DEFERRED_FULLSCREEN) ? PointLightCount : 0;
    m_CommandList->SetGraphicsRoot32BitConstant(6, fullscreenPointLights, 0);                                       // b3 점광원 개수
    m_CommandList->SetGraphicsRootShaderResourceView(7, pFrame->m_PointLightBuffer->Resource()->GetGPUVirtualAddress()); // t2 space1
    // 8주차 SSAO: slot 8 t5 space2 결과, slot 9 b0 space2 켬/끔. 꺼져 있으면 아무 Texture2D 칸(분홍 0번)을 걸고 셰이더가 안 읽는다
    const bool aoReady = ssaoOn && m_SsaoTex[0] != nullptr;
    m_CommandList->SetGraphicsRootDescriptorTable(8, aoReady ? m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SSAO) : m_GameInstance->Get_TextureGpuHandle(0));
    m_CommandList->SetGraphicsRoot32BitConstant(9, aoReady ? 1u : 0u, 0);
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_CommandList->DrawInstanced(3, 1, 0, 0);
    EndGpuEvent(m_CommandList);

    // (2-1) 점광원 영역 패스: 점광원 하나 = 인스턴스 하나 = 화면 사각형(삼각형 2개)
    //       VS 가 조명 구(위치, 반경)를 화면에 투영한 사각형을 만들고, PS 는 그 안의 픽셀만 계산해 HDR RT 에 더한다(가산 블렌딩)
    //       RS 는 그대로라 바인딩도 그대로. PSO 만 바꾼다
    if (RenderPath == RP_DEFERRED_VOLUME && PointLightCount > 0 && DebugMode == 0)
    {
        CScopedGpuEvent gpuEvent(m_CommandList, L"Deferred Point Lights (screen rect)");
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("DeferredPointLightPSO"));
        m_CommandList->DrawInstanced(6, PointLightCount, 0, 0);
    }
    End_GpuTimer(GT_LIGHTING);

    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        depthReadState, D3D12_RESOURCE_STATE_DEPTH_WRITE));

    // (3) Forward: 스카이 + 반투명 ----------------------------------------------
    CScopedGpuEvent gpuEvent(m_CommandList, L"Sky + Transparent (forward)");
    Begin_GpuTimer(GT_TRANSPARENT);         // Deferred: 스카이 + 연기 + 반투명
    // 기하 패스가 남긴 깊이를 그대로 쓴다 → 스카이(LESS_EQUAL, 깊이 1)는 아무것도 안 그려진 픽셀에만, 반투명은 불투명 물체 뒤에서 가려진다
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, &dsv);
    Bind_DefaultRS_for_MainPass();          // 라이팅 RS 로 바꿨으니 DefaultRS 바인딩을 다시

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SkyPSO"));
    Render_Priority();

    if (DebugMode == 0)     // G-Buffer 시각화 중에는 반투명을 빼서 G-Buffer 만 보이게
    {
        Render_Smoke(PointLightCount);      // 7주차: 스카이 다음 (연기 뒤 하늘이 비친다), 반투명 전
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("EffectPSO"));
        Render_Blend();

        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BulletPathPSO"));
        Render_BulletPath();

        Render_Particles();                 // 9주차 전투 이펙트 (반투명 다음, 뒤→앞)
    }
    else
    {
        // 그리지 않아도 목록은 비워야 한다 (참조 해제)
        for (auto& pGameObject : m_vRenderObjects[RG_BLEND])
            Safe_Release(pGameObject);
        m_vRenderObjects[RG_BLEND].clear();
        for (auto& pGameObject : m_vRenderObjects[RG_BULLETPATH])
            Safe_Release(pGameObject);
        m_vRenderObjects[RG_BULLETPATH].clear();
    }
    End_GpuTimer(GT_TRANSPARENT);
}
