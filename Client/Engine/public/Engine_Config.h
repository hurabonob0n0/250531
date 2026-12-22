#pragma once

/*===========================================================================
    빌드/성능 튜닝 스위치를 한 곳에 모아둔 헤더.
    여기 값만 바꾸면 되도록 유지할 것. (Engine 을 고쳤으면 UpdateLib.bat 실행)
===========================================================================*/


/*---------------------------------------------------------------------------
    assimp(FBX 로더) 사용 여부

    1 : .bin 모델 파일이 없으면 FBX 를 assimp 로 읽어서 .bin 을 구워낸다.
        (개발용. 모델을 바꿨거나 .bin 이 아직 없을 때 한 번만 필요하다)
    0 : assimp 코드가 통째로 컴파일에서 빠진다. .bin 만 읽는다.
        (배포용 / 노트북용. assimp DLL 도 필요 없어진다)

    ※ 0 으로 바꾸기 전에 반드시 1 로 한 번 실행해서 .bin 을 만들어 둘 것.
    ※ 이 값을 바꾸면 Engine 과 MainApp 을 둘 다 리빌드해야 한다.
      (헤더의 멤버 구성이 달라지므로 한쪽만 빌드하면 크래시난다)
---------------------------------------------------------------------------*/
#define USE_ASSIMP_BAKE     0


/*---------------------------------------------------------------------------
    지형(Terrain)

    TERRAIN_MAP_SIZE    : 높이맵 한 변의 샘플 수. 월드 크기와 1:1 (4096 x 4096)
    TERRAIN_VERTEX_STEP : 몇 샘플마다 정점을 하나 놓을지 (= LOD0 의 정점 간격).
                          4 → 정점 1024x1024, 정점버퍼 약 50MB  (노트북 권장)
                          2 → 정점 2048x2048, 정점버퍼 약 200MB
                          1 → 4096x4096, 정점버퍼 약 740MB. 가까운 지형이 높이맵·PhysX heightfield 와
                              같은 1m 간격이 된다(12/2 변경. 4 일 때는 4m 칸 안의 굴곡이 메시에서 펴져서
                              탱크·캐릭터가 눈에 보이는 바닥에서 뜨거나 묻혔다). VRAM 이 작은 노트북이면 2 로.
    TERRAIN_CHUNK_CELLS : 청크 한 변의 셀 수. 컬링/LOD 단위.
                          청크 정점 = (CELLS+1)^2 + 치마 4(CELLS+1) 이 16비트 인덱스(65535) 안이어야 한다.
                          STEP=1, CELLS=128 → 청크 하나가 월드 128칸, 총 32x32=1024개
    TERRAIN_LOD_COUNT   : LOD 단계 수. 단계별 셀 간격은 VIBuffer_Terrain.cpp 의 LOD_STRIDES (1,4,8,16,32,64)
                          앞 단계 간격이 뒤 단계 간격을 나누어야 경계 정점이 겹친다.
    TERRAIN_SKIRT_DEPTH : LOD 경계의 틈(크랙)을 가리는 치마의 깊이(월드 단위)

    ※ 치마는 '이웃 청크와 LOD 가 다른 변'에만 그린다. 모든 변에 그리면 경계마다
      벽이 서서 바닥에 격자 무늬 선이 보인다(실제로 그랬다).
    ※ 이 맵의 높낮이는 17.4 ~ 68.5, 즉 전체 기복이 51칸뿐이다. 실측한 LOD 단계별
      최대 크랙은 7.3 / 12.7 / 16.2 / 21.1 / 23.3 칸이라 24 면 충분하고도 남는다.
---------------------------------------------------------------------------*/
#define TERRAIN_MAP_SIZE        4096
#define TERRAIN_VERTEX_STEP     1
#define TERRAIN_CHUNK_CELLS     128
#define TERRAIN_LOD_COUNT       6
#define TERRAIN_SKIRT_DEPTH     24.f


