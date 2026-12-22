#pragma once
#include "Engine_Macro.h"
#include <d3d12.h>
#include <DirectXMath.h>
#include "Engine_Config.h"
#if USE_ASSIMP_BAKE
#include <assimp/material.h>
#endif

#define MaxLights 16

using namespace DirectX;

static const int gNumFrameResources = 3;

namespace Engine
{

	struct ENGINE_DLL ObjectConstants
	{
		XMFLOAT4X4 World = XMFLOAT4X4{};
		XMFLOAT4X4 TexTransform = XMFLOAT4X4{};
		UINT     MaterialIndex = 0;
		UINT     ObjPad0 = 0;
		UINT     ObjPad1 = 0;
		float     ObjPad2 = 0;

		/* Tank track bending. Only the two track meshes fill these in; every other mesh
		   leaves TrackSagB.w at 0, which switches the whole thing off in the shader.
		   See CTank::Update_Track_Sag and TrackSag() in Shaders1/Common.hlsl. */
		XMFLOAT4 TrackSagA = XMFLOAT4{};   /* road wheel 1..4 vertical travel, model units */
		XMFLOAT4 TrackSagB = XMFLOAT4{};   /* road wheel 5..7, w = on/off */
		XMFLOAT4 TrackParam = XMFLOAT4{};  /* x = front wheel local x, y = rear wheel local x,
		                                      z = top run local z, w = bottom run local z */

		/* Track link movement (makes the track look like it turns). x = phase in links [0, 1),
		   y = link count, z = first float of this track's rig in gTrackRig, w = on/off.
		   See CTank::Update_Track_Motion and TrackLinkMove() in Shaders1/Common.hlsl. */
		XMFLOAT4 TrackLink = XMFLOAT4{};
	};

	/* GPU 주도 렌더링 1단계: 오브젝트별 데이터. FrameResource 마다 StructuredBuffer<ObjectData> 하나에 모으고,
	   셰이더는 gObjects[gObjectBase + SV_InstanceID] 로 읽는다. ObjectConstants / InstanceData 를 대체할 예정.
	   StructuredBuffer 는 sizeof 가 그대로 stride 이므로 Shaders1/Common.hlsl 의 ObjectData 와 순서·크기가 정확히 같아야 한다.
	   대부분의 오브젝트가 쓰는 작은 값만 여기 둔다. 크고 드문 값(탱크 궤도 64B)은 ExtraIndex 로 다른 버퍼를 가리킨다. */
	struct ENGINE_DLL ObjectData
	{
		XMFLOAT4X4 World = XMFLOAT4X4{};						/* 0   */
		XMFLOAT4   UVScaleOffset = XMFLOAT4{ 1.f, 1.f, 0.f, 0.f };	/* 64  : uv * xy + zw. 이펙트 스프라이트 시트, UI. 옛 TexTransform(4x4) 대신 */
		UINT       MaterialIndex = 0;							/* 80  */
		UINT       ExtraIndex = 0xFFFFFFFF;					/* 84  : 추가 데이터 버퍼 칸 (탱크 궤도). 0xFFFFFFFF = 없음 */
		UINT       ObjectType = 0;							/* 88  : 옛 ObjPad0. 지형 작전 구역 1, UI 모드 1~3 */
		UINT       Team = 0;								/* 92  : 옛 ObjPad1. 팀 색 (Mesh.cpp), UI */
		float      Param = 0.f;								/* 96  : 옛 ObjPad2. HP·팀 게이지 값(UI), 포탄 궤적 나이 */
		UINT       Pad0 = 0;								/* 100 */
		UINT       Pad1 = 0;								/* 104 */
		UINT       Pad2 = 0;								/* 108 */
	};
	static_assert(sizeof(ObjectData) == 112, "ObjectData 크기가 Common.hlsl 과 달라짐");
	static_assert(sizeof(ObjectData) % 16 == 0, "ObjectData 는 16바이트 배수로");

	/* GPU 주도 렌더링: 탱크 궤도 메시만 쓰는 추가 데이터 (64B). ObjectData.ExtraIndex 가 이 버퍼의 칸을 가리킨다.
	   값의 뜻은 위 ObjectConstants 의 TrackSagA/B, TrackParam, TrackLink 와 같다. Shaders1/Common.hlsl 의 TrackDeform 과 순서·크기가 같아야 한다 */
	struct ENGINE_DLL TrackDeformData
	{
		XMFLOAT4 SagA = XMFLOAT4{};		/* 0  */
		XMFLOAT4 SagB = XMFLOAT4{};		/* 16 : w = on/off */
		XMFLOAT4 Param = XMFLOAT4{};	/* 32 */
		XMFLOAT4 Link = XMFLOAT4{};		/* 48 : w = on/off */
	};
	static_assert(sizeof(TrackDeformData) == 64, "TrackDeformData 크기가 Common.hlsl 과 달라짐");

