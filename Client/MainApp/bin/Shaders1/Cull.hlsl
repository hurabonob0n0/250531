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
    float  MaxDistance;         // 6주차: 카메라에서 이보다 멀면 뺀다 (풀 LOD). 0 = 제한 없음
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

StructuredBuffer<CullInstance> gInstances : register(t0);
RWByteAddressBuffer            gArgs      : register(u0);   // IndirectDrawArgs (56B) 배열
RWStructuredBuffer<uint>       gVisible   : register(u1);
RWStructuredBuffer<uint>       gCullFlags : register(u2);   // 인스턴스별 결과 1 보임 / 0 잘림 (Z 키 경계 구 보기가 색으로 쓴다)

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

[numthreads(64, 1, 1)]
void CS(uint3 dispatchID : SV_DispatchThreadID)
{
    if (dispatchID.x >= gCount)
        return;

    const uint index = gFirst + dispatchID.x;
    const CullInstance inst = gInstances[index];
    bool visible = (gCullEnabled == 0) || IsSphereVisible(inst.WorldSphere);
    // 6주차 거리 컷 (풀 덤불 LOD): 경계 구 가장 가까운 점이 MaxDistance 보다 멀면 뺀다.
    // 절두체 검사가 아니라 '얼마나 자세히 그릴지'라서 C 키로 컬링을 꺼도 적용한다 (끄면 풀 수십만 개를 전부 그리게 된다)
    if (inst.MaxDistance > 0.f && distance(inst.WorldSphere.xyz, gCullEye.xyz) - inst.WorldSphere.w > inst.MaxDistance)
        visible = false;
    gCullFlags[gFlagBase + index] = visible ? 1u : 0u;
    if (!visible)
        return;

    uint slot;
    gArgs.InterlockedAdd(inst.ArgIndex * ARG_STRIDE + INSTANCE_COUNT_OFFSET, 1, slot);
    gVisible[inst.VisibleBase + slot] = inst.ObjectIndex;
}
