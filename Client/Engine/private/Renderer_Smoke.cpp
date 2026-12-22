// CRenderer — 볼류메트릭 연막: 플러드 필 결과 업로드, 탱크가 헤치기, 절반 해상도 레이마칭과 합성
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

/*----------------------------------------------------------------------------
	7주차 볼류메트릭 연막 (CS2 연막탄 방식)
	(1) 터질 때 CPU: 연막 둘레 80 x 40 x 80 복셀(0.5m)에서 다익스트라 플러드 필. 땅 밑·연막 자리의 탱크는 막힘.
	    꺼낸 순서 = 순위. 예산(SMOKE_VOXEL_BUDGET 칸)까지만 채운다 → 언덕에 막히면 열린 쪽으로 더 퍼진다 (부피가 그대로)
	    비용에 "땅에서 뜬 높이"와 "내리막"을 넣어 지형을 따라 깔리고 골짜기로 흘러내린다. 던질 때마다 씨앗이 달라 모양도 조금씩 다르다
	    순위 / 예산 을 Texture3D(R16F)의 그 연막 칸에 올린다 (업로드 힙 → 다음 Render() 에서 복사 한 번)
	(2) 매 프레임 GPU: 절반 해상도 풀스크린 레이마칭 (Smoke.hlsl). 레이는 연막 상자 안에서만 걷는다.
	    밀도 = (Growth - 순위) 로 퍼지는 모양 + 3D 노이즈로 휘고 깎기 + 포탄 구멍(캡슐)
	    빛 = 해 쪽으로 더 걸어서 투과율(Beer-Lambert) x 위상 함수(HG) + 앰비언트 + 점광원 + 그림자맵
	(3) 깊이를 보며 전체 해상도로 올려 HDR RT 에 합성: 씬 x 투과율 + 산란광
----------------------------------------------------------------------------*/
namespace
{
    const UINT  SMOKE_ROW_PITCH    = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;     // 한 행 80 x 2B = 160B → 복사 규칙상 256B 로 띄운다
    const UINT  SMOKE_SLICE_PITCH  = SMOKE_ROW_PITCH * SMOKE_GRID_Y;
    const UINT  SMOKE_SLOT_BYTES   = SMOKE_SLICE_PITCH * SMOKE_GRID_Z;      // 819,200B (512B 정렬)
    static_assert((SMOKE_ROW_PITCH * SMOKE_GRID_Y * SMOKE_GRID_Z) % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT == 0, "연막 슬롯 오프셋이 512B 정렬이 아님");
    const float SMOKE_GROW_SECONDS = 2.5f;      // 다 퍼지는 데 걸리는 시간
    const float SMOKE_FADE_START   = 17.f;      // 이때부터 옅어져서
    const float SMOKE_LIFETIME     = 22.f;      // 이때 사라진다
    const float SMOKE_HOLE_SECONDS = 3.2f;      // 구멍이 다시 메워지는 시간
    float SmokeSmoothstep(float a, float b, float x)
    {
        const float t = min(max((x - a) / (b - a), 0.f), 1.f);
        return t * t * (3.f - 2.f * t);
    }
    // 선분 a-b 가 상자와 겹치나 (슬랩 검사)
    bool SmokeSegmentHitsBox(const _float3& a, const _float3& b, const _float3& bmin, const _float3& bmax)
    {
        const float A[3] = { a.x, a.y, a.z }, D[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
        const float mn[3] = { bmin.x, bmin.y, bmin.z }, mx[3] = { bmax.x, bmax.y, bmax.z };
        float t0 = 0.f, t1 = 1.f;
        for (int i = 0; i < 3; ++i)
        {
            if (fabsf(D[i]) < 1e-6f)
            {
                if (A[i] < mn[i] || A[i] > mx[i])
                    return false;
                continue;
            }
            float ta = (mn[i] - A[i]) / D[i], tb = (mx[i] - A[i]) / D[i];
            if (ta > tb) std::swap(ta, tb);
            t0 = max(t0, ta);
            t1 = min(t1, tb);
            if (t0 > t1)
                return false;
        }
        return true;
    }
}

bool CRenderer::Create_SmokeResources()
{
    if (m_SmokeVoxelTex != nullptr)
        return true;

    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_HEAP_PROPERTIES uploadHeap(D3D12_HEAP_TYPE_UPLOAD);

    // 복셀: 연막 슬롯 4개를 z 방향으로 쌓은 Texture3D 하나. 칸 경계 복셀은 늘 빈 칸(2)이라 선형 필터가 옆 슬롯을 섞지 않는다
    const CD3DX12_RESOURCE_DESC voxelDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16_FLOAT,
        SMOKE_GRID_X, SMOKE_GRID_Y, SMOKE_GRID_Z * MAX_SMOKES, 1);
    const CD3DX12_RESOURCE_DESC uploadDesc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(SMOKE_SLOT_BYTES) * MAX_SMOKES);
    const CD3DX12_RESOURCE_DESC noiseDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R8G8B8A8_UNORM,
        SMOKE_NOISE_SIZE, SMOKE_NOISE_SIZE, SMOKE_NOISE_SIZE, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    // 파임/밀림: 복셀 격자의 절반 해상도(1m 칸). 같은 0~1 좌표로 읽으니 셰이더는 복셀과 같은 uvw 를 쓴다
    const CD3DX12_RESOURCE_DESC carveDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16G16B16A16_FLOAT,
        SMOKE_GRID_X / SMOKE_CARVE_DIV, SMOKE_GRID_Y / SMOKE_CARVE_DIV, (SMOKE_GRID_Z / SMOKE_CARVE_DIV) * MAX_SMOKES, 1,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &voxelDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_SmokeVoxelTex)))
        || FAILED(m_Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_SmokeVoxelUpload)))
        || FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &noiseDesc,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_SmokeNoiseTex)))
        || FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &carveDesc,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_SmokeCarveTex))))
    {
        MSG_BOX("Failed to Create : Smoke resources");
        Release_Smoke();
        return false;
    }
    const CD3DX12_RANGE noRead(0, 0);
    m_SmokeVoxelUpload->Map(0, &noRead, reinterpret_cast<void**>(&m_SmokeUploadMapped));    // 끝날 때까지 열어 둔다
    m_SmokeVoxelState = D3D12_RESOURCE_STATE_COPY_DEST;
    m_SmokeNoiseReady = false;
    m_SmokeCarveState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    m_SmokeCarveResetMask = (1u << MAX_SMOKES) - 1;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
    srv.Texture3D.MipLevels = 1;
    srv.Format = DXGI_FORMAT_R16_FLOAT;
    m_Device->CreateShaderResourceView(m_SmokeVoxelTex, &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_VOXEL));
    srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    m_Device->CreateShaderResourceView(m_SmokeNoiseTex, &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_NOISE));

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
    uav.Texture3D.WSize = SMOKE_NOISE_SIZE;
    m_Device->CreateUnorderedAccessView(m_SmokeNoiseTex, nullptr, &uav, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_NOISE_UAV));
    // (SRV_SLOT_SMOKE_VOXEL_UAV 칸은 비워 둔다: 나중에 플러드 필을 GPU 로 옮기면 쓴다)
    srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    m_Device->CreateShaderResourceView(m_SmokeCarveTex, &srv, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_CARVE));
    uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uav.Texture3D.WSize = (SMOKE_GRID_Z / SMOKE_CARVE_DIV) * MAX_SMOKES;
    m_Device->CreateUnorderedAccessView(m_SmokeCarveTex, nullptr, &uav, m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_CARVE_UAV));

    const FLOAT clear[4] = { 0.f, 0.f, 0.f, 1.f };
    m_SmokeTarget = CRenderTarget::Create((m_GameInstance->Get_ClientWidth() + 1) / 2, (m_GameInstance->Get_ClientHeight() + 1) / 2,
        HDR_FORMAT, clear, m_GameInstance->Get_EngineRtv(RTV_SLOT_SMOKE),
        m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_RT), m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_RT));
    // 9주차: 레이마칭 두 번째 출력 = 연막이 시작·끝나는 거리 (전투 이펙트 파티클이 연막 뒤에 있으면 그만큼 가린다)
    const FLOAT clearRange[4] = { 0.f, 0.f, 0.f, 0.f };
    m_SmokeDepthTarget = CRenderTarget::Create((m_GameInstance->Get_ClientWidth() + 1) / 2, (m_GameInstance->Get_ClientHeight() + 1) / 2,
        DXGI_FORMAT_R16G16_FLOAT, clearRange, m_GameInstance->Get_EngineRtv(RTV_SLOT_SMOKE_DEPTH),
        m_GameInstance->Get_EngineSrvCpuHandle(SRV_SLOT_SMOKE_DEPTH), m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_DEPTH));
    return m_SmokeTarget != nullptr && m_SmokeDepthTarget != nullptr;
}