/*---------------------------------------------------------------------------
    그림자 맵 해상도

    그림자는 탱크 주변 600 x 600 범위만 찍는다(ShadowMap.cpp 의 ortho 300).
    8192 는 텍셀당 0.07칸이라 과했고, 깊이버퍼만 256MB 를 먹었다.
    4096 이면 텍셀당 0.15칸이고 깊이버퍼는 64MB, 픽셀 처리량은 1/4 이다.

    ※ 2048 까지 내렸다가 되돌렸다. 텍셀이 0.29칸이 되니 지형이 자기 자신에게
      그림자를 지면서(shadow acne) 탱크 주변 바닥이 거무튀튀해지고 줄무늬가 생겼다.
      "가까운 데만 바닥에 선이 보인다" 는 게 정확히 이거였다 - 그림자맵이 덮는
      범위가 딱 탱크 주변이라서. 더 내리려면 PSO.cpp 의 setForShadow() 에 있는
      DepthBias(10000) / SlopeScaledDepthBias(1.0) 도 같이 올려야 한다.
---------------------------------------------------------------------------*/
#define SHADOWMAP_SIZE_SINGLE   8192    // (7주차까지) 탱크 둘레 ±200 상자 하나. 텍셀 400/8192 = 4.9cm

/*---------------------------------------------------------------------------
    8주차 CSM (Cascaded Shadow Maps)
    카메라 절두체를 거리로 3구간으로 자르고, 구간마다 그 구간을 감싸는 구에 맞춘 직교 그림자맵을 하나씩 (Texture2DArray 3장).
    가까운 구간일수록 좁은 곳을 같은 해상도로 덮어서 텍셀이 작다 (TPS 카메라 기준 대략 1.3cm / 3.7cm / 12cm).
    - 분할: 로그 분할과 균등 분할을 SHADOW_SPLIT_LAMBDA 로 섞는다 (Practical Split Scheme)
    - 구로 맞추는 이유: 카메라가 회전해도 크기가 안 바뀐다 → 텍셀 크기가 고정 → 중심을 텍셀 단위로 스내핑하면 움직일 때 가장자리가 안 떨린다
    - 캐스케이드마다 GPU 컬링을 따로 한다 (컬링 패스 = 캐스케이드 3 + 메인 1)
    메모리: 4096² x D24S8 4B x 3장 = 192MB (7주차 8192² 한 장 256MB 보다 작다)
---------------------------------------------------------------------------*/
#define SHADOW_CASCADE_COUNT    3
#define SHADOWMAP_SIZE          4096    // 캐스케이드 한 장의 한 변
#define SHADOW_DISTANCE         250.f   // 그림자를 그리는 카메라 거리 (뷰 공간 깊이). 끝 10% 에서 옅어진다
#define SHADOW_SPLIT_LAMBDA     0.8f    // 1 = 로그 분할(가까운 곳에 몰아 줌), 0 = 균등
#define SHADOW_SPLIT_NEAR       1.0f    // 분할 계산의 시작 깊이 (FPS 조준 화면 near 0.01 로 로그 분할을 하면 첫 구간이 수십 cm 가 된다)
#define SHADOW_CASTER_EXTEND    300.f   // 구간 앞(빛 쪽)으로 더 잡는 깊이: 구간 밖 언덕·나무가 드리우는 그림자
#define SHADOW_BLEND_BAND       0.1f    // 구간 끝 10% 에서 다음 캐스케이드와 섞는다 (경계선이 안 보이게)
#define SHADOW_NORMAL_OFFSET    1.5f    // 받는 쪽 위치를 노멀 방향으로 (캐스케이드 텍셀 크기 x 이 값) 밀어서 비교 (acne 방지)
#define CULL_PASS_COUNT         (SHADOW_CASCADE_COUNT + 1)    // GPU 컬링 패스: 캐스케이드마다 + 메인
#define PASS_CB_COUNT           (1 + SHADOW_CASCADE_COUNT)    // PassCB 칸: 0 메인 카메라, 1~3 캐스케이드

