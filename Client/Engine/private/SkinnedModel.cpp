#include "SkinnedModel.h"
#include "VIBuffer_SkinnedMesh.h"

static_assert(sizeof(SKM_VERTEX) == sizeof(VTXANIMMESH), "SkinnedBinary.h SKM_VERTEX must match VTXANIMMESH");

namespace
{
	wstring Widen(const string& str)
	{
		if (str.empty()) return wstring();
		const int iLen = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
		wstring out(static_cast<size_t>(iLen), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &out[0], iLen);
		out.resize(static_cast<size_t>(iLen - 1));
		return out;
	}

	BONE_POSE Decompose(const _float4x4& Matrix)
	{
		_vector vScale, vRotation, vTranslation;
		XMMatrixDecompose(&vScale, &vRotation, &vTranslation, XMLoadFloat4x4(&Matrix));

		BONE_POSE Pose;
		XMStoreFloat3(&Pose.vScale, vScale);
		XMStoreFloat4(&Pose.vRotation, vRotation);
		XMStoreFloat3(&Pose.vTranslation, vTranslation);
		return Pose;
	}
}

CSkinnedModel::CSkinnedModel(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList)
	: CComponent(pDevice, pCommandList)
{
}

CSkinnedModel::CSkinnedModel(const CSkinnedModel& rhs)
	: CComponent(rhs)
	, m_strFolder(rhs.m_strFolder)
	, m_Bones(rhs.m_Bones)
	, m_BoneNames(rhs.m_BoneNames)
	, m_Materials(rhs.m_Materials)
	, m_Meshes(rhs.m_Meshes)
	, m_MeshMaterial(rhs.m_MeshMaterial)
	, m_Clips(rhs.m_Clips)
	, m_vBoundsMin(rhs.m_vBoundsMin)
	, m_vBoundsMax(rhs.m_vBoundsMax)
{
	// 정점 버퍼와 클립은 바뀌지 않는 데이터라 복제하지 않고 같이 쓴다
	for (auto& pMesh : m_Meshes)
		Safe_AddRef(pMesh);
	for (auto& pClip : m_Clips)
		Safe_AddRef(pClip);
}

HRESULT CSkinnedModel::Load_Binary(const string& strSkmPath)
{
	std::ifstream fin(strSkmPath, std::ios::binary);
	if (!fin.is_open())
	{
		MessageBoxA(nullptr, ("Failed to open skinned model:\n" + strSkmPath +
			"\nRun Client/Tools/SkinBaker/bake_character.bat first.").c_str(), "CSkinnedModel", MB_OK);
		return E_FAIL;
	}

	SKM_HEADER Header{};
	fin.read(reinterpret_cast<char*>(&Header), sizeof(Header));
	if (!fin || 0 != memcmp(Header.szMagic, SKM_MAGIC, 4) || SKM_VERSION != Header.iVersion)
	{
		MessageBoxA(nullptr, ("Not a .skm file or old version (bake it again with Tools/SkinBaker):\n" + strSkmPath).c_str(), "CSkinnedModel", MB_OK);
		return E_FAIL;
	}

	m_vBoundsMin = _float3(Header.vBoundsMin[0], Header.vBoundsMin[1], Header.vBoundsMin[2]);
	m_vBoundsMax = _float3(Header.vBoundsMax[0], Header.vBoundsMax[1], Header.vBoundsMax[2]);

	// 스켈레톤
	m_Bones.resize(Header.iNumBones);
	m_BoneNames.resize(Header.iNumBones);
	for (uint32_t i = 0; i < Header.iNumBones; ++i)
	{
		SKM_BONE FileBone{};
		fin.read(reinterpret_cast<char*>(&FileBone), sizeof(FileBone));

		SKIN_BONE& Bone = m_Bones[i];
		Bone.strName = FileBone.szName;
		Bone.iParent = FileBone.iParent;
		memcpy(&Bone.BindLocal, FileBone.BindLocal, sizeof(_float4x4));
		memcpy(&Bone.Offset, FileBone.Offset, sizeof(_float4x4));
		Bone.BindPose = Decompose(Bone.BindLocal);
		m_BoneNames[i] = Bone.strName;

		if (Bone.iParent >= static_cast<_int>(i))
		{
			MessageBoxA(nullptr, "Bone order is broken (parent after child). Bake again.", "CSkinnedModel", MB_OK);
			return E_FAIL;
		}
	}

	// 머티리얼 (텍스처는 .skm 옆에 있다)
	m_Materials.resize(Header.iNumMaterials);
	for (uint32_t i = 0; i < Header.iNumMaterials; ++i)
	{
		SKM_MATERIAL FileMaterial{};
		fin.read(reinterpret_cast<char*>(&FileMaterial), sizeof(FileMaterial));

		SKIN_MATERIAL& Material = m_Materials[i];
		Material.strDiffuseName = FileMaterial.szDiffuse;
		Material.strNormalName = FileMaterial.szNormal;
		Material.strDiffusePath = Widen(m_strFolder + FileMaterial.szDiffuse);
		Material.strNormalPath = Widen(m_strFolder + FileMaterial.szNormal);
		Material.vDiffuseColor = _float4(FileMaterial.vDiffuseColor);
	}

	// 메시: 파일 내용을 그대로 GPU 로 올린다 (SKM_VERTEX == VTXANIMMESH)
	vector<VTXANIMMESH> Vertices;
	vector<_uint> Indices;
	for (uint32_t i = 0; i < Header.iNumMeshes; ++i)
	{
		SKM_MESH_HEADER MeshHeader{};
		fin.read(reinterpret_cast<char*>(&MeshHeader), sizeof(MeshHeader));

		Vertices.resize(MeshHeader.iNumVertices);
		Indices.resize(MeshHeader.iNumIndices);
		fin.read(reinterpret_cast<char*>(Vertices.data()), std::streamsize(sizeof(VTXANIMMESH) * MeshHeader.iNumVertices));
		fin.read(reinterpret_cast<char*>(Indices.data()), std::streamsize(sizeof(_uint) * MeshHeader.iNumIndices));
		if (!fin)
		{
			MessageBoxA(nullptr, ("Skinned model is truncated:\n" + strSkmPath).c_str(), "CSkinnedModel", MB_OK);
			return E_FAIL;
		}

		CVIBuffer_SkinnedMesh* pMesh = CVIBuffer_SkinnedMesh::Create(m_Device, m_CommandList,
			Vertices.data(), MeshHeader.iNumVertices, Indices.data(), MeshHeader.iNumIndices);
		if (nullptr == pMesh)
			return E_FAIL;

		m_Meshes.push_back(pMesh);
		m_MeshMaterial.push_back(MeshHeader.iMaterialIndex < Header.iNumMaterials ? MeshHeader.iMaterialIndex : 0);
	}

	return S_OK;
}