	/* GPU 주도 렌더링 3단계: 컬링 CS 입력 하나 (= 한 패스에서 검사할 인스턴스 하나). 32B, Shaders1/Cull.hlsl 의 CullInstance 와 같아야 한다 */
	struct ENGINE_DLL CullInstance
	{
		XMFLOAT4	WorldSphere;	/* 0  : 월드 공간 경계 구 (xyz 중심, w 반지름) */
		UINT		ObjectIndex;	/* 16 : 오브젝트 버퍼 칸 */
		UINT		ArgIndex;		/* 20 : 인자 버퍼 칸 (보이면 그 인자의 InstanceCount 를 1 올린다) */
		UINT		VisibleBase;	/* 24 : = 그 인자의 ObjectBase. 보이는 칸 번호를 visible[VisibleBase + slot] 에 쓴다 */
		UINT		DistanceRange;	/* 28 : 거리 LOD (풀). 아래 16비트 = 최대 거리, 위 16비트 = 최소 거리 (둘 다 half, 0 = 제한 없음).
									        카메라에서 최대보다 멀거나 최소보다 가까우면 안 그린다 (9주차: 풀 가까운/먼 덤불 두 단계) */
	};
	static_assert(sizeof(CullInstance) == 32, "CullInstance 크기가 Cull.hlsl 과 달라짐");

	/* 9주차 전투 이펙트 파티클 하나 (GPU 로 올리는 이번 프레임 상태). 64B, Shaders1/Particle.hlsl 의 Particle 과 같아야 한다 */
	struct ENGINE_DLL ParticleGPU
	{
		XMFLOAT3	Position;		/* 0  : 월드 위치 */
		float		Size;			/* 12 : 지름 (m) */
		XMFLOAT3	Velocity;		/* 16 : 지금 속도 (불꽃 튐은 이 방향으로 늘인다) */
		float		Rotation;		/* 28 : 화면에서 돌린 각 (라디안) */
		XMFLOAT4	Color;			/* 32 : rgb 색 (HDR 가능), a 불투명도 배수 */
		float		Age;			/* 48 : 수명 대비 0 → 1 */
		UINT		Type;			/* 52 : PARTICLE_TYPE (모양과 색 변화) */
		float		Stretch;		/* 56 : 속도 방향으로 늘이는 정도 (초) */
		float		Seed;			/* 60 : 모양 노이즈 난수 */
	};
	static_assert(sizeof(ParticleGPU) == 64, "ParticleGPU 크기가 Particle.hlsl 과 달라짐");

	/* 8주차 디버그 선 정점 하나 (월드 좌표). 32B, Shaders1/DebugLine.hlsl 의 DebugVertex 와 같아야 한다 */
	struct ENGINE_DLL DebugLineVertex
	{
		XMFLOAT3	Pos;
		float		Pad;
		XMFLOAT4	Color;			/* HDR RT 에 그린다. 1 넘으면 Bloom 이 번진다 */
	};
	static_assert(sizeof(DebugLineVertex) == 32, "DebugLineVertex 크기가 DebugLine.hlsl 과 달라짐");

	/* 풀숲 (6주차): 풀을 누르는 것 하나 (탱크). 눌림 맵 Compute(Shaders1/Trample.hlsl)가 읽는다. 32B, Trample.hlsl 의 GrassStamper 와 같아야 한다.
	   차체 바닥 사각형(월드 xz) 안을 누르고, 양쪽 궤도 폭 안은 완전히 눕힌다 */
	struct ENGINE_DLL GrassStamper
	{
		XMFLOAT2	Position;		/* 0  : 사각형 중심 (월드 xz) */
		XMFLOAT2	Forward;		/* 8  : 차체 앞 방향 (월드 xz, 단위 벡터) */
		float		HalfLength;		/* 16 : 앞뒤 반 길이 */
		float		HalfWidth;		/* 20 : 좌우 반 폭 */
		float		TrackWidth;		/* 24 : 궤도 폭 (가장자리에서 이만큼이 궤도) */
		float		MoveSign;		/* 28 : +1 전진, -1 후진, 0 정지 (풀이 눕는 방향 = Forward x 부호) */
	};
	static_assert(sizeof(GrassStamper) == 32, "GrassStamper 크기가 Trample.hlsl 과 달라짐");

