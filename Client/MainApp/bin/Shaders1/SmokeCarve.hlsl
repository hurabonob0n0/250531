//=============================================================================
// 7주차 연막: 탱크가 연막을 헤친 자리 (CRenderer::Dispatch_SmokeCarve, 연막마다 매 프레임)
//   Texture3D RGBA16F, 연막 복셀 격자의 절반 해상도 (1m 칸, 슬롯 4개를 z 로 쌓음)
//   x   = 파인 정도 (1 = 연기 없음). 4.5초에 걸쳐 다시 0 으로 = 둘레에서 연기가 다시 차오름
//   yzw = 밀린 거리 (m). 연기 셰이더는 (위치 - 밀린 거리) 의 연기를 가져온다 = 연기가 그만큼 밀려 보인다
// 풀 눌림 맵(Trample.hlsl)을 3D 로 옮긴 것: 상태는 GPU 에만 있고 CPU 는 탱크 상자만 넘긴다
//=============================================================================

struct SmokeCarver      // Engine_Struct.h 의 SmokeCarver (48B)
{
    float3 Center;      float HalfLength;
    float2 Forward;     float HalfWidth;   float HalfHeight;
    float3 Velocity;    float Pad;
};

cbuffer cbCarve : register(b0)
{
    float3 gOrigin;     float gCell;        // 연막 격자 원점 (월드), 파임 칸 크기 (m)
    uint3  gDims;       uint  gSlot;        // 40 x 20 x 40, 이 연막의 슬롯 (z 로 쌓인 칸)
    float  gDt;         uint  gCarverCount; uint gReset; float gPad;
};

StructuredBuffer<SmokeCarver> gCarvers : register(t0);
RWTexture3D<float4>           gCarve   : register(u0);

static const float REFILL_SECONDS = 4.5f;   // 파인 자리가 다시 차는 시간
static const float PUSH_SECONDS   = 1.2f;   // 밀린 연기가 제자리로 돌아오는 시간 (지수)
static const float CARVE_SOFT     = 0.9f;   // 상자 바깥 이 거리까지 부드럽게 판다 (m)
static const float WAKE_RANGE     = 3.f;    // 상자 바깥 이 거리까지 밀어낸다 (m)
static const float MAX_PUSH       = 1.8f;   // 가장 많이 밀리는 거리 (m)

// 상자까지 부호 있는 거리 (안 = 음수). IQ 의 sdBox
float BoxDistance(float3 q, float3 halfSize)
{
    const float3 d = abs(q) - halfSize;
    return length(max(d, 0.f)) + min(max(d.x, max(d.y, d.z)), 0.f);
}

[numthreads(4, 4, 4)]
void CS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= gDims))
        return;
    const uint3 texel = uint3(id.x, id.y, id.z + gSlot * gDims.z);

    float4 v = (gReset != 0) ? 0.f : gCarve[texel];
    v.x = max(v.x - gDt / REFILL_SECONDS, 0.f);
    v.yzw *= exp(-gDt / PUSH_SECONDS);

    const float3 p = gOrigin + (float3(id) + 0.5f) * gCell;
    [loop] for (uint i = 0; i < gCarverCount; ++i)
    {
        const SmokeCarver c = gCarvers[i];
        const float3 r = p - c.Center;
        const float2 sideAxis = float2(c.Forward.y, -c.Forward.x);       // GrassStamper 와 같은 옆 방향
        const float along = dot(r.xz, c.Forward);
        const float side = dot(r.xz, sideAxis);
        const float dist = BoxDistance(float3(along, r.y, side), float3(c.HalfLength, c.HalfHeight, c.HalfWidth));

        // (1) 차체가 있는 자리는 판다
        v.x = max(v.x, saturate(1.f - dist / CARVE_SOFT));

        // (2) 움직이면 둘레를 밀어낸다: 차체 중심선에서 바깥으로 + 진행 방향으로 조금 끌고 + 살짝 위로
        const float speed = length(c.Velocity.xz);
        if (speed > 0.3f && dist < WAKE_RANGE)
        {
            const float2 moveDir = c.Velocity.xz / speed;
            const float2 outward = sideAxis * (side >= 0.f ? 1.f : -1.f);
            const float strength = saturate(speed / 6.f) * (1.f - saturate(dist / WAKE_RANGE));
            const float3 target = float3(outward.x * 1.f + moveDir.x * 0.6f, 0.25f, outward.y * 1.f + moveDir.y * 0.6f) * (MAX_PUSH * strength);
            if (dot(target, target) > dot(v.yzw, v.yzw))
                v.yzw = lerp(v.yzw, target, saturate(gDt * 8.f));
        }
    }
    gCarve[texel] = v;
}
