# 기술 문서

`dx12-review` 브랜치에서 2026-11 ~ 2026-12에 다시 손본 내용 전체를 정리한 문서다. 저장소 첫 화면의 [README](../README.md)는 요약이고, 여기는 기능마다 **무엇을 · 어떻게 · 왜 · 한계 · 측정값**을 적었다.

| 문서 | 내용 |
| --- | --- |
| [01 엔진 기반](01_engine.md) | FrameResource, 디스크립터 힙 구간, 렌더 타깃, 풀스크린 패스, Compute 경로, GPU 타이머, 상태 콘솔, 디버그 선, COM 누수 정리 |
| [02 조명 · 후처리](02_lighting_post.md) | HDR, Deferred + 점광원 3경로, 선형 워크플로우, 프레넬, Bloom(PS → Compute 체인), 톤매핑, HDR 광원, SSAO |
| [03 그림자](03_shadows.md) | 섀도우맵 → CSM 3단계, 텍셀 스내핑, bias, PCF, 해상도 x PCF 측정표 |
| [04 GPU 주도 렌더링](04_gpu_driven.md) | 오브젝트 버퍼, ExecuteIndirect, Compute 절두체 컬링, 정적 오브젝트 GPU 상주, Hi-Z 가림 컬링, 측정 |
| [05 환경 · 이펙트](05_environment_fx.md) | 지형(LOD · 높이 일치 · 사막 색), 풀숲, 바퀴 자국, 볼류메트릭 연막, 전투 파티클, 연막 뒤 이펙트 가리기 |
| [06 애니메이션 · 물리 · 게임플레이](06_animation_physics_gameplay.md) | GPU 스키닝 · 블렌딩, 궤도 링크 · 바퀴, PhysX 탱크(제자리 선회), 물리 스텝 제한, TPS 카메라, 싱글플레이 AI |
| [07 문제 해결 사례](07_troubleshooting.md) | 버그 18건: 증상 → 원인 → 해결 → 결과 |
| [08 조작 키 · 디버그 보기](08_controls_debug.md) | 게임 키, 렌더링 비교 키, 디버그 보기, 실행 인자 |
| [09 변경 기록](09_history.md) | 기간별 커밋 표 |

---

## 기능 지도

| 분야 | 기능 | 핵심 파일 | 키 |
| --- | --- | --- | --- |
| 엔진 | 디스크립터 힙 엔진 예약 구간(0~95) + 텍스처 구간 | `Engine_Config.h`, `TextureMgr.cpp` | - |
| 엔진 | `CRenderTarget` (리소스 + RTV/SRV + 상태 추적) | `RenderTarget.cpp` | - |
| 엔진 | Compute 경로 (CS 셰이더, Compute PSO, 전용 루트 시그니처) | `Shader.cpp`, `PSO.cpp`, `RootSignature.cpp` | - |
| 엔진 | GPU 타임스탬프 타이머 + 상태 콘솔 | `Renderer.cpp` | - |
| 조명 | HDR 렌더 타깃 + 풀스크린 후처리 | `PostProcess.hlsl` | - |
| 조명 | Deferred (G-Buffer 4장) + 점광원 3경로 비교 | `DeferredLighting.hlsl`, `LightMgr.cpp` | L, P |
| 조명 | 선형(감마) 워크플로우, 거칠기 반영 프레넬 | `Common.hlsl` | - |
| 후처리 | Bloom 6단계 Compute 체인 (13탭 + Karis, groupshared 블러, 텐트 업) | `BloomCS.hlsl` | F4, B |
| 후처리 | 톤매핑 (없음 / Reinhard / ACES) | `PostProcess.hlsl` | N |
| 후처리 | SSAO (절반 해상도 Compute, bilateral 블러) | `SSAO.hlsl` | F1 |
| 그림자 | CSM 4096² x 3 + 텍셀 스내핑 + 캐스케이드별 GPU 컬링 | `ShadowMap.cpp`, `Common.hlsl` | F2, F3 |
| GPU 주도 | 제출 → 정렬 → ExecuteIndirect | `Renderer.cpp` | - |
| GPU 주도 | Compute 절두체 컬링 | `Cull.hlsl` | C, Z, Q |
| GPU 주도 | 정적 오브젝트 GPU 상주 (95만 인스턴스) | `Renderer.cpp` | F5 |
| GPU 주도 | Hi-Z 가림 컬링 | `HiZ.hlsl`, `Cull.hlsl` | Ins |
| 환경 | 풀숲 47만 덤불 (거리 LOD 2단계, 바람, 탱크에 눌림) | `Grass.cpp`, `Default.hlsl`, `Trample.hlsl` | G |
| 환경 | 바퀴 자국 (Compute 텍스처) | `Trample.hlsl`, `Default.hlsl` | - |
| 환경 | 사막 지형 색 (텍스처 밝기 결 + 모래 팔레트) | `Default.hlsl` | - |
| 이펙트 | 볼류메트릭 연막 (플러드 필 복셀 + 3D 노이즈 레이마칭) | `SmokeFloodFill.cpp`, `Smoke.hlsl` | E, F6 |
| 이펙트 | 전투 파티클 (노이즈 모양 7종, 프리멀티플라이드 한 패스) | `Particle.hlsl`, `BulletPath.cpp` | - |
| 이펙트 | 연막 뒤 이펙트 가리기 (연막 앞 · 뒤 거리 MRT) | `Smoke.hlsl`, `Particle.hlsl` | F6 |
| 애니메이션 | GPU 스키닝, 크로스페이드, 1D 블렌드, 굽기 도구 | `Animator.cpp`, `Tools/SkinBaker` | U, J, K, O, I |
| 애니메이션 | 궤도 링크 이동 + 바퀴 회전 | `Common.hlsl`, `Tools/TrackRigBaker` | - |
| 물리 | PxVehicleDriveTank 제자리 선회, 물리 스텝 제한 | `MyPhysicsEngine.cpp`, `MainApp.cpp` | - |
| 게임 | TPS 스프링 암 카메라 | `Camera_Free.cpp` | - |
| 게임 | 싱글플레이 규칙 + 적 AI | `OfflineMatch.cpp` | `-offline` |

