#pragma once
// CRenderer 를 기능별 .cpp(Renderer.cpp, Renderer_*.cpp)로 나눈 파일들이 같이 쓰는 것.
// 엔진 내부 전용이라 Reference/Headers 로 복사하지 않는다.
#include "Renderer.h"
#include "ShadowMap.h"
#include "RenderObject.h"
#include "GameInstance.h"
#include "FrameResourceMgr.h"
#include "VIBuffer.h"
#include "SmokeFloodFill.h"
#include <DirectXPackedVector.h>

// PIX 이벤트 (패스별 GPU 시간 측정용). WinPixEventRuntime 없이 커맨드 리스트의 BeginEvent/EndEvent 를 직접 쓴다
// metadata 0 = 유니코드 문자열 (PIX 의 옛 방식 형식). PIX 타임라인에 이름 붙은 구간으로 보인다
inline void BeginGpuEvent(ID3D12GraphicsCommandList* pCommandList, const wchar_t* name)
{
    pCommandList->BeginEvent(0, name, static_cast<UINT>((wcslen(name) + 1) * sizeof(wchar_t)));
}
inline void EndGpuEvent(ID3D12GraphicsCommandList* pCommandList)
{
    pCommandList->EndEvent();
}
struct CScopedGpuEvent
{
    ID3D12GraphicsCommandList* m_pCommandList;
    CScopedGpuEvent(ID3D12GraphicsCommandList* pCommandList, const wchar_t* name) : m_pCommandList(pCommandList) { BeginGpuEvent(pCommandList, name); }
    ~CScopedGpuEvent() { EndGpuEvent(m_pCommandList); }
};

// 렌더 경로 (L 키 순환). Engine_Config.h RENDER_PATH_DEFAULT
//   0 Forward, 1 Deferred (점광원 풀스크린 루프), 2 Deferred (점광원 화면 영역만)
enum RENDER_PATH { RP_FORWARD, RP_DEFERRED_FULLSCREEN, RP_DEFERRED_VOLUME, RP_END };

// 여러 파일이 같이 읽고 쓰는 렌더러 상태. 대부분 디버그 키(Handle_DebugKeys)가 바꾸고 각 패스가 읽는다.
// 정의는 Renderer.cpp. 한 파일에서만 쓰는 상태는 그 파일 안에 static 으로 둔다.
namespace RendererState
{
    extern int   DebugMode;         // 오른쪽 화살표: 화면 보기 (0 조명 결과, 1 노멀 … 7 캐스케이드, 8 AO)

    // Bloom 디버그/조절 (Engine_Config.h BLOOM_THRESHOLD_DEFAULT)
    //   위/아래 화살표 : bright pass 임계값 ±0.05
    //   B             : 화면 보기 순환 0 = 최종 씬, 1 = bright pass 결과(블러 안 함), 2 = 블러까지 끝난 Bloom
    //   PageUp/PageDown : Bloom 강도 ±0.1 (0 이면 Bloom 끔 → on/off 비교 스크린샷용)
    //   N             : 톤매핑 모드 순환 0 없음(saturate), 1 Reinhard, 2 ACES
    //   F4            : Bloom 방식 0 = 2주차 PS (절반 해상도 블러 3회), 1 = 8주차 Compute 다운샘플 체인
    extern float BloomThreshold;
    extern int   BloomDebugView;
    extern int   BloomMethod;
    extern bool  SsaoEnabled;       // F1: SSAO 켬/끔 (Deferred 전용)
    extern bool  HiZEnabled;        // Ins: Hi-Z 가림 컬링 켬/끔 (메인 패스만)
    extern float BloomIntensity;
    extern int   TonemapMode;
    extern int   RenderPath;        // RENDER_PATH

    extern bool  ShowGBufferThumbnails;            // H: G-Buffer 썸네일. Deferred 경로에서만 그린다 (Forward 는 G-Buffer 를 안 채운다)
    extern UINT  s_LastCullCount[2];               // 상태 콘솔용: 지난 프레임 컬링 입력 수 (그림자, 메인)
    extern UINT  s_LastArgCount;                   // 상태 콘솔용: 지난 프레임 간접 인자 수
    extern bool  FreezeCulling;                    // Q: 컬링 카메라 고정 (고정한 순간의 카메라·그림자 절두체로 계속 컬링 → 카메라를 옮겨 잘린 것을 밖에서 본다)
    extern _float4x4 FrozenViewProj[CULL_PASS_COUNT];   // 패스별 고정한 ViewProj (캐스케이드 3 + 메인)
    extern bool  GpuCulling;                       // C: GPU 절두체 컬링 켜기/끄기 (끄면 CS 가 검사 없이 전부 '보임'으로 쓴다. 전/후 측정용)
    extern bool  HideUI;                           // F9: UI(조준선, 체력바, 나침반) 숨기기. 스크린샷·영상 촬영용
    extern int   SmokeView;                        // F6: 연막 보기 (0 보통, 1 복셀만 = 플러드 필 결과, 2 끔, 3 보통 + 이펙트 가림 끔 = 수정 전 비교용)

    // 이번 프레임 점광원 개수 (Render() 시작에서 CLightMgr 가 FrameResource 버퍼에 올린 수)
    extern UINT  PointLightCount;

    // [측정] CPU 시간 (GPU 주도 렌더링 전/후 비교, measure-before 브랜치에도 같은 코드)
    //   CPU 작업 = 펜스 대기 직후(CGameInstance::Update) ~ Present 직전: 오브젝트 Tick/LateTick + 렌더 명령 기록. 펜스 대기·Present 는 뺀다
    //   Render 기록 = CRenderer::Render() 시작 ~ Present 직전,  제출 정리 = Run_Submitters + Build_IndirectDraws (현재 빌드만)
    //   상태 콘솔 주기(0.25초) 평균
    extern LARGE_INTEGER s_QpcFreq;
    extern LARGE_INTEGER s_FrameCpuStart;
    extern double s_SumCpuMs, s_SumRenderMs, s_SumBuildMs;
    extern UINT   s_TimedFrames;
}
