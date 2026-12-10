#pragma once

/*===========================================================================
    스키닝 모델 (3주차). .skm (SkinBaker 가 FBX 에서 구운 것) 을 읽는다.

    프로토타입 하나가 파일을 읽고 GPU 버퍼를 만든다. Clone 은 메시 버퍼와 클립을
    AddRef 로 공유하고 스켈레톤 정보(작은 배열)만 복사한다.
    → 같은 캐릭터를 여러 마리 세워도 정점 버퍼는 하나, 포즈(CAnimator)만 각자.

    애니메이션 재생/블렌딩은 CAnimator 가 하고, 이 클래스는 '데이터'만 들고 있다.
===========================================================================*/
#include "Component.h"
#include "AnimClip.h"

BEGIN(Engine)

class CVIBuffer_SkinnedMesh;

struct SKIN_BONE
{
	string		strName;
	_int		iParent = -1;		// 항상 자기보다 앞 번호 (SkinBaker 가 DFS 순서로 저장)
	_float4x4	BindLocal;			// 바인드 포즈의 부모 기준 로컬 행렬
	_float4x4	Offset;				// 역바인드 행렬 (메시 공간 → 뼈 공간)
	BONE_POSE	BindPose;			// BindLocal 을 T/R/S 로 분해한 것. 트랙이 없는 뼈의 기본 포즈
};

struct SKIN_MATERIAL
{
	wstring		strDiffusePath;		// "../bin/Models/Character/Character_m0_D.dds"
	wstring		strNormalPath;
	string		strDiffuseName;		// 텍스처 매니저 등록 이름 (파일 이름)
	string		strNormalName;
	_float4		vDiffuseColor = { 1.f, 1.f, 1.f, 1.f };
};

class ENGINE_DLL CSkinnedModel final : public CComponent
{
private:
	CSkinnedModel(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList);
	CSkinnedModel(const CSkinnedModel& rhs);
	virtual ~CSkinnedModel() = default;

public:
	/* 프로토타입에서만 부른다 (Clone 이전). 같은 폴더의 .anm 을 전부 읽고 읽은 개수를 돌려준다 */
	_uint	Load_Clips_In_Folder();
	_int	Load_Clip(const string& strAnmPath);		// 클립 번호, 실패하면 -1

public:
	_uint					Get_NumBones() const { return static_cast<_uint>(m_Bones.size()); }
	const vector<SKIN_BONE>& Get_Bones() const { return m_Bones; }
	_int					Find_Bone(const string& strName) const;

	_uint					Get_NumClips() const { return static_cast<_uint>(m_Clips.size()); }
	CAnimClip*				Get_Clip(_uint iIndex) const { return m_Clips[iIndex]; }
	_int					Find_Clip(const string& strName) const;		// 없으면 -1

	_uint					Get_NumMeshes() const { return static_cast<_uint>(m_Meshes.size()); }
	_uint					Get_MeshMaterialIndex(_uint iMesh) const { return m_MeshMaterial[iMesh]; }
	_uint					Get_NumMaterials() const { return static_cast<_uint>(m_Materials.size()); }
	const SKIN_MATERIAL&	Get_Material(_uint iIndex) const { return m_Materials[iIndex]; }

	/* 바인드 포즈 AABB (모델 공간). 캐릭터 키를 맞추거나 발을 땅에 붙일 때 */
	_float3					Get_BoundsMin() const { return m_vBoundsMin; }
	_float3					Get_BoundsMax() const { return m_vBoundsMax; }

public:
	HRESULT Render(_uint iMeshIndex);
	class CVIBuffer* Get_Mesh(_uint iMeshIndex) const;		// GPU 주도 렌더링: CRenderer::Submit_Draw 용. 범위 밖이면 nullptr

private:
	string							m_strFolder;		// "../bin/Models/Character/" (끝에 / 포함)
	vector<SKIN_BONE>				m_Bones;
	vector<string>					m_BoneNames;		// 클립 로드할 때 이름 → 번호 찾기용
	vector<SKIN_MATERIAL>			m_Materials;
	vector<CVIBuffer_SkinnedMesh*>	m_Meshes;
	vector<_uint>					m_MeshMaterial;
	vector<CAnimClip*>				m_Clips;
	_float3							m_vBoundsMin = {};
	_float3							m_vBoundsMax = {};

private:
	HRESULT Load_Binary(const string& strSkmPath);

public:
	static CSkinnedModel* Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList, const string& strSkmPath);
	virtual CComponent* Clone(void* pArg) override;
	virtual void Free() override;
};

END