/*---------------------------------------------------------------------------
    디스크립터 힙 구간 (2주차 Bloom 준비)

    SRV 힙 (shader-visible, 하나만 바인딩 가능하므로 구간을 나눠 쓴다)
      [0 ~ SRV_ENGINE_RESERVED-1]   엔진 전용: 그림자맵, HDR, Bloom ...
      [SRV_ENGINE_RESERVED ~ ]      TextureMgr 텍스처. 텍스처 인덱스 0 = 분홍 기본 텍스처
      힙 칸 = SRV_ENGINE_RESERVED + 텍스처 인덱스
      slot 5 테이블은 SRV_ENGINE_RESERVED 칸부터 바인딩 → gTextureMaps[i] = 텍스처 인덱스 i
      MAX_TEXTURE_COUNT 는 Common.hlsl 의 gTextureMaps[500] 배열 크기와 같아야 한다

    RTV 힙 (셰이더가 안 읽으므로 SetDescriptorHeaps 와 무관)
      [0 ~ SwapChainBufferCount-1]  백버퍼
      [그 뒤 RTV_ENGINE_RESERVED 칸] 엔진 오프스크린 RT: HDR 씬, Bloom 핑퐁 ...
---------------------------------------------------------------------------*/
#define SRV_ENGINE_RESERVED     96      // 7주차 연막 파임 텍스처로 16 → 24, 8주차 Bloom 체인·SSAO·Hi-Z 로 24 → 96
#define MAX_TEXTURE_COUNT       500
#define SRV_HEAP_SIZE           (SRV_ENGINE_RESERVED + MAX_TEXTURE_COUNT)

// 엔진 전용 SRV 칸 번호 (0 ~ SRV_ENGINE_RESERVED-1)
#define SRV_SLOT_SHADOWMAP      0
#define SRV_SLOT_HDR            1
#define SRV_SLOT_BLOOM_A        2
#define SRV_SLOT_BLOOM_B        3
#define SRV_SLOT_GBUFFER0       4       // G-Buffer 4장 = 4,5,6,7 + 깊이 8. 라이팅 패스가 5칸 테이블 하나로 바인딩 (t0~t4, space2)
#define SRV_SLOT_DEPTH          8
#define SRV_SLOT_TRACKMARK      9       // 6주차 바퀴 자국 맵 SRV (DefaultRS slot 18, t9 space1, 지형 PS)
#define SRV_SLOT_TRACKMARK_UAV  10      // 같은 텍스처의 UAV (TrampleRS slot 3, Trample.hlsl TRACK_MARKS)
#define SRV_SLOT_SMOKE_VOXEL    11      // 7주차 연막 복셀 밀도 Texture3D SRV
#define SRV_SLOT_SMOKE_VOXEL_UAV 12     //   같은 텍스처의 UAV (번짐 Compute)
#define SRV_SLOT_SMOKE_NOISE    13      // 7주차 연막 3D 노이즈 SRV (시작할 때 Compute 로 한 번 만든다)
#define SRV_SLOT_SMOKE_NOISE_UAV 14
#define SRV_SLOT_SMOKE_RT       15      // 7주차 연막 레이마칭 결과 (절반 해상도 RT)
#define SRV_SLOT_SMOKE_CARVE    16      // 7주차 연막 파임/밀림 Texture3D SRV (탱크가 지나간 자리, SmokeRS slot 10)
#define SRV_SLOT_SMOKE_CARVE_UAV 17     //   같은 텍스처의 UAV (SmokeCarve.hlsl)
#define SRV_SLOT_BLOOM_CHAIN    24      // 8주차 Compute Bloom 체인: 단계 i 마다 4칸 (Down SRV, Down UAV, Temp SRV, Temp UAV) → 24 ~ 47
#define SRV_SLOT_SSAO           48      // 8주차 SSAO: 48 결과 SRV, 49 결과 UAV, 50 블러 임시 SRV, 51 임시 UAV (절반 해상도 R8)
#define HIZ_MAX_MIPS            12      // 8주차 Hi-Z 단계 수 상한 (단계 0 = 화면 절반. 4K 까지 1x1 에 닿는다)
#define SRV_SLOT_HIZ            52      // 8주차 Hi-Z 단계 i: 52 + i*2 SRV, 53 + i*2 UAV → 52 ~ 75
#define SRV_SLOT_HIZ_ALL        76      // 8주차 Hi-Z 전체 단계 SRV (컬링 CS t1)
#define SRV_SLOT_SMOKE_DEPTH    77      // 9주차 연막 앞·뒤 거리 (절반 해상도 R16G16F). 파티클이 연막 뒤에 있으면 연막 투과율만큼 가린다

#define TRACK_MAP_SIZE          3072    // 바퀴 자국 맵 한 변 텍셀 (풀 눌림 맵과 같은 600m 를 덮는다 → 약 0.2m 텍셀)
#define TRACK_MAP_FORMAT        DXGI_FORMAT_R16G16B16A16_FLOAT    // x 진하기, yz 탱크 진행 방향, w 찍은 시각(초)