	/* 7주차 볼류메트릭 연막: 프레임 상수 (Shaders1/Smoke.hlsl 의 cbSmoke 와 순서·크기가 같아야 한다) */
	struct ENGINE_DLL SmokeVolumeGPU		// 32B
	{
		XMFLOAT3	Origin;			// 복셀 격자의 최소 모서리 (월드)
		float	VoxelSize;
		float	Growth;			// 0 → 1: 플러드 필 순위가 이보다 작은 복셀까지 채워졌다 (퍼지는 중)
		float	Density;		// 1 → 0: 사라지는 중
		float	Erosion;		// 0 → 1: 노이즈로 깎이는 정도 (사라질 때 커진다)
		float	Slot;			// 복셀 텍스처 안 몇 번째 칸
	};
	struct ENGINE_DLL SmokeHoleGPU			// 32B. 선분 A-B 둘레 반지름 Radius 의 캡슐을 Strength 만큼 비운다
	{
		XMFLOAT3	A;
		float	Radius;
		XMFLOAT3	B;
		float	Strength;
	};
	struct ENGINE_DLL SmokeConstants
	{
		SmokeVolumeGPU	Smokes[MAX_SMOKES];
		SmokeHoleGPU	Holes[MAX_SMOKE_HOLES];
		XMFLOAT3	BoundsMin;		UINT	SmokeCount;		// 레이가 이 상자 안에서만 걷는다 (연막들이 채운 복셀의 합집합)
		XMFLOAT3	BoundsMax;		UINT	HoleCount;
		XMFLOAT3	GridSize;		float	Time;
		XMFLOAT2	HalfSize;		XMFLOAT2	InvHalfSize;	// 레이마칭 RT (화면 절반 해상도)
		XMFLOAT3	NoiseOffset;	float	Extinction;		// 바람·상승으로 노이즈를 흘린다 / 밀도 1 일 때 m 당 소광 계수
		XMFLOAT3	Albedo;			UINT	PointLightCount;
		float	AmbientBoost;	float	SunBoost;		UINT	View;		float	Pad;	// View: F6 (0 보통, 1 복셀만)
	};
	static_assert(sizeof(SmokeConstants) == 32 * MAX_SMOKES + 32 * MAX_SMOKE_HOLES + 112, "SmokeConstants 크기가 Smoke.hlsl 과 달라짐");

	/* 7주차 연막을 헤치고 지나가는 것 (탱크 차체 상자). SmokeCarve.hlsl 의 SmokeCarver 와 같아야 한다 (48B) */
	struct ENGINE_DLL SmokeCarver
	{
		XMFLOAT3	Center;			/* 0  : 상자 중심 (월드) */
		float		HalfLength;		/* 12 : 앞뒤 반 길이 */
		XMFLOAT2	Forward;		/* 16 : 앞 방향 (월드 xz, 단위 벡터) */
		float		HalfWidth;		/* 24 */
		float		HalfHeight;		/* 28 */
		XMFLOAT3	Velocity;		/* 32 : m/s (밀어내는 세기·방향) */
		float		Pad;			/* 44 */
	};
	static_assert(sizeof(SmokeCarver) == 48, "SmokeCarver 크기가 SmokeCarve.hlsl 과 달라짐");

	/* GPU 주도 렌더링 2단계: ExecuteIndirect 인자 하나 (= 메시 하나를 N 개 인스턴스로 그리기). 56B
	   커맨드 시그니처(CRenderer::Create_CommandSignatures)의 인자 순서와 똑같아야 한다. GPU 는 인자를 빈틈없이 이어서 읽는다.
	   루트 상수(4B)를 맨 앞에 두면 C++ 은 VBV 안의 UINT64 때문에 4B 패딩을 넣어 어긋난다 → 8B 정렬인 VBV/IBV 를 앞에, DrawIndexed 는 반드시 마지막 */
	struct ENGINE_DLL IndirectDrawArgs
	{
		D3D12_VERTEX_BUFFER_VIEW		VBV;			/* 0  : 슬롯 0 정점 버퍼 */
		D3D12_INDEX_BUFFER_VIEW			IBV;			/* 16 */
		UINT							ObjectBase;		/* 32 : DefaultRS slot 13 (b4) gObjectBase */
		D3D12_DRAW_INDEXED_ARGUMENTS	Draw;			/* 36 : IndexCountPerInstance, InstanceCount, StartIndex, BaseVertex, StartInstance */
	};
	static_assert(sizeof(IndirectDrawArgs) == 56, "IndirectDrawArgs 크기가 커맨드 시그니처와 달라짐");
	static_assert(offsetof(IndirectDrawArgs, ObjectBase) == 32 && offsetof(IndirectDrawArgs, Draw) == 36, "IndirectDrawArgs 에 패딩이 생김");

