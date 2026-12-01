#pragma once
#include <cstdint>

/*===========================================================================
    스키닝 모델/애니메이션 바이너리 형식 (3주차)

    FBX 는 개발할 때 한 번만 Tools/SkinBaker(assimp)로 읽어서 아래 형식으로 굽는다.
    게임은 assimp 없이 이 파일만 읽는다 → 로딩이 파일 읽기 + GPU 업로드뿐이다.

    이 헤더는 엔진(읽는 쪽)과 SkinBaker(쓰는 쪽)가 같이 include 한다.
    그래서 엔진 헤더(DirectXMath 등)에 기대지 않고 기본 타입만 쓴다.
    구조체를 바꾸면 SKM_VERSION / ANM_VERSION 을 올리고 다시 구울 것.

    행렬은 전부 DirectX 방식(행 벡터, v * M, 이동이 4번째 행)으로 저장한다.
    assimp 는 열 벡터(이동이 4번째 열)라서 SkinBaker 가 전치해서 쓴다.

    ---------------------------------------------------------------------------
    .skm (스키닝 메시 + 스켈레톤 + 머티리얼)
        SKM_HEADER
        SKM_BONE      [numBones]        부모가 항상 자식보다 앞 (DFS 순서)
        SKM_MATERIAL  [numMaterials]
        메시마다:
            SKM_MESH_HEADER
            SKM_VERTEX [numVertices]    == VTXANIMMESH (76 바이트)
            uint32     [numIndices]

    .anm (애니메이션 클립 하나)
        ANM_HEADER
        트랙마다:
            ANM_TRACK_HEADER
            ANM_VEC_KEY  [numPosKeys]
            ANM_QUAT_KEY [numRotKeys]
            ANM_VEC_KEY  [numScaleKeys]
        키 시간은 초 단위. 트랙은 뼈 '이름'으로 찾는다 → 모델 파일과 애니메이션 파일이 따로여도 된다
        (Mixamo: 캐릭터는 With Skin, 동작은 Without Skin 으로 받아도 뼈 이름이 같다)
===========================================================================*/

#define SKM_MAGIC           "JSKM"
#define SKM_VERSION         1
#define ANM_MAGIC           "JANM"
#define ANM_VERSION         1

#define SKIN_NAME_LEN       64
#define SKIN_PATH_LEN       128
#define SKIN_MAX_INFLUENCE  4           // 정점 하나에 영향을 주는 뼈 최대 개수 (aiProcess_LimitBoneWeights)

#pragma pack(push, 4)

struct SKM_HEADER
{
    char        szMagic[4];
    uint32_t    iVersion;
    uint32_t    iNumBones;
    uint32_t    iNumMaterials;
    uint32_t    iNumMeshes;
    float       vBoundsMin[3];          // 바인드 포즈 AABB (모델 공간). 게임에서 키에 맞게 스케일할 때 쓴다
    float       vBoundsMax[3];
};

struct SKM_BONE
{
    char        szName[SKIN_NAME_LEN];
    int32_t     iParent;                // -1 = 루트
    float       BindLocal[16];          // 바인드 포즈의 부모 기준 로컬 행렬 (애니메이션 트랙이 없는 뼈는 이 값 그대로)
    float       Offset[16];             // 역바인드 행렬: 메시 공간 → 이 뼈 공간. 정점에 영향을 안 주는 노드는 단위 행렬
};

struct SKM_MATERIAL
{
    char        szDiffuse[SKIN_PATH_LEN];   // .skm 과 같은 폴더 기준 파일 이름 (SkinBaker 가 항상 .dds 를 만든다)
    char        szNormal[SKIN_PATH_LEN];
    float       vDiffuseColor[4];
};

struct SKM_MESH_HEADER
{
    uint32_t    iMaterialIndex;
    uint32_t    iNumVertices;
    uint32_t    iNumIndices;
};

struct SKM_VERTEX
{
    float       vPosition[3];
    float       vNormal[3];
    float       vTexcoord[2];
    float       vTangent[3];
    uint32_t    iBoneIndices[SKIN_MAX_INFLUENCE];
    float       fBoneWeights[SKIN_MAX_INFLUENCE];   // 합 = 1
};

struct ANM_HEADER
{
    char        szMagic[4];
    uint32_t    iVersion;
    char        szName[SKIN_NAME_LEN];  // 클립 이름 (Idle, Walk, Run ...). 게임은 이 이름으로 클립을 찾는다
    float       fDuration;              // 초
    uint32_t    iNumTracks;
};

struct ANM_TRACK_HEADER
{
    char        szBoneName[SKIN_NAME_LEN];
    uint32_t    iNumPosKeys;
    uint32_t    iNumRotKeys;
    uint32_t    iNumScaleKeys;
};

struct ANM_VEC_KEY
{
    float       fTime;
    float       v[3];
};

struct ANM_QUAT_KEY
{
    float       fTime;
    float       q[4];                   // x, y, z, w (DirectXMath XMVECTOR 쿼터니언과 같은 순서)
};

#pragma pack(pop)

static_assert(sizeof(SKM_VERTEX) == 76, "SKM_VERTEX must match VTXANIMMESH");
