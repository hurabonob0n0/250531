// CRenderer — 디버그: 키 입력, 상태 콘솔, 디버그 선, 컬링 경계 구, G-Buffer 썸네일
// (CRenderer 를 기능별로 나눈 파일 중 하나. 프레임 순서는 Renderer.cpp 의 Render())
#include "Renderer_Internal.h"

using namespace RendererState;

// 디버그 파일 안에서만 쓰는 상태
static bool  ShowCullSpheres = false;  // Z : 컬링 경계 구 보기 (메인 패스 기준, 초록 = 그려짐 / 빨강 = 잘림)
static const int GBUFFER_THUMBNAIL_COUNT = 5;   // 알베도, 노멀, 광택, 발광, 깊이

// 상태 콘솔 아래에 게임 쪽이 덧붙이는 줄 (CRenderer::Set_StatusExtraLines)
static std::wstring s_StatusExtraLines;

// [측정] 상태 콘솔 주기(0.25초) 평균과 게임 쪽이 넘기는 측정 문구
static double s_AvgCpuMs = 0.0, s_AvgRenderMs = 0.0, s_AvgBuildMs = 0.0;
static std::wstring s_MeasureText;
static std::wstring s_MeasureText2;     // 6주차: 풀 덤불 수

// 3단계 디버그 보기: 메인 패스 컬링 입력의 경계 구(초록 = 그려짐, 빨강 = 잘림)와 고정한 컬링 절두체(노랑)를 HDR RT 에 선으로.
// 씬을 다 그린 뒤, 포스트프로세스 전에 부른다 (Bloom·톤매핑을 같이 탄다). 깊이 테스트는 켜고 쓰기는 끔
void CRenderer::Render_CullDebug()
{
    // 6주차: 정적 오브젝트는 IP_DEFAULT(나무)만 보여 준다. 풀 덤불(수십만 개)까지 그리면 화면이 선으로 덮인다
    const ARG_RANGE& staticTrees = m_StaticCullSubRanges[IPASS_MAIN][IP_DEFAULT];
    const bool drawStaticSpheres = ShowCullSpheres && m_StaticCullBuffer != nullptr && staticTrees.First >= 0 && staticTrees.Count > 0;
    const bool drawSpheres = ShowCullSpheres && (m_CullRanges[IPASS_MAIN].Count > 0 || drawStaticSpheres);
    const bool drawFrustum = ShowCullSpheres && FreezeCulling;
    if (!drawSpheres && !drawFrustum)
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"Cull Debug (spheres)");
    CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();

    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = m_GameInstance->m_HDRTarget->Get_RTV();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, &dsv);

    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("CullDebugRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("CullDebugPSO"));
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    m_CommandList->SetGraphicsRootShaderResourceView(1, pFrameResource->m_CullInstanceBuffer->Resource()->GetGPUVirtualAddress());
    m_CommandList->SetGraphicsRootShaderResourceView(2, pFrameResource->Get_CullFlagBuffer()->GetGPUVirtualAddress());

    struct CULL_DEBUG_CONSTANTS { _float4x4 ViewProj; _float4x4 FrozenInvViewProj; UINT First, Count, Mode, FlagBase; } dc{};
    XMStoreFloat4x4(&dc.ViewProj, XMMatrixTranspose(m_GameInstance->Get_CameraViewProj()));
    const _matrix frozen = XMLoadFloat4x4(&FrozenViewProj[IPASS_MAIN]);
    XMStoreFloat4x4(&dc.FrozenInvViewProj, XMMatrixTranspose(XMMatrixInverse(nullptr, frozen)));
    dc.First = static_cast<UINT>(m_CullRanges[IPASS_MAIN].First);
    dc.Count = m_CullRanges[IPASS_MAIN].Count;

    if (drawSpheres && dc.Count > 0)
    {
        dc.Mode = 0;
        dc.FlagBase = 0;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &dc, 0);
        m_CommandList->DrawInstanced(3 * 32 * 2, dc.Count, 0, 0);     // 원 3개 x 선분 32개 x 정점 2개, 인스턴스 = 구
    }
    if (drawStaticSpheres)
    {
        // 정적 나무: 입력은 Default 힙 정적 컬링 버퍼, 결과 플래그는 STATIC_FLAG_BASE 부터
        m_CommandList->SetGraphicsRootShaderResourceView(1, m_StaticCullBuffer->GetGPUVirtualAddress());
        CULL_DEBUG_CONSTANTS sc = dc;
        sc.Mode = 0;
        sc.First = static_cast<UINT>(staticTrees.First);
        sc.Count = staticTrees.Count;
        sc.FlagBase = STATIC_FLAG_BASE;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &sc, 0);
        m_CommandList->DrawInstanced(3 * 32 * 2, sc.Count, 0, 0);
    }
    if (drawFrustum)
    {
        dc.Mode = 1;
        m_CommandList->SetGraphicsRoot32BitConstants(0, sizeof(CULL_DEBUG_CONSTANTS) / 4, &dc, 0);
        m_CommandList->DrawInstanced(12 * 2, 1, 0, 0);                // 모서리 12개
    }

    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

