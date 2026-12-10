#pragma once
#include "Component.h"

BEGIN(Engine)

class ENGINE_DLL CVIBuffer abstract : public CComponent
{
protected:
	CVIBuffer(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList);
	CVIBuffer(CVIBuffer& rhs);
	virtual ~CVIBuffer() = default;

public:
	void Create_Buffer(ID3D12Resource** GPU, ID3D12Resource** Uploader, const void* initData, UINT64 byteSize);

public:
	virtual HRESULT Render(int instanceNum = 1);

public:
	D3D12_VERTEX_BUFFER_VIEW	VertexBufferView()const;
	D3D12_INDEX_BUFFER_VIEW		IndexBufferView()const;
	D3D12_PRIMITIVE_TOPOLOGY	PrimitiveType()const;
	UINT32						Get_IndexNum() const { return m_IndexNum; }	// GPU-driven step 2: DrawIndexed argument (whole index buffer)
	/* GPU-driven step 3: bounding sphere of the vertex positions in mesh space (xyz center, w radius), from the bind AABB.
	   Made in Create_Buffer from the first float3 of every vertex. w < 0 = unknown (never culled) */
	const _float4&				Get_LocalSphere() const { return m_LocalSphere; }

protected:
	void DisposeUploaders();
	void Compute_LocalSphere(const void* pVertices, UINT64 byteSize);	// needs m_VertexByteStride set; position = first float3

protected:
	_float4						m_LocalSphere = { 0.f, 0.f, 0.f, -1.f };

protected:
	ID3D12Resource* m_VertexBufferGPU;
	ID3D12Resource* m_IndexBufferGPU;

#ifndef _DEBUG
	D3D12_GPU_VIRTUAL_ADDRESS	m_VertexBufferGPUaddress;
	D3D12_GPU_VIRTUAL_ADDRESS	m_IndexBufferGPUaddress;

#endif // !_DEBUG


protected:
	ID3D12Resource* m_VertexBufferUploader = nullptr;
	ID3D12Resource* m_IndexBufferUploader = nullptr;

protected:
	UINT						m_VertexByteStride = 0;
	UINT32						m_VertexNum = 0;
	UINT						m_VertexBufferByteSize = 0;

protected:
	DXGI_FORMAT					m_IndexFormat = DXGI_FORMAT_R16_UINT;
	UINT32						m_IndexNum = 0;
	UINT						m_IndexBufferByteSize = 0;

protected:
	D3D12_PRIMITIVE_TOPOLOGY	m_PrimitiveType = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

public:
	virtual HRESULT Initialize_Prototype() { return S_OK; }
	virtual HRESULT Initialize(void* pArg) { return S_OK; };

public:
	CComponent* Clone(void* pArg) = 0;
	virtual void Free() override;
};

END