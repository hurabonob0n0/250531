#include "Renderer.h"
#include "ShadowMap.h"
#include "RenderObject.h"
#include "GameInstance.h"
#include "FrameResourceMgr.h"
#include "VIBuffer.h"
#include "SmokeFloodFill.h"
#include <DirectXPackedVector.h>

// 9주차: CullInstance.DistanceRange = (최소 거리 half << 16) | 최대 거리 half. 0 = 제한 없음 (Cull.hlsl 이 f16tof32 로 푼다)
static UINT Pack_DistanceRange(float minDistance, float maxDistance)
{
    const UINT lo = (maxDistance > 0.f) ? DirectX::PackedVector::XMConvertFloatToHalf(maxDistance) : 0u;
    const UINT hi = (minDistance > 0.f) ? DirectX::PackedVector::XMConvertFloatToHalf(minDistance) : 0u;
    return (hi << 16) | lo;
}

static int DebugMode = 0;

// Bloom 디버그/조절 (Engine_Config.h BLOOM_THRESHOLD_DEFAULT)
//   위/아래 화살표 : bright pass 임계값 ±0.05
//   B             : 화면 보기 순환 0 = 최종 씬, 1 = bright pass 결과(블러 안 함), 2 = 블러까지 끝난 Bloom
//   PageUp/PageDown : Bloom 강도 ±0.1 (0 이면 Bloom 끔 → on/off 비교 스크린샷용)
//   N             : 톤매핑 모드 순환 0 없음(saturate), 1 Reinhard, 2 ACES
//   F4            : Bloom 방식 0 = 2주차 PS (절반 해상도 블러 3회), 1 = 8주차 Compute 다운샘플 체인
static float BloomThreshold = BLOOM_THRESHOLD_DEFAULT;
static int   BloomDebugView = 0;
static int   BloomMethod    = 1;
static bool  SsaoEnabled    = true;     // 8주차 F1: SSAO 켬/끔 (Deferred 전용)
static bool  HiZEnabled     = true;     // 8주차 Ins: Hi-Z 가림 컬링 켬/끔 (메인 패스만)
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
static _float4x4 FrozenViewProj[CULL_PASS_COUNT];    // 패스별 고정한 ViewProj (8주차: 캐스케이드 3 + 메인)
static bool  GpuCulling = true;        // C : GPU 절두체 컬링 켜기/끄기 (끄면 CS 가 검사 없이 전부 '보임'으로 쓴다. 전/후 측정용)
static bool  HideUI = false;           // F9 : UI(조준선, 체력바, 나침반) 숨기기. 스크린샷·영상 촬영용
static int   SmokeView = 0;            // F6 : 연막 보기 (0 보통, 1 복셀만 = 플러드 필 결과, 2 끔, 3 보통 + 이펙트 가림 끔 = 9주차 수정 전 비교용)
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
static std::wstring s_MeasureText2;     // 6주차: 풀 덤불 수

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

