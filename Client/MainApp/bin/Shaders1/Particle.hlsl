// 9주차 전투 이펙트 파티클 (포 발사 · 포탄 폭발)
//
// CPU (CRenderer::Render_Particles) 가 파티클마다 이번 프레임 상태(위치·속도·크기·나이)를 계산해 뒤→앞으로 정렬해 올린다.
// 여기서는 정점 버퍼 없이 SV_VertexID(0~5) 로 사각형을 만들고, 모양은 텍스처 대신 노이즈로 PS 가 만든다.
//
//   출력은 프리멀티플라이드 알파 (블렌드 ONE, INV_SRC_ALPHA):
//     rgb = 빛(불·섬광·불꽃) + 색 x 불투명도,  a = 불투명도
//     → 불꽃처럼 빛만 더하는 것(a = 0)과 연기처럼 뒤를 가리는 것(a > 0)을 블렌드 상태를 바꾸지 않고 한 패스에
//
//   가림은 DSV 없이 PS 가 직접 한다:
//     (1) 씬 깊이 : 파티클이 땅 뒤면 버리고, 땅에 가까울수록 옅게 (부드러운 파티클 = 빌보드가 땅을 자른 직선이 안 보인다)
//     (2) 연막    : 레이마칭이 남긴 (연막 시작 거리, 끝 거리) 와 투과율로, 연막 뒤에 있는 만큼 투과율을 곱한다
//                   (연막은 깊이를 안 쓰므로 이것이 없으면 폭발이 연막 앞에 그려진 것처럼 보인다)

#include "Common.hlsl"

struct Particle
{
    float3 Position;
    float  Size;
    float3 Velocity;
    float  Rotation;
    float4 Color;
    float  Age;
    uint   Type;
    float  Stretch;
    float  Seed;
};

StructuredBuffer<Particle> gParticles  : register(t0, space4);
Texture2D<float>           gSceneDepth : register(t1, space4);
Texture2D<float4>          gSmokeColor : register(t2, space4);   // 절반 해상도: rgb 산란광, a 투과율
Texture2D<float2>          gSmokeRange : register(t3, space4);   // 절반 해상도: 연막 시작·끝 거리 (m)

cbuffer cbParticle : register(b0, space4)
{
    uint  gSmokeActive;     // 이번 프레임 연막을 그렸으면 1
    float gParticleTime;
    float2 gParticlePad;
};

#define PT_SMOKE  0
#define PT_FIRE   1
#define PT_FLASH  2
#define PT_SPARK  3
#define PT_DIRT   4
#define PT_DEBRIS 5
#define PT_DUST   6

struct VertexOut
{
    float4 PosH    : SV_POSITION;
    float3 PosW    : POSITION;
    float2 UV      : TEXCOORD0;         // 사각형 안 (-1 ~ 1)
    float  ViewZ   : TEXCOORD1;
    nointerpolation uint Index : TEXCOORD2;
    nointerpolation float NearFade : TEXCOORD3;  // 카메라가 파티클 안에 들어오면 통째로 옅게 (픽셀 깊이로 자르면 직선 경계가 생긴다)
};

