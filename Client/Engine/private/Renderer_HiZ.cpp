// CRenderer — Hi-Z 가림 컬링: 깊이 최댓값 피라미드(다음 프레임 컬링용)와 컬링 통계
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 8주차 Hi-Z 피라미드 (R32_FLOAT, 단계 0 = 화면 절반, 1x1 까지). 단계마다 SRV·UAV 하나씩 + 전체 SRV 하나
bool CRenderer::Create_HiZ(UINT screenW, UINT screenH)
{
    if (m_HiZ != nullptr)
        m_GameInstance->Flush_CommandQueue();
    Safe_Release(m_HiZ);
    m_HiZValid = false;

    // 논리 크기는 올림 체인(960x540 → 480x270 → … → 1x1, 11단계): 픽셀 x 를 덮는 단계 l 텍셀 = x >> (l + 1) 이 정확히 맞는다
    // 그런데 D3D12 밉은 내림 체인이라 960 너비면 10단계까지만 된다 (첫 실행 때 #722 CREATERESOURCE_INVALIDMIPLEVELS)
    // → 실제 텍스처는 2의 거듭제곱(1024x1024)으로 잡는다. 2의 거듭제곱은 올림과 내림이 같아서 단계마다 논리 크기를 항상 담는다
    //   남는 부분은 쓰지도 읽지도 않는다 (Build 는 논리 크기만 디스패치, Cull 은 화면 안 픽셀만 본다)
    const UINT w0 = max(1u, (screenW + 1) / 2), h0 = max(1u, (screenH + 1) / 2);
    UINT pw = 1, ph = 1;
    while (pw < w0) pw <<= 1;
    while (ph < h0) ph <<= 1;
    UINT mips = 1;
    for (UINT m = max(pw, ph); m > 1 && mips < HIZ_MAX_MIPS; m >>= 1)
        ++mips;

    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_FLOAT, pw, ph, 1, static_cast<UINT16>(mips), 1, 0,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&m_HiZ))))
    {
        MSG_BOX("Failed to Create : Hi-Z");
        return false;
    }

    for (UINT i = 0; i < mips; ++i)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MostDetailedMip = i;
        srv.Texture2D.MipLevels = 1;
        m_Device->CreateShaderResourceView(m_HiZ, &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_HIZ + i * 2));

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_R32_FLOAT;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = i;
        m_Device->CreateUnorderedAccessView(m_HiZ, nullptr, &uav, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_HIZ + i * 2 + 1));
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC all{};
    all.Format = DXGI_FORMAT_R32_FLOAT;
    all.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    all.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    all.Texture2D.MipLevels = mips;
    m_Device->CreateShaderResourceView(m_HiZ, &all, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_HIZ_ALL));

    m_HiZScreenW = screenW;
    m_HiZScreenH = screenH;
    m_HiZMips = mips;
    return true;
}