// 3단계 디버그 보기: 메인 패스 컬링 입력의 경계 구(초록 = 그려짐, 빨강 = 잘림)와 고정한 컬링 절두체(노랑)를 HDR RT 에 선으로.
// 씬을 다 그린 뒤, 포스트프로세스 전에 부른다 (Bloom·톤매핑을 같이 탄다). 깊이 테스트는 켜고 쓰기는 끔
void CRenderer::Render_CullDebug()
{
    // 6주차: 정적 오브젝트는 IP_DEFAULT(나무)만 보여 준다. 풀 덤불(수십만 개)까지 그리면 화면이 선으로 덮인다
    const ARG_RANGE& staticTrees = m_StaticCullSubRanges[IPASS_MAIN][IP_DEFAULT];
    const bool drawStaticSpheres = ShowCullSpheres && m_StaticCullBuffer != nullptr && staticTrees.First >= 0 && staticTrees.Count > 0;
    const bool drawSpheres = ShowCullSpheres && (m_CullRanges[IPASS_MAIN].Count > 0 || drawStaticSpheres);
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

    struct CULL_DEBUG_CONSTANTS { _float4x4 ViewProj; _float4x4 FrozenInvViewProj; UINT First, Count, Mode, FlagBase; } dc{};
    XMStoreFloat4x4(&dc.ViewProj, XMMatrixTranspose(m_GameInstance->Get_CameraViewProj()));
    const _matrix frozen = XMLoadFloat4x4(&FrozenViewProj[IPASS_MAIN]);
    XMStoreFloat4x4(&dc.FrozenInvViewProj, XMMatrixTranspose(XMMatrixInverse(nullptr, frozen)));
    dc.First = static_cast<UINT>(m_CullRanges[IPASS_MAIN].First);
    dc.Count = m_CullRanges[IPASS_MAIN].Count;

    if (drawSpheres && dc.Count > 0)
    {
        dc.Mode = 0;
        dc.FlagBase = 0;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &dc, 0);
        m_CommandList->DrawInstanced(3 * 32 * 2, dc.Count, 0, 0);     // 원 3개 x 선분 32개 x 정점 2개, 인스턴스 = 구
    }
    if (drawStaticSpheres)
    {
        // 정적 나무: 입력은 Default 힙 정적 컬링 버퍼, 결과 플래그는 STATIC_FLAG_BASE 부터
        m_CommandList->SetGraphicsRootShaderResourceView(1, m_StaticCullBuffer->GetGPUVirtualAddress());
        CULL_DEBUG_CONSTANTS sc = dc;
        sc.Mode = 0;
        sc.First = static_cast<UINT>(staticTrees.First);
        sc.Count = staticTrees.Count;
        sc.FlagBase = STATIC_FLAG_BASE;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &sc, 0);
        m_CommandList->DrawInstanced(3 * 32 * 2, sc.Count, 0, 0);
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

