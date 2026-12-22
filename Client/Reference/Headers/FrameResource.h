#pragma once
#include "Base.h"
#include "RenderObject.h"

BEGIN(Engine)

class ENGINE_DLL CFrameResource : public CBase
{
    CFrameResource();
    CFrameResource(const CFrameResource& rhs) = delete;
    CFrameResource& operator=(const CFrameResource& rhs) = delete;
    virtual~CFrameResource() = default;

public:
    void Initialize(ID3D12Device* device);
    ID3D12CommandAllocator*         Get_Current_CmdListAlloc() { return m_CmdListAlloc; }
    UINT64                          Get_Fence_Value() { return m_Fence; }
    void                            Set_Fence_Value(UINT64 fenceValue) { m_Fence = fenceValue; }
    D3D12_GPU_VIRTUAL_ADDRESS       Get_ObjectBufferAddress() { return m_ObjectBuffer->Resource()->GetGPUVirtualAddress(); }

public:
    void Set_PassConstants(_uint index);
    void Set_Materials();
    void Set_InstanceDatas();

public:
    void Set_ObjectConstantBufferIndex(_uint& CBIndex);
    void Reset_ObjectCBIndex() { UsedObjectCBIndex = 0; UsedBonePaletteCount = 0; }
    _int Alloc_Objects(_uint count);
    void Reset_ObjectBufferIndex() { UsedObjectBufferIndex = 0; UsedIndirectArgCount = 0; UsedTrackDeformCount = 0; }

    // GPU-driven step 2: ExecuteIndirect argument slots for this frame (CPU fills them for now).
    // Returns the first slot, or -1 when MAX_INDIRECT_DRAWS is used up.
    _int Alloc_IndirectArgs(_uint count);

    // Tank track deform data (ObjectData.ExtraIndex points here). -1 when MAX_TRACK_DEFORMS is used up.
    _int Alloc_TrackDeforms(_uint count);

    // GPU-driven step 3: Default heap buffers the culling CS writes. Created in COMMON; buffers decay back to
    // COMMON after every ExecuteCommandLists, so each frame starts its barriers from COMMON (CRenderer::Dispatch_Culling).
    ID3D12Resource* Get_GpuArgBuffer() const { return m_GpuArgBuffer; }       // IndirectDrawArgs x MAX_GPU_INDIRECT_DRAWS (UAV, raw). static objects use [MAX_INDIRECT_DRAWS, ...)
    ID3D12Resource* Get_VisibleBuffer() const { return m_VisibleBuffer; }     // uint x MAX_VISIBLE_OBJECTS (UAV / VS SRV)
    ID3D12Resource* Get_CullFlagBuffer() const { return m_CullFlagBuffer; }   // uint x MAX_CULL_FLAGS: 1 visible / 0 culled (debug sphere view). static objects from STATIC_FLAG_BASE

    // Skinning (week 3): bone palettes of all characters this frame, packed back to back.
    // Returns the first element index, or -1 when MAX_SKIN_MATRICES is used up.
    _int Alloc_BonePalette(_uint count);
    D3D12_GPU_VIRTUAL_ADDRESS Get_BonePaletteAddress(_uint firstIndex) const;

private:
    ID3D12CommandAllocator* m_CmdListAlloc = nullptr;
    UINT64 m_Fence = 0;

public:
    CUploadBuffer<PassConstants>* m_PassCB = nullptr;
    CUploadBuffer<ObjectConstants>* m_ObjectCB = nullptr;
    CUploadBuffer<MaterialData>* m_MaterialCB = nullptr;
    CUploadBuffer<InstanceData>* m_InstanceCB = nullptr;
    CUploadBuffer<Light>* m_PointLightBuffer = nullptr;    // dynamic point lights for the deferred lighting pass (MAX_POINT_LIGHTS)
    CUploadBuffer<DebugLineVertex>* m_DebugLineBuffer = nullptr; // week 8 debug lines (DebugLine.hlsl t0), MAX_DEBUG_LINE_VERTICES
    CUploadBuffer<ParticleGPU>* m_ParticleBuffer = nullptr;      // 9주차 전투 이펙트 파티클 (Particle.hlsl t0 space4), MAX_PARTICLES. 뒤→앞 정렬해서 올린다
    CUploadBuffer<_float4x4>* m_BonePaletteBuffer = nullptr; // StructuredBuffer<float4x4> gBonePalette (t3, space1), MAX_SKIN_MATRICES
    CUploadBuffer<ObjectData>* m_ObjectBuffer = nullptr;
    CUploadBuffer<IndirectDrawArgs>* m_IndirectArgBuffer = nullptr; // ExecuteIndirect arguments (upload heap = GENERIC_READ, readable as INDIRECT_ARGUMENT)
    CUploadBuffer<TrackDeformData>* m_TrackDeformBuffer = nullptr;  // StructuredBuffer<TrackDeform> gTrackDeform (t6, space1), MAX_TRACK_DEFORMS
    CUploadBuffer<CullInstance>* m_CullInstanceBuffer = nullptr;    // culling CS input (t0 of CullRS), MAX_CULL_INSTANCES. m_IndirectArgBuffer is now the template (InstanceCount 0)
    CUploadBuffer<SmokeConstants>* m_SmokeCB = nullptr;     // week 7 volumetric smoke: per-frame constants (SmokeRS slot 0, b0 space3)
    CUploadBuffer<GrassStamper>* m_GrassStamperBuffer = nullptr;    // week 6 grass: tanks pressing the grass this frame (t0 of TrampleRS), MAX_GRASS_STAMPERS
    CUploadBuffer<SmokeCarver>* m_SmokeCarverBuffer = nullptr;      // week 7 smoke: tanks pushing through smoke this frame (t0 of SmokeCarveRS), MAX_SMOKE_CARVERS

private:
    ID3D12Resource* m_GpuArgBuffer = nullptr;
    ID3D12Resource* m_VisibleBuffer = nullptr;
    ID3D12Resource* m_CullFlagBuffer = nullptr;

public:

public:
    _uint UsedObjectCBIndex = 0;
    _uint UsedObjectBufferIndex = 0;
    _uint UsedIndirectArgCount = 0;
    _uint UsedTrackDeformCount = 0;
    _uint UsedBonePaletteCount = 0;

public:
    static CFrameResource* Create(ID3D12Device* device);
    void Free();
};

END