VertexOut VS(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    static const float2 corners[6] = { float2(-1, -1), float2(-1, 1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(1, -1) };
    const Particle p = gParticles[iid];
    const float2 c = corners[vid];

    const float3 right = gInvView[0].xyz;
    const float3 up    = gInvView[1].xyz;
    float3 posW;

    // 불꽃 튐·흙 줄기: 속도 방향으로 늘인 띠. 처음에는 3D 속도 방향 그대로 늘였는데, 그러면 사각형이 카메라를 향하지 않아
    // 카메라 근처에서 근평면에 잘린 직선 경계가 생겼다 (포수 시점 가까운 폭발). 속도를 카메라 평면에 투영해서 늘인다
    // → 사각형이 항상 카메라 평면 위 (깊이 일정), 카메라 쪽으로 날아오는 것은 짧아 보인다 (원근 줄어듦과 같은 효과)
    const float3 camF = gInvView[2].xyz;
    const float3 vPlane = p.Velocity - dot(p.Velocity, camF) * camF;
    const float planeSpeed = length(vPlane);
    float effSize = p.Size;
    if (p.Stretch > 0.f && planeSpeed > 0.05f)
    {
        const float3 axis = vPlane / planeSpeed;
        const float3 side = normalize(cross(camF, axis));
        const float halfLen = p.Size * 0.5f + planeSpeed * p.Stretch;
        posW = p.Position + axis * (c.y * halfLen) + side * (c.x * p.Size * 0.5f);
        effSize = max(p.Size, halfLen * 2.f);
    }
    else
    {
        float s, co;
        sincos(p.Rotation, s, co);
        const float2 r = float2(c.x * co - c.y * s, c.x * s + c.y * co);
        posW = p.Position + (right * r.x + up * r.y) * (p.Size * 0.5f);
    }

    VertexOut vout;
    vout.PosW  = posW;
    vout.PosH  = mul(float4(posW, 1.f), gViewProj);
    vout.ViewZ = mul(float4(posW, 1.f), gView).z;
    vout.UV    = c;
    vout.Index = iid;
    // 큰 연기 사각형이 카메라를 지나가면 근평면에 잘리거나 픽셀 깊이 페이드가 사각형을 가로지르는 직선으로 보인다
    // → 중심까지의 거리로 파티클 하나를 통째로 옅게 한다 (포수 시점에서 포연이 카메라를 감쌀 때)
    const float camDist = distance(p.Position, gEyePosW);
    vout.NearFade = saturate((camDist - effSize * 0.3f) / (effSize * 0.5f + 0.5f));
    // 파편·불꽃은 작아서 위 조건에 안 걸리는데, 카메라 바로 옆을 지나가면 화면을 덮는 각진 다각형이 된다
    // (포수 시점에서 가까운 폭발의 파편이 반투명 사각형처럼 보였다) → 화면에서 보이는 반지름으로 옅게
    if (p.Type == PT_DEBRIS || p.Type == PT_SPARK)
    {
        const float centerZ = mul(float4(p.Position, 1.f), gView).z;
        const float screenR = p.Size * 0.5f * gProj[1][1] / max(centerZ, 0.01f);     // NDC 반지름 (1 = 화면 높이 절반)
        vout.NearFade *= saturate((0.12f - screenR) / 0.08f);
    }
    return vout;
}

// ---------------------------------------------------------------------------------------------
// 노이즈 (텍스처 없이 모양을 만든다)
float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

// 그래디언트 노이즈 (Perlin 방식): 격자 꼭짓점에 '값' 대신 '기울기'를 두고 보간한다.
// 처음에는 값 노이즈를 썼는데 격자 칸 모양이 그대로 남아, 카메라 가까이에서 크게 보이는 연기 테두리가
// 사각형 축과 나란한 직선·모서리로 보였다 (포수 시점 포연). 기울기 노이즈 + 옥타브마다 회전으로 격자 흔적을 없앤다
float GradNoise(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * f * (f * (f * 6.f - 15.f) + 10.f);    // 5차 보간 (2차 미분까지 이어짐)
    float a00 = Hash21(i) * 6.2831853f, a10 = Hash21(i + float2(1, 0)) * 6.2831853f;
    float a01 = Hash21(i + float2(0, 1)) * 6.2831853f, a11 = Hash21(i + float2(1, 1)) * 6.2831853f;
    const float n00 = dot(float2(cos(a00), sin(a00)), f);
    const float n10 = dot(float2(cos(a10), sin(a10)), f - float2(1, 0));
    const float n01 = dot(float2(cos(a01), sin(a01)), f - float2(0, 1));
    const float n11 = dot(float2(cos(a11), sin(a11)), f - float2(1, 1));
    const float n = lerp(lerp(n00, n10, u.x), lerp(n01, n11, u.x), u.y);
    return saturate(0.5f + n * 1.2f);
}

float ValueNoise(float2 p)      // 파편 모양처럼 각진 게 오히려 나은 곳에만
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.f - 2.f * f);
    return lerp(lerp(Hash21(i), Hash21(i + float2(1, 0)), u.x),
                lerp(Hash21(i + float2(0, 1)), Hash21(i + float2(1, 1)), u.x), u.y);
}