// 8주차 측정 키 (그림자 해상도 x PCF 크기 표). 커맨드 리스트를 리셋하기 전에 불러야 한다:
// Resize 가 GPU 를 기다린 뒤 그림자맵을 지우고 새로 만드는데, 이미 기록한 커맨드가 옛 자원을 가리키면 안 되니까
void CRenderer::Handle_ShadowKeys()
{
    CShadowMap* pShadow = m_GameInstance->m_ShadowMap;
    if (m_GameInstance->Key_Down(VK_F2))        // F2: 캐스케이드 한 장 크기 1024 → 2048 → 4096 → 1024
    {
        const UINT size = pShadow->Get_Size();
        pShadow->Resize(size >= 4096 ? 1024 : size * 2);
        wchar_t msg[96];
        swprintf_s(msg, L"[Shadow] cascade size %u x %u (x%d)\n", pShadow->Get_Size(), pShadow->Get_Size(), SHADOW_CASCADE_COUNT);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down(VK_F3))        // F3: PCF 1탭 → 3x3 → 5x5 → 7x7 → 1탭
    {
        pShadow->Set_PCFRadius((pShadow->Get_PCFRadius() + 1) % 4);
        wchar_t msg[64];
        swprintf_s(msg, L"[Shadow] PCF %d x %d\n", 2 * pShadow->Get_PCFRadius() + 1, 2 * pShadow->Get_PCFRadius() + 1);
        OutputDebugStringW(msg);
    }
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
            for (int p = IPASS_SHADOW0; p < IPASS_MAIN; ++p)
                XMStoreFloat4x4(&FrozenViewProj[p], m_GameInstance->m_ShadowMap->Get_CascadeViewProj(p - IPASS_SHADOW0));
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
    if (m_GameInstance->Key_Down(VK_F6))
        SmokeView = (SmokeView + 1) % 4;

    if (m_GameInstance->Key_Down(VK_F9))
        HideUI = !HideUI;

    // 오른쪽 화살표 : 디버그 보기 순환
    //   Forward  0 조명, 1 노멀, 2 그림자
    //   Deferred 0 조명, 1 노멀, 2 그림자, 3 알베도, 4 광택(shininess), 5 발광, 6 깊이  (G-Buffer 시각화), 7 CSM 캐스케이드 색, 8 SSAO
    const int maxDebugMode = UseDeferred ? 8 : 2;
    if (m_GameInstance->Key_Down(VK_RIGHT))
    {
        DebugMode += 1;
        if (DebugMode > maxDebugMode)
            DebugMode = 0;
        static const wchar_t* names[9] = { L"lit", L"normal", L"shadow", L"albedo", L"shininess", L"emissive", L"depth", L"cascades", L"ssao" };
        wchar_t msg[64];
        swprintf_s(msg, L"[Debug] view %d = %s\n", DebugMode, names[DebugMode]);
        OutputDebugStringW(msg);
    }
    if (DebugMode > maxDebugMode)   // Deferred 에서 3 이상 보다가 Forward 로 바꾼 경우
        DebugMode = 0;

    if (m_GameInstance->Key_Down('B'))
        BloomDebugView = (BloomDebugView + 1) % 3;
    if (m_GameInstance->Key_Down(VK_INSERT))
    {
        HiZEnabled = !HiZEnabled;
        OutputDebugStringW(HiZEnabled ? L"[Hi-Z] on\n" : L"[Hi-Z] off\n");
    }
    if (m_GameInstance->Key_Down(VK_F1))
    {
        SsaoEnabled = !SsaoEnabled;
        OutputDebugStringW(SsaoEnabled ? L"[SSAO] on\n" : L"[SSAO] off\n");
    }
    if (m_GameInstance->Key_Down(VK_F4))
    {
        BloomMethod = (BloomMethod + 1) % 2;
        OutputDebugStringW(BloomMethod ? L"[Bloom] compute chain\n" : L"[Bloom] pixel shader (week 2)\n");
    }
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
    if (m_GpuTimerSamples > 0)  // 8주차 GPU 타이머 평균
    {
        for (int i = 0; i < GT_END; ++i)
        {
            m_GpuTimerAvgMs[i] = m_GpuTimerSumMs[i] / m_GpuTimerSamples;
            m_GpuTimerSumMs[i] = 0.0;
        }
        m_GpuTimerSamples = 0;
    }

    static const wchar_t* pathNames[RP_END] = { L"Forward", L"Deferred (풀스크린 루프: 모든 픽셀이 모든 점광원)", L"Deferred (조명 영역: 점광원마다 화면 사각형)" };
    static const wchar_t* debugNames[9] = { L"0 조명 결과", L"1 노멀", L"2 그림자", L"3 알베도", L"4 광택", L"5 발광", L"6 깊이", L"7 CSM 캐스케이드 (빨강 0 / 초록 1 / 파랑 2)", L"8 SSAO" };
    static const wchar_t* bloomViewNames[3] = { L"최종 화면", L"bright pass 결과", L"블러 결과" };
    static const wchar_t* tonemapNames[3] = { L"없음 (saturate)", L"Reinhard", L"ACES" };

    const UINT totalLights = m_GameInstance->Get_PointLightCount();
    const UINT testLights = m_GameInstance->Get_PointLightGroupCount(1);

    // Bloom 강도: 0.1 단위 한 칸 = '#', 최대 20칸
    int bloomSteps = static_cast<int>(BloomIntensity * 10.f + 0.5f);
    std::wstring bloomBar;
    for (int i = 0; i < 20; ++i)
        bloomBar += (i < bloomSteps) ? L'#' : L'-';

    wchar_t lines[24][200];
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
    swprintf_s(lines[n++], L" SSAO            [F1]         : %s", !SsaoEnabled ? L"끔"
        : (RenderPath == RP_FORWARD ? L"켬 (Forward 에서는 안 씀: G-Buffer 노멀 필요)" : L"켬 (절반 해상도 Compute, 16점 반구, 반지름 1.2 m, 깊이 보는 블러)"));
    swprintf_s(lines[n++], L" Bloom 방식      [F4]         : %s", BloomMethod
        ? L"Compute 다운샘플 체인 (6단계: 13탭 다운 → groupshared 가우시안 → 텐트 업)"
        : L"PS 절반 해상도 가우시안 x3 (2주차)");
    swprintf_s(lines[n++], L" G-Buffer 썸네일 [H]          : %s", ShowGBufferThumbnails ? (RenderPath != RP_FORWARD ? L"켬 (알베도 | 노멀 | 광택 | 발광 | 깊이)" : L"켬 (Forward 에서는 안 보임)") : L"끔");
    swprintf_s(lines[n++], L" GPU 컬링        [C]          : %s  (검사 그림자 %u + 메인 %u 인스턴스, 간접 인자 %u개)", GpuCulling ? L"켬" : L"끔 (전부 그림)", s_LastCullCount[0], s_LastCullCount[1], s_LastArgCount);
    {
        const UINT dynPass = m_CullStats[0], dynOcc = m_CullStats[1], stPass = m_CullStats[2], stOcc = m_CullStats[3];
        swprintf_s(lines[n++], L" Hi-Z 가림 컬링  [Ins]        : %s  메인 패스 절두체 통과 중 가려짐: 정적 %u / %u (%.0f%%), 동적 %u / %u (%.0f%%)",
            !HiZEnabled ? L"끔" : (m_HiZValid ? L"켬" : L"켬 (피라미드 준비 중)"),
            stOcc, stPass, stPass ? 100.0 * stOcc / stPass : 0.0, dynOcc, dynPass, dynPass ? 100.0 * dynOcc / dynPass : 0.0);
    }
    swprintf_s(lines[n++], L" 정적 (GPU 상주)              : %zu개 등록, 검사 그림자 %u + 메인 %u, 인자 %u개  (풀 눌림 맵 %u x %u)",
        m_StaticInstances.size(), m_StaticCullRanges[IPASS_SHADOW0].Count * SHADOW_CASCADE_COUNT, m_StaticCullRanges[IPASS_MAIN].Count, m_StaticArgCount, m_TrampleWidth, m_TrampleWidth);
    swprintf_s(lines[n++], L" 경계 구 보기    [Z] / 고정 [Q] : %s / %s", ShowCullSpheres ? L"켬 (초록 그려짐, 빨강 잘림)" : L"끔", FreezeCulling ? L"컬링 카메라 고정 (노란 절두체)" : L"카메라 따라감");
    {
        static const wchar_t* smokeViewNames[4] = { L"보통", L"복셀만 (플러드 필 결과, 노이즈 없음)", L"끔", L"보통, 이펙트 가림 끔 (수정 전 비교)" };
        swprintf_s(lines[n++], L" 연막 [E 던지기] / 보기 [F6]   : %u개 / %s  (마지막 플러드 필 %u칸, 흘러내림 %.1f m, CPU %.2f ms)",
            m_SmokeActiveCount, smokeViewNames[SmokeView], m_LastSmokeFilled, m_LastSmokeDrop, m_LastSmokeFillMs);
    }
    {
        const CShadowMap* pShadow = m_GameInstance->m_ShadowMap;
        swprintf_s(lines[n++], L" 그림자 CSM [F2 크기 / F3 PCF] : %u² x %d장, PCF %dx%d | 끝 깊이 %.0f / %.0f / %.0f m | 텍셀 %.1f / %.1f / %.1f cm",
            pShadow->Get_Size(), SHADOW_CASCADE_COUNT, 2 * pShadow->Get_PCFRadius() + 1, 2 * pShadow->Get_PCFRadius() + 1,
            pShadow->Get_CascadeSplit(0), pShadow->Get_CascadeSplit(1), pShadow->Get_CascadeSplit(2),
            pShadow->Get_CascadeTexel(0) * 100.f, pShadow->Get_CascadeTexel(1) * 100.f, pShadow->Get_CascadeTexel(2) * 100.f);
    }
    swprintf_s(lines[n++], L" [측정] CPU 작업              : %.3f ms  (Render 기록 %.3f, 제출 정리 %.3f ms)", s_AvgCpuMs, s_AvgRenderMs, s_AvgBuildMs);
    if (!s_MeasureText.empty())
        swprintf_s(lines[n++], L" [측정] %s", s_MeasureText.c_str());
    if (!s_MeasureText2.empty())
        swprintf_s(lines[n++], L" [측정] %s", s_MeasureText2.c_str());
    swprintf_s(lines[n++], L" 프레임                       : %.2f ms  (%.0f fps)", msPerFrame, 1000.0 / msPerFrame);
    if (m_TimestampHeap != nullptr)
    {
        const double* g = m_GpuTimerAvgMs;
        swprintf_s(lines[n++], L" [GPU ms] 전체 %.2f = 컴퓨트 %.2f | 그림자 %.2f | 씬 %.2f | 라이팅 %.2f | SSAO %.2f",
            g[GT_FRAME], g[GT_COMPUTE], g[GT_SHADOW], g[GT_SCENE], g[GT_LIGHTING], g[GT_SSAO]);
        swprintf_s(lines[n++], L"          스카이·반투명 %.2f (연기 %.2f 포함) | Hi-Z %.2f | 후처리 %.2f (Bloom %.2f) | 썸네일·UI %.2f",
            g[GT_TRANSPARENT], g[GT_SMOKE], g[GT_HIZ], g[GT_POST], g[GT_BLOOM], g[GT_UI]);
    }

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

void CRenderer::Set_StatusMeasureText2(const wstring& text)
{
    s_MeasureText2 = text;
}

void CRenderer::Mark_FrameCpuStart()
{
    if (s_QpcFreq.QuadPart == 0)
        QueryPerformanceFrequency(&s_QpcFreq);
    QueryPerformanceCounter(&s_FrameCpuStart);
}

#pragma region BloomCS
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
#pragma endregion

#pragma region HiZ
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
#pragma endregion

#pragma region DebugLines
// 8주차 디버그 선: 월드 좌표 선분 하나. 이번 프레임에만 그려진다 (Render_DebugLines 가 비운다)
void CRenderer::Add_DebugLine(const _float3& vFrom, const _float3& vTo, const _float4& vColor)
{
    if (m_DebugLines.size() + 2 > MAX_DEBUG_LINE_VERTICES)
        return;
    m_DebugLines.push_back({ vFrom, 0.f, vColor });
    m_DebugLines.push_back({ vTo, 0.f, vColor });
}

// HDR RT 에 깊이 테스트 없이 선을 그린다 (CullDebugRS 재사용: slot 0 = ViewProj, slot 1·2 = 선 정점 버퍼)
// 9주차 전투 이펙트 파티클 --------------------------------------------------------------
// 시계는 연막·풀과 같은 m_GrassTime (게임이 매 프레임 fTimeDelta 만큼 올린다)
void CRenderer::Emit_Particle(const PARTICLE_DESC& desc)
{
    if (desc.Life <= 0.f || desc.Type >= PT_END)
        return;
    if (m_Particles.size() >= MAX_PARTICLES)
    {
        // 꽉 찼으면 다 산 것부터 치운다 (G-Buffer 보기처럼 Render_Particles 가 안 불린 프레임이 길었을 때)
        const float now = m_GrassTime;
        m_Particles.erase(std::remove_if(m_Particles.begin(), m_Particles.end(),
            [now](const PARTICLE& p) { return now - p.SpawnTime - p.Desc.Delay > p.Desc.Life; }), m_Particles.end());
        if (m_Particles.size() >= MAX_PARTICLES)
            return;
    }
    PARTICLE p{ desc, m_GrassTime };
    if (p.Desc.Seed == 0.f)
    {
        m_ParticleSeed = m_ParticleSeed * 1664525u + 1013904223u;      // 모양 노이즈 위치만 다르게 (값은 0~100)
        p.Desc.Seed = static_cast<float>((m_ParticleSeed >> 8) & 0xFFFF) / 655.35f + 0.01f;
    }
    m_Particles.push_back(p);
}

void CRenderer::Render_Particles()
{
    if (m_Particles.empty())
        return;

    // (1) 나이로 지금 상태 계산 + 다 산 것 지우기. 항력 k, 중력 g 일 때
    //     v(t) = (v0 - g/k) e^(-kt) + g/k,   p(t) = p0 + (v0 - g/k)(1 - e^(-kt))/k + (g/k) t   (k = 0 이면 등가속도)
    const float now = m_GrassTime;
    const _float3 eye = m_GameInstance->Get_CameraEye();
    m_ParticleUpload.clear();
    m_ParticleOrder.clear();
    size_t alive = 0;
    for (size_t i = 0; i < m_Particles.size(); ++i)
    {
        const PARTICLE& part = m_Particles[i];
        const PARTICLE_DESC& d = part.Desc;
        const float age = now - part.SpawnTime - d.Delay;
        if (age > d.Life)
            continue;                       // 지움 (아래에서 살아 있는 것만 앞으로 당긴다)
        m_Particles[alive++] = part;
        if (age < 0.f)
            continue;                       // 아직 안 나타남

        const XMVECTOR p0 = XMLoadFloat3(&d.Position);
        const XMVECTOR v0 = XMLoadFloat3(&d.Velocity);
        const XMVECTOR g = XMVectorSet(0.f, -9.8f * d.Gravity, 0.f, 0.f);
        XMVECTOR pos, vel;
        if (d.Drag > 1e-3f)
        {
            const float e = expf(-d.Drag * age);
            const XMVECTOR term = XMVectorScale(g, 1.f / d.Drag);       // 끝 속도 g/k
            const XMVECTOR v0m = XMVectorSubtract(v0, term);
            pos = XMVectorAdd(p0, XMVectorAdd(XMVectorScale(v0m, (1.f - e) / d.Drag), XMVectorScale(term, age)));
            vel = XMVectorAdd(XMVectorScale(v0m, e), term);
        }
        else
        {
            pos = XMVectorAdd(p0, XMVectorAdd(XMVectorScale(v0, age), XMVectorScale(g, 0.5f * age * age)));
            vel = XMVectorAdd(v0, XMVectorScale(g, age));
        }

        const float a01 = age / d.Life;
        const float grow = 1.f - powf(1.f - a01, 2.5f);                // 처음에 빨리 커지고 끝에 천천히
        ParticleGPU gp{};
        XMStoreFloat3(&gp.Position, pos);
        XMStoreFloat3(&gp.Velocity, vel);
        gp.Size = d.Size0 + (d.Size1 - d.Size0) * grow;
        gp.Rotation = d.Rotation + d.Spin * age;
        gp.Color = d.Color;
        gp.Age = a01;
        gp.Type = d.Type;
        gp.Stretch = d.Stretch;
        gp.Seed = d.Seed;

        const float dx = gp.Position.x - eye.x, dy = gp.Position.y - eye.y, dz = gp.Position.z - eye.z;
        m_ParticleOrder.emplace_back(dx * dx + dy * dy + dz * dz, static_cast<_uint>(m_ParticleUpload.size()));
        m_ParticleUpload.push_back(gp);
    }
    m_Particles.resize(alive);
    if (m_ParticleUpload.empty())
        return;

    // (2) 뒤→앞 (반투명끼리 겹칠 때 먼 것부터). 수백 개라 CPU 정렬로 충분하다
    std::sort(m_ParticleOrder.begin(), m_ParticleOrder.end(),
        [](const std::pair<float, _uint>& a, const std::pair<float, _uint>& b) { return a.first > b.first; });
    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    const UINT count = static_cast<UINT>(min(m_ParticleOrder.size(), static_cast<size_t>(MAX_PARTICLES)));
    for (UINT i = 0; i < count; ++i)
        pFrame->m_ParticleBuffer->CopyData(static_cast<int>(i), m_ParticleUpload[m_ParticleOrder[i].second]);

    // (3) 그리기: 깊이는 SRV 로 읽기만 (DSV 없음). PS 가 씬 깊이와 비교해 가리고 가까울수록 옅게(부드러운 파티클)
    CScopedGpuEvent gpuEvent(m_CommandList, L"Combat FX Particles");
    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));

    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    pHDR->Bind_as_Output(m_CommandList);
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("ParticleRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ParticlePSO"));
    m_CommandList->SetGraphicsRootConstantBufferView(0, pFrame->m_PassCB->Resource()->GetGPUVirtualAddress());   // PassCB 0 = 메인 카메라
    m_CommandList->SetGraphicsRootShaderResourceView(1, pFrame->m_ParticleBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootDescriptorTable(2, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_DEPTH));
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_RT));
    m_CommandList->SetGraphicsRootDescriptorTable(4, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_DEPTH));
    struct { UINT SmokeActive; float Time; float Pad0, Pad1; } pc{ (m_SmokeDrawn && SmokeView < 2) ? 1u : 0u, now, 0.f, 0.f };    // F6 3 = 가림 끔 (수정 전 비교)
    m_CommandList->SetGraphicsRoot32BitConstants(5, 4, &pc, 0);
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_CommandList->DrawInstanced(6, count, 0, 0);

    // 되돌리기: 깊이 DEPTH_WRITE, HDR + DSV, DefaultRS (뒤의 디버그 보기·Hi-Z 가 이어서 쓴다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_GameInstance->Set_ViewPort_and_ScissorRect();
    const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, TRUE, &dsv);
    Bind_DefaultRS_for_MainPass();
    static const _uint skyTexIndex = m_GameInstance->Find_Texture("SkyBox");
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_TextureGpuHandle(skyTexIndex));    // RS 를 다시 걸어 slot 3 큐브맵이 풀렸다
}