// 씬을 다 그린 뒤: 메인 깊이 → 단계 0 → … → 1x1. 다음 프레임 Dispatch_Culling 이 메인 패스 가림 검사에 쓴다
// 쉬는 상태는 전체 NON_PIXEL_SHADER_RESOURCE. 쓰는 단계만 잠깐 UAV 로 (단계마다 다음 디스패치가 읽으니 그 사이 전환이 동기화 역할)
void CRenderer::Build_HiZ()
{
    if (!HiZEnabled || !GpuCulling)
    {
        m_HiZValid = false;
        return;
    }
    // Q 로 컬링 카메라를 고정하면 피라미드도 그 순간 것을 그대로 둔다 → 카메라를 옮겨 '언덕 뒤 파란 구'를 밖에서 볼 수 있다
    if (FreezeCulling && m_HiZValid)
        return;
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    const UINT W = pHDR->Get_Width(), H = pHDR->Get_Height();
    if ((m_HiZScreenW != W || m_HiZScreenH != H || m_HiZ == nullptr) && !Create_HiZ(W, H))
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"Hi-Z build");
    Begin_GpuTimer(GT_HIZ);

    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    const D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth, D3D12_RESOURCE_STATE_DEPTH_WRITE, read));

    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("BloomCSRS"));    // b0 상수, t0 입력, (t1 안 씀), u0 출력
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("HiZPSO"));

    UINT srcW = W, srcH = H;
    D3D12_GPU_DESCRIPTOR_HANDLE src = m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_DEPTH);
    for (UINT i = 0; i < m_HiZMips; ++i)
    {
        const UINT dstW = (srcW + 1) / 2, dstH = (srcH + 1) / 2;
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_HiZ, read, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, i));
        const UINT c[4] = { srcW, srcH, dstW, dstH };
        m_CommandList->SetComputeRoot32BitConstants(0, 4, c, 0);
        m_CommandList->SetComputeRootDescriptorTable(1, src);
        m_CommandList->SetComputeRootDescriptorTable(2, src);
        m_CommandList->SetComputeRootDescriptorTable(3, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_HIZ + i * 2 + 1));
        m_CommandList->Dispatch((dstW + 7) / 8, (dstH + 7) / 8, 1);
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_HiZ, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, read, i));
        src = m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_HIZ + i * 2);
        srcW = dstW;
        srcH = dstH;
    }

    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth, read, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    End_GpuTimer(GT_HIZ);

    // 이 깊이를 그린 카메라. 다음 프레임 컬링이 이걸로 다시 투영한다 (Q 키로 고정하면 가림 검사는 쉰다)
    XMStoreFloat4x4(&m_HiZViewProj, m_GameInstance->Get_CameraViewProj());
    m_HiZValid = m_GameInstance->Is_CameraValid();
}

// 3프레임 전 메인 패스 컬링 개수 (GPU 타이머와 같은 칸: 펜스 대기가 끝난 프레임이라 GPU 가 다 썼다)
void CRenderer::Read_CullStats()
{
    const _uint slot = m_GpuTimerSlot;
    if (m_CullStatsReadback == nullptr || !m_CullStatsPending[slot])
        return;
    m_CullStatsPending[slot] = false;
    const D3D12_RANGE readRange = { slot * 16u, slot * 16u + 16u };
    void* p = nullptr;
    if (SUCCEEDED(m_CullStatsReadback->Map(0, &readRange, &p)))
    {
        memcpy(m_CullStats, static_cast<const BYTE*>(p) + slot * 16u, 16);
        const D3D12_RANGE nothing = { 0, 0 };
        m_CullStatsReadback->Unmap(0, &nothing);
    }
}

bool CRenderer::Create_CullStats()
{
    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT), uploadHeap(D3D12_HEAP_TYPE_UPLOAD), readbackHeap(D3D12_HEAP_TYPE_READBACK);
    const CD3DX12_RESOURCE_DESC uavDesc = CD3DX12_RESOURCE_DESC::Buffer(16, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const CD3DX12_RESOURCE_DESC zeroDesc = CD3DX12_RESOURCE_DESC::Buffer(16);
    const CD3DX12_RESOURCE_DESC readDesc = CD3DX12_RESOURCE_DESC::Buffer(16 * g_NumFrameResources);
    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &uavDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_CullStatsBuffer)))
        || FAILED(m_Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &zeroDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_CullStatsZero)))
        || FAILED(m_Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_CullStatsReadback))))
    {
        Safe_Release(m_CullStatsBuffer);
        Safe_Release(m_CullStatsZero);
        Safe_Release(m_CullStatsReadback);
        return false;
    }
    void* p = nullptr;
    const D3D12_RANGE nothing = { 0, 0 };
    if (SUCCEEDED(m_CullStatsZero->Map(0, &nothing, &p)))
    {
        memset(p, 0, 16);
        m_CullStatsZero->Unmap(0, nullptr);
    }
    return true;
}
