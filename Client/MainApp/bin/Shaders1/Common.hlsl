//***************************************************************************************
// Common.hlsl by Frank Luna (C) 2015 All Rights Reserved.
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

// Include structures and functions for lighting.
#include "LightingUtil.hlsl"

struct MaterialData
{
    float4 DiffuseAlbedo;
    float3 FresnelR0;
    float Roughness;
    float4x4 MatTransform;
    uint DiffuseMapIndex;
    uint NormalMapIndex;
    uint MatPad1;
    uint MatPad2;
};

struct InstanceData
{
    float4x4 WorldMat;
    uint MaterialIndex;
    uint ObjPad0;
    uint ObjPad1;
    float ObjPad2;
};

// GPU 주도 렌더링 1단계: 오브젝트별 데이터 (112B). Engine_Struct.h 의 ObjectData 와 순서·크기가 정확히 같아야 한다.
struct ObjectData
{
    float4x4    WorldMat;       // 0
    float4      UVScaleOffset;  // 64  : uv * xy + zw (옛 gTexTransform 대신)
    uint        MaterialIndex;  // 80
    uint        ExtraIndex;     // 84  : 추가 데이터 칸 (탱크 궤도), 0xFFFFFFFF = 없음
    uint        ObjectType;     // 88  : 옛 gObjPad0 (지형 작전 구역 1, UI 모드 1~3)
    uint        Team;           // 92  : 옛 gObjPad1 (팀 색)
    float       Param;          // 96  : 옛 gObjPad2 (HP·게이지 값, 포탄 궤적 나이)
    uint        ObjPadA;        // 100
    uint        ObjPadB;        // 104
    uint        ObjPadC;        // 108
};

TextureCube gCubeMap : register(t0);
Texture2DArray gShadowMap : register(t1);   // 8주차 CSM: 캐스케이드마다 한 장 (SHADOW_CASCADE_COUNT)
#define SHADOW_CASCADE_COUNT 3                  // Engine_Config.h 와 같게

// An array of textures, which is only supported in shader model 5.1+.  Unlike Texture2DArray, the textures
// in this array can be different sizes and formats, making it more flexible than texture arrays.
Texture2D gTextureMaps[500] : register(t2);

// Put in space1, so the texture array does not overlap with these resources.  
// The texture array will occupy registers t0, t1, ..., t3 in space0. 
StructuredBuffer<MaterialData> gMaterialData : register(t0, space1);
StructuredBuffer<InstanceData> gInstanceData : register(t1, space1);
// GPU 주도 렌더링 1단계: 오브젝트 데이터 (DefaultRS slot 12, 루트 SRV, 정점 셰이더만). t2 space1 은 gPointLights 가 쓰고 있어서 t5
// OBJECT_BUFFER 로 컴파일한 VS 만 읽는다: gObjectData[gObjectBase + SV_InstanceID]
StructuredBuffer<ObjectData> gObjectData : register(t5, space1);

// 이번 Draw 의 첫 오브젝트 칸 (DefaultRS slot 13, 루트 상수 1개).
// SV_InstanceID 는 DrawIndexedInstanced 의 StartInstanceLocation 과 상관없이 항상 0 부터 세기 때문에 시작 칸을 따로 넘긴다
cbuffer cbObjectBase : register(b4)
{
    uint gObjectBase;
};

// GPU 주도 렌더링 3단계: 컬링 CS 가 보이는 인스턴스의 오브젝트 칸 번호만 앞에서부터 채운 버퍼 (DefaultRS slot 15, 루트 SRV, VS 만).
// gObjectBase 는 이제 이 버퍼 안의 위치(인자의 ObjectBase)라서 오브젝트 데이터는 한 번 더 거쳐서 읽는다
StructuredBuffer<uint> gVisibleObjects : register(t7, space1);

ObjectData LoadObjectData(uint instanceID)
{
    return gObjectData[gVisibleObjects[gObjectBase + instanceID]];
}