void CRenderer::Render_DebugLines()
{
    if (m_DebugLines.empty())
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"Debug Lines");
    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    const UINT count = static_cast<UINT>(m_DebugLines.size());
    pFrame->m_DebugLineBuffer->CopyRange(0, m_DebugLines.data(), count);
    m_DebugLines.clear();

    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = m_GameInstance->m_HDRTarget->Get_RTV();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, nullptr);
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("CullDebugRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("DebugLinePSO"));
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);

    const D3D12_GPU_VIRTUAL_ADDRESS lines = pFrame->m_DebugLineBuffer->Resource()->GetGPUVirtualAddress();
    m_CommandList->SetGraphicsRootShaderResourceView(1, lines);
    m_CommandList->SetGraphicsRootShaderResourceView(2, lines);     // 안 읽지만 비워 두지 않는다
    _float4x4 viewProj;
    XMStoreFloat4x4(&viewProj, XMMatrixTranspose(m_GameInstance->Get_CameraViewProj()));
    m_CommandList->SetGraphicsRoot32BitConstants(0, 16, &viewProj, 0);
    m_CommandList->DrawInstanced(count, 1, 0, 0);

    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}
#pragma endregion

#pragma region SSAO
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
#pragma endregion

#pragma region GpuTimer
/*----------------------------------------------------------------------------
	8주차 GPU 타이머: PIX 없이 패스별 GPU 시간을 상태 콘솔에 띄운다 (전/후 비교용)
	- EndQuery(TIMESTAMP) 는 그 지점까지 앞선 GPU 작업이 끝난 시각을 쓴다. 타이머 하나 = 쿼리 2개 (시작, 끝)
	- Present 직전에 이번 프레임 칸의 쿼리를 읽기 전용(READBACK) 버퍼로 Resolve 한다
	- 같은 프레임 리소스를 다시 쓸 때는 BeginFrame 이 펜스로 기다려 둔 뒤라 그 칸의 결과가 이미 다 써져 있다
	  → Map 해도 GPU 를 기다리지 않는다 (결과는 3프레임 늦다)
----------------------------------------------------------------------------*/
void CRenderer::Create_GpuTimers()
{
    const UINT queryCount = g_NumFrameResources * GT_END * 2;

    D3D12_QUERY_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heapDesc.Count = queryCount;
    if (FAILED(m_Device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_TimestampHeap))))
    {
        m_TimestampHeap = nullptr;
        return;
    }

    const CD3DX12_HEAP_PROPERTIES readbackHeap(D3D12_HEAP_TYPE_READBACK);
    const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(queryCount) * sizeof(UINT64));
    if (FAILED(m_Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_TimestampReadback))))
    {
        Safe_Release(m_TimestampHeap);
        return;
    }

    if (FAILED(m_GameInstance->Get_CommandQueue()->GetTimestampFrequency(&m_TimestampFreq)) || m_TimestampFreq == 0)
    {
        Safe_Release(m_TimestampReadback);
        Safe_Release(m_TimestampHeap);
    }
}