## 프레임 하나의 순서 (현재)

```
BeginFrame        펜스 대기 (프레임 리소스 3개를 돌려 씀)
Update / LateTick 동적 오브젝트는 Submit_Instance / Submit_Draw 만 한다. 정적(나무 · 풀)은 로딩 때 Submit_Static 한 번
Physics           PhysX 한 스텝 (최대 1/30초로 제한)

CRenderer::Render()
  Read_GpuTimers / Read_CullStats   3프레임 전 이 칸의 GPU 시간 · 컬링 개수 (펜스로 끝난 칸이라 기다리지 않음)
  Run_Submitters                    지형 청크 제출 (카메라 · 그림자 행렬이 정해진 뒤)
  Build_StaticDraws                 정적 집합이 바뀐 프레임만 (로딩, F5)
  Build_IndirectDraws               동적: 정렬 → 오브젝트 버퍼 → 인자 템플릿 + 컬링 입력
  Dispatch_Culling          [CS]    패스 4개 = 그림자 캐스케이드 0 · 1 · 2 + 메인. 메인은 Hi-Z 가림 검사도
  Dispatch_GrassTrample     [CS]    풀 눌림 맵 + 바퀴 자국 맵
  Prepare_Smoke             [CS]    노이즈(처음 한 번), 새 연막 업로드, 탱크가 헤친 자리
  그림자                            캐스케이드마다 ExecuteIndirect (PS 없는 PSO)
  Deferred                          G-Buffer (ExecuteIndirect) → SSAO [CS] → 라이팅 → 점광원(화면 사각형, 가산)
                                    → 스카이 → 연막 레이마칭(절반 해상도) + 합성 → 포탄 궤적 → 전투 파티클
  디버그                            경계 구(Z), 디버그 선(F11)
  Build_HiZ                 [CS]    메인 깊이 → max 피라미드 (다음 프레임 컬링용)
  후처리                    [CS]    Bloom 체인 → 합성 + ACES + sRGB 인코딩 → 백버퍼
  UI → Resolve_GpuTimers → Present
```

## 지금 프레임 비용 (2026-12-22)

TPS 기본 카메라, 사막 지형, 풀 덤불 475,178개 + 나무 150그루(정적 950,558 인스턴스), 적 탱크 1대, 점광원 0. 엔진 GPU 타이머 0.25초 평균.

| 항목 | ms |
| --- | --- |
| 프레임 | 3.88 (258 fps) |
| CPU 작업 (펜스 대기 뒤 ~ Present 직전) | 3.46 |
| **GPU 전체** | **3.51** |
| 컴퓨트 (컬링 · 눌림 맵 · 연막 준비) | 0.22 |
| 그림자 (캐스케이드 3장) | 1.11 |
| 씬 (G-Buffer, 풀 포함) | 1.67 |
| 라이팅 / SSAO | 0.11 / 0.10 |
| Hi-Z 피라미드 | 0.02 ~ 0.12 |
| 후처리 (그중 Bloom) | 0.17 (0.14) |

## 측정 조건 (따로 적지 않으면)

- **Debug 빌드**: PhysX 라이브러리가 Debug용으로만 빌드돼 있다. 셰이더는 최적화해서 런타임 컴파일한다. CPU 시간의 절대값은 Release보다 크므로 배수로 본다.
- GPU NVIDIA GeForce RTX 4070, 1920x1080 창 모드, `-offline`(싱글플레이) 실행.
- GPU 시간: 엔진 GPU 타이머(타임스탬프 쿼리) 또는 PIX GPU 캡처(점광원 표).
- 확인: D3D12 Debug Layer를 켠 채로 실행해 ERROR가 없는지, 종료 시 Live Object가 없는지 본다.

## 담당

서버 · 네트워크(`Server/`, `ClientPacketHandler`)와 로비 · 방은 팀원 담당이다. 이 문서의 기능은 클라이언트 엔진 · 렌더링 · 게임 쪽이다.
