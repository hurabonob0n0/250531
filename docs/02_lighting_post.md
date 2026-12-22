# 02 조명 · 후처리

[문서 목차](README.md)

## HDR 렌더 타깃

- 모든 씬 패스는 `R16G16B16A16_FLOAT` HDR 타깃에 그린다. 백버퍼(UNORM)에는 마지막 합성 패스만 쓰고, UI는 톤매핑 뒤 백버퍼에 그린다.
- 씬 PSO의 RTV 포맷을 `HDR_FORMAT`으로 바꿨다. UI와 백버퍼 패스만 R8G8B8A8_UNORM.

## Deferred 셰이딩

![G-Buffer](media/gbuffer.jpg)

| RT | 포맷 | 내용 |
| --- | --- | --- |
| 0 알베도 | RGBA8_UNORM_**SRGB** | rgb = 선형 알베도, a = 광택 |
| 1 노멀 | RGBA16_FLOAT | 노멀맵을 적용한 월드 노멀 (8비트면 계단) |
| 2 재질 | RGBA8_UNORM | rgb = FresnelR0, a = 플래그 (0 기본 / 0.5 그림자 · 반사 없음 / 1 조명 없음) |
| 3 발광 | RGBA16_FLOAT | 조명 뒤에 더하는 색 (작전 구역 경계선) |
| 깊이 | 메인 DSV | `R24G8_TYPELESS` 리소스에 SRV(`R24_UNORM_X8_TYPELESS`)를 추가 |

- **기하 패스**: 새 셰이더 없이 `Default.hlsl`/`Default3.hlsl`에 `#ifdef GBUFFER` PS를 추가하고 MRT 4장에 쓴다.
- **라이팅 패스** (`DeferredLighting.hlsl`): 풀스크린 삼각형. `Common.hlsl`을 그대로 include 해서 Forward와 같은 조명 함수를 쓴다. 위치는 저장하지 않고 깊이 + 역 ViewProj로 복원한다.
  ```hlsl
  float4 ndc  = float4(uv.x * 2 - 1, 1 - uv.y * 2, depth, 1);
  float4 posW = mul(ndc, gInvViewProj);  posW.xyz /= posW.w;
  ```
- 깊이 상태: `DEPTH_WRITE → PIXEL_SHADER_RESOURCE | NON_PIXEL_SHADER_RESOURCE`(라이팅 · SSAO) → `DEPTH_WRITE`(스카이 · 반투명).
- G-Buffer는 Clear 하지 않는다. 깊이 1(하늘) 픽셀은 라이팅이 읽지 않고, 나머지는 기하 패스가 전부 덮어쓴다.
- 반투명(포탄 궤적, 파티클, 연막)은 라이팅 뒤 HDR 타깃에 Forward로 그린다.

## 점광원과 세 가지 경로

- `CLightMgr`: 수명이 있는 점광원(`(1 − t)²` 페이드), 그룹 단위 삭제. 머즐 플래시 · 폭발 · 테스트 조명.
- 프레임 리소스마다 `StructuredBuffer<Light>`(최대 1,100개). GPU가 읽는 중인 이전 프레임 버퍼를 덮어쓰지 않는다.

| L 키 | 경로 | 점광원 비용 |
| --- | --- | --- |
| 0 | Forward (오브젝트 PS 안에서 점광원 루프) | 그려진 픽셀(나중에 가려질 것 포함) x 조명 |
| 1 | Deferred 풀스크린 루프 | 화면 픽셀 x 조명 |
| 2 | Deferred 조명 영역 (기본) | 조명마다 자기가 덮는 픽셀만 |

조명 영역 패스는 `DrawInstanced(6, 점광원 수)`다. VS가 조명 구를 감싸는 뷰 공간 상자 8꼭짓점을 투영해 화면 사각형을 만들고(구가 카메라에 걸치면 화면 전체), PS가 깊이로 위치를 복원해 반경 밖이면 discard 한 뒤 가산 블렌딩한다. 구 메시 방식보다 단순하고(카메라가 구 안에 있을 때 처리, 읽기 전용 DSV가 필요 없음), 대신 사각형 모서리 픽셀까지 PS가 돈다.

![point lights](media/point_lights.jpg)

### 측정: 점광원 수별 GPU 시간 (PIX)

| 점광원 | Forward | Deferred 풀스크린 | Deferred 조명 영역 |
| --- | --- | --- | --- |
| 0 | **0.55** | 0.68 | 0.67 |
| 16 | **0.66** | 0.71 | 0.73 |
| 64 | 1.10 | 1.00 | **0.95** |
| 256 | 4.42 | 2.24 | **1.57** |
| 1,024 | 22.94 | 8.22 | **4.07** |
| GPU 프레임 전체 (1,024개) | 24.01 | 9.26 | **5.12** |

- 1,024개에서 GPU 프레임 24.0 → 5.1 ms(약 4.7배). 조명 1개 비용은 21.9 / 7.4 / 3.3 us.
- 조명이 적으면 Forward가 빠르다. Deferred는 G-Buffer를 쓰고 읽는 고정 비용(약 0.12 ms)이 있어서 순위가 16~64개 사이(약 30개)에서 뒤집힌다.
- 측정: PIX Collect Timing Data, 기본 클럭 고정, 위에서 내려다보는 고정 카메라, 점광원은 탱크 주변 300 x 300 m에 반경 15~30 m(고정 씨앗). 조명 관련 패스만 더한 값이다. 이 표는 2026-12-03 측정이라 CSM · SSAO · 풀숲이 들어가기 전 장면이다.

## 선형(감마) 워크플로우

```
텍스처(sRGB) → SRGBToLinear → 조명 · 블렌딩 · Bloom · 톤매핑 (선형) → LinearToSRGB → 백버퍼(UNORM)
```