void CRenderer::Read_GpuTimers()
{
    m_GpuTimerUsed = 0;
    if (m_TimestampHeap == nullptr)
    {
        Create_GpuTimers();
        if (m_TimestampHeap == nullptr)
            return;
    }

    // 이번 프레임 리소스가 몇 번 칸인지 (처음 보는 포인터면 빈 칸에 등록)
    const void* key = m_GameInstance->Get_Current_FrameResource();
    _uint slot = 0;
    for (; slot < g_NumFrameResources; ++slot)
    {
        if (m_GpuTimerFrameKeys[slot] == key)
            break;
        if (m_GpuTimerFrameKeys[slot] == nullptr)
        {
            m_GpuTimerFrameKeys[slot] = key;
            break;
        }
    }
    if (slot >= g_NumFrameResources)
        slot = 0;
    m_GpuTimerSlot = slot;

    if (!m_GpuTimerPending[slot])
        return;
    m_GpuTimerPending[slot] = false;

    const SIZE_T first = static_cast<SIZE_T>(slot) * GT_END * 2;
    const D3D12_RANGE readRange = { first * sizeof(UINT64), (first + GT_END * 2) * sizeof(UINT64) };
    UINT64* pData = nullptr;
    if (FAILED(m_TimestampReadback->Map(0, &readRange, reinterpret_cast<void**>(&pData))))
        return;
    const UINT64* t = pData + first;
    for (int i = 0; i < GT_END; ++i)
    {
        const UINT64 begin = t[i * 2], end = t[i * 2 + 1];
        const double ms = (end > begin) ? static_cast<double>(end - begin) * 1000.0 / static_cast<double>(m_TimestampFreq) : 0.0;
        m_GpuTimerSumMs[i] += ms;
    }
    ++m_GpuTimerSamples;
    const D3D12_RANGE noWrite = { 0, 0 };
    m_TimestampReadback->Unmap(0, &noWrite);
}

