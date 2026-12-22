# 04 GPU 주도 렌더링

[문서 목차](README.md)

```
[전]  오브젝트마다: CBBinding 갱신(Map 복사) → 루트 CBV 설정 → DrawIndexedInstanced(…, 1, …)
      그림자 · 메인 패스에서 각각. CPU 시간이 오브젝트 수에 정비례

[후]  동적 오브젝트: LateTick에서 Submit_Instance / Submit_Draw 만
      정적 오브젝트: 로딩 때 Submit_Static 한 번 (GPU에 상주)
      Render(): 정렬 · 묶기 → Compute 컬링(절두체 + Hi-Z) → 패스 x 파이프라인 종류마다 ExecuteIndirect
```

| 단계 | 커밋 | 내용 |
| --- | --- | --- |
| 1 | afb38aa | 오브젝트 데이터를 StructuredBuffer 하나에, 나무 인스턴싱 |
| 2 | 7464f1f, 15a6056, ddbcee5 | 제출 → 정렬 → ExecuteIndirect. 탱크 · 지형 · 드론 · 캐릭터도 |
| 3 | 4e72c4d | Compute 절두체 컬링 + 경계 구 디버그 보기 |
| 4 | 8a6088c | 정적 오브젝트 GPU 상주 |
| 5 | 4b1e19f | Hi-Z 가림 컬링 |

## 1. 오브젝트 버퍼

`ObjectData` 112 B (`Engine_Struct.h` ↔ `Common.hlsl`, `static_assert`로 크기 고정)

| 오프셋 | 필드 | 뜻 |
| --- | --- | --- |
| 0 | `World` | 전치해서 저장 (HLSL column_major) |
| 64 | `UVScaleOffset` | `uv * xy + zw` (예전 4x4 TexTransform 대신) |
| 80 / 84 | `MaterialIndex` / `ExtraIndex` | 재질 칸 / 추가 데이터 칸 (궤도 변형, 본 팔레트 시작) |
| 88 / 92 / 96 | `ObjectType` / `Team` / `Param` | 작전 구역, 팀 색 등 |

- 궤도 변형(처짐 · 링크 이동)은 `TrackDeformData` 64 B를 별도 버퍼에 두고 `ExtraIndex`로 가리킨다. 모든 오브젝트가 궤도 때문에 구조체를 키우지 않게.
- PS는 b0(오브젝트 상수 버퍼)를 읽지 않고 VS가 넘긴 재질 · 타입 · 팀을 쓴다. 그래서 기존 PS를 그대로 공유한다.

## 2. 제출 → 정렬 → ExecuteIndirect

커맨드 시그니처 = 56 B 인자:

```
VERTEX_BUFFER_VIEW (16B) | INDEX_BUFFER_VIEW (16B) | CONSTANT → slot 13 gObjectBase (4B) | DRAW_INDEXED (20B)
```

- VBV · IBV를 인자에 넣었으므로 메시가 달라도 ExecuteIndirect 한 번으로 그린다.
- `SV_InstanceID`는 `StartInstanceLocation`과 상관없이 항상 0부터다. 그래서 인자마다 "내 오브젝트 데이터가 어디서 시작하는지"를 루트 상수로 따로 넘긴다.

`Build_IndirectDraws`
1. 정렬 키: 파이프라인 종류 → **정점 버퍼 GPU 주소** → 인덱스 버퍼 주소 → 인덱스 구간 → 패스 마스크. 처음엔 메시 포인터였는데, Clone한 메시는 `CVIBuffer` 객체만 다르고 GPU 버퍼가 같다. GPU 주소로 바꾸자 탱크 여러 대가 메시당 그리기 하나로 묶였다.
2. 정렬된 순서 그대로 오브젝트 버퍼에 **한 번만** 쓴다.
3. 패스 마스크 정렬 순서 **메인만(2) → 둘 다(3) → 그림자만(1)**: 메인 패스 것(2, 3)도 그림자 패스 것(3, 1)도 각각 연속 구간이 되어 데이터를 패스마다 복사하지 않는다.

| 파이프라인 종류 | 대상 |
| --- | --- |
| `IP_DEFAULT` | 나무, 탱크, 지형 청크 |
| `IP_POSNOR` | 드론, 제트기 (메인 패스만) |
| `IP_SKINNED` | 캐릭터 (`ExtraIndex` = 본 팔레트 첫 칸) |
| `IP_GRASS` | 풀 덤불 (메인 패스만, 정적) |

지형은 `RG_SUBMIT`(Render 맨 앞에서 부르는 제출 전용 그룹)에서 카메라 · 그림자 행렬이 정해진 뒤 청크마다 인덱스 구간을 제출한다.

