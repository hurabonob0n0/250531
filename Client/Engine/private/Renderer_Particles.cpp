// CRenderer — 전투 파티클: 이번 프레임 파티클 모으기와 그리기
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// HDR RT 에 깊이 테스트 없이 선을 그린다 (CullDebugRS 재사용: slot 0 = ViewProj, slot 1·2 = 선 정점 버퍼)
// 9주차 전투 이펙트 파티클 --------------------------------------------------------------
// 시계는 연막·풀과 같은 m_GrassTime (게임이 매 프레임 fTimeDelta 만큼 올린다)
void CRenderer::Emit_Particle(const PARTICLE_DESC& desc)
{
    if (desc.Life <= 0.f || desc.Type >= PT_END)
        return;
    if (m_Particles.size() >= MAX_PARTICLES)
    {
        // 꽉 찼으면 다 산 것부터 치운다 (G-Buffer 보기처럼 Render_Particles 가 안 불린 프레임이 길었을 때)
        const float now = m_GrassTime;
        m_Particles.erase(std::remove_if(m_Particles.begin(), m_Particles.end(),
            [now](const PARTICLE& p) { return now - p.SpawnTime - p.Desc.Delay > p.Desc.Life; }), m_Particles.end());
        if (m_Particles.size() >= MAX_PARTICLES)
            return;
    }
    PARTICLE p{ desc, m_GrassTime };
    if (p.Desc.Seed == 0.f)
    {
        m_ParticleSeed = m_ParticleSeed * 1664525u + 1013904223u;      // 모양 노이즈 위치만 다르게 (값은 0~100)
        p.Desc.Seed = static_cast<float>((m_ParticleSeed >> 8) & 0xFFFF) / 655.35f + 0.01f;
    }
    m_Particles.push_back(p);
}

