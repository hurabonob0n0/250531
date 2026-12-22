// CRenderer — GPU 주도 렌더링: 인스턴스 제출 → 정렬·묶기 → 간접 인자 → Compute 컬링 → ExecuteIndirect, 정적 오브젝트 GPU 상주
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 9주차: CullInstance.DistanceRange = (최소 거리 half << 16) | 최대 거리 half. 0 = 제한 없음 (Cull.hlsl 이 f16tof32 로 푼다)
static UINT Pack_DistanceRange(float minDistance, float maxDistance)
{
    const UINT lo = (maxDistance > 0.f) ? DirectX::PackedVector::XMConvertFloatToHalf(maxDistance) : 0u;
    const UINT hi = (minDistance > 0.f) ? DirectX::PackedVector::XMConvertFloatToHalf(minDistance) : 0u;
    return (hi << 16) | lo;
}

// GPU 주도 렌더링 2단계: ExecuteIndirect 가 인자 하나(IndirectDrawArgs, 56B)마다 할 일
//   VBV 슬롯 0 바꾸기 → IBV 바꾸기 → 루트 상수 slot 13 (gObjectBase) 바꾸기 → DrawIndexedInstanced
// 루트 인자를 바꾸는 시그니처라서 만들 때 그 루트 시그니처(DefaultRS)를 같이 넘겨야 한다.
// 순서는 IndirectDrawArgs 멤버 순서와 같아야 하고 Draw 는 반드시 마지막
HRESULT CRenderer::Create_CommandSignatures()
{
    D3D12_INDIRECT_ARGUMENT_DESC args[4] = {};

    args[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_VERTEX_BUFFER_VIEW;
    args[0].VertexBuffer.Slot = 0;

    args[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW;

    args[2].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    args[2].Constant.RootParameterIndex = 13;          // DefaultRS slot 13 = b4 gObjectBase
    args[2].Constant.DestOffsetIn32BitValues = 0;
    args[2].Constant.Num32BitValuesToSet = 1;

    args[3].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

    D3D12_COMMAND_SIGNATURE_DESC desc = {};
    desc.ByteStride = sizeof(IndirectDrawArgs);
    desc.NumArgumentDescs = _countof(args);
    desc.pArgumentDescs = args;
    desc.NodeMask = 0;

    if (FAILED(m_Device->CreateCommandSignature(&desc, m_GameInstance->GetRootSignature("DefaultRS"), IID_PPV_ARGS(&m_InstancedCmdSignature))))
    {
        MSG_BOX("Failed to Create : InstancedCmdSignature");
        return E_FAIL;
    }
    return S_OK;
}

void CRenderer::Submit_Instance(CVIBuffer* pMesh, const ObjectData& data, const TrackDeformData* pTrack)
{
    SUBMIT_DESC desc{};
    desc.pTrack = pTrack;
    Submit_Draw(pMesh, data, desc);
}

// 3단계: 메시 공간 경계 구 → 월드 공간 (중심은 월드 행렬로, 반지름은 가장 큰 축 스케일만큼). 모르면 무한대 = 컬링 안 함
static _float4 Make_WorldSphere(const _float4& localSphere, const ObjectData& data)
{
    if (localSphere.w < 0.f)
        return _float4(0.f, 0.f, 0.f, FLT_MAX);

    const _matrix World = XMMatrixTranspose(XMLoadFloat4x4(&data.World));      // data.World 는 HLSL 용으로 전치돼 있다
    const _vector vCenter = XMVector3TransformCoord(XMVectorSet(localSphere.x, localSphere.y, localSphere.z, 1.f), World);
    const float fScale = max(XMVectorGetX(XMVector3Length(World.r[0])),
        max(XMVectorGetX(XMVector3Length(World.r[1])), XMVectorGetX(XMVector3Length(World.r[2]))));
    _float4 sphere;
    XMStoreFloat4(&sphere, XMVectorSetW(vCenter, localSphere.w * fScale));
    return sphere;
}

void CRenderer::Submit_Draw(CVIBuffer* pMesh, const ObjectData& data, const SUBMIT_DESC& desc)
{
    if (pMesh == nullptr || desc.Pipeline >= IP_END || (desc.PassMask & PASS_ALL) == 0)
        return;

    SubmittedInstance inst{};
    inst.Pipeline = desc.Pipeline;
    inst.VBKey = pMesh->VertexBufferView().BufferLocation;
    inst.IBKey = pMesh->IndexBufferView().BufferLocation;
    inst.IndexCount = (desc.IndexCount > 0) ? desc.IndexCount : pMesh->Get_IndexNum();
    inst.StartIndex = desc.StartIndex;
    inst.BaseVertex = desc.BaseVertex;
    inst.PassMask = desc.PassMask & PASS_ALL;
    inst.pMesh = pMesh;
    inst.Data = data;
    inst.HasTrack = (desc.pTrack != nullptr);
    if (desc.pTrack)
        inst.Track = *desc.pTrack;

    inst.WorldSphere = Make_WorldSphere(desc.pLocalSphere ? *desc.pLocalSphere : pMesh->Get_LocalSphere(), data);
    inst.MaxDistance = desc.MaxDistance;
    inst.MinDistance = desc.MinDistance;
    m_SubmittedInstances.push_back(inst);
}

// 6주차 정적 오브젝트 GPU 상주: CPU 사본에 넣고 표시만 한다. 실제 버퍼는 다음 Render() 시작의 Build_StaticDraws 가 만든다
void CRenderer::Submit_Static(const void* owner, CVIBuffer* pMesh, const ObjectData& data, const SUBMIT_DESC& desc)
{
    if (pMesh == nullptr || desc.Pipeline >= IP_END || (desc.PassMask & PASS_ALL) == 0)
        return;

    StaticInstance inst{};
    inst.Pipeline = desc.Pipeline;
    inst.VBKey = pMesh->VertexBufferView().BufferLocation;
    inst.IBKey = pMesh->IndexBufferView().BufferLocation;
    inst.IndexCount = (desc.IndexCount > 0) ? desc.IndexCount : pMesh->Get_IndexNum();
    inst.StartIndex = desc.StartIndex;
    inst.BaseVertex = desc.BaseVertex;
    inst.PassMask = desc.PassMask & PASS_ALL;
    inst.pMesh = pMesh;
    inst.Data = data;
    inst.WorldSphere = Make_WorldSphere(desc.pLocalSphere ? *desc.pLocalSphere : pMesh->Get_LocalSphere(), data);   // 등록할 때 한 번만
    inst.MaxDistance = desc.MaxDistance;
    inst.MinDistance = desc.MinDistance;
    inst.Owner = owner;
    if (m_StaticInstances.empty())
        m_StaticInstances.reserve(1 << 16);
    m_StaticInstances.push_back(inst);
    m_StaticDirty = true;
}

void CRenderer::Clear_Static(const void* owner)
{
    const size_t before = m_StaticInstances.size();
    m_StaticInstances.erase(std::remove_if(m_StaticInstances.begin(), m_StaticInstances.end(),
        [owner](const StaticInstance& inst) { return inst.Owner == owner; }), m_StaticInstances.end());
    if (m_StaticInstances.size() != before)
        m_StaticDirty = true;
}

// 같은 그리기(= 간접 인자 하나)로 묶는 규칙. 매 프레임 제출분(SubmittedInstance)과 6주차 정적 인스턴스(StaticInstance)가 같이 쓴다
//   정렬: 종류 → 정점 버퍼 → 인덱스 버퍼 → 인덱스 구간 → 패스 마스크
//   패스 마스크 순서 = MAIN만(2) → 둘 다(3) → SHADOW만(1). 같은 그리기 안에서 메인 패스 것(2,3)도, 그림자 패스 것(3,1)도 각각 연속 구간이 된다
//   → 패스마다 ObjectBase + SV_InstanceID 로 읽을 수 있다 (오브젝트 데이터는 한 번만 쓴다)
static _uint MaskRank(_uint mask)
{
    return mask == CRenderer::PASS_MAIN ? 0u : (mask == CRenderer::PASS_ALL ? 1u : 2u);
}
// 8주차 CSM: 컬링 패스 p 가 보는 인스턴스 비트. 캐스케이드 패스는 모두 그림자 비트, 마지막이 메인
static_assert(CRenderer::IPASS_END == CULL_PASS_COUNT, "Renderer.h INSTANCE_PASS 와 Engine_Config.h CULL_PASS_COUNT(캐스케이드 + 1)가 달라짐");
static _uint PassBit(int p)
{
    return (p == CRenderer::IPASS_MAIN) ? CRenderer::PASS_MAIN : CRenderer::PASS_SHADOW;
}
template<class T> static bool SameDraw(const T& a, const T& b)
{
    return a.Pipeline == b.Pipeline && a.VBKey == b.VBKey && a.IBKey == b.IBKey
        && a.StartIndex == b.StartIndex && a.IndexCount == b.IndexCount && a.BaseVertex == b.BaseVertex;
}
template<class T> static bool DrawLess(const T& a, const T& b)
{
    if (a.Pipeline != b.Pipeline)     return a.Pipeline < b.Pipeline;
    if (a.VBKey != b.VBKey)           return a.VBKey < b.VBKey;
    if (a.IBKey != b.IBKey)           return a.IBKey < b.IBKey;
    if (a.StartIndex != b.StartIndex) return a.StartIndex < b.StartIndex;
    if (a.IndexCount != b.IndexCount) return a.IndexCount < b.IndexCount;
    if (a.BaseVertex != b.BaseVertex) return a.BaseVertex < b.BaseVertex;
    return MaskRank(a.PassMask) < MaskRank(b.PassMask);
}

struct ARG_SOURCE { size_t First; size_t Count; };     // 인자 하나가 맡는 인스턴스 (정렬된 배열 안의 연속 구간)
typedef vector<IndirectDrawArgs> ARG_LISTS[CRenderer::IPASS_END][CRenderer::IP_END];
typedef vector<ARG_SOURCE> SOURCE_LISTS[CRenderer::IPASS_END][CRenderer::IP_END];

// 정렬된 배열 → (패스, 종류)별 인자 템플릿 목록과 각 인자가 맡는 인스턴스 구간.
//   같은 그리기 구간 [runStart, i] 마다, 패스별로 그 패스 비트가 있는 인스턴스(연속)를 인자 하나로.
//   InstanceCount 는 0 으로 두고 컬링 CS 가 보이는 것만 세어 채운다
//   ObjectBase = 이 인자가 쓰는 visible 버퍼 구간의 시작 = visibleBase[p] + objectFirst + 그 인스턴스들의 첫 칸.
//         인스턴스 수만큼 칸이 예약돼 있으니 보이는 것을 앞에서부터 채우면 된다 (VS: gObjectData[gVisibleObjects[ObjectBase + SV_InstanceID]])
template<class T>
static void Make_IndirectLists(const vector<T>& sorted, UINT objectFirst, const UINT (&visibleBase)[CRenderer::IPASS_END],
    ARG_LISTS& args, SOURCE_LISTS& sources)
{
    size_t runStart = 0;
    for (size_t i = 0; i < sorted.size(); ++i)
    {
        const bool runEnds = (i + 1 == sorted.size()) || !SameDraw(sorted[i + 1], sorted[i]);
        if (!runEnds)
            continue;

        const T& head = sorted[runStart];     // 같은 구간은 GPU 버퍼·구간이 같으니 아무 원소의 것이나 써도 된다
        for (int p = 0; p < CRenderer::IPASS_END; ++p)
        {
            size_t first = SIZE_MAX, count = 0;
            for (size_t k = runStart; k <= i; ++k)
            {
                if ((sorted[k].PassMask & PassBit(p)) == 0)
                    continue;
                if (first == SIZE_MAX)
                    first = k;
                ++count;
            }
            if (count == 0)
                continue;

            IndirectDrawArgs arg{};
            arg.VBV = head.pMesh->VertexBufferView();
            arg.IBV = head.pMesh->IndexBufferView();
            arg.ObjectBase = static_cast<UINT>(visibleBase[p] + objectFirst + first);
            arg.Draw.IndexCountPerInstance = head.IndexCount;
            arg.Draw.InstanceCount = 0;             // 컬링 CS 가 채운다
            arg.Draw.StartIndexLocation = head.StartIndex;
            arg.Draw.BaseVertexLocation = head.BaseVertex;
            arg.Draw.StartInstanceLocation = 0;     // SV_InstanceID 는 이 값과 상관없이 0 부터라 ObjectBase 로 넘긴다
            args[p][head.Pipeline].push_back(arg);
            sources[p][head.Pipeline].push_back({ first, count });
        }
        runStart = i + 1;
    }
}

// Render() 시작에서 한 번. 제출된 인스턴스를 (종류, 메시, 구간) 별로 모아
//   오브젝트 버퍼: [A 인스턴스들][B 인스턴스들]...  (같은 그리기끼리 연속 구간)
//   인자 버퍼    : (패스, 종류) 마다 구간 하나. 그 안에 그리기 하나당 IndirectDrawArgs 하나
//                 (ObjectBase = 이 패스에서 그릴 인스턴스의 첫 칸, InstanceCount = 개수)
// 3단계에서는 이 일(특히 InstanceCount 를 보이는 것만으로 줄이기)을 Compute Shader 가 한다
void CRenderer::Build_IndirectDraws()
{
    for (auto& passRanges : m_ArgRanges)
        for (auto& range : passRanges)
            range = ARG_RANGE{};
    m_ArgTotal = ARG_RANGE{};
    for (auto& range : m_CullRanges)
        range = ARG_RANGE{};

    if (m_SubmittedInstances.empty())
        return;

    // 정렬 규칙과 패스 마스크 순서는 DrawLess / MaskRank 참고 (6주차 정적 인스턴스와 같은 규칙)
    std::sort(m_SubmittedInstances.begin(), m_SubmittedInstances.end(), DrawLess<SubmittedInstance>);

    _uint trackCount = 0;
    for (const auto& inst : m_SubmittedInstances)
        if (inst.HasTrack)
            ++trackCount;

    CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();
    const _int objectBase = pFrameResource->Alloc_Objects(static_cast<_uint>(m_SubmittedInstances.size()));
    const _int trackFirst = (trackCount > 0) ? pFrameResource->Alloc_TrackDeforms(trackCount) : 0;
    if (objectBase < 0 || trackFirst < 0)
    {
        OutputDebugStringW(L"[Renderer] MAX_OBJECT_DATA / MAX_TRACK_DEFORMS exceeded, instanced objects skipped this frame\n");
        m_SubmittedInstances.clear();
        return;
    }

    // (1) 오브젝트 데이터: 정렬된 순서 그대로 한 번만 쓴다
    _uint trackIndex = 0;
    for (size_t i = 0; i < m_SubmittedInstances.size(); ++i)
    {
        SubmittedInstance& inst = m_SubmittedInstances[i];

        // 궤도 메시: 변형 값을 궤도 버퍼 다음 칸에 넣고 그 칸 번호를 ExtraIndex 로 (셰이더가 gTrackDeform[ExtraIndex] 로 읽는다)
        if (inst.HasTrack)
        {
            const _int slot = trackFirst + static_cast<_int>(trackIndex++);
            pFrameResource->m_TrackDeformBuffer->CopyData(slot, inst.Track);
            inst.Data.ExtraIndex = static_cast<UINT>(slot);
        }
        pFrameResource->m_ObjectBuffer->CopyData(objectBase + static_cast<int>(i), inst.Data);
    }

    // (2) 인자 템플릿 + 컬링 입력 (Make_IndirectLists). 동적 visible 구역: 패스 p = p * MAX_OBJECT_DATA 부터
    //     C 키로 컬링을 꺼도 CS 는 돈다: 검사만 건너뛰고 전부 '보임'
    ARG_LISTS args;
    SOURCE_LISTS sources;
    UINT visibleBase[IPASS_END];
    for (int p = 0; p < IPASS_END; ++p)
        visibleBase[p] = static_cast<UINT>(p * MAX_OBJECT_DATA);
    Make_IndirectLists(m_SubmittedInstances, static_cast<UINT>(objectBase), visibleBase, args, sources);

    size_t argTotal = 0, cullTotal = 0;
    for (int p = 0; p < IPASS_END; ++p)
        for (int ip = 0; ip < IP_END; ++ip)
        {
            argTotal += args[p][ip].size();
            for (const ARG_SOURCE& src : sources[p][ip])
                cullTotal += src.Count;
        }

    const _int argFirst = pFrameResource->Alloc_IndirectArgs(static_cast<_uint>(argTotal));
    if (argFirst < 0 || cullTotal > MAX_CULL_INSTANCES)
    {
        OutputDebugStringW(L"[Renderer] MAX_INDIRECT_DRAWS / MAX_CULL_INSTANCES exceeded, instanced objects skipped this frame\n");
        m_SubmittedInstances.clear();
        return;
    }

    // 인자 템플릿을 (패스, 종류) 순서로 이어 붙이고, 같은 순서로 컬링 입력을 쓴다 (패스마다 연속 → 디스패치 한 번)
    _int argCursor = argFirst;
    _uint cullCursor = 0;
    for (int p = 0; p < IPASS_END; ++p)
    {
        m_CullRanges[p].First = static_cast<_int>(cullCursor);
        for (int ip = 0; ip < IP_END; ++ip)
        {
            const vector<IndirectDrawArgs>& list = args[p][ip];
            if (list.empty())
                continue;
            pFrameResource->m_IndirectArgBuffer->CopyRange(argCursor, list.data(), static_cast<UINT>(list.size()));
            m_ArgRanges[p][ip].First = argCursor;
            m_ArgRanges[p][ip].Count = static_cast<_uint>(list.size());

            for (size_t a = 0; a < list.size(); ++a)
            {
                const ARG_SOURCE& src = sources[p][ip][a];
                for (size_t k = src.First, n = 0; n < src.Count; ++k)
                {
                    if ((m_SubmittedInstances[k].PassMask & PassBit(p)) == 0)
                        continue;       // 마스크 정렬 덕에 구간 안에는 이 패스 것만 있지만, 혹시 모를 경우를 위해 건너뛴다
                    CullInstance ci{};
                    ci.WorldSphere = m_SubmittedInstances[k].WorldSphere;
                    ci.ObjectIndex = static_cast<UINT>(objectBase + k);
                    ci.ArgIndex = static_cast<UINT>(argCursor + a);
                    ci.VisibleBase = list[a].ObjectBase;
                    ci.DistanceRange = Pack_DistanceRange(m_SubmittedInstances[k].MinDistance, m_SubmittedInstances[k].MaxDistance);
                    pFrameResource->m_CullInstanceBuffer->CopyData(static_cast<int>(cullCursor++), ci);
                    ++n;
                }
            }
            argCursor += static_cast<_int>(list.size());
        }
        m_CullRanges[p].Count = cullCursor - static_cast<_uint>(m_CullRanges[p].First);
    }

    m_ArgTotal.First = argFirst;
    m_ArgTotal.Count = static_cast<_uint>(argTotal);
    s_LastCullCount[0] = 0;
    for (int p = 0; p < IPASS_MAIN; ++p)
        s_LastCullCount[0] += m_CullRanges[p].Count;     // 캐스케이드 3패스 합
    s_LastCullCount[1] = m_CullRanges[IPASS_MAIN].Count;
    s_LastArgCount = m_ArgTotal.Count;
    m_SubmittedInstances.clear();
}

// 6주차 정적 오브젝트 GPU 상주: 등록된 정적 인스턴스 전부를 정렬·묶어 Default 힙 버퍼 두 개(오브젝트, 컬링 입력)와 인자 템플릿을 만든다.
// 동적 제출과 같은 규칙(DrawLess, Make_IndirectLists)이고, 칸 번호만 정적 구역을 쓴다:
//   ObjectIndex = 정적 오브젝트 버퍼 칸 (그릴 때 slot 12 를 이 버퍼로 바꾼다)
//   ArgIndex    = 프레임 GPU 인자 버퍼의 MAX_INDIRECT_DRAWS 부터
//   VisibleBase = 프레임 visible 버퍼의 STATIC_VISIBLE_BASE + 패스 x MAX_STATIC_OBJECTS 부터
// 이전 버퍼는 아직 GPU 가 읽고 있을 수 있어서(프레임 리소스 3개) GPU 를 다 기다린 뒤 버린다. 그래서 로딩·드문 변경(F5)에만 쓴다
void CRenderer::Build_StaticDraws()
{
    m_StaticDirty = false;
    m_GameInstance->Flush_CommandQueue();
    Release_StaticBuffers();

    if (m_StaticInstances.empty())
        return;
    if (m_StaticInstances.size() > MAX_STATIC_OBJECTS)
    {
        OutputDebugStringW(L"[Renderer] MAX_STATIC_OBJECTS exceeded, static objects are not drawn\n");
        return;
    }

    std::sort(m_StaticInstances.begin(), m_StaticInstances.end(), DrawLess<StaticInstance>);   // 등록 순서는 상관없어서 제자리 정렬

    ARG_LISTS args;
    SOURCE_LISTS sources;
    UINT visibleBase[IPASS_END];
    for (int p = 0; p < IPASS_END; ++p)
        visibleBase[p] = static_cast<UINT>(STATIC_VISIBLE_BASE + p * MAX_STATIC_OBJECTS);
    Make_IndirectLists(m_StaticInstances, 0u, visibleBase, args, sources);

    size_t argTotal = 0, cullTotal = 0;
    for (int p = 0; p < IPASS_END; ++p)
        for (int ip = 0; ip < IP_END; ++ip)
        {
            argTotal += args[p][ip].size();
            for (const ARG_SOURCE& src : sources[p][ip])
                cullTotal += src.Count;
        }
    if (argTotal == 0 || argTotal > MAX_STATIC_DRAWS)
    {
        OutputDebugStringW(L"[Renderer] MAX_STATIC_DRAWS exceeded (or nothing to draw), static objects are not drawn\n");
        return;
    }

    // 버퍼: Default 힙 두 개 (처음 상태 COMMON → Upload_StaticBuffers 가 COPY_DEST 로) + 업로드 힙 스테이징 하나
    m_StaticObjectBytes = static_cast<UINT64>(m_StaticInstances.size()) * sizeof(ObjectData);
    m_StaticCullBytes = static_cast<UINT64>(cullTotal) * sizeof(CullInstance);
    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_HEAP_PROPERTIES uploadHeap(D3D12_HEAP_TYPE_UPLOAD);
    const CD3DX12_RESOURCE_DESC objectDesc = CD3DX12_RESOURCE_DESC::Buffer(m_StaticObjectBytes);
    const CD3DX12_RESOURCE_DESC cullDesc = CD3DX12_RESOURCE_DESC::Buffer(m_StaticCullBytes);
    const CD3DX12_RESOURCE_DESC stagingDesc = CD3DX12_RESOURCE_DESC::Buffer(m_StaticObjectBytes + m_StaticCullBytes);
    if (FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &objectDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_StaticObjectBuffer)))
        || FAILED(m_Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &cullDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_StaticCullBuffer)))
        || FAILED(m_Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_StaticStaging))))
    {
        MSG_BOX("Failed to Create : Static object buffers");
        Release_StaticBuffers();
        return;
    }
    m_StaticArgTemplate = CUploadBuffer<IndirectDrawArgs>::Create(m_Device, static_cast<UINT>(argTotal), false);

    BYTE* pStaging = nullptr;
    const CD3DX12_RANGE noRead(0, 0);
    if (FAILED(m_StaticStaging->Map(0, &noRead, reinterpret_cast<void**>(&pStaging))))
    {
        MSG_BOX("Failed to Map : Static staging buffer");
        Release_StaticBuffers();
        return;
    }

    // (1) 오브젝트 데이터: 정렬된 순서 그대로
    ObjectData* pObjects = reinterpret_cast<ObjectData*>(pStaging);
    for (size_t i = 0; i < m_StaticInstances.size(); ++i)
        pObjects[i] = m_StaticInstances[i].Data;

    // (2) 인자 템플릿과 컬링 입력: (패스, 종류) 순서로 이어 붙인다 (패스마다 연속 → 디스패치 한 번)
    CullInstance* pCull = reinterpret_cast<CullInstance*>(pStaging + m_StaticObjectBytes);
    _uint argCursor = 0, cullCursor = 0;
    for (int p = 0; p < IPASS_END; ++p)
    {
        m_StaticCullRanges[p].First = static_cast<_int>(cullCursor);
        for (int ip = 0; ip < IP_END; ++ip)
        {
            const vector<IndirectDrawArgs>& list = args[p][ip];
            if (list.empty())
                continue;
            m_StaticArgTemplate->CopyRange(static_cast<int>(argCursor), list.data(), static_cast<UINT>(list.size()));
            m_StaticArgRanges[p][ip].First = static_cast<_int>(MAX_INDIRECT_DRAWS + argCursor);
            m_StaticArgRanges[p][ip].Count = static_cast<_uint>(list.size());
            m_StaticCullSubRanges[p][ip].First = static_cast<_int>(cullCursor);

            for (size_t a = 0; a < list.size(); ++a)
            {
                const ARG_SOURCE& src = sources[p][ip][a];
                for (size_t k = src.First, n = 0; n < src.Count; ++k)
                {
                    if ((m_StaticInstances[k].PassMask & PassBit(p)) == 0)
                        continue;
                    CullInstance ci{};
                    ci.WorldSphere = m_StaticInstances[k].WorldSphere;
                    ci.ObjectIndex = static_cast<UINT>(k);
                    ci.ArgIndex = static_cast<UINT>(MAX_INDIRECT_DRAWS + argCursor + a);
                    ci.VisibleBase = list[a].ObjectBase;
                    ci.DistanceRange = Pack_DistanceRange(m_StaticInstances[k].MinDistance, m_StaticInstances[k].MaxDistance);
                    pCull[cullCursor++] = ci;
                    ++n;
                }
            }
            m_StaticCullSubRanges[p][ip].Count = cullCursor - static_cast<_uint>(m_StaticCullSubRanges[p][ip].First);
            argCursor += static_cast<_uint>(list.size());
        }
        m_StaticCullRanges[p].Count = cullCursor - static_cast<_uint>(m_StaticCullRanges[p].First);
    }
    m_StaticStaging->Unmap(0, nullptr);

    m_StaticArgCount = argCursor;
    m_StaticCopyPending = true;

    wchar_t msg[160];
    swprintf_s(msg, L"[Renderer] static objects rebuilt: %zu instances, %u args, cull shadow %u + main %u\n",
        m_StaticInstances.size(), m_StaticArgCount, m_StaticCullRanges[IPASS_SHADOW0].Count * SHADOW_CASCADE_COUNT, m_StaticCullRanges[IPASS_MAIN].Count);
    OutputDebugStringW(msg);
}