void CRenderer::Begin_GpuTimer(GPU_TIMER t)
{
    if (m_TimestampHeap == nullptr)
        return;
    m_GpuTimerUsed |= (1u << t);
    m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, (m_GpuTimerSlot * GT_END + t) * 2);
}

void CRenderer::End_GpuTimer(GPU_TIMER t)
{
    if (m_TimestampHeap == nullptr || (m_GpuTimerUsed & (1u << t)) == 0)
        return;
    m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, (m_GpuTimerSlot * GT_END + t) * 2 + 1);
}

void CRenderer::Resolve_GpuTimers()
{
    if (m_TimestampHeap == nullptr)
        return;
    const UINT first = m_GpuTimerSlot * GT_END * 2;
    // 이번 프레임에 안 지나간 패스(Forward 의 라이팅 등)도 시작=끝으로 써 둔다. 한 번도 안 쓴 쿼리를 Resolve 하면 Debug Layer 오류
    for (int i = 0; i < GT_END; ++i)
    {
        if (m_GpuTimerUsed & (1u << i))
            continue;
        m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first + i * 2);
        m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first + i * 2 + 1);
    }
    m_CommandList->ResolveQueryData(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first, GT_END * 2,
        m_TimestampReadback, static_cast<UINT64>(first) * sizeof(UINT64));
    m_GpuTimerPending[m_GpuTimerSlot] = true;
}
#pragma endregion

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

void CRenderer::Render_Blend()
{
    for (auto& pGameObject : m_vRenderObjects[RG_BLEND])
    {
        pGameObject->Render();

        Safe_Release(pGameObject);
    }
    m_vRenderObjects[RG_BLEND].clear();
}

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

#pragma region VolumetricSmoke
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
#pragma endregion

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
