# 01 엔진 기반

[문서 목차](README.md)

DX12 자체 엔진(`Client/Engine`, DLL)의 뼈대 중 2026-11 이후 새로 만들거나 고친 부분이다.

## FrameResource와 동기화

- 프레임 리소스 3개를 돌려 쓴다. 칸마다 커맨드 할당자, 패스 상수 버퍼, 업로드 버퍼(오브젝트 데이터 · 간접 인자 · 점광원 · 본 팔레트 · 파티클 · 디버그 선)가 따로 있다.
- `FrameResourceMgr::BeginFrame`이 그 칸의 펜스 값을 기다린다. GPU가 3프레임 전에 쓰던 칸이 끝났을 때만 CPU가 덮어쓴다.
- 업로드 버퍼는 칸마다 `Alloc_*`로 앞에서부터 예약하고, `SignalAndAdvance`에서 0으로 돌린다.
- 측정: 프레임 리소스 3개 ~385 fps(CPU 병목, 펜스 대기 0), 1개 ~260 fps(CPU + GPU 직렬, 대기 ~1.0 ms). tearing 허용 플래그를 켜야 주사율에 묶이지 않는다.

## 디스크립터 힙 구간

shader-visible CBV/SRV/UAV 힙은 한 번에 하나만 바인딩된다. 엔진이 만드는 SRV · UAV와 모델 텍스처가 한 힙을 나눠 쓴다.

| 칸 | 용도 |
| --- | --- |
| 0 | 그림자맵 (CSM Texture2DArray) |
| 1 ~ 8 | HDR, Bloom 2장, G-Buffer 4장, 메인 깊이 |
| 9 ~ 17 | 바퀴 자국 맵, 연막(복셀 · 노이즈 · 결과 · 헤침) |
| 24 ~ 47 | Bloom 체인 6단계 x (Down SRV · UAV, Temp SRV · UAV) |
| 48 ~ 51 | SSAO 결과 · 임시 |
| 52 ~ 76 | Hi-Z 단계별 SRV · UAV + 전체 SRV |
| 77 | 연막 앞 · 뒤 거리 |
| 96 ~ | 모델 텍스처 (`엔진 예약 + 텍스처 인덱스`). 인덱스 0 = 분홍 기본 텍스처 |

- 텍스처 테이블(`gTextureMaps[]`)은 텍스처 구간 시작부터 바인딩하므로 셰이더 쪽 인덱스는 바뀌지 않는다.
- 분홍 기본 텍스처: 로드에 실패하면 0번을 돌려줘서 화면에 바로 보인다.
- RTV 힙도 백버퍼 2칸 뒤에 엔진 예약 9칸(HDR, Bloom, G-Buffer, 연막, 연막 거리)을 둔다.

## CRenderTarget

`RenderTarget.h/.cpp`. HDR, Bloom, G-Buffer, 연막 RT가 모두 이 클래스다.

```cpp
CRenderTarget::Create(w, h, format, clearColor, rtv, srvCpu, srvGpu);  // 리소스 + RTV + SRV
pRT->Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);              // 현재 상태를 기억해 Before를 자동으로
pRT->Clear(cmd);  pRT->Bind_as_Output(cmd);                            // 뷰포트 = RT 크기
```

- 상태를 객체가 기억해서 배리어의 Before를 틀릴 수 없게 했다. Before가 실제 상태와 다르면 Debug Layer #527(BEFORE_AFTER_MISMATCH)이 나는데, 이걸 구조로 막는다.
- 최적화된 클리어 값을 생성 때 넘긴다. Clear 색이 다르면 Debug Layer 경고 #820이 난다.

## 풀스크린 패스

정점 버퍼 없이 `SV_VertexID`로 화면을 덮는 큰 삼각형 하나를 그린다(`PostProcess.hlsl`).

```hlsl
vout.TexC = float2((vid << 1) & 2, vid & 2);                        // (0,0) (2,0) (0,2)
vout.PosH = float4(vout.TexC.x * 2 - 1, 1 - vout.TexC.y * 2, 0, 1); // uv는 아래로, NDC y는 위로
```

- 사각형(삼각형 2개)과 달리 대각선 이음매가 없고, 2x2 쿼드가 대각선에서 낭비되지 않는다.
- HDR(FLOAT) → 백버퍼(UNORM)는 `CopyResource`가 포맷을 못 바꿔서 셰이더로 그린다.
- 루트 시그니처를 바꾸면 루트 인자가 전부 무효가 된다. 후처리 뒤 UI 앞에서 `Bind_DefaultRS_for_MainPass()`로 다시 건다.

