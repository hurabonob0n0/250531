//=============================================================================
// 7주차 볼류메트릭 연막 (CS2 연막탄 방식)
//   PS (기본)         : 절반 해상도 레이마칭 → SV_Target0 = (연기가 카메라 쪽으로 산란한 빛, 투과율)
//                                                SV_Target1 = (연막이 시작·끝나는 거리) 9주차: 파티클이 연막 뒤에 있으면 가린다
//   PS (SMOKE_COMPOSITE): 전체 해상도. 깊이가 비슷한 절반 해상도 텍셀만 섞어 올린다 → HDR RT 에
//                         블렌드 ONE / SRC_ALPHA: 결과 = 산란광 + 씬 x 투과율
// 밀도 = 플러드 필 순위(복셀) 로 퍼지는 모양 → 노이즈로 위치 흔들기·가장자리 깎기 → 포탄 구멍
// 빛   = 해 쪽 투과율 (Beer-Lambert, 6번 더 걷기) x 위상 함수 + 위쪽이 밝은 앰비언트 + 점광원 + 그림자맵
//=============================================================================
#include "Common.hlsl"

#define MAX_SMOKES       4      // Engine_Config.h 와 같게
#define MAX_SMOKE_HOLES  16
#define SMOKE_PI         3.14159265f

struct SmokeVolume
{
    float3 Origin;      // 복셀 격자 최소 모서리
    float  VoxelSize;
    float  Growth;      // 순위가 이보다 작은 칸까지 채워졌다
    float  Density;     // 사라질 때 1 → 0
    float  Erosion;     // 사라질 때 0 → 1 (노이즈로 더 깎는다)
    float  Slot;        // 복셀 텍스처 z 칸
};

struct SmokeHole
{
    float3 A;
    float  Radius;
    float3 B;
    float  Strength;
};

cbuffer cbSmoke : register(b0, space3)      // CRenderer::Render_Smoke 의 SmokeConstants
{
    SmokeVolume gSmokes[MAX_SMOKES];
    SmokeHole   gHoles[MAX_SMOKE_HOLES];
    float3 gSmokeBoundsMin;  uint  gSmokeCount;
    float3 gSmokeBoundsMax;  uint  gHoleCount;
    float3 gGridSize;        float gSmokeTime;
    float2 gHalfSize;        float2 gInvHalfSize;
    float3 gNoiseOffset;     float gExtinction;
    float3 gSmokeAlbedo;     uint  gSmokeLightCount;
    float  gAmbientBoost;    float gSunBoost;   uint gSmokeView;   float gSmokePad;
};

Texture3D<float>  gSmokeVoxels : register(t0, space3);   // 순위 / 예산 (2 = 빈 칸)
Texture3D<float4> gSmokeNoise  : register(t1, space3);
Texture2D<float>  gSceneDepth  : register(t2, space3);
Texture2D<float4> gSmokeResult : register(t3, space3);   // 합성 패스만
Texture3D<float4> gSmokeCarve  : register(t4, space3);   // 탱크가 헤친 자리: x 파인 정도, yzw 밀린 거리 (SmokeCarve.hlsl)

static const float NOISE_SCALE  = 0.045f;    // 노이즈 한 주기 약 22m (Renderer.cpp 와 같게)
static const float DETAIL_SCALE = 0.16f;     // 디테일 한 주기 약 6m
static const float MULTI_SCATTER_GLOW = 0.16f;   // 연기 속 고른 빛 (해 + 하늘빛의 이만큼)

struct VertexOut
{
    float4 PosH : SV_POSITION;
    float2 TexC : TEXCOORD;
};

VertexOut VS(uint vid : SV_VertexID)
{
    VertexOut vout;
    vout.TexC = float2((vid << 1) & 2, vid & 2);
    vout.PosH = float4(vout.TexC * float2(2.f, -2.f) + float2(-1.f, 1.f), 0.f, 1.f);
    return vout;
}

float LinearDepth(float d)
{
    return gNearZ * gFarZ / (gFarZ - d * (gFarZ - gNearZ));
}

#ifndef SMOKE_COMPOSITE

float Remap01(float v, float lo, float hi)
{
    return saturate((v - lo) / max(hi - lo, 1e-4f));
}

