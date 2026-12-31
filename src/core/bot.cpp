#include "bot.h"
#include "engine.h"
#include "collision.h"

#include <algorithm>
#include <cmath>

namespace iwbtgr {

void BossRushBot::reset() {
    frame_ = 0;
    shoot_cd_ = 0;
    jump_hold_ = 0;
    retry_cd_ = 0;
    last_room_ = -1;
    tyson_side_ = -1;
    prev_jump_ = false;
}

static bool rect_hits(float px, float py, float half_w, float top_off, float bot_off,
                      float hx0, float hy0, float hx1, float hy1, float margin) {
    float pl = px - half_w - margin;
    float pr = px + half_w + margin;
    float pt = py - top_off - margin;
    float pb = py + bot_off + margin;
    return !(pr < hx0 || pl > hx1 || pb < hy0 || pt > hy1);
}

static float rect_dist_sq(float px, float py, float hx0, float hy0, float hx1, float hy1) {
    float cx = std::max(hx0, std::min(px, hx1));
    float cy = std::max(hy0, std::min(py, hy1));
    float dx = px - cx;
    float dy = py - cy;
    return dx * dx + dy * dy;
}

uint32_t BossRushBot::step_hub(const GameEngine& engine) {
    const auto& p = engine.player();
    const auto& insts = engine.instances_;

    // Clean deterministic boss clear order
    static const int order[8] = {1, 2, 5, 6, 4, 3, 9, 7};
    int target_param = -1;
    float tx = 0.0f;
    float ty = 0.0f;
    for (int oi = 0; oi < 8; ++oi) {
        int want = order[oi];
        for (size_t i = 0; i < insts.size(); ++i) {
            const RuntimeInstance& inst = insts[i];
            if (inst.exists && inst.obj_type == OBJ_RUSH_TELEPORTER &&
                inst.param_i == want && inst.warp_room_id >= 0) {
                target_param = want;
                tx = inst.x;
                ty = inst.y;
                break;
            }
        }
        if (target_param >= 0) break;
    }
    if (target_param < 0) return 0u;

    bool go_left = (tx < 400.0f);
    // Floor ledge Y values in rBossRush (block top Y, so Kid stands at ledge_y - 9)
    float target_ledge = ty + 32.0f;
    float py = p.y;
    uint32_t btn = 0u;

    // On center spawn block (y~279, x in [345..455]): drop to left or right floor
    if (py < 310.0f && p.x >= 340.0f && p.x <= 460.0f) {
        return go_left ? BTN_LEFT : BTN_RIGHT;
    }

    // Current stair level estimate from Kid Y
    bool on_ground = (std::fabs(p.vspeed) < 0.05f);
    float cur_ledge = py + 9.0f;

    // If on the same ledge as target teleporter (within ~18px vertically), walk straight into it
    if (cur_ledge <= target_ledge + 14.0f && cur_ledge >= target_ledge - 36.0f) {
        if (p.x < tx + 8.0f) btn |= BTN_RIGHT;
        else if (p.x > tx + 24.0f) btn |= BTN_LEFT;
        return btn;
    }

    // If we are above the target ledge, step toward the target side to drop down
    // (or off the center pyramid cleanly without hitting the opposite wall)
    if (cur_ledge < target_ledge - 36.0f) {
        return go_left ? BTN_LEFT : BTN_RIGHT;
    }

    // Need to climb UP the stairs! Keep safely away from lower teleporters at x=64 / x=704.
    float next_edge_x = 400.0f;
    if (go_left) {
        if (cur_ledge > 510.0f)      next_edge_x = 278.0f; // jump onto y=480 (right edge 256)
        else if (cur_ledge > 446.0f) next_edge_x = 214.0f; // jump onto y=416 (right edge 192)
        else                         next_edge_x = 150.0f; // jump onto y=352 (right edge 128)

        if (p.x > next_edge_x + 12.0f) {
            btn |= BTN_LEFT;
        } else if (p.x < next_edge_x - 10.0f) {
            btn |= BTN_RIGHT;
        } else {
            if (on_ground) {
                btn |= BTN_JUMP;
                jump_hold_ = 14;
            }
        }
        if (jump_hold_ > 0) {
            --jump_hold_;
            btn |= BTN_JUMP;
            if (p.vspeed < -1.0f || p.y < cur_ledge - 52.0f) btn |= BTN_LEFT;
        }
    } else {
        if (cur_ledge > 510.0f)      next_edge_x = 522.0f; // jump onto y=480 (left edge 544)
        else if (cur_ledge > 446.0f) next_edge_x = 586.0f; // jump onto y=416 (left edge 608)
        else                         next_edge_x = 650.0f; // jump onto y=352 (left edge 672)

        if (p.x < next_edge_x - 12.0f) {
            btn |= BTN_RIGHT;
        } else if (p.x > next_edge_x + 10.0f) {
            btn |= BTN_LEFT;
        } else {
            if (on_ground) {
                btn |= BTN_JUMP;
                jump_hold_ = 14;
            }
        }
        if (jump_hold_ > 0) {
            --jump_hold_;
            btn |= BTN_JUMP;
            if (p.vspeed < -1.0f || p.y < cur_ledge - 52.0f) btn |= BTN_RIGHT;
        }
    }
    return btn;
}

uint32_t BossRushBot::step_combat(const GameEngine& engine,
                                  float min_x, float max_x, float floor_y,
                                  float desired_x, int desired_face,
                                  bool want_shoot, bool want_skip,
                                  bool prefer_jump_align, float align_y,
                                  bool allow_double_jump,
                                  float extra_hazard_x, float extra_hazard_y,
                                  float extra_hazard_rx, float extra_hazard_ry,
                                  float extra_hazard_vx, int extra_hazard_active) {
    const auto& p = engine.player();
    const auto& assets = engine.assets_;
    const auto& insts = engine.instances_;

    struct HazardBox {
        float x0, y0, x1, y1;
        float vx, vy;
        float margin;
    };
    const int MAX_HAZ = 64;
    HazardBox haz[MAX_HAZ];
    int nhaz = 0;

    // 1. Collect active enemy bullets
    for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS && nhaz < MAX_HAZ; ++i) {
        const EnemyBullet& eb = engine.enemy_bullets_[i];
        if (!eb.active) continue;
        CollRect r;
        float ebsx = (eb.xscale != 0.0f) ? eb.xscale : 1.0f;
        float ebsy = (eb.yscale != 0.0f) ? eb.yscale : 1.0f;
        if (eb.sprite_id >= 0 && compute_bbox(assets, {eb.x, eb.y, ebsx, ebsy, eb.sprite_id, int(eb.image_index)}, r)) {
            haz[nhaz++] = {float(r.left), float(r.top), float(r.right), float(r.bottom), eb.hspeed, eb.vspeed, 13.0f};
        } else {
            haz[nhaz++] = {eb.x - 10.0f, eb.y - 10.0f, eb.x + 10.0f, eb.y + 10.0f, eb.hspeed, eb.vspeed, 13.0f};
        }
    }

