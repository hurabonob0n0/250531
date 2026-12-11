<!-- 초안 v0.1 (2026-12-02). TODO 표시는 채워야 할 곳 -->

# Two the Tanks

**DirectX 12 자체 엔진으로 만든 3D 멀티플레이 탱크 게임** — PhysX 4.1 궤도 차량 물리, IOCP 서버, 싱글플레이 AI

![gameplay](docs/media/gameplay.gif)

> 드론으로 적을 찾고 → 조준경으로 포격 → 점령 구역을 지켜 승리 (싱글플레이, 실제 플레이 녹화)

- **렌더링**: Deferred 셰이딩 + 점광원 1,000개, HDR · Bloom · ACES 톤매핑, 선형(감마) 워크플로우, PCF 그림자, GPU 스키닝, 궤도 링크 이동
- **GPU 주도 렌더링**: ExecuteIndirect + Compute 절두체 컬링. 나무 15,000그루에서 프레임 130.6ms → 28.3ms (4.6배)
- **엔진**: DX12 FrameResource 3중 버퍼링, PSO · 루트 시그니처 · 디스크립터 힙(엔진 예약 구간 + 바인드리스 텍스처) 관리, 청크 LOD 지형
- **게임**: PxVehicleDriveTank 탱크, IOCP 멀티플레이(최대 8명, 조종수/포수 분리), 서버 규칙을 이식한 싱글플레이 + 적 AI

| 항목 | 내용 |
|---|---|
| 기간 |  (2025-04 ~ 2025-08 팀 개발, 2026-11 ~ 개인 개선) |
| 인원 |  (클라이언트 1 · 서버 1) — 팀 프로젝트 |
| 언어 · 도구 | C++, HLSL(SM 5.1), DirectX 12, PhysX 4.1, FMOD, Assimp(굽기 도구), PIX, Python(쿠킹 도구) |

---

## 내가 맡은 부분

- **DX12 엔진 전반**: 디바이스 · 커맨드 · 동기화, FrameResource, PSO/루트 시그니처/텍스처 관리자, 렌더러
- **렌더링 파이프라인**: 그림자, 노멀맵, HDR 렌더 타깃과 포스트프로세스, Deferred, 점광원, 선형 워크플로우, GPU 스키닝, 궤도 링크 이동, GPU 주도 렌더링(간접 그리기 · Compute 컬링)
- **품질 개선**: COM 누수 656 → 0, 정렬 · 동기화 버그, 입력 · 지형 높이 불일치 수정 (아래 문제 해결 사례)
- **싱글플레이**: 서버 게임 규칙의 클라이언트 이식(`COfflineMatch`)과 적 AI

팀원 담당: IOCP 서버와 패킷 처리(`Server/`, `ClientPacketHandler`), 로비 · 방

---

## 렌더링 파이프라인

```mermaid
flowchart LR
    A[BeginFrame<br/>펜스 대기] --> B[Shadow<br/>8192² D24]
    B --> C{경로}
    C -->|Forward| D[Forward Scene<br/>조명+점광원 루프]
    C -->|Deferred| E[G-Buffer 4장<br/>알베도·노멀·재질·발광]
    E --> F[Deferred Lighting<br/>깊이→위치 복원]
    F --> G[Point Lights<br/>화면 사각형 · 가산]
    D --> H[Sky + 반투명<br/>forward]
    G --> H
    H --> I[Bright Pass<br/>½ 해상도]
    I --> J[Gaussian 가로/세로<br/>핑퐁 ×3]
    J --> K[합성 + ACES<br/>+ sRGB 인코딩]
    K --> L[UI] --> M[Present]
```

모든 씬 패스는 HDR 렌더 타깃(R16G16B16A16_FLOAT)에 그리고, 마지막 합성 패스에서만 백버퍼(UNORM)에 sRGB로 쓴다. UI는 톤매핑 뒤에 그린다.

### Deferred + 점광원

![G-Buffer](docs/media/gbuffer.jpg)
*왼쪽 위부터 알베도 · 노멀 · 깊이 · 최종 조명*

