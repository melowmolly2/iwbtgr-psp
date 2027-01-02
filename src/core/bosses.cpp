#include "engine.h"
#include "collision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace iwbtgr {

namespace {

static const float kPi = 3.14159265358979323846f;

inline float mmf_speed(float v) { return v * 0.125f; }
inline float mmf_pinball(float v) { return v * 0.1f; }
inline float mmf_dir_rad(float d32) { return d32 * (kPi / 16.0f); }
inline float lerpf(float a, float b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return a + (b - a) * t;
}

struct PathPt {
    float x, y;
};

// Evaluates a polyline path at normalized t in [0, 1]
static void eval_polyline(const PathPt* pts, int count, float t, float& out_x, float& out_y) {
    if (count <= 0) { out_x = 0.0f; out_y = 0.0f; return; }
    if (count == 1 || t <= 0.0f) { out_x = pts[0].x; out_y = pts[0].y; return; }
    if (t >= 1.0f) { out_x = pts[count - 1].x; out_y = pts[count - 1].y; return; }

    float total = 0.0f;
    float seg[16];
    int nseg = count - 1;
    if (nseg > 16) nseg = 16;
    for (int i = 0; i < nseg; ++i) {
        float dx = pts[i + 1].x - pts[i].x;
        float dy = pts[i + 1].y - pts[i].y;
        seg[i] = std::sqrt(dx * dx + dy * dy);
        total += seg[i];
    }
    if (total <= 0.0001f) { out_x = pts[0].x; out_y = pts[0].y; return; }
    float target = t * total;
    float acc = 0.0f;
    for (int i = 0; i < nseg; ++i) {
        if (acc + seg[i] >= target || i == nseg - 1) {
            float local = (seg[i] > 0.0001f) ? (target - acc) / seg[i] : 0.0f;
            out_x = lerpf(pts[i].x, pts[i + 1].x, local);
            out_y = lerpf(pts[i].y, pts[i + 1].y, local);
            return;
        }
        acc += seg[i];
    }
    out_x = pts[count - 1].x;
    out_y = pts[count - 1].y;
}

static uint32_t rgba_col(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16) | (uint32_t(a) << 24);
}

// GM8.2 paths (exact points from paths/*/points.txt)
static const PathPt kBowserSwoosh[6] = {
    {0.0f, 0.0f}, {-81.0f, 145.0f}, {-212.0f, 221.0f},
    {-339.0f, 221.0f}, {-474.0f, 135.0f}, {-559.0f, 0.0f}
};
static const PathPt kBowserDash[7] = {
    {0.0f, 7.0f}, {-58.0f, 280.0f}, {-58.0f, 280.0f},
    {559.0f, 280.0f}, {559.0f, 280.0f}, {559.0f, 20.0f}, {559.0f, 0.0f}
};
static const PathPt kWilyHover[7] = {
    {704.0f, 246.0f}, {588.0f, 307.0f}, {497.0f, 252.0f},
    {376.0f, 302.0f}, {284.0f, 261.0f}, {182.0f, 304.0f}, {75.0f, 260.0f}
};
static const PathPt kGuyJump[9] = {
    {724.0f, 447.0f}, {680.0f, 298.0f}, {608.0f, 209.0f},
    {508.0f, 132.0f}, {393.0f, 93.0f}, {289.0f, 123.0f},
    {189.0f, 221.0f}, {114.0f, 287.0f}, {61.0f, 444.0f}
};

static const float kDracCols[7] = {112.0f, 208.0f, 304.0f, 400.0f, 496.0f, 592.0f, 688.0f};

} // namespace

void GameEngine::spawn_boss_eb_ex(float ex, float ey, float vx, float vy, int sid,
                                  float xs, float ys, uint8_t kind, float aux) {
    if (sid < 0) return;
    for (int bi = 0; bi < MAX_ENEMY_BULLETS; ++bi) {
        if (!enemy_bullets_[bi].active) {
            EnemyBullet& eb = enemy_bullets_[bi];
            eb.active = true;
            eb.x = ex;
            eb.y = ey;
            eb.hspeed = vx;
            eb.vspeed = vy;
            eb.xscale = xs;
            eb.yscale = ys;
            eb.angle = 0.0f;
            eb.sprite_id = sid;
            eb.image_index = 0.0f;
            eb.kind = kind;
            eb.timer = 0;
            eb.aux = aux;
            break;
        }
    }
}

RuntimeInstance& GameEngine::queue_boss_subobject(uint16_t obj_type, float x, float y,
                                                  int spr_id, float xs, float ys,
                                                  uint16_t flags, int16_t depth) {
    RuntimeInstance inst;
    std::memset(&inst, 0, sizeof(inst));
    inst.hex_id = next_spawn_hex_++;
    inst.obj_type = obj_type;
    inst.sprite_id = int16_t(spr_id);
    inst.mask_id = -1;
    inst.depth = depth;
    inst.flags = flags;
    inst.x = x;
    inst.y = y;
    inst.xstart = x;
    inst.ystart = y;
    inst.xprevious = x;
    inst.yprevious = y;
    inst.xscale = xs;
    inst.yscale = ys;
    inst.warp_room_id = -1;
    inst.exists = true;
    inst.active = true;
    inst.target_tile_idx = -1;
    for (int a = 0; a < 4; ++a) inst.alarm[a] = -1;
    pending_spawns_.push_back(inst);
    return pending_spawns_.back();
}

