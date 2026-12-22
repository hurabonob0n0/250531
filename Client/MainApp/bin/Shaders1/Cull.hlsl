// GPU 주도 렌더링 3단계: 인스턴스 절두체 컬링 (CRenderer::Dispatch_Culling, CullRS / CullPSO)
// 스레드 하나 = 한 패스에서 검사할 인스턴스 하나. 보이면
//   1) 그 인스턴스가 속한 간접 인자의 InstanceCount 를 원자적으로 1 올리고 (올리기 전 값 = 내 자리)
//   2) visible[VisibleBase + 내 자리] 에 오브젝트 칸 번호를 쓴다
// 그리기 쪽 VS 는 gObjectData[gVisibleObjects[gObjectBase + SV_InstanceID]] 로 읽는다 (gObjectBase = 인자의 ObjectBase = VisibleBase)

struct CullInstance             // Engine_Struct.h 의 CullInstance 와 같아야 한다 (32B)
{
    float4 WorldSphere;         // xyz 중심, w 반지름 (월드 공간)
    uint   ObjectIndex;
    uint   ArgIndex;
    uint   VisibleBase;
    uint   DistanceRange;       // 풀 LOD: 아래 16비트 = 최대 거리, 위 16비트 = 최소 거리 (half, 0 = 제한 없음)
};

cbuffer cbCull : register(b0)   // 루트 상수 32개
{
    float4 gPlanes[6];          // 안쪽이 + (정규화됨)
    uint   gFirst;              // 이 패스 입력의 첫 칸
    uint   gCount;
    uint   gCullEnabled;        // 0 = 검사 없이 전부 보임 (C 키, 카메라 없을 때)
    uint   gFlagBase;           // 6주차: 결과 플래그 버퍼의 시작 칸 (동적 0, 정적 STATIC_FLAG_BASE)
    float4 gCullEye;            // 6주차: 거리 컷용 메인 카메라 위치
};

// 8주차 Hi-Z 가림 컬링 (메인 패스만). 지난 프레임 깊이로 만든 max 피라미드를 지난 프레임 ViewProj 로 다시 투영해 본다
cbuffer cbHiZ : register(b1)    // 루트 상수 20개 (CullRS 전체가 64 DWORD 한도 안에 들어가게: 32 + 20 + 루트 서술자 6개)
{
    float4x4 gHiZViewProj;      // Hi-Z 를 만든 프레임의 메인 카메라 ViewProj
    float2   gScreenSize;       // 그 깊이 버퍼 크기 (픽셀). Hi-Z 단계 0 은 이것의 절반
    uint     gHiZMips;
    uint     gHiZFlags;         // 비트 0 = 이 패스에서 가림 검사 (메인 패스 + 피라미드 있음 + Ins 키 켬), 비트 1 = 통과/가림 개수를 센다
};

StructuredBuffer<CullInstance> gInstances : register(t0);
Texture2D<float>               gHiZ       : register(t1);   // 8주차 Hi-Z 전체 단계
RWByteAddressBuffer            gArgs      : register(u0);   // IndirectDrawArgs (56B) 배열
RWStructuredBuffer<uint>       gVisible   : register(u1);
RWStructuredBuffer<uint>       gCullFlags : register(u2);   // 인스턴스별 결과 1 보임 / 0 잘림 / 2 가려짐(Hi-Z) (Z 키 경계 구 보기가 색으로 쓴다)
RWByteAddressBuffer            gStats     : register(u3);   // 8주차 메인 패스 개수: [0] 동적 절두체 통과 [4] 동적 가려짐 [8] 정적 통과 [12] 정적 가려짐

groupshared uint gsPassed;
groupshared uint gsOccluded;

static const uint ARG_STRIDE = 56;                  // sizeof(IndirectDrawArgs)
static const uint INSTANCE_COUNT_OFFSET = 40;       // VBV 16 + IBV 16 + ObjectBase 4 + IndexCountPerInstance 4

bool IsSphereVisible(float4 sphere)
{
    [unroll]
    for (int i = 0; i < 6; ++i)
    {
        if (dot(gPlanes[i].xyz, sphere.xyz) + gPlanes[i].w < -sphere.w)
            return false;       // 평면 하나라도 완전히 바깥이면 안 보임
    }
    return true;
}

