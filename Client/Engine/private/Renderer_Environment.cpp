// CRenderer — 환경: 풀숲(파라미터·눌림 맵)과 바퀴 자국 맵
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 6주차 풀숲 ---------------------------------------------------------------
void CRenderer::Set_GrassField(const GRASS_FIELD_DESC& desc)
{
    m_GrassField = desc;
    const _vector vWind = XMVector2Normalize(XMVectorSet(desc.WindDirection.x, desc.WindDirection.y, 0.f, 0.f));
    m_GrassField.WindDirection = _float2(XMVectorGetX(vWind), XMVectorGetY(vWind));
    if (m_GrassField.TrampleTexel <= 0.f)
        m_GrassField.TrampleTexel = 0.5f;
    if (m_GrassField.FadeRange <= 0.f)
        m_GrassField.FadeRange = 1.f;

    const _uint width = static_cast<_uint>(ceilf(m_GrassField.TrampleSize / m_GrassField.TrampleTexel));
    if (m_TrampleBuffer != nullptr && width == m_TrampleWidth)
        return;
    if (m_TrampleBuffer != nullptr)
    {
        m_GameInstance->Flush_CommandQueue();   // 지난 프레임들이 아직 읽고 있을 수 있다
        Safe_Release(m_TrampleBuffer);
    }

    // 눌림 맵: float4 (xy 눕는 방향, z 눌린 정도, w 안 씀) x 폭 x 폭. Compute 가 매 프레임 읽고 고쳐 쓰는 버퍼 하나 (프레임마다 따로 둘 필요 없다:
    // 한 큐에서 프레임 순서대로 실행되고, 지난 프레임 결과를 이어받아야 하니까)
    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC desc4 = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(width) * width * sizeof(_float4), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc4, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_TrampleBuffer))))
    {
        MSG_BOX("Failed to Create : Grass trample buffer");
        m_TrampleWidth = 0;
        return;
    }
    m_TrampleWidth = width;
    m_TrampleReset = true;      // 첫 디스패치에서 0 으로 채운다

    if (m_TrackMarkTex == nullptr)
        Create_TrackMarkMap();
}

// 바퀴 자국 맵: 풀 눌림 맵과 같은 600m 정사각형을 TRACK_MAP_SIZE² (약 0.2m) 로 덮는 Texture2D.
// 눌림 맵(0.5m, 버퍼)과 따로 둔 이유: 궤도 폭이 0.75m 라 0.5m 텍셀이면 자국이 한두 칸 → 계단이 보인다.
// 텍스처라서 지형 PS 가 선형 필터로 읽을 수 있고(가장자리가 부드럽다), 텍셀이 촘촘해도 탱크 주변만 Dispatch 하면 싸다
void CRenderer::Create_TrackMarkMap()
{
    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC texDesc = CD3DX12_RESOURCE_DESC::Tex2D(TRACK_MAP_FORMAT, TRACK_MAP_SIZE, TRACK_MAP_SIZE,
        1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&m_TrackMarkTex))))
    {
        MSG_BOX("Failed to Create : Track mark map");
        m_TrackMarkTex = nullptr;
        return;
    }
    m_TrackMarkState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    m_TrackMarkReset = true;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = TRACK_MAP_FORMAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    m_Device->CreateShaderResourceView(m_TrackMarkTex, &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_TRACKMARK));

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = TRACK_MAP_FORMAT;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_Device->CreateUnorderedAccessView(m_TrackMarkTex, nullptr, &uav, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_TRACKMARK_UAV));
}