void CRenderer::Release_Smoke()
{
    if (m_SmokeVoxelUpload != nullptr && m_SmokeUploadMapped != nullptr)
        m_SmokeVoxelUpload->Unmap(0, nullptr);
    m_SmokeUploadMapped = nullptr;
    Safe_Release(m_SmokeVoxelUpload);
    Safe_Release(m_SmokeVoxelTex);
    Safe_Release(m_SmokeNoiseTex);
    Safe_Release(m_SmokeCarveTex);
    Safe_Release(m_SmokeTarget);
    Safe_Release(m_SmokeDepthTarget);
}

_int CRenderer::Spawn_Smoke(const _float3& center, const std::function<float(float, float)>& groundHeight)
{
    if (!Create_SmokeResources() || !groundHeight)
        return -1;

    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceCounter(&t0);

    // 슬롯: 빈 것 먼저, 없으면 가장 오래된 것
    _int slot = 0;
    for (_int i = 0; i < MAX_SMOKES; ++i)
    {
        if (!m_Smokes[i].Active) { slot = i; break; }
        if (m_Smokes[i].SpawnTime < m_Smokes[slot].SpawnTime)
            slot = i;
    }
    SMOKE& smoke = m_Smokes[slot];

    const int GX = SMOKE_GRID_X, GY = SMOKE_GRID_Y, GZ = SMOKE_GRID_Z;
    const float vs = SMOKE_VOXEL_SIZE;

    // (1) 플러드 필 (SmokeFloodFill.cpp: 확인 도구 Tools/SmokeFillViewer 와 같은 코드).
    //     그 순간 서 있는 탱크(풀 눌림 도장과 같은 목록)는 막는 것으로 → 연기가 탱크를 돌아서 퍼진다
    SmokeFillBlocker blockers[MAX_GRASS_STAMPERS];
    for (_uint i = 0; i < m_GrassStamperCount; ++i)
    {
        const GrassStamper& st = m_GrassStampers[i];
        blockers[i] = { st.Position.x, st.Position.y, st.Forward.x, st.Forward.y, st.HalfLength, st.HalfWidth };
    }
    SmokeFillDesc desc;
    desc.CenterX = center.x; desc.CenterY = center.y; desc.CenterZ = center.z;
    desc.GridX = GX; desc.GridY = GY; desc.GridZ = GZ;
    desc.VoxelSize = vs;
    desc.Budget = SMOKE_VOXEL_BUDGET;
    desc.Seed = ++m_SmokeSpawnSerial;
    desc.Ground = groundHeight;
    desc.Blockers = blockers;
    desc.BlockerCount = m_GrassStamperCount;
    SmokeFillResult fill;
    if (!Smoke_FloodFill(desc, fill))
        return -1;
    smoke.Origin = _float3(fill.OriginX, fill.OriginY, fill.OriginZ);
    const std::vector<float>& rank = fill.Rank;
    auto Index = [&](int x, int y, int z) { return (z * GY + y) * GX + x; };
    const int minX = fill.MinCell[0], minY = fill.MinCell[1], minZ = fill.MinCell[2];
    const int maxX = fill.MaxCell[0], maxY = fill.MaxCell[1], maxZ = fill.MaxCell[2];
    const _uint filled = fill.Filled;
    m_LastSmokeDrop = fill.Drop;

    // (3) 순위를 half 로 바꿔 업로드 버퍼의 이 슬롯 구역에 (행 256B 간격)
    BYTE* dst = m_SmokeUploadMapped + static_cast<size_t>(slot) * SMOKE_SLOT_BYTES;
    for (int z = 0; z < GZ; ++z)
        for (int y = 0; y < GY; ++y)
        {
            uint16_t* row = reinterpret_cast<uint16_t*>(dst + static_cast<size_t>(z) * SMOKE_SLICE_PITCH + static_cast<size_t>(y) * SMOKE_ROW_PITCH);
            for (int x = 0; x < GX; ++x)
                row[x] = DirectX::PackedVector::XMConvertFloatToHalf(rank[Index(x, y, z)]);
        }

    // 레이가 걷는 상자: 채운 칸 + 한 칸 + 노이즈로 휘는 만큼(1.5m)
    const float margin = vs + 1.5f;
    smoke.BoundsMin = _float3(smoke.Origin.x + minX * vs - margin, smoke.Origin.y + minY * vs - margin, smoke.Origin.z + minZ * vs - margin);
    smoke.BoundsMax = _float3(smoke.Origin.x + (maxX + 1) * vs + margin, smoke.Origin.y + (maxY + 1) * vs + margin, smoke.Origin.z + (maxZ + 1) * vs + margin);
    smoke.Filled = filled;
    smoke.SpawnTime = m_GrassTime;
    smoke.Active = true;
    m_SmokeUploadMask |= 1u << slot;
    m_SmokeCarveResetMask |= 1u << slot;      // 지난 연막이 남긴 파임은 지운다

    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&freq);
    m_LastSmokeFillMs = static_cast<float>(static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
    m_LastSmokeFilled = filled;
    return slot;
}