float Fbm(float2 p)
{
    static const float2x2 rot = float2x2(0.8f, -0.6f, 0.6f, 0.8f);  // 옥타브마다 37도 돌려 격자 방향이 겹치지 않게
    float v = 0.f, a = 0.5f;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        v += a * GradNoise(p);
        p = mul(p, rot) * 2.03f + float2(17.1f, 9.7f);
        a *= 0.5f;
    }
    return saturate((v / 0.9375f - 0.5f) * 1.7f + 0.5f);   // 기울기 노이즈는 0.5 근처에 몰려 있어서 대비를 넓힌다
}

// 덩어리 연기 모양: 둥근 테두리를 노이즈로 깎는다. 나이에 따라 안쪽이 천천히 휘돈다
float PuffMask(float2 uv, float seed, float age, float roughness)
{
    const float r = length(uv);
    const float2 flow = float2(sin(seed * 3.1f + age * 1.3f), cos(seed * 1.7f + age * 1.1f)) * 0.35f * age;
    const float n = Fbm(uv * 1.7f + seed + flow);
    // 마지막 곱: 노이즈가 테두리를 바깥으로 밀어도 사각형 가장자리(r = 1)에서는 반드시 0 → 빌보드 모서리가 안 보인다
    return smoothstep(1.f, 0.35f, r + (n - 0.5f) * roughness) * saturate((1.f - r) * 3.f);
}

// 연기 밀도: 큰 모양(PuffMask) 을 잔 노이즈로 한 번 더 깎고(가장자리가 실처럼 흩어짐) 안쪽에도 진하고 옅은 결을 준다.
// 볼류메트릭 구름의 '모양 노이즈 + 침식 노이즈' 를 빌보드 한 장에서 흉내 낸 것
float SmokeDensity(float2 uv, float seed, float age, float roughness)
{
    const float m = PuffMask(uv, seed, age, roughness);
    const float d = Fbm(uv * 4.3f + seed * 2.3f + float2(age * 0.4f, -age * 0.6f));
    const float eroded = saturate(m * 1.35f - (1.f - d) * (1.f - m) * 1.6f - 0.12f);
    return eroded * (0.6f + 0.55f * d);
}

// 흑체 근사: 뜨거울수록 흰노랑, 식으면 주황 → 빨강 → 검정
float3 FireRamp(float heat)
{
    const float3 c0 = float3(0.f, 0.f, 0.f);
    const float3 c1 = float3(0.9f, 0.08f, 0.01f);
    const float3 c2 = float3(3.6f, 0.9f, 0.12f);
    const float3 c3 = float3(9.f, 5.5f, 2.2f);
    const float3 lo  = lerp(c0, c1, saturate(heat / 0.35f));
    const float3 mid = lerp(c1, c2, saturate((heat - 0.35f) / 0.35f));
    const float3 hi  = lerp(c2, c3, saturate((heat - 0.7f) / 0.3f));
    return heat < 0.35f ? lo : (heat < 0.7f ? mid : hi);
}

