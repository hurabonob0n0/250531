/*===========================================================================
    SkinBaker : FBX (Mixamo 등) → .skm / .anm / .dds  (3주차 스키닝)

    게임은 assimp 를 쓰지 않는다. FBX 는 여기서 한 번만 읽어 바이너리로 굽고,
    엔진(CSkinnedModel, CAnimClip)은 그 파일만 읽는다. 형식은 Engine/public/SkinnedBinary.h

    사용법
        SkinBaker model <in.fbx> <out.skm> [-nonormal]
            메시 + 스켈레톤 + 머티리얼. 텍스처는 <out 이름>_m<번호>_D.dds / _N.dds 로 같이 만든다
            -nonormal : FBX 에 노멀맵이 있어도 평평한 노멀맵을 쓴다 (노멀맵이 이상해 보일 때 비교용)
        SkinBaker anim <in.fbx> <out.anm> <클립 이름> [-rootmotion]
            애니메이션 클립 하나. 기본으로 Hips 의 수평 이동(루트 모션)을 지운다 (제자리 걷기)
            -rootmotion : 지우지 않는다

    빌드: build.bat (VS 2022 x64 개발자 환경을 스스로 찾는다)
===========================================================================*/

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/config.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "SkinnedBinary.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

//---------------------------------------------------------------------------
// 공통
//---------------------------------------------------------------------------

// 모델과 애니메이션은 반드시 같은 플래그(특히 좌표계 변환)로 읽어야 뼈 공간이 맞는다
static const unsigned int kCommonFlags = aiProcess_ConvertToLeftHanded;   // MakeLeftHanded + FlipUVs + FlipWindingOrder (탱크와 같음)

// FBX 피벗(PreRotation 등) 처리
//   model : false → 피벗을 노드 변환 하나로 합친다. 모델은 애니메이션이 없어서 이게 깔끔하다
//   anim  : true  → 피벗을 $AssimpFbx$ 가짜 노드로 남긴다.
//           false 로 하면 이 assimp 버전은 '노드'는 합치면서 '채널 이름'은 가짜 노드 이름(_$AssimpFbx$_Rotation)으로 남겨서
//           채널이 가리키는 노드가 없어지고 PreRotation 값도 잃는다 (12/1 확인). 가짜 노드는 Bake_Anim 이 체인으로 합친다
static void Setup_Importer(Assimp::Importer& importer, bool preservePivots)
{
    importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, preservePivots);
    importer.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, SKIN_MAX_INFLUENCE);
}

// assimp: 열 벡터(M * v), 이동이 a4/b4/c4. DirectX: 행 벡터(v * M), 이동이 4번째 행 → 전치해서 저장
static void To_DXMatrix(const aiMatrix4x4& m, float out[16])
{
    const float dx[16] = {
        m.a1, m.b1, m.c1, m.d1,
        m.a2, m.b2, m.c2, m.d2,
        m.a3, m.b3, m.c3, m.d3,
        m.a4, m.b4, m.c4, m.d4 };
    memcpy(out, dx, sizeof(dx));
}

static void Copy_Name(char* dst, size_t dstSize, const char* src)
{
    if (strlen(src) >= dstSize)
        printf("  [경고] 이름이 %zu 글자를 넘어 잘림: %s\n", dstSize - 1, src);
    strncpy_s(dst, dstSize, src, _TRUNCATE);
}