void CRenderer::Add_SmokeHole(unsigned long long id, const _float3& a, const _float3& b, float radius)
{
    bool hit = false;
    for (const SMOKE& s : m_Smokes)
    {
        if (!s.Active)
            continue;
        const _float3 mn(s.BoundsMin.x - radius, s.BoundsMin.y - radius, s.BoundsMin.z - radius);
        const _float3 mx(s.BoundsMax.x + radius, s.BoundsMax.y + radius, s.BoundsMax.z + radius);
        if (SmokeSegmentHitsBox(a, b, mn, mx)) { hit = true; break; }
    }
    if (!hit)
        return;

    const float now = m_GrassTime;
    if (id != 0)
    {
        for (SMOKE_HOLE& h : m_SmokeHoles)
        {
            if (h.Id == id && now - h.Time < 0.3f)
            {
                h.B = b;            // 같은 포탄이 계속 날아가는 중: 터널을 늘린다
                h.Time = now;
                return;
            }
        }
    }
    SMOKE_HOLE* pOldest = &m_SmokeHoles[0];
    for (SMOKE_HOLE& h : m_SmokeHoles)
        if (h.Time < pOldest->Time)
            pOldest = &h;
    pOldest->Id = id;
    pOldest->A = a;
    pOldest->B = b;
    pOldest->Radius = radius;
    pOldest->Start = now;
    pOldest->Time = now;
}