    // 2. Collect nearby FLAG_KILLER instances (plus Phase 3 MechaEgg front/bottom EggHitbox)
    for (size_t i = 0; i < insts.size() && nhaz < MAX_HAZ; ++i) {
        const RuntimeInstance& inst = insts[i];
        if (!inst.exists) continue;
        if (inst.obj_type == OBJ_MECHA_EGG && inst.phase == 3) {
            if (inst.x + 120.0f >= p.x - 280.0f && inst.x <= p.x + 280.0f &&
                inst.y + 56.0f >= p.y - 280.0f && inst.y + 8.0f <= p.y + 280.0f) {
                haz[nhaz++] = {inst.x, inst.y + 20.0f, inst.x + 120.0f, inst.y + 56.0f,
                               inst.hspeed, inst.vspeed, 4.0f};
            }
            continue;
        }
        if (!(inst.flags & FLAG_KILLER)) continue;
        int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
        if (sid < 0) continue;
        CollRect r;
        if (!compute_bbox(assets, {inst.x, inst.y, inst.xscale, inst.yscale, sid, int(inst.image_index)}, r)) {
            continue;
        }
        // Skip distant hazards to keep lookahead fast & focused (wider window for fast bosses)
        float range = (inst.obj_type == OBJ_CLOWN_CAR || inst.obj_type == OBJ_WART_BANZAI ||
                       inst.obj_type == OBJ_GUY_BOUNCE_BULLET) ? 420.0f : 280.0f;
        if (r.right < p.x - range || r.left > p.x + range ||
            r.bottom < p.y - range || r.top > p.y + range) {
            continue;
        }
        // Use frame delta when path-driven bosses move via direct x/y updates (hspeed/vspeed == 0)
        float hvx = (std::fabs(inst.hspeed) > 0.01f) ? inst.hspeed : (inst.x - inst.xprevious);
        float hvy = (std::fabs(inst.vspeed) > 0.01f) ? inst.vspeed : (inst.y - inst.yprevious);
        float hmargin = 14.0f;
        if (inst.obj_type == OBJ_CLOWN_CAR) {
            hmargin = 18.0f;
            // Also include upper driver collision box (x-48..x+48, y-180..y-84)
            if (nhaz + 1 < MAX_HAZ) {
                haz[nhaz++] = {inst.x - 48.0f, inst.y - 180.0f, inst.x + 48.0f, inst.y - 84.0f, hvx, hvy, 14.0f};
            }
        } else if (inst.obj_type == OBJ_WILY_FIREBALL && inst.y > 360.0f) {
            // WilyFireball spawns 5 fire pillars at x +- 128 on hitting y=512; stay clear of the spread
            if (nhaz + 1 < MAX_HAZ) {
                haz[nhaz++] = {inst.x - 148.0f, 380.0f, inst.x + 148.0f, 520.0f, 0.0f, 0.0f, 12.0f};
            }
        }
        haz[nhaz++] = {float(r.left), float(r.top), float(r.right), float(r.bottom), hvx, hvy, hmargin};
    }

    // 3. Optional extra boss danger box (e.g., Mike Tyson punch)
    if (extra_hazard_active && nhaz < MAX_HAZ) {
        haz[nhaz++] = {
            extra_hazard_x - extra_hazard_rx, extra_hazard_y - extra_hazard_ry,
            extra_hazard_x + extra_hazard_rx, extra_hazard_y + extra_hazard_ry,
            extra_hazard_vx, 0.0f, 10.0f
        };
    }

    bool grounded = (std::fabs(p.y - (floor_y - 9.0f)) < 2.5f && p.vspeed >= -0.05f) ||
                    (!engine.place_free(p.x, p.y + 2.0f) && p.vspeed >= -0.05f);

    // Evaluate 6 candidate actions: hdir in {-1, 0, +1} x jump in {0, 1}
    float best_score = 1e30f;
    int best_dir = 0;
    int best_jmp = 0;

    for (int d_idx = 0; d_idx < 3; ++d_idx) {
        int dir = d_idx - 1; // -1, 0, +1
        for (int jmp = 0; jmp < 2; ++jmp) {
            if (jmp == 1 && !grounded && !p.djump && p.vspeed >= -0.05f) continue;
            if (jmp == 1 && !grounded && !allow_double_jump && p.vspeed >= -0.05f) continue;

            float sx = p.x;
            float sy = p.y;
            float sv = p.vspeed;
            bool sdj = p.djump;
            bool sgr = grounded;
            float score = 0.0f;

            // Apply initial jump/release matching engine.cpp step_player()
            sv = std::min(sv + 0.4f, 9.0f);
            if (jmp == 1) {
                if (sgr) { sv = -8.5f; sdj = true; sgr = false; }
                else if (sdj && allow_double_jump && p.vspeed > -1.0f) { sv = -7.0f; sdj = false; }
            } else {
                if (sv < 0.0f) sv *= 0.45f;
            }

            float min_dist_sq = 1e20f;
            for (int t = 1; t <= 22; ++t) {
                if (t > 1) {
                    sv = std::min(sv + 0.4f, 9.0f);
                    if (jmp == 0 && sv < 0.0f) sv *= 0.45f;
                }
                float nx = sx + float(dir) * 3.0f;
                if (nx < min_x) { nx = min_x; score += 35.0f; }
                if (nx > max_x) { nx = max_x; score += 35.0f; }
                sx = nx;
                sy += sv;
                if (sy > floor_y - 9.0f) {
                    sy = floor_y - 9.0f;
                    sv = 0.0f;
                    sgr = true;
                    sdj = true;
                }
                if (sy < 16.0f) { sy = 16.0f; sv = 0.0f; }

                for (int hi = 0; hi < nhaz; ++hi) {
                    const HazardBox& h = haz[hi];
                    float tx0 = h.x0 + h.vx * float(t);
                    float ty0 = h.y0 + h.vy * float(t);
                    float tx1 = h.x1 + h.vx * float(t);
                    float ty1 = h.y1 + h.vy * float(t);
                    if (rect_hits(sx, sy, 5.0f, 12.0f, 8.0f, tx0, ty0, tx1, ty1, h.margin)) {
                        score += 1000000.0f + float(24 - t) * 100000.0f;
                    }
                    float dsq = rect_dist_sq(sx, sy, tx0, ty0, tx1, ty1);
                    if (dsq < min_dist_sq) min_dist_sq = dsq;
                }
            }

            // Reward staying clear of nearest threat
            if (min_dist_sq < 1e18f) {
                float dist = std::sqrt(min_dist_sq);
                score -= std::min(dist, 160.0f) * 3.0f;
            }

            // Positioning preference toward desired_x
            score += std::fabs(sx - desired_x) * 0.65f;

            // Optional vertical alignment for flying bosses (e.g., Bowser, Dragon)
            if (prefer_jump_align && score < 500000.0f) {
                if (std::fabs(p.y - align_y) > 48.0f && p.y > align_y && jmp == 1 && sgr == false) {
                    score -= 60.0f;
                }
            }

            // Discourage burning jump/double-jump needlessly
            if (jmp == 1 && !prefer_jump_align) score += 28.0f;
            if (jmp == 1 && !grounded && p.vspeed > -1.0f) score += 20.0f;

            // Slightly prefer facing desired direction so bullets connect
            if (want_shoot && desired_face != 0 && dir == desired_face) {
                score -= 18.0f;
            }

            if (score < best_score) {
                best_score = score;
                best_dir = dir;
                best_jmp = jmp;
            }
        }
    }

