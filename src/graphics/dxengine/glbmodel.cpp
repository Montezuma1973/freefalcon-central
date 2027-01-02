// FreeFalcon BSD 2-Clause License
// Zero-dependency glTF 2.0 (.glb) sidecar model override loader for DXEngine.
#include "glbmodel.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "falclib/include/ffjson.h"
#include "graphics/include/d3d7compat.h"
#include "graphics/include/objectinstance.h"
#include "graphics/include/texbank.h"
#include "graphics/dxengine/common/irenderer.h"
#include "graphics/dxengine/dxengine.h"

extern bool g_bUseGpu;
extern char FalconObjectDataDir[];

// Default ON; set false via ffviper.cfg or CLI (-nohdtex, -nonormalmaps, -noglb, -legacygfx).
bool g_bUseHdTextures = true;
bool g_bUseNormalMaps = true;
bool g_bUseGlbModels = true;

GlbModelManager TheGlbManager;

namespace
{
// Exact 40-byte ObjV layout consumed by both VulkanRenderer and D3D12Renderer.
struct GlbObjVertex
{
    float px, py, pz;
    float nx, ny, nz;
    uint32_t color;    // BGRA packed diffuse
    uint32_t emissive; // BGRA packed emissive
    float u, v;
};
static_assert(sizeof(GlbObjVertex) == 40, "GlbObjVertex must be 40 bytes");

static uint32_t PackBgra(float r, float g, float b, float a)
{
    auto toByte = [](float f) -> uint32_t
    {
        if (f <= 0.0f) return 0u;
        if (f >= 1.0f) return 255u;
        return static_cast<uint32_t>(f * 255.0f + 0.5f);
    };
    return (toByte(a) << 24) | (toByte(r) << 16) | (toByte(g) << 8) | toByte(b);
}

static void MatIdentity(float m[16])
{
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

// Row-major matrix multiply: out = a * b (matching D3DXMATRIX / HLSL row-vector convention).
static void MatMul(float out[16], const float a[16], const float b[16])
{
    float tmp[16];
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            tmp[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] +
                             a[r * 4 + 1] * b[1 * 4 + c] +
                             a[r * 4 + 2] * b[2 * 4 + c] +
                             a[r * 4 + 3] * b[3 * 4 + c];
        }
    }
    std::memcpy(out, tmp, sizeof(tmp));
}

static void MatFromTRS(float out[16], const float t[3], const float q[4],
                       const float s[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    // Row-major rotation (transpose of column-major glTF rotation) scaled by s
    out[0]  = (1.0f - 2.0f * (yy + zz)) * s[0];
    out[1]  = (2.0f * (xy + wz)) * s[0];
    out[2]  = (2.0f * (xz - wy)) * s[0];
    out[3]  = 0.0f;

    out[4]  = (2.0f * (xy - wz)) * s[1];
    out[5]  = (1.0f - 2.0f * (xx + zz)) * s[1];
    out[6]  = (2.0f * (yz + wx)) * s[1];
    out[7]  = 0.0f;

    out[8]  = (2.0f * (xz + wy)) * s[2];
    out[9]  = (2.0f * (yz - wx)) * s[2];
    out[10] = (1.0f - 2.0f * (xx + yy)) * s[2];
    out[11] = 0.0f;

    out[12] = t[0];
    out[13] = t[1];
    out[14] = t[2];
    out[15] = 1.0f;
}

static void MatFromAxisAngle(float out[16], const float axis[3], float angleRad)
{
    float ax = axis[0], ay = axis[1], az = axis[2];
    float len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-6f)
    {
        MatIdentity(out);
        return;
    }
    ax /= len;
    ay /= len;
    az /= len;
    const float c = std::cos(angleRad);
    const float s = std::sin(angleRad);
    const float omc = 1.0f - c;

    MatIdentity(out);
    out[0]  = c + ax * ax * omc;
    out[1]  = ax * ay * omc + az * s;
    out[2]  = ax * az * omc - ay * s;

    out[4]  = ay * ax * omc - az * s;
    out[5]  = c + ay * ay * omc;
    out[6]  = ay * az * omc + ax * s;

    out[8]  = az * ax * omc + ay * s;
    out[9]  = az * ay * omc - ax * s;
    out[10] = c + az * az * omc;
}

struct AccessorView
{
    const uint8_t *base = nullptr;
    size_t count = 0;
    size_t stride = 0;
    int componentType = 0;
    int numComps = 0;
};

