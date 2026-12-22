#include "FrameResource.h"
#include "GameInstance.h"

CFrameResource::CFrameResource()
{
}

void CFrameResource::Initialize(ID3D12Device* device)
{
    if (FAILED(device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&m_CmdListAlloc))))
        MSG_BOX("Failed to Create : CommandListAllocator");

    m_PassCB = CUploadBuffer<PassConstants>::Create(device, PASS_CB_COUNT, true);    // 0 메인 카메라, 1~ 그림자 캐스케이드 (8주차 CSM)
    m_ObjectCB = CUploadBuffer<ObjectConstants>::Create(device, 4000, true);
    m_MaterialCB = CUploadBuffer<MaterialData>::Create(device, 1000, false);
    m_InstanceCB = CUploadBuffer<InstanceData>::Create(device, 1000, false);
    // StructuredBuffer (not a constant buffer): no 256-byte alignment, element stride = sizeof(Light) = 48
    m_PointLightBuffer = CUploadBuffer<Light>::Create(device, MAX_POINT_LIGHTS, false);
    // Week 8 debug lines (stride 32)
    m_DebugLineBuffer = CUploadBuffer<DebugLineVertex>::Create(device, MAX_DEBUG_LINE_VERTICES, false);
    m_ParticleBuffer = CUploadBuffer<ParticleGPU>::Create(device, MAX_PARTICLES, false);
    // StructuredBuffer of bone matrices (no 256-byte alignment, stride 64)
    m_BonePaletteBuffer = CUploadBuffer<_float4x4>::Create(device, MAX_SKIN_MATRICES, false);
    m_ObjectBuffer = CUploadBuffer<ObjectData>::Create(device, MAX_OBJECT_DATA, false);
    // ExecuteIndirect arguments (stride 56, no 256-byte alignment)
    m_IndirectArgBuffer = CUploadBuffer<IndirectDrawArgs>::Create(device, MAX_INDIRECT_DRAWS, false);
    // Tank track deform data (stride 64)
    m_TrackDeformBuffer = CUploadBuffer<TrackDeformData>::Create(device, MAX_TRACK_DEFORMS, false);

    // GPU-driven step 3: culling CS input (upload) + Default heap UAV buffers it writes
    m_CullInstanceBuffer = CUploadBuffer<CullInstance>::Create(device, MAX_CULL_INSTANCES, false);

    // Week 6 grass: things that flatten the grass this frame (tanks), read by the trample CS
    m_GrassStamperBuffer = CUploadBuffer<GrassStamper>::Create(device, MAX_GRASS_STAMPERS, false);
    m_SmokeCB = CUploadBuffer<SmokeConstants>::Create(device, 1, true);
    m_SmokeCarverBuffer = CUploadBuffer<SmokeCarver>::Create(device, MAX_SMOKE_CARVERS, false);

    const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC argDesc = CD3DX12_RESOURCE_DESC::Buffer(
        static_cast<UINT64>(MAX_GPU_INDIRECT_DRAWS) * sizeof(IndirectDrawArgs), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);   // dynamic [0, MAX_INDIRECT_DRAWS) + static region after it
    if (FAILED(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &argDesc,
        D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_GpuArgBuffer))))
        MSG_BOX("Failed to Create : GpuArgBuffer");

    const CD3DX12_RESOURCE_DESC visibleDesc = CD3DX12_RESOURCE_DESC::Buffer(
        static_cast<UINT64>(MAX_VISIBLE_OBJECTS) * sizeof(UINT), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if (FAILED(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &visibleDesc,
        D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_VisibleBuffer))))
        MSG_BOX("Failed to Create : VisibleBuffer");

    const CD3DX12_RESOURCE_DESC flagDesc = CD3DX12_RESOURCE_DESC::Buffer(
        static_cast<UINT64>(MAX_CULL_FLAGS) * sizeof(UINT), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);   // dynamic + static (STATIC_FLAG_BASE)
    if (FAILED(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &flagDesc,
        D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_CullFlagBuffer))))
        MSG_BOX("Failed to Create : CullFlagBuffer");
}

void CFrameResource::Set_PassConstants(_uint index)
{
    GETCOMMANDLIST->SetGraphicsRootConstantBufferView(1, m_PassCB->Resource()->GetGPUVirtualAddress() + index 
        * d3dUtil::CalcConstantBufferByteSize( sizeof(PassConstants)));
}

void CFrameResource::Set_Materials()
{
    GETCOMMANDLIST->SetGraphicsRootShaderResourceView(2, m_MaterialCB->Resource()->GetGPUVirtualAddress());
}

void CFrameResource::Set_InstanceDatas()
{
    GETCOMMANDLIST->SetGraphicsRootShaderResourceView(6, m_InstanceCB->Resource()->GetGPUVirtualAddress());
}

void CFrameResource::Set_ObjectConstantBufferIndex(_uint& CBIndex)
{
    CBIndex = UsedObjectCBIndex;
    UsedObjectCBIndex += 1;
}

_int CFrameResource::Alloc_Objects(_uint count)
{
    if (UsedObjectBufferIndex + count > MAX_OBJECT_DATA)
        return -1;

    const _int first = static_cast<_int>(UsedObjectBufferIndex);
    UsedObjectBufferIndex += count;
    return first;
}

_int CFrameResource::Alloc_IndirectArgs(_uint count)
{
    if (UsedIndirectArgCount + count > MAX_INDIRECT_DRAWS)
        return -1;

    const _int first = static_cast<_int>(UsedIndirectArgCount);
    UsedIndirectArgCount += count;
    return first;
}

_int CFrameResource::Alloc_TrackDeforms(_uint count)
{
    if (UsedTrackDeformCount + count > MAX_TRACK_DEFORMS)
        return -1;

    const _int first = static_cast<_int>(UsedTrackDeformCount);
    UsedTrackDeformCount += count;
    return first;
}


CFrameResource* CFrameResource::Create(ID3D12Device* device)
{
    CFrameResource* pInstance = new CFrameResource;
    pInstance->Initialize(device);
    return pInstance;
}

void CFrameResource::Free()
{
    Safe_Release(m_CmdListAlloc);
    Safe_Release(m_PassCB);
    Safe_Release(m_ObjectCB);
    Safe_Release(m_MaterialCB);
    Safe_Release(m_InstanceCB);
    Safe_Release(m_PointLightBuffer);
    Safe_Release(m_DebugLineBuffer);
    Safe_Release(m_ParticleBuffer);
    Safe_Release(m_BonePaletteBuffer);
    Safe_Release(m_ObjectBuffer);
    Safe_Release(m_IndirectArgBuffer);
    Safe_Release(m_TrackDeformBuffer);
    Safe_Release(m_CullInstanceBuffer);
    Safe_Release(m_GrassStamperBuffer);
    Safe_Release(m_SmokeCB);
    Safe_Release(m_SmokeCarverBuffer);
    Safe_Release(m_GpuArgBuffer);
    Safe_Release(m_VisibleBuffer);
    Safe_Release(m_CullFlagBuffer);
}


_int CFrameResource::Alloc_BonePalette(_uint count)
{
    if (UsedBonePaletteCount + count > MAX_SKIN_MATRICES)
        return -1;

    const _int first = static_cast<_int>(UsedBonePaletteCount);
    UsedBonePaletteCount += count;
    return first;
}

D3D12_GPU_VIRTUAL_ADDRESS CFrameResource::Get_BonePaletteAddress(_uint firstIndex) const
{
    return m_BonePaletteBuffer->Resource()->GetGPUVirtualAddress() + static_cast<UINT64>(firstIndex) * sizeof(_float4x4);
}
