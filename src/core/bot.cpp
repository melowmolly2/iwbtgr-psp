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
        if (eb.sprite_id >= 0 && compute_bbox(assets, {eb.x, eb.y, 1.0f, 1.0f, eb.sprite_id, int(eb.image_index)}, r)) {
            haz[nhaz++] = {float(r.left), float(r.top), float(r.right), float(r.bottom), eb.hspeed, eb.vspeed, 13.0f};
        } else {
            haz[nhaz++] = {eb.x - 10.0f, eb.y - 10.0f, eb.x + 10.0f, eb.y + 10.0f, eb.hspeed, eb.vspeed, 13.0f};
        }
    }

    // 2. Collect nearby FLAG_KILLER instances
    for (size_t i = 0; i < insts.size() && nhaz < MAX_HAZ; ++i) {
        const RuntimeInstance& inst = insts[i];
        if (!inst.exists || !(inst.flags & FLAG_KILLER)) continue;
        int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
        if (sid < 0) continue;
        CollRect r;
        if (!compute_bbox(assets, {inst.x, inst.y, inst.xscale, inst.yscale, sid, int(inst.image_index)}, r)) {
            continue;
        }
        // Skip distant hazards to keep lookahead fast & focused (wider window for fast Phase 2 Bowser)
        float range = (inst.obj_type == OBJ_CLOWN_CAR) ? 340.0f : 260.0f;
        if (r.right < p.x - range || r.left > p.x + range ||
            r.bottom < p.y - range || r.top > p.y + range) {
            continue;
        }
        float hvx = inst.hspeed;
        float hvy = inst.vspeed;
        float hmargin = 14.0f;
        if (inst.obj_type == OBJ_CLOWN_CAR && inst.phase == 1) {
            // engine.cpp adds an extra 0.45x hspeed/vspeed delta in Bowser Phase 2
            hvx *= 1.45f;
            hvy *= 1.45f;
            hmargin = 18.0f;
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
        bool want_skip = (b->sub_state == 0);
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
            out_btn = step_combat(engine, 3334.0f, 3866.0f, 416.0f, target_x, face,
                                  b->vulnerable, want_skip, false, 407.0f, true,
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

    // 2. Bowser / Clown Car (rBowserBoss, room 10: floor x=64..736, y=512; ClownCar bottom ~ b->y + 81)
    if (rid == 10) {
        const RuntimeInstance* b = find_boss(OBJ_CLOWN_CAR);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0);
        // Move cleanly onto the arena floor after warping in at (16, 432)
        if (p.x < 70.0f) {
            prev_jump_ = false;
            return want_skip ? (BTN_RIGHT | BTN_SKIP) : BTN_RIGHT;
        }
        float dx = b->x - p.x;
        float adx = std::fabs(dx);
        int face = (dx >= 0.0f) ? 1 : -1;
        float desired_x = 150.0f;
        if (b->y <= 395.0f) {
            // High enough to walk safely underneath to the far side
            desired_x = (b->x < 400.0f) ? 650.0f : 150.0f;
        } else {
            // Bowser is low: hold Kid's current side away from him unless cornered
            bool cornered_left = (p.x < 140.0f && b->x < 240.0f);
            bool cornered_right = (p.x > 660.0f && b->x > 560.0f);
            if (cornered_left) desired_x = 650.0f;
            else if (cornered_right) desired_x = 150.0f;
            else desired_x = (p.x <= b->x) ? 96.0f : 700.0f;
        }
        bool align = (b->vulnerable && adx > 230.0f && b->y < 430.0f && b->y > 200.0f &&
                      engine.active_enemy_bullets() < 3);
        out_btn = step_combat(engine, 74.0f, 720.0f, 512.0f, desired_x, face,
                              b->vulnerable, want_skip, align, b->y, true,
                              0, 0, 0, 0, 0, 0);
        // Don't jump up into Bowser's Clown Car when walking directly underneath him
        if (adx < 170.0f && b->y < 410.0f && (out_btn & BTN_JUMP)) {
            bool ground_fire = false;
            for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS; ++i) {
                const EnemyBullet& eb = engine.enemy_bullets_[i];
                if (!eb.active) continue;
                if (eb.y > 460.0f && std::fabs(eb.x - p.x) < 110.0f) {
                    ground_fire = true;
                    break;
                }
            }
            if (!ground_fire) out_btn &= ~BTN_JUMP;
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 3. Kraidgief (rKraidgiefBoss, room 11: stay on safe left ledge x=0..96, y=672)
    if (rid == 11) {
        const RuntimeInstance* b = find_boss(OBJ_KRAIDGIEF);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0);
        out_btn = step_combat(engine, 24.0f, 84.0f, 672.0f, 54.0f, 1,
                              b->vulnerable, want_skip, false, 663.0f, true,
                              0, 0, 0, 0, 0, 0);
        // Cleanly hop over incoming ledge-height debris so Kid stays 0-death
        bool on_ground = (std::fabs(p.y - 663.0f) < 2.5f && p.vspeed >= -0.05f);
        bool debris_coming = false;
        for (int i = 0; i < GameEngine::MAX_ENEMY_BULLETS; ++i) {
            const EnemyBullet& eb = engine.enemy_bullets_[i];
            if (!eb.active) continue;
            if (eb.hspeed < -1.0f && eb.x > p.x - 24.0f && eb.x < p.x + 150.0f &&
                eb.y > 590.0f && eb.y < 695.0f) {
                debris_coming = true;
                break;
            }
        }
        if (debris_coming) {
            if (on_ground && prev_jump_) out_btn &= ~BTN_JUMP;
            else out_btn |= BTN_JUMP;
        } else {
            out_btn &= ~BTN_JUMP;
        }
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 4. Dracula (rDraculaBoss, room 12)
    if (rid == 12) {
        const RuntimeInstance* b = find_boss(OBJ_DRACULA_INTRO);
        if (!b) { prev_jump_ = false; return 0u; }
        bool want_skip = (b->sub_state == 0);
        int face = (b->x >= p.x) ? 1 : -1;
        float desired_x = 448.0f;
        if (b->flags & FLAG_VISIBLE) {
            desired_x = (b->x < 400.0f) ? 640.0f : 160.0f;
        }
        out_btn = step_combat(engine, 72.0f, 728.0f, 543.0f, desired_x, face,
                              b->vulnerable && (b->flags & FLAG_VISIBLE), want_skip, false, 534.0f, true,
                              0, 0, 0, 0, 0, 0);
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 5. Mecha Birdo (rMechaBirdoBoss, room 13)
    if (rid == 13) {
        const RuntimeInstance* b = find_boss(OBJ_MECHA_BIRDO);
        if (!b) { prev_jump_ = false; return 0u; }
        out_btn = step_combat(engine, 40.0f, 360.0f, 544.0f, 120.0f, 1,
                              b->vulnerable, false, false, 535.0f, true,
                              0, 0, 0, 0, 0, 0);
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 6. Mother Brain (rMetroid, room 5, bridge x=608..672, y=1536)
    if (rid == 5) {
        const RuntimeInstance* b = find_boss(OBJ_MOTHER_BRAIN);
        if (!b) { prev_jump_ = false; return 0u; }
        out_btn = step_combat(engine, 616.0f, 658.0f, 1536.0f, 636.0f, -1,
                              true, false, false, 1527.0f, true,
                              0, 0, 0, 0, 0, 0);
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 7. Mecha Dragon (rGuyRoad, room 9, platform x=24064..24288, y=512; flat floor extends left to x=14976)
    if (rid == 9) {
        const RuntimeInstance* b = find_boss(OBJ_DRAGON);
        if (!b) { prev_jump_ = false; return 0u; }
        int face = (b->x >= p.x) ? 1 : -1;
        bool boss_rush_pos = (b->x >= 24400.0f);
        float left_x = boss_rush_pos ? 24076.0f : 22840.0f;
        float pref_x = boss_rush_pos ? 24140.0f :
                       std::max(22860.0f, std::min(24140.0f, b->x - 300.0f));
        bool overhead = (std::fabs(b->x - p.x) < 240.0f);
        int tmod = b->timer % 60;
        bool align = (!overhead && b->vulnerable && b->y < 460.0f &&
                      engine.active_enemy_bullets() < 2 && (tmod < 20 || tmod > 36));
        out_btn = step_combat(engine, left_x, 24274.0f, 512.0f, pref_x, face,
                              b->vulnerable, false, align, 300.0f, true,
                              0, 0, 0, 0, 0, 0);
        prev_jump_ = (out_btn & BTN_JUMP) != 0;
        return out_btn;
    }

    // 8. The Guy (rGuyBoss, room 18: pillars at x=64..96 and x=704..736)
    if (rid == 18) {
        if (p.y < 608.0f) {
            const RuntimeInstance* b = find_boss(OBJ_GUY_FIRST);
            if (!b) { prev_jump_ = false; return 0u; }
            bool want_skip = (b->sub_state == 0);
            // Kid spawns on upper-left ledge (16,432) above the pillar (64..96, y=480)
            if (p.x < 106.0f && p.y < 490.0f) {
                prev_jump_ = false;
                return want_skip ? (BTN_RIGHT | BTN_SKIP) : BTN_RIGHT;
            }
            int face = (b->x >= p.x) ? 1 : -1;
            // Anchor on the side Kid is already on (don't flip across GuyFirst at x=400!)
            float desired_x = (p.x <= b->x) ? 140.0f : 660.0f;
            out_btn = step_combat(engine, 108.0f, 692.0f, 576.0f, desired_x, face,
                                  b->vulnerable, want_skip, false, 567.0f, true,
                                  0, 0, 0, 0, 0, 0);
            // When GuyFirst approaches within 250px, immediately jump + early double-jump high over him
            bool airborne = (p.y < 564.0f);
            float dist_x = std::fabs(b->x - p.x);
            bool approaching = (b->x > p.x && b->hspeed < 0.0f) || (b->x < p.x && b->hspeed > 0.0f);
            if (b->sub_state == 1 &&
                ((approaching && dist_x < 250.0f) || (airborne && dist_x < 150.0f) || dist_x < 120.0f)) {
                bool cross_right = (b->hspeed < 0.0f) || (b->hspeed == 0.0f && b->x < 400.0f);
                out_btn &= ~(BTN_LEFT | BTN_RIGHT);
                out_btn |= cross_right ? BTN_RIGHT : BTN_LEFT;
                if (!airborne) {
                    if (prev_jump_) out_btn &= ~BTN_JUMP;
                    else out_btn |= BTN_JUMP;
                } else if (p.djump && p.y < 535.0f && p.y > 460.0f && p.vspeed > -4.5f && prev_jump_) {
                    out_btn &= ~BTN_JUMP; // 1-frame release for early high double-jump rising edge
                } else {
                    out_btn |= BTN_JUMP;
                }
            }
        } else {
            const RuntimeInstance* b = find_boss(OBJ_GUY_HEAD);
            if (!b) { prev_jump_ = false; return 0u; }
            int face = (b->x >= p.x) ? 1 : -1;
            float desired_x = (p.x < 400.0f) ? 180.0f : 620.0f;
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
