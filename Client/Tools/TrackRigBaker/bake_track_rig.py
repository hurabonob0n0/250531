"""M1A2 궤도 '링크 리그' 굽기 → MainApp/bin/Models/Tank/TankTrackRig.bin

궤도가 도는 모습을 셰이더(Shaders1/Common.hlsl 의 TrackLinkMove)가 만들 때 필요한 데이터를 한 번만 계산해 둔다.
방식은 C:\\Dev\\DX12Lab 의 tools/import_250531_tank.py(build_track_rig) + Shaders/TrackDeform.hlsl 과 같다.
차이는 좌표 공간 하나: DX12Lab 은 뼈를 구워 넣은 '모델 공간'(+z 앞, +y 위)에서 계산했고,
이 엔진은 궤도 정점을 '궤도 메시 로컬 공간'(+x 차체 뒤쪽, +z 아래)에서 구부리므로 거기서 계산한다.

왜 UV 스크롤이 아닌가
    M1A2 궤도는 링크 조각 약 3300개를 하나하나 모델링했고, UV 는 링크마다 텍스처의 같은 영역을 반복한다.
    UV 를 밀면 무늬가 링크 안에서 미끄러질 뿐 궤도는 서 있다. 그래서 '링크 조각 자체를 궤도 경로를 따라 민다'.

굽는 것 (궤도 하나마다)
    1) 삼각형으로 이어진 정점 묶음 = 링크 조각 (라벨 전파)
    2) 정점 234개짜리 조각 = 링크를 잇는 연결구. 중심이 정확히 핀 위치 → 핀 82개를 궤도를 도는 순서로 이은 다각형 = 경로
       순서 = 차가 앞으로 갈 때 하부 궤도가 움직이는 방향(차체 기준 뒤로). 그래야 '위상이 늘어나는 쪽 = 전진'
    3) 조각마다 중심을 경로에 투영한 위치(anchor, 링크 단위)를 정점마다 붙인다. 조각은 이 값 하나로 통째로 움직인다
    4) 원본 핀 간격이 고르지 않다(상부 궤도에 링크 3개가 0.09~0.11m 로 몰리고 앞쪽 위엔 0.37m 빈틈).
       그대로 밀면 한 칸 찰 때마다 그 구간이 툭 튄다 → 둘레를 링크 수로 등분한 '고른 경로' 를 같이 저장한다.
       셰이더가 '원본 경로의 u' 에서 '고른 경로의 u + 위상' 으로 옮기므로, 쉴 때 모양 교정과 이동이 한 번에 된다.
       (DX12Lab 은 교정을 정점에 구워 넣었고, 여기선 원본 메시 파일을 건드리지 않으려고 셰이더에서 한다)

출력 형식 (리틀 엔디언) — Tank.cpp 의 Load_TrackRig 와 짝
    char[4] "TRIG" · u32 version(1) · u32 trackCount
    track × trackCount : u32 meshIndex · u32 linkCount · f32 pitch · u32 vertexCount
                         · float2 rawPath[linkCount] · float2 evenPath[linkCount]   (로컬 x, z)
                         · f32 anchor[vertexCount]                                (TankMeshInfo 정점 순서와 같다)

usage: python bake_track_rig.py [Models\\Tank 폴더]
"""
import os
import struct
import sys

import numpy as np

DEFAULT_TANK_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "MainApp", "bin", "Models", "Tank")

BONE_NAME_BYTES = 260                    # MAX_PATH
TRACK_MESHES = (38, 39)                  # 38 = 왼쪽 Chain_01, 39 = 오른쪽 Chain_02 (Tank.cpp TRACK_MESH)
FRONT_WHEEL = {38: 24, 39: 46}           # 같은 쪽 첫 로드휠 (Tank.cpp WHEEL_MESH[side][0])
REAR_WHEEL = {38: 36, 39: 42}            # 같은 쪽 마지막 로드휠
LINK_MARKER_VERTEX_COUNT = 234           # 연결구 조각의 정점 수 (DX12Lab 실측: 82링크 × 바깥/안쪽 2줄)


def read_bones(path):
    bones = {}
    with open(path, "rb") as f:
        (count,) = struct.unpack("<I", f.read(4))
        for _ in range(count):
            name = f.read(BONE_NAME_BYTES).split(b"\0")[0].decode("ascii", "replace")
            matrix = np.frombuffer(f.read(64), dtype="<f4").reshape(4, 4).astype(np.float64)
            f.read(4)  # parent
            bones[name] = matrix
    return bones


