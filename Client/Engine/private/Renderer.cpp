#include "Renderer.h"
#include "RenderObject.h"
#include "GameInstance.h"
#include "FrameResourceMgr.h"
#include "VIBuffer.h"

static int DebugMode = 0;

// Bloom 디버그/조절 (Engine_Config.h BLOOM_THRESHOLD_DEFAULT)
//   위/아래 화살표 : bright pass 임계값 ±0.05
//   B             : 화면 보기 순환 0 = 최종 씬, 1 = bright pass 결과(블러 안 함), 2 = 블러까지 끝난 Bloom
//   PageUp/PageDown : Bloom 강도 ±0.1 (0 이면 Bloom 끔 → on/off 비교 스크린샷용)
//   N             : 톤매핑 모드 순환 0 없음(saturate), 1 Reinhard, 2 ACES
static float BloomThreshold = BLOOM_THRESHOLD_DEFAULT;
static int   BloomDebugView = 0;
static float BloomIntensity = BLOOM_INTENSITY_DEFAULT;
static int   TonemapMode    = TONEMAP_MODE_DEFAULT;

// 렌더 경로 (L 키 순환). Engine_Config.h RENDER_PATH_DEFAULT
//   0 Forward, 1 Deferred (점광원 풀스크린 루프), 2 Deferred (점광원 화면 영역만)
enum RENDER_PATH { RP_FORWARD, RP_DEFERRED_FULLSCREEN, RP_DEFERRED_VOLUME, RP_END };
static int   RenderPath     = RENDER_PATH_DEFAULT;

static const wchar_t* RenderPathNames[RP_END] = { L"Forward", L"Deferred (fullscreen loop)", L"Deferred (light rect)" };

// 창 제목 표시용 (CMainApp::CalculateFrameStats)
const wchar_t* CRenderer::Get_RenderPathName()
{
    return RenderPathNames[RenderPath];
}

// G-Buffer 썸네일 (H 키). Deferred 경로에서만 그린다 (Forward 는 G-Buffer 를 안 채운다)
static bool  ShowGBufferThumbnails = true;
static UINT  s_LastCullCount[2] = {};  // 상태 콘솔용: 지난 프레임 컬링 입력 수 (그림자, 메인)
static UINT  s_LastArgCount = 0;       // 상태 콘솔용: 지난 프레임 간접 인자 수
static bool  ShowCullSpheres = false;  // Z : 컬링 경계 구 보기 (메인 패스 기준, 초록 = 그려짐 / 빨강 = 잘림)
static bool  FreezeCulling = false;    // Q : 컬링 카메라 고정 (고정한 순간의 카메라·그림자 절두체로 계속 컬링 → 카메라를 옮겨 잘린 것을 밖에서 본다)
static _float4x4 FrozenViewProj[2];    // [IPASS_SHADOW], [IPASS_MAIN] 고정한 ViewProj
static bool  GpuCulling = true;        // C : GPU 절두체 컬링 켜기/끄기 (끄면 CS 가 검사 없이 전부 '보임'으로 쓴다. 전/후 측정용)
static bool  HideUI = false;           // F9 : UI(조준선, 체력바, 나침반) 숨기기. 스크린샷·영상 촬영용
static const int GBUFFER_THUMBNAIL_COUNT = 5;   // 알베도, 노멀, 광택, 발광, 깊이

// 이번 프레임 점광원 개수 (Render() 시작에서 CLightMgr 가 FrameResource 버퍼에 올린 수)
static UINT  PointLightCount = 0;

// 상태 콘솔 아래에 게임 쪽이 덧붙이는 줄 (CRenderer::Set_StatusExtraLines)
static std::wstring s_StatusExtraLines;

// [측정] CPU 시간 (GPU 주도 렌더링 전/후 비교, measure-before 브랜치에도 같은 코드)
//   CPU 작업 = 펜스 대기 직후(CGameInstance::Update) ~ Present 직전: 오브젝트 Tick/LateTick + 렌더 명령 기록. 펜스 대기·Present 는 뺀다
//   Render 기록 = CRenderer::Render() 시작 ~ Present 직전,  제출 정리 = Run_Submitters + Build_IndirectDraws (현재 빌드만)
//   상태 콘솔 주기(0.25초) 평균
static LARGE_INTEGER s_QpcFreq = {};
static LARGE_INTEGER s_FrameCpuStart = {};
static double s_SumCpuMs = 0.0, s_SumRenderMs = 0.0, s_SumBuildMs = 0.0;
static UINT   s_TimedFrames = 0;
static double s_AvgCpuMs = 0.0, s_AvgRenderMs = 0.0, s_AvgBuildMs = 0.0;
static std::wstring s_MeasureText;