// 복셀만 본 밀도 (여러 연막이면 큰 쪽). x = 밀도, y = 그 연막의 Erosion
float2 SmokeShape(float3 p)
{
    float2 result = 0.f;
    [loop] for (uint i = 0; i < gSmokeCount; ++i)
    {
        const SmokeVolume s = gSmokes[i];
        const float3 g = (p - s.Origin) / s.VoxelSize;          // 격자 칸 단위
        if (any(g < 0.5f) || any(g > gGridSize - 0.5f))
            continue;
        const float3 uvw = float3(g.x / gGridSize.x, g.y / gGridSize.y, (g.z + s.Slot * gGridSize.z) / (gGridSize.z * MAX_SMOKES));
        // 탱크가 헤친 자리 (절반 해상도지만 같은 0~1 좌표). 밀린 만큼 뒤쪽의 연기를 가져와 밀려난 것처럼 보이게
        const float4 carve = gSmokeCarve.SampleLevel(gsamLinearClamp, uvw, 0.f);
        const float3 g2 = clamp(g - carve.yzw / s.VoxelSize, 0.5f, gGridSize - 0.5f);
        const float3 uvw2 = float3(g2.x / gGridSize.x, g2.y / gGridSize.y, (g2.z + s.Slot * gGridSize.z) / (gGridSize.z * MAX_SMOKES));
        const float rank = gSmokeVoxels.SampleLevel(gsamLinearClamp, uvw2, 0.f);
        // 순위가 Growth 보다 작으면 채워짐. 경계는 예산의 18% 에 걸쳐 옅어진다 (가운데가 진하고 끝이 옅다)
        const float d = saturate((s.Growth - rank) / 0.18f) * s.Density * (1.f - smoothstep(0.15f, 0.85f, carve.x));
        if (d > result.x)
            result = float2(d, s.Erosion);
    }
    return result;
}

float SmokeDensity(float3 p, bool detail)
{
    float d = 0.f;
    if (gSmokeView == 1)
    {
        d = SmokeShape(p).x;     // F6: 플러드 필 결과 그대로 (노이즈 없음)
    }
    else
    {
        // (1) 큰 노이즈로 찾는 위치를 흔든다 → 복셀 계단·반구 모양이 안 보이게
        const float4 n = gSmokeNoise.SampleLevel(gsamLinearWrap, p * NOISE_SCALE + gNoiseOffset, 0.f);
        const float3 warp = (n.gba - 0.5f) * 2.4f;
        const float2 shape = SmokeShape(p + warp);

        // (2) Perlin-Worley 로 얇은 곳부터 깎는다 (HZD 식 remap). 사라질 때 더 깎는다
        if (shape.x > 0.001f)
            d = Remap01(shape.x, (1.f - n.r) * (0.32f + 0.55f * shape.y), 1.f);

        // (3) 작은 Worley 로 가장자리를 몽글몽글하게 (해 쪽 투과율 계산에는 생략)
        if (detail && d > 0.f)
        {
            const float4 n2 = gSmokeNoise.SampleLevel(gsamLinearWrap, p * DETAIL_SCALE + gNoiseOffset * 2.7f, 0.f);
            const float fbm = dot(n2.gba, float3(0.625f, 0.25f, 0.125f));
            d = Remap01(d, fbm * 0.42f, 1.f);
        }

        // (4) 포탄 터널 / 폭발 구멍: 캡슐 안을 비운다. 경계를 노이즈로 흔들어 매끈한 원통이 아니게
        [loop] for (uint h = 0; h < gHoleCount && d > 0.f; ++h)
        {
            const SmokeHole H = gHoles[h];
            const float3 ab = H.B - H.A;
            const float t = saturate(dot(p - H.A, ab) / max(dot(ab, ab), 1e-4f));
            const float dist = length(p - (H.A + ab * t));
            const float r = H.Radius * (0.7f + 0.6f * n.r);
            d *= lerp(1.f, smoothstep(r * 0.5f, r, dist), H.Strength);
        }
    }
    return d;
}