- G-Buffer: 알베도 RGBA8 **sRGB**(a = 광택) · 노멀 RGBA16F · 재질 RGBA8(FresnelR0 + 플래그) · 발광 RGBA16F. 위치는 저장하지 않고 깊이 + 역 ViewProj 로 복원
- 점광원은 인스턴스마다 뷰 공간 상자 8꼭짓점을 투영한 **화면 사각형**만 그리고, 픽셀에서 반경을 다시 검사해 가산 블렌딩
- L 키로 Forward / Deferred(풀스크린 루프) / Deferred(조명 영역) 세 경로를 바꿔 같은 장면을 비교

![point lights](docs/media/point_lights.jpg)
*점광원 0 / 64 / 1,024개*

#### 성능: 점광원 수별 GPU 시간

같은 장면에서 L 키로 경로만 바꿔 PIX로 잰 값이다. 단위는 ms이고, 조명 관련 패스만 더했다(Forward = Forward Scene / Deferred = G-Buffer + Lighting + Point Lights). 그림자 패스(≈0.82ms)와 포스트프로세스(≈0.12ms)는 세 경로 모두 같아서 뺐다.

| 점광원 | Forward | Deferred 풀스크린 루프 | Deferred 조명 영역 |
|---|---|---|---|
| 0 | **0.55** | 0.68 | 0.67 |
| 16 | **0.66** | 0.71 | 0.73 |
| 64 | 1.10 | 1.00 | **0.95** |
| 256 | 4.42 | 2.24 | **1.57** |
| 1,024 | 22.94 | 8.22 | **4.07** |
| *GPU 프레임 전체 (1,024개)* | *24.01* | *9.26* | ***5.12*** |

- **점광원 1,024개에서 GPU 프레임 24.0ms → 5.1ms (약 4.7배)**. 조명 1개가 늘 때 드는 비용은 Forward 21.9us, 풀스크린 루프 7.4us, 조명 영역 3.3us
- **조명이 적으면 Forward가 더 빠르다.** Deferred는 G-Buffer 4장을 쓰고 다시 읽는 고정 비용(약 0.12ms)이 있어서, 순위는 점광원 16~64개 사이(약 30개)에서 뒤집힌다
- Forward와 풀스크린 루프는 둘 다 '픽셀 × 조명 전체' 루프다. 그런데도 Forward가 3배 비싼 이유는 겹쳐 그려지거나 나중에 가려질 픽셀까지 조명을 계산하기 때문이다. Deferred는 화면에 남은 픽셀만 한 번 계산한다
- 조명 영역 경로는 조명마다 화면 사각형 안의 픽셀만 처리한다. 그래서 비용이 조명 개수가 아니라 조명이 덮는 면적의 합에 비례한다

<sub>측정: PIX GPU 캡처 → Collect Timing Data, 기본 클럭 고정, 패스별 이벤트 마커. GPU NVIDIA GEFORCE RTX 4070, 해상도 1920x1080. 카메라는 위에서 내려다보는 고정 시점이고, 점광원은 탱크 주변 300×300m에 반경 15~30m(고정 seed). 빌드는 Debug다(PhysX 라이브러리가 Debug용으로만 빌드돼 있어서). 대신 셰이더는 최적화해서 컴파일했고 Debug Layer는 껐다. 표의 값은 CPU 빌드 구성의 영향을 거의 받지 않는 GPU 시간이다.</sub>

### HDR · Bloom · 톤매핑 · 감마

![bloom](docs/media/bloom_stages.jpg)
*Bright pass(휘도 기반, ½ 해상도) → 분리형 가우시안(9탭을 선형 샘플 5번으로) → 합성*

![tonemap](docs/media/tonemap.jpg)
*톤매핑 없음(saturate) / Reinhard / ACES*