// 6주차 지면 상수 (DefaultRS slot 16, 루트 상수 12개). CRenderer::Bind_GrassParams 의 GRASS_CONSTANTS 와 순서가 같아야 한다
// 풀 VS(바람·눌림)와 지형 PS(바퀴 자국: 맵 위치·크기, 시간)가 같이 읽는다
cbuffer cbGrass : register(b5)
{
    float2 gWindDir;            // 월드 xz, 정규화됨
    float  gWindStrength;       // 풀잎 끝이 밀리는 정도 (풀잎 길이 대비)
    float  gGrassMaxDistance;   // 컬링 CS 가 이 너머 덤불을 뺀다 → 그 전에 줄여서 안 보이게
    float2 gTrampleOrigin;      // 눌림 맵 (최소 x, 최소 z)
    float  gTrampleTexel;       // 텍셀 하나 (m)
    uint   gTrampleWidth;       // 한 변 텍셀 수. 0 = 눌림 맵 없음
    float  gGrassFadeRange;
    float  gGrassTime;          // 바람 위상 (초)
    float  gGrassNearEnd;       // 9주차 풀 LOD: 가까운 덤불이 끝나는 거리 (0 = LOD 없음)
    float  gGrassLodBand;       // 가까운 → 먼 덤불로 풀잎이 하나씩 바뀌는 구간 길이
};

// 6주차 바퀴 자국 맵 (DefaultRS slot 18, 테이블): x 진하기, yz 탱크 진행 방향, w 찍은 시각(gGrassTime 기준). 눌림 맵과 같은 600m 를 덮는다
Texture2D gTrackMarks : register(t9, space1);

#ifdef GRASS

// 풀 눌림 맵 (DefaultRS slot 17): xy 눕는 방향(월드 xz), z 눌린 정도 0~1. Trample.hlsl 이 매 프레임 회복 + 탱크 발자국
StructuredBuffer<float4> gTrample : register(t8, space1);
#endif

#ifdef SKINNED
// Week 3 skinning. Bone palette of the character being drawn (DefaultRS slot 10, root SRV).
// gBonePalette[i] = Offset[i] * Global[i]: mesh space -> bone space -> posed model space.
// Transposed on the CPU like every other matrix here (HLSL default is column_major).
StructuredBuffer<float4x4> gBonePalette : register(t3, space1);

// Blend the (up to) 4 bone matrices by weight, then transform the vertex once.
// Same result as transforming by each bone and blending the positions, but one mul per attribute.
// paletteBase: 오브젝트 버퍼 경로는 slot 10 이 팔레트 버퍼 시작이라 캐릭터 구간의 첫 칸(ObjectData.ExtraIndex)을 더한다. 예전 경로는 0
float4x4 SkinMatrix(uint4 boneIndices, float4 boneWeights, uint paletteBase)
{
    return gBonePalette[paletteBase + boneIndices.x] * boneWeights.x
         + gBonePalette[paletteBase + boneIndices.y] * boneWeights.y
         + gBonePalette[paletteBase + boneIndices.z] * boneWeights.z
         + gBonePalette[paletteBase + boneIndices.w] * boneWeights.w;
}

#ifdef OBJECT_BUFFER
    #define SKIN_PALETTE_BASE(obj) (obj.ExtraIndex)
#else
    #define SKIN_PALETTE_BASE(obj) (0u)
#endif
#endif


SamplerState gsamPointWrap : register(s0);
SamplerState gsamPointClamp : register(s1);
SamplerState gsamLinearWrap : register(s2);
SamplerState gsamLinearClamp : register(s3);
SamplerState gsamAnisotropicWrap : register(s4);
SamplerState gsamAnisotropicClamp : register(s5);
SamplerComparisonState gsamShadow : register(s6);

// Constant data that varies per frame.
cbuffer cbPerObject : register(b0)
{
    float4x4 gWorld;
    float4x4 gTexTransform;
    uint gMaterialIndex;
    uint gObjPad0;
    uint gObjPad1;
    float gObjPad2;

    // Tank track bending. Filled in only for the two track meshes.
    float4 gTrackSagA;      // road wheel 1..4 vertical travel, in model units
    float4 gTrackSagB;      // road wheel 5..7, w = on/off
    float4 gTrackParam;     // x = front wheel local x, y = rear wheel local x,
                            // z = wheel axle line local z, w = top run local z
    float4 gTrackLink;      // track link movement: x = phase in links [0, 1), y = link count,
                            // z = first float of this track in gTrackRig, w = on/off
};

// 탱크 궤도 변형 값 4개 (64B). Engine_Struct.h 의 TrackDeformData 와 순서·크기가 같아야 한다.
// b0 경로는 TrackDeformFromCB() 로, 오브젝트 버퍼 경로는 gTrackDeform[obj.ExtraIndex] 로 만든다
struct TrackDeform
{
    float4 SagA;
    float4 SagB;
    float4 Param;
    float4 Link;
};