// 7주차 볼류메트릭 연막 (CS2 방식: 복셀 플러드 필 + 레이마칭)
#define MAX_SMOKES              4           // 동시에 떠 있는 연막 수. 복셀 텍스처를 z 방향으로 4칸 쌓는다
#define SMOKE_GRID_X            80          // 연막 하나의 복셀 격자 (x, y=높이, z)
#define SMOKE_GRID_Y            40
#define SMOKE_GRID_Z            80
#define SMOKE_VOXEL_SIZE        0.5f        // 복셀 한 칸 (m) → 격자 40 x 20 x 40 m (내리막·골짜기로 12m 까지 흘러갈 자리)
#define SMOKE_VOXEL_BUDGET      14000       // 연막 하나가 채우는 복셀 수 (부피 1,750 m^3). 막힌 곳이 있으면 열린 쪽으로 더 퍼진다
#define SMOKE_NOISE_SIZE        128         // 반복되는 3D 노이즈 한 변
#define MAX_SMOKE_HOLES         16          // 포탄·폭발이 뚫은 구멍 (캡슐)
#define MAX_SMOKE_CARVERS       16          // 연막을 헤치는 것 (탱크) 최대 수
#define SMOKE_CARVE_DIV         2           // 파임 격자 = 복셀 격자 / 2 (1m 칸, 40 x 20 x 40)

#define RTV_ENGINE_RESERVED     9       // 9주차 연막 거리 RT 로 8 → 9

// 엔진 전용 RTV 칸 번호 (0 ~ RTV_ENGINE_RESERVED-1, 백버퍼 뒤 위치)
#define RTV_SLOT_HDR            0
#define RTV_SLOT_BLOOM_A        1
#define RTV_SLOT_BLOOM_B        2
#define RTV_SLOT_GBUFFER0       3       // G-Buffer 4장 = 3,4,5,6
#define RTV_SLOT_SMOKE          7       // 7주차 연막 레이마칭 결과 (절반 해상도)
#define RTV_SLOT_SMOKE_DEPTH    8       // 9주차 연막 앞·뒤 거리 (레이마칭 두 번째 출력)

// Bloom bright pass 임계값 기본값. 실행 중 위/아래 화살표로 조절, B 키로 bright pass 결과 보기 (CRenderer)
// 2주차: 씬 조명이 거의 0~1 범위라 0.8 로 낮춰 뒀다 (그래도 남는 게 거의 없었음)
// 8주차: 해 원반(Sky.hlsl)·불꽃·예광탄·폭발 점광원을 1 이 넘는 HDR 값으로 → 1.0 (보통 지형·하늘은 안 걸리고 빛나는 것만)
#define BLOOM_THRESHOLD_DEFAULT 1.0f

// 가우시안 블러 반복 횟수 (가로+세로 1회 = 1). 9탭을 반복하면 퍼지는 반경이 √N 배로 커진다
#define BLOOM_BLUR_ITERATIONS   3

// 8주차 Compute Bloom 체인 (F4 로 2주차 PS 방식과 바꿔 비교)
//   절반 해상도부터 1/64 까지 6단계. 단계마다 13탭 다운샘플 → groupshared 가우시안 → 텐트 업샘플로 위 단계와 섞는다
#define BLOOM_CHAIN_LEVELS      6
#define BLOOM_KNEE_RATIO        0.5f    // 부드러운 임계값 폭 = 임계값 x 0.5
#define BLOOM_SCATTER           0.7f    // 업샘플 때 작은 단계(넓게 번진 것) 비율. 클수록 넓고 은은하게

// 8주차 SSAO (Deferred 전용, F1 켬/끔, 화면 보기 8 = AO 만). 절반 해상도 Compute, 16점 반구 + 깊이 보는 블러
#define SSAO_RADIUS             1.2f    // 반구 반지름 (m). 탱크 바퀴 사이·차체 밑·나무 뿌리 정도 크기
#define SSAO_BIAS               0.03f   // 자기 면에 가려지는 것 막는 깊이 여유 (m)
#define SSAO_POWER              3.0f
#define SSAO_MAX_DISTANCE       120.f   // 이 거리 밖은 서서히 끈다

// 합성/톤매핑 기본값 (실행 중 PageUp/PageDown = Bloom 강도, N = 톤매핑 모드 순환)
#define BLOOM_INTENSITY_DEFAULT 0.6f
#define TONEMAP_EXPOSURE        1.0f
#define TONEMAP_MODE_DEFAULT    2       // 0 없음(saturate), 1 Reinhard, 2 ACES