def read_mesh(path):
    with open(path, "rb") as f:
        f.read(4)  # material
        name = f.read(BONE_NAME_BYTES).split(b"\0")[0].decode("ascii", "replace")
        vertex_count, _ic, index_format, _topology, vb_bytes, ib_bytes = struct.unpack("<6I", f.read(24))
        vertices = np.frombuffer(f.read(vb_bytes), dtype="<f4").reshape(vertex_count, -1).astype(np.float64)
        indices = np.frombuffer(f.read(ib_bytes), dtype="<u4")
    assert index_format == 42, "R32_UINT 인덱스만 지원"
    return name, vertices, indices


def connected_components(vertex_count, indices):
    """삼각형으로 이어진 정점 묶음(= 링크 조각) 번호. 라벨 전파 + 포인터 점프 (DX12Lab 과 같음)."""
    tri = indices.reshape(-1, 3).astype(np.int64)
    label = np.arange(vertex_count)
    while True:
        smallest = np.minimum(np.minimum(label[tri[:, 0]], label[tri[:, 1]]), label[tri[:, 2]])
        updated = label.copy()
        for k in range(3):
            np.minimum.at(updated, tri[:, k], smallest)
        updated = updated[updated]
        if np.array_equal(updated, label):
            break
        label = updated
    return np.unique(label, return_inverse=True)[1]


def sample_path(points, u):
    """경로 위치 u(링크 단위)의 점과 진행 방향 — Common.hlsl TrackSamplePath 와 같은 계산."""
    n = len(points)
    cell = np.floor(u)
    i = cell.astype(np.int64)
    t = (u - cell)[:, None]
    at = lambda k: points[np.mod(k, n)]  # noqa: E731
    position = at(i) * (1.0 - t) + at(i + 1) * t
    ta = at(i + 1) - at(i - 1)
    tb = at(i + 2) - at(i)
    ta /= np.linalg.norm(ta, axis=1, keepdims=True)
    tb /= np.linalg.norm(tb, axis=1, keepdims=True)
    tangent = ta * (1.0 - t) + tb * t
    return position, tangent / np.linalg.norm(tangent, axis=1, keepdims=True)


def rotate_like(v, src, dst):
    c = np.sum(src * dst, axis=1)
    s_ = src[:, 0] * dst[:, 1] - src[:, 1] * dst[:, 0]
    return np.stack([v[:, 0] * c - v[:, 1] * s_, v[:, 0] * s_ + v[:, 1] * c], axis=1)


def build_track_rig(verts, indices, rear_is_plus_x):
    pos = verts[:, 0:3]
    label = connected_components(len(pos), indices)
    counts = np.bincount(label)
    cx = np.bincount(label, weights=pos[:, 0]) / counts
    cy = np.bincount(label, weights=pos[:, 1]) / counts   # 로컬 y = 궤도 폭 방향 (모델 x)
    cz = np.bincount(label, weights=pos[:, 2]) / counts

    # 연결구는 바깥/안쪽 두 줄이고 길이·높이가 같다. 개수가 온전한 줄 하나만 쓴다
    markers = np.flatnonzero(counts == LINK_MARKER_VERTEX_COUNT)
    split = 0.5 * (cy[markers].min() + cy[markers].max())
    rows = [markers[cy[markers] > split], markers[cy[markers] <= split]]
    row = max(rows, key=len)
    raw = np.stack([cx[row], cz[row]], axis=1)             # 경로는 로컬 (x, z) 평면

    # 궤도를 도는 순서로 정렬(중심 기준 각도), 그다음 '하부 궤도가 차체 뒤쪽으로 가는' 방향이 되게 맞춘다
    center = raw.mean(axis=0)
    raw = raw[np.argsort(np.arctan2(raw[:, 1] - center[1], raw[:, 0] - center[0]))]
    bottom = raw[:, 1] > center[1]                          # +z 가 아래 → z 가 큰 쪽이 하부 궤도
    step = np.roll(raw, -1, axis=0) - raw
    both_bottom = bottom & np.roll(bottom, -1)
    moving_back = np.mean(step[both_bottom, 0]) * (1.0 if rear_is_plus_x else -1.0)
    if moving_back < 0.0:
        raw = raw[::-1].copy()
    link_count = len(raw)

    # 조각 중심을 가장 가까운 원본 경로 선분에 투영 → 링크 단위 위치 i + t
    seg_from, seg_to = raw, np.roll(raw, -1, axis=0)
    d = seg_to - seg_from
    c = np.stack([cx, cz], axis=1)
    t = np.clip(np.einsum("ckj,kj->ck", c[:, None, :] - seg_from[None], d) / np.einsum("kj,kj->k", d, d), 0.0, 1.0)
    nearest = seg_from[None] + t[..., None] * d[None]
    best = np.argmin(np.linalg.norm(c[:, None, :] - nearest, axis=2), axis=1)
    anchors = (best + t[np.arange(len(c)), best])[label]

    # 고른 경로: 원본 다각형을 둘레 길이로 link_count 등분 (핀 0 은 제자리)
    seg_length = np.linalg.norm(d, axis=1)
    cumulative = np.concatenate([[0.0], np.cumsum(seg_length)])
    loop = cumulative[-1]
    targets = loop * np.arange(link_count) / link_count
    k = np.searchsorted(cumulative, targets, side="right") - 1
    f = ((targets - cumulative[k]) / seg_length[k])[:, None]
    even = seg_from[k] * (1.0 - f) + seg_to[k] * f
    pitch = float(loop / link_count)

    stats = {
        "pieces": len(counts),
        "raw_gap_min": float(seg_length.min()),
        "raw_gap_max": float(seg_length.max()),
        "loop": float(loop),
    }
    return raw, even, pitch, anchors, stats


