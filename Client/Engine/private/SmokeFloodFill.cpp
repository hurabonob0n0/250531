#include "SmokeFloodFill.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <queue>

namespace
{
    const float FLOW_RADIUS  = 15.f;    // 이 반경 안의 가장 낮은 땅까지 격자 바닥을 내린다
    const float MAX_DROP     = 12.f;    //   단, 터진 높이에서 12m 까지만 (격자 높이 20m 중 위로 8m 는 남긴다)
    const float MIN_DROP     = 2.f;     //   평지라도 2m 는 내려 둔다 (땅 높이 보간 오차)
    const float TANK_HEIGHT  = 2.6f;    // 막는 것(탱크)이 땅에서 이 높이까지 막는다
    const float HUG_FREE     = 2.f;     // 땅에서 이 높이까지는 공짜로 뜬다
    const float HUG_COST     = 0.09f;   //   그보다 h m 높으면 비용 x (1 + 0.09h + 0.02h^2) (지형을 따라 깔리게, 높을수록 가파르게)
    const float HUG_COST2    = 0.02f;
    const float MAX_HOVER    = 9.f;     // 땅에서 이보다 높은 칸은 못 간다 (절벽 너머 허공에 연기 벽이 서지 않게)
    const float UP_COST      = 1.5f;    // 위로 한 칸 = 옆으로 1.5칸 (옆으로 퍼지고 덜 솟는다)
    const float DOWN_COST    = 0.8f;    // 아래로 한 칸
    const float SLOPE_WEIGHT = 0.6f;    // 내리막 기울기 1(45도)이면 비용 x0.4 → 최소 0.5, 오르막은 최대 1.7배
    const float MAX_REACH    = 46.f;    // 경로 비용 한도 (칸 단위, 약 23m): 막힌 쪽이 많아도 끝없이 뻗지는 않게

    float Hash01(uint32_t v)
    {
        v ^= v >> 16; v *= 0x7feb352du; v ^= v >> 15; v *= 0x846ca68bu; v ^= v >> 16;
        return static_cast<float>(v & 0xFFFFFFu) / 16777216.f;
    }

    // 격자점마다 해시 → 3선형 보간 (값 노이즈). 비용을 덩어리 단위로 흔든다
    float ValueNoise(float x, float y, float z, uint32_t seed)
    {
        const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y)), iz = static_cast<int>(std::floor(z));
        const float fx = x - ix, fy = y - iy, fz = z - iz;
        const float ux = fx * fx * (3.f - 2.f * fx), uy = fy * fy * (3.f - 2.f * fy), uz = fz * fz * (3.f - 2.f * fz);
        auto H = [&](int a, int b, int c)
        {
            return Hash01(static_cast<uint32_t>(a) * 73856093u ^ static_cast<uint32_t>(b) * 19349663u ^ static_cast<uint32_t>(c) * 83492791u ^ seed);
        };
        const float x00 = H(ix, iy, iz) + (H(ix + 1, iy, iz) - H(ix, iy, iz)) * ux;
        const float x10 = H(ix, iy + 1, iz) + (H(ix + 1, iy + 1, iz) - H(ix, iy + 1, iz)) * ux;
        const float x01 = H(ix, iy, iz + 1) + (H(ix + 1, iy, iz + 1) - H(ix, iy, iz + 1)) * ux;
        const float x11 = H(ix, iy + 1, iz + 1) + (H(ix + 1, iy + 1, iz + 1) - H(ix, iy + 1, iz + 1)) * ux;
        const float y0 = x00 + (x10 - x00) * uy, y1 = x01 + (x11 - x01) * uy;
        return y0 + (y1 - y0) * uz;
    }
}