// 바퀴 자국 찍기: 탱크마다 차체를 덮는 정사각형(텍셀)만 Dispatch. 궤도 밑 텍셀에 (진하기, 진행 방향, 지금 시각)을 쓴다.
// 지우지 않고 계속 쌓는다 → 지형 PS 가 찍은 시각으로 오래된 자국을 흐리게 한다 (맵 전체를 매 프레임 돌 필요가 없다)
void CRenderer::Dispatch_TrackMarks()
{
    if (m_TrackMarkTex == nullptr || (!m_TrackMarkReset && m_GrassStamperCount == 0))
        return;

    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    CScopedGpuEvent gpuEvent(m_CommandList, L"Track Marks");
    m_GameInstance->Set_DescriptorHeap();       // UAV 를 테이블로 거니까 셰이더 보이는 힙이 필요 (그림자 패스보다 앞이라 아직 안 걸려 있다)
    if (m_TrackMarkState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_TrackMarkTex, m_TrackMarkState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));

    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("TrampleRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("TrackMarkPSO"));
    m_CommandList->SetComputeRootShaderResourceView(1, pFrame->m_GrassStamperBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetComputeRootUnorderedAccessView(2, m_TrampleBuffer->GetGPUVirtualAddress());
    m_CommandList->SetComputeRootDescriptorTable(3, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_TRACKMARK_UAV));

    struct TRACK_CONSTANTS { _float2 Origin; float Texel; UINT Size; float Now; UINT StamperIndex; UINT MinX, MinY; } tc{};
    tc.Origin = m_GrassField.TrampleOrigin;
    tc.Texel = m_GrassField.TrampleSize / static_cast<float>(TRACK_MAP_SIZE);
    tc.Size = TRACK_MAP_SIZE;
    tc.Now = m_GrassTime;

    if (m_TrackMarkReset)
    {
        // 처음 한 번 맵 전체를 0 으로 (Default 힙 텍스처 내용은 정해져 있지 않다고 보고 직접 채운다)
        tc.StamperIndex = 0xFFFFFFFFu;
        m_CommandList->SetComputeRoot32BitConstants(0, sizeof(TRACK_CONSTANTS) / 4, &tc, 0);
        m_CommandList->Dispatch((TRACK_MAP_SIZE + 7) / 8, (TRACK_MAP_SIZE + 7) / 8, 1);
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::UAV(m_TrackMarkTex));   // 지우기가 끝난 뒤에 찍기
        m_TrackMarkReset = false;
    }

    for (_uint i = 0; i < m_GrassStamperCount; ++i)
    {
        const GrassStamper& s = m_GrassStampers[i];
        const float cx = (s.Position.x - tc.Origin.x) / tc.Texel;
        const float cy = (s.Position.y - tc.Origin.y) / tc.Texel;
        const float r = sqrtf(s.HalfLength * s.HalfLength + s.HalfWidth * s.HalfWidth) / tc.Texel + 1.f;
        const int x0 = max(0, static_cast<int>(floorf(cx - r))), y0 = max(0, static_cast<int>(floorf(cy - r)));
        const int x1 = min(static_cast<int>(TRACK_MAP_SIZE) - 1, static_cast<int>(ceilf(cx + r)));
        const int y1 = min(static_cast<int>(TRACK_MAP_SIZE) - 1, static_cast<int>(ceilf(cy + r)));
        if (x1 < x0 || y1 < y0)
            continue;   // 맵 밖
        tc.StamperIndex = i;
        tc.MinX = static_cast<UINT>(x0);
        tc.MinY = static_cast<UINT>(y0);
        m_CommandList->SetComputeRoot32BitConstants(0, sizeof(TRACK_CONSTANTS) / 4, &tc, 0);
        m_CommandList->Dispatch((x1 - x0 + 8) / 8, (y1 - y0 + 8) / 8, 1);
        // 탱크끼리 겹치는 텍셀은 둘 다 비슷한 값을 쓰니 순서가 상관없다 → 탱크 사이 UAV 배리어 없음
    }

    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_TrackMarkTex,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));    // 지형 PS 가 읽는다
    m_TrackMarkState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
}

void CRenderer::Set_GrassStampers(const GrassStamper* pStampers, _uint count, float fTimeDelta)
{
    m_GrassStamperCount = min(count, static_cast<_uint>(MAX_GRASS_STAMPERS));
    if (pStampers != nullptr && m_GrassStamperCount > 0)
        memcpy(m_GrassStampers, pStampers, sizeof(GrassStamper) * m_GrassStamperCount);
    const float dt = min(max(fTimeDelta, 0.f), 0.1f);     // 로딩 같은 긴 프레임에 한 번에 다 회복하지 않게
    m_GrassDeltaTime += dt;
    m_GrassTime += dt;
}