void CRenderer::Clear_Smokes()
{
    for (SMOKE& s : m_Smokes)
        s.Active = false;
    for (SMOKE_HOLE& h : m_SmokeHoles)
        h = SMOKE_HOLE{};
}

void CRenderer::Prepare_Smoke()
{
    if (m_SmokeVoxelTex == nullptr)
        return;
    bool anyActive = false;
    for (const SMOKE& s : m_Smokes)
        anyActive |= s.Active;
    if (m_SmokeNoiseReady && m_SmokeUploadMask == 0 && !anyActive)
        return;

    m_GameInstance->Set_DescriptorHeap();       // UAV 테이블 (그림자 패스보다 앞이라 아직 안 걸려 있다)

    if (!m_SmokeNoiseReady)
    {
        // 반복되는 3D 노이즈 (r Perlin-Worley, gba Worley 3옥타브). 처음 한 번만
        CScopedGpuEvent gpuEvent(m_CommandList, L"Smoke Noise (once)");
        m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("SmokeNoiseRS"));
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SmokeNoisePSO"));
        const UINT size[4] = { SMOKE_NOISE_SIZE, 0, 0, 0 };
        m_CommandList->SetComputeRoot32BitConstants(0, 4, size, 0);
        m_CommandList->SetComputeRootDescriptorTable(1, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_NOISE_UAV));
        m_CommandList->Dispatch(SMOKE_NOISE_SIZE / 4, SMOKE_NOISE_SIZE / 4, SMOKE_NOISE_SIZE / 4);   // numthreads(4,4,4)
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_SmokeNoiseTex,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
        m_SmokeNoiseReady = true;
    }

    if (m_SmokeUploadMask != 0)
    {
        CScopedGpuEvent gpuEvent(m_CommandList, L"Smoke Voxels Upload");
        if (m_SmokeVoxelState != D3D12_RESOURCE_STATE_COPY_DEST)
            m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_SmokeVoxelTex,
                m_SmokeVoxelState, D3D12_RESOURCE_STATE_COPY_DEST));
        for (UINT slot = 0; slot < MAX_SMOKES; ++slot)
        {
            if ((m_SmokeUploadMask & (1u << slot)) == 0)
                continue;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
            fp.Offset = static_cast<UINT64>(slot) * SMOKE_SLOT_BYTES;
            fp.Footprint = { DXGI_FORMAT_R16_FLOAT, SMOKE_GRID_X, SMOKE_GRID_Y, SMOKE_GRID_Z, SMOKE_ROW_PITCH };
            const CD3DX12_TEXTURE_COPY_LOCATION src(m_SmokeVoxelUpload, fp);
            const CD3DX12_TEXTURE_COPY_LOCATION dst(m_SmokeVoxelTex, 0);
            m_CommandList->CopyTextureRegion(&dst, 0, 0, slot * SMOKE_GRID_Z, &src, nullptr);
        }
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_SmokeVoxelTex,
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
        m_SmokeVoxelState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        m_SmokeUploadMask = 0;
    }

    if (anyActive)
        Dispatch_SmokeCarve();
}