- 텍스처를 선형으로 풀어 조명하고 마지막에 sRGB로 인코딩. 노멀맵 · 광택 같은 데이터 텍스처는 선형 그대로
- 스치는 각도에서 거친 지형이 거울처럼 하늘을 반사하던 문제 → Schlick 프레넬의 F90 을 광택으로 제한

### GPU 스키닝 · 애니메이션 블렌딩

![skinning](docs/media/skinning_blend.gif)
*속도에 따라 Idle → Walk → Run 1D 블렌드*

- FBX 를 직접 읽지 않고 굽기 도구(`Client/Tools/SkinBaker`, Assimp)로 `.skm`/`.anm` 바이너리로 → 게임은 Assimp 를 쓰지 않는다
- 키프레임 이분 탐색 + 위치·스케일 Lerp / 회전 Slerp, 크로스페이드(전환 중 재전환은 현재 포즈를 스냅샷), 걷기·달리기 위상 동기화
- 본 팔레트는 FrameResource 의 StructuredBuffer + 루트 SRV (캐릭터마다 구간만 다르게, 디스크립터 불필요). 그림자 · Forward · G-Buffer 세 패스가 같은 팔레트

### 궤도 링크 이동 · 바퀴 회전

![track](docs/media/track.gif)
*링크 조각이 경로를 따라 이동하고 바퀴 18개가 주행 거리에 맞춰 회전 (F8 촬영 카메라, 실제 플레이 녹화)*

- 이 궤도는 링크 조각 3,320개를 따로 모델링했고 UV 가 링크마다 반복돼 **UV 스크롤이 통하지 않는다**
- 쿠킹 도구(`Client/Tools/TrackRigBaker`)가 연결구 82개로 핀 경로를 만들고 조각마다 경로 위치를 붙인다 → 정점 셰이더가 조각을 경로를 따라 (주행 거리 ÷ 피치)의 **소수부만큼** 강체 이동. 한 칸 차면 그림이 같아 이음매가 없다
- 원본의 고르지 않은 링크 간격(0.09 ~ 0.37m)은 '고른 경로'로 셰이더에서 교정. 서스펜션 처짐은 이동 후 위치 기준으로
- 바퀴 18개는 차체 이동량에서 구한 좌우 궤도 거리 ÷ 반지름만큼 차축으로 회전 (제자리 선회 포함)

### GPU 주도 렌더링 (ExecuteIndirect + Compute 절두체 컬링)

예전에는 오브젝트마다 상수 버퍼를 갱신하고 루트 CBV를 바꾼 뒤 Draw를 불렀다. 이 방식은 CPU 비용이 오브젝트 수에 정비례한다. 지금은 아래 순서로 그린다.

1. 오브젝트는 렌더러에 **제출만** 한다 (`CRenderer::Submit_Instance`: 월드 행렬 · 재질 · 경계 구)
2. 렌더러가 정점 버퍼 주소로 정렬해 **같은 메시를 연속 구간으로** 모은다. 오브젝트 데이터는 StructuredBuffer 하나에 넣고, 간접 인자는 메시마다 하나씩 만든다. Clone한 탱크 여러 대도 GPU 버퍼가 같아서 하나로 묶인다
3. **Compute Shader가 절두체 컬링**을 한다. 스레드 하나가 인스턴스 하나의 경계 구를 평면 6개와 검사하고, 보이면 인자의 InstanceCount를 `InterlockedAdd`로 올리고 보이는 목록에 칸 번호를 쓴다. 그림자 · 메인 패스는 각자의 절두체로 따로 컬링한다
4. 패스마다 **ExecuteIndirect 한 번**으로 그린다. 정점 셰이더는 `gObjectData[gVisibleObjects[base + SV_InstanceID]]`로 자기 데이터를 찾는다

디버그 보기: Z 키 = 경계 구 (초록 = 그려짐, 빨강 = 잘림), Q 키 = 컬링 카메라를 고정하고 밖에서 확인

#### 성능: 나무 수별 CPU 시간

같은 장면에서 나무만 F5로 늘려 잰 값이다. 추가 나무는 고정 seed라서 두 빌드에서 배치가 같다. 단위는 ms다.