/*---------------------------------------------------------------------------
    Deferred 렌더링 G-Buffer (2주차 후반)

    [0] 알베도  RGBA8_UNORM_SRGB : rgb = diffuseAlbedo(머티리얼 x 텍스처, 선형 값), a = shininess
                                  셰이더는 선형 값을 쓰고 읽는다. 하드웨어가 쓸 때 sRGB 로 감고 읽을 때 푼다
                                  (선형 그대로 8비트에 담으면 어두운 색이 계단지게 뭉친다. 알파는 변환 안 됨)
    [1] 노멀    RGBA16_FLOAT  : xyz = 월드 노멀 (노멀맵 적용 후). 8비트면 면이 계단지게 보여서 16비트
    [2] 재질    RGBA8_UNORM   : rgb = FresnelR0, a = 조명 방식 플래그 (0 기본 / 0.5 그림자·반사 없음(PosNor) / 1 조명 없음)
    [3] 발광    RGBA16_FLOAT  : rgb = 조명 뒤에 더하는 색 (팀 색, 경계선 등. 음수도 있어서 FLOAT)
    깊이는 메인 DSV(R24G8_TYPELESS)에 SRV 를 하나 더 붙여 읽는다 → 위치는 깊이 + 역 ViewProj 로 복원

    픽셀당 4 + 8 + 4 + 8 + 깊이 4 = 28바이트, 1920x1080 에서 약 58MB
    RENDER_PATH_DEFAULT : 시작할 때 렌더 경로. 실행 중 L 키로 순환 (비교 측정용)
        0 Forward                : 물체를 그리면서 방향광 + 모든 점광원 계산
        1 Deferred (풀스크린)     : 라이팅 패스 한 번에서 모든 픽셀이 모든 점광원을 돈다
        2 Deferred (조명 영역)    : 점광원마다 화면에서 덮는 사각형만 그려 가산 블렌딩
---------------------------------------------------------------------------*/
#define GBUFFER_COUNT           4
#define GBUFFER_FORMAT_ALBEDO   DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
#define GBUFFER_FORMAT_NORMAL   DXGI_FORMAT_R16G16B16A16_FLOAT
#define GBUFFER_FORMAT_MATERIAL DXGI_FORMAT_R8G8B8A8_UNORM
#define GBUFFER_FORMAT_EMISSIVE DXGI_FORMAT_R16G16B16A16_FLOAT
#define RENDER_PATH_DEFAULT     2

// 동적 점광원 최대 개수 (CLightMgr → FrameResource 의 StructuredBuffer). 넘치면 버린다
// P 키 테스트 조명이 최대 1024 개라 포 발사 조명까지 담으려면 여유가 조금 있어야 한다
#define MAX_POINT_LIGHTS        1100
#define MAX_DEBUG_LINE_VERTICES 16384   // 8주차 디버그 선 (정점 2개 = 선 하나). 넘치면 뒤는 버린다
#define MAX_PARTICLES           4096    // 9주차 전투 이펙트 파티클 (폭발 하나 약 170개, 발사 하나 약 40개). 넘치면 새로 낸 것을 버린다

// HDR 씬 렌더타겟 포맷. 1.0을 넘는 밝기를 그대로 담아 Bloom bright pass가 골라낼 수 있게 한다
#define HDR_FORMAT              DXGI_FORMAT_R16G16B16A16_FLOAT

/*---------------------------------------------------------------------------
    스키닝 (3주차)

    본 팔레트는 FrameResource 의 StructuredBuffer<float4x4> 하나에 캐릭터마다 이어 붙인다.
    캐릭터는 LateTick 에서 자기 몫을 할당받아 쓰고, 그릴 때 그 위치를 DefaultRS slot 10 (루트 SRV t3 space1)에 건다.
    프레임 리소스마다 버퍼가 따로라서 GPU 가 읽고 있는 이전 프레임 팔레트를 덮어쓰지 않는다.
    MAX_SKIN_MATRICES : 한 프레임에 올릴 수 있는 뼈 행렬 수 합계 (Mixamo 캐릭터 하나 ≈ 70개 → 100마리 이상)
---------------------------------------------------------------------------*/
#define MAX_SKIN_MATRICES       8192

