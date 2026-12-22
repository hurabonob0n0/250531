//***************************************************************************************
// Default.hlsl by Frank Luna (C) 2015 All Rights Reserved.
//***************************************************************************************

// Defaults for number of lights.
#ifndef NUM_DIR_LIGHTS
    #define NUM_DIR_LIGHTS 3
#endif

#ifndef NUM_POINT_LIGHTS
    #define NUM_POINT_LIGHTS 0
#endif

#ifndef NUM_SPOT_LIGHTS
    #define NUM_SPOT_LIGHTS 0
#endif

// Include common HLSL code.
#include "Common.hlsl"

struct VertexIn
{
	float3 PosL    : POSITION;
    float3 NormalL : NORMAL;
	float2 TexC    : TEXCOORD;
	float3 TangentU : TANGENT;
#ifdef SKINNED
	uint4  BoneIndices : BLENDINDEX;    // VTXANIMMESH (Engine_Struct.cpp)
	float4 BoneWeights : BLENDWEIGHT;
#endif
};

struct VertexOut
{
	float4 PosH    : SV_POSITION;
    float4 ShadowPosH : POSITION0;
    float3 PosW    : POSITION1;
    float3 NormalW : NORMAL;
	float3 TangentW : TANGENT;
	float2 TexC    : TEXCOORD;
	// 오브젝트 값 x = 머티리얼 인덱스, y = ObjectType (옛 gObjPad0), z = Team (옛 gObjPad1).
	// PS 가 b0(cbPerObject) 대신 이걸 읽는다 → 같은 DefaultPS / GBufferPS 를 일반·스키닝·오브젝트 버퍼 VS 가 같이 쓴다
	nointerpolation uint3 ObjInfo : OBJINFO;
};

#ifdef GRASS
//---------------------------------------------------------------------------------------
// 6주차 풀숲: 덤불(인스턴스) 하나 = 풀잎 여러 장. 풀잎 모양은 정점 셰이더가 만든다.
// 덤불 메시(CVIBuffer_GrassClump)의 정점은 위치가 아니라 '풀잎 매개변수'다:
//   PosL.xz    = 풀잎 뿌리 (덤불 공간),            PosL.y     = 풀잎 길이 (m)
//   NormalL.xz = 풀잎 면이 보는 방향 (덤불 공간),  NormalL.y  = 원래 휘어진 정도 (0~1)
//   TexC.x     = 폭 방향 0 왼쪽 / 1 오른쪽 / 0.5 끝, TexC.y   = 뿌리 0 → 끝 1
//   TangentU.x = 뿌리 폭 (m),                      TangentU.y = 풀잎마다 다른 난수 (0~1)
// 풀잎 = 2차 베지어 곡선 (P0 뿌리, P1 무릎, P2 끝). 끝이 가는 방향 = 위 + (원래 휨 + 바람 + 눌림)의 수평 성분.
// 인스턴스 데이터(월드 행렬)는 안 바뀐다 = GPU 상주. 바람은 시간·위치로 계산하고, 눌림은 눌림 맵(Trample.hlsl)에서 읽는다
//---------------------------------------------------------------------------------------
float GrassHash(float2 p)
{
    return frac(sin(dot(p, float2(12.9898f, 78.233f))) * 43758.5453f);
}

