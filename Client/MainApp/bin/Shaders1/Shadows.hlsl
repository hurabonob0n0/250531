//***************************************************************************************
// Shadows.hlsl by Frank Luna (C) 2015 All Rights Reserved.
//***************************************************************************************

// Include common HLSL code.
#include "Common.hlsl"

struct VertexIn
{
	float3 PosL    : POSITION;
	float2 TexC    : TEXCOORD;
#ifdef SKINNED
	uint4  BoneIndices : BLENDINDEX;
	float4 BoneWeights : BLENDWEIGHT;
#endif
};

struct VertexOut
{
	float4 PosH    : SV_POSITION;
	float2 TexC    : TEXCOORD;
	nointerpolation uint MaterialIndex : MATINDEX;	// PS 가 b0 대신 이걸 읽는다 (Default.hlsl 의 ObjInfo.x 와 같은 이유)
};

VertexOut VS(VertexIn vin, uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	VertexOut vout = (VertexOut)0.0f;

#ifdef OBJECT_BUFFER
    // GPU 주도 렌더링 1단계: 그림자도 같은 오브젝트 버퍼에서 읽는다 (Default.hlsl VS 와 같은 칸)
    ObjectData obj = LoadObjectData(instanceID);   // 3단계: visible 버퍼 → 오브젝트 버퍼
    float4x4 world = obj.WorldMat;
    vout.MaterialIndex = obj.MaterialIndex;
#else
    float4x4 world = gWorld;
    vout.MaterialIndex = gMaterialIndex;
#endif

	MaterialData matData = gMaterialData[vout.MaterialIndex];

#if defined(SKINNED)
    // The shadow has to follow the animated pose too (same skinning as Default.hlsl).
    float3 posL = mul(float4(vin.PosL, 1.0f), SkinMatrix(vin.BoneIndices, vin.BoneWeights, SKIN_PALETTE_BASE(obj))).xyz;
#elif defined(OBJECT_BUFFER)
    float3 posL = vin.PosL;
    if (obj.ExtraIndex != 0xFFFFFFFF)   // 탱크 궤도: Default.hlsl 과 같은 변형 (그림자가 궤도와 맞도록)
    {
        TrackDeform td = gTrackDeform[obj.ExtraIndex];
        float3 unusedNormal = float3(0.f, 0.f, 0.f), unusedTangent = float3(0.f, 0.f, 0.f);
        TrackLinkMove(vertexID, td, posL, unusedNormal, unusedTangent);
        posL.z += TrackSag(posL, td);
    }
#else
    // Same link movement and bend as Default.hlsl, otherwise the track shadow would not match the track.
    float3 posL = vin.PosL;
    float3 unusedNormal = float3(0.f, 0.f, 0.f), unusedTangent = float3(0.f, 0.f, 0.f);
    TrackDeform td = TrackDeformFromCB();
    TrackLinkMove(vertexID, td, posL, unusedNormal, unusedTangent);
    posL.z += TrackSag(posL, td);
#endif

    // Transform to world space.
    float4 posW = mul(float4(posL, 1.0f), world);

    // Transform to homogeneous clip space.
    vout.PosH = mul(posW, gViewProj);

	// Output vertex attributes for interpolation across triangle.
#ifdef OBJECT_BUFFER
    float4 texC = float4(vin.TexC * obj.UVScaleOffset.xy + obj.UVScaleOffset.zw, 0.0f, 1.0f);
#else
	float4 texC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform);
#endif
	vout.TexC = mul(texC, matData.MatTransform).xy;
	
    return vout;
}

// This is only used for alpha cut out geometry, so that shadows 
// show up correctly.  Geometry that does not need to sample a
// texture can use a NULL pixel shader for depth pass.
void PS(VertexOut pin) 
{
	// Fetch the material data.
	MaterialData matData = gMaterialData[pin.MaterialIndex];
	float4 diffuseAlbedo = matData.DiffuseAlbedo;
    uint diffuseMapIndex = matData.DiffuseMapIndex;
	
	// Dynamically look up the texture in the array.
	diffuseAlbedo *= gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);

#ifdef ALPHA_TEST
    // Discard pixel if texture alpha < 0.1.  We do this test as soon 
    // as possible in the shader so that we can potentially exit the
    // shader early, thereby skipping the rest of the shader code.
    clip(diffuseAlbedo.a - 0.1f);
#endif
}


