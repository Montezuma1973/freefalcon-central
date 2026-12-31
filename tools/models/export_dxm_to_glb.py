#!/usr/bin/env python3
"""
FreeFalcon BSD 2-Clause License
Export FreeFalcon 6 KoreaObj.Dxh / KoreaObj.Dxl models to glTF 2.0 (.glb).

Outputs valid glTF 2.0 binary (.glb) files that can be:
  1) Opened directly in Blender for high-poly remodeling / sculpting / repainting, and
  2) Loaded directly by FFViper.exe as sidecar overrides in:
       <GameDir>/terrdata/objects/models/parent_<parentId>.glb
       <GameDir>/terrdata/objects/models/lod_<lodId>.glb

Preserves:
  - Full DX_DOF / DX_ENDDOF node hierarchy (ROTATE, XROTATE, TRANSLATE, SCALE, SWITCH, XSWITCH)
    with exact base transforms and FreeFalcon animation extras (ffDof*, ffSwitch*)
  - FreeFalcon texture bank slots/IDs (extras.ffTextureSlot / ffTextureId) for livery support
  - Alpha blend / chroma-key mask flags
  - Optional crease-preserving Curved PN-Triangle subdivision (--subdivide) for smoother
    curved aircraft fuselages, radomes, and canopies while keeping flat wings & hard edges crisp
"""

import argparse
import json
import math
import os
import struct
import sys
import numpy as np


# DXM ItemType enum (src/graphics/dxengine/dxdefines.h)
DX_ROOT = 0
DX_SURFACE = 1
DX_MATERIAL = 2
DX_TEXTURE = 3
DX_DOF = 4
DX_ENDDOF = 5
DX_SLOT = 6
DX_SWITCH = 7
DX_LIGHT = 8
DX_MODELEND = 9

# DofType enum (src/graphics/dxengine/dxdefines.h)
NO_DOF = 0
DOF_ROTATE = 1
DOF_XROTATE = 2
DOF_TRANSLATE = 3
DOF_SCALE = 4
DOF_SWITCH = 5
DOF_XSWITCH = 6

# D3DPRIMITIVETYPE
D3DPT_POINTLIST = 1
D3DPT_LINELIST = 2
D3DPT_LINESTRIP = 3
D3DPT_TRIANGLELIST = 4
D3DPT_TRIANGLESTRIP = 5
D3DPT_TRIANGLEFAN = 6


def read_dxh(obj_dir):
    dxh_path = os.path.join(obj_dir, "KoreaObj.Dxh")
    with open(dxh_path, "rb") as f:
        ver, = struct.unpack("<I", f.read(4))
        n_col, n_dark = struct.unpack("<ii", f.read(8))
        f.seek(n_col * 16, 1)
        n_pal, = struct.unpack("<i", f.read(4))
        f.seek(n_pal * (256 * 4 + 8), 1)
        n_tex, max_comp = struct.unpack("<ii", f.read(8))
        f.seek(n_tex * 40, 1)
        max_tag, n_lods = struct.unpack("<ii", f.read(8))
        lods = []
        for _ in range(n_lods):
            f.seek(12, 1)
            off, sz = struct.unpack("<II", f.read(8))
            lods.append((off, sz))
        n_parents, = struct.unpack("<i", f.read(4))
        parents = []
        for _ in range(n_parents):
            rec = struct.unpack("<9fhhBBBBhh", f.read(48))
            parents.append(rec)

        parent_lods = {}
        for pid, rec in enumerate(parents):
            n_slots, n_dyn, n_lod = rec[14], rec[10], rec[11]
            if n_lod == 0:
                continue
            if n_slots or n_dyn:
                f.seek((n_slots + n_dyn) * 12, 1)
            pl = []
            for _ in range(n_lod):
                name = f.read(32).split(b"\0", 1)[0].decode("latin1", "ignore")
                lod_off, max_r = struct.unpack("<If", f.read(8))
                pl.append((name, lod_off >> 1, max_r))
            parent_lods[pid] = (rec, pl)
    return lods, parent_lods


