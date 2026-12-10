#include "VIBuffer.h"
#include "GameInstance.h"


CVIBuffer::CVIBuffer(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList) : CComponent(pDevice, pCommandList)
{
}

CVIBuffer::CVIBuffer(CVIBuffer& rhs) : CComponent(rhs)
{
	m_VertexByteStride = rhs.m_VertexByteStride;
	m_VertexNum = rhs.m_VertexNum;
	m_VertexBufferByteSize = rhs.m_VertexBufferByteSize;

	m_IndexFormat = rhs.m_IndexFormat;
	m_IndexNum = rhs.m_IndexNum;
	m_IndexBufferByteSize = rhs.m_IndexBufferByteSize;

	m_PrimitiveType = rhs.m_PrimitiveType;
	m_LocalSphere = rhs.m_LocalSphere;

	m_VertexBufferGPU = rhs.m_VertexBufferGPU;
	m_IndexBufferGPU = rhs.m_IndexBufferGPU;

#ifndef _DEBUG
	m_VertexBufferGPUaddress = rhs.m_VertexBufferGPU->GetGPUVirtualAddress();
	m_IndexBufferGPUaddress = rhs.m_IndexBufferGPU->GetGPUVirtualAddress();
#endif

	Safe_AddRef(m_VertexBufferGPU);
	Safe_AddRef(m_IndexBufferGPU);

	// m_CommandList / m_Device are already AddRef'd by CComponent(rhs)
}

void CVIBuffer::Compute_LocalSphere(const void* pVertices, UINT64 byteSize)
{
	if (pVertices == nullptr || m_VertexByteStride < sizeof(_float3))
		return;

	const UINT64 count = byteSize / m_VertexByteStride;
	if (count == 0)
		return;

	/* AABB of the positions -> sphere around it. All vertex formats here start with a float3 position */
	const BYTE* p = static_cast<const BYTE*>(pVertices);
	_float3 vMin(FLT_MAX, FLT_MAX, FLT_MAX), vMax(-FLT_MAX, -FLT_MAX, -FLT_MAX);
	for (UINT64 i = 0; i < count; ++i, p += m_VertexByteStride)
	{
		const _float3& pos = *reinterpret_cast<const _float3*>(p);
		vMin.x = min(vMin.x, pos.x); vMin.y = min(vMin.y, pos.y); vMin.z = min(vMin.z, pos.z);
		vMax.x = max(vMax.x, pos.x); vMax.y = max(vMax.y, pos.y); vMax.z = max(vMax.z, pos.z);
	}

	const _float3 vHalf((vMax.x - vMin.x) * 0.5f, (vMax.y - vMin.y) * 0.5f, (vMax.z - vMin.z) * 0.5f);
	/* 5% margin: tank track links / sag move vertices a little in the vertex shader */
	m_LocalSphere = _float4((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, (vMin.z + vMax.z) * 0.5f,
		sqrtf(vHalf.x * vHalf.x + vHalf.y * vHalf.y + vHalf.z * vHalf.z) * 1.05f);
}

void CVIBuffer::Create_Buffer(ID3D12Resource** GPU, ID3D12Resource** Uploader, const void* initData, UINT64 byteSize)
{
	/* GPU-driven step 3: every vertex buffer gets a mesh-space bounding sphere for GPU culling */
	if (GPU == &m_VertexBufferGPU)
		Compute_LocalSphere(initData, byteSize);

	// 디폴트 버퍼 (GPU 전용) 생성
	if (FAILED(m_Device->CreateCommittedResource(
		&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
		D3D12_HEAP_FLAG_NONE,
		&CD3DX12_RESOURCE_DESC::Buffer(byteSize),
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(GPU))))
		MSG_BOX("Failed to Create : VIBuffer");

	// 업로드 버퍼 (CPU 접근 가능) 생성
	if (FAILED(m_Device->CreateCommittedResource(
		&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
		D3D12_HEAP_FLAG_NONE,
		&CD3DX12_RESOURCE_DESC::Buffer(byteSize),
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(Uploader))))
		MSG_BOX("Failed to Create : VIBufferUploader");

	// 복사할 데이터 설명
	void* mappedData = nullptr;
	CD3DX12_RANGE readRange(0, 0); // 읽기 안 할 거니까 0~0
	if (FAILED((*Uploader)->Map(0, &readRange, &mappedData)))
		MSG_BOX("Failed to Map Uploader");
	memcpy(mappedData, initData, byteSize);
	(*Uploader)->Unmap(0, nullptr);

	m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
		*GPU,
		D3D12_RESOURCE_STATE_COMMON,
		D3D12_RESOURCE_STATE_COPY_DEST));

	// 업로드 버퍼 → 디폴트 버퍼 복사
	m_CommandList->CopyBufferRegion(*GPU, 0, *Uploader, 0, byteSize);

	// 디폴트 버퍼 상태 GENERIC_READ로 전이
	m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
		*GPU,
		D3D12_RESOURCE_STATE_COPY_DEST,
		D3D12_RESOURCE_STATE_GENERIC_READ));

	CGameInstance::Get_Instance()->Execute_Flush_and_Reset();

	DisposeUploaders();

	// 주의: 아직 CommandList가 실행되기 전이기 때문에 uploadBuffer는 해제하면 안된다!

}

HRESULT CVIBuffer::Render(int instanceNum)
{
	m_CommandList->IASetVertexBuffers(0, 1, &VertexBufferView());
	m_CommandList->IASetIndexBuffer(&IndexBufferView());
	m_CommandList->IASetPrimitiveTopology(m_PrimitiveType);

	m_CommandList->DrawIndexedInstanced(m_IndexNum, instanceNum, 0, 0, 0);

	return S_OK;
}

D3D12_VERTEX_BUFFER_VIEW CVIBuffer::VertexBufferView() const
{
	D3D12_VERTEX_BUFFER_VIEW vbv;
#ifndef _DEBUG
	vbv.BufferLocation = m_VertexBufferGPUaddress;//m_VertexBufferGPU->GetGPUVirtualAddress();
#else
	vbv.BufferLocation = m_VertexBufferGPU->GetGPUVirtualAddress();
#endif
	vbv.StrideInBytes = m_VertexByteStride;
	vbv.SizeInBytes = m_VertexBufferByteSize;

	return vbv;
}

D3D12_INDEX_BUFFER_VIEW CVIBuffer::IndexBufferView() const
{
	D3D12_INDEX_BUFFER_VIEW ibv;
#ifndef _DEBUG
	ibv.BufferLocation = m_IndexBufferGPUaddress;//m_IndexBufferGPU->GetGPUVirtualAddress();
#else
	ibv.BufferLocation = m_IndexBufferGPU->GetGPUVirtualAddress();
#endif
	ibv.Format = m_IndexFormat;
	ibv.SizeInBytes = m_IndexBufferByteSize;

	return ibv;
}

D3D12_PRIMITIVE_TOPOLOGY CVIBuffer::PrimitiveType() const
{
	return m_PrimitiveType;
}

void CVIBuffer::DisposeUploaders()
{
	Safe_Release(m_VertexBufferUploader);
	Safe_Release(m_IndexBufferUploader);
}

void CVIBuffer::Free()
{
	DisposeUploaders();

	Safe_Release(m_VertexBufferGPU);
	Safe_Release(m_IndexBufferGPU);

	__super::Free();
}