//---------------------------------------------------------------------------
// 텍스처: FBX 안에 들어 있는(embedded) 이미지나 옆 파일을 읽어 RGBA8 DDS(밉맵 포함)로 쓴다
// 엔진은 DDSTextureLoader 만 쓰므로 PNG/JPG 를 그대로 둘 수 없다
//---------------------------------------------------------------------------
struct Image
{
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

static bool Decode_Memory(const void* data, int size, Image& out)
{
    int c = 0;
    stbi_uc* p = stbi_load_from_memory(static_cast<const stbi_uc*>(data), size, &out.w, &out.h, &c, 4);
    if (!p) return false;
    out.rgba.assign(p, p + size_t(out.w) * out.h * 4);
    stbi_image_free(p);
    return true;
}

static bool Decode_File(const fs::path& path, Image& out)
{
    std::ifstream fin(path, std::ios::binary);
    if (!fin) return false;
    std::vector<char> bytes((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
    return !bytes.empty() && Decode_Memory(bytes.data(), int(bytes.size()), out);
}

// 성공하면 어디서 읽었는지 설명 문자열을 돌려준다
static std::string Load_Texture(const aiScene* scene, const aiString& texPath, const fs::path& fbxDir, const fs::path& fbxStem, Image& out)
{
    const char* p = texPath.C_Str();
    if (p[0] == '\0')
        return "";

    // 1) FBX 안에 들어 있는 텍스처 ("*0" 이나 파일 이름으로 찾는다)
    if (const aiTexture* tex = scene->GetEmbeddedTexture(p))
    {
        if (tex->mHeight == 0)      // 압축된 이미지 파일(PNG/JPG) 바이트 그대로, mWidth = 바이트 수
        {
            if (Decode_Memory(tex->pcData, int(tex->mWidth), out))
                return std::string("embedded ") + p;
        }
        else                        // 압축 안 된 BGRA 텍셀
        {
            out.w = int(tex->mWidth);
            out.h = int(tex->mHeight);
            out.rgba.resize(size_t(out.w) * out.h * 4);
            for (size_t i = 0; i < size_t(out.w) * out.h; ++i)
            {
                out.rgba[i * 4 + 0] = tex->pcData[i].r;
                out.rgba[i * 4 + 1] = tex->pcData[i].g;
                out.rgba[i * 4 + 2] = tex->pcData[i].b;
                out.rgba[i * 4 + 3] = tex->pcData[i].a;
            }
            return std::string("embedded(raw) ") + p;
        }
    }

    // 2) 옆에 있는 파일: 적힌 경로 그대로, 파일 이름만, <FBX 이름>.fbm 폴더 (FBX 텍스처 추출 폴더)
    const fs::path given = fs::u8path(p);
    const fs::path candidates[] = {
        fbxDir / given,
        fbxDir / given.filename(),
        fbxDir / (fbxStem.string() + ".fbm") / given.filename(),
        fbxDir / "textures" / given.filename(),
    };
    for (const fs::path& c : candidates)
    {
        if (fs::exists(c) && Decode_File(c, out))
            return "file " + c.string();
    }

    printf("  [경고] 텍스처를 찾지 못함: %s\n", p);
    return "";
}

static void Fill_Solid(Image& img, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    img.w = img.h = 4;
    img.rgba.resize(4 * 4 * 4);
    for (int i = 0; i < 16; ++i)
    {
        img.rgba[i * 4 + 0] = r; img.rgba[i * 4 + 1] = g;
        img.rgba[i * 4 + 2] = b; img.rgba[i * 4 + 3] = a;
    }
}

// 2x2 평균으로 밉맵 체인을 만들어 R8G8B8A8_UNORM DDS 로 쓴다 (DX10 확장 헤더 없이 옛 RGB 마스크 방식)
// 밉맵이 없으면 멀리서 텍스처가 지글거린다
static bool Write_DDS(const fs::path& path, const Image& img)
{
    std::vector<Image> mips;
    mips.push_back(img);
    while (mips.back().w > 1 || mips.back().h > 1)
    {
        const Image& src = mips.back();
        Image dst;
        dst.w = std::max(1, src.w / 2);
        dst.h = std::max(1, src.h / 2);
        dst.rgba.resize(size_t(dst.w) * dst.h * 4);
        for (int y = 0; y < dst.h; ++y)
            for (int x = 0; x < dst.w; ++x)
                for (int c = 0; c < 4; ++c)
                {
                    const int x0 = std::min(x * 2, src.w - 1), x1 = std::min(x * 2 + 1, src.w - 1);
                    const int y0 = std::min(y * 2, src.h - 1), y1 = std::min(y * 2 + 1, src.h - 1);
                    const int sum = src.rgba[(size_t(y0) * src.w + x0) * 4 + c] + src.rgba[(size_t(y0) * src.w + x1) * 4 + c]
                                  + src.rgba[(size_t(y1) * src.w + x0) * 4 + c] + src.rgba[(size_t(y1) * src.w + x1) * 4 + c];
                    dst.rgba[(size_t(y) * dst.w + x) * 4 + c] = uint8_t((sum + 2) / 4);
                }
        mips.push_back(std::move(dst));
    }

    uint32_t header[32] = {};                       // DDS_HEADER 124 바이트 + 앞의 매직 4 바이트는 따로
    header[0] = 124;                                // dwSize
    header[1] = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x20000;  // CAPS | HEIGHT | WIDTH | PITCH | PIXELFORMAT | MIPMAPCOUNT
    header[2] = uint32_t(img.h);
    header[3] = uint32_t(img.w);
    header[4] = uint32_t(img.w * 4);                // pitch
    header[6] = uint32_t(mips.size());              // mip count
    // DDS_PIXELFORMAT (header[18] ~ [25])
    header[18] = 32;                                // size
    header[19] = 0x40 | 0x1;                        // DDPF_RGB | DDPF_ALPHAPIXELS
    header[21] = 32;                                // RGB bit count
    header[22] = 0x000000ff;                        // R  → DXGI_FORMAT_R8G8B8A8_UNORM
    header[23] = 0x0000ff00;                        // G
    header[24] = 0x00ff0000;                        // B
    header[25] = 0xff000000;                        // A
    header[26] = 0x1000 | 0x400000 | 0x8;           // caps: TEXTURE | MIPMAP | COMPLEX

    std::ofstream fout(path, std::ios::binary);
    if (!fout) return false;
    fout.write("DDS ", 4);
    fout.write(reinterpret_cast<const char*>(header), 124);
    for (const Image& m : mips)
        fout.write(reinterpret_cast<const char*>(m.rgba.data()), std::streamsize(m.rgba.size()));
    return bool(fout);
}

//---------------------------------------------------------------------------
// model
//---------------------------------------------------------------------------
struct NodeInfo
{
    std::string  name;
    int          parent = -1;
    aiMatrix4x4  local;
    aiMatrix4x4  global;
    aiMatrix4x4  offset;            // 단위 행렬로 시작 (aiMatrix4x4 기본 생성자)
    bool         hasOffset = false;
};

// assimp 가 FBX 피벗(PreRotation 등)을 쪼개 만든 가짜 노드인가? 예: "mixamorig:LeftArm_$AssimpFbx$_Rotation"
// AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS = false 로 해도 이 assimp 버전은 Mixamo 동작 파일(Without Skin)을 쪼갠다 (12/1 확인)
static bool Is_Fbx_Helper(const char* name)
{
    return strstr(name, "_$AssimpFbx$_") != nullptr;
}

// 노드 트리 전체를 DFS 순서로 펼친다 → 부모가 항상 자식보다 앞에 온다 (런타임이 앞에서부터 한 번만 돌면 된다)
// 뼈만 고르지 않고 노드를 전부 넣는다: 팔레트가 조금 커지는 대신 '뼈가 아닌 중간 노드'의 변환을 놓칠 일이 없다
// 가짜 노드는 넣지 않고 그 변환을 아래 진짜 노드의 로컬 행렬 앞쪽에 합친다 (pending = 위에서부터 쌓인 가짜 노드 변환)
static void Collect_Nodes(const aiNode* node, int parent, const aiMatrix4x4& pending, std::vector<NodeInfo>& out,
                          std::vector<int>& meshNode, std::unordered_map<std::string, int>& nameToIndex)
{
    if (Is_Fbx_Helper(node->mName.C_Str()))
    {
        const aiMatrix4x4 accumulated = pending * node->mTransformation;
        for (unsigned i = 0; i < node->mNumMeshes; ++i)
            meshNode[node->mMeshes[i]] = parent >= 0 ? parent : 0;
        for (unsigned i = 0; i < node->mNumChildren; ++i)
            Collect_Nodes(node->mChildren[i], parent, accumulated, out, meshNode, nameToIndex);
        return;
    }

    NodeInfo info;
    info.name   = node->mName.C_Str();
    info.parent = parent;
    info.local  = pending * node->mTransformation;
    info.global = (parent >= 0) ? out[parent].global * info.local : info.local;

    const int index = int(out.size());
    if (nameToIndex.count(info.name))
        printf("  [경고] 같은 이름의 노드가 둘 이상: %s (첫 번째 것만 뼈로 찾는다)\n", info.name.c_str());
    else
        nameToIndex[info.name] = index;
    out.push_back(info);

    for (unsigned i = 0; i < node->mNumMeshes; ++i)
        meshNode[node->mMeshes[i]] = index;

    for (unsigned i = 0; i < node->mNumChildren; ++i)
        Collect_Nodes(node->mChildren[i], index, aiMatrix4x4(), out, meshNode, nameToIndex);
}

static int Bake_Model(const fs::path& inPath, const fs::path& outPath, bool flatNormal)
{
    Assimp::Importer importer;
    Setup_Importer(importer, false);
    const aiScene* scene = importer.ReadFile(inPath.string(),
        kCommonFlags |
        aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_CalcTangentSpace |
        aiProcess_JoinIdenticalVertices | aiProcess_LimitBoneWeights | aiProcess_ImproveCacheLocality |
        aiProcess_SortByPType);
    if (!scene || !scene->mRootNode)
    {
        printf("FBX 를 읽지 못함: %s\n%s\n", inPath.string().c_str(), importer.GetErrorString());
        return 1;
    }

    std::vector<NodeInfo> nodes;
    std::vector<int> meshNode(scene->mNumMeshes, 0);
    std::unordered_map<std::string, int> nameToIndex;
    Collect_Nodes(scene->mRootNode, -1, aiMatrix4x4(), nodes, meshNode, nameToIndex);

    // 메시 → 정점/인덱스, aiBone → 뼈의 Offset 과 정점 가중치
    struct MeshOut { SKM_MESH_HEADER header{}; std::vector<SKM_VERTEX> vertices; std::vector<uint32_t> indices; };
    std::vector<MeshOut> meshes;
    int skippedMeshes = 0;

    for (unsigned m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        if (!(mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE))
        {
            ++skippedMeshes;
            continue;
        }

        MeshOut mo;
        mo.vertices.assign(mesh->mNumVertices, SKM_VERTEX{});
        for (unsigned v = 0; v < mesh->mNumVertices; ++v)
        {
            SKM_VERTEX& out = mo.vertices[v];
            memcpy(out.vPosition, &mesh->mVertices[v], sizeof(float) * 3);
            if (mesh->mNormals)          memcpy(out.vNormal, &mesh->mNormals[v], sizeof(float) * 3);
            if (mesh->mTextureCoords[0]) memcpy(out.vTexcoord, &mesh->mTextureCoords[0][v], sizeof(float) * 2);
            if (mesh->mTangents)         memcpy(out.vTangent, &mesh->mTangents[v], sizeof(float) * 3);
        }

        // 정점마다 가장 큰 가중치 4개만 (LimitBoneWeights 가 이미 4개로 줄여 주지만 한 번 더 지킨다)
        std::vector<int> used(mesh->mNumVertices, 0);
        for (unsigned b = 0; b < mesh->mNumBones; ++b)
        {
            const aiBone* bone = mesh->mBones[b];
            auto it = nameToIndex.find(bone->mName.C_Str());
            if (it == nameToIndex.end())
            {
                printf("  [오류] 뼈 '%s' 에 해당하는 노드가 없음\n", bone->mName.C_Str());
                return 1;
            }
            NodeInfo& node = nodes[it->second];
            node.offset = bone->mOffsetMatrix;      // 같은 뼈가 메시 여러 개에 나오면 Offset 은 같다(같은 바인드 포즈)
            node.hasOffset = true;

            for (unsigned w = 0; w < bone->mNumWeights; ++w)
            {
                const aiVertexWeight& vw = bone->mWeights[w];
                SKM_VERTEX& out = mo.vertices[vw.mVertexId];
                int& n = used[vw.mVertexId];
                if (n < SKIN_MAX_INFLUENCE)
                {
                    out.iBoneIndices[n] = uint32_t(it->second);
                    out.fBoneWeights[n] = vw.mWeight;
                    ++n;
                }
                else
                {
                    int smallest = 0;
                    for (int k = 1; k < SKIN_MAX_INFLUENCE; ++k)
                        if (out.fBoneWeights[k] < out.fBoneWeights[smallest]) smallest = k;
                    if (vw.mWeight > out.fBoneWeights[smallest])
                    {
                        out.iBoneIndices[smallest] = uint32_t(it->second);
                        out.fBoneWeights[smallest] = vw.mWeight;
                    }
                }
            }
        }

        // 가중치 합을 1로. 뼈가 하나도 없는 메시(눈알처럼 노드에 그냥 붙은 메시)는 그 노드를 100% 따라가게 한다
        // → 그 노드는 Offset 이 단위 행렬이라 팔레트 = 노드의 전역 행렬 = 원래 놓여 있던 자리
        int unweighted = 0;
        for (unsigned v = 0; v < mesh->mNumVertices; ++v)
        {
            SKM_VERTEX& out = mo.vertices[v];
            float sum = 0.f;
            for (int k = 0; k < SKIN_MAX_INFLUENCE; ++k) sum += out.fBoneWeights[k];
            if (sum <= 1e-6f)
            {
                out.iBoneIndices[0] = uint32_t(meshNode[m]);
                out.fBoneWeights[0] = 1.f;
                if (mesh->mNumBones > 0) ++unweighted;
            }
            else
            {
                for (int k = 0; k < SKIN_MAX_INFLUENCE; ++k) out.fBoneWeights[k] /= sum;
            }
        }
        if (unweighted > 0)
            printf("  [경고] 메시 %u: 가중치 없는 정점 %d개 → 메시 노드에 고정\n", m, unweighted);

        for (unsigned f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3) continue;
            mo.indices.push_back(face.mIndices[0]);
            mo.indices.push_back(face.mIndices[1]);
            mo.indices.push_back(face.mIndices[2]);
        }

        mo.header.iMaterialIndex = mesh->mMaterialIndex;
        mo.header.iNumVertices = uint32_t(mo.vertices.size());
        mo.header.iNumIndices = uint32_t(mo.indices.size());
        printf("  메시 %u '%s': 정점 %u, 삼각형 %u, 뼈 %u, 머티리얼 %u\n", m, mesh->mName.C_Str(),
            mo.header.iNumVertices, mo.header.iNumIndices / 3, mesh->mNumBones, mesh->mMaterialIndex);
        meshes.push_back(std::move(mo));
    }
    if (skippedMeshes)
        printf("  삼각형이 아닌 메시 %d개 건너뜀\n", skippedMeshes);
    if (meshes.empty())
    {
        printf("  [오류] 메시가 없음. 애니메이션 파일이면 'anim' 으로 구울 것\n");
        return 1;
    }

    // 바인드 포즈 AABB: 런타임이 바인드 포즈에서 하는 계산(정점 * Offset * 전역)을 그대로 해서 구한다
    float bmin[3] = { 1e30f, 1e30f, 1e30f }, bmax[3] = { -1e30f, -1e30f, -1e30f };
    for (const MeshOut& mo : meshes)
        for (const SKM_VERTEX& v : mo.vertices)
        {
            aiVector3D skinned(0.f, 0.f, 0.f);
            for (int k = 0; k < SKIN_MAX_INFLUENCE; ++k)
            {
                if (v.fBoneWeights[k] <= 0.f) continue;
                const NodeInfo& n = nodes[v.iBoneIndices[k]];
                const aiMatrix4x4 m = n.global * n.offset;       // assimp 방식(열 벡터): 전역 * Offset * v
                skinned += (m * aiVector3D(v.vPosition[0], v.vPosition[1], v.vPosition[2])) * v.fBoneWeights[k];
            }
            const float p[3] = { skinned.x, skinned.y, skinned.z };
            for (int a = 0; a < 3; ++a) { bmin[a] = std::min(bmin[a], p[a]); bmax[a] = std::max(bmax[a], p[a]); }
        }

    // 머티리얼과 텍스처
    const fs::path outDir = outPath.parent_path();
    const std::string outStem = outPath.stem().string();
    std::vector<SKM_MATERIAL> materials(scene->mNumMaterials);
    for (unsigned i = 0; i < scene->mNumMaterials; ++i)
    {
        const aiMaterial* mat = scene->mMaterials[i];
        SKM_MATERIAL& out = materials[i];

        aiColor4D color(1.f, 1.f, 1.f, 1.f);
        aiGetMaterialColor(mat, AI_MATKEY_COLOR_DIFFUSE, &color);
        out.vDiffuseColor[0] = color.r; out.vDiffuseColor[1] = color.g;
        out.vDiffuseColor[2] = color.b; out.vDiffuseColor[3] = 1.f;

        aiString name;
        mat->Get(AI_MATKEY_NAME, name);
        printf("  머티리얼 %u '%s'\n", i, name.C_Str());

        // 디퓨즈. 텍스처가 있으면 색은 곱하지 않는다(텍스처에 이미 들어 있음, 엔진도 DiffuseAlbedo 1 로 둔다)
        Image diffuse;
        aiString diffusePath;
        std::string from;
        if (mat->GetTexture(aiTextureType_DIFFUSE, 0, &diffusePath) == AI_SUCCESS)
            from = Load_Texture(scene, diffusePath, inPath.parent_path(), inPath.stem(), diffuse);
        if (from.empty())
        {
            auto toByte = [](float f) { return uint8_t(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f); };
            Fill_Solid(diffuse, toByte(color.r), toByte(color.g), toByte(color.b), 255);
            from = "단색 (텍스처 없음)";
        }
        else
        {
            out.vDiffuseColor[0] = out.vDiffuseColor[1] = out.vDiffuseColor[2] = 1.f;
        }
        const std::string diffuseFile = outStem + "_m" + std::to_string(i) + "_D.dds";
        if (!Write_DDS(outDir / diffuseFile, diffuse)) { printf("  [오류] 쓰기 실패 %s\n", diffuseFile.c_str()); return 1; }
        Copy_Name(out.szDiffuse, SKIN_PATH_LEN, diffuseFile.c_str());
        printf("    디퓨즈 %dx%d  <- %s\n", diffuse.w, diffuse.h, from.c_str());

        // 노멀맵. FBX 는 노멀맵을 NORMALS 대신 HEIGHT(bump) 칸에 넣는 경우가 있다
        // 없으면 평평한 노멀(0,0,1) = (128,128,255). 알파 = 광택 계수(Default.hlsl: shininess = (1-roughness) * a)
        Image normal;
        from.clear();
        if (!flatNormal)
        {
            aiString normalPath;
            if (mat->GetTexture(aiTextureType_NORMALS, 0, &normalPath) == AI_SUCCESS ||
                mat->GetTexture(aiTextureType_HEIGHT, 0, &normalPath) == AI_SUCCESS)
                from = Load_Texture(scene, normalPath, inPath.parent_path(), inPath.stem(), normal);
        }
        if (from.empty())
        {
            Fill_Solid(normal, 128, 128, 255, 255);
            from = flatNormal ? "평평 (-nonormal)" : "평평 (노멀맵 없음)";
        }
        const std::string normalFile = outStem + "_m" + std::to_string(i) + "_N.dds";
        if (!Write_DDS(outDir / normalFile, normal)) { printf("  [오류] 쓰기 실패 %s\n", normalFile.c_str()); return 1; }
        Copy_Name(out.szNormal, SKIN_PATH_LEN, normalFile.c_str());
        printf("    노멀   %dx%d  <- %s\n", normal.w, normal.h, from.c_str());
    }

    // 쓰기
    std::ofstream fout(outPath, std::ios::binary);
    if (!fout) { printf("쓰기 실패: %s\n", outPath.string().c_str()); return 1; }

    SKM_HEADER header{};
    memcpy(header.szMagic, SKM_MAGIC, 4);
    header.iVersion = SKM_VERSION;
    header.iNumBones = uint32_t(nodes.size());
    header.iNumMaterials = uint32_t(materials.size());
    header.iNumMeshes = uint32_t(meshes.size());
    memcpy(header.vBoundsMin, bmin, sizeof(bmin));
    memcpy(header.vBoundsMax, bmax, sizeof(bmax));
    fout.write(reinterpret_cast<const char*>(&header), sizeof(header));

    int skinBones = 0;
    for (const NodeInfo& n : nodes)
    {
        SKM_BONE bone{};
        Copy_Name(bone.szName, SKIN_NAME_LEN, n.name.c_str());
        bone.iParent = n.parent;
        To_DXMatrix(n.local, bone.BindLocal);
        To_DXMatrix(n.offset, bone.Offset);
        fout.write(reinterpret_cast<const char*>(&bone), sizeof(bone));
        skinBones += n.hasOffset ? 1 : 0;
    }
    fout.write(reinterpret_cast<const char*>(materials.data()), std::streamsize(sizeof(SKM_MATERIAL) * materials.size()));
    for (const MeshOut& mo : meshes)
    {
        fout.write(reinterpret_cast<const char*>(&mo.header), sizeof(mo.header));
        fout.write(reinterpret_cast<const char*>(mo.vertices.data()), std::streamsize(sizeof(SKM_VERTEX) * mo.vertices.size()));
        fout.write(reinterpret_cast<const char*>(mo.indices.data()), std::streamsize(sizeof(uint32_t) * mo.indices.size()));
    }

    printf("\n완료: %s\n", outPath.string().c_str());
    printf("  노드 %zu개 (그중 정점에 영향을 주는 뼈 %d개), 메시 %zu개, 머티리얼 %zu개\n",
        nodes.size(), skinBones, meshes.size(), materials.size());
    printf("  바인드 포즈 AABB: (%.2f, %.2f, %.2f) ~ (%.2f, %.2f, %.2f)  → 높이(Y) %.2f\n",
        bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2], bmax[1] - bmin[1]);
    return 0;
}

//---------------------------------------------------------------------------
// anim
//
// assimp 는 FBX 뼈에 PreRotation 같은 피벗이 있으면 뼈 하나를 노드 여러 개로 쪼갠다.
//   mixamorig:LeftArm_$AssimpFbx$_Translation → ..._PreRotation → ..._Rotation → mixamorig:LeftArm
// 애니메이션 채널도 이 가짜 노드들에 나뉘어 붙는다 (위치는 _Translation, 회전은 _Rotation).
// 모델(.skm)에는 진짜 뼈 이름만 있으므로, 채널을 이름 그대로 쓰면 대부분 연결되지 않는다
// (12/1 증상: T 포즈에서 이름이 안 쪼개진 ForeArm/Hand/Head 만 흔들렸다).
// → 진짜 뼈마다 '가짜 노드 체인 + 자기 자신'의 로컬 행렬을 시간마다 곱해 하나로 합치고, T/R/S 로 분해해 저장한다.
//---------------------------------------------------------------------------

// 진짜 뼈 하나 = 위에서부터 이어진 가짜 노드들 + 자기 자신
struct BoneChain
{
    const aiNode*                   bone = nullptr;
    const aiNode*                   realParent = nullptr;   // 체인 맨 위 가짜 노드의 부모 (루트 모션 계산용)
    std::vector<const aiNode*>      chain;                  // 위 → 아래, 마지막이 bone
};

static void Collect_Chains(const aiNode* node, std::vector<const aiNode*>& pendingHelpers, const aiNode* realParent, std::vector<BoneChain>& out)
{
    if (Is_Fbx_Helper(node->mName.C_Str()))
    {
        pendingHelpers.push_back(node);
        for (unsigned i = 0; i < node->mNumChildren; ++i)
        {
            std::vector<const aiNode*> branch = pendingHelpers;    // 가짜 노드 아래로 갈라지는 경우 대비
            Collect_Chains(node->mChildren[i], branch, realParent, out);
        }
        pendingHelpers.pop_back();
        return;
    }

    BoneChain bc;
    bc.bone = node;
    bc.realParent = realParent;
    bc.chain = pendingHelpers;
    bc.chain.push_back(node);
    out.push_back(bc);

    for (unsigned i = 0; i < node->mNumChildren; ++i)
    {
        std::vector<const aiNode*> none;
        Collect_Chains(node->mChildren[i], none, node, out);
    }
}

static aiMatrix4x4 Global_Of(const aiNode* node)
{
    aiMatrix4x4 m;     // 단위
    for (const aiNode* n = node; n; n = n->mParent)
        m = n->mTransformation * m;
    return m;
}

// 채널 하나를 시간 t 에서 계산한 로컬 행렬. 키가 없는 성분은 노드의 정적 변환 값을 쓴다
static aiMatrix4x4 Eval_Channel(const aiNodeAnim* ch, const aiNode* node, double t)
{
    aiVector3D staticScale, staticPos;
    aiQuaternion staticRot;
    node->mTransformation.Decompose(staticScale, staticRot, staticPos);

    auto lerpVec = [t](const aiVectorKey* keys, unsigned n, const aiVector3D& fallback) -> aiVector3D {
        if (n == 0) return fallback;
        if (n == 1 || t <= keys[0].mTime) return keys[0].mValue;
        if (t >= keys[n - 1].mTime) return keys[n - 1].mValue;
        unsigned i = 0;
        while (i + 1 < n && keys[i + 1].mTime <= t) ++i;
        const double r = (t - keys[i].mTime) / (keys[i + 1].mTime - keys[i].mTime);
        return keys[i].mValue + (keys[i + 1].mValue - keys[i].mValue) * float(r);
    };

    aiQuaternion rot = staticRot;
    const unsigned nr = ch->mNumRotationKeys;
    if (nr == 1 || (nr > 1 && t <= ch->mRotationKeys[0].mTime)) rot = ch->mRotationKeys[0].mValue;
    else if (nr > 1 && t >= ch->mRotationKeys[nr - 1].mTime)  rot = ch->mRotationKeys[nr - 1].mValue;
    else if (nr > 1)
    {
        unsigned i = 0;
        while (i + 1 < nr && ch->mRotationKeys[i + 1].mTime <= t) ++i;
        const double r = (t - ch->mRotationKeys[i].mTime) / (ch->mRotationKeys[i + 1].mTime - ch->mRotationKeys[i].mTime);
        aiQuaternion::Interpolate(rot, ch->mRotationKeys[i].mValue, ch->mRotationKeys[i + 1].mValue, float(r));
        rot.Normalize();
    }

    const aiVector3D pos = lerpVec(ch->mPositionKeys, ch->mNumPositionKeys, staticPos);
    const aiVector3D scl = lerpVec(ch->mScalingKeys, ch->mNumScalingKeys, staticScale);
    return aiMatrix4x4(scl, rot, pos);    // T * R * S (assimp 열 벡터 순서)
}

static int Bake_Anim(const fs::path& inPath, const fs::path& outPath, const std::string& clipName, bool keepRootMotion)
{
    Assimp::Importer importer;
    Setup_Importer(importer, true);
    const aiScene* scene = importer.ReadFile(inPath.string(), kCommonFlags);
    if (!scene || !scene->mRootNode)
    {
        printf("FBX 를 읽지 못함: %s\n%s\n", inPath.string().c_str(), importer.GetErrorString());
        return 1;
    }
    if (scene->mNumAnimations == 0)
    {
        printf("  [오류] 애니메이션이 없음: %s\n", inPath.string().c_str());
        return 1;
    }

    // 여러 개면 가장 긴 것 (Mixamo 는 보통 'mixamo.com' 하나)
    const aiAnimation* anim = scene->mAnimations[0];
    for (unsigned i = 0; i < scene->mNumAnimations; ++i)
    {
        printf("  애니메이션 %u '%s': %.1f 틱, %.1f 틱/초, 채널 %u\n", i, scene->mAnimations[i]->mName.C_Str(),
            scene->mAnimations[i]->mDuration, scene->mAnimations[i]->mTicksPerSecond, scene->mAnimations[i]->mNumChannels);
        if (scene->mAnimations[i]->mDuration > anim->mDuration) anim = scene->mAnimations[i];
    }
    const double ticksPerSecond = (anim->mTicksPerSecond > 0.0) ? anim->mTicksPerSecond : 25.0;

    std::unordered_map<std::string, const aiNodeAnim*> channelOf;
    int helperChannels = 0;
    for (unsigned c = 0; c < anim->mNumChannels; ++c)
    {
        channelOf[anim->mChannels[c]->mNodeName.C_Str()] = anim->mChannels[c];
        helperChannels += Is_Fbx_Helper(anim->mChannels[c]->mNodeName.C_Str()) ? 1 : 0;
    }

    std::vector<BoneChain> chains;
    {
        std::vector<const aiNode*> none;
        Collect_Chains(scene->mRootNode, none, nullptr, chains);
    }

    struct TrackOut { std::string name; std::vector<ANM_VEC_KEY> pos; std::vector<ANM_QUAT_KEY> rot; std::vector<ANM_VEC_KEY> scl; };
    std::vector<TrackOut> tracks;
    size_t usedChannels = 0;
    bool rootStripped = false;

    for (const BoneChain& bc : chains)
    {
        // 체인에 붙은 채널들. 하나도 없으면 이 뼈는 움직이지 않으니 트랙을 만들지 않는다 (런타임이 바인드 포즈를 쓴다)
        std::vector<const aiNodeAnim*> chainChannels(bc.chain.size(), nullptr);
        std::vector<double> times;
        for (size_t k = 0; k < bc.chain.size(); ++k)
        {
            auto it = channelOf.find(bc.chain[k]->mName.C_Str());
            if (it == channelOf.end()) continue;
            const aiNodeAnim* ch = it->second;
            chainChannels[k] = ch;
            ++usedChannels;
            for (unsigned i = 0; i < ch->mNumPositionKeys; ++i) times.push_back(ch->mPositionKeys[i].mTime);
            for (unsigned i = 0; i < ch->mNumRotationKeys; ++i) times.push_back(ch->mRotationKeys[i].mTime);
            for (unsigned i = 0; i < ch->mNumScalingKeys; ++i)  times.push_back(ch->mScalingKeys[i].mTime);
        }
        if (times.empty())
            continue;

        // 체인에 있는 모든 키 시간의 합집합에서 샘플링 (Mixamo 는 전부 같은 30fps 시간이라 사실상 그 프레임들)
        std::sort(times.begin(), times.end());
        std::vector<double> uniqueTimes;
        for (double t : times)
            if (uniqueTimes.empty() || t - uniqueTimes.back() > 1e-4) uniqueTimes.push_back(t);

        // 루트 모션 제거 대상인가 (모델 공간에서 수평 이동만 지운다)
        const bool stripThis = !keepRootMotion && !rootStripped && strstr(bc.bone->mName.C_Str(), "Hips");
        const aiMatrix4x4 parentGlobal = bc.realParent ? Global_Of(bc.realParent) : aiMatrix4x4();
        aiMatrix4x4 invParent = parentGlobal;
        invParent.Inverse();
        aiVector3D firstModelPos;
        float drift = 0.f;

        TrackOut track;
        track.name = bc.bone->mName.C_Str();
        aiQuaternion prevRot;
        for (size_t s = 0; s < uniqueTimes.size(); ++s)
        {
            const double t = uniqueTimes[s];

            // 로컬 = 체인 위에서부터 차례로 곱한 것 (assimp 열 벡터: 부모쪽이 왼쪽)
            aiMatrix4x4 local;
            for (size_t k = 0; k < bc.chain.size(); ++k)
                local = local * (chainChannels[k] ? Eval_Channel(chainChannels[k], bc.chain[k], t) : bc.chain[k]->mTransformation);

            aiVector3D scl, pos;
            aiQuaternion rot;
            local.Decompose(scl, rot, pos);

            if (stripThis)
            {
                aiVector3D model = parentGlobal * pos;
                if (s == 0) firstModelPos = model;
                drift = std::max(drift, std::sqrt((model.x - firstModelPos.x) * (model.x - firstModelPos.x) + (model.z - firstModelPos.z) * (model.z - firstModelPos.z)));
                model.x = firstModelPos.x;
                model.z = firstModelPos.z;
                pos = invParent * model;
            }

            // 분해한 쿼터니언은 q 와 -q 가 섞여 나올 수 있다 → 이전 키와 같은 반구로 맞춰 둔다 (보간이 먼 쪽으로 돌지 않게)
            if (s > 0 && (rot.x * prevRot.x + rot.y * prevRot.y + rot.z * prevRot.z + rot.w * prevRot.w) < 0.f)
                rot = aiQuaternion(-rot.w, -rot.x, -rot.y, -rot.z);
            prevRot = rot;

            const float sec = float(t / ticksPerSecond);
            track.pos.push_back({ sec, { pos.x, pos.y, pos.z } });
            track.rot.push_back({ sec, { rot.x, rot.y, rot.z, rot.w } });
            track.scl.push_back({ sec, { scl.x, scl.y, scl.z } });
        }

        if (stripThis)
        {
            rootStripped = true;
            printf("  루트 모션 제거: '%s' 수평 이동 최대 %.2f (모델 단위) → 0\n", track.name.c_str(), drift);
        }
        tracks.push_back(std::move(track));
    }

    if (helperChannels > 0)
        printf("  assimp 가짜 노드(_$AssimpFbx$_) 채널 %d개를 진짜 뼈 트랙으로 합침\n", helperChannels);
    if (usedChannels < anim->mNumChannels)
        printf("  [경고] 노드를 찾지 못한 채널 %zu개\n", size_t(anim->mNumChannels) - usedChannels);
    if (!keepRootMotion && !rootStripped)
        printf("  [참고] 'Hips' 트랙이 없어 루트 모션을 지우지 않음\n");

    // 쓰기
    std::ofstream fout(outPath, std::ios::binary);
    if (!fout) { printf("쓰기 실패: %s\n", outPath.string().c_str()); return 1; }

    ANM_HEADER header{};
    memcpy(header.szMagic, ANM_MAGIC, 4);
    header.iVersion = ANM_VERSION;
    Copy_Name(header.szName, SKIN_NAME_LEN, clipName.c_str());
    header.fDuration = float(anim->mDuration / ticksPerSecond);
    header.iNumTracks = uint32_t(tracks.size());
    fout.write(reinterpret_cast<const char*>(&header), sizeof(header));

    size_t totalKeys = 0;
    for (const TrackOut& t : tracks)
    {
        ANM_TRACK_HEADER th{};
        Copy_Name(th.szBoneName, SKIN_NAME_LEN, t.name.c_str());
        th.iNumPosKeys = uint32_t(t.pos.size());
        th.iNumRotKeys = uint32_t(t.rot.size());
        th.iNumScaleKeys = uint32_t(t.scl.size());
        fout.write(reinterpret_cast<const char*>(&th), sizeof(th));
        fout.write(reinterpret_cast<const char*>(t.pos.data()), std::streamsize(sizeof(ANM_VEC_KEY) * t.pos.size()));
        fout.write(reinterpret_cast<const char*>(t.rot.data()), std::streamsize(sizeof(ANM_QUAT_KEY) * t.rot.size()));
        fout.write(reinterpret_cast<const char*>(t.scl.data()), std::streamsize(sizeof(ANM_VEC_KEY) * t.scl.size()));
        totalKeys += t.pos.size() + t.rot.size() + t.scl.size();
    }

    printf("\n완료: %s  클립 '%s', %.3f초, 트랙 %zu개 (채널 %u개에서), 키 %zu개\n",
        outPath.string().c_str(), clipName.c_str(), header.fDuration, tracks.size(), anim->mNumChannels, totalKeys);
    return 0;
}

//---------------------------------------------------------------------------
int main(int argc, char** argv)
{
    // 콘솔이 한글(UTF-8)을 그대로 찍도록 (소스는 /utf-8 로 컴파일)
    SetConsoleOutputCP(CP_UTF8);

    if (argc >= 4 && strcmp(argv[1], "model") == 0)
    {
        bool flatNormal = false;
        for (int i = 4; i < argc; ++i)
            if (strcmp(argv[i], "-nonormal") == 0) flatNormal = true;
        printf("[model] %s → %s\n", argv[2], argv[3]);
        return Bake_Model(fs::u8path(argv[2]), fs::u8path(argv[3]), flatNormal);
    }
    if (argc >= 5 && strcmp(argv[1], "anim") == 0)
    {
        bool keepRootMotion = false;
        for (int i = 5; i < argc; ++i)
            if (strcmp(argv[i], "-rootmotion") == 0) keepRootMotion = true;
        printf("[anim] %s → %s (%s)\n", argv[2], argv[3], argv[4]);
        return Bake_Anim(fs::u8path(argv[2]), fs::u8path(argv[3]), argv[4], keepRootMotion);
    }

    printf("SkinBaker model <in.fbx> <out.skm> [-nonormal]\n");
    printf("SkinBaker anim  <in.fbx> <out.anm> <클립 이름> [-rootmotion]\n");
    return 1;
}
