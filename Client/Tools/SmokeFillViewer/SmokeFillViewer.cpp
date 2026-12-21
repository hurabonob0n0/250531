/*----------------------------------------------------------------------------
	SmokeFillViewer: 연막 플러드 필(Engine/private/SmokeFloodFill.cpp)을 실제 지형 높이맵 위에서 돌려 그림으로 남긴다.
	게임을 띄우지 않고, 지형에 따라 모양이 어떻게 달라지는지 같은 조건으로 비교하려고 만든 확인 도구.

	SmokeFillViewer.exe <Terrain4096.hgt> <출력 폴더>
	  1) 경기장(+-380m)을 8m 간격으로 훑어 평지 / 경사 / 골짜기 / 언덕 꼭대기 자리를 자동으로 고른다
	  2) 자리마다 플러드 필 (씨앗 1), 평지는 씨앗 1~3 도 (던질 때마다 모양이 다른지)
	  3) 패널 하나 = 위에서 본 그림(지형 음영 + 등고선 + 연기 두께) + 옆에서 본 그림(가운데 줄 지형 + 연기 투영)
	     → <이름>.ppm, 수치는 표준 출력 (CSV)
----------------------------------------------------------------------------*/
#include "SmokeFloodFill.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    const int MAP = 4096;
    const float HALF = MAP * 0.5f;
    std::vector<float> g_Height;

    float Sample(int x, int z)
    {
        x = std::max(0, std::min(MAP - 1, x));
        z = std::max(0, std::min(MAP - 1, z));
        return g_Height[static_cast<size_t>(z) * MAP + x];
    }

    // CVIBuffer_Terrain::Get_Terrain_Heights 와 같은 삼각형 보간 (STEP 1)
    float Ground(float x, float z)
    {
        if (x < -HALF || z < -HALF || x >= HALF || z >= HALF)
            return 0.f;
        const int LX = std::max(0, std::min(MAP - 1 - 1, static_cast<int>(x + HALF)));
        const int DZ = std::max(0, std::min(MAP - 1 - 1, static_cast<int>(z + HALF)));
        const float fx = x - (LX - HALF), fz = z - (DZ - HALF);
        const float h00 = Sample(LX, DZ), h10 = Sample(LX + 1, DZ), h01 = Sample(LX, DZ + 1), h11 = Sample(LX + 1, DZ + 1);
        // 대각선 (LX, DZ+1) - (LX+1, DZ): fx + fz <= 1 이면 (0,1)(1,0)(0,0) 삼각형
        if (fx + fz <= 1.f)
            return h00 + (h10 - h00) * fx + (h01 - h00) * fz;
        return h11 + (h01 - h11) * (1.f - fx) + (h10 - h11) * (1.f - fz);
    }

    struct Site { const char* Name; float X, Z; float Score; };

    struct Image
    {
        int W, H;
        std::vector<unsigned char> Px;
        Image(int w, int h) : W(w), H(h), Px(static_cast<size_t>(w) * h * 3, 0) {}
        void Set(int x, int y, float r, float g, float b)
        {
            if (x < 0 || y < 0 || x >= W || y >= H) return;
            unsigned char* p = &Px[(static_cast<size_t>(y) * W + x) * 3];
            p[0] = static_cast<unsigned char>(std::max(0.f, std::min(1.f, r)) * 255.f + 0.5f);
            p[1] = static_cast<unsigned char>(std::max(0.f, std::min(1.f, g)) * 255.f + 0.5f);
            p[2] = static_cast<unsigned char>(std::max(0.f, std::min(1.f, b)) * 255.f + 0.5f);
        }
        void Save(const std::string& path) const
        {
            std::ofstream f(path, std::ios::binary);
            f << "P6\n" << W << " " << H << "\n255\n";
            f.write(reinterpret_cast<const char*>(Px.data()), static_cast<std::streamsize>(Px.size()));
        }
    };

    float Lerp(float a, float b, float t) { return a + (b - a) * t; }

    // 한 자리 → 패널 (위 480x480 + 옆 480x192)
    void Render_Panel(const Engine::SmokeFillDesc& d, const Engine::SmokeFillResult& r, const std::string& path)
    {
        const int GX = d.GridX, GY = d.GridY, GZ = d.GridZ, S = 6;
        const float vs = d.VoxelSize;
        Image img(GX * S, GZ * S + GY * S + 4);

        // 위: 지형 음영(해 방향 고정) + 1m 등고선 + 연기 두께(기둥에 채운 칸 수)
        for (int z = 0; z < GZ; ++z)
            for (int x = 0; x < GX; ++x)
            {
                int count = 0;
                for (int y = 0; y < GY; ++y)
                    if (r.Rank[(static_cast<size_t>(z) * GY + y) * GX + x] <= 1.f)
                        ++count;
                for (int sy = 0; sy < S; ++sy)
                    for (int sx = 0; sx < S; ++sx)
                    {
                        const float wx = r.OriginX + (x + (sx + 0.5f) / S) * vs;
                        const float wz = r.OriginZ + (z + (sy + 0.5f) / S) * vs;
                        const float h = Ground(wx, wz);
                        const float hx = Ground(wx + 0.5f, wz) - Ground(wx - 0.5f, wz);
                        const float hz = Ground(wx, wz + 0.5f) - Ground(wx, wz - 0.5f);
                        const float shade = std::max(0.f, std::min(1.f, 0.55f - 0.35f * hx + 0.35f * hz));
                        const float rel = h - d.CenterY;                       // 터진 높이 기준
                        float cr = Lerp(0.28f, 0.62f, shade), cg = Lerp(0.22f, 0.52f, shade), cb = Lerp(0.16f, 0.40f, shade);
                        if (rel < 0.f) { cr *= 0.85f; cg *= 0.9f; cb = std::min(1.f, cb * 1.25f); }  // 터진 곳보다 낮으면 살짝 푸르게
                        const float c = rel - std::floor(rel);                // 1m 등고선
                        if (c < 0.07f || c > 0.93f) { cr *= 0.6f; cg *= 0.6f; cb *= 0.6f; }
                        const float a = std::min(1.f, count / 10.f) * 0.85f;
                        cr = Lerp(cr, 1.f, a); cg = Lerp(cg, 1.f, a); cb = Lerp(cb, 1.f, a);
                        img.Set(x * S + sx, (GZ - 1 - z) * S + sy, cr, cg, cb);   // 위가 +z
                    }
            }
        // 터진 곳 (빨간 점)
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx)
                if (dx * dx + dy * dy <= 16)
                    img.Set(GX / 2 * S + dx, (GZ - 1 - GZ / 2) * S + dy, 1.f, 0.15f, 0.1f);

        // 옆 (x 방향, 아래가 격자 바닥): 하늘 / 가운데 줄 지형 / 연기 투영(z 로 센 채운 칸 수)
        const int top = GZ * S + 4;
        for (int x = 0; x < GX; ++x)
            for (int y = 0; y < GY; ++y)
            {
                int count = 0;
                for (int z = 0; z < GZ; ++z)
                    if (r.Rank[(static_cast<size_t>(z) * GY + y) * GX + x] <= 1.f)
                        ++count;
                for (int sy = 0; sy < S; ++sy)
                    for (int sx = 0; sx < S; ++sx)
                    {
                        const float wx = r.OriginX + (x + (sx + 0.5f) / S) * vs;
                        const float wy = r.OriginY + (y + 1.f - (sy + 0.5f) / S) * vs;
                        const float g = Ground(wx, d.CenterZ);
                        float cr = 0.62f, cg = 0.72f, cb = 0.85f;
                        if (wy < g) { cr = 0.35f; cg = 0.27f; cb = 0.2f; }
                        const float a = std::min(1.f, count / 14.f) * 0.9f;
                        cr = Lerp(cr, 1.f, a); cg = Lerp(cg, 1.f, a); cb = Lerp(cb, 1.f, a);
                        img.Set(x * S + sx, top + (GY - 1 - y) * S + sy, cr, cg, cb);
                    }
            }
        // 터진 높이 (빨간 가로선)
        const int yb = top + static_cast<int>((GY - (d.CenterY - r.OriginY) / vs) * S);
        for (int x = 0; x < GX * S; x += 3)
            img.Set(x, yb, 1.f, 0.15f, 0.1f);
        img.Save(path);
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::printf("usage: SmokeFillViewer <Terrain4096.hgt> <out dir>\n");
        return 1;
    }
    {
        std::ifstream f(argv[1], std::ios::binary);
        unsigned size = 0;
        f.read(reinterpret_cast<char*>(&size), 4);
        if (!f || size != MAP) { std::printf("bad height file\n"); return 1; }
        g_Height.resize(static_cast<size_t>(MAP) * MAP);
        f.read(reinterpret_cast<char*>(g_Height.data()), static_cast<std::streamsize>(g_Height.size() * sizeof(float)));
        if (!f) { std::printf("short height file\n"); return 1; }
    }
    const std::string outDir = argv[2];

    // 1) 자리 고르기: 40m 창 안에서 높이 표준편차(거칠기), 평면 기울기, 가운데 - 둘레(오목/볼록)
    Site flat{ "flat", 0, 0, 1e9f }, slope{ "slope", 0, 0, -1e9f }, valley{ "valley", 0, 0, -1e9f }, hill{ "hilltop", 0, 0, -1e9f };
    for (float cz = -380.f; cz <= 380.f; cz += 8.f)
        for (float cx = -380.f; cx <= 380.f; cx += 8.f)
        {
            double sum = 0, sum2 = 0, sxh = 0, szh = 0, sxx = 0;
            int n = 0;
            for (float dz = -20.f; dz <= 20.f; dz += 2.f)
                for (float dx = -20.f; dx <= 20.f; dx += 2.f)
                {
                    const float h = Ground(cx + dx, cz + dz);
                    sum += h; sum2 += h * h; sxh += dx * h; szh += dz * h; sxx += dx * dx; ++n;
                }
            const double mean = sum / n;
            const float rough = static_cast<float>(std::sqrt(std::max(0.0, sum2 / n - mean * mean)));
            const float gx = static_cast<float>(sxh / sxx), gz = static_cast<float>(szh / sxx);
            const float grad = std::sqrt(gx * gx + gz * gz);
            float ring = 0.f;
            for (int k = 0; k < 16; ++k)
            {
                const float a = k * 6.2831853f / 16.f;
                ring += Ground(cx + 12.f * std::cos(a), cz + 12.f * std::sin(a));
            }
            const float concave = ring / 16.f - Ground(cx, cz);    // + 골짜기, - 꼭대기
            const float residual = std::max(0.f, rough - grad * 11.5f);   // 기울기로 설명 안 되는 굴곡
            if (rough < flat.Score) flat = { "flat", cx, cz, rough };
            if (grad - 0.08f * residual > slope.Score && std::fabs(concave) < 0.6f) slope = { "slope", cx, cz, grad - 0.08f * residual };
            if (concave > valley.Score) valley = { "valley", cx, cz, concave };
            if (-concave > hill.Score) hill = { "hilltop", cx, cz, -concave };
        }

    struct Case { std::string Name; Site S; uint32_t Seed; };
    std::vector<Case> cases = {
        { "flat_seed1", flat, 1 }, { "flat_seed2", flat, 2 }, { "flat_seed3", flat, 3 },
        { "slope", slope, 1 }, { "valley", valley, 1 }, { "hilltop", hill, 1 },
    };

    std::printf("case,x,z,score,ground,filled,budget,drop_m,size_x_m,size_y_m,size_z_m,mean_height_above_ground_m,ms\n");
    for (const Case& c : cases)
    {
        Engine::SmokeFillDesc d;
        d.CenterX = c.S.X; d.CenterZ = c.S.Z; d.CenterY = Ground(c.S.X, c.S.Z);
        d.Seed = c.Seed;
        d.Ground = Ground;
        Engine::SmokeFillResult r;
        const auto t0 = std::chrono::high_resolution_clock::now();
        Engine::Smoke_FloodFill(d, r);
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        double hag = 0;
        for (int z = 0; z < d.GridZ; ++z)
            for (int y = 0; y < d.GridY; ++y)
                for (int x = 0; x < d.GridX; ++x)
                    if (r.Rank[(static_cast<size_t>(z) * d.GridY + y) * d.GridX + x] <= 1.f)
                        hag += r.OriginY + (y + 0.5f) * d.VoxelSize - Ground(r.OriginX + (x + 0.5f) * d.VoxelSize, r.OriginZ + (z + 0.5f) * d.VoxelSize);
        const float vs = d.VoxelSize;
        std::printf("%s,%.0f,%.0f,%.3f,%.2f,%u,%u,%.2f,%.1f,%.1f,%.1f,%.2f,%.2f\n", c.Name.c_str(), c.S.X, c.S.Z, c.S.Score, d.CenterY,
            r.Filled, r.Budget, r.Drop,
            (r.MaxCell[0] - r.MinCell[0] + 1) * vs, (r.MaxCell[1] - r.MinCell[1] + 1) * vs, (r.MaxCell[2] - r.MinCell[2] + 1) * vs,
            r.Filled ? hag / r.Filled : 0.0, ms);
        Render_Panel(d, r, outDir + "\\" + c.Name + ".ppm");
    }
    return 0;
}
