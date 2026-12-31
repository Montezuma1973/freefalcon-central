// FreeFalcon BSD 2-Clause License
// Zero-dependency glTF 2.0 (.glb) sidecar model override loader for DXEngine.
// Supports 32-bit indices (unlimited vertex counts), diffuse + normal textures
// (both FreeFalcon texture bank IDs/slots and external files), node hierarchy,
// and FreeFalcon DOF/Switch animations via glTF node extras.
#ifndef FF_GLBMODEL_H
#define FF_GLBMODEL_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class ObjectInstance;
struct D3DXMATRIX;

// Runtime toggle flags (ffviper.cfg / CLI). All default true; -legacygfx turns all off.
extern bool g_bUseHdTextures;
extern bool g_bUseNormalMaps;
extern bool g_bUseGlbModels;

struct GlbPrimitive
{
    void *vbHandle = nullptr;
    int vertexCount = 0;
    std::vector<uint32_t> indices;

    int ffTexSlot = -1;     // Index into parent model's texture bank (supports liveries)
    int ffTexId = -1;       // Direct KoreaOBJ texture bank ID
    void *extDiffuse = nullptr; // External texture loaded via IRenderer::LoadTextureFile
    void *extNormal = nullptr;
    bool alphaBlend = false;
    bool alphaMask = false;
    float alphaCutoff = 0.5f;
    bool emissive = false;
    float baseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

struct GlbMesh
{
    std::vector<GlbPrimitive> primitives;
};

struct GlbNode
{
    int meshIndex = -1;
    std::vector<int> children;
    float localMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool hasMatrix = false;

    // Optional FreeFalcon animation & slot bindings (from glTF node "extras")
    int ffSwitch = -1;
    uint32_t ffSwitchMask = 1;
    bool ffSwitchInvert = false;
    int ffSlot = -1;
    int ffDof = -1;
    int ffDofKind = 0; // 0=none, 1=rotate, 2=xrotate, 3=translate, 4=scale
    int ffDofFlags = 0;
    float ffDofMin = 0.0f;
    float ffDofMax = 0.0f;
    float ffDofMult = 1.0f;
    float ffDofAxis[3] = {1.0f, 0.0f, 0.0f};
    float ffDofScale[3] = {1.0f, 1.0f, 1.0f};
    float ffDofTrans[3] = {0.0f, 0.0f, 0.0f};
    bool ffDofTranslate = false;
};

struct GlbModel
{
    std::vector<GlbMesh> meshes;
    std::vector<GlbNode> nodes;
    std::vector<int> rootNodes;
    std::vector<void *> ownedTextures;
};

class GlbModelManager
{
public:
    ~GlbModelManager();

    // Returns a loaded .glb override for (parentId, lodId), or nullptr if none exists
    // (or if g_bUseGlbModels is false). Caches negative lookups so per-frame cost is O(1).
    GlbModel *FindOrLoad(int parentId, uint32_t lodId);

    // Draws the .glb model using the active GPU IRenderer (Vulkan or D3D12).
    // Returns true if drawn, false if unavailable (caller falls back to legacy DXM).
    bool Draw(GlbModel *model, ObjectInstance *objInst,
              const D3DXMATRIX &worldMat, const uint32_t *texBankIds,
              int nTexBankIds, uint32_t lightOwner = 0);

    // Releases all GPU VBs and cached models (call on renderer shutdown / device reset).
    void Release();

private:
    bool LoadGlbFile(const char *path, GlbModel &out);

    std::unordered_map<uint64_t, GlbModel *> cache_;
};

extern GlbModelManager TheGlbManager;

#endif // FF_GLBMODEL_H