_uint CSkinnedModel::Load_Clips_In_Folder()
{
	_uint iCount = 0;

	WIN32_FIND_DATAA FindData{};
	HANDLE hFind = FindFirstFileA((m_strFolder + "*.anm").c_str(), &FindData);
	if (INVALID_HANDLE_VALUE == hFind)
		return 0;

	do
	{
		if (FindData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if (Load_Clip(m_strFolder + FindData.cFileName) >= 0)
			++iCount;
	} while (FindNextFileA(hFind, &FindData));

	FindClose(hFind);
	return iCount;
}

_int CSkinnedModel::Load_Clip(const string& strAnmPath)
{
	CAnimClip* pClip = CAnimClip::Create(strAnmPath, m_BoneNames);
	if (nullptr == pClip)
		return -1;

	if (Find_Clip(pClip->Get_Name()) >= 0)
	{
		OutputDebugStringA(("[CSkinnedModel] duplicate clip name, skipped: " + pClip->Get_Name() + "\n").c_str());
		Safe_Release(pClip);
		return -1;
	}

	char szMsg[256];
	sprintf_s(szMsg, "[CSkinnedModel] clip '%s' %.2fs, tracks %u/%u bound\n",
		pClip->Get_Name().c_str(), pClip->Get_Duration(), pClip->Get_NumBoundTracks(), pClip->Get_NumTracks());
	OutputDebugStringA(szMsg);

	m_Clips.push_back(pClip);
	return static_cast<_int>(m_Clips.size()) - 1;
}

_int CSkinnedModel::Find_Bone(const string& strName) const
{
	for (size_t i = 0; i < m_Bones.size(); ++i)
		if (m_Bones[i].strName == strName)
			return static_cast<_int>(i);
	return -1;
}

_int CSkinnedModel::Find_Clip(const string& strName) const
{
	for (size_t i = 0; i < m_Clips.size(); ++i)
		if (m_Clips[i]->Get_Name() == strName)
			return static_cast<_int>(i);
	return -1;
}

HRESULT CSkinnedModel::Render(_uint iMeshIndex)
{
	return m_Meshes[iMeshIndex]->Render();
}

CVIBuffer* CSkinnedModel::Get_Mesh(_uint iMeshIndex) const
{
	if (iMeshIndex >= m_Meshes.size())
		return nullptr;
	return m_Meshes[iMeshIndex];
}

CSkinnedModel* CSkinnedModel::Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList, const string& strSkmPath)
{
	CSkinnedModel* pInstance = new CSkinnedModel(pDevice, pCommandList);

	const size_t iSlash = strSkmPath.find_last_of("/\\");
	pInstance->m_strFolder = (string::npos == iSlash) ? string() : strSkmPath.substr(0, iSlash + 1);

	if (FAILED(pInstance->Load_Binary(strSkmPath)))
	{
		Safe_Release(pInstance);
		return nullptr;
	}

	return pInstance;
}

CComponent* CSkinnedModel::Clone(void* pArg)
{
	return new CSkinnedModel(*this);
}

void CSkinnedModel::Free()
{
	__super::Free();

	for (auto& pMesh : m_Meshes)
		Safe_Release(pMesh);
	m_Meshes.clear();

	for (auto& pClip : m_Clips)
		Safe_Release(pClip);
	m_Clips.clear();
}
