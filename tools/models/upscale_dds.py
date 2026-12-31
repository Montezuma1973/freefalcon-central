#!/usr/bin/env python3
"""
FreeFalcon BSD 2-Clause License
Non-destructive HD DDS texture upscaler and tangent-space normal-map generator.

Reads original DXT1/DXT3/DXT5 textures from <GameDir>/terrdata/objects/KoreaOBJ/
and writes upscaled textures (<id>.dds) + tangent-space normal maps (<id>_n.dds)
into <GameDir>/terrdata/objects/KoreaOBJ_HD/. Original files are NEVER modified.

Requires only Python 3 + numpy + scipy (zero GPL / third-party binary deps).
"""

import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import os
import struct
import sys
import time
import numpy as np
from scipy import ndimage


# ---------------------------------------------------------------------------
# Fast vectorized DXT1 / DXT3 / DXT5 decoder (numpy)
# ---------------------------------------------------------------------------
def _unpack_rgb565(c16):
    r = ((c16 >> 11) & 0x1F).astype(np.uint16)
    g = ((c16 >> 5) & 0x3F).astype(np.uint16)
    b = (c16 & 0x1F).astype(np.uint16)
    r = ((r << 3) | (r >> 2)).astype(np.uint8)
    g = ((g << 2) | (g >> 4)).astype(np.uint8)
    b = ((b << 3) | (b >> 2)).astype(np.uint8)
    return np.stack([r, g, b], axis=-1)