- 푸는 곳: 디퓨즈 텍스처, 큐브맵, 스카이, 이펙트 색. 노멀맵 · 광택 · 깊이는 데이터라 풀지 않는다.
- 백버퍼를 `_SRGB` RTV로 만들지 않은 이유: UI처럼 sRGB 텍스처를 그대로 찍는 패스까지 바꿔야 해서. 합성 PS 끝에서 직접 인코딩한다.
- G-Buffer 알베도는 `UNORM_SRGB`: 선형 값을 8비트에 그대로 담으면 어두운 색이 계단이 된다.
- 전환하면서 생긴 문제 두 가지(파란 틴트, 지형 위 막)는 [07 문제 해결 사례](07_troubleshooting.md)의 5 · 6번.

## 거칠기를 반영한 프레넬

Schlick 프레넬 `R0 + (1 − R0)(1 − cosθ)^5`는 R0와 상관없이 스치는 각도에서 1이 된다. 그래서 거친 지형도 스치는 각도에서 하늘을 거울처럼 반사했다. `SchlickFresnelRoughness`로 F90을 `max(gloss, R0)`로 제한했다(Lagarde 2011 / LearnOpenGL IBL 형태). 스펙큘러와 큐브맵 반사 둘 다 적용.

## Bloom: Compute 다운샘플 체인

![bloom](media/bloom_stages.jpg)

처음(2주차) 방식은 PS였다: 절반 해상도 bright pass → 9탭 가우시안 가로 · 세로 x 3회 → 합성. 퍼지는 반경이 약 6픽셀뿐이라 해나 폭발이 넓게 번지지 않았다. F4로 지금도 비교할 수 있다.

지금 방식 (`BloomCS.hlsl`, `CRenderer::Render_BloomCS`):

| 단계 | 내용 |
| --- | --- |
| Prefilter | 13탭 다운샘플(Jimenez, CoD: AW) + **Karis 평균**(밝은 픽셀 하나가 깜빡이는 현상 억제) + soft-knee 임계값 |
| 다운 | 13탭으로 6단계(절반 → 1/64) |
| 블러 | 가로 · 세로 분리 11탭 가우시안(σ 2). 256스레드 그룹이 한 줄 256픽셀 + 양쪽 5픽셀을 `groupshared`에 한 번 읽고 공유 |
| 업 | 텐트 필터로 키워 `lerp(Down[i], 업샘플, 0.7)`. 더하기가 아니라 lerp라서 단계를 늘려도 에너지가 1을 넘지 않는다 |

- 비용 0.14 ms(예전 PS 0.06 ms). 맨 아래 단계의 σ가 원래 해상도로 약 128픽셀이라 넓게 번진다.
- 배리어는 모아서 한 번에. 쉬는 상태는 `PIXEL_SHADER_RESOURCE | NON_PIXEL_SHADER_RESOURCE`(합성 PS도, 다음 CS도 바로 읽음).
- groupshared를 쓰는 이유: 11탭이면 픽셀마다 텍스처를 11번 읽는다. 그룹이 한 번씩만 읽어 공유하면 대역폭이 줄어든다.

## HDR 광원 세기

씬 조명이 0~1 범위라 임계값을 넘는 픽셀이 거의 없었다. Bloom이 '1보다 밝은 것만' 번지게 광원을 HDR 값으로 바꿨다.

- 해: `Sky.hlsl`에서 실제 빛 방향에 해 원반 + 후광(50 x 빛 세기). 그림자 방향과 맞는다.
- 예광탄 6배. 발사 · 폭발 섬광은 파티클 색 자체가 HDR 값(최대 16)이다.
- 임계값 기본 1.0: 톤매핑 전 HDR 값에서 1 = 흰 종이 정도. 일반 장면은 번지지 않는다.

## 합성 · 톤매핑

![tonemap](media/tonemap.jpg)

`(씬 + Bloom x 강도) x 노출` → 0 saturate / 1 Reinhard `x / (1 + x)` / 2 ACES 근사(Narkowicz, 기본) → sRGB 인코딩. N 키로 바꾼다.

## SSAO

![CSM 캐스케이드 색(왼쪽)과 SSAO만 보기(오른쪽)](media/csm_ssao.jpg)

*왼쪽: CSM 캐스케이드 색(보기 7), 오른쪽: SSAO 결과만(보기 8). 바퀴 사이와 차체 밑, 풀 뿌리가 어둡다.*

틈과 접촉부(바퀴 사이, 차체 밑, 포탑 아래)를 어둡게 해 물체가 땅에 붙어 보이게 한다. Deferred 전용 (`SSAO.hlsl`, `CRenderer::Dispatch_Ssao`).

1. G-Buffer 직후 깊이 + 노멀을 Compute가 읽는다. 절반 해상도 R8.
2. 뷰 공간 반구 16점. 픽셀마다 Interleaved Gradient Noise로 커널을 돌려 띠 무늬를 고운 노이즈로 바꾼다. 범위 검사로 멀리 떨어진 가림막은 무시한다(없으면 탱크 주변에 검은 후광). 120 m 밖은 서서히 끈다.
3. 가로 · 세로 **bilateral 블러**: 깊이 차이가 2% 넘는 이웃은 섞지 않아 윤곽에서 AO가 배경으로 번지지 않는다.
4. 라이팅에서 **간접광에만** 곱한다(앰비언트, 보조 방향광, 큐브맵 반사). 해는 그림자맵이 맡는다. 둘 다 곱하면 그림자 속이 이중으로 어두워진다.

비용 0.09~0.13 ms. F1 켬/끔, 오른쪽 화살표 보기 8 = AO만.