| 나무 | 전: 오브젝트별 CB + Draw | 후: GPU 주도 | 프레임 차이 | 렌더 명령 기록 (전 → 후) |
|---|---|---|---|---|
| 150 | 3.5 | **2.9** | 1.2배 | 2.6 → 1.9 |
| 1,500 | 14.8 | **5.4** | 2.7배 | 13.4 → 2.3 |
| 15,000 | 130.6 (약 8fps) | **28.3** (약 35fps) | **4.6배** | 124.1 → 5.3 |

- **나무 15,000그루에서 프레임 130.6ms → 28.3ms (4.6배)**
- 예전 방식은 CPU 시간이 나무 수에 정비례한다. 나무 하나에 약 8us가 들고, 그 대부분이 렌더 명령 기록이다. 지금은 나무가 100배 늘어도 렌더 명령 기록이 2.8배만 늘어난다
- **남은 병목**: 15,000그루에서 남은 CPU 약 22ms는 나무마다 매 프레임 월드 행렬과 경계 구를 다시 계산해 제출하는 비용이다. 예전 방식도 같은 계산을 렌더 명령 기록 안에서 했다. 나무는 움직이지 않으므로, 정적 오브젝트 데이터를 GPU에 한 번만 올려 두면 이 비용을 없앨 수 있다(다음 단계)
- 아직 남은 한계: InstanceCount가 0인 인자도 ExecuteIndirect가 처리한다(count buffer로 압축하지 않음)

<sub>측정: 엔진 상태 콘솔, QueryPerformanceCounter, 0.25초 평균. '렌더 명령 기록'은 `CRenderer::Render()` 시작부터 Present 직전까지다. '전' 빌드는 GPU 주도 렌더링을 넣기 직전 커밋에 같은 측정 코드만 얹었다. 빌드는 Debug다(PhysX 라이브러리가 Debug용으로만 빌드돼 있어서). 그래서 CPU 시간의 절대값은 Release보다 크고, 배수로 비교해야 한다. 그 밖의 조건: Deferred 조명 영역 경로, 점광원 0, 위에서 내려다보는 고정 카메라, 적 탱크 없음, RTX 4070, 1920x1080.</sub>

---

## 엔진 구조

```mermaid
flowchart TB
    subgraph MainApp["MainApp (게임)"]
        Tank[CTank<br/>PhysX 탱크 · 포탑 · 궤도]
        Match[COfflineMatch<br/>싱글 규칙 · AI]
        Net[Network_Manager<br/>ClientPacketHandler]
        Char[CCharacter · UI · Effect]
    end
    subgraph Engine["Engine (DX12, DLL)"]
        GI[CGameInstance]
        R[CRenderer<br/>패스 · 포스트프로세스]
        FR[FrameResourceMgr<br/>펜스 · 3중 버퍼]
        PSO[PSO · RootSignature · Shader 관리자]
        Tex[TextureMgr<br/>SRV 힙 0~15 엔진 · 16~ 텍스처]
        Obj[ObjectMgr · Component]
    end
    Phys["PhysicsEngine (PhysX 4.1 래퍼)"]
    Server["Server (IOCP)"]
    MainApp --> GI
    GI --> R & FR & PSO & Tex & Obj
    Tank --> Phys
    Net <--> Server
```

---

## 문제 해결 사례