	struct ENGINE_DLL Light
	{
		DirectX::XMFLOAT3 Strength = { 0.5f, 0.5f, 0.5f };
		float FalloffStart = 1.0f;                          // point/spot light only
		DirectX::XMFLOAT3 Direction = { 0.0f, -1.0f, 0.0f };// directional/spot light only
		float FalloffEnd = 10.0f;                           // point/spot light only
		DirectX::XMFLOAT3 Position = { 0.0f, 0.0f, 0.0f };  // point/spot light only
		float SpotPower = 64.0f;                            // spot light only
	};

	struct ENGINE_DLL PassConstants
	{
		DirectX::XMFLOAT4X4 View = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 InvView = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 Proj = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 InvProj = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 ViewProj = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 InvViewProj = XMFLOAT4X4{};
		DirectX::XMFLOAT4X4 ShadowTransform = XMFLOAT4X4{};
		DirectX::XMFLOAT3 EyePosW = { 0.0f, 0.0f, 0.0f };
		float cbPerObjectPad1 = 0.0f;
		DirectX::XMFLOAT2 RenderTargetSize = { 0.0f, 0.0f };
		DirectX::XMFLOAT2 InvRenderTargetSize = { 0.0f, 0.0f };
		float NearZ = 0.0f;
		float FarZ = 0.0f;
		float TotalTime = 0.0f;
		float DeltaTime = 0.0f;

		DirectX::XMFLOAT4 AmbientLight = { 1.0f, 1.0f, 1.0f, 1.0f };

		// Indices [0, NUM_DIR_LIGHTS) are directional lights;
		// indices [NUM_DIR_LIGHTS, NUM_DIR_LIGHTS+NUM_POINT_LIGHTS) are point lights;
		// indices [NUM_DIR_LIGHTS+NUM_POINT_LIGHTS, NUM_DIR_LIGHTS+NUM_POINT_LIGHT+NUM_SPOT_LIGHTS)
		// are spot lights for a maximum of MaxLights per object.
		Light Lights[MaxLights];

		// 8주차 CSM (Common.hlsl cbPass 끝과 같은 순서). 메인 카메라 칸(0)만 채운다
		DirectX::XMFLOAT4X4 ShadowCascades[SHADOW_CASCADE_COUNT] = {};	// 월드 → 캐스케이드 i 의 (u, v, 깊이)
		DirectX::XMFLOAT4 CascadeSplits = { 0.f, 0.f, 0.f, 0.f };		// xyz = 캐스케이드 i 가 끝나는 뷰 깊이, w = 그림자 거리
		DirectX::XMFLOAT4 CascadeTexel = { 0.f, 0.f, 0.f, 0.f };			// xyz = 캐스케이드 i 텍셀 하나의 월드 크기 (노멀 오프셋), w = 1 / 그림자맵 크기
		DirectX::XMFLOAT4 ShadowParams = { 1.f, 0.f, 0.f, 0.f };			// x = PCF 반경 (0 = 1탭, 1 = 3x3, 2 = 5x5, 3 = 7x7)
	};


	struct ENGINE_DLL MaterialConstants
	{
		// �� ���͸��� �ش�Ǵ� ��� ������ �ε����Դϴ�.
		int MatCBIndex;

		// ��ǻ�� �ؽ��Ŀ� �ش��ϴ� SRV ���� �ε����Դϴ�.
		int DiffuseSrvHeapIndex = -1;

		// �븻 �ؽ��Ŀ� �ش��ϴ� SRV ���� �ε����Դϴ�.
		int NormalSrvHeapIndex = -1;

