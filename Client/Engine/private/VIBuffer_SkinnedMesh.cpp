#include "VIBuffer_SkinnedMesh.h"

CVIBuffer_SkinnedMesh::CVIBuffer_SkinnedMesh(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList)
	: CVIBuffer(pDevice, pCommandList)
{
}

CVIBuffer_SkinnedMesh::CVIBuffer_SkinnedMesh(CVIBuffer_SkinnedMesh& rhs)
	: CVIBuffer(rhs)
{
}

HRESULT CVIBuffer_SkinnedMesh::Initialize_Prototype(const VTXANIMMESH* pVertices, _uint iVertexNum, const _uint* pIndices, _uint iIndexNum)
{
	if (nullptr == pVertices || 0 == iVertexNum || nullptr == pIndices || 0 == iIndexNum)
		return E_FAIL;

	m_VertexByteStride = sizeof(VTXANIMMESH);
	m_VertexNum = iVertexNum;
	m_VertexBufferByteSize = m_VertexNum * m_VertexByteStride;

	m_IndexFormat = DXGI_FORMAT_R32_UINT;
	m_IndexNum = iIndexNum;
	m_IndexBufferByteSize = m_IndexNum * sizeof(_uint);

	m_PrimitiveType = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

	// Default 힙 버퍼 + 업로드 버퍼 → 복사 → 대기 (로딩 때 한 번)
	__super::Create_Buffer(&m_VertexBufferGPU, &m_VertexBufferUploader, pVertices, m_VertexBufferByteSize);
	__super::Create_Buffer(&m_IndexBufferGPU, &m_IndexBufferUploader, pIndices, m_IndexBufferByteSize);

	return S_OK;
}

CVIBuffer_SkinnedMesh* CVIBuffer_SkinnedMesh::Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList,
	const VTXANIMMESH* pVertices, _uint iVertexNum, const _uint* pIndices, _uint iIndexNum)
{
	CVIBuffer_SkinnedMesh* pInstance = new CVIBuffer_SkinnedMesh(pDevice, pCommandList);

	if (FAILED(pInstance->Initialize_Prototype(pVertices, iVertexNum, pIndices, iIndexNum)))
	{
		MSG_BOX("Failed to Created : CVIBuffer_SkinnedMesh");
		Safe_Release(pInstance);
	}

	return pInstance;
}

CComponent* CVIBuffer_SkinnedMesh::Clone(void* pArg)
{
	return new CVIBuffer_SkinnedMesh(*this);
}

void CVIBuffer_SkinnedMesh::Free()
{
	__super::Free();
}
