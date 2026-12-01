#pragma once

/* 스키닝 메시 하나의 정점/인덱스 버퍼 (3주차). 정점 = VTXANIMMESH (뼈 인덱스 4 + 가중치 4) */
#include "VIBuffer.h"

BEGIN(Engine)

class CVIBuffer_SkinnedMesh final : public CVIBuffer
{
private:
	CVIBuffer_SkinnedMesh(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList);
	CVIBuffer_SkinnedMesh(CVIBuffer_SkinnedMesh& rhs);
	virtual ~CVIBuffer_SkinnedMesh() = default;

public:
	HRESULT Initialize_Prototype(const VTXANIMMESH* pVertices, _uint iVertexNum, const _uint* pIndices, _uint iIndexNum);

public:
	static CVIBuffer_SkinnedMesh* Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList,
		const VTXANIMMESH* pVertices, _uint iVertexNum, const _uint* pIndices, _uint iIndexNum);
	virtual CComponent* Clone(void* pArg) override;
	virtual void Free() override;
};

END