void CRenderer::Render_Particles()
{
    if (m_Particles.empty())
        return;

    // (1) 나이로 지금 상태 계산 + 다 산 것 지우기. 항력 k, 중력 g 일 때
    //     v(t) = (v0 - g/k) e^(-kt) + g/k,   p(t) = p0 + (v0 - g/k)(1 - e^(-kt))/k + (g/k) t   (k = 0 이면 등가속도)
    const float now = m_GrassTime;
    const _float3 eye = m_GameInstance->Get_CameraEye();
    m_ParticleUpload.clear();
    m_ParticleOrder.clear();
    size_t alive = 0;
    for (size_t i = 0; i < m_Particles.size(); ++i)
    {
        const PARTICLE& part = m_Particles[i];
        const PARTICLE_DESC& d = part.Desc;
        const float age = now - part.SpawnTime - d.Delay;
        if (age > d.Life)
            continue;                       // 지움 (아래에서 살아 있는 것만 앞으로 당긴다)
        m_Particles[alive++] = part;
        if (age < 0.f)
            continue;                       // 아직 안 나타남

        const XMVECTOR p0 = XMLoadFloat3(&d.Position);
        const XMVECTOR v0 = XMLoadFloat3(&d.Velocity);
        const XMVECTOR g = XMVectorSet(0.f, -9.8f * d.Gravity, 0.f, 0.f);
        XMVECTOR pos, vel;
        if (d.Drag > 1e-3f)
        {
            const float e = expf(-d.Drag * age);
            const XMVECTOR term = XMVectorScale(g, 1.f / d.Drag);       // 끝 속도 g/k
            const XMVECTOR v0m = XMVectorSubtract(v0, term);
            pos = XMVectorAdd(p0, XMVectorAdd(XMVectorScale(v0m, (1.f - e) / d.Drag), XMVectorScale(term, age)));
            vel = XMVectorAdd(XMVectorScale(v0m, e), term);
        }
        else
        {
            pos = XMVectorAdd(p0, XMVectorAdd(XMVectorScale(v0, age), XMVectorScale(g, 0.5f * age * age)));
            vel = XMVectorAdd(v0, XMVectorScale(g, age));
        }

        const float a01 = age / d.Life;
        const float grow = 1.f - powf(1.f - a01, 2.5f);                // 처음에 빨리 커지고 끝에 천천히
        ParticleGPU gp{};
        XMStoreFloat3(&gp.Position, pos);
        XMStoreFloat3(&gp.Velocity, vel);
        gp.Size = d.Size0 + (d.Size1 - d.Size0) * grow;
        gp.Rotation = d.Rotation + d.Spin * age;
        gp.Color = d.Color;
        gp.Age = a01;
        gp.Type = d.Type;
        gp.Stretch = d.Stretch;
        gp.Seed = d.Seed;

        const float dx = gp.Position.x - eye.x, dy = gp.Position.y - eye.y, dz = gp.Position.z - eye.z;
        m_ParticleOrder.emplace_back(dx * dx + dy * dy + dz * dz, static_cast<_uint>(m_ParticleUpload.size()));
        m_ParticleUpload.push_back(gp);
    }
    m_Particles.resize(alive);
    if (m_ParticleUpload.empty())
        return;

    // (2) 뒤→앞 (반투명끼리 겹칠 때 먼 것부터). 수백 개라 CPU 정렬로 충분하다
    std::sort(m_ParticleOrder.begin(), m_ParticleOrder.end(),
        [](const std::pair<float, _uint>& a, const std::pair<float, _uint>& b) { return a.first > b.first; });
    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    const UINT count = static_cast<UINT>(min(m_ParticleOrder.size(), static_cast<size_t>(MAX_PARTICLES)));
    for (UINT i = 0; i < count; ++i)
        pFrame->m_ParticleBuffer->CopyData(static_cast<int>(i), m_ParticleUpload[m_ParticleOrder[i].second]);

    // (3) 그리기: 깊이는 SRV 로 읽기만 (DSV 없음). PS 가 씬 깊이와 비교해 가리고 가까울수록 옅게(부드러운 파티클)
    CScopedGpuEvent gpuEvent(m_CommandList, L"Combat FX Particles");
    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));

    CRenderTarget* pHDR = m_GameInstance->m_HDRTarget;
    pHDR->Bind_as_Output(m_CommandList);
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("ParticleRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("ParticlePSO"));
    m_CommandList->SetGraphicsRootConstantBufferView(0, pFrame->m_PassCB->Resource()->GetGPUVirtualAddress());   // PassCB 0 = 메인 카메라
    m_CommandList->SetGraphicsRootShaderResourceView(1, pFrame->m_ParticleBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootDescriptorTable(2, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_DEPTH));
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_RT));
    m_CommandList->SetGraphicsRootDescriptorTable(4, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_SMOKE_DEPTH));
    struct { UINT SmokeActive; float Time; float Pad0, Pad1; } pc{ (m_SmokeDrawn && SmokeView < 2) ? 1u : 0u, now, 0.f, 0.f };    // F6 3 = 가림 끔 (수정 전 비교)
    m_CommandList->SetGraphicsRoot32BitConstants(5, 4, &pc, 0);
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_CommandList->DrawInstanced(6, count, 0, 0);

    // 되돌리기: 깊이 DEPTH_WRITE, HDR + DSV, DefaultRS (뒤의 디버그 보기·Hi-Z 가 이어서 쓴다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_GameInstance->Set_ViewPort_and_ScissorRect();
    const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = pHDR->Get_RTV();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, TRUE, &dsv);
    Bind_DefaultRS_for_MainPass();
    static const _uint skyTexIndex = m_GameInstance->Find_Texture("SkyBox");
    m_CommandList->SetGraphicsRootDescriptorTable(3, m_GameInstance->Get_TextureGpuHandle(skyTexIndex));    // RS 를 다시 걸어 slot 3 큐브맵이 풀렸다
}