// 연기·흙 조명: 빌보드를 공처럼 보고 (구 노멀) 해 쪽을 밝게. 감싸기 조명이라 반대쪽도 완전히 검지 않다
// shadow: 해 쪽으로 조금 옮긴 자리의 밀도 (짙을수록 해를 가려 어둡다 = 값싼 자기 그림자)
float3 PuffLight(float2 uv, float3 albedo, float shadow)
{
    const float3 right = gInvView[0].xyz;
    const float3 up    = gInvView[1].xyz;
    const float3 back  = -gInvView[2].xyz;
    const float z = sqrt(saturate(1.f - dot(uv, uv)));
    const float3 N = normalize(right * uv.x + up * uv.y + back * (z + 0.3f));
    const float3 L = -gLights[0].Direction;
    const float wrap = saturate(dot(N, L) * 0.6f + 0.4f);
    const float sun = wrap * lerp(1.f, 0.3f, saturate(shadow));
    return albedo * (gAmbientLight.rgb * 1.3f + gLights[0].Strength * sun + gLights[1].Strength * 0.4f);
}

float3 PuffLight(float2 uv, float3 albedo)
{
    return PuffLight(uv, albedo, 0.f);
}

// 화면에서 해가 있는 쪽 (빌보드 uv 방향)
float2 SunDirOnBillboard()
{
    const float3 L = -gLights[0].Direction;
    const float2 s = float2(dot(L, gInvView[0].xyz), dot(L, gInvView[1].xyz));
    return s / max(length(s), 0.2f);
}

float NdcDepthToViewZ(float d)
{
    return gProj[3][2] / (d - gProj[2][2]);
}

