// CRenderer — 후처리: Bloom Compute 다운샘플·업샘플 체인
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 8주차 Compute Bloom 체인 텍스처. 단계 0 = 절반 해상도, 단계마다 반씩 (1920x1080 → 960x540 ... 30x17)
// 단계 i 의 엔진 SRV 칸 4개: SRV_SLOT_BLOOM_CHAIN + i*4 + (0 Down SRV, 1 Down UAV, 2 Temp SRV, 3 Temp UAV)
bool CRenderer::Create_BloomChain(UINT fullW, UINT fullH)
{
    if (m_BloomDown[0].Res != nullptr)
        m_GameInstance->Flush_CommandQueue();   // 해상도가 바뀐 경우: 앞 프레임들이 아직 옛 텍스처를 읽고 있을 수 있다
    Release_BloomChain();

    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    // 쉬는 상태 = PIXEL + NON_PIXEL 읽기. Compute 가 읽고 합성 PS 도 읽는다. 쓸 때만 UNORDERED_ACCESS 로
    const D3D12_RESOURCE_STATES readState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    UINT w = max(1u, (fullW + 1) / 2), h = max(1u, (fullH + 1) / 2);
    for (int i = 0; i < BLOOM_CHAIN_LEVELS; ++i)
    {
        BLOOM_TEX* pair[2] = { &m_BloomDown[i], &m_BloomTemp[i] };
        for (int k = 0; k < 2; ++k)
        {
            const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(HDR_FORMAT, w, h, 1, 1, 1, 0,
                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, readState,
                nullptr, IID_PPV_ARGS(&pair[k]->Res))))
            {
                MSG_BOX("Failed to Create : Bloom chain texture");
                Release_BloomChain();
                return false;
            }
            pair[k]->State = readState;
            pair[k]->Width = w;
            pair[k]->Height = h;

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = HDR_FORMAT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            m_Device->CreateShaderResourceView(pair[k]->Res, &srv,
                m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_BLOOM_CHAIN + i * 4 + k * 2));

            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = HDR_FORMAT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            m_Device->CreateUnorderedAccessView(pair[k]->Res, nullptr, &uav,
                m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_BLOOM_CHAIN + i * 4 + k * 2 + 1));
        }
        w = max(1u, (w + 1) / 2);
        h = max(1u, (h + 1) / 2);
    }
    m_BloomChainW = fullW;
    m_BloomChainH = fullH;
    return true;
}

void CRenderer::Release_BloomChain()
{
    for (int i = 0; i < BLOOM_CHAIN_LEVELS; ++i)
    {
        Safe_Release(m_BloomDown[i].Res);
        Safe_Release(m_BloomTemp[i].Res);
        m_BloomDown[i] = BLOOM_TEX{};
        m_BloomTemp[i] = BLOOM_TEX{};
    }
    m_BloomChainW = m_BloomChainH = 0;
}