## 3. Compute 절두체 컬링

`Cull.hlsl` (`numthreads(64,1,1)`, 스레드 하나 = 인스턴스 하나)

```hlsl
const bool visible = (gCullEnabled == 0) || IsSphereVisible(inst.WorldSphere);  // 평면 6개
if (!visible) return;
uint slot;
gArgs.InterlockedAdd(inst.ArgIndex * 56 + 40, 1, slot);   // 인자의 InstanceCount를 1 올리고, 올리기 전 값 = 내 자리
gVisible[inst.VisibleBase + slot] = inst.ObjectIndex;
```

- `InterlockedAdd`의 반환값이 겹치지 않는 자리 번호가 되어 보이는 목록을 빈칸 없이 채운다.
- 인자 버퍼가 `RWByteAddressBuffer`인 이유: 56 B 구조체 안의 4바이트(오프셋 40)에만 원자 연산을 해야 해서.
- VS: `gObjectData[gVisibleObjects[gObjectBase + SV_InstanceID]]`.
- 절두체 평면: Gribb-Hartmann (ViewProj 열 조합). 패스마다 자기 ViewProj(그림자 캐스케이드 3개 + 메인).
- 리소스 상태: 업로드 힙 템플릿(InstanceCount 0) → `COPY_DEST` → `UNORDERED_ACCESS`(컬링) → `INDIRECT_ARGUMENT` / `NON_PIXEL_SHADER_RESOURCE`. 버퍼는 `ExecuteCommandLists`가 끝나면 COMMON으로 decay 되므로 프레임 끝에 되돌리지 않는다.
- 패스마다 visible 구간이 따로라서 Dispatch 사이에 UAV 배리어가 없다.
- 경계 구: 정점 AABB → 구(5% 여유), 지형은 청크 AABB, 캐릭터는 모델 AABB x 1.5. 컬링 전용이고 PhysX 충돌체와는 별개다.

## 4. 정적 오브젝트 GPU 상주

나무 15,000 측정에서 GPU 주도로 바꾼 뒤에도 CPU 22 ms가 남았다. 움직이지 않는 나무의 월드 행렬과 경계 구를 매 프레임 다시 계산 · 제출하는 비용이었다. 풀 수십만 개를 넣으려면 이걸 없애야 했다.

- 정적 오브젝트(나무, 풀)는 로딩 때 `Submit_Static`으로 CPU 사본에 넣고, `Build_StaticDraws`가 정렬 · 묶어 **Default 힙**에 한 번 올린다. 매 프레임 CPU 일은 인자 템플릿 복사와 Dispatch뿐이다.
- 셰이더는 거의 그대로다. visible 버퍼 값은 "어느 버퍼의 몇 번째 칸"인데, 어느 버퍼인지는 slot 12 루트 SRV가 정한다. 정적 그리기 직전에 slot 12만 정적 버퍼로 바꾸고 끝나면 되돌린다. 안 되돌리면 다음 동적 그리기가 정적 버퍼를 읽는다.
- 인자 · visible · 컬링 플래그 버퍼에 정적 구역을 따로 둬서 동적 Dispatch와 정적 Dispatch 사이에 배리어가 없다.
- 재구성은 GPU를 기다린 뒤(Flush) 한다. 이전 정적 버퍼를 GPU가 아직 읽고 있을 수 있어서다. 로딩 · F5에서만 일어난다. 더 하려면 버퍼 두 벌 + 펜스 지연 해제.
- 정적 버퍼는 COMMON으로 만들고, 이후 프레임은 implicit promotion으로 배리어 없이 SRV로 읽는다(버퍼라서 가능).
- 지금 정적 인스턴스 950,558개(풀 덤불 475,178 x 거리 단계 2 + 나무 메시). 한도 `MAX_STATIC_OBJECTS` 2^20.

## 5. Hi-Z 가림 컬링

절두체 안이라도 언덕이나 탱크 뒤에 완전히 가려진 인스턴스는 그리지 않는다. 메인 패스만.