void CRenderer::Set_SmokeCarvers(const SmokeCarver* pCarvers, _uint count)
{
    m_SmokeCarverCount = min(count, static_cast<_uint>(MAX_SMOKE_CARVERS));
    if (pCarvers != nullptr && m_SmokeCarverCount > 0)
        memcpy(m_SmokeCarvers, pCarvers, sizeof(SmokeCarver) * m_SmokeCarverCount);
}

// 탱크가 연막을 헤친 자리: 칸마다 (1) 파인 정도는 4.5초에 걸쳐 다시 차고, 밀린 거리는 지수로 줄어든다
// (2) 탱크 차체 상자 안(+0.9m 부드럽게)은 다시 파고, 움직이면 상자 둘레 3m 를 바깥·진행 방향으로 민다.
// 연막마다 40 x 20 x 40 = 32,000 스레드 (PIX "Smoke Carve")
void CRenderer::Dispatch_SmokeCarve()
{
    if (m_SmokeCarveTex == nullptr)
        return;
    const float now = m_GrassTime;
    const float dt = (m_SmokeCarveLastTime < 0.f) ? 0.f : min(max(now - m_SmokeCarveLastTime, 0.f), 0.1f);
    m_SmokeCarveLastTime = now;

    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    if (m_SmokeCarverCount > 0)
        pFrame->m_SmokeCarverBuffer->CopyRange(0, m_SmokeCarvers, m_SmokeCarverCount);

    CScopedGpuEvent gpuEvent(m_CommandList, L"Smoke Carve");
    if (m_SmokeCarveState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_SmokeCarveTex,
            m_SmokeCarveState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
    m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("SmokeCarveRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SmokeCarvePSO"));
    m_CommandList->SetComputeRootShaderResourceView(1, pFrame->m_SmokeCarverBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetComputeRootDescriptorTable(2, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_CARVE_UAV));

    const UINT CX = SMOKE_GRID_X / SMOKE_CARVE_DIV, CY = SMOKE_GRID_Y / SMOKE_CARVE_DIV, CZ = SMOKE_GRID_Z / SMOKE_CARVE_DIV;
    struct CARVE_CONSTANTS { _float3 Origin; float Cell; UINT DimX, DimY, DimZ, Slot; float Dt; UINT CarverCount; UINT Reset; float Pad; };
    for (UINT slot = 0; slot < MAX_SMOKES; ++slot)
    {
        const SMOKE& s = m_Smokes[slot];
        const bool reset = (m_SmokeCarveResetMask & (1u << slot)) != 0;
        if (!s.Active && !reset)
            continue;
        CARVE_CONSTANTS cc{ s.Origin, SMOKE_VOXEL_SIZE * SMOKE_CARVE_DIV, CX, CY, CZ, slot, dt,
            s.Active ? m_SmokeCarverCount : 0u, reset ? 1u : 0u, 0.f };
        m_CommandList->SetComputeRoot32BitConstants(0, 12, &cc, 0);
        m_CommandList->Dispatch((CX + 3) / 4, (CY + 3) / 4, (CZ + 3) / 4);     // numthreads(4,4,4)
    }
    m_SmokeCarveResetMask = 0;
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_SmokeCarveTex,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
    m_SmokeCarveState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
}

