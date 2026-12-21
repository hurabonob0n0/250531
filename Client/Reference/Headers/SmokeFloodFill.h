#pragma once
/*----------------------------------------------------------------------------
	7주차 연막 플러드 필 (CPU 만, D3D 없음)
	CRenderer::Spawn_Smoke 와 확인 도구(Tools/SmokeFillViewer)가 같은 코드를 쓴다.

	연막 둘레 복셀 격자에서 다익스트라로 "예산(칸 수)과 거리 둘 다 제한한" 플러드 필을 한다.
	꺼낸 순서 / 채운 칸 수 = 순위(0~1). 셰이더는 순위 < 성장값 인 칸만 연기로 본다 → 퍼지는 애니메이션이 공짜.
	막힌 칸(땅 밑, 연막 자리의 탱크)은 못 들어가므로, 막히면 열린 쪽으로 더 퍼진다 (부피가 그대로).
	비용에 "땅에서 뜬 높이"와 "내리막"을 넣어 지형을 따라 깔리고 골짜기로 흘러내린다.
	씨앗(던진 횟수)으로 덩어리 단위 흔들기 → 같은 자리에서도 던질 때마다 모양이 조금씩 다르다.
----------------------------------------------------------------------------*/
#include <vector>
#include <functional>
#include <cstdint>
#include "Engine_Config.h"     // SMOKE_GRID_*, SMOKE_VOXEL_SIZE, SMOKE_VOXEL_BUDGET (게임과 확인 도구가 같은 값)

namespace Engine
{
	/* 연막 자리에 서 있어서 연기가 돌아가야 하는 것 (탱크 차체). xz 사각형 + 땅에서 일정 높이 */
	struct SmokeFillBlocker
	{
		float X, Z;					/* 사각형 중심 (월드) */
		float ForwardX, ForwardZ;	/* 앞 방향 (단위 벡터) */
		float HalfLength, HalfWidth;
	};

	struct SmokeFillDesc
	{
		float CenterX = 0.f, CenterY = 0.f, CenterZ = 0.f;	/* 터진 곳 (지면) */
		int GridX = SMOKE_GRID_X, GridY = SMOKE_GRID_Y, GridZ = SMOKE_GRID_Z;
		float VoxelSize = SMOKE_VOXEL_SIZE;
		unsigned Budget = SMOKE_VOXEL_BUDGET;				/* 채울 칸 수 (씨앗으로 +-10% 흔든다) */
		uint32_t Seed = 1;									/* 던질 때마다 다르게 */
		std::function<float(float, float)> Ground;			/* 월드 (x, z) → 지면 높이 */
		const SmokeFillBlocker* Blockers = nullptr;
		unsigned BlockerCount = 0;
	};

	struct SmokeFillResult
	{
		float OriginX = 0.f, OriginY = 0.f, OriginZ = 0.f;	/* 격자 최소 모서리 (월드) */
		std::vector<float> Rank;							/* [(z * GridY + y) * GridX + x] = 0~1 채운 순서, 2 = 빈 칸 */
		std::vector<uint8_t> Solid;							/* 같은 인덱스, 1 = 막힌 칸 (확인 도구용) */
		int MinCell[3] = { 0, 0, 0 }, MaxCell[3] = { -1, -1, -1 };	/* 채운 칸의 범위 (x, y, z) */
		unsigned Filled = 0;
		unsigned Budget = 0;
		float Drop = 0.f;									/* 터진 높이 - 채운 가장 낮은 칸 높이 (m): 흘러내린 깊이 */
	};

	bool Smoke_FloodFill(const SmokeFillDesc& desc, SmokeFillResult& out);
}