// 8주차 측정 키 (그림자 해상도 x PCF 크기 표). 커맨드 리스트를 리셋하기 전에 불러야 한다:
// Resize 가 GPU 를 기다린 뒤 그림자맵을 지우고 새로 만드는데, 이미 기록한 커맨드가 옛 자원을 가리키면 안 되니까
void CRenderer::Handle_ShadowKeys()
{
    CShadowMap* pShadow = m_GameInstance->m_ShadowMap;
    if (m_GameInstance->Key_Down(VK_F2))        // F2: 캐스케이드 한 장 크기 1024 → 2048 → 4096 → 1024
    {
        const UINT size = pShadow->Get_Size();
        pShadow->Resize(size >= 4096 ? 1024 : size * 2);
        wchar_t msg[96];
        swprintf_s(msg, L"[Shadow] cascade size %u x %u (x%d)\n", pShadow->Get_Size(), pShadow->Get_Size(), SHADOW_CASCADE_COUNT);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down(VK_F3))        // F3: PCF 1탭 → 3x3 → 5x5 → 7x7 → 1탭
    {
        pShadow->Set_PCFRadius((pShadow->Get_PCFRadius() + 1) % 4);
        wchar_t msg[64];
        swprintf_s(msg, L"[Shadow] PCF %d x %d\n", 2 * pShadow->Get_PCFRadius() + 1, 2 * pShadow->Get_PCFRadius() + 1);
        OutputDebugStringW(msg);
    }
}