		// ���͸����� ����Ǿ��ٴ� ���� ��Ÿ���� ��Ƽ �÷����Դϴ�.
		// �׸��� ������� ��� ��� ���۸� ������Ʈ �ؾ��մϴ�.
		// ���͸��� ��� ���۴� �� �����Ӹ��� �����ϱ� ������ ��� ������ ���ҽ���
		// ������Ʈ �ؾ��մϴ�. �׷��Ƿ� ���͸����� ������� �� NumFramesDirty = gNumFrameResources��
		// �����ؼ� ��� ������ ���ҽ��� ������Ʈ �ǵ��� �ؾ��մϴ�.
		int NumFramesDirty = gNumFrameResources;

		// ���̵��� ���Ǵ� ���͸��� ��� ���� �������Դϴ�.
		DirectX::XMFLOAT4 DiffuseAlbedo = { 1.0f, 1.0f, 1.0f, 1.0f };
		DirectX::XMFLOAT3 FresnelR0 = { 0.01f, 0.01f, 0.01f };
		float Roughness = 0.25f;
		DirectX::XMFLOAT4X4 MatTransform = XMFLOAT4X4{};
	};

	struct ENGINE_DLL MaterialData
	{
		DirectX::XMFLOAT4 DiffuseAlbedo = { 1.0f, 1.0f, 1.0f, 1.0f };
		DirectX::XMFLOAT3 FresnelR0 = { 0.01f, 0.01f, 0.01f };
		float Roughness = 0.5f;

		// Used in texture mapping.
		DirectX::XMFLOAT4X4 MatTransform = XMFLOAT4X4(
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 1.0f, 0.0f,
			0.0f, 0.0f, 0.0f, 1.0f);

		UINT DiffuseMapIndex = 0;
		UINT NormalMapIndex = 0;
		UINT MaterialPad1;
		UINT MaterialPad2;
	};

	struct ENGINE_DLL InstanceData
	{
		XMFLOAT4X4 World = XMFLOAT4X4{};
		UINT     MaterialIndex = 0;
		UINT     ObjPad0 = 0;
		UINT     ObjPad1 = 0;
		float     ObjPad2 = 0;
	};
}

namespace Engine {
	typedef struct tagModelMaterial
	{
		/* was AI_TEXTURE_TYPE_MAX (= aiTextureType_UNKNOWN = 18).
		   Spelled out so this struct does not drag assimp in. Nothing uses it yet. */
		class CTexture* pMaterials[18];
	}MODEL_MATERIAL;

	typedef struct tagKeyFrame
	{
		float			fTime;
		XMFLOAT4		vScale;
		XMFLOAT4		vRotation;
		XMFLOAT4		vTranslation;
	}KEYFRAME;
}

namespace Engine
{
	typedef struct ENGINE_DLL tagVertex_Position
	{
		XMFLOAT3		vPosition;

		static const unsigned int iNumElements = 1;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXPOS;

	typedef struct ENGINE_DLL tagVertex_Position_Normal
	{
		XMFLOAT3		vPosition;
		XMFLOAT3		vNormal;

		static const unsigned int iNumElements = 2;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXPOSNOR;

	typedef struct ENGINE_DLL tagVertex_Position_Texcoord
	{
		XMFLOAT3		vPosition;
		XMFLOAT2		vTexcoord;

		static const unsigned int iNumElements = 2;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXPOSTEX;

	typedef struct ENGINE_DLL tagVertex_Position_Normal_Texcoord
	{
		XMFLOAT3		vPosition;
		XMFLOAT3		vNormal;
		XMFLOAT2		vTexcoord;

		static const unsigned int iNumElements = 3;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXNORTEX;

	typedef struct ENGINE_DLL tagVertex_Position_Cube_Texcoord
	{
		XMFLOAT3		vPosition;
		XMFLOAT3		vTexcoord;

		static const unsigned int iNumElements = 2;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXCUBETEX;

	typedef struct ENGINE_DLL tagVertex_Mesh
	{
		XMFLOAT3		vPosition;
		XMFLOAT3		vNormal;
		XMFLOAT2		vTexcoord;
		XMFLOAT3		vTangent;

		static const unsigned int iNumElements = 4;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXMESH;

	typedef struct ENGINE_DLL tagVertex_Anim_Mesh
	{
		XMFLOAT3		vPosition;
		XMFLOAT3		vNormal;
		XMFLOAT2		vTexcoord;
		XMFLOAT3		vTangent;

		XMUINT4			vBlendIndices;
		XMFLOAT4		vBlendWeights;

		static const unsigned int iNumElements = 6;
		static const D3D12_INPUT_ELEMENT_DESC	VertexElements[iNumElements];

	}VTXANIMMESH;

}