static double QpcToMs(const LARGE_INTEGER& from, const LARGE_INTEGER& to)
{
    return static_cast<double>(to.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(s_QpcFreq.QuadPart);
}

// PIX 이벤트 (패스별 GPU 시간 측정용). WinPixEventRuntime 없이 커맨드 리스트의 BeginEvent/EndEvent 를 직접 쓴다
// metadata 0 = 유니코드 문자열 (PIX 의 옛 방식 형식). PIX 타임라인에 이름 붙은 구간으로 보인다
static void BeginGpuEvent(ID3D12GraphicsCommandList* pCommandList, const wchar_t* name)
{
    pCommandList->BeginEvent(0, name, static_cast<UINT>((wcslen(name) + 1) * sizeof(wchar_t)));
}
static void EndGpuEvent(ID3D12GraphicsCommandList* pCommandList)
{
    pCommandList->EndEvent();
}
struct CScopedGpuEvent
{
    ID3D12GraphicsCommandList* m_pCommandList;
    CScopedGpuEvent(ID3D12GraphicsCommandList* pCommandList, const wchar_t* name) : m_pCommandList(pCommandList) { BeginGpuEvent(pCommandList, name); }
    ~CScopedGpuEvent() { EndGpuEvent(m_pCommandList); }
};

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

    // 3단계: 메시 공간 경계 구 → 월드 공간 (중심은 월드 행렬로, 반지름은 가장 큰 축 스케일만큼). 모르면 무한대 = 컬링 안 함
    const _float4 localSphere = desc.pLocalSphere ? *desc.pLocalSphere : pMesh->Get_LocalSphere();
    if (localSphere.w < 0.f)
        inst.WorldSphere = _float4(0.f, 0.f, 0.f, FLT_MAX);
    else
    {
        const _matrix World = XMMatrixTranspose(XMLoadFloat4x4(&data.World));      // data.World 는 HLSL 용으로 전치돼 있다
        const _vector vCenter = XMVector3TransformCoord(XMVectorSet(localSphere.x, localSphere.y, localSphere.z, 1.f), World);
        const float fScale = max(XMVectorGetX(XMVector3Length(World.r[0])),
            max(XMVectorGetX(XMVector3Length(World.r[1])), XMVectorGetX(XMVector3Length(World.r[2]))));
        XMStoreFloat4(&inst.WorldSphere, XMVectorSetW(vCenter, localSphere.w * fScale));
    }
    m_SubmittedInstances.push_back(inst);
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

    // 패스 마스크 정렬 순서 = MAIN만(2) → 둘 다(3) → SHADOW만(1).
    // 이렇게 놓으면 같은 그리기 안에서 메인 패스 것(2,3)도, 그림자 패스 것(3,1)도 각각 연속 구간이 된다
    // → 패스마다 ObjectBase + SV_InstanceID 로 읽을 수 있다 (오브젝트 데이터는 한 번만 쓴다)
    auto maskRank = [](_uint mask) { return mask == PASS_MAIN ? 0u : (mask == PASS_ALL ? 1u : 2u); };
    auto sameDraw = [](const SubmittedInstance& a, const SubmittedInstance& b) {
        return a.Pipeline == b.Pipeline && a.VBKey == b.VBKey && a.IBKey == b.IBKey
            && a.StartIndex == b.StartIndex && a.IndexCount == b.IndexCount && a.BaseVertex == b.BaseVertex;
    };
    std::sort(m_SubmittedInstances.begin(), m_SubmittedInstances.end(),
        [&](const SubmittedInstance& a, const SubmittedInstance& b) {
            if (a.Pipeline != b.Pipeline)     return a.Pipeline < b.Pipeline;
            if (a.VBKey != b.VBKey)           return a.VBKey < b.VBKey;
            if (a.IBKey != b.IBKey)           return a.IBKey < b.IBKey;
            if (a.StartIndex != b.StartIndex) return a.StartIndex < b.StartIndex;
            if (a.IndexCount != b.IndexCount) return a.IndexCount < b.IndexCount;
            if (a.BaseVertex != b.BaseVertex) return a.BaseVertex < b.BaseVertex;
            return maskRank(a.PassMask) < maskRank(b.PassMask);
        });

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

    // (2) 인자 템플릿 + 컬링 입력
    //   인자: 같은 그리기 구간 [runStart, i] 마다, 패스별로 그 패스 비트가 있는 인스턴스(연속)를 인자 하나로.
    //         InstanceCount 는 0 으로 두고 컬링 CS 가 보이는 것만 세어 채운다 (C 키로 컬링을 꺼도 CS 는 돈다: 검사만 건너뛰고 전부 '보임')
    //   ObjectBase = 이 인자가 쓰는 visible 버퍼 구간의 시작 = 패스 p 구간(p * MAX_OBJECT_DATA) + 그 인스턴스들의 오브젝트 칸.
    //         인스턴스 수만큼 칸이 예약돼 있으니 보이는 것을 앞에서부터 채우면 된다 (VS: gObjectData[gVisibleObjects[ObjectBase + SV_InstanceID]])
    struct ARG_SOURCE { size_t First; size_t Count; };     // 인자 하나가 맡는 인스턴스 (정렬된 배열 안의 연속 구간)
    vector<IndirectDrawArgs> args[IPASS_END][IP_END];
    vector<ARG_SOURCE> sources[IPASS_END][IP_END];
    const _uint passBits[IPASS_END] = { PASS_SHADOW, PASS_MAIN };
    size_t runStart = 0;
    for (size_t i = 0; i < m_SubmittedInstances.size(); ++i)
    {
        const bool runEnds = (i + 1 == m_SubmittedInstances.size()) || !sameDraw(m_SubmittedInstances[i + 1], m_SubmittedInstances[i]);
        if (!runEnds)
            continue;

        const SubmittedInstance& head = m_SubmittedInstances[runStart];     // 같은 구간은 GPU 버퍼·구간이 같으니 아무 원소의 것이나 써도 된다
        for (int p = 0; p < IPASS_END; ++p)
        {
            size_t first = SIZE_MAX, count = 0;
            for (size_t k = runStart; k <= i; ++k)
            {
                if ((m_SubmittedInstances[k].PassMask & passBits[p]) == 0)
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
            arg.ObjectBase = static_cast<UINT>(p * MAX_OBJECT_DATA + objectBase + first);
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
                    if ((m_SubmittedInstances[k].PassMask & passBits[p]) == 0)
                        continue;       // 마스크 정렬 덕에 구간 안에는 이 패스 것만 있지만, 혹시 모를 경우를 위해 건너뛴다
                    CullInstance ci{};
                    ci.WorldSphere = m_SubmittedInstances[k].WorldSphere;
                    ci.ObjectIndex = static_cast<UINT>(objectBase + k);
                    ci.ArgIndex = static_cast<UINT>(argCursor + a);
                    ci.VisibleBase = list[a].ObjectBase;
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
    s_LastCullCount[0] = m_CullRanges[IPASS_SHADOW].Count;
    s_LastCullCount[1] = m_CullRanges[IPASS_MAIN].Count;
    s_LastArgCount = m_ArgTotal.Count;
    m_SubmittedInstances.clear();
}

// 3단계: 템플릿(업로드) → GPU 인자 버퍼(Default) 복사, 패스마다 컬링 CS, 배리어.
// 버퍼는 ExecuteCommandLists 가 끝나면 COMMON 으로 돌아가므로(buffer state decay) 매 프레임 COMMON 에서 시작한다
void CRenderer::Dispatch_Culling()
{
    if (m_ArgTotal.First < 0 || m_ArgTotal.Count == 0)
        return;

    CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();
    ID3D12Resource* pArgs = pFrameResource->Get_GpuArgBuffer();
    ID3D12Resource* pVisible = pFrameResource->Get_VisibleBuffer();
    ID3D12Resource* pFlags = pFrameResource->Get_CullFlagBuffer();         // 인스턴스별 결과 (Z 키 디버그 보기)
    const UINT64 argOffset = static_cast<UINT64>(m_ArgTotal.First) * sizeof(IndirectDrawArgs);
    const UINT64 argBytes = static_cast<UINT64>(m_ArgTotal.Count) * sizeof(IndirectDrawArgs);

    BeginGpuEvent(m_CommandList, L"GPU Culling");

    // (1) 템플릿 복사 (InstanceCount 0)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST));
    m_CommandList->CopyBufferRegion(pArgs, argOffset, pFrameResource->m_IndirectArgBuffer->Resource(), argOffset, argBytes);

    // (2) 컬링: 인자 InstanceCount 에 InterlockedAdd, 보이는 오브젝트 칸을 visible 에
    D3D12_RESOURCE_BARRIER toUav[3] = {
        CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        CD3DX12_RESOURCE_BARRIER::Transition(pVisible, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        CD3DX12_RESOURCE_BARRIER::Transition(pFlags, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS) };
    m_CommandList->ResourceBarrier(3, toUav);

    {
        m_CommandList->SetComputeRootSignature(m_GameInstance->GetRootSignature("CullRS"));
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CullPSO"));
        m_CommandList->SetComputeRootShaderResourceView(1, pFrameResource->m_CullInstanceBuffer->Resource()->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(2, pArgs->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(3, pVisible->GetGPUVirtualAddress());
        m_CommandList->SetComputeRootUnorderedAccessView(4, pFlags->GetGPUVirtualAddress());

        const bool isCameraValid = m_GameInstance->Is_CameraValid();
        for (int p = 0; p < IPASS_END; ++p)
        {
            if (m_CullRanges[p].Count == 0)
                continue;

            // 평면 6개 (Gribb-Hartmann, 행 벡터 v * M): 열 4 ± 열 1/2, 열 3(near, D3D z >= 0), 열 4 - 열 3. 안쪽이 + 가 되게 정규화
            struct CULL_CONSTANTS { _float4 Planes[6]; UINT First, Count, Enabled, Pad; } cc{};
            _matrix VP = (p == IPASS_SHADOW) ? m_GameInstance->Get_ShadowViewProj() : m_GameInstance->Get_CameraViewProj();
            if (FreezeCulling)
                VP = XMLoadFloat4x4(&FrozenViewProj[p]);    // Q 키: 고정한 절두체로 컬링
            const _matrix T = XMMatrixTranspose(VP);    // T.r[j] = VP 의 j 번째 열
            const _vector planes[6] = { T.r[3] + T.r[0], T.r[3] - T.r[0], T.r[3] + T.r[1], T.r[3] - T.r[1], T.r[2], T.r[3] - T.r[2] };
            for (int k = 0; k < 6; ++k)
                XMStoreFloat4(&cc.Planes[k], XMPlaneNormalize(planes[k]));
            cc.First = static_cast<UINT>(m_CullRanges[p].First);
            cc.Count = m_CullRanges[p].Count;
            cc.Enabled = (isCameraValid && GpuCulling) ? 1u : 0u;  // 카메라가 아직 없으면 행렬이 비어 있다 → 전부 보이게. C 키로 끄면 비교 측정용

            m_CommandList->SetComputeRoot32BitConstants(0, sizeof(CULL_CONSTANTS) / 4, &cc, 0);
            m_CommandList->Dispatch((cc.Count + 63) / 64, 1, 1);      // Cull.hlsl numthreads(64, 1, 1)
        }
    }

    // (3) 그리기 쪽 상태로. 두 디스패치는 서로 다른 칸만 쓰므로 그 사이 UAV 배리어는 필요 없다
    D3D12_RESOURCE_BARRIER toRead[3] = {
        CD3DX12_RESOURCE_BARRIER::Transition(pArgs, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
        CD3DX12_RESOURCE_BARRIER::Transition(pVisible, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        CD3DX12_RESOURCE_BARRIER::Transition(pFlags, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) };
    m_CommandList->ResourceBarrier(3, toRead);

    EndGpuEvent(m_CommandList);
}

// 3단계 디버그 보기: 메인 패스 컬링 입력의 경계 구(초록 = 그려짐, 빨강 = 잘림)와 고정한 컬링 절두체(노랑)를 HDR RT 에 선으로.
// 씬을 다 그린 뒤, 포스트프로세스 전에 부른다 (Bloom·톤매핑을 같이 탄다). 깊이 테스트는 켜고 쓰기는 끔
void CRenderer::Render_CullDebug()
{
    const bool drawSpheres = ShowCullSpheres && m_CullRanges[IPASS_MAIN].Count > 0;
    const bool drawFrustum = ShowCullSpheres && FreezeCulling;
    if (!drawSpheres && !drawFrustum)
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"Cull Debug (spheres)");
    CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();

    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = m_GameInstance->m_HDRTarget->Get_RTV();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, &dsv);

    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("CullDebugRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CullDebugPSO"));
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    m_CommandList->SetGraphicsRootShaderResourceView(1, pFrameResource->m_CullInstanceBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootShaderResourceView(2, pFrameResource->Get_CullFlagBuffer()->GetGPUVirtualAddress());

    struct CULL_DEBUG_CONSTANTS { _float4x4 ViewProj; _float4x4 FrozenInvViewProj; UINT First, Count, Mode, Pad; } dc{};
    XMStoreFloat4x4(&dc.ViewProj, XMMatrixTranspose(m_GameInstance->Get_CameraViewProj()));
    const _matrix frozen = XMLoadFloat4x4(&FrozenViewProj[IPASS_MAIN]);
    XMStoreFloat4x4(&dc.FrozenInvViewProj, XMMatrixTranspose(XMMatrixInverse(nullptr, frozen)));
    dc.First = static_cast<UINT>(m_CullRanges[IPASS_MAIN].First);
    dc.Count = m_CullRanges[IPASS_MAIN].Count;

    if (drawSpheres)
    {
        dc.Mode = 0;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &dc, 0);
        m_CommandList->DrawInstanced(3 * 32 * 2, dc.Count, 0, 0);     // 원 3개 x 선분 32개 x 정점 2개, 인스턴스 = 구
    }
    if (drawFrustum)
    {
        dc.Mode = 1;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &dc, 0);
        m_CommandList->DrawInstanced(12 * 2, 1, 0, 0);                // 모서리 12개
    }

    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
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
    LARGE_INTEGER buildBegin, buildEnd;
    QueryPerformanceCounter(&buildBegin);       // [측정] 제출 정리 시간
    Run_Submitters();           // RG_SUBMIT (지형): 카메라·그림자 행렬이 다 정해진 지금 컬링해서 제출
    Build_IndirectDraws();      // 오브젝트들이 제출한 인스턴스 → 오브젝트 버퍼 + 인자 템플릿 + 컬링 입력 (그림자/메인 패스가 같이 쓴다)
    QueryPerformanceCounter(&buildEnd);
    if (s_QpcFreq.QuadPart != 0)
        s_SumBuildMs += QpcToMs(buildBegin, buildEnd);

#pragma region ShadowPass
    m_GameInstance->Reset_CommandList_and_Allocator(m_GameInstance->GetPSO("ShadowPSO"));
    Dispatch_Culling();         // 3단계: 그래픽 패스보다 먼저 GPU 가 보이는 인스턴스만 인자 버퍼에 남긴다 (PSO 는 바로 아래서 다시 건다)
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowPSO"));
    BeginGpuEvent(m_CommandList, L"Shadow");
    m_GameInstance->Set_DescriptorHeap();
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DefaultRS"));
    m_GameInstance->Set_CurrentFramePBMats(1);
    m_CommandList->SetGraphicsRootDescriptorTable(5, m_GameInstance->Get_TextureTableGpuHandle());	// gTextureMaps[0] = 힙 SRV_ENGINE_RESERVED 칸
    //m_GameInstance->Set_ViewPort_and_ScissorRect();
    m_CommandList->RSSetViewports(1, &m_GameInstance->m_ShadowMap->mViewport);
    m_CommandList->RSSetScissorRects(1, &m_GameInstance->m_ShadowMap->mScissorRect);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_GameInstance->m_ShadowMap->m_Resource,
        D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_CommandList->ClearDepthStencilView(m_GameInstance->m_ShadowMap->mhCpuDsv,
        D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);
    m_CommandList->OMSetRenderTargets(0, nullptr, false, &m_GameInstance->m_ShadowMap->mhCpuDsv);
    // slot 10 본 팔레트: 캐릭터가 Render() 에서 자기 구간 주소로 바꿔 건다. 여기서는 비어 있지 않게 버퍼 시작만 걸어 둔다
    m_CommandList->SetGraphicsRootShaderResourceView(10, m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0));
    Bind_TrackRig();
    Bind_ObjectBuffer();
    m_GameInstance->Set_ShadowPass(true);
    Render_NonBlend();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowSkinnedPSO"));   // 스키닝 캐릭터도 그림자를 드리운다
    Render_Skinned();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowInstancedPSO")); // 오브젝트 버퍼 + ExecuteIndirect (나무, 탱크, 지형)
    Render_Instanced(IP_DEFAULT, IPASS_SHADOW);
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ShadowInstancedSkinnedPSO")); // 캐릭터
    Render_Instanced(IP_SKINNED, IPASS_SHADOW);
    m_GameInstance->Set_ShadowPass(false);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(m_GameInstance->m_ShadowMap->m_Resource,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_GENERIC_READ));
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

    BeginGpuEvent(m_CommandList, L"PostProcess (Bloom + Tonemap)");

    // 2) HDR RT 를 다 그렸으니 셰이더가 읽을 수 있는 상태로 (RENDER_TARGET → PIXEL_SHADER_RESOURCE)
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

    // 3) 백버퍼로 전환 (PRESENT → RENDER_TARGET, 클리어, 백버퍼 + 메인 DSV 바인딩)
    //    복사 패스가 화면 전체를 덮으므로 백버퍼 클리어는 사실상 필요 없지만 기존 함수를 그대로 쓴다
    //    깊이는 지우지 않는다: G-Buffer 썸네일이 이번 프레임 깊이를 읽는다 (이 뒤 패스는 전부 깊이 테스트를 안 한다)
    m_GameInstance->Set_BackBuffer_and_DSV(false);

    // 4) 최종 합성: HDR + Bloom → 노출 → 톤매핑 → 백버퍼 (R8G8B8A8_UNORM, 0~1)
    //    HDR(R16G16B16A16_FLOAT)과 백버퍼는 포맷이 달라 CopyResource 를 못 쓴다 → 셰이더로 그린다
    //    Set_BackBuffer_and_DSV 가 뷰포트를 화면 크기로 되돌려 둔 상태
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("PostProcessRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(0, pHDR->Get_SRV());       // t0 씬
    m_CommandList->SetGraphicsRootDescriptorTable(2, pBloomA->Get_SRV());    // t1 Bloom (절반 해상도, 선형 샘플로 늘림)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (BloomDebugView == 0)
    {
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CompositePSO"));
        const float compositeParams[4] = { BloomIntensity, TONEMAP_EXPOSURE, static_cast<float>(TonemapMode), 0.f };
        m_CommandList->SetGraphicsRoot32BitConstants(1, 4, compositeParams, 0);
    }
    else
    {
        // B 키 디버그 보기: Bloom A 를 톤매핑 없이 그대로 화면 크기로 늘려 그린다
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CopyToBackBufferPSO"));
        m_CommandList->SetGraphicsRootDescriptorTable(0, pBloomA->Get_SRV());
    }
    m_CommandList->DrawInstanced(3, 1, 0, 0);
    EndGpuEvent(m_CommandList);

    // 4-1) G-Buffer 썸네일 (H 키, Deferred 경로만)
    if (ShowGBufferThumbnails && RenderPath != RP_FORWARD)
        Render_GBufferThumbnails();

    // 5) UI 는 톤매핑 영향을 받지 않게 백버퍼에 직접 그린다
    //    루트시그니처를 바꾸면 이전 바인딩이 전부 무효가 되므로 DefaultRS 를 다시 바인딩한다
    Bind_DefaultRS_for_MainPass();
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("UIPSO"));
    Render_UI();
    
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

// 디버그/조절 키. 프레임마다 Render() 시작에서 한 번
void CRenderer::Handle_DebugKeys()
{
    // L : 렌더 경로 순환 Forward → Deferred(풀스크린) → Deferred(조명 영역)
    if (m_GameInstance->Key_Down('L'))
    {
        RenderPath = (RenderPath + 1) % RP_END;
        static const wchar_t* names[RP_END] = { L"Forward", L"Deferred (point lights: fullscreen loop)", L"Deferred (point lights: screen rect per light)" };
        wchar_t msg[96];
        swprintf_s(msg, L"[Render] %s, point lights = %u\n", names[RenderPath], m_GameInstance->Get_PointLightCount());
        OutputDebugStringW(msg);
    }
    const bool UseDeferred = (RenderPath != RP_FORWARD);

    // H : G-Buffer 썸네일 켜기/끄기
    if (m_GameInstance->Key_Down('Z'))
        ShowCullSpheres = !ShowCullSpheres;
    if (m_GameInstance->Key_Down('Q'))
    {
        FreezeCulling = !FreezeCulling;
        if (FreezeCulling)
        {
            XMStoreFloat4x4(&FrozenViewProj[IPASS_SHADOW], m_GameInstance->Get_ShadowViewProj());
            XMStoreFloat4x4(&FrozenViewProj[IPASS_MAIN], m_GameInstance->Get_CameraViewProj());
        }
        OutputDebugStringW(FreezeCulling ? L"[Renderer] culling camera FROZEN\n" : L"[Renderer] culling camera follows\n");
    }
    if (m_GameInstance->Key_Down('C'))
    {
        GpuCulling = !GpuCulling;
        OutputDebugStringW(GpuCulling ? L"[Renderer] GPU culling ON\n" : L"[Renderer] GPU culling OFF\n");
    }
    if (m_GameInstance->Key_Down('H'))
        ShowGBufferThumbnails = !ShowGBufferThumbnails;

    if (m_GameInstance->Key_Down(VK_F9))
        HideUI = !HideUI;

    // 오른쪽 화살표 : 디버그 보기 순환
    //   Forward  0 조명, 1 노멀, 2 그림자
    //   Deferred 0 조명, 1 노멀, 2 그림자, 3 알베도, 4 광택(shininess), 5 발광, 6 깊이  (G-Buffer 시각화)
    const int maxDebugMode = UseDeferred ? 6 : 2;
    if (m_GameInstance->Key_Down(VK_RIGHT))
    {
        DebugMode += 1;
        if (DebugMode > maxDebugMode)
            DebugMode = 0;
        static const wchar_t* names[7] = { L"lit", L"normal", L"shadow", L"albedo", L"shininess", L"emissive", L"depth" };
        wchar_t msg[64];
        swprintf_s(msg, L"[Debug] view %d = %s\n", DebugMode, names[DebugMode]);
        OutputDebugStringW(msg);
    }
    if (DebugMode > maxDebugMode)   // Deferred 에서 3 이상 보다가 Forward 로 바꾼 경우
        DebugMode = 0;

    if (m_GameInstance->Key_Down('B'))
        BloomDebugView = (BloomDebugView + 1) % 3;
    if (m_GameInstance->Key_Down(VK_UP) || m_GameInstance->Key_Down(VK_DOWN))
    {
        BloomThreshold += m_GameInstance->Key_Down(VK_UP) ? 0.05f : -0.05f;
        if (BloomThreshold < 0.0f)
            BloomThreshold = 0.0f;
        wchar_t msg[64];
        swprintf_s(msg, L"[Bloom] threshold = %.2f\n", BloomThreshold);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down(VK_PRIOR) || m_GameInstance->Key_Down(VK_NEXT))
    {
        BloomIntensity += m_GameInstance->Key_Down(VK_PRIOR) ? 0.1f : -0.1f;
        if (BloomIntensity < 0.0f)
            BloomIntensity = 0.0f;
        wchar_t msg[64];
        swprintf_s(msg, L"[Bloom] intensity = %.1f\n", BloomIntensity);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down('N'))
    {
        TonemapMode = (TonemapMode + 1) % 3;
        static const wchar_t* names[3] = { L"none (saturate)", L"Reinhard", L"ACES" };
        wchar_t msg[64];
        swprintf_s(msg, L"[Tonemap] %s\n", names[TonemapMode]);
        OutputDebugStringW(msg);
    }
}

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

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("EffectPSO"));
    Render_Blend();

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BulletPathPSO"));
    Render_BulletPath();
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
    EndGpuEvent(m_CommandList);

    // (2) 라이팅 패스 -----------------------------------------------------------
    // G-Buffer 와 깊이를 셰이더가 읽을 수 있게. 깊이는 DSV 로 묶은 채로 SRV 로 읽을 수 없어서 출력은 HDR RT 하나만 묶는다
    for (int i = 0; i < GBUFFER_COUNT; ++i)
        ppGBuffer[i]->Transition(m_CommandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));

    BeginGpuEvent(m_CommandList, L"Deferred Lighting (directional)");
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

    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));

    // (3) Forward: 스카이 + 반투명 ----------------------------------------------
    CScopedGpuEvent gpuEvent(m_CommandList, L"Sky + Transparent (forward)");
    // 기하 패스가 남긴 깊이를 그대로 쓴다 → 스카이(LESS_EQUAL, 깊이 1)는 아무것도 안 그려진 픽셀에만, 반투명은 불투명 물체 뒤에서 가려진다
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, &dsv);
    Bind_DefaultRS_for_MainPass();          // 라이팅 RS 로 바꿨으니 DefaultRS 바인딩을 다시

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("SkyPSO"));
    Render_Priority();

    if (DebugMode == 0)     // G-Buffer 시각화 중에는 반투명을 빼서 G-Buffer 만 보이게
    {
        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("EffectPSO"));
        Render_Blend();

        m_CommandList->SetPipelineState(m_GameInstance->GetPSO("BulletPathPSO"));
        Render_BulletPath();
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
}

