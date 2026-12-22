// CRenderer — 측정: GPU 타이머(타임스탬프 쿼리)와 프레임 CPU 시간
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

void CRenderer::Mark_FrameCpuStart()
{
    if (s_QpcFreq.QuadPart == 0)
        QueryPerformanceFrequency(&s_QpcFreq);
    QueryPerformanceCounter(&s_FrameCpuStart);
}

/*----------------------------------------------------------------------------
	8주차 GPU 타이머: PIX 없이 패스별 GPU 시간을 상태 콘솔에 띄운다 (전/후 비교용)
	- EndQuery(TIMESTAMP) 는 그 지점까지 앞선 GPU 작업이 끝난 시각을 쓴다. 타이머 하나 = 쿼리 2개 (시작, 끝)
	- Present 직전에 이번 프레임 칸의 쿼리를 읽기 전용(READBACK) 버퍼로 Resolve 한다
	- 같은 프레임 리소스를 다시 쓸 때는 BeginFrame 이 펜스로 기다려 둔 뒤라 그 칸의 결과가 이미 다 써져 있다
	  → Map 해도 GPU 를 기다리지 않는다 (결과는 3프레임 늦다)
----------------------------------------------------------------------------*/
void CRenderer::Create_GpuTimers()
{
    const UINT queryCount = g_NumFrameResources * GT_END * 2;

    D3D12_QUERY_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heapDesc.Count = queryCount;
    if (FAILED(m_Device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_TimestampHeap))))
    {
        m_TimestampHeap = nullptr;
        return;
    }

    const CD3DX12_HEAP_PROPERTIES readbackHeap(D3D12_HEAP_TYPE_READBACK);
    const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(queryCount) * sizeof(UINT64));
    if (FAILED(m_Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_TimestampReadback))))
    {
        Safe_Release(m_TimestampHeap);
        return;
    }

    if (FAILED(m_GameInstance->Get_CommandQueue()->GetTimestampFrequency(&m_TimestampFreq)) || m_TimestampFreq == 0)
    {
        Safe_Release(m_TimestampReadback);
        Safe_Release(m_TimestampHeap);
    }
}

void CRenderer::Read_GpuTimers()
{
    m_GpuTimerUsed = 0;
    if (m_TimestampHeap == nullptr)
    {
        Create_GpuTimers();
        if (m_TimestampHeap == nullptr)
            return;
    }

    // 이번 프레임 리소스가 몇 번 칸인지 (처음 보는 포인터면 빈 칸에 등록)
    const void* key = m_GameInstance->Get_Current_FrameResource();
    _uint slot = 0;
    for (; slot < g_NumFrameResources; ++slot)
    {
        if (m_GpuTimerFrameKeys[slot] == key)
            break;
        if (m_GpuTimerFrameKeys[slot] == nullptr)
        {
            m_GpuTimerFrameKeys[slot] = key;
            break;
        }
    }
    if (slot >= g_NumFrameResources)
        slot = 0;
    m_GpuTimerSlot = slot;

    if (!m_GpuTimerPending[slot])
        return;
    m_GpuTimerPending[slot] = false;

    const SIZE_T first = static_cast<SIZE_T>(slot) * GT_END * 2;
    const D3D12_RANGE readRange = { first * sizeof(UINT64), (first + GT_END * 2) * sizeof(UINT64) };
    UINT64* pData = nullptr;
    if (FAILED(m_TimestampReadback->Map(0, &readRange, reinterpret_cast<void**>(&pData))))
        return;
    const UINT64* t = pData + first;
    for (int i = 0; i < GT_END; ++i)
    {
        const UINT64 begin = t[i * 2], end = t[i * 2 + 1];
        const double ms = (end > begin) ? static_cast<double>(end - begin) * 1000.0 / static_cast<double>(m_TimestampFreq) : 0.0;
        m_GpuTimerSumMs[i] += ms;
    }
    ++m_GpuTimerSamples;
    const D3D12_RANGE noWrite = { 0, 0 };
    m_TimestampReadback->Unmap(0, &noWrite);
}

void CRenderer::Begin_GpuTimer(GPU_TIMER t)
{
    if (m_TimestampHeap == nullptr)
        return;
    m_GpuTimerUsed |= (1u << t);
    m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, (m_GpuTimerSlot * GT_END + t) * 2);
}

void CRenderer::End_GpuTimer(GPU_TIMER t)
{
    if (m_TimestampHeap == nullptr || (m_GpuTimerUsed & (1u << t)) == 0)
        return;
    m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, (m_GpuTimerSlot * GT_END + t) * 2 + 1);
}

void CRenderer::Resolve_GpuTimers()
{
    if (m_TimestampHeap == nullptr)
        return;
    const UINT first = m_GpuTimerSlot * GT_END * 2;
    // 이번 프레임에 안 지나간 패스(Forward 의 라이팅 등)도 시작=끝으로 써 둔다. 한 번도 안 쓴 쿼리를 Resolve 하면 Debug Layer 오류
    for (int i = 0; i < GT_END; ++i)
    {
        if (m_GpuTimerUsed & (1u << i))
            continue;
        m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first + i * 2);
        m_CommandList->EndQuery(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first + i * 2 + 1);
    }
    m_CommandList->ResolveQueryData(m_TimestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, first, GT_END * 2,
        m_TimestampReadback, static_cast<UINT64>(first) * sizeof(UINT64));
    m_GpuTimerPending[m_GpuTimerSlot] = true;
}