void CRenderer::Render_Smoke(UINT pointLightCount)
{
    m_SmokeActiveCount = 0;
    m_SmokeDrawn = false;
    if (m_SmokeVoxelTex == nullptr || !m_SmokeNoiseReady || m_SmokeVoxelState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
        || m_SmokeCarveState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
        return;

    // 연막마다 지금 상태 (퍼짐 → 유지 → 옅어짐)
    SmokeConstants cb{};
    _float3 bmin(FLT_MAX, FLT_MAX, FLT_MAX), bmax(-FLT_MAX, -FLT_MAX, -FLT_MAX);
    const float now = m_GrassTime;
    for (UINT i = 0; i < MAX_SMOKES; ++i)
    {
        SMOKE& s = m_Smokes[i];
        if (!s.Active)
            continue;
        const float age = now - s.SpawnTime;
        if (age > SMOKE_LIFETIME)
        {
            s.Active = false;
            continue;
        }
        SmokeVolumeGPU& v = cb.Smokes[cb.SmokeCount++];
        v.Origin = s.Origin;
        v.VoxelSize = SMOKE_VOXEL_SIZE;
        const float g = 1.f - min(max(age, 0.f) / SMOKE_GROW_SECONDS, 1.f);
        v.Growth = 1.f - g * g * g;                                         // 처음에 빨리, 끝에 천천히 (ease-out)
        v.Density = 1.f - SmokeSmoothstep(SMOKE_FADE_START, SMOKE_LIFETIME, age);
        v.Erosion = SmokeSmoothstep(SMOKE_FADE_START - 3.f, SMOKE_LIFETIME, age);
        v.Slot = static_cast<float>(i);
        bmin = _float3(min(bmin.x, s.BoundsMin.x), min(bmin.y, s.BoundsMin.y), min(bmin.z, s.BoundsMin.z));
        bmax = _float3(max(bmax.x, s.BoundsMax.x), max(bmax.y, s.BoundsMax.y), max(bmax.z, s.BoundsMax.z));
    }
    m_SmokeActiveCount = cb.SmokeCount;
    if (cb.SmokeCount == 0 || SmokeView == 2)
        return;

    for (const SMOKE_HOLE& h : m_SmokeHoles)
    {
        const float age = now - h.Time;
        if (h.Radius <= 0.f || age < 0.f || age > SMOKE_HOLE_SECONDS || cb.HoleCount >= MAX_SMOKE_HOLES)
            continue;
        SmokeHoleGPU& g = cb.Holes[cb.HoleCount++];
        g.A = h.A;
        g.B = h.B;
        g.Radius = h.Radius * min(1.f, 0.4f + (now - h.Start) * 6.f);    // 0.1초 동안 벌어진다
        g.Strength = 1.f - SmokeSmoothstep(0.5f, SMOKE_HOLE_SECONDS, age);
    }

    _float2 wind = m_GrassField.WindDirection;
    const float windLen = sqrtf(wind.x * wind.x + wind.y * wind.y);
    wind = (windLen > 1e-4f) ? _float2(wind.x / windLen, wind.y / windLen) : _float2(1.f, 0.f);
    const float NOISE_SCALE = 0.045f;           // Smoke.hlsl 과 같게 (노이즈 한 주기 약 22m)
    cb.BoundsMin = bmin;
    cb.BoundsMax = bmax;
    cb.GridSize = _float3(static_cast<float>(SMOKE_GRID_X), static_cast<float>(SMOKE_GRID_Y), static_cast<float>(SMOKE_GRID_Z));
    cb.Time = now;
    cb.HalfSize = _float2(static_cast<float>(m_SmokeTarget->Get_Width()), static_cast<float>(m_SmokeTarget->Get_Height()));
    cb.InvHalfSize = _float2(1.f / cb.HalfSize.x, 1.f / cb.HalfSize.y);
    cb.NoiseOffset = _float3(-wind.x * now * 1.1f * NOISE_SCALE, -now * 0.35f * NOISE_SCALE, -wind.y * now * 1.1f * NOISE_SCALE); // 바람 따라 흐르고 천천히 솟는다
    cb.Extinction = 1.6f;
    cb.Albedo = _float3(0.8f, 0.8f, 0.82f);
    cb.PointLightCount = min(pointLightCount, 8u);
    cb.AmbientBoost = 0.9f;     // 씬 조명이 어두워서(해 0.3) 연기만 하얗게 뜨지 않게. 아래쪽이 자기 그림자로 어두워지는 게 보이는 정도
    cb.SunBoost = 1.6f;
    cb.View = static_cast<UINT>(SmokeView == 3 ? 0 : SmokeView);

    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    pFrame->m_SmokeCB->CopyData(0, cb);

    CScopedGpuEvent gpuEvent(m_CommandList, L"Volumetric Smoke");
    Begin_GpuTimer(GT_SMOKE);
    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));     // 레이를 불투명 물체 앞에서 멈춘다

    // (1) 레이마칭: 절반 해상도 RT 에 (산란광, 투과율) + 9주차 두 번째 RT 에 (연막 시작 거리, 끝 거리)
    m_SmokeTarget->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
    m_SmokeDepthTarget->Transition(m_CommandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
    m_SmokeTarget->Bind_as_Output(m_CommandList);       // 뷰포트 = 절반 해상도
    const D3D12_CPU_DESCRIPTOR_HANDLE smokeRtvs[2] = { m_SmokeTarget->Get_RTV(), m_SmokeDepthTarget->Get_RTV() };
    m_CommandList->OMSetRenderTargets(2, smokeRtvs, FALSE, nullptr);
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("SmokeRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SmokeRaymarchPSO"));
    m_CommandList->SetGraphicsRootConstantBufferView(0, pFrame->m_SmokeCB->Resource()->GetGPUVirtualAddress());
    m_GameInstance->Set_CurrentFramePBMats(0);                                                              // slot 1 PassCB, slot 2 머티리얼
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_VOXEL));
    m_CommandList->SetGraphicsRootDescriptorTable(4, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_NOISE));
    m_CommandList->SetGraphicsRootDescriptorTable(5, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_DEPTH));
    m_CommandList->SetGraphicsRoot32BitConstant(7, cb.PointLightCount, 0);
    m_CommandList->SetGraphicsRootShaderResourceView(8, pFrame->m_PointLightBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootDescriptorTable(9, m_GameInstance->m_ShadowMap->mhGpuSrv);
    m_CommandList->SetGraphicsRootDescriptorTable(10, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_CARVE));
    m_CommandList->DrawInstanced(3, 1, 0, 0);

    // (2) 합성: 전체 해상도 HDR RT 에. 결과 = 씬 x 투과율 + 산란광 (깊이가 비슷한 절반 해상도 텍셀만 섞는다)
    m_SmokeTarget->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_SmokeDepthTarget->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_SmokeDrawn = true;
    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    pHDR->Bind_as_Output(m_CommandList);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SmokeCompositePSO"));
    m_CommandList->SetGraphicsRootDescriptorTable(6, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_RT));
    m_CommandList->DrawInstanced(3, 1, 0, 0);

    // 되돌리기: 깊이 DEPTH_WRITE, HDR + DSV, 화면 뷰포트, DefaultRS (다음에 반투명을 그린다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_GameInstance->Set_ViewPort_and_ScissorRect();
    const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, TRUE, &dsv);
    Bind_DefaultRS_for_MainPass();
    static const _uint skyTexIndex = m_GameInstance->Find_Texture("SkyBox");
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_TextureGpuHandle(skyTexIndex));    // RS 를 다시 걸어 slot 3 큐브맵이 풀렸다
    End_GpuTimer(GT_SMOKE);
}