float4 PS(VertexOut pin) : SV_Target
{
    const Particle p = gParticles[pin.Index];
    const float2 uv = pin.UV;
    const float r = length(uv);
    const float age = p.Age;
    const float fadeIn  = saturate(age * 14.f);
    const float fadeOut = 1.f - smoothstep(0.55f, 1.f, age);

    float3 emit = 0.f;      // 빛 (가산)
    float3 col  = 0.f;      // 색 (불투명도와 같이 뒤를 가린다)
    float  alpha = 0.f;

    [branch] switch (p.Type)
    {
    case PT_SMOKE:
    {
        const float m = SmokeDensity(uv, p.Seed, age, 0.95f);
        const float sh = PuffMask(uv + SunDirOnBillboard() * 0.35f, p.Seed, age, 0.95f);
        alpha = saturate(m * p.Color.a * 1.25f) * fadeIn * fadeOut;
        col = PuffLight(uv, p.Color.rgb, sh * 1.2f);
        break;
    }
    case PT_FIRE:
    {
        // 불덩이: 가운데가 뜨겁고 나이가 들수록 식는다. 식은 부분은 그을음(검은 연기)이 된다
        const float m = PuffMask(uv, p.Seed, age, 1.0f);
        const float n = Fbm(uv * 2.6f + p.Seed * 1.9f + age * 2.f);
        const float heat = saturate((1.f - age * 1.25f) * (1.15f - r * 0.6f) * (0.55f + n * 0.75f));
        emit = FireRamp(heat) * p.Color.rgb * m * fadeIn;
        const float soot = saturate(age * 1.6f - 0.15f) * m * fadeOut;
        alpha = soot * 0.85f;
        col = PuffLight(uv, float3(0.05f, 0.045f, 0.04f));
        emit *= fadeOut;
        break;
    }
    case PT_FLASH:
    {
        // 섬광: 아주 밝은 가운데 + 가는 빛줄기 몇 가닥. 수명이 짧아 (0.1초 안팎) 빨리 사라진다
        const float core = exp(-r * r * 9.f);
        const float glow = exp(-r * 3.2f) * 0.35f;
        const float ang = atan2(uv.y, uv.x);
        const float rays = pow(abs(cos(ang * 3.f + p.Seed * 6.f)), 24.f) * exp(-r * 2.2f) * 0.8f
                         + pow(abs(cos(ang * 5.f + p.Seed * 2.f)), 40.f) * exp(-r * 3.f) * 0.5f;
        const float k = (1.f - age) * (1.f - age);
        const float window = saturate(1.f - r * r);     // 원 밖(사각형 모서리)에서 0 → 섬광 사각형 테두리가 안 보인다
        emit = p.Color.rgb * (core + (glow + rays) * window * window) * k;
        break;
    }
    case PT_SPARK:
    {
        // 불꽃 튐: 늘인 띠의 가운데 선. 앞(머리)이 밝고 꼬리로 갈수록 옅다. 식으면서 노랑 → 주황 → 빨강
        const float across = saturate(1.f - uv.x * uv.x);
        const float along  = smoothstep(-1.f, 0.6f, uv.y) * smoothstep(1.f, 0.75f, uv.y);
        const float i = across * across * along;
        const float heat = saturate(1.f - age * 0.9f);
        emit = p.Color.rgb * FireRamp(0.45f + heat * 0.55f) * 0.25f * i * fadeOut;
        break;
    }
    case PT_DIRT:
    {
        // 튀어 오르는 흙: 거친 덩어리. 늘였으면 줄기처럼, 아니면 뭉친 흙먼지
        const float n = Fbm(uv * 3.1f + p.Seed);
        const float m = smoothstep(0.95f, 0.45f, r + (n - 0.5f) * 1.2f) * saturate((1.f - r) * 3.f);
        alpha = m * p.Color.a * fadeIn * fadeOut;
        col = PuffLight(uv, p.Color.rgb * (0.75f + n * 0.5f));
        break;
    }
    case PT_DEBRIS:
    {
        // 작은 파편: 각진 조각 (사각형을 노이즈로 일그러뜨림). 불투명
        const float2 a = abs(uv);
        const float shape = max(a.x * (0.8f + 0.4f * Hash21(p.Seed.xx)), a.y) + (ValueNoise(uv * 4.f + p.Seed) - 0.5f) * 0.5f;
        alpha = (1.f - smoothstep(0.52f, 0.62f, shape)) * p.Color.a * fadeOut;     // 가장자리 조금 부드럽게 (계단 방지)
        col = PuffLight(uv * 0.5f, p.Color.rgb);
        break;
    }
    default:    // PT_DUST
    {
        const float m = SmokeDensity(uv, p.Seed, age * 0.6f, 0.7f);
        const float sh = PuffMask(uv + SunDirOnBillboard() * 0.3f, p.Seed, age * 0.6f, 0.7f);
        alpha = saturate(m * p.Color.a) * fadeIn * fadeOut;
        col = PuffLight(uv, p.Color.rgb, sh);
        break;
    }
    }

    if (alpha < 0.002f && dot(emit, emit) < 1e-6f)
        discard;

    // (1) 씬 깊이로 가리기 + 부드러운 파티클
    const int2 px = int2(pin.PosH.xy);
    const float sceneZ = NdcDepthToViewZ(gSceneDepth.Load(int3(px, 0)));
    const float softRange = (p.Type == PT_SPARK || p.Type == PT_DEBRIS) ? 0.15f : max(p.Size * 0.3f, 0.2f);
    float vis = saturate((sceneZ - pin.ViewZ) / softRange);
    vis *= pin.NearFade * saturate((pin.ViewZ - gNearZ) / 0.3f);
    if (vis <= 0.f)
        discard;

    // (2) 연막 뒤면 연막 투과율만큼 가린다. 연막 안에 있으면 들어간 깊이만큼 섞는다
    if (gSmokeActive != 0)
    {
        const int2 hpx = int2(uint2(px) >> 1);
        const float2 range = gSmokeRange.Load(int3(hpx, 0));
        if (range.y > 0.f)
        {
            const float T = gSmokeColor.Load(int3(hpx, 0)).a;
            const float dist = distance(pin.PosW, gEyePosW);
            const float inside = saturate((dist - range.x) / max(range.y - range.x, 0.5f));
            vis *= lerp(1.f, T, inside);
        }
    }

    alpha *= vis;
    return float4(emit * vis + col * alpha, alpha);
}