/* GPU 주도 렌더링: 한 프레임 제출 수(오브젝트 데이터 112B)와 ExecuteIndirect 인자 수(56B).
   지형이 가장 많다: 청크 32x32 = 1024개 x (격자 1 + 치마 최대 4) = 5120 제출, 인자는 패스마다라서 최대 그 2배.
   넘치면 Build_IndirectDraws 가 그 프레임의 간접 그리기를 통째로 건너뛴다 (12/10: 4096/1024 일 때 조준 화면에서 지형·나무·탱크가 사라짐 -
   카메라가 수평이라 보이는 청크가 많아져 인자 1024 를 넘었다).
   MAX_OBJECT_DATA 65536: [측정] F5 로 나무를 x100(15,000그루, 종류 0·1 은 메시 2개라 제출 약 2만)까지 늘린다.
   프레임 리소스 3개 x (오브젝트 7.3MB + 컬링 입력 4.2MB + visible·결과 1MB + 인자 0.9MB) */
#define MAX_OBJECT_DATA         65536
#define MAX_INDIRECT_DRAWS      16384
#define MAX_TRACK_DEFORMS       256     // 탱크 궤도 변형 데이터 칸 (탱크 1대 = 2칸)
/* GPU 주도 렌더링 3단계: 컬링 입력(패스마다 인스턴스 하나씩)과 보이는 칸 번호 버퍼. 패스 수(8주차부터 캐스케이드 3 + 메인 = 4)만큼.
   visible 버퍼는 패스 p 의 구간이 p * MAX_OBJECT_DATA 부터라 인자의 ObjectBase 도 그 위치를 가리킨다 */
#define MAX_CULL_INSTANCES      (MAX_OBJECT_DATA * CULL_PASS_COUNT)

/* 정적 오브젝트 GPU 상주 (6주차): 한 번 등록하면 Default 힙에 남아 매 프레임 CPU 가 아무것도 안 하는 인스턴스 (나무, 풀숲).
   매 프레임은 GPU 만 일한다: 인자 템플릿 복사(InstanceCount 0 으로) → 컬링 CS → ExecuteIndirect.
   - 오브젝트 데이터·컬링 입력: CRenderer 가 가진 Default 힙 버퍼 (프레임 리소스 3개가 같이 읽는다 → 다시 만들 때는 GPU 를 기다린다)
   - 인자: 프레임 GPU 인자 버퍼의 [MAX_INDIRECT_DRAWS, +MAX_STATIC_DRAWS) 구역
   - visible: 프레임 visible 버퍼의 [STATIC_VISIBLE_BASE, +MAX_STATIC_OBJECTS x 패스 수) 구역
   - 컬링 결과 플래그(Z 키 디버그 색): [STATIC_FLAG_BASE, +MAX_STATIC_OBJECTS x 패스 수) */
#define MAX_STATIC_OBJECTS      (1 << 20)       // 1,048,576. 패스 하나에 그릴 수 있는 정적 인스턴스 수 (풀 덤불 가까운·먼 단계 + 나무). 9주차 1<<19 → 1<<20
#define MAX_STATIC_DRAWS        1024            // 정적 인자 수 (패스 x 종류 x 메시)
#define MAX_GPU_INDIRECT_DRAWS  (MAX_INDIRECT_DRAWS + MAX_STATIC_DRAWS)
#define STATIC_VISIBLE_BASE     (MAX_OBJECT_DATA * CULL_PASS_COUNT)
#define MAX_VISIBLE_OBJECTS     (MAX_OBJECT_DATA * CULL_PASS_COUNT + MAX_STATIC_OBJECTS * CULL_PASS_COUNT)
#define STATIC_FLAG_BASE        MAX_CULL_INSTANCES
#define MAX_CULL_FLAGS          (MAX_CULL_INSTANCES + MAX_STATIC_OBJECTS * CULL_PASS_COUNT)

/* 풀숲 (6주차): 덤불 = 정적 인스턴스 하나 (풀잎 여러 장 메시). 바람과 탱크에 눌리는 것은 정점 셰이더가 한다 (인스턴스 데이터는 안 바뀐다).
   눌림 맵: 월드 xz 격자 버퍼 (float4: xy 눕는 방향, z 눌린 정도). 매 프레임 Compute 가 회복 + 탱크 발자국 찍기 → 풀 VS 가 읽는다 */
#define MAX_GRASS_STAMPERS      16              // 풀을 누르는 것 (탱크) 최대 수
