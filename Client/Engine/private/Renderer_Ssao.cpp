// CRenderer — SSAO: 절반 해상도 Compute AO + 깊이를 보는 블러
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 8주차 SSAO 텍스처 2장 (절반 해상도 R8_UNORM): 0 = 결과 (계산 → 세로 블러가 다시 씀), 1 = 가로 블러 임시
bool CRenderer::Create_SsaoTextures(UINT w, UINT h)
{
    if (m_SsaoTex[0] != nullptr)
        m_GameInstance->Flush_CommandQueue();
    Release_Ssao();

    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_STATES readState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8_UNORM, w, h, 1, 1, 1, 0,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    for (int i = 0; i < 2; ++i)
    {
        if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, readState,
            nullptr, IID_PPV_ARGS(&m_SsaoTex[i]))))
        {
            MSG_BOX("Failed to Create : SSAO texture");
            Release_Ssao();
            return false;
        }
        m_SsaoState[i] = readState;

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R8_UNORM;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        m_Device->CreateShaderResourceView(m_SsaoTex[i], &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SSAO + i * 2));

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_R8_UNORM;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        m_Device->CreateUnorderedAccessView(m_SsaoTex[i], nullptr, &uav, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SSAO + i * 2 + 1));
    }
    m_SsaoW = w;
    m_SsaoH = h;
    return true;
}

void CRenderer::Release_Ssao()
{
    for (int i = 0; i < 2; ++i)
        Safe_Release(m_SsaoTex[i]);
    m_SsaoW = m_SsaoH = 0;
}

// G-Buffer 패스 직후 (깊이·노멀이 NON_PIXEL 읽기 상태). 계산 → 가로 블러 → 세로 블러. 결과는 m_SsaoTex[0]
void CRenderer::Dispatch_Ssao()
{
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    const UINT w = max(1u, (pHDR->Get_Width() + 1) / 2), h = max(1u, (pHDR->Get_Height() + 1) / 2);
    if ((m_SsaoW != w || m_SsaoH != h) && !Create_SsaoTextures(w, h))
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"SSAO (compute)");
    const D3D12_RESOURCE_STATES readState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_BARRIER barriers[2];
    UINT n = 0;
    auto toState = [&](int i, D3D12_RESOURCE_STATES s)
    {
        if (m_SsaoState[i] != s)
            barriers[n++] = CD3DX12_RESOURCE_BARRIER::Transition(m_SsaoTex[i], m_SsaoState[i], s);
        m_SsaoState[i] = s;
    };
    auto flush = [&]() { if (n > 0) m_CommandList->ResourceBarrier(n, barriers); n = 0; };
    auto srv = [&](int i) { return m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SSAO + i * 2); };
    auto uav = [&](int i) { return m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SSAO + i * 2 + 1); };

    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("SSAORS"));
    m_CommandList->SetComputeRootConstantBufferView(0, pFrame->m_PassCB->Resource()->GetGPUVirtualAddress());   // PassCB 0 칸 = 메인 카메라
    m_CommandList->SetComputeRootDescriptorTable(1, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_DEPTH));
    m_CommandList->SetComputeRootDescriptorTable(2, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_GBUFFER0 + 1));    // 노멀
    const float consts[8] = { static_cast<float>(w), static_cast<float>(h), SSAO_RADIUS, SSAO_BIAS, SSAO_POWER, SSAO_MAX_DISTANCE, 0.f, 0.f };
    m_CommandList->SetComputeRoot32BitConstants(5, 8, consts, 0);
    const UINT gx = (w + 7) / 8, gy = (h + 7) / 8;

    // 1) AO 계산 → 0
    toState(0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    flush();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SsaoPSO"));
    m_CommandList->SetComputeRootDescriptorTable(3, srv(1));    // 안 쓰지만 비워 두지 않는다
    m_CommandList->SetComputeRootDescriptorTable(4, uav(0));
    m_CommandList->Dispatch(gx, gy, 1);

    // 2) 가로 블러 0 → 1
    toState(0, readState);
    toState(1, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    flush();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SsaoBlurHPSO"));
    m_CommandList->SetComputeRootDescriptorTable(3, srv(0));
    m_CommandList->SetComputeRootDescriptorTable(4, uav(1));
    m_CommandList->Dispatch(gx, gy, 1);

    // 3) 세로 블러 1 → 0
    toState(1, readState);
    toState(0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    flush();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SsaoBlurVPSO"));
    m_CommandList->SetComputeRootDescriptorTable(3, srv(1));
    m_CommandList->SetComputeRootDescriptorTable(4, uav(0));
    m_CommandList->Dispatch(gx, gy, 1);

    toState(0, readState);      // 라이팅 PS 가 읽는다
    flush();
}