bool Engine::Smoke_FloodFill(const SmokeFillDesc& desc, SmokeFillResult& out)
{
    const int GX = desc.GridX, GY = desc.GridY, GZ = desc.GridZ;
    const float vs = desc.VoxelSize;
    if (!desc.Ground || GX < 4 || GY < 4 || GZ < 4 || vs <= 0.f)
        return false;

    // (1) 기둥마다 지면 높이. 격자 바닥은 "터진 곳 둘레에서 가장 낮은 땅" 까지 내린다 → 내리막·골짜기로 흘러내릴 자리
    const float halfX = GX * vs * 0.5f, halfZ = GZ * vs * 0.5f;
    std::vector<float> ground(static_cast<size_t>(GX) * GZ);
    float lowNear = desc.CenterY;
    for (int z = 0; z < GZ; ++z)
        for (int x = 0; x < GX; ++x)
        {
            const float wx = desc.CenterX - halfX + (x + 0.5f) * vs, wz = desc.CenterZ - halfZ + (z + 0.5f) * vs;
            const float g = desc.Ground(wx, wz);
            ground[static_cast<size_t>(z) * GX + x] = g;
            const float rx = wx - desc.CenterX, rz = wz - desc.CenterZ;
            if (rx * rx + rz * rz < FLOW_RADIUS * FLOW_RADIUS)
                lowNear = std::min(lowNear, g);
        }
    const float bottom = std::min(std::max(lowNear, desc.CenterY - MAX_DROP), desc.CenterY - MIN_DROP) - vs;
    out.OriginX = desc.CenterX - halfX;
    out.OriginY = bottom;
    out.OriginZ = desc.CenterZ - halfZ;

    auto Index = [&](int x, int y, int z) { return (z * GY + y) * GX + x; };
    auto Column = [&](int x, int z) { return static_cast<size_t>(z) * GX + x; };
    auto CellY = [&](int y) { return bottom + (y + 0.5f) * vs; };       // 복셀 중심 높이

    // (2) 막힌 칸: 땅 밑 + 막는 것(탱크 차체 상자) → 연기가 돌아서 퍼진다
    const int total = GX * GY * GZ;
    out.Solid.assign(total, 0);
    for (int z = 0; z < GZ; ++z)
        for (int x = 0; x < GX; ++x)
            for (int y = 0; y < GY && CellY(y) < ground[Column(x, z)]; ++y)
                out.Solid[Index(x, y, z)] = 1;
    for (unsigned i = 0; i < desc.BlockerCount; ++i)
    {
        const SmokeFillBlocker& b = desc.Blockers[i];
        const float hl = b.HalfLength + 0.3f, hw = b.HalfWidth + 0.3f;
        const float reach = std::sqrt(hl * hl + hw * hw);
        const int x0 = std::max(0, static_cast<int>((b.X - reach - out.OriginX) / vs)), x1 = std::min(GX - 1, static_cast<int>((b.X + reach - out.OriginX) / vs));
        const int z0 = std::max(0, static_cast<int>((b.Z - reach - out.OriginZ) / vs)), z1 = std::min(GZ - 1, static_cast<int>((b.Z + reach - out.OriginZ) / vs));
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                const float rx = out.OriginX + (x + 0.5f) * vs - b.X, rz = out.OriginZ + (z + 0.5f) * vs - b.Z;
                const float along = rx * b.ForwardX + rz * b.ForwardZ, side = rx * b.ForwardZ - rz * b.ForwardX;
                if (std::fabs(along) > hl || std::fabs(side) > hw)
                    continue;
                const float top = ground[Column(x, z)] + TANK_HEIGHT;
                for (int y = 0; y < GY && CellY(y) < top; ++y)
                    out.Solid[Index(x, y, z)] = 1;
            }
    }

    // (3) 다익스트라. 한 걸음 비용 = 거리 x
    //     - 위로 1.5배 / 아래로 0.8배             : 옆으로 퍼지고 위로는 덜 솟는다
    //     - 땅에서 2m 넘게 뜰수록 비싸다           : 지형을 따라 깔린다 (언덕을 넘으면 넘어서도 땅을 타고 내려간다)
    //     - 다음 기둥의 땅이 낮으면 싸다(내리막)    : 골짜기로 흘러 고이고, 오르막 쪽은 덜 간다
    //     - 2.3m 덩어리 단위 흔들기 x0.6~1.4 (씨앗): 매번 한쪽이 조금 불룩한 다른 모양
    //     - 칸마다 +-8% 흔들기                     : 매끈한 등고선이 안 보이게
    const uint32_t seed = desc.Seed * 2654435761u;
    std::vector<float> cost(total, FLT_MAX);
    std::vector<uint8_t> done(total, 0);
    out.Rank.assign(total, 2.f);       // 2 = 빈 칸 (셰이더는 Growth <= 1 이라 절대 안 채운다)
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;

    const int sx = GX / 2, sz = GZ / 2;
    int sy = 1;
    while (sy < GY - 2 && out.Solid[Index(sx, sy, sz)])
        ++sy;
    const int start = Index(sx, sy, sz);
    cost[start] = 0.f;
    open.push({ 0.f, start });

    const unsigned budget = std::max(1u, static_cast<unsigned>(desc.Budget * (0.9f + 0.2f * Hash01(seed ^ 0x9E3779B9u))));
    unsigned filled = 0;
    int mn[3] = { GX, GY, GZ }, mx[3] = { -1, -1, -1 };
    while (!open.empty() && filled < budget)
    {
        const Node node = open.top();
        open.pop();
        const int idx = node.second;
        if (done[idx])
            continue;
        done[idx] = 1;
        out.Rank[idx] = static_cast<float>(filled) / budget;
        ++filled;

        const int x = idx % GX, y = (idx / GX) % GY, z = idx / (GX * GY);
        mn[0] = std::min(mn[0], x); mx[0] = std::max(mx[0], x);
        mn[1] = std::min(mn[1], y); mx[1] = std::max(mx[1], y);
        mn[2] = std::min(mn[2], z); mx[2] = std::max(mx[2], z);
        const float groundHere = ground[Column(x, z)];

        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (dx == 0 && dy == 0 && dz == 0)
                        continue;
                    const int nx = x + dx, ny = y + dy, nz = z + dz;
                    if (nx < 1 || ny < 1 || nz < 1 || nx > GX - 2 || ny > GY - 2 || nz > GZ - 2)
                        continue;       // 바깥 한 겹은 늘 빈 칸 (텍스처 필터가 옆 슬롯을 섞지 않게)
                    const int nidx = Index(nx, ny, nz);
                    if (done[nidx] || out.Solid[nidx])
                        continue;

                    const float groundNext = ground[Column(nx, nz)];
                    const float vy = (dy > 0) ? UP_COST : DOWN_COST;
                    const float flat = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                    const float hover = CellY(ny) - groundNext;
                    if (hover > MAX_HOVER)
                        continue;
                    const float h = std::max(hover - HUG_FREE, 0.f);
                    float mult = 1.f + HUG_COST * h + HUG_COST2 * h * h;
                    if (flat > 0.f)
                        mult *= std::min(std::max(1.f - SLOPE_WEIGHT * (groundHere - groundNext) / (flat * vs), 0.5f), 1.7f);
                    mult *= 0.6f + 0.8f * ValueNoise(nx * 0.22f, ny * 0.22f, nz * 0.22f, seed);
                    mult *= 0.92f + 0.16f * Hash01(static_cast<uint32_t>(nidx) * 747796405u ^ seed);
                    const float c = node.first + std::sqrt(flat * flat + dy * dy * vy * vy) * mult;
                    if (c < cost[nidx] && c < MAX_REACH)
                    {
                        cost[nidx] = c;
                        open.push({ c, nidx });
                    }
                }
    }

    for (int i = 0; i < 3; ++i)
    {
        out.MinCell[i] = mn[i];
        out.MaxCell[i] = mx[i];
    }
    out.Filled = filled;
    out.Budget = budget;
    out.Drop = (mn[1] <= mx[1]) ? desc.CenterY - CellY(mn[1]) : 0.f;
    return filled > 0;
}