TrackDeform TrackDeformFromCB()
{
    TrackDeform td;
    td.SagA  = gTrackSagA;
    td.SagB  = gTrackSagB;
    td.Param = gTrackParam;
    td.Link  = gTrackLink;
    return td;
}

// GPU 주도 렌더링: 궤도 메시만 쓰는 추가 데이터 (DefaultRS slot 14, 루트 SRV, 정점 셰이더만).
// ObjectData.ExtraIndex 가 이 버퍼의 칸 번호. 0xFFFFFFFF 면 변형 없음
StructuredBuffer<TrackDeform> gTrackDeform : register(t6, space1);

// Tank track rig, one buffer for every tank (CGameInstance::Create_TrackRigBuffer, DefaultRS slot 11).
// Per track, in floats: raw pin path (x, z) * count | even pin path (x, z) * count | anchor per vertex.
StructuredBuffer<float> gTrackRig : register(t4, space1);

//---------------------------------------------------------------------------------------
// Makes the track look like it is turning by sliding every link along the track loop.
// (Same method as C:\Dev\DX12Lab Shaders/TrackDeform.hlsl, but in the vertex shader and in
//  this engine's track-local space: x = length (+ towards the back), z = height (+ down).)
//
// The M1A2 track is ~3300 separately modelled pieces, and the UVs repeat per link, so a UV
// scroll would only slide the texture inside each link. Instead each piece is moved as a
// rigid body along the loop of link pins. Links repeat every pitch, so moving by the
// fractional part of (distance / pitch) is enough: when the phase wraps 1 -> 0 every link
// is exactly where the next one was, and the picture continues seamlessly.
//
// "anchor" = where the piece sits on the loop, counted in links (not metres), so moving by
// exactly 1 lands on the next link even around the sprocket and the idler.
// The source mesh has uneven link spacing (bunched links and a two-link gap on the top run),
// so pieces go FROM the raw pin path TO an evenly re-spaced path; that fixes the rest pose
// and the motion in one step (baked by Client/Tools/TrackRigBaker).
//---------------------------------------------------------------------------------------
float2 TrackPin(uint pathBase, int count, int i)
{
    const int k = ((i % count) + count) % count;    // closed loop: wrap the pin number
    return float2(gTrackRig[pathBase + k * 2], gTrackRig[pathBase + k * 2 + 1]);
}

// Point and direction at loop position u (in links). The point is a straight lerp between
// pins; the direction blends per-pin directions so links do not kink at every pin on the curves.
void TrackSamplePath(uint pathBase, int count, float u, out float2 position, out float2 tangent)
{
    const float cell = floor(u);
    const int   i    = (int)cell;
    const float t    = u - cell;

    position = lerp(TrackPin(pathBase, count, i), TrackPin(pathBase, count, i + 1), t);

    const float2 tangentA = normalize(TrackPin(pathBase, count, i + 1) - TrackPin(pathBase, count, i - 1));
    const float2 tangentB = normalize(TrackPin(pathBase, count, i + 2) - TrackPin(pathBase, count, i));
    tangent = normalize(lerp(tangentA, tangentB, t));
}

// Rotates v by the rotation that turns direction 'from' into direction 'to' (2D).
float2 TrackRotateLike(float2 v, float2 from, float2 to)
{
    const float c = dot(from, to);
    const float s = from.x * to.y - from.y * to.x;
    return float2(v.x * c - v.y * s, v.x * s + v.y * c);
}

void TrackLinkMove(uint vertexID, TrackDeform td, inout float3 posL, inout float3 normalL, inout float3 tangentL)
{
    if (td.Link.w < 0.5f)
        return;

    const int  count      = (int)td.Link.y;
    const uint rawBase    = (uint)td.Link.z;
    const uint evenBase   = rawBase + (uint)count * 2;
    const uint anchorBase = rawBase + (uint)count * 4;

    // The piece moves as one rigid body: every vertex of it has the same anchor.
    const float anchor = gTrackRig[anchorBase + vertexID];

    float2 fromPosition, fromTangent, toPosition, toTangent;
    TrackSamplePath(rawBase,  count, anchor,                fromPosition, fromTangent);
    TrackSamplePath(evenBase, count, anchor + td.Link.x, toPosition,   toTangent);

    posL.xz     = toPosition + TrackRotateLike(posL.xz - fromPosition, fromTangent, toTangent);
    normalL.xz  = TrackRotateLike(normalL.xz,  fromTangent, toTangent);
    tangentL.xz = TrackRotateLike(tangentL.xz, fromTangent, toTangent);
}