// 디버그/조절 키. 프레임마다 Render() 시작에서 한 번
void CRenderer::Handle_DebugKeys()
{
    // L : 렌더 경로 순환 Forward → Deferred(풀스크린) → Deferred(조명 영역)
    if (m_GameInstance->Key_Down('L'))
    {
        RenderPath = (RenderPath + 1) % RP_END;
        static const wchar_t* names[RP_END] = { L"Forward", L"Deferred (point lights: fullscreen loop)", L"Deferred (point lights: screen rect per light)" };
        wchar_t msg[96];
        swprintf_s(msg, L"[Render] %s, point lights = %u\n", names[RenderPath], m_GameInstance->Get_PointLightCount());
        OutputDebugStringW(msg);
    }
    const bool UseDeferred = (RenderPath != RP_FORWARD);

    // H : G-Buffer 썸네일 켜기/끄기
    if (m_GameInstance->Key_Down('Z'))
        ShowCullSpheres = !ShowCullSpheres;
    if (m_GameInstance->Key_Down('Q'))
    {
        FreezeCulling = !FreezeCulling;
        if (FreezeCulling)
        {
            for (int p = IPASS_SHADOW0; p < IPASS_MAIN; ++p)
                XMStoreFloat4x4(&FrozenViewProj[p], m_GameInstance->m_ShadowMap->Get_CascadeViewProj(p - IPASS_SHADOW0));
            XMStoreFloat4x4(&FrozenViewProj[IPASS_MAIN], m_GameInstance->Get_CameraViewProj());
        }
        OutputDebugStringW(FreezeCulling ? L"[Renderer] culling camera FROZEN\n" : L"[Renderer] culling camera follows\n");
    }
    if (m_GameInstance->Key_Down('C'))
    {
        GpuCulling = !GpuCulling;
        OutputDebugStringW(GpuCulling ? L"[Renderer] GPU culling ON\n" : L"[Renderer] GPU culling OFF\n");
    }
    if (m_GameInstance->Key_Down('H'))
        ShowGBufferThumbnails = !ShowGBufferThumbnails;
    if (m_GameInstance->Key_Down(VK_F6))
        SmokeView = (SmokeView + 1) % 4;

    if (m_GameInstance->Key_Down(VK_F9))
        HideUI = !HideUI;

    // 오른쪽 화살표 : 디버그 보기 순환
    //   Forward  0 조명, 1 노멀, 2 그림자
    //   Deferred 0 조명, 1 노멀, 2 그림자, 3 알베도, 4 광택(shininess), 5 발광, 6 깊이  (G-Buffer 시각화), 7 CSM 캐스케이드 색, 8 SSAO
    const int maxDebugMode = UseDeferred ? 8 : 2;
    if (m_GameInstance->Key_Down(VK_RIGHT))
    {
        DebugMode += 1;
        if (DebugMode > maxDebugMode)
            DebugMode = 0;
        static const wchar_t* names[9] = { L"lit", L"normal", L"shadow", L"albedo", L"shininess", L"emissive", L"depth", L"cascades", L"ssao" };
        wchar_t msg[64];
        swprintf_s(msg, L"[Debug] view %d = %s\n", DebugMode, names[DebugMode]);
        OutputDebugStringW(msg);
    }
    if (DebugMode > maxDebugMode)   // Deferred 에서 3 이상 보다가 Forward 로 바꾼 경우
        DebugMode = 0;

    if (m_GameInstance->Key_Down('B'))
        BloomDebugView = (BloomDebugView + 1) % 3;
    if (m_GameInstance->Key_Down(VK_INSERT))
    {
        HiZEnabled = !HiZEnabled;
        OutputDebugStringW(HiZEnabled ? L"[Hi-Z] on\n" : L"[Hi-Z] off\n");
    }
    if (m_GameInstance->Key_Down(VK_F1))
    {
        SsaoEnabled = !SsaoEnabled;
        OutputDebugStringW(SsaoEnabled ? L"[SSAO] on\n" : L"[SSAO] off\n");
    }
    if (m_GameInstance->Key_Down(VK_F4))
    {
        BloomMethod = (BloomMethod + 1) % 2;
        OutputDebugStringW(BloomMethod ? L"[Bloom] compute chain\n" : L"[Bloom] pixel shader (week 2)\n");
    }
    if (m_GameInstance->Key_Down(VK_UP) || m_GameInstance->Key_Down(VK_DOWN))
    {
        BloomThreshold += m_GameInstance->Key_Down(VK_UP) ? 0.05f : -0.05f;
        if (BloomThreshold < 0.0f)
            BloomThreshold = 0.0f;
        wchar_t msg[64];
        swprintf_s(msg, L"[Bloom] threshold = %.2f\n", BloomThreshold);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down(VK_PRIOR) || m_GameInstance->Key_Down(VK_NEXT))
    {
        BloomIntensity += m_GameInstance->Key_Down(VK_PRIOR) ? 0.1f : -0.1f;
        if (BloomIntensity < 0.0f)
            BloomIntensity = 0.0f;
        wchar_t msg[64];
        swprintf_s(msg, L"[Bloom] intensity = %.1f\n", BloomIntensity);
        OutputDebugStringW(msg);
    }
    if (m_GameInstance->Key_Down('N'))
    {
        TonemapMode = (TonemapMode + 1) % 3;
        static const wchar_t* names[3] = { L"none (saturate)", L"Reinhard", L"ACES" };
        wchar_t msg[64];
        swprintf_s(msg, L"[Tonemap] %s\n", names[TonemapMode]);
        OutputDebugStringW(msg);
    }
}