def decode_dxt_blocks(data, w, h, fourcc):
    bw, bh = max(1, w // 4), max(1, h // 4)
    n_blocks = bw * bh
    if fourcc == b"DXT1":
        raw = np.frombuffer(data[: n_blocks * 8], dtype=np.uint8).reshape(bh, bw, 8)
        c0 = raw[:, :, 0].astype(np.uint16) | (raw[:, :, 1].astype(np.uint16) << 8)
        c1 = raw[:, :, 2].astype(np.uint16) | (raw[:, :, 3].astype(np.uint16) << 8)
        bits = (
            raw[:, :, 4].astype(np.uint32)
            | (raw[:, :, 5].astype(np.uint32) << 8)
            | (raw[:, :, 6].astype(np.uint32) << 16)
            | (raw[:, :, 7].astype(np.uint32) << 24)
        )
        rgb0 = _unpack_rgb565(c0).astype(np.uint16)
        rgb1 = _unpack_rgb565(c1).astype(np.uint16)
        gt = (c0 > c1)[..., None]

        rgb2 = np.where(gt, (2 * rgb0 + rgb1 + 1) // 3, (rgb0 + rgb1) // 2)
        rgb3 = np.where(gt, (rgb0 + 2 * rgb1 + 1) // 3, 0)

        a0 = np.full((bh, bw, 1), 255, dtype=np.uint16)
        a3 = np.where(gt, 255, 0).astype(np.uint16)

        pal = np.stack(
            [
                np.concatenate([rgb0, a0], axis=-1),
                np.concatenate([rgb1, a0], axis=-1),
                np.concatenate([rgb2, a0], axis=-1),
                np.concatenate([rgb3, a3], axis=-1),
            ],
            axis=2,
        ).astype(np.uint8)  # (bh, bw, 4, 4)

        shifts = np.arange(0, 32, 2, dtype=np.uint32)
        idx = ((bits[..., None] >> shifts) & 0x3).reshape(bh, bw, 4, 4)
        # Gather: pal[y, x, idx[y, x, py, px]]
        yy = np.arange(bh)[:, None, None, None]
        xx = np.arange(bw)[None, :, None, None]
        out = pal[yy, xx, idx]  # (bh, bw, 4, 4, 4)
        return out.transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w]

    elif fourcc in (b"DXT3", b"DXT5"):
        raw = np.frombuffer(data[: n_blocks * 16], dtype=np.uint8).reshape(bh, bw, 16)
        # Color half (bytes 8..15)
        c0 = raw[:, :, 8].astype(np.uint16) | (raw[:, :, 9].astype(np.uint16) << 8)
        c1 = raw[:, :, 10].astype(np.uint16) | (raw[:, :, 11].astype(np.uint16) << 8)
        bits = (
            raw[:, :, 12].astype(np.uint32)
            | (raw[:, :, 13].astype(np.uint32) << 8)
            | (raw[:, :, 14].astype(np.uint32) << 16)
            | (raw[:, :, 15].astype(np.uint32) << 24)
        )
        rgb0 = _unpack_rgb565(c0).astype(np.uint16)
        rgb1 = _unpack_rgb565(c1).astype(np.uint16)
        rgb2 = (2 * rgb0 + rgb1 + 1) // 3
        rgb3 = (rgb0 + 2 * rgb1 + 1) // 3
        pal = np.stack([rgb0, rgb1, rgb2, rgb3], axis=2).astype(np.uint8)

        shifts = np.arange(0, 32, 2, dtype=np.uint32)
        idx = ((bits[..., None] >> shifts) & 0x3).reshape(bh, bw, 4, 4)
        yy = np.arange(bh)[:, None, None, None]
        xx = np.arange(bw)[None, :, None, None]
        rgb = pal[yy, xx, idx]  # (bh, bw, 4, 4, 3)

        if fourcc == b"DXT3":
            ab = raw[:, :, :8].reshape(bh, bw, 4, 2)
            a_lo = (ab & 0x0F) * 17
            a_hi = ((ab >> 4) & 0x0F) * 17
            alpha = np.stack([a_lo, a_hi], axis=-1).reshape(bh, bw, 4, 4)
        else:
            a0 = raw[:, :, 0].astype(np.uint16)
            a1 = raw[:, :, 1].astype(np.uint16)
            abits = (
                raw[:, :, 2].astype(np.uint64)
                | (raw[:, :, 3].astype(np.uint64) << 8)
                | (raw[:, :, 4].astype(np.uint64) << 16)
                | (raw[:, :, 5].astype(np.uint64) << 24)
                | (raw[:, :, 6].astype(np.uint64) << 32)
                | (raw[:, :, 7].astype(np.uint64) << 40)
            )
            gt = a0 > a1
            apal = np.zeros((bh, bw, 8), dtype=np.uint16)
            apal[:, :, 0] = a0
            apal[:, :, 1] = a1
            for k in range(2, 8):
                if k < 6:
                    apal[:, :, k] = np.where(
                        gt,
                        ((8 - k) * a0 + (k - 1) * a1 + 3) // 7,
                        ((6 - k) * a0 + (k - 1) * a1 + 2) // 5,
                    )
                elif k == 6:
                    apal[:, :, k] = np.where(gt, (2 * a0 + 5 * a1 + 3) // 7, 0)
                else:
                    apal[:, :, k] = np.where(gt, (a0 + 6 * a1 + 3) // 7, 255)
            ashifts = np.arange(0, 48, 3, dtype=np.uint64)
            aidx = ((abits[..., None] >> ashifts) & 0x7).reshape(bh, bw, 4, 4)
            alpha = apal[yy, xx, aidx].astype(np.uint8)

        out = np.concatenate([rgb, alpha[..., None]], axis=-1)
        return out.transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w]

    raise ValueError(f"Unsupported DDS FourCC: {fourcc!r}")


def read_dds(path):
    with open(path, "rb") as f:
        hdr = f.read(128)
        if len(hdr) < 128 or hdr[:4] != b"DDS ":
            raise ValueError(f"Not a DDS file: {path}")
        h, w = struct.unpack_from("<II", hdr, 12)
        fourcc = hdr[84:88]
        data = f.read()
    rgba = decode_dxt_blocks(data, w, h, fourcc)
    return rgba, fourcc


# ---------------------------------------------------------------------------
# Fast vectorized DXT1 / DXT5 encoder (numpy)
# ---------------------------------------------------------------------------
def _pack_rgb565(rgb):
    r = (rgb[..., 0].astype(np.uint16) >> 3) & 0x1F
    g = (rgb[..., 1].astype(np.uint16) >> 2) & 0x3F
    b = (rgb[..., 2].astype(np.uint16) >> 3) & 0x1F
    return (r << 11) | (g << 5) | b


def _encode_color_blocks(blocks_rgb, force_opaque=True):
    """blocks_rgb: (bh, bw, 16, 3) uint8 -> (bh, bw, 8) uint8 DXT color block."""
    bh, bw = blocks_rgb.shape[:2]
    # Use inset bounding box (1/16 inset) for sharper perceptual endpoints
    cmin = blocks_rgb.min(axis=2).astype(np.int32)
    cmax = blocks_rgb.max(axis=2).astype(np.int32)
    inset = (cmax - cmin) >> 4
    cmin = np.clip(cmin + inset, 0, 255).astype(np.uint8)
    cmax = np.clip(cmax - inset, 0, 255).astype(np.uint8)

    # Diagonal selection using luminance correlation (captures inverted R/B or G/B ramps)
    c0_16 = _pack_rgb565(cmax)
    c1_16 = _pack_rgb565(cmin)

    if force_opaque:
        # Ensure c0 >= c1 (4-color opaque mode); if equal, keep c0 == c1
        swap = c0_16 < c1_16
        c0_16, c1_16 = np.where(swap, c1_16, c0_16), np.where(swap, c0_16, c1_16)
        same = c0_16 == c1_16
        # Avoid accidentally triggering 1-bit alpha mode on flat blocks (idx 3 = transparent)
        # by keeping idx 0 on flat blocks (always opaque).

    rgb0 = _unpack_rgb565(c0_16).astype(np.int32)
    rgb1 = _unpack_rgb565(c1_16).astype(np.int32)
    rgb2 = (2 * rgb0 + rgb1 + 1) // 3
    rgb3 = (rgb0 + 2 * rgb1 + 1) // 3
    pal = np.stack([rgb0, rgb1, rgb2, rgb3], axis=2)  # (bh, bw, 4, 3)

    # Nearest palette color per pixel (weighted perceptual RGB distance: 2, 4, 1)
    diff = blocks_rgb.astype(np.int32)[:, :, :, None, :] - pal[:, :, None, :, :]
    dist = 2 * diff[..., 0] ** 2 + 4 * diff[..., 1] ** 2 + diff[..., 2] ** 2
    idx = np.argmin(dist, axis=-1).astype(np.uint32)  # (bh, bw, 16)
    if force_opaque:
        idx = np.where((c0_16 == c1_16)[..., None], np.uint32(0), idx).astype(np.uint32)

    shifts = np.arange(0, 32, 2, dtype=np.uint32)
    packed_bits = np.bitwise_or.reduce(idx << shifts, axis=-1)  # (bh, bw)

    out = np.empty((bh, bw, 8), dtype=np.uint8)
    out[:, :, 0] = (c0_16 & 0xFF).astype(np.uint8)
    out[:, :, 1] = ((c0_16 >> 8) & 0xFF).astype(np.uint8)
    out[:, :, 2] = (c1_16 & 0xFF).astype(np.uint8)
    out[:, :, 3] = ((c1_16 >> 8) & 0xFF).astype(np.uint8)
    out[:, :, 4] = (packed_bits & 0xFF).astype(np.uint8)
    out[:, :, 5] = ((packed_bits >> 8) & 0xFF).astype(np.uint8)
    out[:, :, 6] = ((packed_bits >> 16) & 0xFF).astype(np.uint8)
    out[:, :, 7] = ((packed_bits >> 24) & 0xFF).astype(np.uint8)
    return out


def _encode_dxt1_alpha(blocks_rgba):
    """DXT1 with 1-bit punch-through alpha for blocks that actually have transparent pixels."""
    bh, bw = blocks_rgba.shape[:2]
    alpha = blocks_rgba[:, :, :, 3]
    has_trans = (alpha < 128).any(axis=-1)

    out = _encode_color_blocks(blocks_rgba[:, :, :, :3], force_opaque=True)
    if not has_trans.any():
        return out

    # Re-encode only blocks with transparent pixels in 3-color + transparent mode (c0 <= c1)
    ty, tx = np.where(has_trans)
    sub = blocks_rgba[ty, tx]  # (N, 16, 4)
    op = sub[:, :, 3] >= 128
    rgb = sub[:, :, :3]
    # Compute min/max over opaque pixels only
    rgb_for_min = np.where(op[..., None], rgb, 255)
    rgb_for_max = np.where(op[..., None], rgb, 0)
    cmin = rgb_for_min.min(axis=1)
    cmax = rgb_for_max.max(axis=1)
    any_op = op.any(axis=1)
    cmin = np.where(any_op[:, None], cmin, 0)
    cmax = np.where(any_op[:, None], cmax, 0)

    c0_16 = _pack_rgb565(cmin)
    c1_16 = _pack_rgb565(cmax)
    swap = c0_16 > c1_16
    c0_16, c1_16 = np.where(swap, c1_16, c0_16), np.where(swap, c0_16, c1_16)

    rgb0 = _unpack_rgb565(c0_16).astype(np.int32)
    rgb1 = _unpack_rgb565(c1_16).astype(np.int32)
    rgb2 = (rgb0 + rgb1) // 2
    pal = np.stack([rgb0, rgb1, rgb2], axis=1)  # (N, 3, 3)

    diff = rgb.astype(np.int32)[:, :, None, :] - pal[:, None, :, :]
    dist = 2 * diff[..., 0] ** 2 + 4 * diff[..., 1] ** 2 + diff[..., 2] ** 2
    idx = np.argmin(dist, axis=-1).astype(np.uint32)
    idx = np.where(op, idx, np.uint32(3)).astype(np.uint32)

    shifts = np.arange(0, 32, 2, dtype=np.uint32)
    bits = np.bitwise_or.reduce(idx << shifts, axis=-1)

    blk = np.empty((len(ty), 8), dtype=np.uint8)
    blk[:, 0] = (c0_16 & 0xFF).astype(np.uint8)
    blk[:, 1] = ((c0_16 >> 8) & 0xFF).astype(np.uint8)
    blk[:, 2] = (c1_16 & 0xFF).astype(np.uint8)
    blk[:, 3] = ((c1_16 >> 8) & 0xFF).astype(np.uint8)
    blk[:, 4] = (bits & 0xFF).astype(np.uint8)
    blk[:, 5] = ((bits >> 8) & 0xFF).astype(np.uint8)
    blk[:, 6] = ((bits >> 16) & 0xFF).astype(np.uint8)
    blk[:, 7] = ((bits >> 24) & 0xFF).astype(np.uint8)
    out[ty, tx] = blk
    return out


def _encode_dxt5_alpha(blocks_a):
    """blocks_a: (bh, bw, 16) uint8 -> (bh, bw, 8) uint8 DXT5 alpha block."""
    bh, bw = blocks_a.shape[:2]
    a0 = blocks_a.max(axis=-1).astype(np.int32)
    a1 = blocks_a.min(axis=-1).astype(np.int32)
    # 8-value interpolated mode requires a0 > a1
    same = a0 == a1
    a0_safe = np.where(same, np.minimum(a0 + 1, 255), a0)
    a1_safe = np.where(same & (a0 == 255), 254, a1)

    apal = np.empty((bh, bw, 8), dtype=np.int32)
    apal[:, :, 0] = a0_safe
    apal[:, :, 1] = a1_safe
    for k in range(2, 8):
        apal[:, :, k] = ((8 - k) * a0_safe + (k - 1) * a1_safe + 3) // 7

    diff = np.abs(blocks_a.astype(np.int32)[:, :, :, None] - apal[:, :, None, :])
    idx = np.argmin(diff, axis=-1).astype(np.uint64)
    idx = np.where(same[..., None], np.where((a0 == 255)[..., None], np.uint64(0), np.uint64(1)), idx).astype(np.uint64)

    shifts = np.arange(0, 48, 3, dtype=np.uint64)
    bits = np.bitwise_or.reduce(idx << shifts, axis=-1)

    out = np.empty((bh, bw, 8), dtype=np.uint8)
    out[:, :, 0] = a0_safe.astype(np.uint8)
    out[:, :, 1] = a1_safe.astype(np.uint8)
    for b in range(6):
        out[:, :, 2 + b] = ((bits >> (b * 8)) & 0xFF).astype(np.uint8)
    return out


def encode_dds(rgba, fourcc):
    h, w = rgba.shape[:2]
    # Pad to multiple of 4 if needed
    pw, ph = max(4, (w + 3) & ~3), max(4, (h + 3) & ~3)
    if pw != w or ph != h:
        padded = np.zeros((ph, pw, 4), dtype=np.uint8)
        padded[:h, :w] = rgba
        rgba = padded
    bh, bw = ph // 4, pw // 4
    blocks = rgba.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh, bw, 16, 4)

    if fourcc == b"DXT1":
        payload = _encode_dxt1_alpha(blocks).tobytes()
        lin_size = bw * bh * 8
    else:
        fourcc = b"DXT5"
        ab = _encode_dxt5_alpha(blocks[:, :, :, 3])
        cb = _encode_color_blocks(blocks[:, :, :, :3], force_opaque=True)
        payload = np.concatenate([ab, cb], axis=-1).tobytes()
        lin_size = bw * bh * 16

    # Standard 128-byte DDS header (DDSD_CAPS|HEIGHT|WIDTH|PIXELFORMAT|LINEARSIZE)
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000
    pf_flags = 0x4  # DDPF_FOURCC
    caps = 0x1000  # DDSCAPS_TEXTURE
    hdr = bytearray(128)
    hdr[0:4] = b"DDS "
    struct.pack_into("<IIIIIII", hdr, 4, 124, flags, h, w, lin_size, 0, 1)
    struct.pack_into("<II", hdr, 76, 32, pf_flags)
    hdr[84:88] = fourcc
    struct.pack_into("<I", hdr, 108, caps)
    return bytes(hdr) + payload


# ---------------------------------------------------------------------------
# Upscaling & tangent-space normal map synthesis
# ---------------------------------------------------------------------------
def upscale_rgba(rgba, scale=2, sharpen=0.55):
    if scale <= 1:
        return rgba
    f = rgba.astype(np.float32)
    # Upscale RGB with cubic spline + edge-preserving unsharp detail mask
    rgb = ndimage.zoom(f[:, :, :3], (scale, scale, 1), order=3, mode="nearest")
    if sharpen > 0.0:
        blur = ndimage.gaussian_filter(rgb, sigma=(1.1, 1.1, 0.0))
        rgb = rgb + sharpen * (rgb - blur)
    rgb = np.clip(rgb, 0.0, 255.0).astype(np.uint8)

    # Alpha: bilinear (avoid ringing halos on hard transparency cutouts)
    a = ndimage.zoom(f[:, :, 3], (scale, scale), order=1, mode="nearest")
    if np.all((rgba[:, :, 3] < 8) | (rgba[:, :, 3] > 247)):
        a = np.where(a >= 128.0, 255.0, 0.0)
    a = np.clip(a, 0.0, 255.0).astype(np.uint8)
    return np.concatenate([rgb, a[..., None]], axis=-1)


def generate_normal_map(rgba, strength=2.0):
    # Perceptual luminance height field
    f = rgba[:, :, :3].astype(np.float32) / 255.0
    lum = 0.299 * f[:, :, 0] + 0.587 * f[:, :, 1] + 0.114 * f[:, :, 2]
    # Mild pre-smooth suppresses DXT block artifacts before taking derivatives
    lum = ndimage.gaussian_filter(lum, sigma=0.75)
    gx = ndimage.sobel(lum, axis=1, mode="nearest") * (strength * 0.25)
    gy = ndimage.sobel(lum, axis=0, mode="nearest") * (strength * 0.25)

    nx = -gx
    ny = -gy
    nz = np.ones_like(lum)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    nx *= inv_len
    ny *= inv_len
    nz *= inv_len

    out = np.empty((rgba.shape[0], rgba.shape[1], 4), dtype=np.uint8)
    out[:, :, 0] = np.clip((nx * 0.5 + 0.5) * 255.0, 0, 255).astype(np.uint8)
    out[:, :, 1] = np.clip((ny * 0.5 + 0.5) * 255.0, 0, 255).astype(np.uint8)
    out[:, :, 2] = np.clip((nz * 0.5 + 0.5) * 255.0, 0, 255).astype(np.uint8)
    out[:, :, 3] = 255
    return out


# ---------------------------------------------------------------------------
# KoreaObj.Dxh / KoreaObj.Dxl texture-ID discovery
# ---------------------------------------------------------------------------
def collect_texture_ids(obj_dir, parent_ids=None, air_and_cockpits=False):
    dxh_path = os.path.join(obj_dir, "KoreaObj.Dxh")
    dxl_path = os.path.join(obj_dir, "KoreaObj.Dxl")
    if not os.path.exists(dxh_path) or not os.path.exists(dxl_path):
        raise FileNotFoundError(f"KoreaObj.Dxh/.Dxl not found in {obj_dir}")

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
        parents = [struct.unpack("<9fhhBBBBhh", f.read(48)) for _ in range(n_parents)]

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
            parent_lods[pid] = pl

    target_lods = set()
    if parent_ids:
        for pid in parent_ids:
            for _, lid, _ in parent_lods.get(pid, []):
                target_lods.add(lid)
    elif air_and_cockpits:
        # Select every LOD whose name indicates a 3D cockpit or aircraft (or VBClass == VB_CLASS_DOMAIN_AIR == 1)
        with open(dxl_path, "rb") as dxl:
            for pid, pl in parent_lods.items():
                for name, lid, _ in pl:
                    uname = name.upper()
                    if any(k in uname for k in ("PIT", "COCK", "F16", "F-16", "F15", "F18", "F14", "A10", "MIG", "SU2", "SU3", "MIRAGE", "TORNADO", "B52", "B1", "B2", "C130", "KC135", "E3", "AH64", "UH60")):
                        target_lods.add(lid)
                    else:
                        if 0 <= lid < len(lods):
                            off, sz = lods[lid]
                            if sz >= 76:
                                dxl.seek(off)
                                hdr = struct.unpack("<8I", dxl.read(32))
                                if hdr[2] == 1:  # VB_CLASS_DOMAIN_AIR
                                    target_lods.add(lid)

    tex_ids = set()
    with open(dxl_path, "rb") as dxl:
        for lid in target_lods:
            if not (0 <= lid < len(lods)):
                continue
            off, sz = lods[lid]
            if sz < 76:
                continue
            dxl.seek(off)
            dxl.seek(64, 1)
            n_lights, p_lights, n_tex_nr = struct.unpack("<3I", dxl.read(12))
            if 0 < n_tex_nr < 4096:
                tids = struct.unpack(f"<{n_tex_nr}I", dxl.read(4 * n_tex_nr))
                tex_ids.update(tids)
    return sorted(tex_ids)


def _process_one_tex(task):
    tid, src_dir, dst_dir, scale, max_size, sharpen, normal_strength, no_normals, overwrite = task
    src_path = os.path.join(src_dir, f"{tid}.dds")
    if not os.path.exists(src_path):
        return (tid, "skip", 0, 0, 0, 0, None)
    dst_diff = os.path.join(dst_dir, f"{tid}.dds")
    dst_norm = os.path.join(dst_dir, f"{tid}_n.dds")

    need_diff = overwrite or not os.path.exists(dst_diff)
    need_norm = (not no_normals) and (overwrite or not os.path.exists(dst_norm))
    if not need_diff and not need_norm:
        return (tid, "skip", 0, 0, 0, 0, None)

    try:
        rgba, fcc = read_dds(src_path)
        h, w = rgba.shape[:2]
        eff_scale = scale
        while eff_scale > 1 and max(w, h) * eff_scale > max_size:
            eff_scale //= 2
        up = upscale_rgba(rgba, scale=eff_scale, sharpen=sharpen) if eff_scale > 1 else rgba
        out_fcc = b"DXT1" if fcc == b"DXT1" else b"DXT5"

        wrote_diff = 0
        wrote_norm = 0
        if need_diff:
            with open(dst_diff, "wb") as f:
                f.write(encode_dds(up, out_fcc))
            wrote_diff = 1

        if need_norm:
            nmap = generate_normal_map(up, strength=normal_strength)
            with open(dst_norm, "wb") as f:
                f.write(encode_dds(nmap, b"DXT1"))
            wrote_norm = 1

        return (tid, "ok", w, h, up.shape[1], up.shape[0], (wrote_diff, wrote_norm))
    except Exception as exc:
        return (tid, "err", 0, 0, 0, 0, str(exc))


def main():
    ap = argparse.ArgumentParser(description="Non-destructive FreeFalcon DDS HD upscaler & normal-map generator")
    ap.add_argument("--game-dir", default=r"C:\FreeFalcon6", help="FreeFalcon 6 root directory")
    ap.add_argument("--scale", type=int, default=2, choices=(1, 2, 4), help="Upscale factor (default 2)")
    ap.add_argument("--max-size", type=int, default=2048, choices=(1024, 2048, 4096), help="Max output width/height")
    ap.add_argument("--sharpen", type=float, default=0.55, help="Unsharp mask strength (default 0.55)")
    ap.add_argument("--normal-strength", type=float, default=2.0, help="Normal-map Sobel strength (default 2.0)")
    ap.add_argument("--no-normals", action="store_true", help="Skip generating *_n.dds normal maps")
    ap.add_argument("--parents", default="", help="Comma-separated parent model IDs (e.g. 2402,5)")
    ap.add_argument("--aircraft-and-cockpits", action="store_true", help="Process all aircraft + 3D cockpit textures")
    ap.add_argument("--all", action="store_true", help="Process all DDS textures in KoreaOBJ")
    ap.add_argument("--limit", type=int, default=0, help="Optional cap on number of textures processed")
    ap.add_argument("--workers", type=int, default=max(1, min(8, (os.cpu_count() or 4))), help="Parallel worker processes")
    ap.add_argument("--overwrite", action="store_true", help="Overwrite existing files in KoreaOBJ_HD")
    args = ap.parse_args()

    obj_dir = os.path.join(args.game_dir, "terrdata", "objects")
    src_dir = os.path.join(obj_dir, "KoreaOBJ")
    dst_dir = os.path.join(obj_dir, "KoreaOBJ_HD")
    os.makedirs(dst_dir, exist_ok=True)

    if args.parents:
        pids = [int(x.strip()) for x in args.parents.split(",") if x.strip()]
        tex_ids = collect_texture_ids(obj_dir, parent_ids=pids)
    elif args.aircraft_and_cockpits:
        tex_ids = collect_texture_ids(obj_dir, air_and_cockpits=True)
    elif args.all:
        tex_ids = sorted(
            int(fn[:-4])
            for fn in os.listdir(src_dir)
            if fn.lower().endswith(".dds") and fn[:-4].isdigit()
        )
    else:
        tex_ids = collect_texture_ids(obj_dir, air_and_cockpits=True)

    if args.limit > 0:
        tex_ids = tex_ids[: args.limit]

    print(f"Source: {src_dir}")
    print(f"Output: {dst_dir} (originals untouched)")
    print(f"Selected {len(tex_ids)} texture IDs (scale={args.scale}x, max={args.max_size}, workers={args.workers})")

    tasks = [
        (tid, src_dir, dst_dir, args.scale, args.max_size, args.sharpen, args.normal_strength, args.no_normals, args.overwrite)
        for tid in tex_ids
    ]

    t0 = time.time()
    done = 0
    skipped = 0
    normals = 0
    errors = 0

    def handle_res(i, res):
        nonlocal done, skipped, normals, errors
        tid, status, w, h, ow, oh, payload = res
        if status == "skip":
            skipped += 1
        elif status == "ok":
            done += payload[0]
            normals += payload[1]
            if i % 25 == 0 or i == len(tasks):
                print(f"  [{i}/{len(tasks)}] {tid}.dds ({w}x{h} -> {ow}x{oh}) | {time.time() - t0:.1f}s", flush=True)
        else:
            errors += 1
            print(f"  WARN: {tid}.dds failed: {payload}", file=sys.stderr, flush=True)

    if args.workers <= 1 or len(tasks) <= 2:
        for i, task in enumerate(tasks, 1):
            handle_res(i, _process_one_tex(task))
    else:
        with ProcessPoolExecutor(max_workers=args.workers) as ex:
            futs = [ex.submit(_process_one_tex, t) for t in tasks]
            for i, fut in enumerate(as_completed(futs), 1):
                handle_res(i, fut.result())

    print(f"Done in {time.time() - t0:.1f}s: {done} HD diffuse, {normals} normal maps, {skipped} skipped, {errors} errors.")


if __name__ == "__main__":
    main()