def mat4_mul_row(a, b):
    """Row-major 4x4 matrix multiply matching D3DXMatrixMultiply."""
    return (a.reshape(4, 4) @ b.reshape(4, 4)).astype(np.float32).reshape(16)


def make_translation_row(tx, ty, tz):
    m = np.eye(4, dtype=np.float32)
    m[3, 0] = tx
    m[3, 1] = ty
    m[3, 2] = tz
    return m.reshape(16)


def parse_dxm_lod(dxl_path, off, sz, n_tex_sets=1):
    """Parse a DXM LOD into vertex array and full hierarchical node tree."""
    with open(dxl_path, "rb") as f:
        f.seek(off)
        blob = f.read(sz)

    # DxDbHeader (76 bytes)
    ver, lod_id, vb_class, model_sz, n_verts, pool_sz, p_vpool, n_nodes = struct.unpack_from("<8I", blob, 0)
    n_lights, p_lights, n_tex = struct.unpack_from("<3I", blob, 64)

    tex_off = 76
    tex_ids = list(struct.unpack_from(f"<{n_tex}I", blob, tex_off)) if n_tex > 0 else []
    n_tex_per_bank = n_tex // max(1, n_tex_sets)

    # Vertex pool: 40 bytes per vertex (px,py,pz, nx,ny,nz, diffuse_bgra, spec_bgra, u, v)
    v_dtype = np.dtype(
        [
            ("pos", "<f4", 3),
            ("norm", "<f4", 3),
            ("col", "<u4"),
            ("spec", "<u4"),
            ("uv", "<f4", 2),
        ]
    )
    verts = np.frombuffer(blob, dtype=v_dtype, count=n_verts, offset=p_vpool)

    # Build hierarchical node tree matching CDXEngine traversal
    tree_nodes = [
        {
            "name": "root",
            "matrix": None,
            "extras": {},
            "children": [],
            "groups": {},  # (tex_slot, tex_id, alpha, chroma) -> [uint32 tri arrays]
        }
    ]
    stack = [0]

    nodes_off = tex_off + 4 * n_tex
    pos = nodes_off
    guard = 0
    max_guard = n_nodes + 128

    while pos + 12 <= len(blob) and guard < max_guard:
        guard += 1
        node_size, node_id, node_type = struct.unpack_from("<III", blob, pos)
        if node_type == DX_MODELEND or node_size == 0:
            break

        if node_type == DX_DOF and pos + 132 <= len(blob):
            dof_total_sz, dof_type, dof_num = struct.unpack_from("<IIi", blob, pos + 12)
            dmin, dmax, dmult, dfuture = struct.unpack_from("<4f", blob, pos + 24)
            dflags, = struct.unpack_from("<i", blob, pos + 40)
            sx, sy, sz_s = struct.unpack_from("<3f", blob, pos + 44)
            rot_m = np.frombuffer(blob, dtype="<f4", count=16, offset=pos + 56).copy()
            tx, ty, tz = struct.unpack_from("<3f", blob, pos + 120)

            new_node = {
                "name": f"dof_{dof_type}_{dof_num}_{node_id}",
                "matrix": None,
                "extras": {},
                "children": [],
                "groups": {},
            }

            if dof_type in (DOF_ROTATE, DOF_XROTATE):
                # CDXEngine::DOF computes R = RotX(angle) * DOF.rotation * Translation(DOF.translation)
                # Static base matrix = DOF.rotation * Translation(DOF.translation)
                t_mat = make_translation_row(tx, ty, tz)
                base_mat = mat4_mul_row(rot_m, t_mat)
                new_node["matrix"] = [float(x) for x in base_mat]
                new_node["extras"] = {
                    "ffDof": int(dof_num),
                    "ffDofKind": int(dof_type),
                    "ffDofAxis": [1.0, 0.0, 0.0],
                    "ffDofFlags": int(dflags),
                    "ffDofMin": float(dmin),
                    "ffDofMax": float(dmax),
                    "ffDofMult": float(dmult),
                }
            elif dof_type == DOF_TRANSLATE:
                new_node["extras"] = {
                    "ffDof": int(dof_num),
                    "ffDofKind": int(DOF_TRANSLATE),
                    "ffDofFlags": int(dflags),
                    "ffDofMin": float(dmin),
                    "ffDofMax": float(dmax),
                    "ffDofMult": float(dmult),
                    "ffDofTrans": [float(tx), float(ty), float(tz)],
                }
            elif dof_type == DOF_SCALE:
                t_mat = make_translation_row(tx, ty, tz)
                new_node["matrix"] = [float(x) for x in t_mat]
                new_node["extras"] = {
                    "ffDof": int(dof_num),
                    "ffDofKind": int(DOF_SCALE),
                    "ffDofFlags": int(dflags),
                    "ffDofMin": float(dmin),
                    "ffDofMax": float(dmax),
                    "ffDofMult": float(dmult),
                    "ffDofScale": [float(sx), float(sy), float(sz_s)],
                }
            elif dof_type in (DOF_SWITCH, DOF_XSWITCH):
                branch = int(dflags)
                mask = (1 << branch) if (0 <= branch < 32) else 1
                new_node["name"] = f"sw_{dof_num}_b{branch}_{node_id}"
                new_node["extras"] = {
                    "ffSwitch": int(dof_num),
                    "ffSwitchMask": int(mask),
                    "ffSwitchInvert": bool(dof_type == DOF_XSWITCH),
                }

            new_idx = len(tree_nodes)
            tree_nodes.append(new_node)
            tree_nodes[stack[-1]]["children"].append(new_idx)
            stack.append(new_idx)

        elif node_type == DX_ENDDOF:
            if len(stack) > 1:
                stack.pop()

        elif node_type == DX_SLOT and pos + 80 <= len(blob):
            # DxSlotType: h(12), SlotNr(4), rotation(64)
            slot_nr, = struct.unpack_from("<I", blob, pos + 12)
            slot_rot = np.frombuffer(blob, dtype="<f4", count=16, offset=pos + 16).copy()
            slot_node = {
                "name": f"slot_{slot_nr}_{node_id}",
                "matrix": [float(x) for x in slot_rot],
                "extras": {"ffSlot": int(slot_nr)},
                "children": [],
                "groups": {},
            }
            slot_idx = len(tree_nodes)
            tree_nodes.append(slot_node)
            tree_nodes[stack[-1]]["children"].append(slot_idx)

        elif node_type == DX_SURFACE:
            # DxSurfaceType (56 bytes header before uint16 indices)
            flags_w, vcount, stride, prim_type, zbias, spec_idx, t0, t1, sw_num, sw_mask, def_spec = struct.unpack_from(
                "<IIIIIfIIIII", blob, pos + 12
            )
            # DXFlagsType bit layout (dxdefines.h):
            #   bit 0 (0x01): Alpha
            #   bit 1 (0x02): Lite
            #   bit 2 (0x04): ChromaKey
            #   bit 3 (0x08): VColor
            #   bit 4 (0x10): Texture
            #   bit 5 (0x20): SwEmissive
            is_alpha = bool(flags_w & 0x01)
            is_chroma = bool(flags_w & 0x04)
            has_tex = bool(flags_w & 0x10)

            idx_off = pos + 56
            if vcount > 0 and idx_off + vcount * 2 <= pos + node_size:
                raw_idx = np.frombuffer(blob, dtype="<u2", count=vcount, offset=idx_off).astype(np.uint32)
                tris = None
                if prim_type == D3DPT_TRIANGLELIST and vcount >= 3:
                    tris = raw_idx[: (vcount // 3) * 3]
                elif prim_type == D3DPT_TRIANGLESTRIP and vcount >= 3:
                    out_t = []
                    for k in range(vcount - 2):
                        if k % 2 == 0:
                            out_t.extend([raw_idx[k], raw_idx[k + 1], raw_idx[k + 2]])
                        else:
                            out_t.extend([raw_idx[k + 1], raw_idx[k], raw_idx[k + 2]])
                    tris = np.array(out_t, dtype=np.uint32)
                elif prim_type == D3DPT_TRIANGLEFAN and vcount >= 3:
                    out_t = []
                    for k in range(1, vcount - 1):
                        out_t.extend([raw_idx[0], raw_idx[k], raw_idx[k + 1]])
                    tris = np.array(out_t, dtype=np.uint32)

                if tris is not None and len(tris) > 0:
                    tex_slot = int(t0) if (has_tex and t0 != 0xFFFFFFFF and t0 < n_tex_per_bank) else -1
                    tex_id = int(tex_ids[tex_slot]) if (0 <= tex_slot < len(tex_ids)) else -1
                    key = (tex_slot, tex_id, is_alpha, is_chroma)
                    tree_nodes[stack[-1]]["groups"].setdefault(key, []).append(tris)

        pos += node_size

    return lod_id, verts, tree_nodes


def pn_subdivide_node_mesh(pos_all, norm_all, uv_all, col_all, groups, crease_deg=45.0):
    """
    Watertight crease-preserving 1-to-4 Curved PN-Triangle subdivision for a node's surfaces.
    - Smooth edges (dihedral < crease_deg) curve along cubic Bezier PN-Triangle arcs,
      genuinely rounding faceted fuselages, radomes, intakes, and canopies.
    - Sharp crease edges (dihedral >= crease_deg) and boundary edges subdivide linearly,
      keeping wings, stabilizers, and panel seams razor-sharp and 100% crack-free.
    - UVs and vertex colors interpolate linearly across each triangle.
    """
    # Collect all triangles across groups of this node so shared edges across materials match
    group_keys = sorted(groups.keys())
    group_tri_lists = []
    all_tris_list = []
    for k in group_keys:
        t = np.concatenate(groups[k]).reshape(-1, 3)
        group_tri_lists.append(t)
        all_tris_list.append(t)
    all_tris = np.vstack(all_tris_list)
    n_tris = len(all_tris)
    if n_tris == 0:
        return None

    # Quantize 3D positions to weld coincident vertices for smooth normal & adjacency checks
    p0 = pos_all[all_tris[:, 0]]
    p1 = pos_all[all_tris[:, 1]]
    p2 = pos_all[all_tris[:, 2]]
    fn = np.cross(p1 - p0, p2 - p0)
    fl = np.linalg.norm(fn, axis=1, keepdims=True)
    fn_unit = fn / np.maximum(fl, 1e-8)

    # Spatial vertex hash (1e-4 ft tolerance) to find topological adjacency even across UV seams
    qpos = np.round(pos_all * 10000.0).astype(np.int64)
    used_v = np.unique(all_tris)
    pos_key_to_id = {}
    v_to_pid = {}
    for vi in used_v:
        key = (int(qpos[vi, 0]), int(qpos[vi, 1]), int(qpos[vi, 2]))
        pid = pos_key_to_id.get(key)
        if pid is None:
            pid = len(pos_key_to_id)
            pos_key_to_id[key] = pid
        v_to_pid[int(vi)] = pid

    n_pids = len(pos_key_to_id)
    # Accumulate area-weighted smooth normal per welded 3D position
    pid_norm = np.zeros((n_pids, 3), dtype=np.float32)
    tri_pids = np.empty((n_tris, 3), dtype=np.int32)
    for ti in range(n_tris):
        a = v_to_pid[int(all_tris[ti, 0])]
        b = v_to_pid[int(all_tris[ti, 1])]
        c = v_to_pid[int(all_tris[ti, 2])]
        tri_pids[ti] = (a, b, c)
        pid_norm[a] += fn[ti]
        pid_norm[b] += fn[ti]
        pid_norm[c] += fn[ti]
    pl = np.linalg.norm(pid_norm, axis=1, keepdims=True)
    valid = pl[:, 0] > 1e-8
    pid_norm[valid] /= pl[valid]

    # Classify each topological undirected edge (pid_a, pid_b) as smooth or crease
    cos_thresh = math.cos(math.radians(crease_deg))
    edge_faces = {}
    for ti in range(n_tris):
        a, b, c = int(tri_pids[ti, 0]), int(tri_pids[ti, 1]), int(tri_pids[ti, 2])
        for u, v in ((a, b), (b, c), (c, a)):
            ek = (u, v) if u < v else (v, u)
            edge_faces.setdefault(ek, []).append(ti)

    smooth_edges = set()
    for ek, flist in edge_faces.items():
        if len(flist) == 2:
            d = float(np.dot(fn_unit[flist[0]], fn_unit[flist[1]]))
            if d >= cos_thresh:
                smooth_edges.add(ek)

    # Remap used vertices to compact local buffer, then add 1 midpoint per unique (vA, vB) edge
    old_to_new = {}
    out_pos = []
    out_norm = []
    out_uv = []
    out_col = []

    for vi in used_v:
        vi_int = int(vi)
        old_to_new[vi_int] = len(out_pos)
        out_pos.append(pos_all[vi_int])
        out_norm.append(norm_all[vi_int])
        out_uv.append(uv_all[vi_int])
        out_col.append(col_all[vi_int])

    edge_mid_cache = {}

    def get_midpoint(va_old, vb_old):
        ek_v = (va_old, vb_old) if va_old < vb_old else (vb_old, va_old)
        mid = edge_mid_cache.get(ek_v)
        if mid is not None:
            return mid

        pA = pos_all[va_old]
        pB = pos_all[vb_old]
        pa_id = v_to_pid[va_old]
        pb_id = v_to_pid[vb_old]
        ek_p = (pa_id, pb_id) if pa_id < pb_id else (pb_id, pa_id)

        if ek_p in smooth_edges:
            nA = pid_norm[pa_id]
            nB = pid_norm[pb_id]
            # Cubic PN-Triangle Bezier midpoint: strictly symmetric in (A, B) -> watertight!
            b210 = (2.0 * pA + pB - float(np.dot(pB - pA, nA)) * nA) / 3.0
            b120 = (2.0 * pB + pA - float(np.dot(pA - pB, nB)) * nB) / 3.0
            pm = 0.125 * pA + 0.375 * b210 + 0.375 * b120 + 0.125 * pB
            # Clamp displacement to <= 20% of edge length to guard against degenerate thin tris
            lin_m = 0.5 * (pA + pB)
            edge_len = float(np.linalg.norm(pB - pA))
            disp = pm - lin_m
            disp_len = float(np.linalg.norm(disp))
            if edge_len > 1e-6 and disp_len > 0.2 * edge_len:
                pm = lin_m + disp * (0.2 * edge_len / disp_len)
        else:
            pm = 0.5 * (pA + pB)

        nm = norm_all[va_old] + norm_all[vb_old]
        nl = float(np.linalg.norm(nm))
        if nl > 1e-6:
            nm = nm / nl
        else:
            nm = norm_all[va_old]

        uvm = 0.5 * (uv_all[va_old] + uv_all[vb_old])
        colm = 0.5 * (col_all[va_old] + col_all[vb_old])

        mid = len(out_pos)
        out_pos.append(pm.astype(np.float32))
        out_norm.append(nm.astype(np.float32))
        out_uv.append(uvm.astype(np.float32))
        out_col.append(colm.astype(np.float32))
        edge_mid_cache[ek_v] = mid
        return mid

    new_groups = {}
    for k, tris in zip(group_keys, group_tri_lists):
        sub_idx = np.empty((len(tris) * 4, 3), dtype=np.uint32)
        for i, (v0, v1, v2) in enumerate(tris):
            v0i, v1i, v2i = int(v0), int(v1), int(v2)
            a = old_to_new[v0i]
            b = old_to_new[v1i]
            c = old_to_new[v2i]
            m01 = get_midpoint(v0i, v1i)
            m12 = get_midpoint(v1i, v2i)
            m20 = get_midpoint(v2i, v0i)
            base = i * 4
            sub_idx[base + 0] = (a, m01, m20)
            sub_idx[base + 1] = (m01, b, m12)
            sub_idx[base + 2] = (m20, m12, c)
            sub_idx[base + 3] = (m01, m12, m20)
        new_groups[k] = sub_idx.reshape(-1)

    return (
        np.asarray(out_pos, dtype=np.float32),
        np.asarray(out_norm, dtype=np.float32),
        np.asarray(out_uv, dtype=np.float32),
        np.asarray(out_col, dtype=np.float32),
        new_groups,
    )


def write_glb(out_path, verts, tree_nodes, subdivide=0, crease_deg=45.0):
    pos_all = np.ascontiguousarray(verts["pos"], dtype=np.float32)
    norm_all = np.ascontiguousarray(verts["norm"], dtype=np.float32)
    uv_all = np.ascontiguousarray(verts["uv"], dtype=np.float32)

    # Unpack BGRA uint32 -> RGBA float32 [0..1]
    c = verts["col"]
    col_all = np.empty((len(verts), 4), dtype=np.float32)
    col_all[:, 0] = ((c >> 16) & 0xFF) / 255.0
    col_all[:, 1] = ((c >> 8) & 0xFF) / 255.0
    col_all[:, 2] = (c & 0xFF) / 255.0
    col_all[:, 3] = ((c >> 24) & 0xFF) / 255.0

    bin_chunks = []
    buffer_views = []
    accessors = []
    materials = []
    mat_map = {}

    def add_buffer_view(raw_bytes, target=None):
        cur_len = sum(len(x) for x in bin_chunks)
        pad = (4 - (cur_len % 4)) % 4
        if pad:
            bin_chunks.append(b"\x00" * pad)
            cur_len += pad
        bv = {"buffer": 0, "byteOffset": cur_len, "byteLength": len(raw_bytes)}
        if target is not None:
            bv["target"] = target
        bin_chunks.append(raw_bytes)
        idx = len(buffer_views)
        buffer_views.append(bv)
        return idx

    def add_accessor(bv_idx, comp_type, count, acc_type, vmin=None, vmax=None):
        acc = {
            "bufferView": bv_idx,
            "componentType": comp_type,
            "count": int(count),
            "type": acc_type,
        }
        if vmin is not None:
            acc["min"] = [float(x) for x in vmin]
        if vmax is not None:
            acc["max"] = [float(x) for x in vmax]
        idx = len(accessors)
        accessors.append(acc)
        return idx

    def get_material(key):
        idx = mat_map.get(key)
        if idx is not None:
            return idx
        tex_slot, tex_id, is_alpha, is_chroma = key
        mat = {
            "name": f"ff_tex_{tex_id}_slot_{tex_slot}",
            "pbrMetallicRoughness": {
                "baseColorFactor": [1.0, 1.0, 1.0, 1.0],
                "metallicFactor": 0.0,
                "roughnessFactor": 0.85,
            },
            "extras": {
                "ffTextureSlot": tex_slot,
                "ffTextureId": tex_id,
                "ffEmissive": False,
            },
        }
        if is_alpha:
            mat["alphaMode"] = "BLEND"
        elif is_chroma:
            mat["alphaMode"] = "MASK"
            mat["alphaCutoff"] = 0.5
        idx = len(materials)
        materials.append(mat)
        mat_map[key] = idx
        return idx

    # If not subdividing, share one vertex buffer across all nodes
    shared_accs = None
    if subdivide <= 0:
        bv_pos = add_buffer_view(pos_all.tobytes(), target=34962)
        bv_nrm = add_buffer_view(norm_all.tobytes(), target=34962)
        bv_uv = add_buffer_view(uv_all.tobytes(), target=34962)
        bv_col = add_buffer_view(col_all.tobytes(), target=34962)
        shared_accs = (
            add_accessor(bv_pos, 5126, len(pos_all), "VEC3", pos_all.min(axis=0), pos_all.max(axis=0)),
            add_accessor(bv_nrm, 5126, len(norm_all), "VEC3"),
            add_accessor(bv_uv, 5126, len(uv_all), "VEC2"),
            add_accessor(bv_col, 5126, len(col_all), "VEC4"),
        )

    gltf_nodes = []
    gltf_meshes = []
    total_verts_out = len(pos_all) if subdivide <= 0 else 0
    total_tris_out = 0

    for tn in tree_nodes:
        gnode = {"name": tn["name"]}
        if tn["matrix"] is not None:
            gnode["matrix"] = tn["matrix"]
        if tn["children"]:
            gnode["children"] = tn["children"]
        if tn["extras"]:
            gnode["extras"] = tn["extras"]

        if tn["groups"]:
            prims = []
            if subdivide > 0:
                cur_p, cur_n, cur_u, cur_c = pos_all, norm_all, uv_all, col_all
                cur_g = tn["groups"]
                for _ in range(subdivide):
                    res = pn_subdivide_node_mesh(cur_p, cur_n, cur_u, cur_c, cur_g, crease_deg=crease_deg)
                    if res is None:
                        break
                    cur_p, cur_n, cur_u, cur_c, flat_g = res
                    cur_g = {k: [v] for k, v in flat_g.items()}

                total_verts_out += len(cur_p)
                bv_p = add_buffer_view(np.ascontiguousarray(cur_p, dtype=np.float32).tobytes(), target=34962)
                bv_n = add_buffer_view(np.ascontiguousarray(cur_n, dtype=np.float32).tobytes(), target=34962)
                bv_u = add_buffer_view(np.ascontiguousarray(cur_u, dtype=np.float32).tobytes(), target=34962)
                bv_c = add_buffer_view(np.ascontiguousarray(cur_c, dtype=np.float32).tobytes(), target=34962)
                ap = add_accessor(bv_p, 5126, len(cur_p), "VEC3", cur_p.min(axis=0), cur_p.max(axis=0))
                an = add_accessor(bv_n, 5126, len(cur_n), "VEC3")
                au = add_accessor(bv_u, 5126, len(cur_u), "VEC2")
                ac = add_accessor(bv_c, 5126, len(cur_c), "VEC4")

                for key in sorted(cur_g.keys()):
                    idx_arr = np.ascontiguousarray(np.concatenate(cur_g[key]), dtype=np.uint32)
                    total_tris_out += len(idx_arr) // 3
                    bv_i = add_buffer_view(idx_arr.tobytes(), target=34963)
                    ai = add_accessor(bv_i, 5125, len(idx_arr), "SCALAR")
                    prims.append(
                        {
                            "attributes": {"POSITION": ap, "NORMAL": an, "TEXCOORD_0": au, "COLOR_0": ac},
                            "indices": ai,
                            "material": get_material(key),
                            "mode": 4,
                        }
                    )
            else:
                ap, an, au, ac = shared_accs
                for key in sorted(tn["groups"].keys()):
                    idx_arr = np.ascontiguousarray(np.concatenate(tn["groups"][key]), dtype=np.uint32)
                    total_tris_out += len(idx_arr) // 3
                    bv_i = add_buffer_view(idx_arr.tobytes(), target=34963)
                    ai = add_accessor(bv_i, 5125, len(idx_arr), "SCALAR")
                    prims.append(
                        {
                            "attributes": {"POSITION": ap, "NORMAL": an, "TEXCOORD_0": au, "COLOR_0": ac},
                            "indices": ai,
                            "material": get_material(key),
                            "mode": 4,
                        }
                    )

            if prims:
                mesh_idx = len(gltf_meshes)
                gltf_meshes.append({"name": tn["name"] + "_mesh", "primitives": prims})
                gnode["mesh"] = mesh_idx

        gltf_nodes.append(gnode)

    bin_bytes = b"".join(bin_chunks)
    bin_pad = (4 - (len(bin_bytes) % 4)) % 4
    bin_bytes += b"\x00" * bin_pad

    gltf = {
        "asset": {"version": "2.0", "generator": "FreeFalcon export_dxm_to_glb.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": gltf_nodes,
        "meshes": gltf_meshes,
        "materials": materials,
        "accessors": accessors,
        "bufferViews": buffer_views,
        "buffers": [{"byteLength": len(bin_bytes)}],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_pad = (4 - (len(json_bytes) % 4)) % 4
    json_bytes += b" " * json_pad

    total_len = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total_len))
        f.write(struct.pack("<II", len(json_bytes), 0x4E4F534A))
        f.write(json_bytes)
        f.write(struct.pack("<II", len(bin_bytes), 0x004E4942))
        f.write(bin_bytes)

    return total_verts_out, total_tris_out, len(gltf_nodes)


def main():
    ap = argparse.ArgumentParser(description="Export FreeFalcon KoreaObj.Dxl models to glTF 2.0 (.glb)")
    ap.add_argument("--game-dir", default=r"C:\FreeFalcon6", help="FreeFalcon 6 root directory")
    ap.add_argument("--parents", default="", help="Comma-separated parent IDs to export (e.g. 5,2402)")
    ap.add_argument("--lods", default="", help="Comma-separated LOD IDs to export")
    ap.add_argument("--list", default="", help="Search parent/LOD names containing substring")
    ap.add_argument("--out-dir", default="", help="Output dir (default: <GameDir>/terrdata/objects/models)")
    ap.add_argument("--subdivide", type=int, default=0, help="Curved PN-Triangle subdivision passes (0=exact, 1=4x tris)")
    ap.add_argument("--crease-deg", type=float, default=45.0, help="Crease angle threshold in degrees for PN subdivision")
    args = ap.parse_args()

    obj_dir = os.path.join(args.game_dir, "terrdata", "objects")
    dxl_path = os.path.join(obj_dir, "KoreaObj.Dxl")
    out_dir = args.out_dir or os.path.join(obj_dir, "models")

    lods, parent_lods = read_dxh(obj_dir)

    if args.list:
        q = args.list.upper()
        for pid, (rec, pl) in sorted(parent_lods.items()):
            for name, lid, max_r in pl:
                if q in name.upper():
                    print(f"parent={pid:4d}  lod={lid:5d}  texSets={rec[9]}  name={name}")
        return

    if args.parents:
        for tok in args.parents.split(","):
            if not tok.strip():
                continue
            pid = int(tok.strip())
            if pid not in parent_lods:
                print(f"Parent {pid} not found", file=sys.stderr)
                continue
            rec, pl = parent_lods[pid]
            name, lid, _ = pl[0]
            off, sz = lods[lid]
            _, verts, tree_nodes = parse_dxm_lod(dxl_path, off, sz, n_tex_sets=rec[9])
            out_path = os.path.join(out_dir, f"parent_{pid}.glb")
            nv, nt, nn = write_glb(out_path, verts, tree_nodes, subdivide=args.subdivide, crease_deg=args.crease_deg)
            print(f"Exported parent {pid} (LOD {lid} {name}): {nv} verts, {nt} tris, {nn} nodes -> {out_path}")

    if args.lods:
        for tok in args.lods.split(","):
            if not tok.strip():
                continue
            lid = int(tok.strip())
            off, sz = lods[lid]
            _, verts, tree_nodes = parse_dxm_lod(dxl_path, off, sz)
            out_path = os.path.join(out_dir, f"lod_{lid}.glb")
            nv, nt, nn = write_glb(out_path, verts, tree_nodes, subdivide=args.subdivide, crease_deg=args.crease_deg)
            print(f"Exported LOD {lid}: {nv} verts, {nt} tris, {nn} nodes -> {out_path}")


if __name__ == "__main__":
    main()