    uint32_t btn = 0u;
    if (best_dir < 0) btn |= BTN_LEFT;
    else if (best_dir > 0) btn |= BTN_RIGHT;
    if (best_jmp != 0) {
        // Release jump for 1 frame if airborne with djump so the next frame fires a rising edge
        if (!grounded && p.djump && p.vspeed > 0.0f && prev_jump_) {
            // leave BTN_JUMP clear this frame
        } else {
            btn |= BTN_JUMP;
        }
    }
    if (want_skip) btn |= BTN_SKIP;

    // Alternating BTN_SHOOT edge trigger for rapid fire when facing the boss (or staying safe)
    if (want_shoot) {
        bool facing_ok = (desired_face == 0) ||
                         (best_dir == desired_face) ||
                         (best_dir == 0 && ((desired_face > 0 && p.xscale > 0.0f) ||
                                            (desired_face < 0 && p.xscale < 0.0f)));
        if (facing_ok && shoot_cd_ <= 0) {
            btn |= BTN_SHOOT;
            shoot_cd_ = 2;
        } else if (!facing_ok && desired_face != 0 && best_score < 500000.0f &&
                   best_dir == 0 &&
                   std::fabs(p.x - min_x) > 4.0f && std::fabs(p.x - max_x) > 4.0f) {
            // Brief turn frame toward boss when standing still and safe
            btn &= ~(BTN_LEFT | BTN_RIGHT);
            btn |= (desired_face > 0) ? BTN_RIGHT : BTN_LEFT;
            if (shoot_cd_ <= 0) {
                btn |= BTN_SHOOT;
                shoot_cd_ = 2;
            }
        }
    }

    return btn;
}