// G-Buffer 썸네일: 백버퍼 왼쪽 위에 알베도 | 노멀 | 광택 | 발광 | 깊이 를 화면 1/8 크기로 차례대로
// 썸네일마다 뷰포트를 바꿔 풀스크린 삼각형을 그린다 → 같은 셰이더가 뷰포트 크기에 맞춰 줄어든 G-Buffer 를 그린다
void CRenderer::Render_GBufferThumbnails()
{
    CScopedGpuEvent gpuEvent(m_CommandList, L"G-Buffer Thumbnails");

    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    D3D12_CPU_DESCRIPTOR_HANDLE backBuffer = m_GameInstance->CurrentBackBufferView();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();

    // 깊이를 SRV 로 읽어야 해서 DSV 를 잠깐 풀고 상태를 바꾼다 (G-Buffer 4장은 라이팅 패스 뒤 PIXEL_SHADER_RESOURCE 그대로)
    m_CommandList->OMSetRenderTargets(1, &backBuffer, TRUE, nullptr);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferThumbnailPSO"));
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DeferredLightingRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(0, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_GBUFFER0));
    m_GameInstance->Set_CurrentFramePBMats(0);      // PassCB (깊이 보기에 gInvProj 를 쓴다)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const float screenW = static_cast<float>(m_GameInstance->Get_ClientWidth());
    const float screenH = static_cast<float>(m_GameInstance->Get_ClientHeight());
    const float thumbW = screenW / 8.f;
    const float thumbH = screenH / 8.f;
    const float margin = 8.f;

    for (int i = 0; i < GBUFFER_THUMBNAIL_COUNT; ++i)
    {
        D3D12_VIEWPORT viewport = { margin + i * (thumbW + margin), margin, thumbW, thumbH, 0.f, 1.f };
        D3D12_RECT scissor = { static_cast<LONG>(viewport.TopLeftX), static_cast<LONG>(viewport.TopLeftY),
                               static_cast<LONG>(viewport.TopLeftX + thumbW), static_cast<LONG>(viewport.TopLeftY + thumbH) };
        m_CommandList->RSSetViewports(1, &viewport);
        m_CommandList->RSSetScissorRects(1, &scissor);
        m_CommandList->SetGraphicsRoot32BitConstant(5, i, 0);     // b2 = 몇 번째 G-Buffer 를 보여 줄지
        m_CommandList->DrawInstanced(3, 1, 0, 0);
    }

    // 원래대로: 깊이 DEPTH_WRITE, 백버퍼 + DSV, 화면 전체 뷰포트 (UI 가 이어서 그린다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_CommandList->OMSetRenderTargets(1, &backBuffer, TRUE, &dsv);
    m_GameInstance->Set_ViewPort_and_ScissorRect();
}