float2 RayBox(float3 ro, float3 rd, float3 bmin, float3 bmax)
{
    const float3 inv = 1.f / rd;
    const float3 t0 = (bmin - ro) * inv, t1 = (bmax - ro) * inv;
    const float3 tmin = min(t0, t1), tmax = max(t0, t1);
    return float2(max(max(tmin.x, tmin.y), tmin.z), min(min(tmax.x, tmax.y), tmax.z));
}

float PhaseHG(float cosTheta, float g)
{
    const float g2 = g * g;
    return (1.f - g2) / (4.f * SMOKE_PI * pow(max(1.f + g2 - 2.f * g * cosTheta, 1e-4f), 1.5f));
}

// 픽셀마다 다른 0~1 (Interleaved Gradient Noise): 시작 위치를 흔들어 층 무늬(banding)를 노이즈로 바꾼다
float IGN(float2 px)
{
    return frac(52.9829189f * frac(dot(px, float2(0.06711056f, 0.00583715f))));
}

// 해 쪽으로 6번 걸으며 광학 깊이 (점점 큰 걸음)
float SunOpticalDepth(float3 p, float3 L)
{
    float tau = 0.f, stepLen = 0.4f, t = 0.2f;
    [unroll] for (int i = 0; i < 6; ++i)
    {
        tau += SmokeDensity(p + L * t, false) * stepLen;
        t += stepLen;
        stepLen *= 1.6f;
    }
    return tau * gExtinction;
}

// 위로 2번: 연기 덩어리 위쪽은 하늘빛을 더 받는다
float UpOpticalDepth(float3 p)
{
    return (SmokeDensity(p + float3(0.f, 0.8f, 0.f), false) * 0.8f
          + SmokeDensity(p + float3(0.f, 2.4f, 0.f), false) * 1.6f) * gExtinction;
}

float SunShadow(float3 p)
{
    return CalcShadowCSMPoint(p);       // 8주차 CSM: 뷰 깊이로 캐스케이드를 골라 한 번 비교 (그림자맵 밖 = 빛 받음)
}

struct SmokeOut
{
    float4 Color : SV_Target0;   // (산란광, 투과율)
    float2 Range : SV_Target1;   // 9주차: 이 광선에서 연막이 처음 보이는 거리, 마지막으로 빛을 줄인 거리 (m). 연막 없으면 (0, 0)
};

