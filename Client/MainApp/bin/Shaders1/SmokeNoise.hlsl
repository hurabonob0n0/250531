//=============================================================================
// 7주차 볼류메트릭 연막: 반복되는(타일링) 3D 노이즈. 처음 연막이 터진 프레임에 한 번만 (CRenderer::Prepare_Smoke)
//   r   = Perlin-Worley (Perlin fBm 을 Worley fBm 으로 깎은 것. Horizon Zero Dawn 구름의 큰 덩어리 모양)
//   gba = Worley fBm, 주파수 8 / 16 / 32 (가장자리 디테일, 위치 흔들기)
// 격자 좌표를 주기로 감싸서(wrap) 텍스처 끝과 처음이 이어진다 → Wrap 샘플러로 무한히 반복해도 이음매가 없다
//=============================================================================
cbuffer cbNoise : register(b0)
{
    uint  gSize;
    uint3 gNoisePad;
};

RWTexture3D<float4> gNoiseOut : register(u0);

uint3 Pcg3d(uint3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v;
}

float3 Hash3(int3 cell, int period, uint seed)
{
    const int3 c = ((cell % period) + period) % period;      // 주기로 감싸기 (음수도)
    return float3(Pcg3d(uint3(c) + seed * 0x9E3779B9u)) * (1.0f / 4294967295.0f);
}

// 셀마다 점 하나, 가장 가까운 점까지 거리 (0 = 점 위)
float Worley(float3 p, int period, uint seed)
{
    const int3 cell = int3(floor(p));
    const float3 f = p - cell;
    float minDist2 = 9.f;
    [unroll] for (int z = -1; z <= 1; ++z)
    [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x)
    {
        const int3 o = int3(x, y, z);
        const float3 d = float3(o) + Hash3(cell + o, period, seed) - f;
        minDist2 = min(minDist2, dot(d, d));
    }
    return saturate(sqrt(minDist2));
}

// 격자 꼭짓점 하나의 기울기 · (p - 꼭짓점)
float GradDot(int3 i, int3 o, float3 f, int period, uint seed)
{
    const float3 g = normalize(Hash3(i + o, period, seed) * 2.f - 1.f + 1e-4f);
    return dot(g, f - float3(o));
}

// 기울기 노이즈 (Perlin). 결과 대략 [-1, 1]
float Perlin(float3 p, int period, uint seed)
{
    const int3 i = int3(floor(p));
    const float3 f = p - i;
    const float3 u = f * f * f * (f * (f * 6.f - 15.f) + 10.f);
    const float x00 = lerp(GradDot(i, int3(0, 0, 0), f, period, seed), GradDot(i, int3(1, 0, 0), f, period, seed), u.x);
    const float x10 = lerp(GradDot(i, int3(0, 1, 0), f, period, seed), GradDot(i, int3(1, 1, 0), f, period, seed), u.x);
    const float x01 = lerp(GradDot(i, int3(0, 0, 1), f, period, seed), GradDot(i, int3(1, 0, 1), f, period, seed), u.x);
    const float x11 = lerp(GradDot(i, int3(0, 1, 1), f, period, seed), GradDot(i, int3(1, 1, 1), f, period, seed), u.x);
    return lerp(lerp(x00, x10, u.y), lerp(x01, x11, u.y), u.z) * 1.15f;
}

float PerlinFbm(float3 uvw, int period, uint seed)
{
    float sum = 0.f, amp = 0.5f, norm = 0.f;
    [unroll] for (int o = 0; o < 4; ++o)
    {
        const int pr = period << o;
        sum += Perlin(uvw * pr, pr, seed + o) * amp;
        norm += amp;
        amp *= 0.5f;
    }
    return saturate(sum / norm * 0.5f + 0.5f);
}

// 뒤집은 Worley 3옥타브 (점 근처가 1 = 뭉게뭉게한 덩어리)
float WorleyFbm(float3 uvw, int period, uint seed)
{
    return (1.f - Worley(uvw * period, period, seed)) * 0.625f
         + (1.f - Worley(uvw * period * 2, period * 2, seed + 1)) * 0.25f
         + (1.f - Worley(uvw * period * 4, period * 4, seed + 2)) * 0.125f;
}

float Remap(float v, float lo, float hi, float newLo, float newHi)
{
    return newLo + (v - lo) / max(hi - lo, 1e-4f) * (newHi - newLo);
}

[numthreads(4, 4, 4)]     // 노이즈 계산이 길어 레지스터를 많이 쓴다 → 그룹을 작게
void CS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= gSize))
        return;
    const float3 uvw = (float3(id) + 0.5f) / gSize;

    const float perlin = PerlinFbm(uvw, 4, 11u);
    const float worley = WorleyFbm(uvw, 4, 23u);
    const float perlinWorley = saturate(Remap(perlin, 0.f, 1.f, worley, 1.f));

    gNoiseOut[id] = float4(perlinWorley,
                           WorleyFbm(uvw, 8, 37u),
                           WorleyFbm(uvw, 16, 53u),
                           WorleyFbm(uvw, 32, 71u));
}