// G-Buffer 썸네일: 백버퍼 왼쪽 위에 알베도 | 노멀 | 광택 | 발광 | 깊이 를 화면 1/8 크기로 차례대로
// 썸네일마다 뷰포트를 바꿔 풀스크린 삼각형을 그린다 → 같은 셰이더가 뷰포트 크기에 맞춰 줄어든 G-Buffer 를 그린다
void CRenderer::Render_GBufferThumbnails()
{
    CScopedGpuEvent gpuEvent(m_CommandList, L"G-Buffer Thumbnails");

    ID3D12Resource* pDepth = m_GameInstance->Get_DepthStencilBuffer();
    D3D12_CPU_DESCRIPTOR_HANDLE backBuffer = m_GameInstance->CurrentBackBufferView();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_GameInstance->DepthStencilView();

    // 깊이를 SRV 로 읽어야 해서 DSV 를 잠깐 풀고 상태를 바꾼다 (G-Buffer 4장은 라이팅 패스 뒤 PIXEL_SHADER_RESOURCE 그대로)
    m_CommandList->OMSetRenderTargets(1, &backBuffer, TRUE, nullptr);
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));

    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("GBufferThumbnailPSO"));
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("DeferredLightingRS"));
    m_CommandList->SetGraphicsRootDescriptorTable(0, m_GameInstance->Get_EngineSrvGpuHandle(SRV_SLOT_GBUFFER0));
    m_GameInstance->Set_CurrentFramePBMats(0);      // PassCB (깊이 보기에 gInvProj 를 쓴다)
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const float screenW = static_cast<float>(m_GameInstance->Get_ClientWidth());
    const float screenH = static_cast<float>(m_GameInstance->Get_ClientHeight());
    const float thumbW = screenW / 8.f;
    const float thumbH = screenH / 8.f;
    const float margin = 8.f;

    for (int i = 0; i < GBUFFER_THUMBNAIL_COUNT; ++i)
    {
        D3D12_VIEWPORT viewport = { margin + i * (thumbW + margin), margin, thumbW, thumbH, 0.f, 1.f };
        D3D12_RECT scissor = { static_cast<LONG>(viewport.TopLeftX), static_cast<LONG>(viewport.TopLeftY),
                               static_cast<LONG>(viewport.TopLeftX + thumbW), static_cast<LONG>(viewport.TopLeftY + thumbH) };
        m_CommandList->RSSetViewports(1, &viewport);
        m_CommandList->RSSetScissorRects(1, &scissor);
        m_CommandList->SetGraphicsRoot32BitConstant(5, i, 0);     // b2 = 몇 번째 G-Buffer 를 보여 줄지
        m_CommandList->DrawInstanced(3, 1, 0, 0);
    }

    // 원래대로: 깊이 DEPTH_WRITE, 백버퍼 + DSV, 화면 전체 뷰포트 (UI 가 이어서 그린다)
    m_CommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(pDepth,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE));
    m_CommandList->OMSetRenderTargets(1, &backBuffer, TRUE, &dsv);
    m_GameInstance->Set_ViewPort_and_ScissorRect();
}