// Build_StaticDraws 다음 커맨드 리스트에서 한 번: 스테이징 → Default 힙.
// 그 뒤 프레임에는 배리어가 필요 없다: 버퍼는 ExecuteCommandLists 가 끝나면 COMMON 으로 돌아가고(decay),
// COMMON 에서 읽기 상태(VS·CS 의 SRV)로는 처음 쓸 때 저절로 올라간다(implicit promotion)
void CRenderer::Upload_StaticBuffers()
{
    if (!m_StaticCopyPending || m_StaticObjectBuffer == nullptr)
        return;

    D3D12_RESOURCE_BARRIER toCopy[2] = {
        CD3DX12_RESOURCE_BARRIER::Transition(m_StaticObjectBuffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST),
        CD3DX12_RESOURCE_BARRIER::Transition(m_StaticCullBuffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST) };
    m_CommandList->ResourceBarrier(2, toCopy);
    m_CommandList->CopyBufferRegion(m_StaticObjectBuffer, 0, m_StaticStaging, 0, m_StaticObjectBytes);
    m_CommandList->CopyBufferRegion(m_StaticCullBuffer, 0, m_StaticStaging, m_StaticObjectBytes, m_StaticCullBytes);
    D3D12_RESOURCE_BARRIER toRead[2] = {
        CD3DX12_RESOURCE_BARRIER::Transition(m_StaticObjectBuffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        CD3DX12_RESOURCE_BARRIER::Transition(m_StaticCullBuffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) };
    m_CommandList->ResourceBarrier(2, toRead);
    m_StaticCopyPending = false;
    // 스테이징은 이 복사가 GPU 에서 끝나야 버릴 수 있어서 다음 Build_StaticDraws(GPU 대기 뒤)나 Free 에서 놓는다
}

void CRenderer::Release_StaticBuffers()
{
    Safe_Release(m_StaticObjectBuffer);
    Safe_Release(m_StaticCullBuffer);
    Safe_Release(m_StaticStaging);
    Safe_Release(m_StaticArgTemplate);
    m_StaticObjectBytes = m_StaticCullBytes = 0;
    m_StaticArgCount = 0;
    m_StaticCopyPending = false;
    for (int p = 0; p < IPASS_END; ++p)
    {
        m_StaticCullRanges[p] = ARG_RANGE{};
        for (int ip = 0; ip < IP_END; ++ip)
        {
            m_StaticArgRanges[p][ip] = ARG_RANGE{};
            m_StaticCullSubRanges[p][ip] = ARG_RANGE{};
        }
    }
}

// 3단계: 템플릿(업로드) → GPU 인자 버퍼(Default) 복사, 패스마다 컬링 CS, 배리어.
// 버퍼는 ExecuteCommandLists 가 끝나면 COMMON 으로 돌아가므로(buffer state decay) 매 프레임 COMMON 에서 시작한다
void CRenderer::Dispatch_Culling()
{
    const bool hasDynamic = (m_ArgTotal.First >= 0 && m_ArgTotal.Count > 0);
    const bool hasStatic = (m_StaticArgCount > 0 && m_StaticObjectBuffer != nullptr);   // 6주차: 동적이 0개여도 정적은 그린다
    if (!hasDynamic && !hasStatic)
        return;

    CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();
    ID3D12Resource* pArgs = pFrameResource->Get_GpuArgBuffer();
    ID3D12Resource* pVisible = pFrameResource->Get_VisibleBuffer();
    ID3D12Resource* pFlags = pFrameResource->Get_CullFlagBuffer();         // 인스턴스별 결과 (Z 키 디버그 보기)
    const UINT64 argOffset = static_cast<UINT64>(m_ArgTotal.First) * sizeof(IndirectDrawArgs);
    const UINT64 argBytes = static_cast<UINT64>(m_ArgTotal.Count) * sizeof(IndirectDrawArgs);

    BeginGpuEvent(m_CommandList, L"GPU Culling");

    // (1) 템플릿 복사 (InstanceCount 0). 6주차: 정적 인자도 매 프레임 정적 구역으로 복사해 0 으로 되돌린다 (수십 개라 작다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST));
    if (hasDynamic)
        m_CommandList->CopyBufferRegion(pArgs, argOffset, pFrameResource->m_IndirectArgBuffer->Resource(), argOffset, argBytes);
    if (hasStatic)
        m_CommandList->CopyBufferRegion(pArgs, static_cast<UINT64>(MAX_INDIRECT_DRAWS) * sizeof(IndirectDrawArgs),
            m_StaticArgTemplate->Resource(), 0, static_cast<UINT64>(m_StaticArgCount) * sizeof(IndirectDrawArgs));

    // 8주차: 메인 패스 통계 버퍼를 0 으로 (프레임마다 COMMON 으로 돌아와 있다)
    if (m_CullStatsBuffer == nullptr)
        Create_CullStats();
    const bool hasStats = (m_CullStatsBuffer != nullptr);
    if (hasStats)
    {
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_CullStatsBuffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST));
        m_CommandList->CopyBufferRegion(m_CullStatsBuffer, 0, m_CullStatsZero, 0, 16);
    }

    // (2) 컬링: 인자 InstanceCount 에 InterlockedAdd, 보이는 오브젝트 칸을 visible 에
    D3D12_RESOURCE_BARRIER toUav[4] = {
        CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        CD3DX12_RESOURCE_BARRIER::Transition(pVisible, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        CD3DX12_RESOURCE_BARRIER::Transition(pFlags, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        CD3DX12_RESOURCE_BARRIER::Transition(m_CullStatsBuffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS) };
    m_CommandList->ResourceBarrier(hasStats ? 4 : 3, toUav);

    {
        m_GameInstance->Set_DescriptorHeap();       // 8주차: Hi-Z 를 테이블(slot 6)로 거니까 셰이더 보이는 힙이 필요
        m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("CullRS"));
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CullPSO"));
        m_CommandList->SetComputeRootUnorderedAccessView(2, pArgs->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(3, pVisible->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(4, pFlags->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(7, hasStats ? m_CullStatsBuffer->GetGPUVirtualAddress() : pFlags->GetGPUVirtualAddress());

        // 8주차 Hi-Z (b1): 메인 패스만 가림 검사. 피라미드가 없거나(첫 프레임·크기 바뀜) C 로 껐으면 쉰다
        //   Q 로 고정하면 고정한 절두체 + 그때 피라미드로 계속 검사한다 (Build_HiZ 가 고정 중에는 다시 안 만든다)
        struct HIZ_CONSTANTS { _float4x4 ViewProj; float ScreenW, ScreenH; UINT Mips, Flags; };     // Flags 비트 0 가림 검사, 비트 1 통계
        HIZ_CONSTANTS hizMain{}, hizOff{};
        const bool hizOn = HiZEnabled && m_HiZValid && m_HiZ != nullptr && GpuCulling && m_GameInstance->Is_CameraValid();
        XMStoreFloat4x4(&hizMain.ViewProj, XMMatrixTranspose(XMLoadFloat4x4(&m_HiZViewProj)));
        hizMain.ScreenW = static_cast<float>(m_HiZScreenW);
        hizMain.ScreenH = static_cast<float>(m_HiZScreenH);
        hizMain.Mips = m_HiZMips;
        hizMain.Flags = (hizOn ? 1u : 0u) | (hasStats ? 2u : 0u);
        m_CommandList->SetComputeRootDescriptorTable(6, (m_HiZ != nullptr) ? m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_HIZ_ALL)
                                                                           : m_GameInstance->Get_TextureGpuHandle(0));  // 없으면 아무 Texture2D (안 읽는다)

        // 평면 6개 (Gribb-Hartmann, 행 벡터 v * M): 열 4 ± 열 1/2, 열 3(near, D3D z >= 0), 열 4 - 열 3. 안쪽이 + 가 되게 정규화
        // Eye: 거리 컷(풀 LOD)용 메인 카메라 위치. 그림자 패스도 같은 위치로 잰다
        struct CULL_CONSTANTS { _float4 Planes[6]; UINT First, Count, Enabled, FlagBase; _float4 Eye; };
        CULL_CONSTANTS passConstants[IPASS_END] = {};
        const bool isCameraValid = m_GameInstance->Is_CameraValid();
        const _float3 eye = m_GameInstance->Get_CameraEye();
        for (int p = 0; p < IPASS_END; ++p)
        {
            CULL_CONSTANTS& cc = passConstants[p];
            _matrix VP = (p == IPASS_MAIN) ? m_GameInstance->Get_CameraViewProj()
                : m_GameInstance->m_ShadowMap->Get_CascadeViewProj(p - IPASS_SHADOW0);     // 8주차: 캐스케이드마다 그 직교 상자로
            if (FreezeCulling)
                VP = XMLoadFloat4x4(&FrozenViewProj[p]);    // Q 키: 고정한 절두체로 컬링
            const _matrix T = XMMatrixTranspose(VP);    // T.r[j] = VP 의 j 번째 열
            const _vector planes[6] = { T.r[3] + T.r[0], T.r[3] - T.r[0], T.r[3] + T.r[1], T.r[3] - T.r[1], T.r[2], T.r[3] - T.r[2] };
            for (int k = 0; k < 6; ++k)
                XMStoreFloat4(&cc.Planes[k], XMPlaneNormalize(planes[k]));
            cc.Enabled = (isCameraValid && GpuCulling) ? 1u : 0u;  // 카메라가 아직 없으면 행렬이 비어 있다 → 전부 보이게. C 키로 끄면 비교 측정용
            cc.Eye = _float4(eye.x, eye.y, eye.z, 0.f);
        }

        // 동적 (이번 프레임 제출분): 입력 = 프레임 업로드 버퍼, 결과 플래그 0 번 칸부터
        if (hasDynamic)
        {
            m_CommandList->SetComputeRootShaderResourceView(1, pFrameResource->m_CullInstanceBuffer->Resource()->GetGPUVirtualAddress());
            for (int p = 0; p < IPASS_END; ++p)
            {
                if (m_CullRanges[p].Count == 0)
                    continue;
                CULL_CONSTANTS cc = passConstants[p];
                cc.First = static_cast<UINT>(m_CullRanges[p].First);
                cc.Count = m_CullRanges[p].Count;
                cc.FlagBase = 0;
                m_CommandList->SetComputeRoot32BitConstants(0, sizeof(CULL_CONSTANTS) / 4, &cc, 0);
                m_CommandList->SetComputeRoot32BitConstants(5, sizeof(HIZ_CONSTANTS) / 4, (p == IPASS_MAIN) ? &hizMain : &hizOff, 0);
                m_CommandList->Dispatch((cc.Count + 63) / 64, 1, 1);      // Cull.hlsl numthreads(64, 1, 1)
            }
        }

        // 6주차 정적 (GPU 상주): 입력 = Default 힙 정적 컬링 버퍼. 인자·visible·플래그 모두 정적 구역이라 위 디스패치와 겹치지 않는다 → UAV 배리어 없음
        if (hasStatic)
        {
            m_CommandList->SetComputeRootShaderResourceView(1, m_StaticCullBuffer->GetGPUVirtualAddress());
            for (int p = 0; p < IPASS_END; ++p)
            {
                if (m_StaticCullRanges[p].Count == 0)
                    continue;
                CULL_CONSTANTS cc = passConstants[p];
                cc.First = static_cast<UINT>(m_StaticCullRanges[p].First);
                cc.Count = m_StaticCullRanges[p].Count;
                cc.FlagBase = STATIC_FLAG_BASE;
                m_CommandList->SetComputeRoot32BitConstants(0, sizeof(CULL_CONSTANTS) / 4, &cc, 0);
                m_CommandList->SetComputeRoot32BitConstants(5, sizeof(HIZ_CONSTANTS) / 4, (p == IPASS_MAIN) ? &hizMain : &hizOff, 0);
                m_CommandList->Dispatch((cc.Count + 63) / 64, 1, 1);
            }
        }
    }

    // (3) 그리기 쪽 상태로. 두 디스패치는 서로 다른 칸만 쓰므로 그 사이 UAV 배리어는 필요 없다
    D3D12_RESOURCE_BARRIER toRead[3] = {
        CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
        CD3DX12_RESOURCE_BARRIER::Transition(pVisible, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        CD3DX12_RESOURCE_BARRIER::Transition(pFlags, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) };
    m_CommandList->ResourceBarrier(3, toRead);

    // 8주차: 통계를 이 프레임 칸의 읽기 버퍼로 (3프레임 뒤 Read_CullStats 가 읽는다)
    if (hasStats)
    {
        m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_CullStatsBuffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE));
        m_CommandList->CopyBufferRegion(m_CullStatsReadback, m_GpuTimerSlot * 16ull, m_CullStatsBuffer, 0, 16);
        m_CullStatsPending[m_GpuTimerSlot] = true;
    }

    EndGpuEvent(m_CommandList);
}

// GPU 주도 렌더링 2단계: 제출된 인스턴스 전부 = ExecuteIndirect 한 번 (메시 종류 수만큼의 Draw 를 GPU 가 인자 버퍼에서 읽어 실행)
// 그림자 패스와 메인 패스에서 같은 인자를 두 번 쓴다 (Build_IndirectDraws 는 프레임당 한 번)
// PSO 는 부르는 쪽이 패스에 맞게 건다 (ShadowInstancedPSO / InstancedPSO / GBufferInstancedPSO)
void CRenderer::Run_Submitters()
{
    for (auto& pGameObject : m_vRenderObjects[RG_SUBMIT])
    {
        pGameObject->Render();      // 그리지 않고 Submit_* 만 부른다
        Safe_Release(pGameObject);
    }
    m_vRenderObjects[RG_SUBMIT].clear();
}

void CRenderer::Render_Instanced(INSTANCE_PIPELINE ePipeline, INSTANCE_PASS ePass)
{
    const ARG_RANGE& range = m_ArgRanges[ePass][ePipeline];
    const ARG_RANGE& staticRange = m_StaticArgRanges[ePass][ePipeline];
    const bool hasDynamic = (range.First >= 0 && range.Count > 0);
    const bool hasStatic = (m_StaticObjectBuffer != nullptr && staticRange.First >= 0 && staticRange.Count > 0);  // 6주차 정적 (GPU 상주)
    if (!hasDynamic && !hasStatic)
        return;

    if (ePipeline == IP_GRASS)
        Bind_GrassParams();

    // 스키닝: 셰이더가 gBonePalette[ExtraIndex + 뼈 번호] 로 읽으므로 slot 10 에 팔레트 버퍼 시작을 건다
    if (ePipeline == IP_SKINNED)
        m_CommandList->SetGraphicsRootShaderResourceView(10, m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0));

    // 토폴로지는 시그니처로 바꿀 수 없어서 직접 건다 (VBV / IBV 는 인자마다 시그니처가 건다)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D12Resource* pArgBuffer = m_GameInstance->Get_Current_FrameResource()->Get_GpuArgBuffer();     // 3단계: 컬링 CS 가 InstanceCount 를 채운 Default 힙 버퍼
    if (hasDynamic)
        m_CommandList->ExecuteIndirect(m_InstancedCmdSignature, range.Count,
            pArgBuffer, static_cast<UINT64>(range.First) * sizeof(IndirectDrawArgs),
            nullptr, 0);     // 개수 버퍼 없음: 항상 range.Count 개 (3단계에서 GPU 가 센 개수로 바꿀 수 있는 자리)

    // 6주차 정적: 인자는 같은 GPU 인자 버퍼의 정적 구역, visible 은 정적 구역을 가리키고, 그 안의 칸 번호는 정적 오브젝트 버퍼 기준이다.
    // 셰이더는 그대로(gObjectData[gVisibleObjects[...]]) 두고 slot 12 가 가리키는 버퍼만 바꾼다. 다 그리면 프레임 버퍼로 되돌린다
    // (안 되돌리면 다음 동적 그리기가 정적 버퍼를 읽는다 - 루트 인자는 다시 걸기 전까지 남는다)
    if (hasStatic)
    {
        m_CommandList->SetGraphicsRootShaderResourceView(12, m_StaticObjectBuffer->GetGPUVirtualAddress());
        m_CommandList->ExecuteIndirect(m_InstancedCmdSignature, staticRange.Count,
            pArgBuffer, static_cast<UINT64>(staticRange.First) * sizeof(IndirectDrawArgs),
            nullptr, 0);
        m_CommandList->SetGraphicsRootShaderResourceView(12, m_GameInstance->Get_Current_FrameResource()->Get_ObjectBufferAddress());
    }

    // ExecuteIndirect 가 바꾼 바인딩(VB 슬롯 0, IB, 루트 slot 13)은 호출 뒤 정의되지 않은 상태가 된다.
    // VB/IB 는 다음 오브젝트가 Render 에서 다시 걸고, slot 13 은 여기서 0 으로 되돌린다
    m_CommandList->SetGraphicsRoot32BitConstant(13, 0, 0);
}