//---------------------------------------------------------------------------------------
// Bends the tank track so its bottom run follows the road wheels.
//
// The track mesh sits in its own space: local +x runs towards the back of the tank and
// local +z points DOWN, so the bottom run is at gTrackParam.w and the top run at .z.
// The seven road wheels sit between gTrackParam.x (front) and .y (rear); their suspension
// travel arrives in gTrackSagA/B as a model-space Y offset, so moving a vertex down means
// adding to local z. Returns the offset to add to PosL.z.
//---------------------------------------------------------------------------------------
float TrackSag(float3 posL, TrackDeform td)
{
    if (td.SagB.w < 0.5f)
        return 0.0f;

    float sags[7] =
    {
        td.SagA.x, td.SagA.y, td.SagA.z, td.SagA.w,
        td.SagB.x, td.SagB.y, td.SagB.z
    };

    float spacing = (td.Param.y - td.Param.x) / 6.0f;

    // Position along the wheel line, in wheel units (0 = front wheel, 6 = rear wheel).
    float t = (posL.x - td.Param.x) / spacing;

    int   i = (int) floor(clamp(t, 0.0f, 5.0f));
    float f = saturate(t - (float) i);
    float sag = lerp(sags[i], sags[i + 1], f);

    // Past the end wheels the track wraps around the sprocket and the idler, and both of
    // those are bolted to the hull - so fade the movement out over one wheel spacing.
    float endFade = saturate(t + 1.0f) * saturate(7.0f - t);

    // Everything from the wheel axle line downwards has to move with the wheel by the full
    // amount, otherwise the wheels poke out through the side of the track. Only above that
    // line does it fade out, up to the top run which rests on the return rollers and must
    // not move at all.
    float height = saturate((posL.z - td.Param.w) / (td.Param.z - td.Param.w));

    return -sag * endFade * height;
}

cbuffer cbPass : register(b1)
{
    float4x4 gView;
    float4x4 gInvView;
    float4x4 gProj;
    float4x4 gInvProj;
    float4x4 gViewProj;
    float4x4 gInvViewProj;
    float4x4 gShadowTransform;
    float3 gEyePosW;
    float cbPerObjectPad1;
    float2 gRenderTargetSize;
    float2 gInvRenderTargetSize;
    float gNearZ;
    float gFarZ;
    float gTotalTime;
    float gDeltaTime;
    float4 gAmbientLight;

    // Indices [0, NUM_DIR_LIGHTS) are directional lights;
    // indices [NUM_DIR_LIGHTS, NUM_DIR_LIGHTS+NUM_POINT_LIGHTS) are point lights;
    // indices [NUM_DIR_LIGHTS+NUM_POINT_LIGHTS, NUM_DIR_LIGHTS+NUM_POINT_LIGHT+NUM_SPOT_LIGHTS)
    // are spot lights for a maximum of MaxLights per object.
    Light gLights[MaxLights];

    // 8주차 CSM (Engine_Struct.h PassConstants 끝과 같은 순서). 메인 카메라 칸에만 들어 있다
    float4x4 gShadowCascades[SHADOW_CASCADE_COUNT];  // 월드 → 캐스케이드 i 의 (u, v, 깊이)
    float4 gCascadeSplits;                          // xyz = 캐스케이드 i 가 끝나는 뷰 깊이, w = 그림자 거리
    float4 gCascadeTexel;                           // xyz = 캐스케이드 i 텍셀의 월드 크기, w = 1 / 그림자맵 크기
    float4 gShadowParams;                           // x = PCF 반경 (0 = 1탭, 1 = 3x3, 2 = 5x5, 3 = 7x7. F3 키)
};

cbuffer cbDebug : register(b2)
{ uint gDebugMode; }

//---------------------------------------------------------------------------------------
// Linear workflow (gamma correction)
// Color textures and the sky cube map are stored in sRGB (gamma ~2.2, more precision in the
// darks for the eye). Lighting math (N.L, adding lights, blending) is only correct on linear
// values, so color samples are decoded here, everything is lit / blended / tonemapped in
// linear space, and CompositePS encodes back to sRGB right before the back buffer.
// Normal maps, roughness, depth etc. are data, not color: never decode those.
// (Exact sRGB curve: a short linear piece near black + a 2.4 power. ~= pow(c, 2.2))
//---------------------------------------------------------------------------------------
float3 SRGBToLinear(float3 c)
{
    return (c <= 0.04045f) ? c / 12.92f : pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);
}