static int ComponentByteSize(int componentType)
{
    switch (componentType)
    {
    case 5120: // BYTE
    case 5121: // UNSIGNED_BYTE
        return 1;
    case 5122: // SHORT
    case 5123: // UNSIGNED_SHORT
        return 2;
    case 5125: // UNSIGNED_INT
    case 5126: // FLOAT
        return 4;
    default:
        return 0;
    }
}

static int TypeNumComponents(const std::string &typeStr)
{
    if (typeStr == "SCALAR") return 1;
    if (typeStr == "VEC2") return 2;
    if (typeStr == "VEC3") return 3;
    if (typeStr == "VEC4") return 4;
    if (typeStr == "MAT4") return 16;
    return 0;
}

static bool ResolveAccessor(const FFJson &root, const std::vector<uint8_t> &bin,
                            int accessorIdx, AccessorView &out)
{
    const FFJson *accs = root.Find("accessors");
    const FFJson *bvs = root.Find("bufferViews");
    if (!accs || !bvs || accessorIdx < 0 ||
        static_cast<size_t>(accessorIdx) >= accs->Size())
        return false;

    const FFJson *acc = accs->At(static_cast<size_t>(accessorIdx));
    if (!acc || !acc->IsObject())
        return false;

    const FFJson *jbv = acc->Find("bufferView");
    const FFJson *jcnt = acc->Find("count");
    const FFJson *jct = acc->Find("componentType");
    const FFJson *jtype = acc->Find("type");
    if (!jbv || !jcnt || !jct || !jtype)
        return false;

    int bvIdx = jbv->AsInt(-1);
    if (bvIdx < 0 || static_cast<size_t>(bvIdx) >= bvs->Size())
        return false;

    const FFJson *bv = bvs->At(static_cast<size_t>(bvIdx));
    if (!bv || !bv->IsObject())
        return false;

    int compType = jct->AsInt(0);
    int compBytes = ComponentByteSize(compType);
    int numComps = TypeNumComponents(jtype->AsString());
    if (compBytes <= 0 || numComps <= 0)
        return false;

    size_t bvOff = static_cast<size_t>(bv->Find("byteOffset") ?
                                           bv->Find("byteOffset")->AsInt64(0) :
                                           0);
    size_t accOff = static_cast<size_t>(acc->Find("byteOffset") ?
                                            acc->Find("byteOffset")->AsInt64(0) :
                                            0);
    size_t count = static_cast<size_t>(jcnt->AsInt64(0));
    size_t elemSize = static_cast<size_t>(compBytes * numComps);
    size_t stride = static_cast<size_t>(bv->Find("byteStride") ?
                                            bv->Find("byteStride")->AsInt64(0) :
                                            0);
    if (stride == 0)
        stride = elemSize;

    size_t totalOff = bvOff + accOff;
    if (count == 0)
        return false;
    if (totalOff + (count - 1) * stride + elemSize > bin.size())
        return false;

    out.base = bin.data() + totalOff;
    out.count = count;
    out.stride = stride;
    out.componentType = compType;
    out.numComps = numComps;
    return true;
}

static float ReadFloatComp(const AccessorView &v, size_t idx, int comp)
{
    const uint8_t *p = v.base + idx * v.stride;
    switch (v.componentType)
    {
    case 5126: // FLOAT
    {
        float f = 0.0f;
        std::memcpy(&f, p + comp * 4, 4);
        return f;
    }
    case 5121: // UNSIGNED_BYTE normalized
        return static_cast<float>(p[comp]) / 255.0f;
    case 5123: // UNSIGNED_SHORT normalized
    {
        uint16_t u = 0;
        std::memcpy(&u, p + comp * 2, 2);
        return static_cast<float>(u) / 65535.0f;
    }
    default:
        return 0.0f;
    }
}

static uint32_t ReadUintComp(const AccessorView &v, size_t idx)
{
    const uint8_t *p = v.base + idx * v.stride;
    switch (v.componentType)
    {
    case 5121:
        return p[0];
    case 5123:
    {
        uint16_t u = 0;
        std::memcpy(&u, p, 2);
        return u;
    }
    case 5125:
    {
        uint32_t u = 0;
        std::memcpy(&u, p, 4);
        return u;
    }
    default:
        return 0;
    }
}

static float EvalXDofRot(float dofrot, int flags, float dmin, float dmax,
                         float mult)
{
    if (flags & 1) // XDOF_NEGATE
        dofrot = -dofrot;
    if (flags & 2) // XDOF_MINMAX
    {
        if (dofrot < dmin) dofrot = dmin;
        if (dofrot > dmax) dofrot = dmax;
    }
    if ((flags & 4) && dmin != dmax) // XDOF_SUBRANGE
    {
        dofrot = (dofrot - dmin) / (dmax - dmin);
        if (flags & (1 << 31)) // XDOF_ISDOF
            dofrot *= 3.14159265f / 180.0f;
    }
    return dofrot * mult;
}

