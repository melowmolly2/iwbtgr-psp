#ifndef IWBTGR_COLLISION_H
#define IWBTGR_COLLISION_H

#include "assets.h"

namespace iwbtgr {

struct CollRect {
    int left;
    int top;
    int right;   // inclusive (matching GM8 bbox semantics)
    int bottom;  // inclusive
};

struct CollBody {
    float x, y;
    float xscale, yscale;
    int sprite_id;
    int frame_idx;
};

// Compute inclusive integer world-space bounding box accounting for origin & scale mirroring
bool compute_bbox(const AssetManager& assets, const CollBody& body, CollRect& out);

// Returns true if bodies collide (uses exact 1-bit pixel masks whenever either has collision_shape == 0)
bool bodies_collide(const AssetManager& assets, const CollBody& a, const CollBody& b);

} // namespace iwbtgr

#endif // IWBTGR_COLLISION_H
