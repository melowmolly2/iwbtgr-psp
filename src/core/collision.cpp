#include "collision.h"
#include <algorithm>
#include <cmath>

namespace iwbtgr {

static inline int gm_round(float v) {
    // GM8 uses round-to-nearest integer grid for sprite mask placement
    return int(std::floor(v + 0.5f));
}

bool compute_bbox(const AssetManager& assets, const CollBody& body, CollRect& out) {
    const SpriteAsset* sp = assets.get_sprite(body.sprite_id);
    if (!sp) return false;
    if (body.xscale == 0.0f || body.yscale == 0.0f) return false;

    const SprbSprite& info = sp->info;
    float lx0 = float(info.bbox_left - info.origin_x) * body.xscale;
    float lx1 = float(info.bbox_right + 1 - info.origin_x) * body.xscale;
    float ly0 = float(info.bbox_top - info.origin_y) * body.yscale;
    float ly1 = float(info.bbox_bottom + 1 - info.origin_y) * body.yscale;

    float x0 = std::min(lx0, lx1);
    float x1 = std::max(lx0, lx1);
    float y0 = std::min(ly0, ly1);
    float y1 = std::max(ly0, ly1);

    int bx = gm_round(body.x);
    int by = gm_round(body.y);
    out.left = bx + int(std::floor(x0));
    out.right = bx + int(std::ceil(x1)) - 1;
    out.top = by + int(std::floor(y0));
    out.bottom = by + int(std::ceil(y1)) - 1;
    return (out.right >= out.left && out.bottom >= out.top);
}

static inline bool sample_mask_world(const CollBody& body,
                                     const SpriteAsset* sp, const uint8_t* mask,
                                     int wx, int wy) {
    const SprbSprite& info = sp->info;
    float rx = float(wx) + 0.5f - float(gm_round(body.x));
    float ry = float(wy) + 0.5f - float(gm_round(body.y));
    float lx_f = rx / body.xscale + float(info.origin_x);
    float ly_f = ry / body.yscale + float(info.origin_y);
    int lx = int(std::floor(lx_f));
    int ly = int(std::floor(ly_f));
    if (lx < 0 || ly < 0 || lx >= int(info.frame_w) || ly >= int(info.frame_h)) {
        return false;
    }
    if (!mask) {
        return (lx >= info.bbox_left && lx <= info.bbox_right &&
                ly >= info.bbox_top && ly <= info.bbox_bottom);
    }
    uint8_t byte_val = mask[ly * int(info.mask_stride_bytes) + (lx >> 3)];
    return ((byte_val >> (7 - (lx & 7))) & 1) != 0;
}

bool bodies_collide(const AssetManager& assets, const CollBody& a, const CollBody& b) {
    CollRect ra, rb;
    if (!compute_bbox(assets, a, ra) || !compute_bbox(assets, b, rb)) {
        return false;
    }
    if (ra.right < rb.left || ra.left > rb.right || ra.bottom < rb.top || ra.top > rb.bottom) {
        return false;
    }

    const SpriteAsset* sa = assets.get_sprite(a.sprite_id);
    const SpriteAsset* sb = assets.get_sprite(b.sprite_id);
    const uint8_t* ma = assets.get_mask_ptr(a.sprite_id, a.frame_idx);
    const uint8_t* mb = assets.get_mask_ptr(b.sprite_id, b.frame_idx);

    if (!ma && !mb) {
        return true; // Both are bbox-only rectangles
    }

    int ix0 = std::max(ra.left, rb.left);
    int iy0 = std::max(ra.top, rb.top);
    int ix1 = std::min(ra.right, rb.right);
    int iy1 = std::min(ra.bottom, rb.bottom);

    for (int wy = iy0; wy <= iy1; ++wy) {
        for (int wx = ix0; wx <= ix1; ++wx) {
            if (sample_mask_world(a, sa, ma, wx, wy) &&
                sample_mask_world(b, sb, mb, wx, wy)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace iwbtgr