## Compute 경로

엔진에 Compute가 없던 상태에서 추가했다.

- `CShader` ST_CS, `CPSO::Create_ComputePSO`, Compute 전용 루트 시그니처(CullRS, BloomCSRS, SsaoRS, HiZRS, TrampleRS, SmokeNoiseRS, SmokeCarveRS).
- 지금 Compute로 도는 것: 컬링, Hi-Z 피라미드, Bloom 체인, SSAO, 풀 눌림 맵, 바퀴 자국, 연막 노이즈, 연막 헤침.
- 버퍼는 `ExecuteCommandLists`가 끝나면 COMMON으로 돌아간다(buffer state decay). 그래서 매 프레임 COMMON에서 시작하는 흐름으로 짜서 프레임 끝에 되돌리는 배리어가 없다.

## GPU 타이머

D3D12 타임스탬프 쿼리로 패스마다 시작 · 끝 시각을 찍어 상태 콘솔에 ms로 띄운다.

- 쿼리 힙: 프레임 리소스 칸 3개 x 타이머 수 x 2.
- Present 직전에 `ResolveQueryData`로 READBACK 버퍼에 쓰고, 3프레임 뒤 같은 칸이 돌아오면 Map 해서 읽는다. 펜스로 이미 끝난 칸이라 CPU가 GPU를 기다리지 않는다.
- 이번 프레임에 안 지나간 패스도 시작 = 끝으로 쿼리를 써 둔다. 한 번도 안 쓴 쿼리를 Resolve 하면 Debug Layer 오류다.
- PIX는 한 프레임 캡처라 설정을 바꿀 때마다 다시 캡처해야 한다. 키로 설정을 바꿔 가며 바로 비교하려고 직접 만들었다(그림자 측정표를 이걸로 채움).

## 상태 콘솔과 PIX 마커

- `CRenderer::Update_StatusConsole`: `AllocConsole`로 콘솔 창을 띄우고 0.25초마다 렌더 설정(경로, Bloom, 톤매핑, SSAO, CSM, 컬링 수, 정적 인스턴스 수, 연막) · CPU 시간 · GPU 패스별 시간을 보여 준다. 닫기 버튼은 없앴다(누르면 게임까지 꺼짐).
- PIX 이벤트 마커: `BeginEvent(0, 유니코드 문자열)`. WinPixEventRuntime 없이 패스 이름(Shadow, Deferred G-Buffer, Deferred Lighting, PostProcess …)을 붙인다.

## 디버그 선

`CRenderer::Add_DebugLine(from, to, color)`.

- 프레임 리소스 업로드 버퍼(정점 16,384개)에 쌓고 정점 버퍼 없이 `SV_VertexID`로 그린다. 깊이 테스트를 꺼서 몸 안의 뼈도 보인다.
- 쓰는 곳: 캐릭터 뼈 · 관절 축(F11), 컬링 경계 구와 고정 절두체(Z, Q).

## COM 누수 656 → 0

종료 시 `ReportLiveDeviceObjects(DETAIL)`로 남은 객체를 보고 하나씩 원인을 찾았다. 자세한 과정은 [07 문제 해결 사례](07_troubleshooting.md)의 1번.

| 원인 | 수정 | Live Object |
| --- | --- | --- |
| `CTextureMgr::Add_Texture`가 이름이 겹치면 넘겨받은 텍스처를 해제하지 않음 + 오브젝트마다 같은 DDS를 다시 로드 | `Find_Texture` + 경로를 받는 오버로드, 호출부 56곳 교체 | 656 → 44 |
| 나무 150그루가 복제한 CBBinding을 `CTree::Free`가 해제하지 않음 → CBBinding이 AddRef한 FrameResourceMgr가 참조 0이 안 됨 | Free에서 해제, ShadowMap · SRV 힙 해제 추가 | 44 → 1 |
| `CVIBuffer` 복사 생성자가 부모 복사 생성자가 이미 한 AddRef를 한 번 더 함 | 중복 2줄 삭제 | 1 → 0 |

## 정렬 버그 (상수 버퍼 256바이트)

`PassConstants`에 float 하나를 더하자 `SetGraphicsRootConstantBufferView`에서 Debug Layer가 멈췄다. 업로드 버퍼는 원소를 256바이트 정렬 크기로 잡는데, 주소 계산은 `sizeof`를 썼다. 원래 크기가 1280바이트(256의 배수)라 우연히 맞던 버그였다. 같은 정렬 크기(`CalcConstantBufferByteSize`)를 쓰도록 고쳤다.