// 눌림 맵 Compute: 텍셀마다 (1) 눌린 정도를 시간만큼 회복 (2) 탱크 차체 사각형 안이면 다시 눌러 방향을 기록.
// 맵 전체(폭 x 폭)를 매 프레임 돈다: 1200 x 1200 = 144만 스레드지만 텍셀 하나에 몇 줄이라 짧다 (PIX "Grass Trample")
void CRenderer::Dispatch_GrassTrample()
{
    if (m_TrampleBuffer == nullptr || m_TrampleWidth == 0)
        return;

    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    if (m_GrassStamperCount > 0)
        pFrame->m_GrassStamperBuffer->CopyRange(0, m_GrassStampers, m_GrassStamperCount);

    CScopedGpuEvent gpuEvent(m_CommandList, L"Grass Trample");
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_TrampleBuffer,
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));

    struct TRAMPLE_CONSTANTS { _float2 Origin; float Texel; UINT Width; float DeltaTime; float RecoverRate; UINT StamperCount; UINT Reset; } tc{};
    tc.Origin = m_GrassField.TrampleOrigin;
    tc.Texel = m_GrassField.TrampleTexel;
    tc.Width = m_TrampleWidth;
    tc.DeltaTime = m_GrassDeltaTime;
    tc.RecoverRate = (m_GrassField.RecoverSeconds > 0.f) ? 1.f / m_GrassField.RecoverSeconds : 1.f;
    tc.StamperCount = m_GrassStamperCount;
    tc.Reset = m_TrampleReset ? 1u : 0u;

    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("TrampleRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("TramplePSO"));
    m_CommandList->SetComputeRoot32BitConstants(0, sizeof(TRAMPLE_CONSTANTS) / 4, &tc, 0);
    m_CommandList->SetComputeRootShaderResourceView(1, pFrame->m_GrassStamperBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetComputeRootUnorderedAccessView(2, m_TrampleBuffer->GetGPUVirtualAddress());
    m_CommandList->Dispatch((m_TrampleWidth + 7) / 8, (m_TrampleWidth + 7) / 8, 1);     // Trample.hlsl numthreads(8, 8, 1)

    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_TrampleBuffer,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));     // 풀 VS 가 읽는다

    Dispatch_TrackMarks();      // 같은 탱크 사각형으로 바퀴 자국 (지형 PS 가 읽는다)

    m_TrampleReset = false;
    m_GrassStamperCount = 0;    // 다음 프레임에 게임이 다시 넣는다 (안 넣으면 누르는 것 없음)
    m_GrassDeltaTime = 0.f;
}

// DefaultRS slot 16 (b5) 풀 상수 12개 + slot 17 (t8 space1) 눌림 맵. Default.hlsl 의 cbGrass 와 순서가 같아야 한다
void CRenderer::Bind_GrassParams()
{
    struct GRASS_CONSTANTS {
        _float2 WindDirection; float WindStrength; float MaxDistance;
        _float2 TrampleOrigin; float TrampleTexel; UINT TrampleWidth;
        float FadeRange; float Time; float NearEnd; float LodBand;
    } gc{};
    gc.WindDirection = m_GrassField.WindDirection;
    gc.WindStrength = m_GrassField.WindStrength;
    gc.MaxDistance = m_GrassField.MaxDistance;
    gc.TrampleOrigin = m_GrassField.TrampleOrigin;
    gc.TrampleTexel = m_GrassField.TrampleTexel;
    gc.TrampleWidth = (m_TrampleBuffer != nullptr) ? m_TrampleWidth : 0u;     // 0 이면 셰이더가 눌림 맵을 안 읽는다
    gc.FadeRange = m_GrassField.FadeRange;
    gc.NearEnd = m_GrassField.NearEnd;
    gc.LodBand = max(m_GrassField.LodBand, 1.f);
    gc.Time = m_GrassTime;
    static_assert(sizeof(GRASS_CONSTANTS) == 12 * 4, "DefaultRS slot 16 = 루트 상수 12개");
    m_CommandList->SetGraphicsRoot32BitConstants(16, 12, &gc, 0);
    // 눌림 맵이 없어도 루트 SRV 를 빈 주소로 두지 않는다 (셰이더는 폭 0 이면 안 읽는다)
    const D3D12_GPU_VIRTUAL_ADDRESS trample = (m_TrampleBuffer != nullptr) ? m_TrampleBuffer->GetGPUVirtualAddress()
        : m_GameInstance->Get_Current_FrameResource()->Get_ObjectBufferAddress();
    m_CommandList->SetGraphicsRootShaderResourceView(17, trample);
    // slot 18 바퀴 자국 맵 (지형 PS). 없으면 아무 Texture2D 칸을 걸어 둔다: 셰이더는 폭 0 이면 안 읽는다
    // (8주차: 그림자맵이 Texture2DArray 가 돼서 대신 0번 분홍 기본 텍스처)
    m_CommandList->SetGraphicsRootDescriptorTable(18, (m_TrackMarkTex != nullptr)
        ? m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_TRACKMARK) : m_GameInstance->Get_TextureGpuHandle(0));
}