- **피라미드** (`HiZ.hlsl`, `Build_HiZ`): 씬을 다 그린 뒤 메인 깊이 → 절반 → … → 1x1. 단계마다 2x2의 **max**(가장 먼 깊이). 가려졌다고 말하려면 그 영역 전체가 물체보다 가까워야 하니 가장 먼 값과 비교해야 보수적이다.
- **검사** (`Cull.hlsl IsOccluded`, 다음 프레임): 경계 구를 감싸는 상자 8꼭짓점을 지난 프레임 ViewProj로 투영 → 화면 사각형 + 가장 가까운 깊이. 사각형이 2x2 텍셀에 들어오는 단계를 골라 4칸의 max보다 구가 멀면 가려진 것. 카메라 뒤 · 근평면 걸침 · 화면 밖 걸침은 '보임'으로 둔다.
- **통계**: 그룹마다 `groupshared`에 통과 · 가림 수를 모아 원자 연산을 그룹당 2번만 한다(수십만 개가 한 주소에 몰리지 않게).
- 그림자 패스에는 안 쓰는 이유: 카메라 깊이로 그림자 캐스터를 빼면 화면 밖 물체의 그림자가 사라진다.

**만들다 막힌 것**: D3D12 밉 크기는 내림이라 너비 960에서 11단계를 만들 수 없었다(Debug Layer #722) → 텍스처를 2의 거듭제곱(1024²)으로 잡고 논리 크기만 쓴다. CullRS가 67 DWORD로 한도 64를 넘었다 → 플래그를 비트로 합쳐 63.

**한계**: 지난 프레임 깊이를 쓰므로 카메라가 빠르게 돌면 물체가 한 프레임 늦게 나타날 수 있다. 정석 해결은 2단계 컬링(이번 프레임 1차 깊이로 피라미드를 다시 만들어 1차에서 가려진 것만 재검사)이고 아직 안 했다.

## 측정

### 나무 수별 CPU 시간 (GPU 주도 전 → 후)

| 나무 | 프레임 전 → 후 (ms) | 차이 | 렌더 명령 기록 전 → 후 (ms) |
| --- | --- | --- | --- |
| 150 | 3.5 → 2.9 | 1.2배 | 2.6 → 1.9 |
| 1,500 | 14.8 → 5.4 | 2.7배 | 13.4 → 2.3 |
| 15,000 | 130.6 → 28.3 (약 8 → 35 fps) | **4.6배** | 124.1 → 5.3 |

- 전: 나무 하나에 약 8 us, 거의 전부 명령 기록. 후: 나무 100배에 명령 기록 2.8배.
- 대표 숫자는 프레임 4.6배. '명령 기록 23배'는 행렬 계산이 LateTick으로 옮겨간 효과가 섞여 있어 대표로 쓰면 과장이다.
- 측정: 상태 콘솔(QueryPerformanceCounter 0.25초 평균), Debug, 1920x1080, Deferred 조명 영역, 점광원 0, F8 2번 카메라, 적 탱크 0. '전' 빌드는 GPU 주도 직전 커밋에 같은 측정 코드만 얹은 것.

### 정적 상주 뒤 (나무 15,000)

| | CPU 작업 | 프레임 |
| --- | --- | --- |
| GPU 주도 (정적 상주 전) | 27.3 ms | 28.3 ms |
| 정적 상주 후 (풀 덤불 289,279개 추가된 상태) | 2.6 ms | 3.9 ms |

카메라 조건이 위 표와 다르다(TPS 기본 카메라).

### Hi-Z (TPS 카메라 −20°, 탱크 앞 언덕이 먼 곳을 가리는 장면)

| | 메인 패스 정적 절두체 통과 | 그중 가려짐 | 씬 GPU |
| --- | --- | --- | --- |
| 끔 | 9,525 | - | 0.55 ms |
| 켬 | 9,528 | 3,931 (41%) | 0.46 ms |
| 탁 트인 기본 카메라 | 11,575 | 29 (0%) | 0.62 ms (켬 · 끔 같음) |

피라미드 비용 0.02 ms. 이 장면은 가려진 것이 싼 풀이라 이득이 작다. 가림막 뒤에 비싼 것이 많을수록 커진다.

## 남은 한계

- InstanceCount가 0인 인자도 ExecuteIndirect가 처리한다. count buffer로 압축하지 않았다.
- 경계 구는 AABB보다 헐겁다(긴 물체에서 덜 잘림).
- 반투명 · UI는 예전 경로(뒤 → 앞 정렬과 블렌딩 때문).
- 측정은 Debug 빌드라 절대값보다 배수로 본다. Release 재측정은 아직.

## 디버그 키

| 키 | 기능 |
| --- | --- |
| C | 컬링 끄기 (검사만 건너뜀, 비교용) |
| Z | 메인 패스 경계 구 (초록 그려짐 / 빨강 절두체 밖 / 파랑 Hi-Z 가려짐) |
| Q | 컬링 카메라 · Hi-Z 피라미드 고정 (노란 절두체), 카메라를 빼서 밖에서 확인 |
| Ins | Hi-Z 켬/끔 |
| F5 | 나무 x1 / x10 / x100 (측정용, 고정 씨앗) |