// 8주차 Hi-Z: 경계 구를 감싸는 상자 8꼭짓점을 지난 프레임 화면에 투영 → 화면 사각형 + 가장 가까운 깊이.
// 사각형이 2x2 텍셀 안에 들어오는 단계에서 4칸의 max(가장 먼 가림막)보다 구가 더 멀면 가려졌다
// 판단 못 하는 경우(카메라 뒤·근평면에 걸침, 지난 프레임 화면 밖에 걸침)는 '안 가려짐' → 그린다 (보수적)
bool IsOccluded(float4 sphere)
{
    float2 minPx = 1e30f, maxPx = -1e30f;
    float minZ = 1.f;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const float3 corner = sphere.xyz + sphere.w * float3((i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f);
        const float4 clip = mul(float4(corner, 1.f), gHiZViewProj);
        if (clip.w <= 1e-4f)
            return false;
        const float3 ndc = clip.xyz / clip.w;
        const float2 px = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f) * gScreenSize;
        minPx = min(minPx, px);
        maxPx = max(maxPx, px);
        minZ = min(minZ, ndc.z);
    }
    if (minZ <= 0.f || any(minPx < 0.f) || any(maxPx >= gScreenSize))
        return false;

    const int2 p0 = int2(minPx);
    const int2 p1 = int2(maxPx);
    uint level = 0;
    [loop]
    while (level + 1 < gHiZMips && any(((p1 >> (level + 1)) - (p0 >> (level + 1))) > 1))
        ++level;
    const int2 t0 = p0 >> (level + 1);
    const int2 t1 = p1 >> (level + 1);
    if (any((t1 - t0) > 1))
        return false;       // 맨 위 단계에서도 2x2 를 넘으면(단계 수를 HIZ_MAX_MIPS 로 자른 큰 화면) 판단 안 함
    const float farthest = max(max(gHiZ.Load(int3(t0, level)), gHiZ.Load(int3(t1.x, t0.y, level))),
                               max(gHiZ.Load(int3(t0.x, t1.y, level)), gHiZ.Load(int3(t1, level))));
    return minZ > farthest;
}

[numthreads(64, 1, 1)]
void CS(uint3 dispatchID : SV_DispatchThreadID, uint3 groupThreadID : SV_GroupThreadID)
{
    // 8주차: 통계는 그룹마다 groupshared 에 모아 원자 연산을 그룹당 2번으로 (풀 수십만 개가 한 주소에 몰리지 않게)
    //   그래서 아래 동기화 전에 return 하면 안 된다
    if (groupThreadID.x == 0)
    {
        gsPassed = 0;
        gsOccluded = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    if (dispatchID.x < gCount)
    {
        const uint index = gFirst + dispatchID.x;
        const CullInstance inst = gInstances[index];
        bool visible = (gCullEnabled == 0) || IsSphereVisible(inst.WorldSphere);
        // 6주차 거리 컷 (풀 덤불 LOD): 경계 구 가장 가까운 점이 MaxDistance 보다 멀면 뺀다.
        // 절두체 검사가 아니라 '얼마나 자세히 그릴지'라서 C 키로 컬링을 꺼도 적용한다 (끄면 풀 수십만 개를 전부 그리게 된다)
        // 9주차: 최소 거리도 (먼 덤불 단계는 가까이서 빼고 가까운 단계가 그린다). 경계 구 가장 먼 점이 최소 거리보다 가까우면 뺀다
        if (inst.DistanceRange != 0)
        {
            const float maxD = f16tof32(inst.DistanceRange & 0xFFFFu);
            const float minD = f16tof32(inst.DistanceRange >> 16);
            const float centerDist = distance(inst.WorldSphere.xyz, gCullEye.xyz);
            if (maxD > 0.f && centerDist - inst.WorldSphere.w > maxD)
                visible = false;
            if (minD > 0.f && centerDist + inst.WorldSphere.w < minD)
                visible = false;
        }

        bool occluded = false;
        if (visible && (gHiZFlags & 1u) != 0 && inst.WorldSphere.w < 1e20f && IsOccluded(inst.WorldSphere))
        {
            occluded = true;
            visible = false;
        }
        if ((gHiZFlags & 2u) != 0 && (visible || occluded))
        {
            InterlockedAdd(gsPassed, 1);
            if (occluded)
                InterlockedAdd(gsOccluded, 1);
        }

        gCullFlags[gFlagBase + index] = visible ? 1u : (occluded ? 2u : 0u);
        if (visible)
        {
            uint slot;
            gArgs.InterlockedAdd(inst.ArgIndex * ARG_STRIDE + INSTANCE_COUNT_OFFSET, 1, slot);
            gVisible[inst.VisibleBase + slot] = inst.ObjectIndex;
        }
    }

    GroupMemoryBarrierWithGroupSync();
    if (groupThreadID.x == 0 && gsPassed > 0)
    {
        const uint base = (gFlagBase != 0) ? 8u : 0u;
        gStats.InterlockedAdd(base, gsPassed);
        gStats.InterlockedAdd(base + 4, gsOccluded);
    }
}