// ============================================================================
// Boss #2: Dracula (DraculaIntro.gml + Dracula.gml + DraculasFace.gml + Deadcula.gml)
// ============================================================================
void GameEngine::step_boss_dracula(RuntimeInstance& inst) {
    if (inst.sub_state == 0) {
        // DraculaIntro.gml (skippable with BTN_SKIP -> timer=1900)
        if ((pressed_ & BTN_SKIP) && inst.timer < 1900) {
            if (inst.timer < 1645) {
                int gsid = (spr_drac_glass_ >= 0) ? spr_drac_glass_ : spr_cherry_;
                RuntimeInstance& gl = queue_boss_subobject(
                    OBJ_DRAC_GLASS, 430.0f, 360.0f, gsid, 3.0f, 3.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                float dx = player_.x - 430.0f;
                float dy = player_.y - 360.0f;
                float t = 34.0f;
                gl.hspeed = dx / t;
                gl.vspeed = (dy - 0.5f * 0.25f * t * t) / t;
            }
            inst.timer = 1900;
            inst.image_index = 1.0f;
        }
        if (inst.timer == 1645) {
            int gsid = (spr_drac_glass_ >= 0) ? spr_drac_glass_ : spr_cherry_;
            RuntimeInstance& gl = queue_boss_subobject(
                OBJ_DRAC_GLASS, 430.0f, 360.0f, gsid, 3.0f, 3.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
            float dx = player_.x - 430.0f;
            float dy = player_.y - 360.0f;
            float t = 34.0f;
            gl.hspeed = dx / t;
            gl.vspeed = (dy - 0.5f * 0.25f * t * t) / t;
            inst.image_index = 1.0f;
        }
        if (inst.timer >= 2000) {
            inst.sub_state = 1;
            inst.timer = 95;
            plat_play_bgm("draculafight");
            if (spr_dracula_ >= 0) inst.sprite_id = spr_dracula_;
            inst.xscale = 3.0f;
            inst.yscale = 3.0f;
            inst.y = 543.0f;
            inst.image_speed = 0.0f;
            inst.image_index = 0.0f;
            inst.flags &= ~FLAG_VISIBLE;
            inst.flags &= ~FLAG_KILLER;
            inst.vulnerable = false;
            return;
        }
        ++inst.timer;
    } else if (inst.sub_state == 1 && player_.alive) {
        // Dracula.gml Step_0
        if (inst.timer == 100) {
            inst.x = kDracCols[next_rng() % 7];
            inst.xscale = (player_.x < inst.x) ? -3.0f : 3.0f;
            inst.flags |= FLAG_VISIBLE;
            inst.vulnerable = false;
            inst.flags &= ~FLAG_KILLER;
            plat_play_sfx("teleport");
        }
        if (inst.timer == 150) {
            inst.vulnerable = true;
            inst.flags |= FLAG_KILLER;
        }
        if (inst.timer == 206) {
            inst.image_speed = 0.20f;
        }
        // Attack fires when animation crosses frame 6 (approx timer == 236)
        if (inst.timer == 236) {
            inst.image_speed = 0.0f;
            if (inst.image_index < 6.0f) inst.image_index = 6.0f;
            float dir = (inst.xscale >= 0.0f) ? 1.0f : -1.0f;
            float ax = inst.x - 29.0f * dir;
            float ay = inst.y - 115.0f;
            uint32_t choice = next_rng() % 100;
            if (choice < 30) {
                // 6-apple horizontal volley (DracHorizApple)
                spawn_boss_eb_ex(inst.x, inst.y - 10.0f,  mmf_speed(30.0f) * dir, 0.0f, spr_cherry_);
                spawn_boss_eb_ex(inst.x, inst.y - 42.0f,  mmf_speed(30.0f) * dir, 0.0f, spr_cherry_);
                spawn_boss_eb_ex(inst.x, inst.y - 110.0f, mmf_speed(40.0f) * dir, 0.0f, spr_cherry_);
                spawn_boss_eb_ex(inst.x, inst.y - 142.0f, mmf_speed(40.0f) * dir, 0.0f, spr_cherry_);
                spawn_boss_eb_ex(inst.x, inst.y - 200.0f, mmf_speed(50.0f) * dir, 0.0f, spr_cherry_);
                spawn_boss_eb_ex(inst.x, inst.y - 232.0f, mmf_speed(50.0f) * dir, 0.0f, spr_cherry_);
            } else if (choice < 50) {
                // DracMoon
                float mdir = (player_.x < inst.x) ? -1.0f : 1.0f;
                spawn_boss_eb_ex(inst.x, inst.y - 100.0f, mmf_speed(20.0f) * mdir, 0.0f,
                                 spr_cherry_, 2.5f, 2.5f, 3, 0.0f);
            } else if (choice < 70) {
                // 7 falling DracFireballs across columns 112..688
                int fsid = (spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_;
                for (int c = 0; c < 7; ++c) {
                    spawn_boss_eb_ex(kDracCols[c], -6.0f, 0.0f, 4.5f, fsid);
                }
            } else if (choice < 80) {
                // DracDeathSpiral spawner
                queue_boss_subobject(OBJ_DRAC_SPIRAL, ax, ay, spr_cherry_, 1.5f, 1.5f,
                                     FLAG_VISIBLE | FLAG_KILLER, -8);
            } else if (choice < 90) {
                // DracHomingApple (kind=1, 400 frames)
                spawn_boss_eb_ex(ax, ay, 0.0f, 0.0f, spr_cherry_, 1.4f, 1.4f, 1, 0.0f);
            } else {
                // DracOrbiter pair (kind=2, cosine wave ver=+1 / -1)
                spawn_boss_eb_ex(ax, ay, mmf_speed(40.0f) * dir, 0.0f, spr_cherry_, 1.2f, 1.2f, 2, ay);
                spawn_boss_eb_ex(ax, ay, mmf_speed(40.0f) * dir, 0.0f, spr_cherry_, 1.2f, 1.2f, 2, -ay);
            }
        }
        bool spiral_alive = false;
        for (size_t k = 0; k < instances_.size(); ++k) {
            if (instances_[k].exists && instances_[k].obj_type == OBJ_DRAC_SPIRAL) {
                spiral_alive = true;
                break;
            }
        }
        if (inst.timer == 300 && !spiral_alive) {
            inst.timer = 500;
        }
        if (inst.timer >= 500 && inst.image_index > 0.0f) {
            inst.image_index = std::max(0.0f, inst.image_index - 0.30f);
        }
        if (inst.timer >= 523) {
            inst.flags &= ~FLAG_VISIBLE;
            inst.flags &= ~FLAG_KILLER;
            inst.vulnerable = false;
            inst.image_index = 0.0f;
            inst.timer = 0;
        }
        ++inst.timer;
    } else if (inst.sub_state == 2) {
        // Deadcula.gml: teleport to center x=399 -> sprDraculasTrueForm (Waddle Dee) -> 1 hit to win
        ++inst.timer;
        if (inst.timer == 40) {
            inst.x = 399.0f;
            inst.y = 543.0f;
            inst.flags |= FLAG_VISIBLE;
            inst.flags &= ~FLAG_KILLER;
        }
        if (inst.timer == 120) {
            if (spr_drac_true_form_ >= 0) inst.sprite_id = spr_drac_true_form_;
            inst.xscale = 4.0f;
            inst.yscale = 4.0f;
            inst.image_index = 0.0f;
            inst.image_speed = 0.0f;
            inst.vulnerable = true;
        }
    } else if (inst.sub_state == 3) {
        // Waddle Dee death animation -> award orb
        ++inst.timer;
        if (inst.timer >= 35) {
            inst.exists = false;
            on_boss_defeated(ORB_DRACULA, "DRACULA DEFEATED!", 6, true, 2464.0f, 1072.0f);
        }
    }
}

// ============================================================================
// Boss #3: Mecha Birdo (MechaBirdo.gml + MechaHitbox1/2/3 + MechaEgg + FlyGuy)
// ============================================================================
void GameEngine::step_boss_birdo(RuntimeInstance& inst) {
    if (inst.sub_state == 1 && player_.alive) {
        if (inst.x > 620.0f) inst.x = std::max(620.0f, inst.x - 0.4f);

        // Mouth opening animation (image_speed == 0.15f when shooting egg)
        if (inst.image_speed > 0.0f) {
            const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
            int nf = sa ? int(sa->frames.size()) : 2;
            if (nf < 2) nf = 2;
            if (inst.image_index + inst.image_speed >= float(nf)) {
                inst.image_index = 0.0f;
                inst.image_speed = 0.0f;
                // Spawn MechaEgg (walkable platform in all phases; Phase 3 front/bottom EggHitbox kills)
                int esid = (spr_egg_ >= 0) ? spr_egg_ : spr_snifit_bullet_;
                RuntimeInstance& egg = queue_boss_subobject(
                    OBJ_MECHA_EGG, std::floor(inst.x - 235.0f + 0.5f),
                    std::floor(inst.y - 447.0f + 0.5f),
                    esid, 1.0f, 1.0f,
                    FLAG_VISIBLE | FLAG_PLATFORM, 700);
                egg.hspeed = (inst.phase >= 2) ? -3.0f : -1.0f;
                egg.phase = inst.phase;
                plat_play_sfx("spitfire");
            }
        } else {
            // Vertical oscillation scaled by phase when mouth closed
            inst.y += float(inst.param_i) * float(inst.phase);
            if (inst.y < 739.0f) inst.param_i = 1;
            if (inst.y > 963.0f) inst.param_i = -1;
        }

        // Update active MechaEgg speeds on phase change
        float cur_eggspeed = (inst.phase >= 2) ? -3.0f : -1.0f;
        for (size_t k = 0; k < instances_.size(); ++k) {
            if (instances_[k].exists && instances_[k].obj_type == OBJ_MECHA_EGG) {
                instances_[k].hspeed = cur_eggspeed;
            }
        }

        // Alarm[0]: Egg fire cadence (P1: 7s=350f, P2: 3s=150f, P3: 2s=100f)
        if (--inst.timer <= 0) {
            inst.image_speed = 0.15f;
            inst.timer = (inst.phase == 1) ? 350 : (inst.phase == 2 ? 150 : 100);
        }

        // Alarm[1]: Phase 2 dual BirdoLaza eye lasers (every 4s = 200f when mouth closed)
        if (inst.phase == 2 && inst.image_speed == 0.0f && (inst.alarm[1] <= 0)) {
            int lsid = (spr_laza_ >= 0) ? spr_laza_ : ((spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_);
            spawn_boss_eb_ex(inst.x - 50.0f, inst.y - 570.0f, mmf_speed(-75.0f), 0.0f, lsid);
            spawn_boss_eb_ex(inst.x + 10.0f, inst.y - 546.0f, mmf_speed(-75.0f), 0.0f, lsid);
            plat_play_sfx("quicklaser");
            inst.alarm[1] = 200;
        }

        // Alarm[2]: FlyGuy spawns (P1 once x==620 every 550f, P3 every 400f)
        if (inst.alarm[2] <= 0) {
            int fsid = (spr_fly_guy_ >= 0) ? spr_fly_guy_ : spr_cherry_;
            if (inst.phase == 1 && inst.x <= 620.5f) {
                static const float fy1[3] = {362.0f, 422.0f, 486.0f};
                for (int fi = 0; fi < 3; ++fi) {
                    RuntimeInstance& fg = queue_boss_subobject(
                        OBJ_FLY_GUY, 784.0f, fy1[fi], fsid, -2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, 0);
                    fg.vspeed = -mmf_speed(45.0f);
                }
                inst.alarm[2] = 550;
            } else if (inst.phase == 3) {
                static const float fy3[4] = {362.0f, 422.0f, 486.0f, 537.0f};
                for (int fi = 0; fi < 4; ++fi) {
                    RuntimeInstance& fg = queue_boss_subobject(
                        OBJ_FLY_GUY, 784.0f, fy3[fi], fsid, -2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, 0);
                    fg.vspeed = -mmf_speed(45.0f);
                }
                inst.alarm[2] = 400;
            } else {
                inst.alarm[2] = 60;
            }
        }
    } else if (inst.sub_state == 2) {
        // Falling KO (y += 2 until y > 1507)
        inst.image_index = 0.0f;
        inst.image_speed = 0.0f;
        inst.y += 2.0f;
        if (inst.y > 1507.0f) {
            inst.exists = false;
            on_boss_defeated(ORB_BIRDO, "MECHA BIRDO DEFEATED!", 6, true, 32.0f, 976.0f);
        }
    }
}

// ============================================================================
// Boss #4: Bowser -> Wart -> Dr. Wily (ClownCar.gml)
// ============================================================================
void GameEngine::step_boss_clown_car(RuntimeInstance& inst) {
    // Upper driver collision box (ClownCar.gml: collision_rectangle(x-48, y-180, x+48, y-84, player))
    if (player_.alive && inst.sub_state == 1) {
        if (player_.x + 6.0f >= inst.x - 48.0f && player_.x - 6.0f <= inst.x + 48.0f &&
            player_.y + 9.0f >= inst.y - 180.0f && player_.y - 12.0f <= inst.y - 84.0f) {
            kill_player();
            return;
        }
    }

    if (inst.phase == 0) {
        // ---------------- PHASE 0: BOWSER ----------------
        if (inst.sub_state == 0) {
            // Intro (timer 0..675, skippable with BTN_SKIP)
            if (pressed_ & BTN_SKIP) {
                inst.timer = 675;
                inst.vspeed = 0.0f;
                inst.y = 208.5f;
            }
            if (inst.timer == 0) {
                inst.x = 672.0f;
                inst.y = -204.0f;
                inst.vspeed = mmf_speed(6.0f);
            }
            if (inst.timer == 550) {
                inst.vspeed = 0.0f;
                inst.y = 208.5f;
            }
            if (inst.timer >= 675) {
                inst.sub_state = 1;
                plat_play_bgm("bowsernormal");
                inst.vspeed = 0.0f;
                inst.y = 208.5f;
                inst.x = 672.0f;
                inst.xstart = 672.0f;
                inst.ystart = 208.5f;
                inst.param_i = 0; // 0=swoosh forward, 1=pause left, 2=swoosh back, 3=pause right, 4=dash
                inst.alarm[0] = 25;
                inst.alarm[1] = 0; // path progress (0..1000)
                inst.vulnerable = false; // Phase 0 hurt only by BowserExplosion
            }
        } else if (inst.sub_state == 1 && player_.alive) {
            if (inst.param_i == 0 || inst.param_i == 2) {
                // pBowserSwoosh: speed = 12.5 * 0.5 = 6.25 px/f over ~730px -> ~117 frames (delta ~9/frame out of 1000)
                if (inst.alarm[0] > 0) {
                    --inst.alarm[0];
                } else {
                    int step = (inst.param_i == 0) ? 9 : -9;
                    inst.alarm[1] += step;
                    if (inst.alarm[1] >= 1000) {
                        inst.alarm[1] = 1000;
                        inst.param_i = 2;
                        inst.alarm[0] = 25;
                        inst.xscale = 3.0f;
                    } else if (inst.alarm[1] <= 0) {
                        inst.alarm[1] = 0;
                        inst.xscale = -3.0f;
                        if (inst.timer >= 1100) {
                            inst.param_i = 4; // transition to pBowserDash
                            inst.alarm[1] = 0;
                        } else {
                            inst.param_i = 0;
                            inst.alarm[0] = 25;
                        }
                    }
                    float ox = 0.0f, oy = 0.0f;
                    eval_polyline(kBowserSwoosh, 6, float(inst.alarm[1]) / 1000.0f, ox, oy);
                    float nx = inst.xstart + ox;
                    float ny = inst.ystart + oy;
                    if (nx > inst.x + 0.1f) inst.xscale = 3.0f;
                    else if (nx < inst.x - 0.1f) inst.xscale = -3.0f;
                    inst.x = nx;
                    inst.y = ny;
                }
            } else if (inst.param_i == 4) {
                // pBowserDash: low horizontal dash across arena (~1200px @ ~10px/f -> delta 8/frame)
                inst.alarm[1] += 8;
                if (inst.alarm[1] >= 1000) {
                    inst.alarm[1] = 0;
                    inst.x = inst.xstart;
                    inst.y = 208.5f;
                    inst.xscale = -3.0f;
                    inst.param_i = 0;
                    inst.alarm[0] = 25;
                    inst.timer = 690;
                    // Drop BowserBomb at (711, 118)
                    int bsid = (spr_bowser_bomb_ >= 0) ? spr_bowser_bomb_ : spr_cherry_;
                    RuntimeInstance& bomb = queue_boss_subobject(
                        OBJ_BOWSER_BOMB, 710.0f, 118.0f, bsid, 3.0f, 3.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                    float a = mmf_dir_rad(29.0f);
                    float spd = mmf_pinball(20.0f);
                    bomb.hspeed = std::cos(a) * spd;
                    bomb.vspeed = -std::sin(a) * spd;
                    bomb.param_i = 25; // grav * 100
                } else {
                    float ox = 0.0f, oy = 0.0f;
                    eval_polyline(kBowserDash, 7, float(inst.alarm[1]) / 1000.0f, ox, oy);
                    float nx = inst.xstart + ox;
                    float ny = 208.5f + oy;
                    if (nx > inst.x + 0.1f) inst.xscale = 3.0f;
                    else if (nx < inst.x - 0.1f) inst.xscale = -3.0f;
                    inst.x = nx;
                    inst.y = ny;
                }
            }
        } else if (inst.sub_state == 2) {
            // Bowser defeated spin -> transition to Phase 1 (Wart)
            inst.angle += 45.0f;
            if (inst.timer >= 2200 && player_.alive) {
                inst.x = 704.0f;
                inst.y = -204.0f;
                inst.hspeed = 0.0f;
                inst.vspeed = mmf_speed(6.0f);
                inst.phase = 1;
                inst.sub_state = 0;
                inst.angle = 0.0f;
                inst.xscale = -3.0f;
                inst.vulnerable = false;
                plat_play_bgm("bowserfast (2)");
                banner_text_ = "PHASE 2: WART!";
                banner_timer_ = 90;
            }
        }
    } else if (inst.phase == 1) {
        // ---------------- PHASE 1: WART ----------------
        if (inst.sub_state == 0) {
            if (inst.timer > 2300 && (pressed_ & BTN_SKIP) && inst.timer < 2925) {
                inst.timer = 2925;
                inst.vspeed = 0.0f;
                inst.y = 246.0f;
            }
            if (inst.timer == 2800) {
                inst.vspeed = 0.0f;
                inst.y = 246.0f;
            }
            if (inst.timer >= 2975) {
                inst.sub_state = 1;
                inst.vspeed = 0.0f;
                inst.y = 246.0f;
                float a = mmf_dir_rad(20.0f);
                float spd = mmf_speed(40.0f);
                inst.hspeed = std::cos(a) * spd;
                inst.vspeed = -std::sin(a) * spd;
                inst.param_i = 0;
            }
        } else if (inst.sub_state == 1 && player_.alive) {
            if (inst.timer < 3900) {
                float spd = mmf_speed(40.0f);
                if (inst.y + 108.0f >= 512.0f) {
                    float a = mmf_dir_rad((inst.hspeed < 0.0f) ? 12.0f : 4.0f);
                    inst.hspeed = std::cos(a) * spd;
                    inst.vspeed = -std::sin(a) * spd;
                }
                if (inst.x - 96.0f <= 0.0f) {
                    float a = mmf_dir_rad(28.0f);
                    inst.hspeed = std::cos(a) * spd;
                    inst.vspeed = -std::sin(a) * spd;
                }
                if (inst.x + 96.0f >= 800.0f) {
                    float a = mmf_dir_rad(21.0f);
                    inst.hspeed = std::cos(a) * spd;
                    inst.vspeed = -std::sin(a) * spd;
                }
                if (inst.y - 180.0f <= 32.0f) {
                    float a = mmf_dir_rad((inst.hspeed < 0.0f) ? 21.0f : 28.0f);
                    inst.hspeed = std::cos(a) * spd;
                    inst.vspeed = -std::sin(a) * spd;
                }
                inst.xscale = (inst.hspeed < 0.0f) ? -3.0f : 3.0f;
            } else if (inst.timer == 3900) {
                inst.xstart = inst.x;
                inst.ystart = inst.y;
                inst.hspeed = 0.0f;
                inst.vspeed = 0.0f;
            } else if (inst.timer < 4000) {
                float t = float(inst.timer - 3900) / 100.0f;
                inst.x = lerpf(inst.xstart, 672.0f, t);
                inst.y = lerpf(inst.ystart, 176.0f, t);
                inst.xscale = 3.0f;
            } else if (inst.timer == 4000) {
                inst.x = 672.0f;
                inst.y = 176.0f;
                inst.xstart = inst.x;
                inst.ystart = inst.y;
            } else if (inst.timer <= 4030) {
                inst.xscale = -3.0f;
                float t = float(inst.timer - 4000) / 30.0f;
                inst.y = lerpf(inst.ystart, 416.0f, t);
            } else if (inst.timer == 4050) {
                // Spawn WartBanzai (50 HP)
                int bsid = (spr_wart_banzai_ >= 0) ? spr_wart_banzai_ : spr_cherry_;
                RuntimeInstance& bz = queue_boss_subobject(
                    OBJ_WART_BANZAI, inst.x - 35.0f, inst.y - 95.0f, bsid,
                    3.0f, 3.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                bz.hspeed = -mmf_speed(3.0f);
                bz.hp = 50;
                bz.max_hp = 50;
                bz.vulnerable = true;
            } else if (inst.timer > 4050) {
                bool banzai_alive = false;
                bool exp_alive = false;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (!instances_[k].exists) continue;
                    if (instances_[k].obj_type == OBJ_WART_BANZAI) banzai_alive = true;
                    if (instances_[k].obj_type == OBJ_BOWSER_EXPLOSION) exp_alive = true;
                }
                if (!banzai_alive && !exp_alive) {
                    if (inst.param_i == 0) {
                        inst.param_i = 1;
                        inst.timer = 4100;
                    } else if (inst.timer >= 4250) {
                        inst.sub_state = 2;
                        inst.vspeed = -8.0f;
                        inst.timer = 5150;
                    }
                }
            }
        } else if (inst.sub_state == 2) {
            // Wart defeated spin -> transition to Phase 2 (Dr. Wily)
            inst.angle -= 45.0f;
            if (inst.timer >= 5200 && player_.alive) {
                inst.x = 704.0f;
                inst.y = -204.0f;
                inst.hspeed = 0.0f;
                inst.vspeed = mmf_speed(6.0f);
                inst.phase = 2;
                inst.sub_state = 0;
                inst.angle = 0.0f;
                inst.xscale = -3.0f;
                inst.hp = 18;
                inst.max_hp = 18;
                inst.vulnerable = false;
                plat_play_bgm("bowserfastest");
                banner_text_ = "PHASE 3: DR. WILY!";
                banner_timer_ = 90;
            }
        }
    } else if (inst.phase == 2) {
        // ---------------- PHASE 2: DR. WILY ----------------
        if (inst.sub_state == 0) {
            if (inst.timer > 5300 && (pressed_ & BTN_SKIP) && inst.timer < 5975) {
                inst.timer = 5975;
                inst.vspeed = 0.0f;
                inst.y = 246.0f;
            }
            if (inst.timer == 5800) {
                inst.vspeed = 0.0f;
                inst.y = 246.0f;
            }
            if (inst.timer >= 6100) {
                inst.sub_state = 1;
                inst.vspeed = 0.0f;
                inst.x = 704.0f;
                inst.y = 246.0f;
                inst.vulnerable = true;
                inst.alarm[1] = 0; // pWilyHover progress
                inst.param_i = 1;  // +1 forward, -1 reverse
            }
        } else if (inst.sub_state == 1 && player_.alive) {
            if (inst.timer < 7000) {
                // Follow pWilyHover ping-pong (~660px @ 6.25px/f -> delta 9/frame out of 1000)
                inst.alarm[1] += inst.param_i * 9;
                if (inst.alarm[1] >= 1000) { inst.alarm[1] = 1000; inst.param_i = -1; }
                if (inst.alarm[1] <= 0) { inst.alarm[1] = 0; inst.param_i = 1; }
                float nx = 704.0f, ny = 246.0f;
                eval_polyline(kWilyHover, 7, float(inst.alarm[1]) / 1000.0f, nx, ny);
                if (nx > inst.x + 0.1f) inst.xscale = 3.0f;
                else if (nx < inst.x - 0.1f) inst.xscale = -3.0f;
                inst.x = nx;
                inst.y = ny;

                if (inst.timer >= 6110 && (inst.timer % 75 == 0)) {
                    int fsid = (spr_wily_fireball_ >= 0) ? spr_wily_fireball_ : spr_fireball_;
                    RuntimeInstance& wf = queue_boss_subobject(
                        OBJ_WILY_FIREBALL, inst.x, inst.y + 96.0f, fsid,
                        2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                    wf.vspeed = mmf_speed(20.0f);
                }
            } else if (inst.timer == 7000) {
                inst.xstart = inst.x;
                inst.ystart = inst.y;
            } else if (inst.timer <= 7040) {
                float t = float(inst.timer - 7000) / 40.0f;
                inst.x = lerpf(inst.xstart, 704.0f, t);
                inst.y = lerpf(inst.ystart, 246.0f, t);
            } else if (inst.timer == 7100) {
                // Drop WilyBall (rolls left; shooting it deflects bullets upward!)
                int bsid = (spr_wily_ball_ >= 0) ? spr_wily_ball_ : spr_cherry_;
                RuntimeInstance& wb = queue_boss_subobject(
                    OBJ_WILY_BALL, inst.x, inst.y - 22.0f, bsid,
                    3.0f, 3.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                wb.vspeed = mmf_speed(60.0f);
            } else if (inst.timer >= 7180) {
                inst.timer = 6090;
            }
        } else if (inst.sub_state == 2) {
            // Dr. Wily defeated spin -> award ORB_BOWSER
            inst.angle -= 45.0f;
            if (inst.timer >= 10180 && player_.alive) {
                inst.exists = false;
                for (size_t bi = 0; bi < instances_.size(); ++bi) {
                    uint32_t bh = instances_[bi].hex_id;
                    if (bh == 0x00000FBBu || bh == 0x00388ECFu ||
                        bh == 0x0017766Eu || bh == 0x00395DB6u ||
                        bh == 0x00226B37u ||
                        instances_[bi].obj_type == OBJ_WILY_BALL ||
                        instances_[bi].obj_type == OBJ_WILY_FIRE_PILLAR) {
                        instances_[bi].exists = false;
                    }
                }
                on_boss_defeated(ORB_BOWSER, "BOWSER / WART / WILY DEFEATED!", 10, true, 832.0f, 496.0f);
                return;
            }
        }
    }

    ++inst.timer;
}

// ============================================================================
// Boss #5: Kraidgief (Kraidgief.gml + Blanka.gml + KGHadouken.gml)
// ============================================================================
void GameEngine::step_boss_kraidgief(RuntimeInstance& inst) {
    if (inst.sub_state == 0) {
        // Intro rise from y=896 to y=384 (skippable with BTN_SKIP after timer>=50)
        inst.flags &= ~FLAG_KILLER;
        if (inst.timer >= 50) {
            inst.y -= mmf_speed(8.0f);
            if (pressed_ & BTN_SKIP) inst.y = 384.0f;
        }
        if (inst.y <= 384.0f) {
            inst.y = 384.0f;
            inst.sub_state = 1;
            plat_play_bgm("Battle 3");
            plat_play_sfx("kraidgiefroar");
            inst.phase = 0;
            inst.timer = 2000;
            inst.flags |= FLAG_KILLER;
            inst.vulnerable = false;
            inst.param_i = 0; // walk_counter
        }
        ++inst.timer;
        return;
    }

    if (!player_.alive) {
        inst.hspeed = 0.0f;
        inst.vspeed = 0.0f;
        return;
    }

    inst.xscale = 5.5f;
    int damage = inst.max_hp - inst.hp;

    if (inst.phase == 0) {
        if (inst.timer == 2020) {
            inst.image_index = 0.0f;
            inst.image_speed = 0.0f;
            inst.vulnerable = true;
            inst.alarm[0] = 80;
        } else if (inst.timer == 2100) {
            inst.vulnerable = false;
            inst.image_index = 1.0f;
        } else if (inst.timer == 2150) {
            bool transition = (damage >= 15);
            if (transition) {
                inst.hspeed = mmf_speed(41.0f);
            } else {
                inst.hspeed = (inst.x <= 180.0f) ? mmf_speed(41.0f) : -mmf_speed(41.0f);
            }
            inst.image_speed = 0.30f;
        } else if (inst.timer >= 2200 && damage < 15) {
            inst.hspeed = 0.0f;
            inst.image_speed = 0.0f;
            // Chop/Punch debris attack
            int dsid = (spr_kraidgief_debris_ >= 0) ? spr_kraidgief_debris_ : spr_cherry_;
            if (inst.timer == 2210) {
                if (spr_kraidgief_punch_ >= 0) inst.sprite_id = spr_kraidgief_punch_;
                for (int di = 0; di < 3; ++di) {
                    float dx = 96.0f + float(next_rng() % 560);
                    spawn_boss_eb_ex(dx, 20.0f, 0.0f, 4.0f + float(di) * 0.6f, dsid);
                }
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_KRAIDGIEF_FALLING_SPIKE &&
                        !instances_[k].active && (next_rng() % 12u) == 0u) {
                        instances_[k].active = true;
                    }
                }
            }
            if (inst.timer >= 2255) {
                if (spr_kraidgief_walk_ >= 0) inst.sprite_id = spr_kraidgief_walk_;
                inst.timer = 2018;
            }
        }
        // Lariat transition into Phase 1 once damage >= 15
        if (damage >= 15 && inst.sprite_id != spr_kraidgief_lariet_ && inst.x >= 256.0f) {
            inst.x = 256.0f;
            inst.hspeed = 0.0f;
            inst.vspeed = -mmf_speed(20.0f);
            if (spr_kraidgief_lariet_ >= 0) inst.sprite_id = spr_kraidgief_lariet_;
            inst.image_speed = 0.50f;
        }
        if (damage >= 15 && inst.y <= 64.0f) {
            inst.y = 64.0f;
            inst.vspeed = 0.0f;
            inst.phase = 1;
            for (size_t k = 0; k < instances_.size(); ++k) {
                if (instances_[k].exists && instances_[k].obj_type == OBJ_KRAIDGIEF_CEILING) {
                    float cx = instances_[k].x, cy = instances_[k].y;
                    for (size_t ti = 0; ti < room_asset_.tiles.size(); ++ti) {
                        if (ti < tile_alive_.size() && tile_alive_[ti] &&
                            room_asset_.tiles[ti].x >= cx - 2.0f && room_asset_.tiles[ti].x <= cx + 2.0f &&
                            room_asset_.tiles[ti].y >= cy - 2.0f && room_asset_.tiles[ti].y <= cy + 2.0f) {
                            tile_alive_[ti] = false;
                        }
                    }
                    destroy_instance(instances_[k]);
                }
            }
            if (spr_kraidgief_walk_ >= 0) inst.sprite_id = spr_kraidgief_walk_;
            inst.image_index = 0.0f;
            inst.image_speed = 0.0f;
            inst.vulnerable = true;
            inst.timer = 600000;
        }
    } else if (inst.phase == 1) {
        // Phase 1 (damage 15..24): roars + 3x KGHadouken + charge/walk
        if (inst.timer == 600060) {
            inst.vulnerable = false;
        }
        if (inst.timer == 600140 || inst.timer == 600240 || inst.timer == 600340) {
            inst.image_index = 0.0f;
            inst.vulnerable = true;
            int hsid = (spr_kg_hadouken_ >= 0) ? spr_kg_hadouken_ : spr_fireball_;
            spawn_boss_eb_ex(inst.x + 311.0f, inst.y + 150.0f, mmf_speed(-75.0f), 0.0f, hsid);
        }
        if (inst.timer == 600180 || inst.timer == 600280) {
            inst.vulnerable = false;
            inst.image_index = 1.0f;
        }
        if (inst.timer == 600400) {
            inst.vulnerable = false;
            inst.timer = 600080;
        }
        if (damage >= 25) {
            inst.phase = 2;
            inst.timer = 900000;
            inst.hspeed = -mmf_speed(20.0f);
            if (spr_kraidgief_walk_ >= 0) inst.sprite_id = spr_kraidgief_walk_;
            inst.image_speed = 0.60f;
        }
    } else if (inst.phase == 2) {
        // Phase 2 (damage 25..119): smash to x=150, 5x Blanka balls, then KGFire
        if (inst.hspeed < 0.0f && inst.x <= 150.0f) {
            inst.x = 150.0f;
            inst.hspeed = 0.0f;
            if (spr_kraidgief_angry_ >= 0) inst.sprite_id = spr_kraidgief_angry_;
            inst.image_speed = 0.0f;
            inst.vulnerable = true;
            inst.param_i = 0; // blanka count
            inst.timer = 900500;
        }
        if (inst.timer == 900600 && inst.param_i < 5) {
            ++inst.param_i;
            inst.timer = 900460;
            float bx = inst.x + 252.0f;
            float by = inst.y + 231.0f;
            if (player_.y >= 540.0f) { bx = inst.x + 226.0f; by = inst.y + 506.0f; }
            else if (player_.y >= 450.0f) { bx = inst.x + 429.0f; by = inst.y + 410.0f; }
            else if (player_.y >= 355.0f) { bx = inst.x + 355.0f; by = inst.y + 318.0f; }
            int bsid = (spr_blanka_ >= 0) ? spr_blanka_ : spr_cherry_;
            RuntimeInstance& bl = queue_boss_subobject(
                OBJ_BLANKA, bx, by, bsid, 1.0f, 1.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
            bl.image_speed = 0.50f;
        }
        if (inst.timer == 900700) {
            bool fire_down = (player_.y > 350.0f);
            int fsid = fire_down ? ((spr_kg_fire_down_ >= 0) ? spr_kg_fire_down_ : spr_fireball_)
                                 : ((spr_kg_fire_side_ >= 0) ? spr_kg_fire_side_ : spr_fireball_);
            if (spr_kraidgief_fire_ >= 0) inst.sprite_id = spr_kraidgief_fire_;
            inst.image_speed = 0.50f;
            RuntimeInstance& kf = queue_boss_subobject(
                OBJ_KG_FIRE, inst.x + 252.0f, inst.y + 273.0f, fsid,
                1.0f, 1.0f, FLAG_VISIBLE | FLAG_KILLER, -6);
            kf.timer = 70;
        }
        if (inst.timer >= 900780) {
            inst.param_i = 0;
            if (spr_kraidgief_angry_ >= 0) inst.sprite_id = spr_kraidgief_angry_;
            inst.image_speed = 0.0f;
            inst.timer = 900480;
        }
        if (damage >= 120) {
            inst.phase = 4;
            inst.vulnerable = false;
            inst.flags &= ~FLAG_KILLER;
            inst.timer = 1000000;
            if (spr_kraidgief_dying_ >= 0) inst.sprite_id = spr_kraidgief_dying_;
        }
    } else if (inst.phase == 4) {
        // Dying sink
        if (inst.timer > 1000030) inst.vspeed = mmf_speed(20.0f);
        if (inst.timer >= 1000170) {
            inst.exists = false;
            for (size_t k = 0; k < instances_.size(); ++k) {
                if (instances_[k].exists && (instances_[k].obj_type == OBJ_BLANKA ||
                                             instances_[k].obj_type == OBJ_KG_FIRE)) {
                    instances_[k].exists = false;
                }
            }
            on_boss_defeated(ORB_KRAIDGIEF, "KRAIDGIEF DEFEATED!", 1, true, 32.0f, 400.0f);
            return;
        }
    }

    if (inst.x < 140.0f && inst.phase < 2) { inst.x = 140.0f; inst.hspeed = 0.0f; }
    if (inst.x > 580.0f && inst.phase < 2) { inst.x = 580.0f; inst.hspeed = 0.0f; }
    ++inst.timer;
}

// ============================================================================
// Boss #7: Mother Brain (MommyThinker.gml)
// ============================================================================
void GameEngine::step_boss_mother_brain(RuntimeInstance& inst) {
    if (current_room_id_ != 5) return;

    if (inst.sub_state == 0 && player_.alive) {
        if (player_.x < 800.0f && player_.y >= 1216.0f && player_.y < 1824.0f) {
            inst.sub_state = 1;
            inst.phase = 0; // 0 = glass intact, 1 = glass shattered
            inst.vulnerable = true;
            inst.timer = 0;
        }
    } else if (inst.sub_state == 1 && player_.alive) {
        // GM8.2 MommyThinker.gml: Mother Brain's room attacks come from TourianTurret & SpaghettiosDispenser
        ++inst.timer;
    } else if (inst.sub_state == 2) {
        // Death flash (30 frames), then Tourian Escape or Boss Rush clear
        ++inst.timer;
        if (inst.timer >= 30) {
            if (boss_rush_mode_) {
                inst.exists = false;
                on_boss_defeated(ORB_MOTHER, "MOTHER BRAIN DEFEATED!", 6, true, 928.0f, 3600.0f);
                return;
            }
            // GM8.2 MommyThinker.gml: destroy Tourian turrets, spaghettios, and pre-escape musicChangers,
            // and sink MotherBrainPlatform out of the x=96..192 escape shaft
            for (size_t j = 0; j < instances_.size(); ++j) {
                RuntimeInstance& o = instances_[j];
                if (!o.exists) continue;
                if (o.obj_type == OBJ_TOURIAN_TURRET ||
                    o.obj_type == OBJ_SPAGHETTIOS_DISPENSER ||
                    o.obj_type == OBJ_SPAGHETTIO ||
                    (o.obj_type == OBJ_MUSIC_CHANGER && o.x < 2400.0f)) {
                    o.exists = false;
                } else if (o.obj_type == OBJ_MOTHER_BRAIN_PLATFORM) {
                    o.vspeed = mmf_speed(15.0f);
                    o.sub_state = 1;
                }
            }
            inst.sub_state = 3; // Authentic Tourian Escape (3000 frames)
            inst.timer = 3000;
            inst.flags &= ~FLAG_VISIBLE;
            inst.flags &= ~FLAG_KILLER;
            plat_play_bgm("tourianescape (2)");
            banner_text_ = "ESCAPE TOURIAN!";
            banner_timer_ = 120;
        }
    } else if (inst.sub_state == 3 && player_.alive) {
        --inst.timer;
        // Falling TourianDebris across current view
        if (inst.timer % 25 == 0) {
            int dsid = (spr_tourian_debris_ >= 0) ? spr_tourian_debris_ : spr_cherry_;
            float dx = cam_x_ + float(next_rng() % 760) + 20.0f;
            spawn_boss_eb_ex(dx, cam_y_ + 8.0f, 0.0f, 5.0f, dsid);
        }
        // GM8.2 timeout death: paintboom + kill_player()
        if (inst.timer <= 0) {
            inst.exists = false;
            plat_play_sfx("paintboom");
            kill_player();
            return;
        }
    }
}

// ============================================================================
// Boss #8: Mecha Dragon (Dragon.gml + DragonFace.gml + DragonDevilism.gml)
// ============================================================================
void GameEngine::step_boss_dragon(RuntimeInstance& inst) {
    if (inst.sub_state == 0 && player_.alive) {
        if (player_.x >= 23000.0f || boss_rush_mode_) {
            inst.sub_state = 1;
            inst.flags &= ~FLAG_KILLER;
            inst.timer = 0;
        }
    } else if (inst.sub_state == 1) {
        inst.y += mmf_speed(100.0f);
        if (inst.y >= 128.0f) {
            inst.y = 128.0f;
            inst.sub_state = 2;
            plat_play_bgm("megamanboss");
            inst.phase = 0; // 0=left, 1=devilism->right, 2=right, 3=devilism->left, 4=left2, 5=final chase
            inst.vulnerable = true;
            inst.flags |= FLAG_KILLER;
            inst.vspeed = -mmf_speed(15.0f);
            inst.hspeed = 0.0f;
            inst.timer = 100;
            inst.param_i = 0; // shooting window frames
        }
    } else if (inst.sub_state == 2 && !player_.alive) {
        inst.hspeed = 0.0f;
        inst.vspeed = 0.0f;
    } else if (inst.sub_state == 2 && player_.alive) {
        int damage = inst.max_hp - inst.hp;
        if (inst.param_i > 0) --inst.param_i;

        if (inst.phase == 0 || inst.phase == 2 || inst.phase == 4) {
            // Vertical bobbing between y=10 and y=320
            if (inst.y <= 10.0f) inst.vspeed = mmf_speed(15.0f);
            if (inst.y >= 320.0f) inst.vspeed = -mmf_speed(15.0f);

            // Fire DragonFire at timer 200 / 300 -> loop
            if (inst.timer == 200 || inst.timer == 300) {
                int dsid = (spr_dragon_fire_ >= 0) ? spr_dragon_fire_ : spr_fireball_;
                float ox = inst.x + 28.0f * inst.xscale;
                float oy = inst.y + 44.0f * inst.yscale;
                float base = std::atan2(player_.y - oy, player_.x - ox);
                spawn_boss_eb_ex(ox, oy, std::cos(base) * 5.2f, std::sin(base) * 5.2f, dsid);
                plat_play_sfx("fire");
                inst.param_i = 90; // mouth open / DragonFace vulnerable window
                if (inst.timer == 300) inst.timer = 120;
            }

            // Devilism phase transitions (GM8.2: hp>=10, hp>=25, hp>=50)
            if (inst.phase == 0 && damage >= 10) {
                inst.phase = 1;
                inst.vspeed = 0.0f;
                inst.timer = 0;
                inst.vulnerable = false;
                int dev_sid = (spr_dragon_devilism_ >= 0) ? spr_dragon_devilism_ : spr_cherry_;
                int ddir = (inst.xscale < 0.0f) ? -1 : 1;
                for (int r = 0; r < 3; ++r) {
                    RuntimeInstance& dv = queue_boss_subobject(
                        OBJ_DRAGON_DEVILISM, inst.x + float(ddir) * 30.0f, 82.0f + float(r) * 128.0f,
                        dev_sid, 10.0f * float(ddir), 10.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                    dv.param_i = ddir;
                    dv.alarm[0] = 30 + r * 20;
                }
            } else if (inst.phase == 2 && damage >= 25) {
                inst.phase = 3;
                inst.vspeed = 0.0f;
                inst.timer = 0;
                inst.vulnerable = false;
                int dev_sid = (spr_dragon_devilism_ >= 0) ? spr_dragon_devilism_ : spr_cherry_;
                int ddir = (inst.xscale < 0.0f) ? -1 : 1;
                for (int r = 0; r < 3; ++r) {
                    RuntimeInstance& dv = queue_boss_subobject(
                        OBJ_DRAGON_DEVILISM, inst.x + float(ddir) * 30.0f, 82.0f + float(r) * 128.0f,
                        dev_sid, 10.0f * float(ddir), 10.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                    dv.param_i = ddir;
                    dv.alarm[0] = 30 + r * 20;
                }
            } else if (inst.phase == 4 && damage >= 50) {
                inst.exists = false;
                inst.vulnerable = false;
                on_boss_defeated(ORB_DRAGON, "MECHA DRAGON DEFEATED!", 14, false, 0.0f, 0.0f);
                return;
            }
        } else if (inst.phase == 1) {
            // Devilism 1 -> teleport to opposite side
            if (inst.timer >= 140) {
                if (boss_rush_mode_) {
                    inst.x = 23860.0f;
                    inst.xscale = 3.0f;
                } else {
                    inst.x += 650.0f;
                    inst.xscale = -3.0f;
                }
                inst.vspeed = mmf_speed(20.0f);
                inst.phase = 2;
                inst.vulnerable = true;
                inst.timer = 150;
            }
        } else if (inst.phase == 3) {
            // Devilism 2 -> teleport back to original side
            if (inst.timer >= 140) {
                if (boss_rush_mode_) {
                    inst.x = 24540.0f;
                    inst.xscale = -3.0f;
                } else {
                    inst.x -= 650.0f;
                    inst.xscale = 3.0f;
                }
                inst.vspeed = mmf_speed(20.0f);
                inst.phase = 4;
                inst.vulnerable = true;
                inst.timer = 150;
            }
        }
        ++inst.timer;
    }
}

// ============================================================================
// Boss #6: The Guy (GuyFirst.gml + GuyHead.gml + Geye.gml + Guybrow.gml)
// ============================================================================
void GameEngine::step_boss_guy(RuntimeInstance& inst) {
    if (inst.obj_type == OBJ_GUY_FIRST) {
        if (inst.sub_state == 0) {
            if ((pressed_ & BTN_SKIP) || inst.timer >= 2800) {
                inst.sub_state = 1;
                inst.phase = 0;
                inst.vulnerable = true;
                inst.timer = 5000;
                inst.x = 724.0f;
                inst.y = 447.0f;
                inst.xscale = -1.0f;
                if (spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
                return;
            }
            ++inst.timer;
            return;
        }
        if (!player_.alive) {
            inst.hspeed = 0.0f;
            inst.vspeed = 0.0f;
            return;
        }

        int damage = inst.max_hp - inst.hp;
        if (inst.phase == 0) {
            // GuyFirst Phase 0 (damage < 30): aimed shot, pGuyJump arc, floor fire pillars, floor dash
            if (inst.timer == 5050) {
                int gsid = (spr_guy_shot_ >= 0) ? spr_guy_shot_ : spr_cherry_;
                float a = std::atan2(player_.y - (inst.y - 43.0f), player_.x - (inst.x - 37.0f));
                spawn_boss_eb_ex(inst.x - 37.0f, inst.y - 43.0f, std::cos(a) * 6.0f, std::sin(a) * 6.0f, gsid);
            }
            if (inst.timer >= 5100 && inst.timer <= 5180) {
                if (spr_guy_jump_ >= 0) inst.sprite_id = spr_guy_jump_;
                float t = float(inst.timer - 5100) / 80.0f;
                eval_polyline(kGuyJump, 9, t, inst.x, inst.y);
            }
            if (inst.timer == 5181) {
                inst.x = 61.0f;
                inst.y = 444.0f;
                inst.xscale = 1.0f;
                if (spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
            }
            if (inst.timer == 5210) {
                inst.vspeed = mmf_speed(100.0f);
                if (spr_guy_jump_ >= 0) inst.sprite_id = spr_guy_jump_;
            }
            if (inst.y >= 576.0f && inst.vspeed > 0.0f) {
                inst.y = 576.0f;
                inst.vspeed = 0.0f;
                if (spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
                int psid = (spr_wily_fire_pillar_ >= 0) ? spr_wily_fire_pillar_ : spr_fireball_;
                static const float fx[4] = {48.0f, 80.0f, 720.0f, 752.0f};
                for (int fi = 0; fi < 4; ++fi) {
                    queue_boss_subobject(OBJ_GUY_FIRE_PILLAR, fx[fi], 452.0f, psid,
                                         2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                }
            }
            if (inst.timer == 5360) {
                inst.hspeed = mmf_speed(80.0f);
                if (spr_guy_walk_ >= 0) inst.sprite_id = spr_guy_walk_;
            }
            if (inst.y >= 575.0f && inst.hspeed > 0.0f && inst.x >= 658.0f) {
                inst.xscale = -1.0f;
                inst.hspeed = -mmf_speed(80.0f);
            }
            if (inst.y >= 575.0f && inst.hspeed < 0.0f && inst.x <= 141.0f) {
                inst.xscale = 1.0f;
                inst.hspeed = mmf_speed(80.0f);
            }
            if (inst.timer == 5500 || (damage >= 30 && inst.timer < 5501)) {
                inst.timer = 5501;
                inst.hspeed = 0.0f;
                inst.vspeed = -mmf_speed(100.0f);
                if (spr_guy_jump_ >= 0) inst.sprite_id = spr_guy_jump_;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_GUY_FIRE_PILLAR) {
                        instances_[k].exists = false;
                    }
                }
            }
            if (inst.timer >= 5520 && inst.timer < 5600) {
                float dx = 734.0f - inst.x;
                float dy = 448.0f - inst.y;
                float d = std::sqrt(dx * dx + dy * dy);
                if (d <= 14.0f) {
                    inst.x = 734.0f;
                    inst.y = 448.0f;
                    inst.hspeed = 0.0f;
                    inst.vspeed = 0.0f;
                    inst.xscale = -1.0f;
                    if (spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
                    if (damage < 30) {
                        inst.timer = 5001;
                    } else {
                        inst.phase = 1;
                        inst.timer = 8000;
                    }
                } else {
                    inst.hspeed = dx / d * 12.5f;
                    inst.vspeed = dy / d * 12.5f;
                }
            }
        } else if (inst.phase == 1) {
            // GuyFirst Phase 1 (damage 30..44): ceiling jump + GuySpreadBullet fans + left pillar
            if (inst.timer == 8100) {
                inst.vspeed = -mmf_speed(50.0f);
                if (spr_guy_jump_ >= 0) inst.sprite_id = spr_guy_jump_;
            }
            if (inst.timer > 8100 && inst.timer < 8500 && inst.y <= 96.0f) {
                inst.vspeed = mmf_speed(60.0f);
                inst.timer = 8500;
            }
            if (inst.timer == 8501) {
                for (int d = 19; d <= 24; ++d) {
                    float a = mmf_dir_rad(float(d));
                    spawn_boss_eb_ex(inst.x - 47.0f, inst.y - 41.0f,
                                     std::cos(a) * 7.0f, -std::sin(a) * 7.0f, spr_bullet_, 3.0f, 3.0f);
                }
            }
            if (inst.vspeed > 0.0f && inst.y >= 448.0f && inst.timer < 8560) {
                inst.x = 726.0f;
                inst.y = 448.0f;
                inst.vspeed = 0.0f;
                if (spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
            }
            if (inst.timer == 8550) {
                for (int d = 15; d <= 20; ++d) {
                    float a = mmf_dir_rad(float(d));
                    spawn_boss_eb_ex(inst.x - 37.0f, inst.y - 43.0f,
                                     std::cos(a) * 7.0f, -std::sin(a) * 7.0f, spr_bullet_, 3.0f, 3.0f);
                }
            }
            if (inst.timer == 8600) {
                inst.x = 76.0f;
                inst.y = 449.0f;
                inst.xscale = 1.0f;
            }
            if (inst.timer == 8650 || inst.timer == 8720 || inst.timer == 8790) {
                float a = std::atan2(player_.y - (inst.y - 43.0f), player_.x - (inst.x + 34.0f));
                spawn_boss_eb_ex(inst.x + 34.0f, inst.y - 43.0f,
                                 std::cos(a) * 7.5f, std::sin(a) * 7.5f, spr_bullet_, 3.0f, 3.0f);
            }
            if (inst.timer >= 8860) {
                inst.x = 726.0f;
                inst.y = 448.0f;
                inst.xscale = -1.0f;
                inst.timer = 8001;
            }
            if (damage >= 45) {
                inst.phase = 2;
                inst.xstart = inst.x;
                inst.ystart = inst.y;
                inst.hspeed = 0.0f;
                inst.vspeed = 0.0f;
                inst.timer = 10000;
            }
        } else if (inst.phase == 2) {
            // GuyFirst Phase 2 (damage 45..48): center floor + GuyBouncingBullet tennis!
            inst.xscale = (player_.x < 396.0f) ? -1.0f : 1.0f;
            if (inst.timer <= 10010) {
                float t = float(inst.timer - 10000) / 10.0f;
                inst.x = lerpf(inst.xstart, 401.0f, t);
                inst.y = lerpf(inst.ystart, 577.0f, t);
                if (inst.timer == 10010 && spr_guy_stand_ >= 0) inst.sprite_id = spr_guy_stand_;
            }
            if (inst.timer == 10090) {
                float ax = (inst.xscale < 0.0f) ? (inst.x - 37.0f) : (inst.x + 34.0f);
                RuntimeInstance& bb = queue_boss_subobject(
                    OBJ_GUY_BOUNCE_BULLET, ax, inst.y - 43.0f, spr_bullet_,
                    4.0f, 4.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                float a = std::atan2((player_.y - 42.0f) - bb.y, (player_.x - 3.0f) - bb.x);
                bb.hspeed = std::cos(a) * mmf_speed(40.0f);
                bb.vspeed = std::sin(a) * mmf_speed(40.0f);
                bb.param_i = 0; // bounce counter
            }
            if (inst.timer >= 10180) {
                inst.timer = 10015;
            }
        } else if (inst.phase == 3) {
            // GuyFirst defeated -> spin to glass (416, 312) and launch GuyHead!
            inst.angle += 45.0f;
            float t = float(inst.timer - 20000) / 20.0f;
            inst.x = lerpf(inst.xstart, 416.0f, t);
            inst.y = lerpf(inst.ystart, 312.0f, t);
            if (inst.timer >= 20020) {
                inst.exists = false;
                plat_play_sfx("shatter");
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (!instances_[k].exists) continue;
                    if (instances_[k].obj_type == OBJ_GUY_BOUNCE_BULLET ||
                        instances_[k].obj_type == OBJ_GUY_FIRE_PILLAR) {
                        instances_[k].exists = false;
                    } else if (instances_[k].obj_type == OBJ_GUY_GLASS) {
                        float rad = mmf_dir_rad(instances_[k].angle);
                        instances_[k].hspeed = std::cos(rad) * mmf_speed(60.0f);
                        instances_[k].vspeed = -std::sin(rad) * mmf_speed(60.0f);
                        instances_[k].depth = -1;
                        instances_[k].active = true;
                    } else if (instances_[k].obj_type == OBJ_GLASSHOLE) {
                        instances_[k].flags |= FLAG_VISIBLE;
                        instances_[k].image_index = 1.0f;
                        instances_[k].image_speed = 0.15f;
                    }
                }
                player_.y += 608.0f;
                player_.yprevious += 608.0f;
                for (size_t gi = 0; gi < instances_.size(); ++gi) {
                    if (instances_[gi].obj_type == OBJ_GUY_HEAD) {
                        instances_[gi].sub_state = 1;
                        instances_[gi].phase = 0;
                        instances_[gi].vulnerable = true;
                        instances_[gi].timer = 390;
                    } else if (instances_[gi].obj_type == OBJ_GEYE) {
                        instances_[gi].vulnerable = true;
                        instances_[gi].hp = 11;
                    }
                }
                plat_play_bgm("contra");
                banner_text_ = "PHASE 2: THE GUY!";
                banner_timer_ = 120;
                return;
            }
        }
        ++inst.timer;
    } else if (inst.obj_type == OBJ_GUY_HEAD) {
        if (inst.sub_state != 1 || !player_.alive) return;
        int gsid = (spr_guy_shot_ >= 0) ? spr_guy_shot_ : spr_cherry_;

        if (inst.phase == 0) {
            if (inst.timer == 520 || inst.timer == 640 || inst.timer == 760) {
                float a = std::atan2(player_.y - (inst.y + 40.0f), player_.x - inst.x);
                spawn_boss_eb_ex(inst.x - 110.0f, inst.y + 20.0f, std::cos(a) * 5.2f, std::sin(a) * 5.2f, gsid);
                spawn_boss_eb_ex(inst.x + 110.0f, inst.y + 20.0f, std::cos(a) * 5.2f, std::sin(a) * 5.2f, gsid);
            }
            if (inst.timer == 840) {
                int tsid = (spr_guy_tooth_ >= 0) ? spr_guy_tooth_ : spr_cherry_;
                for (int tx = 306; tx <= 498; tx += 48) {
                    RuntimeInstance& gt = queue_boss_subobject(
                        OBJ_GUY_TOOTH, float(tx), 1141.0f, tsid, 1.0f, 1.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                    gt.alarm[0] = 30 + (tx - 306) / 12;
                }
                inst.timer = 480;
            }
            if (inst.hp <= 44) {
                inst.phase = 1;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_GUY_BROW && !instances_[k].active) {
                        RuntimeInstance& gb = instances_[k];
                        float sgn = (gb.xscale < 0.0f) ? -1.0f : 1.0f;
                        gb.angle = -90.0f * sgn;
                        gb.y = gb.ystart + 10.0f - ((gb.xscale < 0.0f) ? 1.0f : 0.0f);
                        gb.x = gb.xstart + 51.0f * sgn - ((gb.xscale < 0.0f) ? 1.0f : 0.0f);
                        gb.active = true; // blocking = true
                    }
                }
                inst.timer = 2500;
                int psid = (spr_wily_fire_pillar_ >= 0) ? spr_wily_fire_pillar_ : spr_fireball_;
                static const float sx[6] = {16.0f, 48.0f, 80.0f, 720.0f, 752.0f, 784.0f};
                for (int si = 0; si < 6; ++si) {
                    queue_boss_subobject(OBJ_GUY_FIRE_PILLAR, sx[si], 1064.0f, psid,
                                         2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                }
            }
        } else if (inst.phase == 1) {
            if (inst.timer % 85 == 0) {
                float a = std::atan2(player_.y - (inst.y + 40.0f), player_.x - inst.x);
                for (int fi = -1; fi <= 1; ++fi) {
                    float aa = a + float(fi) * 0.24f;
                    spawn_boss_eb_ex(inst.x, inst.y + 40.0f, std::cos(aa) * 5.2f, std::sin(aa) * 5.2f, gsid);
                }
            }
            if (inst.hp <= 22) {
                inst.phase = 2;
                inst.timer = 3700;
                int psid = (spr_wily_fire_pillar_ >= 0) ? spr_wily_fire_pillar_ : spr_fireball_;
                for (int fx = 112; fx <= 688; fx += 64) {
                    queue_boss_subobject(OBJ_GUY_FIRE_PILLAR, float(fx), 1185.0f, psid,
                                         2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                }
            }
        } else if (inst.phase == 2) {
            if (inst.timer % 75 == 0) {
                float a = std::atan2(player_.y - (inst.y + 40.0f), player_.x - inst.x);
                spawn_boss_eb_ex(inst.x - 110.0f, inst.y + 20.0f, std::cos(a) * 4.2f, std::sin(a) * 4.2f, gsid);
                spawn_boss_eb_ex(inst.x + 110.0f, inst.y + 20.0f, std::cos(a) * 4.2f, std::sin(a) * 4.2f, gsid);
            }
            if (inst.hp <= 0) {
                inst.exists = false;
                inst.vulnerable = false;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists &&
                        (instances_[k].obj_type == OBJ_GUY_FIRE_PILLAR ||
                         instances_[k].obj_type == OBJ_GUY_TOOTH)) {
                        instances_[k].exists = false;
                    }
                }
                on_boss_defeated(ORB_GUY, "YOU ARE THE GUY!", 20, true, 400.0f, 304.0f);
                return;
            }
        }
        ++inst.timer;
    }
}

// ============================================================================
// Spawned Boss Sub-Objects Update
// ============================================================================
void GameEngine::step_boss_subobject(RuntimeInstance& inst) {
    if (inst.obj_type == OBJ_BOWSER_BOMB) {
        // BowserBomb.gml: pinball bounce + explode at timer==300
        inst.vspeed += float(inst.param_i) / 100.0f;
        float spd = std::sqrt(inst.hspeed * inst.hspeed + inst.vspeed * inst.vspeed);
        if (spd > 12.5f) {
            inst.hspeed = inst.hspeed / spd * 12.5f;
            inst.vspeed = inst.vspeed / spd * 12.5f;
        }
        if (inst.y >= 500.0f) {
            inst.y = 500.0f;
            inst.vspeed = -std::fabs(inst.vspeed) * 0.9f;
            if (std::fabs(inst.vspeed) < 2.5f) inst.vspeed = -4.5f;
            inst.param_i = 50;
        }
        if (inst.x <= 48.0f) { inst.x = 48.0f; inst.hspeed = std::fabs(inst.hspeed); }
        if (inst.x >= 752.0f) { inst.x = 752.0f; inst.hspeed = -std::fabs(inst.hspeed); }
        if (inst.timer == 150 && spr_bowser_bomb_flash_ >= 0) {
            inst.sprite_id = spr_bowser_bomb_flash_;
        }
        if (++inst.timer >= 300) {
            int esid = (spr_bowser_explosion_ >= 0) ? spr_bowser_explosion_ : spr_fireball_;
            RuntimeInstance& ex = queue_boss_subobject(
                OBJ_BOWSER_EXPLOSION, inst.x, inst.y, esid, 7.0f, 7.0f, FLAG_VISIBLE, -8);
            ex.timer = 40;
            destroy_instance(inst);
        }
    } else if (inst.obj_type == OBJ_BOWSER_EXPLOSION) {
        // Check hit against ClownCar (Phase 0 Bowser or Phase 1 Wart)
        for (size_t k = 0; k < instances_.size(); ++k) {
            RuntimeInstance& cc = instances_[k];
            if (!cc.exists || cc.obj_type != OBJ_CLOWN_CAR || cc.sub_state != 1) continue;
            if (cc.phase == 0 || cc.phase == 1) {
                float dx = std::fabs(inst.x - cc.x);
                float dy = std::fabs(inst.y - cc.y);
                float rad = (inst.xscale > 8.0f) ? 260.0f : 160.0f;
                if (dx <= rad && dy <= rad) {
                    cc.sub_state = 2;
                    cc.hspeed = 0.0f;
                    cc.vspeed = -mmf_speed(70.0f);
                    cc.timer = (cc.phase == 0) ? 2000 : 5000;
                    plat_play_sfx("tysonhitted");
                }
            }
        }
        if (--inst.timer <= 0) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_WART_BANZAI) {
        if (++inst.timer >= 10) {
            inst.timer = 0;
            ++inst.param_i;
            inst.hspeed = inst.hspeed * 1.1f - mmf_speed(float(inst.param_i) / 15.0f);
        }
        if (inst.x < -220.0f) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_WILY_FIREBALL) {
        if (++inst.timer >= 2) { inst.xscale = -inst.xscale; inst.timer = 0; }
        if (inst.y >= 512.0f) {
            int psid = (spr_wily_fire_pillar_ >= 0) ? spr_wily_fire_pillar_ : spr_fireball_;
            static const float offs[5] = {0.0f, -64.0f, -128.0f, 64.0f, 128.0f};
            static const int ups[5]    = {20, 40, 60, 40, 60};
            static const int dns[5]    = {75, 80, 90, 80, 90};
            for (int i = 0; i < 5; ++i) {
                RuntimeInstance& fp = queue_boss_subobject(
                    OBJ_WILY_FIRE_PILLAR, inst.x + offs[i], 512.0f, psid,
                    2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, -5);
                fp.alarm[0] = ups[i];
                fp.alarm[1] = dns[i];
            }
            destroy_instance(inst);
        }
    } else if (inst.obj_type == OBJ_WILY_FIRE_PILLAR) {
        ++inst.timer;
        if (inst.timer > inst.alarm[1] + 25) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_WILY_BALL) {
        if (inst.vspeed != 0.0f && inst.y >= 466.0f) {
            inst.y = 466.0f;
            inst.vspeed = 0.0f;
            inst.alarm[0] = 46;
        }
        if (inst.alarm[0] == 0) {
            inst.hspeed = -mmf_speed(15.0f);
            inst.alarm[0] = -1;
        } else if (inst.alarm[0] > 0) {
            --inst.alarm[0];
        }
        if (inst.x < -120.0f) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_DRAC_GLASS) {
        inst.vspeed += 0.25f;
        if (inst.y >= 543.0f) {
            destroy_instance(inst);
        }
    } else if (inst.obj_type == OBJ_DRAC_SPIRAL) {
        ++inst.timer;
        if (inst.timer >= 100 && (inst.timer % 5 == 0 || inst.timer % 5 == 2)) {
            inst.angle += 22.5f;
            float a = inst.angle * (kPi / 180.0f);
            spawn_boss_eb_ex(inst.x, inst.y, std::cos(a) * mmf_speed(30.0f),
                             -std::sin(a) * mmf_speed(30.0f), spr_cherry_);
        }
        if (inst.timer >= 300) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_DRAC_PLASM) {
        if (player_.alive) {
            float spd = (inst.param_i > 0) ? mmf_speed(13.0f) : mmf_speed(8.0f);
            float dx = player_.x - inst.x;
            float dy = player_.y - inst.y;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d > 1.0f) {
                inst.hspeed = dx / d * spd;
                inst.vspeed = dy / d * spd;
            }
        }
    } else if (inst.obj_type == OBJ_MECHA_EGG) {
        // Phase 3 EggHitbox: front/bottom of egg is lethal, top surface remains a walkable platform
        if (inst.phase == 3 && player_.alive) {
            if (player_.x + 5.0f >= inst.x && player_.x - 5.0f <= inst.x + 120.0f &&
                player_.y - 10.0f >= inst.y + 8.0f && player_.y - 10.0f <= inst.y + 56.0f) {
                kill_player();
            }
        }
        if (inst.x < -200.0f) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_FLY_GUY) {
        if (inst.sub_state == 0) {
            if (inst.y < 154.0f) {
                inst.sub_state = 1;
                inst.timer = 50;
            }
        } else if (player_.alive) {
            if (--inst.timer <= 0) {
                inst.timer = 50;
                float dx = player_.x - inst.x;
                float dy = player_.y - inst.y;
                float d = std::sqrt(dx * dx + dy * dy);
                float spd = mmf_speed(45.0f);
                if (d > 1.0f) {
                    inst.hspeed = dx / d * spd;
                    inst.vspeed = dy / d * spd;
                    inst.xscale = (inst.hspeed >= 0.0f) ? 2.0f : -2.0f;
                }
            }
        }
        if (inst.x < -120.0f || inst.x > 920.0f || inst.y < -120.0f || inst.y > 720.0f) {
            destroy_instance(inst);
        }
    } else if (inst.obj_type == OBJ_BLANKA) {
        ++inst.timer;
        if (inst.timer == 26) inst.hspeed = -mmf_speed(50.0f);
        if (inst.x < 200.0f && inst.hspeed < -1.0f) inst.hspeed = -mmf_speed(3.0f);
        if (inst.x < -120.0f) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_KG_FIRE) {
        if (--inst.timer <= 0) destroy_instance(inst);
    } else if (inst.obj_type == OBJ_DRAGON_DEVILISM) {
        if (inst.alarm[0] > 0) {
            --inst.alarm[0];
            if (inst.alarm[0] == 0) {
                inst.hspeed = mmf_speed(50.0f) * float(inst.param_i);
            }
        } else if (++inst.timer >= 140) {
            destroy_instance(inst);
        }
    } else if (inst.obj_type == OBJ_GUY_BOUNCE_BULLET) {
        bool bounced = false;
        if (inst.x <= 48.0f || inst.x >= 752.0f || inst.y <= 48.0f || inst.y >= 576.0f) {
            bounced = true;
            if (inst.x <= 48.0f) inst.x = 50.0f;
            if (inst.x >= 752.0f) inst.x = 750.0f;
            if (inst.y <= 48.0f) inst.y = 50.0f;
            if (inst.y >= 576.0f) inst.y = 574.0f;
        }
        if (bounced && player_.alive) {
            float a = std::atan2(player_.y - inst.y, player_.x - inst.x);
            inst.hspeed = std::cos(a) * mmf_speed(40.0f);
            inst.vspeed = std::sin(a) * mmf_speed(40.0f);
            ++inst.param_i;
            if (inst.param_i >= 10) { destroy_instance(inst); return; }
        }
        // If bounced at least once, check hit against GuyFirst (phase 2)
        if (inst.param_i >= 1) {
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& gf = instances_[k];
                if (!gf.exists || gf.obj_type != OBJ_GUY_FIRST || gf.phase != 2) continue;
                if (std::fabs(inst.x - gf.x) < 42.0f && std::fabs(inst.y - (gf.y - 32.0f)) < 48.0f) {
                    destroy_instance(inst);
                    gf.hp = std::max(0, gf.hp - 1);
                    plat_play_sfx("tysonhitted");
                    if (gf.hp <= 0) {
                        gf.phase = 3;
                        gf.xstart = gf.x;
                        gf.ystart = gf.y;
                        gf.timer = 20000;
                        if (spr_guy_die_ >= 0) gf.sprite_id = spr_guy_die_;
                    }
                    return;
                }
            }
        }
    } else if (inst.obj_type == OBJ_GUY_TOOTH) {
        if (inst.alarm[0] > 0) {
            --inst.alarm[0];
            if (inst.alarm[0] == 0 && player_.alive) {
                float a = std::atan2(player_.y - inst.y, player_.x - inst.x);
                inst.hspeed = std::cos(a) * mmf_speed(65.0f);
                inst.vspeed = std::sin(a) * mmf_speed(65.0f);
            }
        } else if (inst.x < -64.0f || inst.x > 864.0f || inst.y < 540.0f || inst.y > 1280.0f) {
            destroy_instance(inst);
        }
    }
}

// ============================================================================
// Bullet vs Boss & Boss Sub-Objects Collision
// ============================================================================
bool GameEngine::handle_bullet_vs_boss(BulletEntity& b, RuntimeInstance& inst) {
    if (b.invalid) return false;
    CollBody bb = {b.x, b.y, 1.0f, 1.0f, spr_bullet_, int(b.image_index)};

    // --- Sub-object bullet interactions ---
    if (inst.obj_type == OBJ_BOWSER_BOMB) {
        if (std::fabs(b.x - inst.x) < 36.0f && std::fabs(b.y - inst.y) < 36.0f) {
            b.active = false;
            // Launch bomb toward ClownCar (BowserBomb.gml Collision_bullet)
            for (size_t k = 0; k < instances_.size(); ++k) {
                if (instances_[k].exists && instances_[k].obj_type == OBJ_CLOWN_CAR) {
                    float tx = instances_[k].x;
                    float ty = instances_[k].y - 84.0f;
                    float dx = tx - inst.x;
                    float dy = ty - inst.y;
                    float d = std::sqrt(dx * dx + dy * dy);
                    if (d > 1.0f) {
                        inst.hspeed = dx / d * mmf_pinball(50.0f);
                        inst.vspeed = dy / d * mmf_pinball(50.0f);
                    }
                    inst.param_i = 5; // low gravity toward ClownCar
                    break;
                }
            }
            plat_play_sfx("tysonhitted");
            return true;
        }
        return false;
    }
    if (inst.obj_type == OBJ_WART_BANZAI) {
        if (std::fabs(b.x - inst.x) < 96.0f && std::fabs(b.y - inst.y) < 72.0f) {
            b.active = false;
            inst.hspeed = std::min(0.0f, inst.hspeed + mmf_speed(5.0f));
            --inst.hp;
            plat_play_sfx("tysonhitted");
            if (inst.hp <= 0) {
                int esid = (spr_bowser_explosion_ >= 0) ? spr_bowser_explosion_ : spr_fireball_;
                RuntimeInstance& ex = queue_boss_subobject(
                    OBJ_BOWSER_EXPLOSION, inst.x + 66.0f, inst.y + 96.0f,
                    esid, 11.0f, 11.0f, FLAG_VISIBLE, -8);
                ex.timer = 40;
                destroy_instance(inst);
            }
            return true;
        }
        return false;
    }
    if (inst.obj_type == OBJ_WILY_BALL) {
        if (std::fabs(b.x - inst.x) < 36.0f && std::fabs(b.y - inst.y) < 36.0f && b.hspeed != 0.0f) {
            // WilyBall.gml: deflects bullet straight UP with valid=1!
            b.vspeed = -std::fabs(b.hspeed);
            b.hspeed = 0.0f;
            b.valid = 1;
            b.alarm0 = 60;
            plat_play_sfx("tysonhitted");
            return true;
        }
        return false;
    }
    if (inst.obj_type == OBJ_DRAC_PLASM) {
        if (std::fabs(b.x - inst.x) < 28.0f && std::fabs(b.y - inst.y) < 28.0f) {
            inst.x += (b.hspeed >= 0.0f) ? 40.0f : -40.0f;
            b.active = false;
            plat_play_sfx("tysonhitted");
            return true;
        }
        return false;
    }
    if (inst.obj_type == OBJ_FLY_GUY) {
        if (std::fabs(b.x - inst.x) < 24.0f && std::fabs(b.y - inst.y) < 24.0f) {
            b.active = false;
            destroy_instance(inst);
            plat_play_sfx("splatter");
            return true;
        }
        return false;
    }

    // --- Main Bosses ---
    if (inst.obj_type == OBJ_CLOWN_CAR && inst.sub_state == 1) {
        // Phase 2 Dr. Wily cockpit hitbox (x-48..x+48, y-180..y-84) or valid deflected bullet on car
        bool hit_cockpit = (b.x >= inst.x - 48.0f && b.x <= inst.x + 48.0f &&
                            b.y >= inst.y - 180.0f && b.y <= inst.y - 84.0f);
        bool hit_car = (std::fabs(b.x - inst.x) < 84.0f && std::fabs(b.y - inst.y) < 76.0f);
        if (inst.phase == 2 && (hit_cockpit || (hit_car && b.valid))) {
            b.active = false;
            inst.hp = std::max(0, inst.hp - 1);
            plat_play_sfx("tysonhitted");
            if (inst.hp <= 0) {
                inst.sub_state = 2;
                inst.hspeed = 0.0f;
                inst.vspeed = -mmf_speed(70.0f);
                inst.timer = 10000;
            }
            return true;
        }
        if (hit_car) {
            // Deflect bullet off Clown Car!
            float a = mmf_dir_rad(float(next_rng() % 32));
            b.hspeed = std::cos(a) * 14.0f;
            b.vspeed = -std::sin(a) * 14.0f;
            b.invalid = 1;
            return true;
        }
        return false;
    }

    if (inst.obj_type == OBJ_DRACULA_INTRO && inst.vulnerable) {
        if (inst.sub_state == 2) {
            // Deadcula Waddle Dee: 1 hit anywhere wins
            if (std::fabs(b.x - inst.x) < 44.0f && std::fabs(b.y - (inst.y - 24.0f)) < 44.0f) {
                b.active = false;
                inst.sub_state = 3;
                inst.vulnerable = false;
                inst.timer = 0;
                if (spr_waddle_death_ >= 0) inst.sprite_id = spr_waddle_death_;
                inst.image_index = 0.0f;
                inst.image_speed = 0.5f;
                plat_play_sfx("tysonhitted");
                return true;
            }
            return false;
        }
        // Dracula head-only hitbox (DraculasFace at x, y-235)
        if (std::fabs(b.x - inst.x) < 36.0f && std::fabs(b.y - (inst.y - 220.0f)) < 44.0f) {
            b.active = false;
            inst.hp = std::max(0, inst.hp - 1);
            plat_play_sfx("tysonhitted");
            if (inst.hp <= 23) {
                bool has_plasm = false;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_DRAC_PLASM) {
                        has_plasm = true;
                        if (inst.hp <= 9) instances_[k].param_i = 1;
                    }
                }
                if (!has_plasm) {
                    int psid = (spr_ectoplasm_ >= 0) ? spr_ectoplasm_ : spr_cherry_;
                    queue_boss_subobject(OBJ_DRAC_PLASM, 107.0f, 398.0f, psid, 2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, 0);
                    queue_boss_subobject(OBJ_DRAC_PLASM, 687.0f, 416.0f, psid, 2.0f, 2.0f, FLAG_VISIBLE | FLAG_KILLER, 0);
                }
            }
            if (inst.hp <= 0) {
                for (int eb = 0; eb < MAX_ENEMY_BULLETS; ++eb) enemy_bullets_[eb].active = false;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists &&
                        (instances_[k].obj_type == OBJ_DRAC_SPIRAL ||
                         instances_[k].obj_type == OBJ_DRAC_PLASM)) {
                        instances_[k].exists = false;
                    }
                }
                inst.sub_state = 2; // Deadcula Waddle Dee
                inst.vulnerable = false;
                inst.flags &= ~FLAG_KILLER;
                inst.timer = 0;
            }
            return true;
        }
        return false;
    }

    if (inst.obj_type == OBJ_MECHA_BIRDO && inst.sub_state == 1) {
        bool hit = false;
        if (inst.phase == 1 && inst.image_index < 1.0f) {
            hit = (b.x >= inst.x - 240.0f && b.x <= inst.x + 80.0f &&
                   b.y >= inst.y - 680.0f && b.y <= inst.y - 320.0f);
        } else if (inst.phase == 2 && inst.image_index < 1.0f) {
            hit = (std::fabs(b.x - (inst.x + 19.0f)) < 56.0f &&
                   std::fabs(b.y - (inst.y - 575.0f)) < 56.0f);
        } else if (inst.phase == 3 && inst.image_index >= 1.0f) {
            hit = (std::fabs(b.x - inst.x) < 70.0f &&
                   std::fabs(b.y - (inst.y - 570.0f)) < 70.0f);
        }
        if (hit) {
            b.active = false;
            inst.hp = std::max(0, inst.hp - 1);
            plat_play_sfx("tysonhitted");
            if (inst.phase == 1 && inst.hp <= 20) {
                inst.phase = 2;
                if (spr_birdo2_ >= 0) inst.sprite_id = spr_birdo2_;
                inst.image_speed = 0.15f;
                inst.timer = 150;
            } else if (inst.phase == 2 && inst.hp <= 5) {
                inst.phase = 3;
                if (spr_birdo3_ >= 0) inst.sprite_id = spr_birdo3_;
                inst.image_speed = 0.15f;
                inst.timer = 100;
            } else if (inst.hp <= 0) {
                inst.vulnerable = false;
                inst.sub_state = 2;
                inst.timer = 0;
            }
            return true;
        }
        return false;
    }

    if (inst.obj_type == OBJ_KRAIDGIEF && inst.sub_state == 1 && inst.sprite_id >= 0) {
        CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
        if (bodies_collide(assets_, bb, sb)) {
            if (inst.vulnerable) {
                b.active = false;
                inst.hp = std::max(0, inst.hp - 1);
                plat_play_sfx("tysonhitted");
                return true;
            } else {
                // Deflect off Kraidgief when mouth closed
                b.vspeed = (next_rng() % 2 == 0) ? -10.0f : 10.0f;
                b.hspeed = -b.hspeed * 0.5f;
                b.invalid = 1;
                return true;
            }
        }
        return false;
    }

    if (inst.obj_type == OBJ_MOTHER_BRAIN && inst.sub_state == 1 && inst.sprite_id >= 0) {
        CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
        if (bodies_collide(assets_, bb, sb)) {
            b.active = false;
            if (inst.phase == 0) {
                // First shot shatters Mother Brain's glass (MommyThinker.gml)
                inst.phase = 1;
                plat_play_sfx("tysonhitted");
            } else {
                inst.hp = std::max(0, inst.hp - 1);
                plat_play_sfx("tysonhitted");
                if (inst.hp <= 0) {
                    inst.sub_state = 2;
                    inst.vulnerable = false;
                    inst.timer = 0;
                    for (int eb = 0; eb < MAX_ENEMY_BULLETS; ++eb) enemy_bullets_[eb].active = false;
                }
            }
            return true;
        }
        return false;
    }

    if (inst.obj_type == OBJ_DRAGON && inst.sub_state == 2 && inst.sprite_id >= 0) {
        // DragonFace vulnerable during shooting window (or face box)
        float fx = inst.x + 28.0f * inst.xscale;
        float fy = inst.y + 44.0f * inst.yscale;
        if (inst.vulnerable && inst.param_i > 0 &&
            std::fabs(b.x - fx) < 75.0f && std::fabs(b.y - fy) < 65.0f) {
            b.active = false;
            inst.hp = std::max(0, inst.hp - 1);
            plat_play_sfx("tysonhitted");
            return true;
        }
        CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
        if (bodies_collide(assets_, bb, sb)) {
            // Body deflects bullets
            float a = mmf_dir_rad(float(next_rng() % 32));
            b.hspeed = std::cos(a) * 14.0f;
            b.vspeed = -std::sin(a) * 14.0f;
            b.invalid = 1;
            return true;
        }
        return false;
    }

    if (inst.obj_type == OBJ_GUY_FIRST && inst.sub_state == 1 && inst.sprite_id >= 0) {
        CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
        if (bodies_collide(assets_, bb, sb)) {
            if (inst.phase < 2) {
                b.active = false;
                inst.hp = std::max(4, inst.hp - 1); // Phase 2 requires 4 bouncing bullet hits (45->49)
                plat_play_sfx("tysonhitted");
                return true;
            } else if (inst.phase == 2) {
                // Direct bullets bounce off in Phase 2 (must use GuyBouncingBullet!)
                float a = mmf_dir_rad(float(next_rng() % 32));
                b.hspeed = std::cos(a) * 14.0f;
                b.vspeed = -std::sin(a) * 14.0f;
                b.invalid = 1;
                return true;
            }
        }
        return false;
    }

    if (inst.obj_type == OBJ_GUY_HEAD && inst.sub_state == 1 && inst.vulnerable && inst.sprite_id >= 0) {
        CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
        if (bodies_collide(assets_, bb, sb)) {
            b.active = false;
            inst.hp = std::max(0, inst.hp - 1);
            plat_play_sfx("tysonhitted");
            return true;
        }
        return false;
    }

    return false;
}

// ============================================================================
// Multi-Layer Boss Overlays & Escape HUD
// ============================================================================
void GameEngine::render_boss_overlays() {
    auto draw_spr = [&](int sid, int frame, float wx, float wy, float xs, float ys) {
        const SpriteAsset* sa = assets_.get_sprite(sid);
        if (!sa || sa->frames.empty()) return;
        int fi = frame % int(sa->frames.size());
        if (fi < 0) fi += int(sa->frames.size());
        const SprbFrame& fr = sa->frames[size_t(fi)];
        float dw = float(sa->info.frame_w) * std::fabs(xs);
        float dh = float(sa->info.frame_h) * std::fabs(ys);
        float ox = float(sa->info.origin_x) * xs;
        float oy = float(sa->info.origin_y) * ys;
        float dx = std::floor(wx) - cam_x_ - ((xs < 0.0f) ? (ox + dw) : ox);
        float dy = std::floor(wy) - cam_y_ - ((ys < 0.0f) ? (oy + dh) : oy);
        if (dx + dw < 0 || dx > VIRTUAL_W || dy + dh < 0 || dy > VIRTUAL_H) return;
        plat_draw_tex_region(fr.tex_id, fr.u, fr.v, fr.w, fr.h,
                             dx, dy, dw, dh, xs < 0.0f, ys < 0.0f, 0xFFFFFFFFu);
    };

    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists) continue;

        if (inst.obj_type == OBJ_CLOWN_CAR && (inst.flags & FLAG_VISIBLE)) {
            int prop_f = (inst.timer / 2) % 4;
            if (inst.phase < 2 && spr_propeller_ >= 0) {
                draw_spr(spr_propeller_, prop_f, inst.x, inst.y, inst.xscale, inst.yscale);
            } else if (inst.phase == 2 && spr_bowser_rocket_ >= 0) {
                draw_spr(spr_bowser_rocket_, prop_f, inst.x, inst.y, inst.xscale, inst.yscale);
            }
            if (inst.phase == 0 && spr_bowser_ >= 0) {
                draw_spr(spr_bowser_, (inst.sub_state == 2) ? 6 : 5, inst.x, inst.y, inst.xscale, inst.yscale);
            } else if (inst.phase == 1 && spr_wart_ >= 0) {
                draw_spr(spr_wart_, 0, inst.x, inst.y, inst.xscale, inst.yscale);
            } else if (inst.phase == 2 && spr_wily_ >= 0) {
                draw_spr(spr_wily_, (inst.sub_state == 2) ? 12 : 8, inst.x, inst.y, inst.xscale, inst.yscale);
            }
        } else if (inst.obj_type == OBJ_MOTHER_BRAIN && inst.sub_state == 3) {
            // Tourian Escape TIME countdown HUD
            char buf[32];
            std::snprintf(buf, sizeof(buf), "TIME %04d", inst.timer);
            plat_draw_rect_screen(12, 24, 108, 16, rgba_col(0, 0, 0, 200));
            plat_draw_text_screen(18, 28, buf, rgba_col(255, 80, 80), 1);
        } else if (inst.obj_type == OBJ_ZELDA_OLD_MAN && current_room_id_ == 2) {
            float xs = inst.xscale;
            float ys = inst.yscale;
            if (spr_zelda_items_ >= 0) {
                draw_spr(spr_zelda_items_, 0, 125.0f * xs, 35.0f * ys, xs, ys);
                draw_spr(spr_zelda_items_, 0, 125.0f * xs, 275.0f * ys, xs, ys);
            }
            auto world_to_scr_x = [&](float wx) -> int {
                float vx = wx - cam_x_;
                if (display_mode_ == DISPLAY_LETTERBOX) {
                    return 60 + int(std::floor(vx * 360.0f / float(VIRTUAL_W)));
                }
                return int(std::floor(vx * float(PSP_W) / float(VIRTUAL_W)));
            };
            auto world_to_scr_y = [&](float wy) -> int {
                float vy = wy - cam_y_;
                return int(std::floor(vy * float(PSP_H) / float(VIRTUAL_H)));
            };
            // Draw orb count (6 main orbs) & secret key count (6 secrets) in both Zelda HUD headers
            int orb_cnt = 0;
            uint16_t main_orbs = uint16_t(boss_orbs_ & (ORB_TYSON | ORB_BIRDO | ORB_DRACULA | ORB_KRAIDGIEF | ORB_MOTHER | ORB_BOWSER));
            for (int b = 0; b < 16; ++b) { if (main_orbs & (1u << b)) ++orb_cnt; }
            int key_cnt = 0;
            for (int b = 0; b < 6; ++b) { if (profile_.secrets_mask & (1u << b)) ++key_cnt; }
            char numbuf[8];
            const float hdr_offsets[2] = {0.0f, 240.0f};
            for (int hi = 0; hi < 2; ++hi) {
                float hy = (40.0f + hdr_offsets[hi]) * ys;
                if (hy >= cam_y_ && hy <= cam_y_ + float(VIRTUAL_H)) {
                    std::snprintf(numbuf, sizeof(numbuf), "%d", key_cnt);
                    plat_draw_text_screen(world_to_scr_x(104.0f * xs), world_to_scr_y(hy),
                                          numbuf, rgba_col(255, 255, 255), 1);
                    std::snprintf(numbuf, sizeof(numbuf), "%d", orb_cnt);
                    plat_draw_text_screen(world_to_scr_x(104.0f * xs), world_to_scr_y((48.0f + hdr_offsets[hi]) * ys),
                                          numbuf, rgba_col(255, 255, 255), 1);
                }
            }
            // Draw ZeldaOldMan typewriter dialogue when in view
            if (inst.x >= cam_x_ && inst.x <= cam_x_ + float(VIRTUAL_W) &&
                inst.y >= cam_y_ && inst.y <= cam_y_ + float(VIRTUAL_H) &&
                inst.sub_state > 0) {
                const char* full_txt = boss_rush_mode_
                    ? "   IT'S A SECRET\n   TO EVERYBODY."
                    : "IT'S DANGEROUS TO GO\n  ALONE! TAKE THIS.";
                std::string shown(full_txt, size_t(std::min(inst.sub_state, int(std::strlen(full_txt)))));
                size_t nl = shown.find('\n');
                int tx = world_to_scr_x(inst.x - 79.0f * xs);
                int ty = world_to_scr_y(inst.y - 41.0f * ys);
                if (nl == std::string::npos) {
                    plat_draw_text_screen(tx, ty, shown.c_str(), rgba_col(255, 255, 255), 1);
                } else {
                    std::string l1 = shown.substr(0, nl);
                    std::string l2 = shown.substr(nl + 1);
                    plat_draw_text_screen(tx, ty, l1.c_str(), rgba_col(255, 255, 255), 1);
                    plat_draw_text_screen(tx, ty + 10, l2.c_str(), rgba_col(255, 255, 255), 1);
                }
            }
        }
    }
}

} // namespace iwbtgr