def check_shift(verts, raw, even, anchors, offset):
    """셰이더 계산을 흉내 내서, 정확히 한 칸 밀었을 때 '고른 경로 위의 쉴 때 모양'과 얼마나 다른지 잰다."""
    xz = verts[:, [0, 2]]
    p0, t0 = sample_path(raw, anchors)
    rest_p, rest_t = sample_path(even, anchors)
    moved_p, moved_t = sample_path(even, anchors + offset)
    rest = rest_p + rotate_like(xz - p0, t0, rest_t)
    moved = moved_p + rotate_like(xz - p0, t0, moved_t)
    return rest, moved


def main():
    tank_dir = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else DEFAULT_TANK_DIR)
    bones = read_bones(os.path.join(tank_dir, "TankBones"))

    tracks = []
    for mesh in TRACK_MESHES:
        name, verts, indices = read_mesh(os.path.join(tank_dir, f"TankMeshInfo_{mesh}.bin"))
        track_inv = np.linalg.inv(bones[name])

        # 앞/뒤 로드휠이 궤도 로컬에서 x 가 몇인지 → 차체 뒤쪽이 +x 인지 확인 (Tank.cpp Ready_Track_Sag 와 같은 방법)
        def local_x(wheel_mesh):
            wname, _, _ = read_mesh(os.path.join(tank_dir, f"TankMeshInfo_{wheel_mesh}.bin"))
            p = np.append(bones[wname][3, :3], 1.0) @ track_inv
            return p[0]
        front_x, rear_x = local_x(FRONT_WHEEL[mesh]), local_x(REAR_WHEEL[mesh])

        raw, even, pitch, anchors, st = build_track_rig(verts, indices, rear_x > front_x)
        rest, moved = check_shift(verts, raw, even, anchors, 1.0)
        tracks.append((mesh, raw, even, pitch, anchors))

        print(f"mesh {mesh} ({name}): {len(verts)} verts, {st['pieces']} pieces, {len(raw)} links, "
              f"pitch {pitch:.4f}, loop {st['loop']:.2f}, raw pin gap {st['raw_gap_min']:.3f}..{st['raw_gap_max']:.3f}, "
              f"front wheel x {front_x:+.2f} rear {rear_x:+.2f}, anchor {anchors.min():.2f}..{anchors.max():.2f}")

        # 방향 확인: 반 칸 밀면 하부 궤도 정점이 차체 뒤쪽으로 가야 한다 (전진 = 하부 궤도가 땅에 대해 멈춰 있음)
        _, half = check_shift(verts, raw, even, anchors, 0.5)
        bottom = verts[:, 2] > np.median(verts[:, 2])
        dx = np.median(half[bottom, 0] - rest[bottom, 0]) * (1.0 if rear_x > front_x else -1.0)
        print(f"   half link: bottom run moves {dx:+.4f} towards the rear (expect about +pitch/2)")

    out = os.path.join(tank_dir, "TankTrackRig.bin")
    with open(out, "wb") as f:
        f.write(b"TRIG")
        f.write(struct.pack("<II", 1, len(tracks)))
        for mesh, raw, even, pitch, anchors in tracks:
            f.write(struct.pack("<IIfI", mesh, len(raw), pitch, len(anchors)))
            f.write(raw.astype("<f4").tobytes())
            f.write(even.astype("<f4").tobytes())
            f.write(anchors.astype("<f4").tobytes())
    print(f"wrote {out} ({os.path.getsize(out) / (1024 * 1024):.2f} MiB)")


if __name__ == "__main__":
    main()