float3 LinearToSRGB(float3 c)
{
    c = saturate(c);
    return (c <= 0.0031308f) ? c * 12.92f : 1.055f * pow(c, 1.0f / 2.4f) - 0.055f;
}

//---------------------------------------------------------------------------------------
// Deferred G-Buffer (Engine_Config.h GBUFFER_*). Written by Default.hlsl / Default3.hlsl
// with GBUFFER defined, read by DeferredLighting.hlsl.
//   SV_Target0 albedo   RGBA8   : rgb = diffuse albedo, a = shininess
//   SV_Target1 normal   RGBA16F : xyz = world normal (after normal mapping, not renormalized,
//                                 same value the forward path feeds into ComputeLighting)
//   SV_Target2 material RGBA8   : rgb = FresnelR0, a = lighting flag below
//   SV_Target3 emissive RGBA16F : rgb = color added after lighting (team tint, border line)
//---------------------------------------------------------------------------------------
struct GBufferOut
{
    float4 Albedo   : SV_Target0;
    float4 Normal   : SV_Target1;
    float4 Material : SV_Target2;
    float4 Emissive : SV_Target3;
};

// Lighting flag in material.a. RGBA8 stores 0.5 as 128/255, so the reader compares with 0.25 / 0.75.
#define GBUFFER_FLAG_LIT        0.0f    // shadow + lights + cube map reflection (Default.hlsl)
#define GBUFFER_FLAG_NO_SHADOW  0.5f    // lights only, no shadow, no reflection (Default3.hlsl = PosNor)
#define GBUFFER_FLAG_UNLIT      1.0f    // emissive only (the blue border line)

//---------------------------------------------------------------------------------------
// Dynamic point lights (CLightMgr: muzzle flash, explosion, P-key test lights).
// One buffer, read by every render path:
//   Forward          : DefaultRS slot 8 (count) / slot 9 (buffer), looped in Default/Default3 PS
//   Deferred (1)     : DeferredLightingRS slot 6 / 7, looped in the fullscreen lighting pass
//   Deferred (2)     : same slots, one screen rect per light (DeferredLighting.hlsl POINT_LIGHT_VOLUME)
// The renderer sets the count to 0 for the paths that should not loop here.
//---------------------------------------------------------------------------------------
StructuredBuffer<Light> gPointLights : register(t2, space1);

cbuffer cbPointLights : register(b3)
{
    uint gPointLightCount;
};

float3 AccumulatePointLights(Material mat, float3 pos, float3 normal, float3 toEye)
{
    float3 result = 0.0f;
    for (uint i = 0; i < gPointLightCount; ++i)
        result += ComputePointLight(gPointLights[i], mat, pos, normal, toEye);
    return result;
}

//---------------------------------------------------------------------------------------
// Transforms a normal map sample to world space.
//---------------------------------------------------------------------------------------
float3 NormalSampleToWorldSpace(float3 normalMapSample, float3 unitNormalW, float3 tangentW)
{
	// Uncompress each component from [0,1] to [-1,1].
    float3 normalT = 2.0f * normalMapSample - 1.0f;

	// Build orthonormal basis.
    float3 N = unitNormalW;
    float3 T = normalize(tangentW - dot(tangentW, N) * N);
    float3 B = cross(N, T);

    float3x3 TBN = float3x3(T, B, N);

	// Transform from tangent space to world space.
    float3 bumpedNormalW = mul(normalT, TBN);

    return normalize(bumpedNormalW);    // 8주차: 다시 정규화 (텍스처 압축·보간으로 길이가 1 에서 조금씩 벗어난다. 조명·반사·노멀 오프셋 그림자가 길이 1 을 가정)
}

//---------------------------------------------------------------------------------------
// 8주차 CSM (Cascaded Shadow Maps). 그림자맵은 Texture2DArray, 캐스케이드 i = 배열 칸 i.
//   1) 뷰 깊이로 캐스케이드를 고른다 (gCascadeSplits: 캐스케이드 i 가 끝나는 깊이)
//   2) 받는 쪽 위치를 노멀 방향으로 그 캐스케이드 텍셀 크기만큼 민다 (normal offset: 비스듬한 면의 acne 방지)
//   3) 3x3 PCF (SampleCmp 한 번 = 하드웨어 2x2 비교 + 선형 보간)
//   4) 구간 끝 10% 에서 다음 캐스케이드와 섞고, 마지막 구간 끝에서는 '빛 받음'으로 옅어진다 (경계선이 안 보이게)
//---------------------------------------------------------------------------------------
static const float SHADOW_BLEND_BAND_HLSL = 0.1f;       // Engine_Config.h SHADOW_BLEND_BAND
static const float SHADOW_NORMAL_OFFSET_HLSL = 1.5f;    // Engine_Config.h SHADOW_NORMAL_OFFSET