// Compute Bloom: prefilter → 다운샘플 5번 → 단계마다 가로/세로 블러 → 작은 단계부터 업샘플하며 섞기.
// 배리어는 모아 두었다가 Dispatch 직전에 한 번에 (앞 패스 출력 UAV→읽기 + 이번 출력 읽기→UAV 가 한 호출로)
D3D12_GPU_DESCRIPTOR_HANDLE CRenderer::Render_BloomCS(CRenderTarget* pHDR, bool prefilterOnly)
{
    if (m_BloomChainW != pHDR->Get_Width() || m_BloomChainH != pHDR->Get_Height())
    {
        if (!Create_BloomChain(pHDR->Get_Width(), pHDR->Get_Height()))
            return m_GameInstance->Get_TextureGpuHandle(0);
    }

    CScopedGpuEvent gpuEvent(m_CommandList, L"Bloom (Compute chain)");
    const D3D12_RESOURCE_STATES readState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    auto srvOf = [&](int level, bool temp) { return m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_BLOOM_CHAIN + level * 4 + (temp ? 2 : 0)); };
    auto uavOf = [&](int level, bool temp) { return m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_BLOOM_CHAIN + level * 4 + (temp ? 3 : 1)); };

    D3D12_RESOURCE_BARRIER barriers[4];
    UINT barrierCount = 0;
    auto toState = [&](BLOOM_TEX& t, D3D12_RESOURCE_STATES s)
    {
        if (t.State == s)
            return;
        barriers[barrierCount++] = CD3DX12_RESOURCE_BARRIER::Transition(t.Res, t.State, s);
        t.State = s;
    };
    BLOOM_TEX* pLastOut = nullptr;
    // 패스 하나: 앞 패스 출력은 읽기로, 이번 출력은 UAV 로 바꾸고(배리어 한 번) 상수·테이블을 건 뒤 Dispatch
    auto run = [&](const char* pso, D3D12_GPU_DESCRIPTOR_HANDLE in0, D3D12_GPU_DESCRIPTOR_HANDLE in1, BLOOM_TEX& out,
        D3D12_GPU_DESCRIPTOR_HANDLE outUav, float inW, float inH, UINT groupsX, UINT groupsY)
    {
        if (pLastOut != nullptr)
            toState(*pLastOut, readState);
        toState(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (barrierCount > 0)
            m_CommandList->ResourceBarrier(barrierCount, barriers);
        barrierCount = 0;

        const float consts[8] = { 1.f / inW, 1.f / inH, static_cast<float>(out.Width), static_cast<float>(out.Height),
            BloomThreshold, max(BloomThreshold * BLOOM_KNEE_RATIO, 1e-3f), BLOOM_SCATTER, 0.f };
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO(pso));
        m_CommandList->SetComputeRoot32BitConstants(0, 8, consts, 0);
        m_CommandList->SetComputeRootDescriptorTable(1, in0);
        m_CommandList->SetComputeRootDescriptorTable(2, in1);   // 안 쓰는 패스도 비워 두지 않는다 (디버그 레이어: 루트 인자 전부 설정)
        m_CommandList->SetComputeRootDescriptorTable(3, outUav);
        m_CommandList->Dispatch(groupsX, groupsY, 1);
        pLastOut = &out;
    };
    auto groups8 = [](UINT n) { return (n + 7) / 8; };

    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("BloomCSRS"));

    // 1) prefilter: HDR(전체) → Down[0](절반). 13탭 + Karis 평균 + 부드러운 임계값
    run("BloomPrefilterPSO", pHDR->Get_SRV(), pHDR->Get_SRV(), m_BloomDown[0], uavOf(0, false),
        static_cast<float>(pHDR->Get_Width()), static_cast<float>(pHDR->Get_Height()),
        groups8(m_BloomDown[0].Width), groups8(m_BloomDown[0].Height));

    D3D12_GPU_DESCRIPTOR_HANDLE result = srvOf(0, false);
    if (!prefilterOnly)
    {
        // 2) 다운샘플 체인: Down[i] → Down[i+1]
        for (int i = 0; i + 1 < BLOOM_CHAIN_LEVELS; ++i)
            run("BloomDownPSO", srvOf(i, false), srvOf(i, false), m_BloomDown[i + 1], uavOf(i + 1, false),
                static_cast<float>(m_BloomDown[i].Width), static_cast<float>(m_BloomDown[i].Height),
                groups8(m_BloomDown[i + 1].Width), groups8(m_BloomDown[i + 1].Height));

        // 3) 단계마다 가로(Down → Temp) / 세로(Temp → Down). 그룹 = 한 줄(열) 256 픽셀
        for (int i = 0; i < BLOOM_CHAIN_LEVELS; ++i)
        {
            BLOOM_TEX& d = m_BloomDown[i];
            run("BloomBlurHPSO", srvOf(i, false), srvOf(i, false), m_BloomTemp[i], uavOf(i, true),
                static_cast<float>(d.Width), static_cast<float>(d.Height), (d.Width + 255) / 256, d.Height);
            run("BloomBlurVPSO", srvOf(i, true), srvOf(i, true), d, uavOf(i, false),
                static_cast<float>(d.Width), static_cast<float>(d.Height), d.Width, (d.Height + 255) / 256);
        }

        // 4) 업샘플: 가장 작은 단계부터 위로. Temp[i] = lerp(Down[i], 텐트(작은 단계), scatter)
        for (int i = BLOOM_CHAIN_LEVELS - 2; i >= 0; --i)
        {
            const bool smallestBelow = (i == BLOOM_CHAIN_LEVELS - 2);
            const BLOOM_TEX& lower = smallestBelow ? m_BloomDown[i + 1] : m_BloomTemp[i + 1];
            run("BloomUpPSO", srvOf(i, false), srvOf(i + 1, !smallestBelow), m_BloomTemp[i], uavOf(i, true),
                static_cast<float>(lower.Width), static_cast<float>(lower.Height),
                groups8(m_BloomTemp[i].Width), groups8(m_BloomTemp[i].Height));
        }
        result = srvOf(0, true);
    }

    // 마지막 출력도 읽기 상태로 (합성 PS 가 읽는다)
    if (pLastOut != nullptr)
        toState(*pLastOut, readState);
    if (barrierCount > 0)
        m_CommandList->ResourceBarrier(barrierCount, barriers);
    return result;
}