// 상태 콘솔: 처음 부를 때 콘솔 창을 만들고, 0.25초마다 맨 위부터 다시 쓴다
// 창 제목은 1초마다라 느리고 길이도 모자라서 따로 둔다. OutputDebugString 로그는 그대로 남긴다
void CRenderer::Update_StatusConsole()
{
    static LARGE_INTEGER freq = {};
    static LARGE_INTEGER lastPrint = {};
    static int frameCount = 0;
    static HANDLE hConsole = nullptr;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);

    if (freq.QuadPart == 0)
    {
        QueryPerformanceFrequency(&freq);
        lastPrint = now;

        HWND prevForeground = GetForegroundWindow();
        if (GetConsoleWindow() == nullptr)
            AllocConsole();
        SetConsoleTitleW(L"Tank Renderer Status");
        // 콘솔 창의 X 를 누르면 게임 프로세스까지 같이 종료되므로 닫기 버튼을 없앤다
        if (HWND hConsoleWnd = GetConsoleWindow())
        {
            if (HMENU hMenu = GetSystemMenu(hConsoleWnd, FALSE))
                DeleteMenu(hMenu, SC_CLOSE, MF_BYCOMMAND);
        }
        if (prevForeground)
            SetForegroundWindow(prevForeground);   // 콘솔이 포커스를 가져가지 않게 게임 창으로 되돌린다

        hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
        CONSOLE_CURSOR_INFO cursorInfo = { 1, FALSE };
        SetConsoleCursorInfo(hConsole, &cursorInfo);
    }

    ++frameCount;
    const double elapsed = static_cast<double>(now.QuadPart - lastPrint.QuadPart) / static_cast<double>(freq.QuadPart);
    if (elapsed < 0.25 || hConsole == nullptr || hConsole == INVALID_HANDLE_VALUE)
        return;

    const double msPerFrame = elapsed * 1000.0 / frameCount;
    frameCount = 0;
    lastPrint = now;

    if (s_TimedFrames > 0)      // [측정] 평균 내고 다시 모은다
    {
        s_AvgCpuMs = s_SumCpuMs / s_TimedFrames;
        s_AvgRenderMs = s_SumRenderMs / s_TimedFrames;
        s_AvgBuildMs = s_SumBuildMs / s_TimedFrames;
        s_SumCpuMs = s_SumRenderMs = s_SumBuildMs = 0.0;
        s_TimedFrames = 0;
    }

    static const wchar_t* pathNames[RP_END] = { L"Forward", L"Deferred (풀스크린 루프: 모든 픽셀이 모든 점광원)", L"Deferred (조명 영역: 점광원마다 화면 사각형)" };
    static const wchar_t* debugNames[7] = { L"0 조명 결과", L"1 노멀", L"2 그림자", L"3 알베도", L"4 광택", L"5 발광", L"6 깊이" };
    static const wchar_t* bloomViewNames[3] = { L"최종 화면", L"bright pass 결과", L"블러 결과" };
    static const wchar_t* tonemapNames[3] = { L"없음 (saturate)", L"Reinhard", L"ACES" };

    const UINT totalLights = m_GameInstance->Get_PointLightCount();
    const UINT testLights = m_GameInstance->Get_PointLightGroupCount(1);

    // Bloom 강도: 0.1 단위 한 칸 = '#', 최대 20칸
    int bloomSteps = static_cast<int>(BloomIntensity * 10.f + 0.5f);
    std::wstring bloomBar;
    for (int i = 0; i < 20; ++i)
        bloomBar += (i < bloomSteps) ? L'#' : L'-';

    wchar_t lines[20][160];
    int n = 0;
    swprintf_s(lines[n++], L" 탱크 렌더러 상태 (0.25초마다 갱신)");
    swprintf_s(lines[n++], L" ------------------------------------------------------------------");
    swprintf_s(lines[n++], L" 렌더 경로       [L]          : %s", pathNames[RenderPath]);
    swprintf_s(lines[n++], L" 점광원          [P]          : %u개  (테스트 %u + 발사/폭발 %u)", totalLights, testLights, totalLights - testLights);
    swprintf_s(lines[n++], L" Bloom 강도      [PgUp/PgDn]  : %.1f  [%s] %s", BloomIntensity, bloomBar.c_str(), BloomIntensity <= 0.f ? L"(꺼짐)" : L"");
    swprintf_s(lines[n++], L" Bloom 임계값    [위/아래]    : %.2f", BloomThreshold);
    swprintf_s(lines[n++], L" 톤매핑          [N]          : %s", tonemapNames[TonemapMode]);
    swprintf_s(lines[n++], L" 화면 보기       [오른쪽]     : %s", debugNames[DebugMode]);
    swprintf_s(lines[n++], L" Bloom 보기      [B]          : %s", bloomViewNames[BloomDebugView]);
    swprintf_s(lines[n++], L" G-Buffer 썸네일 [H]          : %s", ShowGBufferThumbnails ? (RenderPath != RP_FORWARD ? L"켬 (알베도 | 노멀 | 광택 | 발광 | 깊이)" : L"켬 (Forward 에서는 안 보임)") : L"끔");
    swprintf_s(lines[n++], L" GPU 컬링        [C]          : %s  (검사 그림자 %u + 메인 %u 인스턴스, 간접 인자 %u개)", GpuCulling ? L"켬" : L"끔 (전부 그림)", s_LastCullCount[0], s_LastCullCount[1], s_LastArgCount);
    swprintf_s(lines[n++], L" 경계 구 보기    [Z] / 고정 [Q] : %s / %s", ShowCullSpheres ? L"켬 (초록 그려짐, 빨강 잘림)" : L"끔", FreezeCulling ? L"컬링 카메라 고정 (노란 절두체)" : L"카메라 따라감");
    swprintf_s(lines[n++], L" [측정] CPU 작업              : %.3f ms  (Render 기록 %.3f, 제출 정리 %.3f ms)", s_AvgCpuMs, s_AvgRenderMs, s_AvgBuildMs);
    if (!s_MeasureText.empty())
        swprintf_s(lines[n++], L" [측정] %s", s_MeasureText.c_str());
    swprintf_s(lines[n++], L" 프레임                       : %.2f ms  (%.0f fps, CPU+GPU 합. 경로별 GPU 시간은 PIX 로)", msPerFrame, 1000.0 / msPerFrame);

    std::vector<std::wstring> allLines(lines, lines + n);

    // 게임 쪽이 넣은 추가 줄 (스키닝 캐릭터의 애니메이션 상태 등). '\n' 으로 나눈다
    if (!s_StatusExtraLines.empty())
    {
        allLines.push_back(L" ------------------------------------------------------------------");
        size_t start = 0;
        while (start <= s_StatusExtraLines.size())
        {
            const size_t end = s_StatusExtraLines.find(L'\n', start);
            allLines.push_back(s_StatusExtraLines.substr(start, (end == std::wstring::npos ? s_StatusExtraLines.size() : end) - start));
            if (end == std::wstring::npos)
                break;
            start = end + 1;
        }
    }

    // 줄 수가 줄었으면 지난번에 쓴 아래쪽 줄을 빈 줄로 덮는다
    static size_t lastLineCount = 0;
    const size_t lineCount = allLines.size();
    while (allLines.size() < lastLineCount)
        allLines.push_back(L"");
    lastLineCount = lineCount;

    COORD origin = { 0, 0 };
    SetConsoleCursorPosition(hConsole, origin);
    for (const std::wstring& text : allLines)
    {
        // 이전 줄이 더 길었을 때 남는 글자를 지우도록 뒤를 공백으로 채운다 (한글은 2칸이라 넉넉하게)
        std::wstring line = text;
        line.append(110 > line.size() ? 110 - line.size() : 0, L' ');
        line += L'\n';
        DWORD written = 0;
        WriteConsoleW(hConsole, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

void CRenderer::Set_StatusExtraLines(const wstring& lines)
{
    s_StatusExtraLines = lines;
}

void CRenderer::Set_StatusMeasureText(const wstring& text)
{
    s_MeasureText = text;
}

void CRenderer::Mark_FrameCpuStart()
{
    if (s_QpcFreq.QuadPart == 0)
        QueryPerformanceFrequency(&s_QpcFreq);
    QueryPerformanceCounter(&s_FrameCpuStart);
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
    if (range.First < 0 || range.Count == 0)
        return;

    // 스키닝: 셰이더가 gBonePalette[ExtraIndex + 뼈 번호] 로 읽으므로 slot 10 에 팔레트 버퍼 시작을 건다
    if (ePipeline == IP_SKINNED)
        m_CommandList->SetGraphicsRootShaderResourceView(10, m_GameInstance->Get_Current_FrameResource()->Get_BonePaletteAddress(0));

    // 토폴로지는 시그니처로 바꿀 수 없어서 직접 건다 (VBV / IBV 는 인자마다 시그니처가 건다)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D12Resource* pArgBuffer = m_GameInstance->Get_Current_FrameResource()->Get_GpuArgBuffer();     // 3단계: 컬링 CS 가 InstanceCount 를 채운 Default 힙 버퍼
    m_CommandList->ExecuteIndirect(m_InstancedCmdSignature, range.Count,
        pArgBuffer, static_cast<UINT64>(range.First) * sizeof(IndirectDrawArgs),
        nullptr, 0);     // 개수 버퍼 없음: 항상 range.Count 개 (3단계에서 GPU 가 센 개수로 바꿀 수 있는 자리)

    // ExecuteIndirect 가 바꾼 바인딩(VB 슬롯 0, IB, 루트 slot 13)은 호출 뒤 정의되지 않은 상태가 된다.
    // VB/IB 는 다음 오브젝트가 Render 에서 다시 걸고, slot 13 은 여기서 0 으로 되돌린다
    m_CommandList->SetGraphicsRoot32BitConstant(13, 0, 0);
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
    for (auto& pGameObject : m_vRenderObjects[RG_UI])
    {
        if (!HideUI)                // 숨겨도 등록 때 AddRef 한 것은 똑같이 놓아야 한다
            pGameObject->Render();

        Safe_Release(pGameObject);
    }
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
    Safe_Release(m_InstancedCmdSignature);
    __super::Free();
}