float ShadowViewDepth(float3 posW)
{
    return mul(float4(posW, 1.0f), gView).z;    // 메인 패스의 gView = 카메라
}

uint ShadowCascadeIndex(float viewZ)
{
    uint c = 0;
    [unroll]
    for (uint i = 0; i < SHADOW_CASCADE_COUNT - 1; ++i)
        c += (viewZ > gCascadeSplits[i]) ? 1u : 0u;
    return c;
}

float SampleCascadePCF(float3 posW, uint c)
{
    float3 uvz = mul(float4(posW, 1.0f), gShadowCascades[c]).xyz;   // 직교라 w = 1
    if (any(uvz.xy < 0.0f) || any(uvz.xy > 1.0f) || uvz.z > 1.0f)
        return 1.0f;    // 이 캐스케이드 밖 (구가 구간을 감싸니 보통은 안 생긴다)

    // PCF: (2R+1)² 번 비교해 평균. R 은 F3 키로 바꾸는 측정용 값이라 루프를 펼치지 않는다
    const float dx = gCascadeTexel.w;
    const int R = (int)gShadowParams.x;
    float percentLit = 0.0f;
    [loop]
    for (int y = -R; y <= R; ++y)
    {
        [loop]
        for (int x = -R; x <= R; ++x)
            percentLit += gShadowMap.SampleCmpLevelZero(gsamShadow, float3(uvz.xy + float2(x, y) * dx, c), uvz.z).r;
    }
    return percentLit / float((2 * R + 1) * (2 * R + 1));
}

// posW: 받는 점, normalW: 그 점의 노멀 (정규화. 없으면 0). 반환 1 = 빛 받음, 0 = 그림자
float CalcShadowCSM(float3 posW, float3 normalW)
{
    const float viewZ = ShadowViewDepth(posW);
    const float shadowFar = gCascadeSplits.w;
    if (viewZ >= shadowFar || shadowFar <= 0.0f)
        return 1.0f;

    const uint c = ShadowCascadeIndex(viewZ);
    float lit = SampleCascadePCF(posW + normalW * (gCascadeTexel[c] * SHADOW_NORMAL_OFFSET_HLSL), c);

    // 구간 끝에서 다음 캐스케이드(마지막이면 '빛 받음')와 섞는다
    const float start = (c == 0) ? 0.0f : gCascadeSplits[c - 1];
    const float end = gCascadeSplits[c];
    const float band = (end - start) * SHADOW_BLEND_BAND_HLSL;
    const float t = saturate((viewZ - (end - band)) / max(band, 1e-3f));
    if (t > 0.0f)
    {
        float next = 1.0f;
        if (c + 1 < SHADOW_CASCADE_COUNT)
            next = SampleCascadePCF(posW + normalW * (gCascadeTexel[c + 1] * SHADOW_NORMAL_OFFSET_HLSL), c + 1);
        lit = lerp(lit, next, t);
    }
    return lit;
}

// 한 번만 비교 (연기 레이마칭처럼 점이 많고 노멀이 없을 때)
float CalcShadowCSMPoint(float3 posW)
{
    const float viewZ = ShadowViewDepth(posW);
    if (viewZ >= gCascadeSplits.w)
        return 1.0f;
    const uint c = ShadowCascadeIndex(viewZ);
    float3 uvz = mul(float4(posW, 1.0f), gShadowCascades[c]).xyz;
    if (any(uvz.xy < 0.0f) || any(uvz.xy > 1.0f) || uvz.z > 1.0f)
        return 1.0f;
    return gShadowMap.SampleCmpLevelZero(gsamShadow, float3(uvz.xy, c), uvz.z).r;
}

// 디버그 보기 7: 캐스케이드 색 (빨강 0, 초록 1, 파랑 2, 그림자 거리 밖 회색)
float3 ShadowCascadeDebugColor(float3 posW)
{
    const float viewZ = ShadowViewDepth(posW);
    if (viewZ >= gCascadeSplits.w)
        return float3(0.5f, 0.5f, 0.5f);
    const uint c = ShadowCascadeIndex(viewZ);
    return (c == 0) ? float3(1.0f, 0.25f, 0.25f) : ((c == 1) ? float3(0.25f, 1.0f, 0.25f) : float3(0.3f, 0.45f, 1.0f));
}