// 9주차 풀 색 패치: 격자점 난수를 부드럽게 보간한 값 노이즈 (덤불 위치로 읽어서 이웃 덤불끼리 비슷한 색 → 노란 풀밭·초록 풀밭이 덩어리로)
float GrassValueNoise(float2 p)
{
    const float2 i = floor(p);
    float2 f = p - i;
    f = f * f * (3.f - 2.f * f);
    const float a = GrassHash(i), b = GrassHash(i + float2(1.f, 0.f));
    const float c = GrassHash(i + float2(0.f, 1.f)), d = GrassHash(i + float2(1.f, 1.f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float3 SampleTrample(float2 xz)
{
    float3 result = float3(0.f, 0.f, 0.f);
    const float2 cell = floor((xz - gTrampleOrigin) / gTrampleTexel);
    if (gTrampleWidth > 0 && all(cell >= 0.f) && all(cell < (float)gTrampleWidth))     // 0 = 눌림 맵 없음
        result = gTrample[(uint)cell.y * gTrampleWidth + (uint)cell.x].xyz;
    return result;
}

VertexOut VS(VertexIn vin, uint instanceID : SV_InstanceID)
{
    VertexOut vout = (VertexOut)0.0f;

    ObjectData obj = LoadObjectData(instanceID);        // visible 버퍼 → 정적 오브젝트 버퍼 (slot 12 = Default 힙 정적 버퍼)
    const float4x4 world = obj.WorldMat;
    vout.ObjInfo = uint3(obj.MaterialIndex, obj.ObjectType, obj.Team);

    const float  scale = length(world[0].xyz);
    const float3 rootW = mul(float4(vin.PosL.x, 0.f, vin.PosL.z, 1.f), world).xyz;
    float2 face = mul(float3(vin.NormalL.x, 0.f, vin.NormalL.z), (float3x3)world).xz;
    face = (dot(face, face) > 1e-8f) ? normalize(face) : float2(1.f, 0.f);
    const float t    = vin.TexC.y;
    const float side = vin.TexC.x * 2.f - 1.f;
    const float rnd  = vin.TangentU.y;

    // 거리 페이드: 컬링 CS 가 MaxDistance 너머 덤불을 빼기 전에 풀잎을 줄여 갑자기 사라지지 않게
    const float dist = distance(rootW, gEyePosW);
    float fade = saturate((gGrassMaxDistance - dist) / gGrassFadeRange);
    // 9주차 LOD: 가까운 덤불(TangentU.z = 0, 풀잎 18장)과 먼 덤불(1, 넓은 풀잎 7장)을 둘 다 등록하고, 컬링 CS 가 거리로 고른다.
    // 겹치는 구간(NearEnd - LodBand ~ NearEnd)에서는 풀잎마다 난수(rnd)로 하나씩 사라지고 하나씩 나타나서 경계 선이 안 보인다
    if (gGrassNearEnd > 0.f)
    {
        const float toFar = saturate((dist - (gGrassNearEnd - gGrassLodBand)) / gGrassLodBand);   // 0 가까운 쪽 → 1 먼 쪽
        const float keep = (vin.TangentU.z < 0.5f) ? 1.f - toFar : toFar;
        fade *= saturate((keep * 1.1f - rnd) * 10.f);
    }
    const float h = vin.PosL.y * scale * fade;

    // 눌림 (탱크가 지나간 자리). smoothstep: 회복 마지막에 천천히 일어선다
    const float3 trample = SampleTrample(rootW.xz);
    const float  press = smoothstep(0.f, 1.f, trample.z);

    // 바람: 바람 방향으로 흘러가는 큰 물결(돌풍) + 풀잎마다 작은 떨림. 눌린 풀은 안 흔들린다
    const float phase = dot(rootW.xz, gWindDir) * 0.11f - gGrassTime * 1.7f;
    const float gust = 0.55f + 0.45f * sin(phase) * (0.6f + 0.4f * sin(phase * 0.37f + 1.3f));
    const float flutter = sin(gGrassTime * (4.f + 3.f * rnd) + rnd * 37.f) * 0.12f;
    float2 windH = gWindDir * (gWindStrength * gust * (0.7f + 0.6f * rnd))
                 + float2(-gWindDir.y, gWindDir.x) * (flutter * gWindStrength);
    windH *= (1.f - press);

    // 끝이 가는 방향: 위(1) + 수평 성분(원래 휨 + 바람 + 눌림). 눌림 4 = 거의 눕는다 (약 76도)
    const float2 H = face * vin.NormalL.y + windH + trample.xy * (press * 4.f);
    const float3 up = float3(0.f, 1.f, 0.f);
    float3 tipDir = normalize(float3(H.x, 1.f, H.y));
    tipDir.y = max(tipDir.y, 0.06f);        // 눌려도 땅 밑으로 안 들어가게
    tipDir = normalize(tipDir);

    // 2차 베지어: 서 있을 때는 무릎(P1)이 거의 수직이라 끝쪽만 휘고, 눌리면 무릎도 끝 방향으로 누워 뿌리부터 눕는다
    const float3 P0 = rootW;
    const float3 P1 = P0 + normalize(lerp(up, tipDir, 0.35f + 0.65f * press)) * (h * 0.5f);
    const float3 P2 = P0 + tipDir * h;
    const float  u = 1.f - t;
    const float3 center = u * u * P0 + 2.f * u * t * P1 + t * t * P2;
    const float3 along = normalize(2.f * u * (P1 - P0) + 2.f * t * (P2 - P1) + float3(0.f, 1e-5f, 0.f));

    // 폭: 면이 보는 방향에 수직인 수평 방향. 끝으로 갈수록 가늘게
    const float3 widthDir = float3(-face.y, 0.f, face.x);
    // 멀수록 넓게: 풀잎이 화면에서 1픽셀보다 가늘어지면 점으로 깜빡이고 바닥이 비쳐 보인다 (풀 렌더링에서 흔히 쓰는 방법)
    const float  farWiden = 1.f + 2.5f * saturate(dist / 80.f) + 1.5f * saturate((dist - 80.f) / 160.f);   // 9주차: 240m 까지 그려서 먼 쪽을 더 넓힌다
    const float  width = vin.TangentU.x * scale * farWiden * (1.f - t * sqrt(t)) * fade;
    const float3 posW = center + widthDir * (side * width * 0.5f);

    // 노멀: 풀잎 면 노멀을 카메라 쪽으로 돌리고(양면) 위쪽과 섞는다 (풀밭이 부드럽게 보이도록 흔히 쓰는 방법)
    float3 n = normalize(cross(widthDir, along));
    if (dot(n, gEyePosW - posW) < 0.f)
        n = -n;
    n = normalize(lerp(n, up, 0.45f));

    vout.PosW = posW;
    vout.NormalW = n;
    vout.TangentW = widthDir;
    vout.PosH = mul(float4(posW, 1.f), gViewProj);
    vout.ShadowPosH = mul(float4(posW, 1.f), gShadowTransform);

    // 색 텍스처(GrassColor.dds): 세로 = 끝(밝음, v 0) → 뿌리(어두움, v 1), 가로 = 연한 짚색 → 황금색 → 황토 → 카키 → 연두 → 초록
    // 9주차: 덤불마다 무작위로 고르던 것을 → 큰 패치(26m)·작은 패치(9m) 노이즈 + 덤불·풀잎 흔들기로. 맵(황토색 산·어두운 흙)에 맞게 노란 쪽이 더 많다
    // 눌린 풀은 끝 쪽 색(밝고 누런)으로: 꺾여 누운 풀잎은 밝게 보여 바퀴 자국이 드러난다
    const float2 clumpXZ = world[3].xz;
    const float patch = GrassValueNoise(clumpXZ / 26.f) * 0.65f + GrassValueNoise(clumpXZ / 9.f + 31.7f) * 0.35f;
    const float hue = saturate(patch * 1.35f - 0.25f + (GrassHash(clumpXZ) - 0.5f) * 0.3f + (rnd - 0.5f) * 0.14f);
    vout.TexC = float2(0.02f + 0.96f * hue, 0.01f + 0.98f * (1.f - t) * (1.f - 0.7f * press));   // 가장자리 칸 바깥(반복 샘플러가 반대쪽과 섞음)은 안 읽게
    return vout;
}
#else
VertexOut VS(VertexIn vin, uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	VertexOut vout = (VertexOut)0.0f;

#ifdef OBJECT_BUFFER
    // GPU 주도 렌더링 1단계: 오브젝트 상수를 b0 이 아니라 StructuredBuffer 에서 읽는다 (인스턴스 하나 = 오브젝트 하나)
    ObjectData obj = LoadObjectData(instanceID);   // 3단계: visible 버퍼 → 오브젝트 버퍼
    float4x4 world = obj.WorldMat;
    vout.ObjInfo = uint3(obj.MaterialIndex, obj.ObjectType, obj.Team);
#else
    float4x4 world = gWorld;
    vout.ObjInfo = uint3(gMaterialIndex, gObjPad0, gObjPad1);
#endif

	// Fetch the material data.
	MaterialData matData = gMaterialData[vout.ObjInfo.x];

#if defined(SKINNED)
    // Skinning: mesh space -> posed model space, then the usual world transform.
    // Normal/tangent use the 3x3 part (assumes no non-uniform scale in the bones).
    float4x4 skin = SkinMatrix(vin.BoneIndices, vin.BoneWeights, SKIN_PALETTE_BASE(obj));
    float3 posL     = mul(float4(vin.PosL, 1.0f), skin).xyz;
    float3 normalL  = mul(vin.NormalL, (float3x3)skin);
    float3 tangentL = mul(vin.TangentU, (float3x3)skin);
#elif defined(OBJECT_BUFFER)
    // 탱크 궤도만 ExtraIndex 로 변형 값을 가리킨다. 나머지(나무, 탱크 차체 등)는 0xFFFFFFFF → 그대로
    float3 posL     = vin.PosL;
    float3 normalL  = vin.NormalL;
    float3 tangentL = vin.TangentU;
    if (obj.ExtraIndex != 0xFFFFFFFF)
    {
        TrackDeform td = gTrackDeform[obj.ExtraIndex];
        TrackLinkMove(vertexID, td, posL, normalL, tangentL);
        posL.z += TrackSag(posL, td);
    }
#else
    // Tank track (no-op for every other mesh): first slide the links along the loop so the
    // track turns, then bend the bottom run onto the road wheels at the moved position.
    float3 posL     = vin.PosL;
    float3 normalL  = vin.NormalL;
    float3 tangentL = vin.TangentU;
    TrackDeform td = TrackDeformFromCB();
    TrackLinkMove(vertexID, td, posL, normalL, tangentL);
    posL.z += TrackSag(posL, td);
#endif

    // Transform to world space.
    float4 posW = mul(float4(posL, 1.0f), world);
    vout.PosW = posW.xyz;

    // Assumes uniform scaling; with non-uniform scaling the normal needs the inverse-transpose of the world matrix.
    vout.NormalW = mul(normalL, (float3x3)world);

	vout.TangentW = mul(tangentL, (float3x3)world);

    // Transform to homogeneous clip space.
    vout.PosH = mul(posW, gViewProj);

	// Output vertex attributes for interpolation across triangle.
#ifdef OBJECT_BUFFER
    float4 texC = float4(vin.TexC * obj.UVScaleOffset.xy + obj.UVScaleOffset.zw, 0.0f, 1.0f);   // 4x4 TexTransform 대신 스케일 + 오프셋
#else
	float4 texC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform);
#endif
	vout.TexC = mul(texC, matData.MatTransform).xy;

    // Generate projective tex-coords to project shadow map onto scene.
    vout.ShadowPosH = mul(posW, gShadowTransform);
	
    return vout;
}
#endif // GRASS

//---------------------------------------------------------------------------------------
// Object tints: terrain play area (gObjPad0 == 1) and team color (gObjPad1, Mesh.cpp).
// They used to be "+0.05 / +0.1 on the final color", picked by eye when the shader worked in
// gamma space. In linear space a constant add swamps dark pixels (0.05 linear is ~0.25 on
// screen), and the tank and terrain turned completely blue. So they are albedo multipliers
// now: they scale with the lighting just like the surface color does.
// The border line (5 units wide at radius 300) stays a flat unlit blue.
//---------------------------------------------------------------------------------------
// objType / team = VertexOut.ObjInfo.y / .z (옛 gObjPad0 / gObjPad1. PS 가 b0 을 안 읽게 VS 가 넘겨준다)
float3 ObjectAlbedoTint(float3 posW, uint objType, uint team, out bool isBorderLine)
{
    float3 tint = float3(1.0f, 1.0f, 1.0f);
    isBorderLine = false;

    if (objType == 1)
    {
        float dist = length(posW.xz);
        float radius = 300.f;
        if (dist >= radius - 5.f && dist <= radius)
            isBorderLine = true;
        // 12/22 사막 지형: 예전에는 작전 구역 안쪽을 파랗게(r x0.85, b x1.5) 했는데 모래색이 회청색으로 죽었다
        // → 안쪽은 지형 색 그대로, 바깥쪽을 조금 어둡고 덜 붉게 해서 구역 구분은 남긴다 (경계선은 그대로 파랑)
        if (dist > radius)
            tint *= float3(0.78f, 0.74f, 0.72f);
    }

    // Team colors: boosting one channel alone (r * 1.5) barely showed on the sand-colored tank,
    // so the other channels are pulled down as well to make the hue obvious.
    if (team == 1)
        tint *= float3(1.8f, 0.55f, 0.5f);       // red team
    else if (team == 2)
        tint *= float3(0.55f, 0.75f, 1.8f);      // blue team
    else if (team == 3)
        tint *= 0.65f;                  // was litColor.rgb -= 0.1

    return tint;
}

//---------------------------------------------------------------------------------------
// 12/22 사막 지형. 지형 텍스처(4096² BC7)는 어두운 회갈색이라 셰이더에서 색을 바꾼다:
//   무늬 = 텍스처 휘도 / 텍스처 평균 휘도(마지막 1x1 밉) → 텍스처의 밝고 어두운 결만 남는다
//   색   = 월드 위치 값 노이즈로 밝은 모래 · 황금 모래 · 붉은 황토 · 마른 흙을 수십 m 덩어리로 섞고,
//          작은 얼룩을 더하고, 경사가 급한 곳은 붉은 바위색 (뒤의 산과 같은 계열)
// 팔레트는 화면에서 고른 sRGB 값 → 선형으로 바꿔 쓴다 (선형 워크플로우)
//---------------------------------------------------------------------------------------
float TerrainHash(float2 p)
{
    return frac(sin(dot(p, float2(127.1f, 311.7f))) * 43758.5453f);
}

float TerrainNoise(float2 p)
{
    const float2 i = floor(p);
    float2 f = p - i;
    f = f * f * (3.f - 2.f * f);
    return lerp(lerp(TerrainHash(i), TerrainHash(i + float2(1.f, 0.f)), f.x),
                lerp(TerrainHash(i + float2(0.f, 1.f)), TerrainHash(i + float2(1.f, 1.f)), f.x), f.y);
}

float3 DesertAlbedo(float3 posW, float3 normalW, float3 texLinear, float3 texAvgLinear)
{
    const float3 lumW = float3(0.2126f, 0.7152f, 0.0722f);
    float detail = dot(texLinear, lumW) / max(dot(texAvgLinear, lumW), 1e-3f);
    detail = lerp(1.f, clamp(detail, 0.5f, 1.6f), 0.75f);

    const float n1 = TerrainNoise(posW.xz / 60.f) * 0.7f + TerrainNoise(posW.xz / 21.f + 13.1f) * 0.3f;
    const float n2 = TerrainNoise(posW.xz / 37.f + 71.3f);
    const float n3 = TerrainNoise(posW.xz / 3.5f + 5.7f);

    const float3 paleSand   = float3(0.86f, 0.72f, 0.52f);
    const float3 goldenSand = float3(0.84f, 0.65f, 0.42f);
    const float3 ochre      = float3(0.80f, 0.57f, 0.38f);
    const float3 dryDirt    = float3(0.66f, 0.54f, 0.42f);
    const float3 rock       = float3(0.70f, 0.50f, 0.38f);

    float3 c = lerp(paleSand, goldenSand, smoothstep(0.25f, 0.6f, n1));
    c = lerp(c, ochre,   smoothstep(0.55f, 0.8f, n2) * 0.7f);
    c = lerp(c, dryDirt, smoothstep(0.35f, 0.15f, n2) * 0.55f);
    c *= 0.9f + 0.2f * n3;
    c = lerp(c, rock, smoothstep(0.18f, 0.45f, 1.f - saturate(normalW.y)));
    return SRGBToLinear(c) * detail;
}

//---------------------------------------------------------------------------------------
// 6주차 바퀴 자국 (지형만). 탱크 궤도 밑 텍셀에 Compute(Trample.hlsl TRACK_MARKS)가 찍어 둔 값을 읽어
// 다져진 흙(어둡게) + 궤도 링크 무늬(진행 방향으로 0.2m 마다 홈, 노멀도 기울인다)를 알베도·노멀에 섞는다.
// 찍은 시각으로 60초 뒤부터 60초 동안 흐려진다 (맵을 매 프레임 지우지 않아도 된다)
//---------------------------------------------------------------------------------------
static const float TRACK_HOLD_SECONDS = 60.f;
static const float TRACK_FADE_SECONDS = 60.f;
static const float TRACK_LINK_PITCH   = 0.2f;

void ApplyTrackMarks(float3 posW, inout float3 albedo, inout float3 normalW)
{
    if (gTrampleWidth == 0)
        return;
    const float2 uv = (posW.xz - gTrampleOrigin) / (gTrampleTexel * gTrampleWidth);
    if (any(uv < 0.f) || any(uv > 1.f))
        return;
    const float4 mark = gTrackMarks.SampleLevel(gsamLinearClamp, uv, 0.f);
    const float age = gGrassTime - mark.w;
    const float k = mark.x * saturate(1.f - (age - TRACK_HOLD_SECONDS) / TRACK_FADE_SECONDS);
    if (k <= 0.001f)
        return;

    const float len = length(mark.yz);
    const float2 dir = (len > 1e-3f) ? mark.yz / len : float2(1.f, 0.f);
    const float phase = dot(posW.xz, dir) / TRACK_LINK_PITCH;
    const float groove = smoothstep(0.30f, 0.45f, abs(frac(phase) - 0.5f));    // 1 = 링크 사이 홈
    albedo *= lerp(1.f, 0.58f - 0.16f * groove, k);
    normalW = normalize(normalW + float3(dir.x, 0.f, dir.y) * (cos(phase * 6.2831853f) * 0.45f * k));
}

#ifdef GBUFFER
//---------------------------------------------------------------------------------------
// Deferred geometry pass: same inputs as the forward PS below, but instead of lighting
// the pixel it stores what the lighting needs into the G-Buffer (see Common.hlsl).
// Lighting happens later, once per visible pixel, in DeferredLighting.hlsl.
//---------------------------------------------------------------------------------------
GBufferOut PS(VertexOut pin)
{
	MaterialData matData = gMaterialData[pin.ObjInfo.x];
	float4 diffuseAlbedo = matData.DiffuseAlbedo;
	float4 diffuseTex = gTextureMaps[matData.DiffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear

#ifdef ALPHA_TEST
    clip(diffuseAlbedo.a - 0.1f);
#endif

    pin.NormalW = normalize(pin.NormalW);
    if (pin.ObjInfo.y == 1)     // 12/22 사막 지형
    {
        const float3 texAvg = SRGBToLinear(gTextureMaps[matData.DiffuseMapIndex].SampleLevel(gsamLinearWrap, pin.TexC, 16.f).rgb);
        diffuseAlbedo.rgb = DesertAlbedo(pin.PosW, pin.NormalW, SRGBToLinear(diffuseTex.rgb), texAvg);
    }
	float4 normalMapSample = gTextureMaps[matData.NormalMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	float3 bumpedNormalW = NormalSampleToWorldSpace(normalMapSample.rgb, pin.NormalW, pin.TangentW);

    const float shininess = (1.0f - matData.Roughness) * normalMapSample.a;
    if (pin.ObjInfo.y == 1)
        ApplyTrackMarks(pin.PosW, diffuseAlbedo.rgb, bumpedNormalW);    // 6주차: 지형 바퀴 자국

    // Tints go into the albedo (see ObjectAlbedoTint). Only the border line uses emissive (unlit blue).
    bool isBorderLine;
    diffuseAlbedo.rgb *= ObjectAlbedoTint(pin.PosW, pin.ObjInfo.y, pin.ObjInfo.z, isBorderLine);
    float  flag = isBorderLine ? GBUFFER_FLAG_UNLIT : GBUFFER_FLAG_LIT;
    float3 emissive = isBorderLine ? float3(0.f, 0.f, 1.f) : float3(0.f, 0.f, 0.f);

    GBufferOut gout;
    gout.Albedo   = float4(diffuseAlbedo.rgb, shininess);
    gout.Normal   = float4(bumpedNormalW, 0.0f);
    gout.Material = float4(matData.FresnelR0, flag);
    gout.Emissive = float4(emissive, 0.0f);
    return gout;
}

#else

float4 PS(VertexOut pin) : SV_Target
{
	// Fetch the material data.
	MaterialData matData = gMaterialData[pin.ObjInfo.x];
	float4 diffuseAlbedo = matData.DiffuseAlbedo;
	float3 fresnelR0 = matData.FresnelR0;
	float  roughness = matData.Roughness;
	uint diffuseMapIndex = matData.DiffuseMapIndex;
	uint normalMapIndex = matData.NormalMapIndex;
	
    // Dynamically look up the texture in the array.
    float4 diffuseTex = gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
    diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear
    if (pin.ObjInfo.y == 1)     // 12/22 사막 지형
    {
        const float3 texAvg = SRGBToLinear(gTextureMaps[diffuseMapIndex].SampleLevel(gsamLinearWrap, pin.TexC, 16.f).rgb);
        diffuseAlbedo.rgb = DesertAlbedo(pin.PosW, normalize(pin.NormalW), SRGBToLinear(diffuseTex.rgb), texAvg);
    }

    bool isBorderLine;
    diffuseAlbedo.rgb *= ObjectAlbedoTint(pin.PosW, pin.ObjInfo.y, pin.ObjInfo.z, isBorderLine);   // team / play area tint (linear, multiplicative)

#ifdef ALPHA_TEST
    // Discard pixel if texture alpha < 0.1.  We do this test as soon 
    // as possible in the shader so that we can potentially exit the
    // shader early, thereby skipping the rest of the shader code.
    clip(diffuseAlbedo.a - 0.1f);
#endif

	// Interpolating normal can unnormalize it, so renormalize it.
    pin.NormalW = normalize(pin.NormalW);
	
	float4 normalMapSample = gTextureMaps[normalMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	float3 bumpedNormalW = NormalSampleToWorldSpace(normalMapSample.rgb, pin.NormalW, pin.TangentW);
    if (pin.ObjInfo.y == 1)
        ApplyTrackMarks(pin.PosW, diffuseAlbedo.rgb, bumpedNormalW);    // 6주차: 지형 바퀴 자국

    if (gDebugMode == 1) {
        bumpedNormalW = bumpedNormalW * 0.5f + 0.5f;
        return float4(bumpedNormalW, 1.f);
    }
    
	// Uncomment to turn off normal mapping.
    //bumpedNormalW = pin.NormalW;

    // Vector from point being lit to eye. 
    float3 toEyeW = normalize(gEyePosW - pin.PosW);

    // Light terms.
    float4 ambient = gAmbientLight*diffuseAlbedo;

    // Only the first light casts a shadow.
    float3 shadowFactor = float3(1.0f, 1.0f, 1.0f);
    shadowFactor[0] = CalcShadowCSM(pin.PosW, pin.NormalW);     // 8주차 CSM (VS 의 ShadowPosH 는 이제 안 쓴다. 노멀 오프셋은 노멀맵 전 면 노멀로)
    if (gDebugMode == 2)
    {
        float s = shadowFactor[0];
        return float4(s, s, s, 1.f);
    }

    const float shininess = (1.0f - roughness) * normalMapSample.a;
    Material mat = { diffuseAlbedo, fresnelR0, shininess };
    float4 directLight = ComputeLighting(gLights, mat, pin.PosW,
        bumpedNormalW, toEyeW, shadowFactor);

    float4 litColor = ambient + directLight;

    // Forward point lights: every object pixel loops over every point light (count is 0 on the deferred paths)
    litColor.rgb += AccumulatePointLights(mat, pin.PosW, bumpedNormalW, toEyeW);

	// Add in specular reflections.
    float3 r = reflect(-toEyeW, bumpedNormalW);
    float4 reflectionColor = gCubeMap.Sample(gsamLinearWrap, r);
    reflectionColor.rgb = SRGBToLinear(reflectionColor.rgb);
    float3 fresnelFactor = SchlickFresnelRoughness(fresnelR0, bumpedNormalW, r, shininess);   // rough surfaces: no mirror at grazing angles
    litColor.rgb += shininess * fresnelFactor * reflectionColor.rgb;
	
    // Common convention to take alpha from diffuse albedo.
    litColor.a = diffuseAlbedo.a;
    
    if (isBorderLine)
        litColor.rgb = float3(0.f, 0.f, 1.f);
    
    
    return litColor;

}

#endif // GBUFFER