SmokeOut PS(VertexOut pin)
{
    SmokeOut o;
    o.Color = float4(0.f, 0.f, 0.f, 1.f);
    o.Range = float2(0.f, 0.f);
    // 이 절반 해상도 픽셀이 대표하는 전체 해상도 픽셀 (합성 패스도 같은 픽셀 깊이로 비교한다)
    const int2 px = int2(pin.PosH.xy);
    const int2 full = min(px * 2, int2(gRenderTargetSize) - 1);
    const float depth = gSceneDepth.Load(int3(full, 0));
    const float2 uv = (float2(full) + 0.5f) * gInvRenderTargetSize;
    float4 wp = mul(float4(uv.x * 2.f - 1.f, 1.f - uv.y * 2.f, depth, 1.f), gInvViewProj);
    wp.xyz /= wp.w;

    const float3 ro = gEyePosW;
    const float3 toP = wp.xyz - ro;
    const float sceneDist = length(toP);
    const float3 rd = toP / sceneDist;

    float2 seg = RayBox(ro, rd, gSmokeBoundsMin, gSmokeBoundsMax);
    seg.x = max(seg.x, 0.f);
    seg.y = min(seg.y, sceneDist);       // 땅·탱크 뒤로는 안 걷는다
    if (seg.x >= seg.y)
        return o;

    const float segLen = seg.y - seg.x;
    const float dt = max(segLen / 72.f, 0.2f);
    float t = seg.x + dt * IGN(pin.PosH.xy);

    const float3 L = -gLights[0].Direction;                     // 해 쪽
    const float3 sunColor = gLights[0].Strength * gSunBoost;
    const float cosTheta = dot(rd, L);
    const float phase = lerp(PhaseHG(cosTheta, 0.55f), PhaseHG(cosTheta, -0.25f), 0.3f);   // 해 쪽을 바라볼 때 밝게(앞쪽 산란 g=0.55: 빛이 가던 방향 그대로 흩어짐) + 약간 뒤쪽(g=-0.25)
    const float3 ambient = gAmbientLight.rgb * gAmbientBoost;

    float T = 1.f;
    float3 scattered = 0.f;
    float front = -1.f, back = 0.f;
    [loop] for (int i = 0; i < 128 && t < seg.y; ++i)
    {
        const float3 p = ro + rd * t;
        const float d = SmokeDensity(p, true);
        if (d > 0.002f)
        {
            const float sigmaT = d * gExtinction;
            const float tauSun = SunOpticalDepth(p, L);
            // 다중 산란 흉내: 빛이 여러 번 튀며 더 깊이 들어온다 (약하고 멀리 가는 두 번째 항)
            const float sunT = max(exp(-tauSun), 0.3f * exp(-tauSun * 0.25f));
            const float skyT = lerp(0.2f, 1.f, exp(-UpOpticalDepth(p)));

            // 위상 함수 x 4π: 모든 방향으로 고르게 흩어질 때(등방) 1 이 되게 맞춘 값
            // 마지막 항: 여러 번 튄 빛이 연기 속을 고르게 채운다 (방향·깊이 무관). 이게 없으면 연기 속에 들어갔을 때 거의 검다
            float3 light = sunColor * (sunT * SunShadow(p) * phase * 4.f * SMOKE_PI)
                         + ambient * skyT
                         + (sunColor + ambient) * MULTI_SCATTER_GLOW;
            // 머즐 플래시·폭발 점광원 (그림자 없이, 가까운 것만 앞 8개)
            [loop] for (uint k = 0; k < gSmokeLightCount; ++k)
            {
                const Light pl = gPointLights[k];
                const float dist = length(pl.Position - p);
                if (dist < pl.FalloffEnd)
                {
                    const float att = saturate((pl.FalloffEnd - dist) / max(pl.FalloffEnd - pl.FalloffStart, 1e-3f));
                    light += pl.Strength * att * att * 0.6f;
                }
            }

            // 구간 하나를 해석적으로 적분 (Hillaire 2015): 걸음이 커도 에너지가 맞다
            const float stepT = exp(-sigmaT * dt);
            scattered += T * gSmokeAlbedo * light * (1.f - stepT);
            T *= stepT;
            if (1.f - stepT > 0.004f)       // 눈에 띄게 빛을 줄인 걸음만 앞·뒤 거리로
            {
                if (front < 0.f)
                    front = t;
                back = t + dt;
            }
            if (T < 0.01f)
            {
                T = 0.f;
                break;
            }
        }
        t += dt;
    }
    o.Color = float4(scattered, T);
    if (front >= 0.f)
        o.Range = float2(front, max(back, front + 0.1f));
    return o;
}

#else   // SMOKE_COMPOSITE

// 깊이를 보며 올리기: 절반 해상도 텍셀 4개를 겹선형 가중치로 섞되, 이 픽셀과 깊이가 다른 텍셀은 거의 안 섞는다
// (탱크 가장자리 뒤로 연기가 번지거나, 앞의 탱크가 연기 색으로 테두리가 생기는 것을 막는다)
float4 PS(VertexOut pin) : SV_Target
{
    const int2 px = int2(pin.PosH.xy);
    const float d0 = LinearDepth(gSceneDepth.Load(int3(px, 0)));
    const float2 hp = (float2(px) + 0.5f) * 0.5f - 0.5f;
    const int2 base = int2(floor(hp));
    const float2 f = hp - base;

    float4 sum = 0.f;
    float wsum = 0.f;
    [unroll] for (int j = 0; j < 2; ++j)
    [unroll] for (int i = 0; i < 2; ++i)
    {
        const int2 q = clamp(base + int2(i, j), int2(0, 0), int2(gHalfSize) - 1);
        const int2 qFull = min(q * 2, int2(gRenderTargetSize) - 1);
        const float dq = LinearDepth(gSceneDepth.Load(int3(qFull, 0)));
        const float bilinear = (i ? f.x : 1.f - f.x) * (j ? f.y : 1.f - f.y);
        const float w = (bilinear + 1e-3f) / (0.02f + abs(dq - d0) / max(d0, 1e-3f));
        sum += gSmokeResult.Load(int3(q, 0)) * w;
        wsum += w;
    }
    return sum / wsum;
}

#endif