static void DrawNodeRecursive(GlbModel *model, int nodeIdx,
                              const float parentWorld[16],
                              ObjectInstance *objInst,
                              const uint32_t *texBankIds, int nTexBankIds,
                              uint32_t lightOwner)
{
    if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= model->nodes.size())
        return;

    const GlbNode &node = model->nodes[static_cast<size_t>(nodeIdx)];

    // Check FreeFalcon switch visibility if bound on this node
    if (node.ffSwitch >= 0)
    {
        if (!objInst || !objInst->SwitchValues || !objInst->ParentObject ||
            node.ffSwitch >= objInst->ParentObject->nSwitches)
            return;
        uint32_t val = objInst->SwitchValues[node.ffSwitch];
        if (node.ffSwitchInvert)
            val = ~val;
        if ((val & node.ffSwitchMask) == 0)
            return;
    }

    float nodeWorld[16];
    if (node.hasMatrix)
        MatMul(nodeWorld, node.localMatrix, parentWorld);
    else
        std::memcpy(nodeWorld, parentWorld, sizeof(nodeWorld));

    // Apply FreeFalcon DOF rotation/translation/scale if bound on this node
    if (node.ffDof >= 0 && objInst && objInst->DOFValues &&
        objInst->ParentObject && node.ffDof < objInst->ParentObject->nDOFs)
    {
        float dofMat[16];
        MatIdentity(dofMat);
        const float rawRot = objInst->DOFValues[node.ffDof].rotation;
        const float rawTrans = objInst->DOFValues[node.ffDof].translation;

        if (node.ffDofKind == 3 || node.ffDofTranslate) // TRANSLATE
        {
            const float d = (node.ffDofKind == 3)
                                ? EvalXDofRot(rawRot, node.ffDofFlags,
                                              node.ffDofMin, node.ffDofMax,
                                              node.ffDofMult)
                                : rawTrans;
            if (node.ffDofKind == 3)
            {
                dofMat[12] = node.ffDofTrans[0] * d;
                dofMat[13] = node.ffDofTrans[1] * d;
                dofMat[14] = node.ffDofTrans[2] * d;
            }
            else
            {
                dofMat[12] = node.ffDofAxis[0] * d;
                dofMat[13] = node.ffDofAxis[1] * d;
                dofMat[14] = node.ffDofAxis[2] * d;
            }
        }
        else if (node.ffDofKind == 4) // SCALE
        {
            const float d = EvalXDofRot(rawRot, node.ffDofFlags, node.ffDofMin,
                                        node.ffDofMax, node.ffDofMult);
            dofMat[0] = 1.0f - (1.0f - node.ffDofScale[0]) * d;
            dofMat[5] = 1.0f - (1.0f - node.ffDofScale[1]) * d;
            dofMat[10] = 1.0f - (1.0f - node.ffDofScale[2]) * d;
        }
        else // ROTATE (1) or XROTATE (2) or generic axis-angle
        {
            const float angle = (node.ffDofKind == 2)
                                    ? EvalXDofRot(rawRot, node.ffDofFlags,
                                                  node.ffDofMin, node.ffDofMax,
                                                  node.ffDofMult)
                                    : rawRot;
            MatFromAxisAngle(dofMat, node.ffDofAxis, angle);
            if (rawTrans != 0.0f)
            {
                // Apply DOF X translation in parent space matching CDXEngine::AssignDOFTranslation
                float tMat[16];
                MatIdentity(tMat);
                tMat[12] = rawTrans;
                float adjParent[16];
                MatMul(adjParent, tMat, parentWorld);
                if (node.hasMatrix)
                    MatMul(nodeWorld, node.localMatrix, adjParent);
                else
                    std::memcpy(nodeWorld, adjParent, sizeof(nodeWorld));
            }
        }
        float combined[16];
        MatMul(combined, dofMat, nodeWorld);
        std::memcpy(nodeWorld, combined, sizeof(nodeWorld));
    }

    if (node.meshIndex >= 0 &&
        static_cast<size_t>(node.meshIndex) < model->meshes.size())
    {
        const GlbMesh &mesh = model->meshes[static_cast<size_t>(node.meshIndex)];
        g_pRenderer->SetWorld(nodeWorld);

        for (const GlbPrimitive &prim : mesh.primitives)
        {
            if (!prim.vbHandle || prim.indices.empty())
                continue;

            ID3D11ShaderResourceView *diffSrv = nullptr;
            ID3D11ShaderResourceView *normSrv = nullptr;

            int resolvedTexId = -1;
            if (prim.ffTexSlot >= 0 && texBankIds &&
                prim.ffTexSlot < nTexBankIds)
            {
                resolvedTexId = static_cast<int>(texBankIds[prim.ffTexSlot]);
            }
            else if (prim.ffTexId >= 0)
            {
                resolvedTexId = prim.ffTexId;
            }

            if (resolvedTexId >= 0)
            {
                DWORD_PTR h = TheTextureBank.GetHandle(
                    static_cast<DWORD>(resolvedTexId));
                if (h)
                    diffSrv = reinterpret_cast<ID3D11ShaderResourceView *>(
                        reinterpret_cast<TextureHandle *>(h)->m_pDDS);

                if (g_bUseNormalMaps)
                {
                    DWORD_PTR nh = TheTextureBank.GetNormalHandle(
                        static_cast<DWORD>(resolvedTexId));
                    if (nh)
                        normSrv = reinterpret_cast<ID3D11ShaderResourceView *>(
                            reinterpret_cast<TextureHandle *>(nh)->m_pDDS);
                }
            }

            if (!diffSrv && prim.extDiffuse)
                diffSrv = reinterpret_cast<ID3D11ShaderResourceView *>(
                    prim.extDiffuse);
            if (!normSrv && g_bUseNormalMaps && prim.extNormal)
                normSrv = reinterpret_cast<ID3D11ShaderResourceView *>(
                    prim.extNormal);

            g_pRenderer->SetTexture(0, diffSrv);
            if (normSrv && g_bUseNormalMaps)
            {
                g_pRenderer->SetTexture(1, normSrv);
                g_pRenderer->SetNormalMapEnabled(true);
            }
            else
            {
                g_pRenderer->SetNormalMapEnabled(false);
                g_pRenderer->SetTexture(1, nullptr);
            }

            g_pRenderer->SetMaterialColor(prim.baseColor[0], prim.baseColor[1],
                                          prim.baseColor[2], prim.baseColor[3]);
            g_pRenderer->SetObjectAlphaBlend(prim.alphaBlend);
            g_pRenderer->SetAlphaTestEnabled(prim.alphaMask);
            if (prim.alphaMask)
                g_pRenderer->SetAlphaRef(prim.alphaCutoff);
            g_pRenderer->SetEmissive(prim.emissive);
            g_pRenderer->SetAfterburner(false);

            // primType 4 == D3DPT_TRIANGLELIST
            g_pRenderer->DrawObjectIndexed32(
                4, prim.vbHandle, sizeof(GlbObjVertex), 0, prim.indices.data(),
                static_cast<int>(prim.indices.size()));

            if (prim.alphaBlend)
                g_pRenderer->SetObjectAlphaBlend(false);
            if (prim.emissive)
                g_pRenderer->SetEmissive(false);
        }
    }

    // Render attached child store/pylon if this node is a FreeFalcon DX_SLOT
    if (node.ffSlot >= 0 && objInst && objInst->SlotChildren &&
        objInst->ParentObject && node.ffSlot < objInst->ParentObject->nSlots)
    {
        ObjectInstance *subObj = objInst->SlotChildren[node.ffSlot];
        if (subObj)
        {
            D3DXMATRIX slotMat;
            std::memcpy(&slotMat, nodeWorld, sizeof(slotMat));
            Ppoint zeroPos = {0.0f, 0.0f, 0.0f};
            TheDXEngine.DrawObject(subObj, &slotMat, &zeroPos, 1.0f, 1.0f, 1.0f,
                                   1.0f, true, lightOwner);
        }
    }

    for (int childIdx : node.children)
    {
        DrawNodeRecursive(model, childIdx, nodeWorld, objInst, texBankIds,
                          nTexBankIds, lightOwner);
    }
}
} // namespace