// 상태 콘솔: 처음 부를 때 콘솔 창을 만들고, 0.25초마다 맨 위부터 다시 쓴다
// 창 제목은 1초마다라 느리고 길이도 모자라서 따로 둔다. OutputDebugString 로그는 그대로 남긴다
void CRenderer::Update_StatusConsole()
{
    static LARGE_INTEGER freq = {};
    static LARGE_INTEGER lastPrint = {};
    static int frameCount = 0;
    static HANDLE hConsole = nullptr;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);

    if (freq.QuadPart == 0)
    {
        QueryPerformanceFrequency(&freq);
        lastPrint = now;

        HWND prevForeground = GetForegroundWindow();
        if (GetConsoleWindow() == nullptr)
            AllocConsole();
        SetConsoleTitleW(L"Tank Renderer Status");
        // 콘솔 창의 X 를 누르면 게임 프로세스까지 같이 종료되므로 닫기 버튼을 없앤다
        if (HWND hConsoleWnd = GetConsoleWindow())
        {
            if (HMENU hMenu = GetSystemMenu(hConsoleWnd, FALSE))
                DeleteMenu(hMenu, SC_CLOSE, MF_BYCOMMAND);
        }
        if (prevForeground)
            SetForegroundWindow(prevForeground);   // 콘솔이 포커스를 가져가지 않게 게임 창으로 되돌린다

        hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
        CONSOLE_CURSOR_INFO cursorInfo = { 1, FALSE };
        SetConsoleCursorInfo(hConsole, &cursorInfo);
    }

    ++frameCount;
    const double elapsed = static_cast<double>(now.QuadPart - lastPrint.QuadPart) / static_cast<double>(freq.QuadPart);
    if (elapsed < 0.25 || hConsole == nullptr || hConsole == INVALID_HANDLE_VALUE)
        return;

    const double msPerFrame = elapsed * 1000.0 / frameCount;
    frameCount = 0;
    lastPrint = now;

    if (s_TimedFrames > 0)      // [측정] 평균 내고 다시 모은다
    {
        s_AvgCpuMs = s_SumCpuMs / s_TimedFrames;
        s_AvgRenderMs = s_SumRenderMs / s_TimedFrames;
        s_AvgBuildMs = s_SumBuildMs / s_TimedFrames;
        s_SumCpuMs = s_SumRenderMs = s_SumBuildMs = 0.0;
        s_TimedFrames = 0;
    }
    if (m_GpuTimerSamples > 0)  // 8주차 GPU 타이머 평균
    {
        for (int i = 0; i < GT_END; ++i)
        {
            m_GpuTimerAvgMs[i] = m_GpuTimerSumMs[i] / m_GpuTimerSamples;
            m_GpuTimerSumMs[i] = 0.0;
        }
        m_GpuTimerSamples = 0;
    }

    static const wchar_t* pathNames[RP_END] = { L"Forward", L"Deferred (풀스크린 루프: 모든 픽셀이 모든 점광원)", L"Deferred (조명 영역: 점광원마다 화면 사각형)" };
    static const wchar_t* debugNames[9] = { L"0 조명 결과", L"1 노멀", L"2 그림자", L"3 알베도", L"4 광택", L"5 발광", L"6 깊이", L"7 CSM 캐스케이드 (빨강 0 / 초록 1 / 파랑 2)", L"8 SSAO" };
    static const wchar_t* bloomViewNames[3] = { L"최종 화면", L"bright pass 결과", L"블러 결과" };
    static const wchar_t* tonemapNames[3] = { L"없음 (saturate)", L"Reinhard", L"ACES" };

    const UINT totalLights = m_GameInstance->Get_PointLightCount();
    const UINT testLights = m_GameInstance->Get_PointLightGroupCount(1);

    // Bloom 강도: 0.1 단위 한 칸 = '#', 최대 20칸
    int bloomSteps = static_cast<int>(BloomIntensity * 10.f + 0.5f);
    std::wstring bloomBar;
    for (int i = 0; i < 20; ++i)
        bloomBar += (i < bloomSteps) ? L'#' : L'-';

    wchar_t lines[24][200];
    int n = 0;
    swprintf_s(lines[n++], L" 탱크 렌더러 상태 (0.25초마다 갱신)");
    swprintf_s(lines[n++], L" ------------------------------------------------------------------");
    swprintf_s(lines[n++], L" 렌더 경로       [L]          : %s", pathNames[RenderPath]);
    swprintf_s(lines[n++], L" 점광원          [P]          : %u개  (테스트 %u + 발사/폭발 %u)", totalLights, testLights, totalLights - testLights);
    swprintf_s(lines[n++], L" Bloom 강도      [PgUp/PgDn]  : %.1f  [%s] %s", BloomIntensity, bloomBar.c_str(), BloomIntensity <= 0.f ? L"(꺼짐)" : L"");
    swprintf_s(lines[n++], L" Bloom 임계값    [위/아래]    : %.2f", BloomThreshold);
    swprintf_s(lines[n++], L" 톤매핑          [N]          : %s", tonemapNames[TonemapMode]);
    swprintf_s(lines[n++], L" 화면 보기       [오른쪽]     : %s", debugNames[DebugMode]);
    swprintf_s(lines[n++], L" Bloom 보기      [B]          : %s", bloomViewNames[BloomDebugView]);
    swprintf_s(lines[n++], L" SSAO            [F1]         : %s", !SsaoEnabled ? L"끔"
        : (RenderPath == RP_FORWARD ? L"켬 (Forward 에서는 안 씀: G-Buffer 노멀 필요)" : L"켬 (절반 해상도 Compute, 16점 반구, 반지름 1.2 m, 깊이 보는 블러)"));
    swprintf_s(lines[n++], L" Bloom 방식      [F4]         : %s", BloomMethod
        ? L"Compute 다운샘플 체인 (6단계: 13탭 다운 → groupshared 가우시안 → 텐트 업)"
        : L"PS 절반 해상도 가우시안 x3 (2주차)");
    swprintf_s(lines[n++], L" G-Buffer 썸네일 [H]          : %s", ShowGBufferThumbnails ? (RenderPath != RP_FORWARD ? L"켬 (알베도 | 노멀 | 광택 | 발광 | 깊이)" : L"켬 (Forward 에서는 안 보임)") : L"끔");
    swprintf_s(lines[n++], L" GPU 컬링        [C]          : %s  (검사 그림자 %u + 메인 %u 인스턴스, 간접 인자 %u개)", GpuCulling ? L"켬" : L"끔 (전부 그림)", s_LastCullCount[0], s_LastCullCount[1], s_LastArgCount);
    {
        const UINT dynPass = m_CullStats[0], dynOcc = m_CullStats[1], stPass = m_CullStats[2], stOcc = m_CullStats[3];
        swprintf_s(lines[n++], L" Hi-Z 가림 컬링  [Ins]        : %s  메인 패스 절두체 통과 중 가려짐: 정적 %u / %u (%.0f%%), 동적 %u / %u (%.0f%%)",
            !HiZEnabled ? L"끔" : (m_HiZValid ? L"켬" : L"켬 (피라미드 준비 중)"),
            stOcc, stPass, stPass ? 100.0 * stOcc / stPass : 0.0, dynOcc, dynPass, dynPass ? 100.0 * dynOcc / dynPass : 0.0);
    }
    swprintf_s(lines[n++], L" 정적 (GPU 상주)              : %zu개 등록, 검사 그림자 %u + 메인 %u, 인자 %u개  (풀 눌림 맵 %u x %u)",
        m_StaticInstances.size(), m_StaticCullRanges[IPASS_SHADOW0].Count * SHADOW_CASCADE_COUNT, m_StaticCullRanges[IPASS_MAIN].Count, m_StaticArgCount, m_TrampleWidth, m_TrampleWidth);
    swprintf_s(lines[n++], L" 경계 구 보기    [Z] / 고정 [Q] : %s / %s", ShowCullSpheres ? L"켬 (초록 그려짐, 빨강 잘림)" : L"끔", FreezeCulling ? L"컬링 카메라 고정 (노란 절두체)" : L"카메라 따라감");
    {
        static const wchar_t* smokeViewNames[4] = { L"보통", L"복셀만 (플러드 필 결과, 노이즈 없음)", L"끔", L"보통, 이펙트 가림 끔 (수정 전 비교)" };
        swprintf_s(lines[n++], L" 연막 [E 던지기] / 보기 [F6]   : %u개 / %s  (마지막 플러드 필 %u칸, 흘러내림 %.1f m, CPU %.2f ms)",
            m_SmokeActiveCount, smokeViewNames[SmokeView], m_LastSmokeFilled, m_LastSmokeDrop, m_LastSmokeFillMs);
    }
    {
        const CShadowMap* pShadow = m_GameInstance->m_ShadowMap;
        swprintf_s(lines[n++], L" 그림자 CSM [F2 크기 / F3 PCF] : %u² x %d장, PCF %dx%d | 끝 깊이 %.0f / %.0f / %.0f m | 텍셀 %.1f / %.1f / %.1f cm",
            pShadow->Get_Size(), SHADOW_CASCADE_COUNT, 2 * pShadow->Get_PCFRadius() + 1, 2 * pShadow->Get_PCFRadius() + 1,
            pShadow->Get_CascadeSplit(0), pShadow->Get_CascadeSplit(1), pShadow->Get_CascadeSplit(2),
            pShadow->Get_CascadeTexel(0) * 100.f, pShadow->Get_CascadeTexel(1) * 100.f, pShadow->Get_CascadeTexel(2) * 100.f);
    }
    swprintf_s(lines[n++], L" [측정] CPU 작업              : %.3f ms  (Render 기록 %.3f, 제출 정리 %.3f ms)", s_AvgCpuMs, s_AvgRenderMs, s_AvgBuildMs);
    if (!s_MeasureText.empty())
        swprintf_s(lines[n++], L" [측정] %s", s_MeasureText.c_str());
    if (!s_MeasureText2.empty())
        swprintf_s(lines[n++], L" [측정] %s", s_MeasureText2.c_str());
    swprintf_s(lines[n++], L" 프레임                       : %.2f ms  (%.0f fps)", msPerFrame, 1000.0 / msPerFrame);
    if (m_TimestampHeap != nullptr)
    {
        const double* g = m_GpuTimerAvgMs;
        swprintf_s(lines[n++], L" [GPU ms] 전체 %.2f = 컴퓨트 %.2f | 그림자 %.2f | 씬 %.2f | 라이팅 %.2f | SSAO %.2f",
            g[GT_FRAME], g[GT_COMPUTE], g[GT_SHADOW], g[GT_SCENE], g[GT_LIGHTING], g[GT_SSAO]);
        swprintf_s(lines[n++], L"          스카이·반투명 %.2f (연기 %.2f 포함) | Hi-Z %.2f | 후처리 %.2f (Bloom %.2f) | 썸네일·UI %.2f",
            g[GT_TRANSPARENT], g[GT_SMOKE], g[GT_HIZ], g[GT_POST], g[GT_BLOOM], g[GT_UI]);
    }

    std::vector<std::wstring> allLines(lines, lines + n);

    // 게임 쪽이 넣은 추가 줄 (스키닝 캐릭터의 애니메이션 상태 등). '\n' 으로 나눈다
    if (!s_StatusExtraLines.empty())
    {
        allLines.push_back(L" ------------------------------------------------------------------");
        size_t start = 0;
        while (start <= s_StatusExtraLines.size())
        {
            const size_t end = s_StatusExtraLines.find(L'\n', start);
            allLines.push_back(s_StatusExtraLines.substr(start, (end == std::wstring::npos ? s_StatusExtraLines.size() : end) - start));
            if (end == std::wstring::npos)
                break;
            start = end + 1;
        }
    }

    // 줄 수가 줄었으면 지난번에 쓴 아래쪽 줄을 빈 줄로 덮는다
    static size_t lastLineCount = 0;
    const size_t lineCount = allLines.size();
    while (allLines.size() < lastLineCount)
        allLines.push_back(L"");
    lastLineCount = lineCount;

    COORD origin = { 0, 0 };
    SetConsoleCursorPosition(hConsole, origin);
    for (const std::wstring& text : allLines)
    {
        // 이전 줄이 더 길었을 때 남는 글자를 지우도록 뒤를 공백으로 채운다 (한글은 2칸이라 넉넉하게)
        std::wstring line = text;
        line.append(110 > line.size() ? 110 - line.size() : 0, L' ');
        line += L'\n';
        DWORD written = 0;
        WriteConsoleW(hConsole, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

void CRenderer::Set_StatusExtraLines(const wstring& lines)
{
    s_StatusExtraLines = lines;
}

void CRenderer::Set_StatusMeasureText(const wstring& text)
{
    s_MeasureText = text;
}

void CRenderer::Set_StatusMeasureText2(const wstring& text)
{
    s_MeasureText2 = text;
}

// 8주차 디버그 선: 월드 좌표 선분 하나. 이번 프레임에만 그려진다 (Render_DebugLines 가 비운다)
void CRenderer::Add_DebugLine(const _float3& vFrom, const _float3& vTo, const _float4& vColor)
{
    if (m_DebugLines.size() + 2 > MAX_DEBUG_LINE_VERTICES)
        return;
    m_DebugLines.push_back({ vFrom, 0.f, vColor });
    m_DebugLines.push_back({ vTo, 0.f, vColor });
}

void CRenderer::Render_DebugLines()
{
    if (m_DebugLines.empty())
        return;

    CScopedGpuEvent gpuEvent(m_CommandList, L"Debug Lines");
    CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
    const UINT count = static_cast<UINT>(m_DebugLines.size());
    pFrame->m_DebugLineBuffer->CopyRange(0, m_DebugLines.data(), count);
    m_DebugLines.clear();

    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = m_GameInstance->m_HDRTarget->Get_RTV();
    m_CommandList->OMSetRenderTargets(1, &hdrRtv, true, nullptr);
    m_CommandList->SetGraphicsRootSignature(m_GameInstance->GetRootSignature("CullDebugRS"));
    m_CommandList->SetPipelineState(m_GameInstance->GetPSO("DebugLinePSO"));
    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);

    const D3D12_GPU_VIRTUAL_ADDRESS lines = pFrame->m_DebugLineBuffer->Resource()->GetGPUVirtualAddress();
    m_CommandList->SetGraphicsRootShaderResourceView(1, lines);
    m_CommandList->SetGraphicsRootShaderResourceView(2, lines);     // 안 읽지만 비워 두지 않는다
    _float4x4 viewProj;
    XMStoreFloat4x4(&viewProj, XMMatrixTranspose(m_GameInstance->Get_CameraViewProj()));
    m_CommandList->SetGraphicsRoot32BitConstants(0, 16, &viewProj, 0);
    m_CommandList->DrawInstanced(count, 1, 0, 0);

    m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}