| 문제 | 원인 | 해결 | 결과 |
|---|---|---|---|
| 종료 시 D3D 객체 **656개** 누수 | 텍스처 이름 중복 시 미해제 + 오브젝트마다 재로드 / 나무 CBBinding 미해제 → 매니저가 참조를 놓지 못해 `Free()` 가 한 번도 안 불림 | 중복 검사 후 재사용, 해제 순서·누락 수정, `ReportLiveDeviceObjects` 로 추적 | **656 → 0** |
| 구조체에 float 하나 추가하자 Debug Layer 중단 | 상수 버퍼를 쓰는 쪽은 256 정렬, 주소 계산은 `sizeof` — 원래 1280B 라 우연히 맞던 버그 | 같은 정렬 크기를 쓰도록 수정 | 구조체 변경에 안전 |
| 탱크가 움직이면 정적 물체 그림자가 회전 | 그림자 카메라 위치가 원점 기준 고정, 바라보는 점만 탱크를 따라감 | 빛 위치도 탱크를 따라가게 | 그림자 방향 · 길이 일정 |
| fps 가 낮을수록 마우스가 덜 돎 | WM_INPUT 이동량을 누적하지 않고 덮어씀 (1000Hz 마우스, 60fps 면 1/16 만 반영) | 프레임 동안 누적 | fps 와 무관한 감도 |
| 캐릭터 발이 지형에 묻히거나 뜸 | 렌더 메시는 4m 정점(LOD 도입 때 변경), 높이 함수는 1m 샘플로 보간 | LOD0 1m + 높이 함수를 메시와 같은 격자로 (PhysX heightfield 와 1cm 이내 일치 확인) | 탱크 · 캐릭터 · 카메라가 보이는 바닥과 일치 |
| Mixamo 애니메이션이 팔꿈치만 움직임 | Assimp 가 PreRotation 있는 뼈를 가짜 피벗 노드로 쪼개 채널 이름 불일치 (53채널 중 10개만 연결) | 굽기 도구에서 피벗 체인을 합쳐 진짜 뼈 트랙으로 | 52트랙 모두 연결, 엔진 코드 변경 없음 |

---

## 빌드 · 실행

**요구 사항**: Windows 10/11, Visual Studio 2022 (C++ 데스크톱), Windows SDK 10, DX12 GPU (VRAM 2GB 이상 권장 — 지형 정점 버퍼 약 740MB)

1. `Client/Client.sln` 을 열고 **x64 / Debug**
2. `Project1`(PhysicsEngine) → `Engine` 빌드
3. `Client/UpdateLib.bat` 실행 (엔진 헤더 · lib · dll 을 Reference 와 MainApp/bin 으로 복사)
4. `00.MainApp` 빌드 → 실행 (작업 디렉터리 `Client/MainApp/Default`)
   - 메뉴에서 **싱글플레이**, 또는 실행 인자 `-offline` 으로 메뉴를 건너뛴다
5. 멀티플레이: `Server/Server.sln` 의 GameServer 를 실행한 뒤 클라이언트에서 멀티플레이 (기본 `127.0.0.1:7777`)

선택: 스키닝 캐릭터는 Mixamo FBX(저작권상 저장소 미포함)를 `MainApp/bin/Models/Character/` 에 넣고 `Client/Tools/SkinBaker/bake_character.bat`. 없으면 캐릭터 없이 실행된다.

### 조작

| 키 | 기능 |
|---|---|
| W/S · R/F · X/V | 왼쪽 / 오른쪽 궤도 전진 · 브레이크 · 후진 |
| 마우스 우클릭 | 3인칭 ↔ 포수(조준경) |
| 마우스 좌클릭 | 사격 (포수 모드) |
| Y / T → 1~9 | 드론 / 에어드롭 구역 선택 |
| L · B · N · H | 렌더 경로 · Bloom 보기 · 톤매핑 · G-Buffer 썸네일 |
| P | 테스트 점광원 0 / 16 / 64 / 256 / 1024 |
| F7 · F8 · F9 | 캐릭터 카메라 · 렌더 촬영 카메라 · UI 숨기기 |

---

## 폴더 구조

```
Client/
  Engine/          DX12 엔진 (DLL)
  MainApp/         게임. bin/Shaders1 = 런타임 컴파일 HLSL
  PhysicsEngine/   PhysX 4.1 래퍼 (Project1)
  Tools/           SkinBaker (FBX → .skm/.anm), TrackRigBaker (궤도 링크 리그)
  Reference/       엔진 헤더 · lib 복사본 (UpdateLib.bat)
Server/            IOCP 게임 서버
docs/media/        README 이미지
```