uint32_t BossRushBot::compute_buttons(const GameEngine& engine) {
    ++frame_;
    if (shoot_cd_ > 0) --shoot_cd_;
    if (retry_cd_ > 0) --retry_cd_;

    int rid = engine.current_room_id();
    if (rid != last_room_) {
        last_room_ = rid;
        jump_hold_ = 0;
        shoot_cd_ = 0;
        tyson_side_ = -1;
        prev_jump_ = false;
    }

    // Auto-retry cleanly if dead / game over
    if (!engine.player().alive || engine.game_over_active()) {
        if (engine.game_over_timer_ >= 25 && retry_cd_ <= 0) {
            retry_cd_ = 15;
            prev_jump_ = false;
            return BTN_RESTART;
        }
        prev_jump_ = false;
        return 0u;
    }

    // rEnding / rCredits: done!
    if (rid == 20 || rid == 21) { prev_jump_ = false; return 0u; }

    // rBossRush hub navigation
    if (rid == 19) {
        uint32_t hb = step_hub(engine);
        prev_jump_ = (hb & BTN_JUMP) != 0;
        return hb;
    }

    const auto& p = engine.player();
    const auto& insts = engine.instances_;

    auto find_boss = [&](uint16_t obj_type) -> const RuntimeInstance* {
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == obj_type) return &insts[i];
        }
        return nullptr;
    };

    uint32_t out_btn = 0u;

    // 1. Mike Tyson (rGuy1, room 0, flat floor x=3328..3872, y=416)
    if (rid == 0) {
        const RuntimeInstance* b = find_boss(OBJ_TYSON);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0 && (b->timer & 1) == 1);
        int face = (b->x >= p.x) ? 1 : -1;
        int t = b->timer;
        bool near_punch = (b->sub_state == 1 && !b->vulnerable) &&
                          ((t >= 84 && t < 123) || (t >= 184 && t < 223) ||
                           (b->phase < 2 && t >= 284 && t < 323));
        float target_x = (tyson_side_ > 0) ? 3860.0f : 3340.0f;
        if (b->phase >= 2) {
            // In Phase 2 the center floor is cratered; anchor on Kid's solid outer corner and double-jump punches
            tyson_side_ = (p.x >= 3600.0f) ? 1 : -1;
            target_x = (tyson_side_ > 0) ? 3856.0f : 3344.0f;
        } else if (!near_punch && std::fabs(b->x - target_x) < 280.0f) {
            tyson_side_ = -tyson_side_;
            target_x = (tyson_side_ > 0) ? 3860.0f : 3340.0f;
        }
        if (b->sub_state == 1 && !b->vulnerable && near_punch) {
            float pvx = (p.x >= b->x ? 1.0f : -1.0f) * float(b->phase + 5);
            out_btn = step_combat(engine, 3334.0f, 3866.0f, 416.0f, target_x, face,
                                  false, want_skip, false, 407.0f, true,
                                  b->x, 391.0f, 48.0f, 48.0f, pvx, 1);
        } else {
            bool pre_shoot = (b->sub_state == 1 && b->timer >= 432 && b->timer < 510);
            out_btn = step_combat(engine, 3334.0f, 3866.0f, 416.0f, target_x, face,
                                  b->vulnerable || pre_shoot, want_skip, false, 407.0f, true,
                                  0, 0, 0, 0, 0, 0);
        }
        // Jump over any TysonBrick hole punched in the floor (y=416)
        auto has_brick = [&](float qx) -> bool {
            for (size_t i = 0; i < insts.size(); ++i) {
                const RuntimeInstance& br = insts[i];
                if (br.exists && br.obj_type == OBJ_TYSON_BRICK &&
                    std::fabs(br.y - 416.0f) < 4.0f && qx >= br.x - 2.0f && qx < br.x + 34.0f) {
                    return true;
                }
            }
            return false;
        };
        float dir_f = (out_btn & BTN_RIGHT) ? 1.0f : ((out_btn & BTN_LEFT) ? -1.0f : 0.0f);
        bool over_hole = !has_brick(p.x);
        bool hole_ahead = (dir_f != 0.0f && !has_brick(p.x + dir_f * 24.0f));
        auto nearest_brick_x = [&](float from_x) -> float {
            float best_bx = target_x;
            float best_bd = 1e9f;
            for (size_t i = 0; i < insts.size(); ++i) {
                const RuntimeInstance& br = insts[i];
                if (br.exists && br.obj_type == OBJ_TYSON_BRICK &&
                    std::fabs(br.y - 416.0f) < 4.0f && br.x >= 3328.0f && br.x <= 3872.0f) {
                    float cx = br.x + 16.0f;
                    float d = std::fabs(cx - from_x);
                    if (d < best_bd) { best_bd = d; best_bx = cx; }
                }
            }
            return best_bx;
        };
        if (over_hole && p.vspeed > 0.0f) {
            // While descending above a hole, steer directly onto the nearest surviving floor brick
            float safe_x = nearest_brick_x(p.x);
            out_btn &= ~(BTN_LEFT | BTN_RIGHT);
            out_btn |= (safe_x >= p.x) ? BTN_RIGHT : BTN_LEFT;
        }
        if (over_hole || p.y > 409.0f || (p.y > 380.0f && hole_ahead)) {
            if (p.djump && p.vspeed > 0.0f && prev_jump_) {
                out_btn &= ~BTN_JUMP;
            } else {
                out_btn |= BTN_JUMP;
            }
            if ((over_hole || p.y > 409.0f) && !(out_btn & (BTN_LEFT | BTN_RIGHT))) {
                float safe_x = nearest_brick_x(p.x);
                out_btn |= (safe_x >= p.x) ? BTN_RIGHT : BTN_LEFT;
            }
        }
        // Only count grounded edge properly and avoid stepping off into a missing brick while stationary
        if (p.y <= 409.0f && !over_hole && hole_ahead && p.vspeed >= 0.0f) {
            out_btn |= BTN_JUMP;
        }
        // Frame-accurate double-jump over Tyson's uppercut AFTER hole-jump so release frames aren't overwritten
        if (b->sub_state == 1 && !b->vulnerable && near_punch && std::fabs(p.x - b->x) < 280.0f) {
            int tm = t % 100;
            bool on_ground = (std::fabs(p.y - 407.0f) < 2.5f && p.vspeed >= -0.05f);
            if ((tm == 84 && on_ground) || (tm == 97 && p.djump)) {
                out_btn &= ~BTN_JUMP;
            } else if (tm >= 85 || tm < 23) {
                if (p.djump && on_ground && prev_jump_) {
                    out_btn &= ~BTN_JUMP; // ensure rising edge on ground jump
                } else {
                    out_btn |= BTN_JUMP;
                }
            }
            // Run cleanly away from Tyson's centerline during a punch (don't oscillate or linger)
            if (std::fabs(p.x - b->x) < 140.0f) {
                out_btn &= ~(BTN_LEFT | BTN_RIGHT);
                if (p.x < 3360.0f) out_btn |= BTN_RIGHT;
                else if (p.x > 3840.0f) out_btn |= BTN_LEFT;
                else out_btn |= (p.x >= b->x) ? BTN_RIGHT : BTN_LEFT;
            }
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 2. Bowser -> Wart -> Dr. Wily (rBowserBoss, room 10: floor x=64..736, y=512)
    if (rid == 10) {
        const RuntimeInstance* b = find_boss(OBJ_CLOWN_CAR);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0 && (b->timer & 1) == 1);
        if (p.x < 70.0f) {
            prev_jump_ = false;
            return want_skip ? (BTN_RIGHT | BTN_SKIP) : BTN_RIGHT;
        }

        const RuntimeInstance* bomb = find_boss(OBJ_BOWSER_BOMB);
        const RuntimeInstance* banzai = find_boss(OBJ_WART_BANZAI);
        const RuntimeInstance* wball = find_boss(OBJ_WILY_BALL);

        float var_off = 0.0f;
        if (variant_ > 0) {
            static const float kBowOff[11] = {0.0f, 20.0f, -20.0f, 40.0f, -40.0f, 60.0f, -60.0f, 10.0f, -10.0f, 30.0f, -30.0f};
            var_off = kBowOff[variant_ % 11];
        }

        float desired_x = 160.0f;
        int face = (b->x >= p.x) ? 1 : -1;
        bool want_shoot = false;
        bool align = false;
        float align_y = 480.0f;

        if (b->phase == 0) {
            // Phase 0 (Bowser): stay safe on far left (x=88) during swoosh/dash, shoot BowserBomb when safe!
            if (bomb) {
                bool bowser_in_mid = (b->y > 320.0f);
                if (bowser_in_mid) {
                    desired_x = (p.x < 400.0f) ? 88.0f : 710.0f;
                } else {
                    desired_x = (bomb->x > 260.0f) ? std::max(88.0f, bomb->x - 130.0f + var_off * 0.5f)
                                                   : std::min(260.0f, bomb->x + 130.0f + var_off * 0.5f);
                }
                face = (bomb->x >= p.x) ? 1 : -1;
                want_shoot = (bomb->y >= 445.0f && std::fabs(bomb->x - p.x) > 48.0f);
            } else {
                desired_x = 88.0f;
                face = 1;
            }
        } else if (b->phase == 1) {
            // Phase 1 (Wart): dodge bouncing ClownCar, then close-range jump-shoot WartBanzai (y=321)!
            if (banzai) {
                desired_x = std::max(110.0f, std::min(420.0f, banzai->x - 170.0f + var_off));
                face = 1;
                want_shoot = (banzai->x > p.x + 10.0f);
                align = want_shoot;
                align_y = banzai->y + 45.0f; // ~366, well within |b.y - 321| < 72
            } else {
                desired_x = (b->x < 400.0f) ? 580.0f : 220.0f;
                face = (b->x >= p.x) ? 1 : -1;
            }
        } else {
            // Phase 2 (Dr. Wily): pre-position close to x=704 before Wily drops WilyBall,
            // pump rapid deflected shots straight up into Wily, then cross behind WilyBall!
            if (b->timer >= 6860 || (wball && wball->x > 650.0f)) {
                desired_x = std::max(555.0f, std::min(646.0f, 636.0f + var_off * 0.5f));
                face = 1;
                want_shoot = (wball && wball->y >= 445.0f);
            } else if (wball && wball->y >= 455.0f) {
                desired_x = std::min(705.0f, std::max(100.0f, wball->x + 92.0f + var_off * 0.4f));
                face = (wball->x >= p.x) ? 1 : -1;
                want_shoot = (std::fabs(wball->x - b->x) < 220.0f && std::fabs(wball->x - p.x) > 48.0f);
            } else {
                desired_x = (b->x < 400.0f) ? 620.0f : 180.0f;
                want_shoot = false;
            }
        }

        out_btn = step_combat(engine, 74.0f, 720.0f, 512.0f, desired_x, face,
                              want_shoot, want_skip, align, align_y, true,
                              0, 0, 0, 0, 0, 0);
        // Cross over WilyBall cleanly when on its left and no fire pillar is right ahead
        if (b->phase == 2 && wball && wball->y >= 455.0f &&
            p.x < wball->x + 36.0f && wball->x - p.x < 130.0f && wball->x < 650.0f) {
            bool pillar_near = false;
            for (size_t i = 0; i < insts.size(); ++i) {
                if (insts[i].exists &&
                    (insts[i].obj_type == OBJ_WILY_FIRE_PILLAR || insts[i].obj_type == OBJ_WILY_FIREBALL) &&
                    std::fabs(insts[i].x - (p.x + 48.0f)) < 110.0f) {
                    pillar_near = true;
                    break;
                }
            }
            if (!pillar_near || p.x < 140.0f) {
                out_btn &= ~(BTN_LEFT | BTN_RIGHT);
                if (p.y < 395.0f) out_btn |= BTN_RIGHT;
                bool on_ground = (std::fabs(p.y - 503.0f) < 2.5f && p.vspeed >= -0.05f);
                if (on_ground) {
                    if (prev_jump_) out_btn &= ~BTN_JUMP;
                    else out_btn |= BTN_JUMP;
                } else if (p.djump && p.y > 380.0f && p.vspeed > -2.5f) {
                    if (prev_jump_) out_btn &= ~BTN_JUMP;
                    else out_btn |= BTN_JUMP;
                } else {
                    out_btn |= BTN_JUMP;
                }
            }
        }
        // Active jump-shoot cadence for WartBanzai (y=321)
        if (b->phase == 1 && banzai && align && banzai->x > p.x + 90.0f) {
            bool on_ground = (std::fabs(p.y - 503.0f) < 2.5f && p.vspeed >= -0.05f);
            if (on_ground) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 24.0f && p.djump && p.vspeed > -2.5f) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 6.0f && p.vspeed < 0.0f) {
                out_btn |= BTN_JUMP;
            }
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 3. Kraidgief (rKraidgiefBoss, room 11: stay on safe left ledge x=0..96, y=672)
    if (rid == 11) {
        const RuntimeInstance* b = find_boss(OBJ_KRAIDGIEF);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0 && (b->timer & 1) == 1);
        out_btn = step_combat(engine, 24.0f, 84.0f, 672.0f, 54.0f, 1,
                              b->vulnerable, want_skip, false, 663.0f, true,
                              0, 0, 0, 0, 0, 0);
        // Cleanly hop over incoming ledge-height debris or Blanka
        bool on_ground = (std::fabs(p.y - 663.0f) < 2.5f && p.vspeed >= -0.05f);
        bool threat_coming = false;
        for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS; ++i) {
            const EnemyBullet& eb = engine.enemy_bullets_[i];
            if (!eb.active) continue;
            if (eb.hspeed < -1.0f && eb.x > p.x - 24.0f && eb.x < p.x + 150.0f &&
                eb.y > 590.0f && eb.y < 695.0f) {
                threat_coming = true;
                break;
            }
        }
        for (size_t i = 0; !threat_coming && i < insts.size(); ++i) {
            const RuntimeInstance& oi = insts[i];
            if (!oi.exists) continue;
            if ((oi.obj_type == OBJ_BLANKA || oi.obj_type == OBJ_KG_FIRE) &&
                oi.x > p.x - 36.0f && oi.x < p.x + 140.0f && oi.y > 580.0f && oi.y < 700.0f) {
                threat_coming = true;
            }
        }
        if (threat_coming) {
            if (on_ground && prev_jump_) out_btn &= ~BTN_JUMP;
            else out_btn |= BTN_JUMP;
        } else {
            out_btn &= ~BTN_JUMP;
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 4. Dracula (rDraculaBoss, room 12: head-only hitbox at y = b->y - 220; Deadcula at sub_state==2)
    if (rid == 12) {
        const RuntimeInstance* b = find_boss(OBJ_DRACULA_INTRO);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0 && (b->timer & 1) == 1);
        // Check if an Ectoplasm is closing in — shoot it back!
        const RuntimeInstance* near_plasm = nullptr;
        float best_pd = 150.0f;
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == OBJ_DRAC_PLASM) {
                float d = std::fabs(insts[i].x - p.x) + std::fabs(insts[i].y - p.y);
                if (d < best_pd) { best_pd = d; near_plasm = &insts[i]; }
            }
        }
        int face = (b->x >= p.x) ? 1 : -1;
        float desired_x = 400.0f;
        bool want_shoot = false;
        bool align = false;
        float align_y = 534.0f;
        if (near_plasm) {
            face = (near_plasm->x >= p.x) ? 1 : -1;
            desired_x = (near_plasm->x >= p.x) ? std::max(84.0f, near_plasm->x - 160.0f)
                                               : std::min(716.0f, near_plasm->x + 160.0f);
            want_shoot = true;
            align = (near_plasm->y < 480.0f);
            align_y = near_plasm->y;
        } else if (b->sub_state == 2) {
            // Deadcula Waddle Dee: 1 hit on ground (pre-shoot right before timer==120)
            desired_x = (b->x < 400.0f) ? 580.0f : 220.0f;
            want_shoot = b->vulnerable || (b->timer >= 114);
        } else if (b->flags & FLAG_VISIBLE) {
            // Close-range head DPS on variants 1..11 during safe pre-attack window (100..228)
            bool safe_pre = (b->timer >= 100 && b->timer < 228);
            if (safe_pre && variant_ > 0 && variant_ < 12) {
                desired_x = (b->x < 400.0f) ? std::min(680.0f, b->x + 195.0f)
                                            : std::max(120.0f, b->x - 195.0f);
            } else {
                desired_x = (b->x < 400.0f) ? 520.0f : 280.0f;
            }
            if (variant_ >= 12) desired_x = 800.0f - desired_x;
            want_shoot = b->vulnerable || (b->timer >= 144 && b->timer < 150);
            bool safe_win = (variant_ < 16) || (b->timer >= 145 && b->timer < 220);
            bool pre_jump = (b->timer >= 142 && b->timer < 150 && variant_ < 16);
            align = (b->vulnerable || pre_jump) && safe_win;
            align_y = b->y - 220.0f; // Dracula head height (~323)
        }
        if (!near_plasm && variant_ > 0) {
            float off = float(((variant_ - 1) % 12) - 5) * 40.0f;
            desired_x = std::max(96.0f, std::min(704.0f, desired_x + off));
        }
        float xmin = (variant_ >= 16) ? 150.0f : 72.0f;
        float xmax = (variant_ >= 16) ? 650.0f : 728.0f;
        out_btn = step_combat(engine, xmin, xmax, 543.0f, desired_x, face,
                              want_shoot, want_skip, align, align_y, true,
                              0, 0, 0, 0, 0, 0);
        // Active jump + double-jump cadence to reach Dracula's head height (y~323) when safe
        int max_eb = (variant_ >= 24) ? 2 : 4;
        float min_dx = (variant_ >= 24) ? 240.0f : 120.0f;
        if (align && !near_plasm && engine.active_enemy_bullets() < max_eb && std::fabs(p.x - b->x) > min_dx) {
            bool on_ground = (std::fabs(p.y - 534.0f) < 2.5f && p.vspeed >= -0.05f);
            if (on_ground) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 30.0f && p.djump && p.vspeed > -2.5f) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 10.0f && p.vspeed < 0.0f) {
                out_btn |= BTN_JUMP;
            }
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 5. Mecha Birdo (rMechaBirdoBoss, room 13: hitbox high in P2/P3, FlyGuys in P1/P3)
    if (rid == 13) {
        const RuntimeInstance* b = find_boss(OBJ_MECHA_BIRDO);
        if (!b) { prev_jump_ = false; return 0u; }
        const RuntimeInstance* fg = nullptr;
        float best_fg_d = (b->phase == 3) ? 210.0f : 320.0f;
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == OBJ_FLY_GUY) {
                float d = std::fabs(insts[i].x - p.x) + std::fabs(insts[i].y - p.y);
                if (d < best_fg_d) { best_fg_d = d; fg = &insts[i]; }
            }
        }
        bool want_shoot = (b->sub_state == 1);
        int face = 1;
        float b_var = 0.0f;
        if (variant_ > 0) {
            static const float kBirdoOff[7] = {0.0f, 40.0f, 20.0f, -20.0f, -40.0f, 55.0f, -60.0f};
            b_var = kBirdoOff[variant_ % 7];
        }
        float base_bx = (b->phase == 3) ? 350.0f : 310.0f;
        float desired_x = std::max(180.0f, std::min(368.0f, base_bx + b_var));
        bool align = false;
        float align_y = 535.0f;
        if (fg && fg->y > 220.0f) {
            face = (fg->x >= p.x) ? 1 : -1;
            desired_x = (fg->x >= p.x) ? std::max(110.0f, fg->x - 120.0f)
                                       : std::min(365.0f, fg->x + 120.0f);
            align = (fg->y < 490.0f);
            align_y = fg->y;
        } else if (b->phase == 1) {
            // Phase 1 hitbox y = [b->y - 680 .. b->y - 320]; hop slightly if Birdo rises above standing height
            align = (b->y < 850.0f);
            align_y = b->y - 360.0f;
        } else if (b->phase == 2) {
            align = (b->y > 775.0f);
            align_y = b->y - 560.0f;
            want_shoot = (std::fabs(p.y - (b->y - 575.0f)) < 72.0f);
        } else if (b->phase == 3) {
            // Pre-jump ~34 frames before mouth opens when Birdo is low enough (or heading down),
            // and save all 4 bullet slots until Kid is at mouth height right before image_index >= 1!
            align = (b->timer <= 34 || b->image_speed > 0.0f);
            align_y = b->y - 565.0f;
            want_shoot = ((b->timer <= 26 || b->image_speed > 0.0f) && p.y <= b->y - 485.0f);
        }
        float min_birdo_x = (b->phase == 3) ? 180.0f : 100.0f;
        out_btn = step_combat(engine, min_birdo_x, 370.0f, 544.0f, desired_x, face,
                              want_shoot, false, align, align_y, true,
                              0, 0, 0, 0, 0, 0);
        // Skip forced align-jump if an incoming MechaEgg is nearby in any phase
        bool near_p3_egg = false;
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == OBJ_MECHA_EGG &&
                insts[i].x < p.x + 110.0f && insts[i].x + 120.0f > p.x - 16.0f &&
                insts[i].y > 240.0f && insts[i].y <= 520.0f) {
                near_p3_egg = true;
                break;
            }
        }
        if (align && !fg && !near_p3_egg && engine.active_enemy_bullets() == 0) {
            bool on_ground = (std::fabs(p.y - 535.0f) < 2.5f && p.vspeed >= -0.05f);
            if (on_ground) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 24.0f && p.djump && p.vspeed > -2.5f) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > align_y + 8.0f && p.vspeed < 0.0f) {
                out_btn |= BTN_JUMP;
            }
        }
        // Never ride an egg into the left wall/spikes!
        if (p.x < 115.0f) {
            out_btn &= ~BTN_LEFT;
            out_btn |= BTN_RIGHT;
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 6. Mother Brain (rMetroid, room 5, entry ledge x=608..672 -> inner block x=544..576, y=1536)
    if (rid == 5) {
        const RuntimeInstance* b = find_boss(OBJ_MOTHER_BRAIN);
        if (!b) { prev_jump_ = false; return 0u; }
        bool first_barrier_up = false;
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == OBJ_SHOOTY_BARRIER &&
                insts[i].x > 400.0f && insts[i].x < 800.0f &&
                insts[i].y >= 1216.0f && insts[i].y < 1824.0f) {
                first_barrier_up = true;
                break;
            }
        }
        // Once first ShootyBarrier (x=544) shatters, hop left onto block (544..576, y=1536)
        // which sits cleanly in the dead-zone between TourianTurret (528,1424) and (592,1424)
        int hop_t = 420;
        float pref_off = 0.0f;
        if (variant_ > 0) {
            static const int kHopT[10] = {0, 40, 80, 120, 160, 200, 240, 300, 360, 9999};
            static const float kOff[3] = {0.0f, -12.0f, 12.0f};
            hop_t = kHopT[(variant_ - 1) % 10];
            pref_off = kOff[((variant_ - 1) / 10) % 3];
        }
        if (!first_barrier_up && b->timer >= hop_t && p.x > 574.0f) {
            uint32_t hop = BTN_LEFT;
            if (p.x < 614.0f && p.y > 1518.0f && !prev_jump_) hop |= BTN_JUMP;
            else if (p.x < 612.0f && p.vspeed < 0.0f && p.y > 1485.0f) hop |= BTN_JUMP;
            if (shoot_cd_ <= 0) { hop |= BTN_SHOOT; shoot_cd_ = 2; }
            prev_jump_ = (hop & BTN_JUMP) != 0;
            return hop;
        }
        int face = -1;
        float sp_rng = (p.x <= 584.0f) ? 45.0f : 95.0f;
        for (size_t i = 0; i < insts.size(); ++i) {
            const RuntimeInstance& sp = insts[i];
            if (sp.exists && sp.obj_type == OBJ_SPAGHETTIO &&
                sp.x > p.x && sp.x < p.x + sp_rng && std::fabs(sp.y - p.y) < 26.0f) {
                face = 1;
                break;
            }
        }
        float min_x = (p.x <= 584.0f) ? 548.0f : 618.0f;
        float max_x = (p.x <= 584.0f) ? 572.0f : 666.0f;
        float pref_x = (p.x <= 584.0f) ? (560.0f + pref_off * 0.5f) : (640.0f + pref_off);
        out_btn = step_combat(engine, min_x, max_x, 1536.0f, pref_x, face,
                              true, false, false, 1527.0f, false,
                              0, 0, 0, 0, 0, 0);
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 7. Mecha Dragon (rGuyRoad, room 9, platform x=24064..24288, y=512)
    if (rid == 9) {
        const RuntimeInstance* b = find_boss(OBJ_DRAGON);
        if (!b) { prev_jump_ = false; return 0u; }
        int face = (b->x >= p.x) ? 1 : -1;
        bool br = engine.boss_rush_mode_;
        float left_x = 24068.0f, right_x = 24278.0f;
        float pref_x = (b->x >= p.x) ? 24235.0f : 24115.0f;
        if (!br) {
            if (b->phase == 1) {
                left_x = 23480.0f; right_x = 23600.0f; pref_x = 23540.0f;
            } else if (b->phase == 3) {
                left_x = 23530.0f; right_x = 23680.0f; pref_x = 23600.0f;
            } else if (b->x < 23500.0f) {
                left_x = 23520.0f; right_x = 24200.0f; pref_x = 23532.0f;
            } else {
                left_x = 23000.0f; right_x = 23580.0f; pref_x = 23568.0f;
            }
            if (variant_ > 0) {
                static const float kDragOff[11] = {15.0f, -15.0f, 30.0f, -30.0f, 45.0f, -45.0f, 60.0f, -60.0f, 20.0f, -20.0f, 80.0f};
                pref_x += kDragOff[(variant_ - 1) % 11];
                if (pref_x < left_x + 4.0f) pref_x = left_x + 4.0f;
                if (pref_x > right_x - 4.0f) pref_x = right_x - 4.0f;
            }
        }
        if (!br && p.x < 23520.0f && b->x < 23500.0f) {
            // Run cleanly under the descending/high Dragon into the center arena
            prev_jump_ = false;
            return BTN_RIGHT;
        }
        bool overhead = (std::fabs(b->x - p.x) < 220.0f);
        float face_y = b->y + 44.0f * b->yscale;
        bool pre_open = (!overhead && b->sub_state == 2 && b->vulnerable &&
                         ((b->timer >= 192 && b->timer < 200) || (b->timer >= 292 && b->timer < 300)));
        bool can_hit = (!overhead && b->sub_state == 2 && b->vulnerable && b->param_i > 0);
        out_btn = step_combat(engine, left_x, right_x, 512.0f, pref_x, face,
                              can_hit || pre_open, false, can_hit || pre_open, face_y, true,
                              0, 0, 0, 0, 0, 0);
        bool bullet_near = false;
        for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS; ++i) {
            const EnemyBullet& eb = engine.enemy_bullets_[i];
            if (eb.active && std::fabs(eb.x - p.x) < 145.0f && std::fabs(eb.y - p.y) < 145.0f) {
                bullet_near = true;
                break;
            }
        }
        if ((can_hit || pre_open) && face_y < 470.0f && !bullet_near) {
            bool on_ground = (std::fabs(p.y - 503.0f) < 2.5f && p.vspeed >= -0.05f);
            if (on_ground) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > face_y + 24.0f && p.djump && p.vspeed > -2.5f) {
                if (prev_jump_) out_btn &= ~BTN_JUMP;
                else out_btn |= BTN_JUMP;
            } else if (p.y > face_y + 8.0f && p.vspeed < 0.0f) {
                out_btn |= BTN_JUMP;
            }
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 8. The Guy (rGuyBoss, room 18: pillars at x=64..96 and x=704..736)
    if (rid == 18) {
        float guy_var_off = 0.0f;
        if (variant_ > 0) {
            static const float kGuyOff[11] = {0.0f, -40.0f, 40.0f, -80.0f, 80.0f, -120.0f, 120.0f, -20.0f, 20.0f, -60.0f, 60.0f};
            guy_var_off = kGuyOff[variant_ % 11];
        }
        if (p.y < 608.0f) {
            const RuntimeInstance* b = find_boss(OBJ_GUY_FIRST);
            if (!b) { prev_jump_ = false; return 0u; }
            bool want_skip = (b->sub_state == 0 && (b->timer & 1) == 1);
            if (p.x < 106.0f && p.y < 490.0f) {
                prev_jump_ = false;
                return want_skip ? (BTN_RIGHT | BTN_SKIP) : BTN_RIGHT;
            }
            int face = (b->x >= p.x) ? 1 : -1;
            float desired_x = 400.0f;
            if (b->phase < 2 && b->y > 510.0f) {
                if (std::fabs(b->hspeed) > 1.0f) {
                    desired_x = 400.0f;
                } else {
                    // GuyFirst standing on floor at x=61 before dashing: close-range rapid fire!
                    desired_x = std::max(180.0f, std::min(560.0f, 240.0f + guy_var_off * 0.5f));
                }
            } else if (b->phase == 1 && b->timer >= 8100) {
                // Phase 1 active bullet fans/aimed shots: wide dodge room (variants explore closer ranges)
                desired_x = (p.x <= b->x)
                    ? std::max(140.0f, std::min(540.0f, 200.0f + guy_var_off))
                    : std::max(260.0f, std::min(660.0f, 600.0f + guy_var_off));
            } else {
                // Close-range pillar DPS during safe opening windows (5000..5100 and 8000..8100)
                desired_x = (p.x <= b->x)
                    ? std::max(180.0f, std::min(560.0f, b->x - 210.0f + guy_var_off))
                    : std::max(240.0f, std::min(620.0f, b->x + 210.0f + guy_var_off));
            }
            bool about_to_rocket = (b->phase == 0 && b->y > 510.0f &&
                                    (b->max_hp - b->hp) >= 26 && std::fabs(b->x - p.x) < 150.0f);
            bool want_shoot = (b->sub_state == 1 && b->phase < 2 && !about_to_rocket);
            bool align = (want_shoot && b->y < 490.0f);
            float align_y = b->y - 24.0f;

            float min_x = 108.0f;
            float max_x = 692.0f;
            if (b->sub_state == 1 && b->phase == 2) {
                // Phase 2: GuyBouncingBullet tennis — stay on our side of GuyFirst (x=401)
                // and deflect the bounced bullet horizontally into GuyFirst!
                if (p.x < 400.0f) {
                    max_x = 320.0f;
                    desired_x = 220.0f;
                } else {
                    min_x = 480.0f;
                    desired_x = 580.0f;
                }
            }

            out_btn = step_combat(engine, min_x, max_x, 576.0f, desired_x, face,
                                  want_shoot, want_skip, align, align_y, true,
                                  0, 0, 0, 0, 0, 0);
            if (b->sub_state == 1 && b->phase == 2) {
                // When the unbounced bullet approaches our wall, hop slightly (~y=530) so it
                // bounces horizontally toward GuyFirst (401, 545) instead of hitting the floor!
                const RuntimeInstance* bb = find_boss(OBJ_GUY_BOUNCE_BULLET);
                if (bb && bb->param_i == 0) {
                    bool near_wall = (p.x < 400.0f) ? (bb->x < 120.0f) : (bb->x > 680.0f);
                    if (near_wall) {
                        bool on_ground = (std::fabs(p.y - 567.0f) < 2.5f && p.vspeed >= -0.05f);
                        if (on_ground) {
                            if (prev_jump_) out_btn &= ~BTN_JUMP;
                            else out_btn |= BTN_JUMP;
                        } else if (p.y > 535.0f && p.vspeed < 0.0f) {
                            out_btn |= BTN_JUMP;
                        } else {
                            out_btn &= ~BTN_JUMP;
                        }
                    }
                }
            }
            bool bullet_near = false;
            float eb_rx = ((b->phase == 0 && b->timer < 5045) || (b->phase == 1 && b->timer < 8100)) ? 150.0f : 300.0f;
            for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS; ++i) {
                const EnemyBullet& eb = engine.enemy_bullets_[i];
                if (eb.active && std::fabs(eb.x - p.x) < eb_rx && std::fabs(eb.y - p.y) < 260.0f) {
                    bullet_near = true;
                    break;
                }
            }
            if (align && !bullet_near && std::fabs(b->x - p.x) > 150.0f) {
                bool on_ground = (std::fabs(p.y - 567.0f) < 2.5f && p.vspeed >= -0.05f);
                if (on_ground) {
                    if (prev_jump_) out_btn &= ~BTN_JUMP;
                    else out_btn |= BTN_JUMP;
                } else if (p.y > align_y + 20.0f && p.djump && p.vspeed > -2.5f) {
                    if (prev_jump_) out_btn &= ~BTN_JUMP;
                    else out_btn |= BTN_JUMP;
                } else if (p.y > align_y + 6.0f && p.vspeed < 0.0f) {
                    out_btn |= BTN_JUMP;
                }
            }
            // When GuyFirst dashes on the floor (Phase 0/1), stay centered near x=400 and double-jump straight over him!
            bool airborne = (p.y < 564.0f);
            float dist_x = std::fabs(b->x - p.x);
            bool approaching = (b->x > p.x && b->hspeed < 0.0f) || (b->x < p.x && b->hspeed > 0.0f);
            if (b->sub_state == 1 && b->phase < 2 && b->y > 510.0f && std::fabs(b->hspeed) > 1.0f) {
                // Keep Kid centered near x=400 (258px from both turn-around walls x=141 and x=658)
                // Near timer 5500, GuyFirst rockets straight up at vspeed=-12.5 — shift away from his x!
                out_btn &= ~(BTN_LEFT | BTN_RIGHT);
                if (b->timer >= 5475) {
                    out_btn |= (b->hspeed > 0.0f) ? BTN_LEFT : BTN_RIGHT;
                } else {
                    if (p.x < 392.0f) out_btn |= BTN_RIGHT;
                    else if (p.x > 408.0f) out_btn |= BTN_LEFT;
                }
                if ((approaching && dist_x < 210.0f) || dist_x < 55.0f) {
                    if (!airborne) {
                        if (prev_jump_) out_btn &= ~BTN_JUMP;
                        else out_btn |= BTN_JUMP;
                    } else if (!p.djump && (p.vspeed >= 0.0f || p.y < 462.0f)) {
                        // Cap double-jump apex at ~455px so total air time (~44f) < GuyFirst's 51.8f round-trip!
                        out_btn &= ~BTN_JUMP;
                    } else if (p.djump && p.vspeed > -3.6f && prev_jump_) {
                        out_btn &= ~BTN_JUMP;
                    } else {
                        out_btn |= BTN_JUMP;
                    }
                } else {
                    // GuyFirst has passed or is far away: release jump so Kid lands quickly & resets djump!
                    out_btn &= ~BTN_JUMP;
                }
            }
        } else {
            const RuntimeInstance* b = find_boss(OBJ_GUY_HEAD);
            if (!b) { prev_jump_ = false; return 0u; }
            int face = (b->x >= p.x) ? 1 : -1;
            float base_x = (p.x < 400.0f) ? 245.0f : 555.0f;
            float desired_x = std::max(124.0f, std::min(676.0f, base_x + guy_var_off * 0.5f));
            out_btn = step_combat(engine, 108.0f, 692.0f, 1184.0f, desired_x, face,
                                  b->vulnerable, false, false, 1175.0f, true,
                                  0, 0, 0, 0, 0, 0);
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    prev_jump_ = false;
    return 0u;
}

} // namespace iwbtgr