GlbModelManager::~GlbModelManager()
{
    Release();
}

void GlbModelManager::Release()
{
    for (auto &kv : cache_)
    {
        GlbModel *mdl = kv.second;
        if (!mdl)
            continue;
        if (g_pRenderer)
        {
            for (GlbMesh &mesh : mdl->meshes)
            {
                for (GlbPrimitive &prim : mesh.primitives)
                {
                    if (prim.vbHandle)
                    {
                        g_pRenderer->DestroyStaticVB(prim.vbHandle);
                        prim.vbHandle = nullptr;
                    }
                }
            }
        }
        delete mdl;
    }
    cache_.clear();
}

bool GlbModelManager::LoadGlbFile(const char *path, GlbModel &out)
{
    if (!path || !path[0] || !g_pRenderer || !g_pRenderer->IsValid())
        return false;

    FILE *fp = std::fopen(path, "rb");
    if (!fp)
        return false;

    uint32_t hdr[3] = {0, 0, 0};
    if (std::fread(hdr, 4, 3, fp) != 3 || hdr[0] != 0x46546C67u || hdr[1] != 2u)
    {
        std::fclose(fp);
        return false;
    }

    std::string jsonText;
    std::vector<uint8_t> binBuf;

    uint32_t bytesRead = 12;
    while (bytesRead + 8 <= hdr[2])
    {
        uint32_t chunkHdr[2] = {0, 0};
        if (std::fread(chunkHdr, 4, 2, fp) != 2)
            break;
        bytesRead += 8;
        uint32_t cLen = chunkHdr[0];
        uint32_t cType = chunkHdr[1];
        if (bytesRead + cLen > hdr[2])
            break;

        if (cType == 0x4E4F534Au) // JSON
        {
            jsonText.resize(cLen);
            if (std::fread(&jsonText[0], 1, cLen, fp) != cLen)
            {
                std::fclose(fp);
                return false;
            }
        }
        else if (cType == 0x004E4942u) // BIN
        {
            binBuf.resize(cLen);
            if (std::fread(binBuf.data(), 1, cLen, fp) != cLen)
            {
                std::fclose(fp);
                return false;
            }
        }
        else
        {
            std::fseek(fp, static_cast<long>(cLen), SEEK_CUR);
        }
        bytesRead += cLen;
    }
    std::fclose(fp);

    if (jsonText.empty() || binBuf.empty())
        return false;

    FFJson root;
    if (!FFJson::Parse(jsonText, root) || !root.IsObject())
        return false;

    // Resolve base directory for any external image URIs
    std::filesystem::path baseDir = std::filesystem::path(path).parent_path();

    // Load optional external textures listed in glTF images[]
    std::vector<void *> imageHandles;
    const FFJson *jImages = root.Find("images");
    if (jImages && jImages->IsArray())
    {
        imageHandles.resize(jImages->Size(), nullptr);
        for (size_t i = 0; i < jImages->Size(); ++i)
        {
            const FFJson *ji = jImages->At(i);
            if (!ji || !ji->IsObject())
                continue;
            const FFJson *juri = ji->Find("uri");
            if (juri && juri->IsString() && !juri->AsString().empty() &&
                juri->AsString().rfind("data:", 0) != 0)
            {
                std::filesystem::path imgPath = baseDir / juri->AsString();
                void *srv = g_pRenderer->LoadTextureFile(imgPath.string().c_str());
                imageHandles[i] = srv;
                if (srv)
                    out.ownedTextures.push_back(srv);
            }
        }
    }

    auto resolveTexImage = [&](int texIdx) -> void *
    {
        const FFJson *jTexs = root.Find("textures");
        if (!jTexs || !jTexs->IsArray() || texIdx < 0 ||
            static_cast<size_t>(texIdx) >= jTexs->Size())
            return nullptr;
        const FFJson *jt = jTexs->At(static_cast<size_t>(texIdx));
        if (!jt || !jt->IsObject())
            return nullptr;
        const FFJson *jsrc = jt->Find("source");
        int imgIdx = jsrc ? jsrc->AsInt(-1) : -1;
        if (imgIdx < 0 || static_cast<size_t>(imgIdx) >= imageHandles.size())
            return nullptr;
        return imageHandles[static_cast<size_t>(imgIdx)];
    };

    // Parse meshes
    const FFJson *jMeshes = root.Find("meshes");
    const FFJson *jMats = root.Find("materials");
    if (!jMeshes || !jMeshes->IsArray())
        return false;

    out.meshes.resize(jMeshes->Size());
    for (size_t mi = 0; mi < jMeshes->Size(); ++mi)
    {
        const FFJson *jm = jMeshes->At(mi);
        if (!jm || !jm->IsObject())
            continue;
        const FFJson *jPrims = jm->Find("primitives");
        if (!jPrims || !jPrims->IsArray())
            continue;

        for (size_t pi = 0; pi < jPrims->Size(); ++pi)
        {
            const FFJson *jp = jPrims->At(pi);
            if (!jp || !jp->IsObject())
                continue;

            int mode = jp->Find("mode") ? jp->Find("mode")->AsInt(4) : 4;
            if (mode != 4) // Only TRIANGLES (4)
                continue;

            const FFJson *jAttrs = jp->Find("attributes");
            if (!jAttrs || !jAttrs->IsObject())
                continue;

            const FFJson *jPos = jAttrs->Find("POSITION");
            if (!jPos)
                continue;

            AccessorView posV, normV, uvV, colV;
            if (!ResolveAccessor(root, binBuf, jPos->AsInt(-1), posV))
                continue;

            bool hasNorm = false;
            if (const FFJson *jn = jAttrs->Find("NORMAL"))
                hasNorm = ResolveAccessor(root, binBuf, jn->AsInt(-1), normV);

            bool hasUv = false;
            if (const FFJson *ju = jAttrs->Find("TEXCOORD_0"))
                hasUv = ResolveAccessor(root, binBuf, ju->AsInt(-1), uvV);

            bool hasCol = false;
            if (const FFJson *jc = jAttrs->Find("COLOR_0"))
                hasCol = ResolveAccessor(root, binBuf, jc->AsInt(-1), colV);

            std::vector<GlbObjVertex> verts(posV.count);
            for (size_t vi = 0; vi < posV.count; ++vi)
            {
                GlbObjVertex &v = verts[vi];
                v.px = ReadFloatComp(posV, vi, 0);
                v.py = ReadFloatComp(posV, vi, 1);
                v.pz = ReadFloatComp(posV, vi, 2);

                if (hasNorm && vi < normV.count)
                {
                    v.nx = ReadFloatComp(normV, vi, 0);
                    v.ny = ReadFloatComp(normV, vi, 1);
                    v.nz = ReadFloatComp(normV, vi, 2);
                }
                else
                {
                    v.nx = 0.0f;
                    v.ny = 0.0f;
                    v.nz = -1.0f;
                }

                if (hasCol && vi < colV.count)
                {
                    float cr = ReadFloatComp(colV, vi, 0);
                    float cg = ReadFloatComp(colV, vi, 1);
                    float cb = ReadFloatComp(colV, vi, 2);
                    float ca = (colV.numComps >= 4) ?
                                   ReadFloatComp(colV, vi, 3) :
                                   1.0f;
                    v.color = PackBgra(cr, cg, cb, ca);
                }
                else
                {
                    v.color = 0xFFFFFFFFu;
                }
                v.emissive = 0x00000000u;

                if (hasUv && vi < uvV.count)
                {
                    v.u = ReadFloatComp(uvV, vi, 0);
                    v.v = ReadFloatComp(uvV, vi, 1);
                }
                else
                {
                    v.u = 0.0f;
                    v.v = 0.0f;
                }
            }

            GlbPrimitive prim;
            if (const FFJson *jIdx = jp->Find("indices"))
            {
                AccessorView idxV;
                if (!ResolveAccessor(root, binBuf, jIdx->AsInt(-1), idxV))
                    continue;
                prim.indices.resize(idxV.count);
                for (size_t ii = 0; ii < idxV.count; ++ii)
                    prim.indices[ii] = ReadUintComp(idxV, ii);
            }
            else
            {
                prim.indices.resize(posV.count);
                for (size_t ii = 0; ii < posV.count; ++ii)
                    prim.indices[ii] = static_cast<uint32_t>(ii);
            }

            // Parse material properties & FreeFalcon extras
            int matIdx = jp->Find("material") ? jp->Find("material")->AsInt(-1) : -1;
            if (jMats && jMats->IsArray() && matIdx >= 0 &&
                static_cast<size_t>(matIdx) < jMats->Size())
            {
                const FFJson *mat = jMats->At(static_cast<size_t>(matIdx));
                if (mat && mat->IsObject())
                {
                    if (const FFJson *pbr = mat->Find("pbrMetallicRoughness"))
                    {
                        if (const FFJson *bcf = pbr->Find("baseColorFactor"))
                        {
                            if (bcf->IsArray() && bcf->Size() >= 4)
                            {
                                for (int k = 0; k < 4; ++k)
                                    prim.baseColor[k] = bcf->At(k)->AsFloat(1.0f);
                            }
                        }
                        if (const FFJson *bct = pbr->Find("baseColorTexture"))
                        {
                            if (const FFJson *idx = bct->Find("index"))
                                prim.extDiffuse = resolveTexImage(idx->AsInt(-1));
                        }
                    }
                    if (const FFJson *nt = mat->Find("normalTexture"))
                    {
                        if (const FFJson *idx = nt->Find("index"))
                            prim.extNormal = resolveTexImage(idx->AsInt(-1));
                    }
                    if (const FFJson *am = mat->Find("alphaMode"))
                    {
                        if (am->AsString() == "BLEND")
                            prim.alphaBlend = true;
                        else if (am->AsString() == "MASK")
                            prim.alphaMask = true;
                    }
                    if (const FFJson *ac = mat->Find("alphaCutoff"))
                        prim.alphaCutoff = ac->AsFloat(0.5f);
                    if (const FFJson *ex = mat->Find("extras"))
                    {
                        if (const FFJson *ts = ex->Find("ffTextureSlot"))
                            prim.ffTexSlot = ts->AsInt(-1);
                        if (const FFJson *ti = ex->Find("ffTextureId"))
                            prim.ffTexId = ti->AsInt(-1);
                        if (const FFJson *em = ex->Find("ffEmissive"))
                            prim.emissive = em->AsBool(false);
                    }
                }
            }

            prim.vbHandle = g_pRenderer->CreateStaticVB(
                verts.data(), static_cast<int>(verts.size() * sizeof(GlbObjVertex)));
            if (!prim.vbHandle)
                continue;
            prim.vertexCount = static_cast<int>(verts.size());
            out.meshes[mi].primitives.push_back(std::move(prim));
        }
    }

    // Parse nodes
    const FFJson *jNodes = root.Find("nodes");
    if (jNodes && jNodes->IsArray())
    {
        out.nodes.resize(jNodes->Size());
        for (size_t ni = 0; ni < jNodes->Size(); ++ni)
        {
            const FFJson *jn = jNodes->At(ni);
            if (!jn || !jn->IsObject())
                continue;
            GlbNode &nd = out.nodes[ni];
            if (const FFJson *jm = jn->Find("mesh"))
                nd.meshIndex = jm->AsInt(-1);
            if (const FFJson *jch = jn->Find("children"))
            {
                if (jch->IsArray())
                {
                    for (size_t ci = 0; ci < jch->Size(); ++ci)
                        nd.children.push_back(jch->At(ci)->AsInt(-1));
                }
            }
            if (const FFJson *jmat = jn->Find("matrix"))
            {
                if (jmat->IsArray() && jmat->Size() == 16)
                {
                    for (int k = 0; k < 16; ++k)
                        nd.localMatrix[k] = jmat->At(k)->AsFloat(0.0f);
                    nd.hasMatrix = true;
                }
            }
            else
            {
                const FFJson *jt = jn->Find("translation");
                const FFJson *jr = jn->Find("rotation");
                const FFJson *js = jn->Find("scale");
                if (jt || jr || js)
                {
                    float t[3] = {0.0f, 0.0f, 0.0f};
                    float q[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                    float s[3] = {1.0f, 1.0f, 1.0f};
                    if (jt && jt->IsArray() && jt->Size() >= 3)
                        for (int k = 0; k < 3; ++k) t[k] = jt->At(k)->AsFloat(0.0f);
                    if (jr && jr->IsArray() && jr->Size() >= 4)
                        for (int k = 0; k < 4; ++k) q[k] = jr->At(k)->AsFloat(k == 3 ? 1.0f : 0.0f);
                    if (js && js->IsArray() && js->Size() >= 3)
                        for (int k = 0; k < 3; ++k) s[k] = js->At(k)->AsFloat(1.0f);
                    MatFromTRS(nd.localMatrix, t, q, s);
                    nd.hasMatrix = true;
                }
            }

            if (const FFJson *ex = jn->Find("extras"))
            {
                if (const FFJson *sw = ex->Find("ffSwitch"))
                    nd.ffSwitch = sw->AsInt(-1);
                if (const FFJson *sm = ex->Find("ffSwitchMask"))
                    nd.ffSwitchMask = static_cast<uint32_t>(sm->AsInt64(1));
                if (const FFJson *si = ex->Find("ffSwitchInvert"))
                    nd.ffSwitchInvert = si->AsBool(false);
                if (const FFJson *sl = ex->Find("ffSlot"))
                    nd.ffSlot = sl->AsInt(-1);
                if (const FFJson *df = ex->Find("ffDof"))
                    nd.ffDof = df->AsInt(-1);
                if (const FFJson *dk = ex->Find("ffDofKind"))
                    nd.ffDofKind = dk->AsInt(0);
                if (const FFJson *dfl = ex->Find("ffDofFlags"))
                    nd.ffDofFlags = dfl->AsInt(0);
                if (const FFJson *dmn = ex->Find("ffDofMin"))
                    nd.ffDofMin = dmn->AsFloat(0.0f);
                if (const FFJson *dmx = ex->Find("ffDofMax"))
                    nd.ffDofMax = dmx->AsFloat(0.0f);
                if (const FFJson *dml = ex->Find("ffDofMult"))
                    nd.ffDofMult = dml->AsFloat(1.0f);
                if (const FFJson *ax = ex->Find("ffDofAxis"))
                {
                    if (ax->IsArray() && ax->Size() >= 3)
                    {
                        nd.ffDofAxis[0] = ax->At(0)->AsFloat(1.0f);
                        nd.ffDofAxis[1] = ax->At(1)->AsFloat(0.0f);
                        nd.ffDofAxis[2] = ax->At(2)->AsFloat(0.0f);
                    }
                }
                if (const FFJson *ds = ex->Find("ffDofScale"))
                {
                    if (ds->IsArray() && ds->Size() >= 3)
                    {
                        nd.ffDofScale[0] = ds->At(0)->AsFloat(1.0f);
                        nd.ffDofScale[1] = ds->At(1)->AsFloat(1.0f);
                        nd.ffDofScale[2] = ds->At(2)->AsFloat(1.0f);
                    }
                }
                if (const FFJson *dtr = ex->Find("ffDofTrans"))
                {
                    if (dtr->IsArray() && dtr->Size() >= 3)
                    {
                        nd.ffDofTrans[0] = dtr->At(0)->AsFloat(0.0f);
                        nd.ffDofTrans[1] = dtr->At(1)->AsFloat(0.0f);
                        nd.ffDofTrans[2] = dtr->At(2)->AsFloat(0.0f);
                    }
                }
                if (const FFJson *dt = ex->Find("ffDofType"))
                    nd.ffDofTranslate = (dt->AsString() == "translate");
            }
        }
    }

    // Parse root scene nodes
    int sceneIdx = root.Find("scene") ? root.Find("scene")->AsInt(0) : 0;
    const FFJson *jScenes = root.Find("scenes");
    if (jScenes && jScenes->IsArray() && sceneIdx >= 0 &&
        static_cast<size_t>(sceneIdx) < jScenes->Size())
    {
        const FFJson *sc = jScenes->At(static_cast<size_t>(sceneIdx));
        const FFJson *rn = sc ? sc->Find("nodes") : nullptr;
        if (rn && rn->IsArray())
        {
            for (size_t i = 0; i < rn->Size(); ++i)
                out.rootNodes.push_back(rn->At(i)->AsInt(-1));
        }
    }
    if (out.rootNodes.empty())
    {
        for (size_t i = 0; i < out.nodes.size(); ++i)
            out.rootNodes.push_back(static_cast<int>(i));
    }

    return !out.meshes.empty();
}

GlbModel *GlbModelManager::FindOrLoad(int parentId, uint32_t lodId)
{
    if (!g_bUseGlbModels || !g_bUseGpu || !g_pRenderer || !g_pRenderer->IsValid())
        return nullptr;

    const uint64_t key =
        (static_cast<uint64_t>(static_cast<uint32_t>(parentId)) << 32) |
        static_cast<uint64_t>(lodId);
    auto it = cache_.find(key);
    if (it != cache_.end())
        return it->second;

    if (!FalconObjectDataDir[0])
    {
        cache_[key] = nullptr;
        return nullptr;
    }

    char candPath[512];
    std::error_code ec;

    // 1) Try lod_<lodId>.glb first (exact LOD override)
    std::snprintf(candPath, sizeof(candPath), "%s/models/lod_%u.glb",
                  FalconObjectDataDir, lodId);
    bool exists = std::filesystem::exists(candPath, ec);

    // 2) Fall back to parent_<parentId>.glb (parent-level override)
    if (!exists && parentId >= 0)
    {
        std::snprintf(candPath, sizeof(candPath), "%s/models/parent_%d.glb",
                      FalconObjectDataDir, parentId);
        exists = std::filesystem::exists(candPath, ec);
    }

    if (!exists)
    {
        cache_[key] = nullptr;
        return nullptr;
    }

    GlbModel *mdl = new GlbModel;
    if (!LoadGlbFile(candPath, *mdl))
    {
        delete mdl;
        cache_[key] = nullptr;
        return nullptr;
    }

    cache_[key] = mdl;
    return mdl;
}

bool GlbModelManager::Draw(GlbModel *model, ObjectInstance *objInst,
                           const D3DXMATRIX &worldMat,
                           const uint32_t *texBankIds, int nTexBankIds,
                           uint32_t lightOwner)
{
    if (!model || !g_bUseGlbModels || !g_pRenderer || !g_pRenderer->IsValid())
        return false;

    float baseWorld[16];
    std::memcpy(baseWorld, &worldMat, sizeof(baseWorld));

    for (int rootIdx : model->rootNodes)
    {
        DrawNodeRecursive(model, rootIdx, baseWorld, objInst, texBankIds,
                          nTexBankIds, lightOwner);
    }
    g_pRenderer->SetNormalMapEnabled(false);
    g_pRenderer->SetTexture(1, nullptr);
    g_pRenderer->SetMaterialColor(1.0f, 1.0f, 1.0f, 1.0f);
    return true;
}
