#include "tas_solver.h"
#include "engine.h"
#include "tas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <vector>

namespace iwbtgr {

namespace {

enum WaypointKind {
    WP_BEAM = 0,
    WP_WAIT_ELEVATOR = 1,
    WP_BOARD_CRUSHER = 2,
    WP_BOSS_BOT = 3,
    WP_WAIT_MOON = 4,
    WP_RIDE_LONK = 5,
    WP_SHOOT_BEAM = 6,
    WP_RYU_BTN_OFF = 7,
    WP_RYU_TRIGGER = 8,
    WP_RYU_BTN_ON = 9,
    WP_WAIT_FIRST_SPIKE = 10
};

struct SolverWaypoint {
    const char* split_name;
    int target_room;
    float x0, y0, x1, y1;
    float goal_x, goal_y;
    float clamp_x0, clamp_y0, clamp_x1, clamp_y1;
    int max_chunks;
    int beam_width;
    int chunk_frames;
    WaypointKind kind;
    uint16_t target_orb;
};

struct ActionPattern {
    uint32_t f[6];
    int len;
};

// 8 compact micro-patterns covering run, idle, jump, double-jump rising edge, and short hop
static const ActionPattern kActions[] = {
    {{BTN_RIGHT, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT}, 6},
    {{BTN_LEFT,  BTN_LEFT,  BTN_LEFT,  BTN_LEFT,  BTN_LEFT,  BTN_LEFT},  6},
    {{0u,        0u,        0u,        0u,        0u,        0u},        6},
    {{BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP}, 6},
    {{BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP}, 6},
    {{BTN_RIGHT, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP, BTN_RIGHT | BTN_JUMP}, 6},
    {{BTN_LEFT,  BTN_LEFT  | BTN_JUMP, BTN_LEFT  | BTN_JUMP, BTN_LEFT | BTN_JUMP, BTN_LEFT | BTN_JUMP, BTN_LEFT | BTN_JUMP}, 6},
    {{0u,        BTN_JUMP,  BTN_JUMP,  BTN_JUMP,  BTN_JUMP,  BTN_JUMP},  6},
    {{BTN_LEFT  | BTN_JUMP, BTN_LEFT,  BTN_LEFT,  BTN_LEFT,  BTN_LEFT,  BTN_LEFT},  6},
    {{BTN_RIGHT | BTN_JUMP, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT, BTN_RIGHT}, 6},
};
static const int kNumActions = int(sizeof(kActions) / sizeof(kActions[0]));

struct BeamNode {
    GameEngine::GameSnapshot snap;
    std::vector<uint32_t> inputs; // exact per-frame button history for this waypoint
    float score;
    int parent_bucket_hits;
};

static uint64_t make_bucket_key(const GameEngine& eng) {
    const PlayerState& p = eng.player();
    int64_t bx = int64_t(std::floor(p.x / 10.0f));
    int64_t by = int64_t(std::floor(p.y / 10.0f));
    int64_t dj = p.djump ? 1 : 0;
    int64_t bv = int64_t(std::floor((p.vspeed + 12.0f) / 3.0f));
    if (bv < 0) bv = 0;
    if (bv > 15) bv = 15;
    int64_t rm = int64_t(eng.current_room_id() & 0x3F);
    // Pack into 64 bits
    uint64_t ux = uint64_t(bx + 4096) & 0xFFFFu;
    uint64_t uy = uint64_t(by + 4096) & 0xFFFFu;
    return (ux << 32) | (uy << 16) | (uint64_t(rm) << 6) | (uint64_t(bv) << 1) | uint64_t(dj);
}

static bool in_box(const GameEngine& eng, const SolverWaypoint& wp) {
    if (eng.current_room_id() != wp.target_room) return false;
    const PlayerState& p = eng.player();
    if (!p.alive || p.x < wp.x0 || p.x > wp.x1 || p.y < wp.y0 || p.y > wp.y1) return false;
    // Don't hand off a mid-room split while airborne without a double-jump left
    if (wp.kind == WP_BEAM && wp.target_orb != 4 && !(wp.x0 == 0.0f && wp.y0 == 0.0f) && !p.djump && p.vspeed > 0.0f) return false;
    if ((wp.kind == WP_BEAM || wp.kind == WP_SHOOT_BEAM) && wp.target_orb == 2 && !p.djump) return false;
    if (wp.kind == WP_BEAM && wp.target_orb == 3 && (std::fabs(p.vspeed) > 0.01f || !p.djump)) return false;
    if (wp.kind == WP_BOARD_CRUSHER) {
        const RuntimeInstance* st = eng.find_instance_by_hex(0x00276968u);
        if (!st || !st->exists || st->y < 855.0f || st->vspeed > 0.0f) return false;
        if (!p.on_platform) return false;
    }
    if (wp.kind == WP_RYU_BTN_OFF) {
        const RuntimeInstance* b = eng.find_instance_by_hex(0x000329D5u);
        if (!b || b->sub_state != 1) return false;
    }
    if (wp.kind == WP_RYU_TRIGGER) {
        const RuntimeInstance* r = eng.find_instance_by_hex(0x000369CCu);
        if (!r || r->sub_state < 1 || !p.djump) return false;
    }
    if (wp.kind == WP_RYU_BTN_ON) {
        const RuntimeInstance* b = eng.find_instance_by_hex(0x000329D5u);
        if (!b || b->sub_state != 0) return false;
    }
    if (wp.kind == WP_WAIT_FIRST_SPIKE && wp.target_orb == 99) {
        const RuntimeInstance* sp = eng.find_instance_by_hex(0x0024B048u);
        if (!sp || !sp->exists || !sp->active) return false;
    }
    if (wp.kind == WP_WAIT_MOON) {
        // Wall block at (4768, 1504) must be smashed by MoonBigFall phase 2
        const RuntimeInstance* wb = eng.find_instance_by_hex(0x00028B5Au);
        if (wb && wb->exists) return false;
    }
    if (wp.kind == WP_SHOOT_BEAM && wp.target_orb == 11) {
        // PlatformReset (896, 1760) must be toggled ON so the 5 S(1,2) moving platforms rise
        const RuntimeInstance* pr = eng.find_instance_by_hex(0x001635D7u);
        if (!pr || !pr->active) return false;
    }
    if (wp.kind == WP_BEAM && wp.target_orb == 19) {
        // Must have just bounced off a SnifitBullet (vspeed = -8.5, djump = true)
        if (!p.djump || p.vspeed > -7.0f) return false;
    }
    if (wp.kind == WP_BEAM && wp.target_orb == 17) {
        // Snifit (64, 1504, hex 00304E0E) must be destroyed by a stomped SnifitBullet
        const RuntimeInstance* sn = eng.find_instance_by_hex(0x00304E0Eu);
        if (sn && sn->exists) return false;
    }
    return true;
}

static bool solve_wait_elevator(GameEngine& eng, TasRunner& tas, const SolverWaypoint& wp) {
    uint32_t start_total = tas.total_frames();
    const int max_frames = wp.max_chunks * wp.chunk_frames;
    for (int f = 1; f <= max_frames; ++f) {
        uint32_t btn = 0u;
        if (wp.target_orb == 15 || wp.target_orb == 16) {
            if (f == 1 && eng.player().xscale > 0.0f) btn |= BTN_LEFT;
            if ((f % 3) == 1) btn |= BTN_SHOOT;
        }
        eng.step(btn);
        tas.record_buttons(btn);
        if (!eng.player().alive || eng.game_over_active()) {
            std::fprintf(stderr, "FAIL: Kid died waiting on elevator '%s' at f=%d p=(%.0f,%.0f)\n",
                         wp.split_name, f, eng.player().x, eng.player().y);
            return false;
        }
        bool done = (eng.player().y <= wp.y1);
        if (wp.target_orb == 12) {
            const RuntimeInstance* mp = eng.find_instance_by_hex(0x0015D031u);
            done = (mp && mp->exists && mp->y <= wp.y1);
        } else if (wp.target_orb == 13) {
            const RuntimeInstance* mp = eng.find_instance_by_hex(0x003CF58Du);
            done = (mp && mp->exists && mp->vspeed < 0.0f && mp->y <= wp.y1 && mp->y >= wp.y0);
        } else if (wp.target_orb == 14) {
            const RuntimeInstance* fp = eng.find_instance_by_hex(0x003C8D9Bu);
            done = (!fp || !fp->exists);
        } else if (wp.target_orb == 15) {
            const RuntimeInstance* sb = eng.find_instance_by_hex(0x0035A517u);
            done = (!sb || !sb->exists);
        } else if (wp.target_orb == 16) {
            const RuntimeInstance* sb = eng.find_instance_by_hex(0x001D3E66u);
            done = (!sb || !sb->exists);
        }
        if (done) {
            tas.add_split(wp.split_name);
            std::printf("  [SPLIT] %-24s +%4u frames (total=%5u, p=(%.0f,%.0f), room=%d)\n",
                        wp.split_name,
                        unsigned(tas.total_frames() - start_total),
                        unsigned(tas.total_frames()),
                        eng.player().x, eng.player().y,
                        eng.current_room_id());
            std::fflush(stdout);
            return true;
        }
    }
    const RuntimeInstance* st = eng.find_instance_by_hex(0x00276968u);
    std::fprintf(stderr, "FAIL: Elevator '%s' timed out after %d frames (p=(%.0f,%.0f) st_y=%.1f st_v=%.1f)\n",
                 wp.split_name, max_frames, eng.player().x, eng.player().y,
                 st ? st->y : -1.0f, st ? st->vspeed : 0.0f);
    return false;
}

static bool verify_trimmed_split(GameEngine& eng,
                                 const GameEngine::GameSnapshot& start_snap,
                                 const SolverWaypoint& wp,
                                 const std::vector<uint32_t>& cand,
                                 bool require_djump,
                                 bool require_grounded,
                                 bool check_pos,
                                 float orig_x,
                                 float orig_y,
                                 size_t& out_len,
                                 GameEngine::GameSnapshot& out_snap) {
    eng.restore_snapshot(start_snap);
    for (size_t i = 0; i < cand.size(); ++i) {
        eng.step(cand[i]);
        if (!eng.player().alive || eng.game_over_active()) return false;
        if (wp.kind == WP_BEAM && wp.target_orb == 1 && !eng.player().djump) return false;
        if (eng.current_room_id() != start_snap.current_room_id &&
            eng.current_room_id() != wp.target_room) {
            return false;
        }
        if (in_box(eng, wp)) {
            if (require_djump && !eng.player().djump) continue;
            if (require_grounded && std::fabs(eng.player().vspeed) >= 0.05f) continue;
            if (check_pos &&
                (std::fabs(eng.player().y - orig_y) > 4.0f ||
                 std::fabs(eng.player().x - orig_x) > 24.0f)) {
                continue;
            }
            out_len = i + 1;
            out_snap = eng.capture_snapshot();
            return true;
        }
        if (eng.current_room_id() == start_snap.current_room_id) {
            const PlayerState& cp = eng.player();
            if (cp.x < wp.clamp_x0 || cp.x > wp.clamp_x1 ||
                cp.y < wp.clamp_y0 || cp.y > wp.clamp_y1) {
                return false;
            }
            if (wp.kind == WP_RIDE_LONK) {
                const RuntimeInstance* lonk = eng.find_instance_by_hex(0x0009E10Eu);
                if (lonk && lonk->exists && lonk->x < 610.0f && cp.x > lonk->x + 55.0f) return false;
            }
        }
    }
    return false;
}

static size_t trim_split_inputs(GameEngine& eng,
                                const GameEngine::GameSnapshot& start_snap,
                                const SolverWaypoint& wp,
                                std::vector<uint32_t>& inputs,
                                GameEngine::GameSnapshot& end_snap) {
    if (inputs.size() < 10 || inputs.size() > 420) return 0;
    // Skip splits that require syncing to moving platforms or boss/button timers where shaving frames can miss a cycle
    if (wp.kind == WP_RIDE_LONK || wp.kind == WP_BOARD_CRUSHER ||
        wp.kind == WP_RYU_BTN_OFF || wp.kind == WP_RYU_BTN_ON) {
        return 0;
    }

    const size_t orig_len = inputs.size();
    const bool is_room_transition = (end_snap.current_room_id != start_snap.current_room_id);
    const bool req_dj = end_snap.player.djump;
    const bool req_gr = (std::fabs(end_snap.player.vspeed) < 0.05f);
    // Preserve mid-air same-room handoffs untouched so downstream beam splits never lose momentum/height
    if (!is_room_transition && !req_gr) return 0;
    const bool check_pos = !is_room_transition;
    const float orig_x = end_snap.player.x;
    const float orig_y = end_snap.player.y;

    // Build RLE runs and greedily shave frames from each run (largest safe cut first, up to 2 passes)
    for (int pass = 0; pass < 2; ++pass) {
        bool any_trimmed = false;
        size_t pos = 0;
        while (pos < inputs.size()) {
            uint32_t btn = inputs[pos];
            size_t run_end = pos + 1;
            while (run_end < inputs.size() && inputs[run_end] == btn) ++run_end;
            size_t run_len = run_end - pos;

            // Try removing chunks from this run: full run (if idle or short), else 8, 4, 2, 1 frames
            static const size_t kSteps[5] = {16, 8, 4, 2, 1};
            size_t cut_done = 0;
            if ((btn == 0u || run_len <= 3) && run_len <= 16) {
                std::vector<uint32_t> cand;
                cand.reserve(inputs.size() - run_len);
                cand.insert(cand.end(), inputs.begin(), inputs.begin() + pos);
                cand.insert(cand.end(), inputs.begin() + run_end, inputs.end());
                size_t new_len = 0;
                GameEngine::GameSnapshot cand_snap;
                if (verify_trimmed_split(eng, start_snap, wp, cand, req_dj, req_gr, check_pos, orig_x, orig_y, new_len, cand_snap) &&
                    new_len < inputs.size()) {
                    cand.resize(new_len);
                    inputs.swap(cand);
                    end_snap = cand_snap;
                    any_trimmed = true;
                    continue; // stay at same pos since run was deleted
                }
            }
            for (int si = 0; si < 5; ++si) {
                size_t step = kSteps[si];
                while (run_len - cut_done >= step && inputs.size() > step + 2) {
                    size_t cur_run_len = run_len - cut_done;
                    std::vector<uint32_t> cand;
                    cand.reserve(inputs.size() - step);
                    cand.insert(cand.end(), inputs.begin(), inputs.begin() + pos + (cur_run_len - step));
                    cand.insert(cand.end(), inputs.begin() + pos + cur_run_len, inputs.end());
                    size_t new_len = 0;
                    GameEngine::GameSnapshot cand_snap;
                    if (verify_trimmed_split(eng, start_snap, wp, cand, req_dj, req_gr, check_pos, orig_x, orig_y, new_len, cand_snap) &&
                        new_len < inputs.size()) {
                        cand.resize(new_len);
                        inputs.swap(cand);
                        end_snap = cand_snap;
                        cut_done += step;
                        any_trimmed = true;
                        if (pos + (run_len - cut_done) > inputs.size()) break;
                    } else {
                        break;
                    }
                }
            }
            pos += (run_len - cut_done);
        }
        if (!any_trimmed) break;
    }
    return orig_len - inputs.size();
}

static bool solve_waypoint_beam(GameEngine& eng, TasRunner& tas, const SolverWaypoint& wp, bool allow_trim = true) {
    auto start_snap = eng.capture_snapshot();
    std::vector<BeamNode> beam;
    {
        BeamNode root;
        root.snap = start_snap;
        root.score = std::fabs(eng.player().x - wp.goal_x) +
                     1.35f * std::fabs(eng.player().y - wp.goal_y);
        root.parent_bucket_hits = 0;
        beam.push_back(std::move(root));
    }

    int step_len = (wp.chunk_frames >= 1 && wp.chunk_frames <= 6) ? wp.chunk_frames : 6;
    std::vector<BeamNode> next_beam;
    next_beam.reserve(size_t(wp.beam_width) * size_t(kNumActions));
    std::unordered_map<uint64_t, size_t> bucket_best;

    for (int chunk = 0; chunk < wp.max_chunks; ++chunk) {
        next_beam.clear();
        bucket_best.clear();

        for (size_t bi = 0; bi < beam.size(); ++bi) {
            const BeamNode& parent = beam[bi];
            for (int ai = 0; ai < kNumActions; ++ai) {
                eng.restore_snapshot(parent.snap);
                const ActionPattern& act = kActions[ai];
                bool dead = false;
                bool hit_goal = false;
                int goal_len = step_len;

                for (int fi = 0; fi < step_len; ++fi) {
                    bool shoot = (wp.kind == WP_SHOOT_BEAM || wp.kind == WP_RYU_BTN_OFF || wp.kind == WP_RYU_BTN_ON) && (fi == 0 || fi == 3);
                    uint32_t btn = act.f[fi] | (shoot ? uint32_t(BTN_SHOOT) : 0u);
                    eng.step(btn);
                    if (!eng.player().alive || eng.game_over_active()) {
                        dead = true;
                        break;
                    }
                    if (wp.kind == WP_BEAM && wp.target_orb == 1 && !eng.player().djump) {
                        dead = true;
                        break;
                    }
                    if (in_box(eng, wp)) {
                        hit_goal = true;
                        goal_len = fi + 1;
                        break;
                    }
                    // Don't accidentally backtrack through an entry warp into another room
                    if (eng.current_room_id() != parent.snap.current_room_id &&
                        eng.current_room_id() != wp.target_room) {
                        dead = true;
                        break;
                    }
                    if (eng.current_room_id() == parent.snap.current_room_id) {
                        const PlayerState& cp = eng.player();
                        if (cp.x < wp.clamp_x0 || cp.x > wp.clamp_x1 ||
                            cp.y < wp.clamp_y0 || cp.y > wp.clamp_y1) {
                            dead = true;
                            break;
                        }
                    }
                }
                if (dead) continue;

                const PlayerState& p = eng.player();
                if (!hit_goal) {
                    if (p.x < wp.clamp_x0 || p.x > wp.clamp_x1 ||
                        p.y < wp.clamp_y0 || p.y > wp.clamp_y1) {
                        continue;
                    }
                    if (wp.kind == WP_RIDE_LONK) {
                        const RuntimeInstance* lonk = eng.find_instance_by_hex(0x0009E10Eu);
                        if (lonk && lonk->exists && lonk->x < 610.0f && p.x > lonk->x + 55.0f) continue;
                    }
                }

                if (hit_goal) {
                    std::vector<uint32_t> sol = parent.inputs;
                    for (int fi = 0; fi < goal_len; ++fi) {
                        bool shoot = (wp.kind == WP_SHOOT_BEAM || wp.kind == WP_RYU_BTN_OFF || wp.kind == WP_RYU_BTN_ON) && (fi == 0 || fi == 3);
                        sol.push_back(act.f[fi] | (shoot ? uint32_t(BTN_SHOOT) : 0u));
                    }
                    BeamNode win;
                    win.snap = eng.capture_snapshot();
                    win.inputs = std::move(sol);
                    win.score = -1e9f;
                    win.parent_bucket_hits = 0;
                    beam.clear();
                    beam.push_back(std::move(win));
                    goto solved;
                }

                float dx = std::fabs(p.x - wp.goal_x);
                float dy = std::fabs(p.y - wp.goal_y);
                float score = dx + 1.35f * dy + float(chunk) * 0.15f;
                // Slightly prefer keeping double-jump available when roughly tied
                if (!p.djump) score += 6.0f;

                uint64_t key = make_bucket_key(eng);
                auto it = bucket_best.find(key);
                if (it != bucket_best.end()) {
                    if (score < next_beam[it->second].score) {
                        BeamNode& dst = next_beam[it->second];
                        dst.snap = eng.capture_snapshot();
                        dst.inputs = parent.inputs;
                        for (int fi = 0; fi < step_len; ++fi) {
                            bool shoot = (wp.kind == WP_SHOOT_BEAM || wp.kind == WP_RYU_BTN_OFF || wp.kind == WP_RYU_BTN_ON) && (fi == 0 || fi == 3);
                            dst.inputs.push_back(act.f[fi] | (shoot ? uint32_t(BTN_SHOOT) : 0u));
                        }
                        dst.score = score;
                    }
                    continue;
                }

                BeamNode cand;
                cand.snap = eng.capture_snapshot();
                cand.inputs = parent.inputs;
                for (int fi = 0; fi < step_len; ++fi) {
                    bool shoot = (wp.kind == WP_SHOOT_BEAM || wp.kind == WP_RYU_BTN_OFF || wp.kind == WP_RYU_BTN_ON) && (fi == 0 || fi == 3);
                    cand.inputs.push_back(act.f[fi] | (shoot ? uint32_t(BTN_SHOOT) : 0u));
                }
                cand.score = score;
                cand.parent_bucket_hits = 0;
                bucket_best[key] = next_beam.size();
                next_beam.push_back(std::move(cand));
            }
        }

        if (next_beam.empty()) {
            std::fprintf(stderr, "FAIL: beam emptied on split '%s' at chunk %d (prev_best p=(%.0f,%.0f) dj=%d v=%.1f room=%d alive=%d)\n",
                         wp.split_name, chunk,
                         beam[0].snap.player.x, beam[0].snap.player.y,
                         beam[0].snap.player.djump ? 1 : 0,
                         beam[0].snap.player.vspeed,
                         beam[0].snap.current_room_id,
                         beam[0].snap.player.alive ? 1 : 0);
            return false;
        }

        std::sort(next_beam.begin(), next_beam.end(),
                  [](const BeamNode& a, const BeamNode& b) { return a.score < b.score; });
        if (int(next_beam.size()) > wp.beam_width) {
            next_beam.resize(size_t(wp.beam_width));
            next_beam.shrink_to_fit();
        }
        if (chunk > 0 && chunk % 10 == 0) {
            std::printf("    ... %-24s chunk %3d/%3d best=(%.0f,%.0f) score=%.1f beam=%u\n",
                        wp.split_name, chunk, wp.max_chunks,
                        beam[0].snap.player.x, beam[0].snap.player.y,
                        beam[0].score, unsigned(beam.size()));
            std::fflush(stdout);
        }
        beam.swap(next_beam);
    }

    std::fprintf(stderr, "FAIL: max_chunks (%d) reached on split '%s' (best p=(%.0f,%.0f) score=%.1f)\n",
                 wp.max_chunks, wp.split_name,
                 beam[0].snap.player.x, beam[0].snap.player.y, beam[0].score);
    return false;

solved:
    // Post-solve frame-trimming pass: shave redundant/idle frames while preserving goal & landing state
    size_t trimmed = allow_trim ? trim_split_inputs(eng, start_snap, wp, beam[0].inputs, beam[0].snap) : 0;
    // Record the winning frames into TasRunner and advance master state
    for (size_t i = 0; i < beam[0].inputs.size(); ++i) {
        tas.record_buttons(beam[0].inputs[i]);
    }
    eng.restore_snapshot(beam[0].snap);
    tas.add_split(wp.split_name);
    if (trimmed > 0) {
        std::printf("  [SPLIT] %-24s +%4u frames (total=%5u, p=(%.0f,%.0f), room=%d, -%uf trimmed)\n",
                    wp.split_name,
                    unsigned(beam[0].inputs.size()),
                    unsigned(tas.total_frames()),
                    eng.player().x, eng.player().y,
                    eng.current_room_id(),
                    unsigned(trimmed));
    } else {
        std::printf("  [SPLIT] %-24s +%4u frames (total=%5u, p=(%.0f,%.0f), room=%d)\n",
                    wp.split_name,
                    unsigned(beam[0].inputs.size()),
                    unsigned(tas.total_frames()),
                    eng.player().x, eng.player().y,
                    eng.current_room_id());
    }
    std::fflush(stdout);
    return true;
}

static bool solve_wait_first_spike(GameEngine& eng, TasRunner& tas, const SolverWaypoint& wp) {
    uint32_t start_total = tas.total_frames();
    const int max_frames = wp.max_chunks * wp.chunk_frames;
    for (int f = 1; f <= max_frames; ++f) {
        uint32_t btn = 0u;
        if (wp.target_orb == 9) {
            float jump_y = (f >= 285 && f <= 325) ? 358.0f : 335.0f;
            if (eng.player().hang) {
                if (eng.player().y > jump_y) {
                    btn = uint32_t(BTN_JUMP);
                }
            } else {
                uint32_t dir = (eng.player().hspeed >= 0.0f) ? uint32_t(BTN_RIGHT) : uint32_t(BTN_LEFT);
                if (eng.player().y > 350.0f) dir = uint32_t(BTN_RIGHT);
                // Keep Kid in the safe band (below y=256 spikes, above y=384 WheelTrap)
                if (eng.player().vspeed < -2.0f && eng.player().y > 322.0f) {
                    btn = dir | uint32_t(BTN_JUMP);
                } else {
                    btn = dir;
                }
            }
        }
        if (wp.target_orb == 21) {
            // Ride LongForm (0x000C065D) across rGuyFortress2 S(5,2) into warp (4800, 1600) -> rGuyTower (room 17)
            const RuntimeInstance* lf = eng.find_instance_by_hex(0x000C065Du);
            if (lf && lf->exists) {
                float tx = lf->x + 56.0f;
                if (eng.player().x < tx - 3.0f) btn = BTN_RIGHT;
                else if (eng.player().x > tx + 3.0f) btn = BTN_LEFT;
                else btn = 0;
            } else {
                btn = BTN_RIGHT;
            }
        }
        if (wp.target_orb == 23) {
            // Ride AscentPlatform from y=2455 (col 12) up to y=2335
            float tx = 384.0f;
            if (eng.player().x < tx - 3.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 3.0f) btn = uint32_t(BTN_LEFT);
        }
        if (wp.target_orb == 25) {
            // Ride AscentPlatform from y=1143 (col 1) up to y=755 (col 4)
            float py = eng.player().y;
            float tx = (py > 848.0f) ? 48.0f : 144.0f;
            if (eng.player().x < tx - 3.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 3.0f) btn = uint32_t(BTN_LEFT);
        }
        if (wp.target_orb == 24) {
            // Ride AscentPlatform from y=1785 (col 7) up to y=1395 (col 6)
            float py = eng.player().y;
            float tx = 240.0f;
            if (py > 1648.0f) tx = 240.0f;
            else if (py > 1520.0f) tx = 128.0f;
            else if (py > 1424.0f) tx = 176.0f;
            else tx = 208.0f;
            if (eng.player().x < tx - 3.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 3.0f) btn = uint32_t(BTN_LEFT);
        }
        if (wp.target_orb == 26) {
            // Wait in the x=12 alcove (y=151) until AscentPlatform passes above y=110
            float tx = 12.0f;
            if (eng.player().x < tx - 2.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 2.0f) btn = uint32_t(BTN_LEFT);
        }
        if (wp.target_orb == 22) {
            // Ride AscentPlatform from y=755 up to the top alcove (x=12, y=151)
            float py = eng.player().y;
            float tx = 144.0f;
            if (py > 595.0f) tx = 144.0f;
            else if (py > 435.0f) tx = 240.0f;
            else if (py > 151.0f) tx = 76.0f;
            else tx = 12.0f;
            if (eng.player().x < tx - 2.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 2.0f) btn = uint32_t(BTN_LEFT);
        }
        if (wp.target_orb == 20) {
            // Ride AscentPlatform in rGuyTower (room 17) from y=2976 up to y=2725 in col 16 (x=528)
            float tx = 528.0f;
            if (eng.player().x < tx - 3.0f) btn = uint32_t(BTN_RIGHT);
            else if (eng.player().x > tx + 3.0f) btn = uint32_t(BTN_LEFT);
        } else if (wp.target_orb == 19) {
            // Track ArkaBall in rGuyFortress2 S(2,0) and bounce it toward x=2296 to clear the right chimney
            const RuntimeInstance* ball = eng.find_instance_by_hex(0x002AD6C7u);
            if (ball && ball->exists) {
                float target_x = ball->x - 14.0f; // hit left-of-center to send ball rightward toward x=2300
                if (ball->x > 2270.0f) target_x = ball->x; // bounce straight up the right chimney!
                if (target_x < 1776.0f) target_x = 1776.0f;
                if (target_x > 2288.0f) target_x = 2288.0f;
                if (eng.player().x < target_x - 3.0f) btn = uint32_t(BTN_RIGHT);
                else if (eng.player().x > target_x + 3.0f) btn = uint32_t(BTN_LEFT);
            }
        } else if (wp.target_orb == 17) {
            // VicViper vs GradiusBoss in rGuyFortress2 S(3,0): hold y~312 and shoot right until VicViper victory
            if (eng.player().y > 316.0f) btn |= uint32_t(BTN_UP);
            else if (eng.player().y < 308.0f) btn |= uint32_t(BTN_DOWN);
            if ((f % 4) == 0) btn |= uint32_t(BTN_SHOOT);
        }
        eng.step(btn);
        tas.record_buttons(btn);
        if (!eng.player().alive || eng.game_over_active()) {
            std::fprintf(stderr, "FAIL: Kid died during '%s' at f=%d p=(%.0f,%.0f)\n",
                         wp.split_name, f, eng.player().x, eng.player().y);
            return false;
        }
        const RuntimeInstance* sp = eng.find_instance_by_hex(0x0024B048u);
        bool done = false;
        if (wp.target_orb == 26) {
            const RuntimeInstance* ap = eng.find_instance_by_hex(0x00105340u);
            done = (ap && ap->exists && ap->y <= 110.0f);
        } else if (wp.target_orb == 25) {
            done = (eng.player().y <= 755.0f);
        } else if (wp.target_orb == 24) {
            done = (eng.player().y <= 1395.0f);
        } else if (wp.target_orb == 23) {
            done = (eng.player().y <= 2380.0f);
        } else if (wp.target_orb == 22) {
            done = (eng.player().y >= 148.0f && eng.player().y <= 154.0f && eng.player().x <= 18.0f);
        } else if (wp.target_orb == 21) {
            done = (eng.current_room_id() == 17);
        } else if (wp.target_orb == 20) {
            done = (eng.player().y <= 2725.0f);
        } else if (wp.target_orb == 19) {
            const RuntimeInstance* ball = eng.find_instance_by_hex(0x002AD6C7u);
            done = (ball && ball->exists && ball->sub_state == 1);
        } else if (wp.target_orb == 18) {
            done = (eng.player().x >= 1340.0f);
        } else if (wp.target_orb == 17) {
            const RuntimeInstance* vic = eng.find_instance_by_hex(0x00066F3Cu);
            done = (vic && vic->exists && vic->sub_state == 2);
        } else if (wp.target_orb == 16) {
            done = (eng.player().x >= 1285.0f);
        } else if (wp.target_orb == 15) {
            const RuntimeInstance* lf = eng.find_instance_by_hex(0x002D6DABu);
            done = (lf && lf->exists && lf->x <= 1060.0f && lf->hspeed > 0.0f);
        } else if (wp.target_orb == 14) {
            done = (eng.player().x >= 22600.0f);
        } else if (wp.target_orb == 13) {
            done = (eng.player().x >= 13850.0f);
        } else if (wp.target_orb == 12) {
            const RuntimeInstance* cart = eng.find_instance_by_hex(0x00324725u);
            done = (cart && cart->exists && cart->x >= eng.player().x - 24.0f);
        } else if (wp.target_orb == 11) {
            const RuntimeInstance* mp = eng.find_instance_by_hex(0x00117540u);
            done = (mp && mp->exists && mp->x >= 4160.0f && mp->x <= 4210.0f && mp->hspeed < 0.0f);
        } else if (wp.target_orb == 10) {
            const RuntimeInstance* mp = eng.find_instance_by_hex(0x00225927u);
            done = (mp && mp->exists && mp->x >= 2200.0f && mp->hspeed < 0.0f);
        } else if (wp.target_orb == 9) {
            const RuntimeInstance* wt = eng.find_instance_by_hex(0x00339AB8u);
            done = (wt && wt->exists && wt->x > 5240.0f);
        } else if (wp.target_orb >= 4 && wp.target_orb <= 8) {
            const RuntimeInstance* tc = eng.find_instance_by_hex(0x003065DAu);
            int target_t = (wp.target_orb == 5) ? 540 :
                           (wp.target_orb == 6) ? 630 :
                           (wp.target_orb == 7) ? 850 :
                           (wp.target_orb == 8) ? 1760 : 1980;
            done = (tc && tc->exists && tc->timer >= target_t);
        } else if (wp.target_orb == 3) {
            const EnemyBullet* eb = eng.enemy_bullets();
            for (int bi = 0; bi < GameEngine::MAX_ENEMY_BULLETS; ++bi) {
                if (eb[bi].active && eb[bi].hspeed > 0.0f && eb[bi].hspeed < 3.5f &&
                    eb[bi].x >= 550.0f && eb[bi].x <= 570.0f && eb[bi].y > 1400.0f) {
                    done = true;
                    break;
                }
            }
        } else if (sp && sp->exists) {
            if (wp.target_orb == 0) done = (sp->hspeed < 0.0f && sp->x < 2900.0f);
            else if (wp.target_orb == 1) done = (!sp->active);
            else if (wp.target_orb == 2) done = (sp->x > 3000.0f);
        }
        if (done) {
            tas.add_split(wp.split_name);
            std::printf("  [SPLIT] %-24s +%4u frames (total=%5u, p=(%.0f,%.0f), room=%d)\n",
                        wp.split_name,
                        unsigned(tas.total_frames() - start_total),
                        unsigned(tas.total_frames()),
                        eng.player().x, eng.player().y,
                        eng.current_room_id());
            std::fflush(stdout);
            return true;
        }
    }
    const RuntimeInstance* sp = eng.find_instance_by_hex(0x0024B048u);
    std::fprintf(stderr, "FAIL: '%s' timed out after %d frames (p=(%.0f,%.0f) sp_x=%.1f sp_h=%.1f act=%d)\n",
                 wp.split_name, max_frames, eng.player().x, eng.player().y,
                 sp ? sp->x : -1.0f, sp ? sp->hspeed : 0.0f, (sp && sp->active) ? 1 : 0);
    return false;
}

static bool solve_boss_with_bot(GameEngine& eng, TasRunner& tas, const SolverWaypoint& wp) {
    uint32_t start_total = tas.total_frames();
    const int max_frames = wp.max_chunks * wp.chunk_frames;
    auto start_snap = eng.capture_snapshot();
    const int max_retries = (wp.target_orb == ORB_MOTHER || wp.target_orb == ORB_DRACULA) ? 31 : 12;
    // Best-of-N fastest-kill search: evaluate multiple bot variants and pick the fewest-frame clear.
    const int best_of_n = (wp.target_orb == ORB_BOWSER || wp.target_orb == ORB_GUY) ? 12 : 8;
    int last_fail_f = 0;
    float last_fail_x = 0.0f, last_fail_y = 0.0f;

    bool found = false;
    int best_frames = max_frames + 10000;
    int best_attempt = -1;
    int clears = 0;
    std::vector<uint32_t> best_rec;
    auto best_end_snap = start_snap;

    for (int attempt = 0; attempt < max_retries; ++attempt) {
        if (found && attempt >= best_of_n) break;
        if (attempt > 0) eng.restore_snapshot(start_snap);
        eng.set_bot_variant(attempt);
        std::vector<uint32_t> rec;
        rec.reserve(2048);
        int wait_f = (wp.target_orb == ORB_MOTHER || wp.target_orb == ORB_DRAGON ||
                      wp.target_orb == ORB_BOWSER || wp.target_orb == ORB_GUY)
                     ? ((attempt >= 6) ? (attempt - 5) * 2 : 0)
                     : (attempt * 4);
        bool dead = false;
        for (int w = 0; w < wait_f; ++w) {
            uint32_t wb = ((w % 3) == 0) ? uint32_t(BTN_SHOOT) : 0u;
            if ((attempt % 3) == 1) wb |= uint32_t(BTN_RIGHT);
            else if ((attempt % 3) == 2) wb |= uint32_t(BTN_LEFT);
            eng.step(wb);
            rec.push_back(wb);
            if (!eng.player().alive || eng.game_over_active()) { dead = true; break; }
        }
        if (dead) continue;
        int frame_limit = found ? std::min(max_frames, best_frames - int(rec.size()) - 1) : max_frames;
        if (frame_limit <= 0) continue;
        for (int f = 1; f <= frame_limit; ++f) {
            uint32_t b = eng.compute_bot_buttons();
            eng.step(b);
            rec.push_back(b);
            if (!eng.player().alive || eng.game_over_active()) {
                last_fail_f = f;
                last_fail_x = eng.player().x;
                last_fail_y = eng.player().y;
                dead = true;
                break;
            }
            bool mb_escape_started = false;
            if (wp.target_orb == ORB_MOTHER && wp.target_room == 5) {
                const std::vector<RuntimeInstance>& insts = eng.instances();
                for (size_t k = 0; k < insts.size(); ++k) {
                    if (insts[k].exists && insts[k].obj_type == OBJ_MOTHER_BRAIN &&
                        insts[k].sub_state == 3) {
                        mb_escape_started = true;
                        break;
                    }
                }
            }
            if ((eng.boss_orbs() & wp.target_orb) || mb_escape_started) {
                ++clears;
                if (!found || int(rec.size()) < best_frames) {
                    found = true;
                    best_frames = int(rec.size());
                    best_attempt = attempt;
                    best_rec.swap(rec);
                    best_end_snap = eng.capture_snapshot();
                }
                break;
            }
        }
    }
    eng.set_bot_variant(0);
    if (found) {
        eng.restore_snapshot(best_end_snap);
        for (size_t r = 0; r < best_rec.size(); ++r) tas.record_buttons(best_rec[r]);
        tas.add_split(wp.split_name);
        std::printf("  [SPLIT] %-24s +%4u frames (total=%5u, orbs=0x%02x, p=(%.0f,%.0f), best=v%d/%d)\n",
                    wp.split_name,
                    unsigned(tas.total_frames() - start_total),
                    unsigned(tas.total_frames()),
                    unsigned(eng.boss_orbs()),
                    eng.player().x, eng.player().y,
                    best_attempt, clears);
        std::fflush(stdout);
        return true;
    }
    std::fprintf(stderr, "FAIL: Kid died during boss split '%s' at f=%d p=(%.0f,%.0f)\n",
                 wp.split_name, last_fail_f, last_fail_x, last_fail_y);
    return false;
}

} // namespace

bool solve_story_tas(const std::string& assets_root,
                     const std::string& out_tas_path,
                     const std::string& seed_tas_path) {
    std::printf("=== IWBTGR Story-Mode Speedrun TAS Solver (rGuy1 Opening -> Mike Tyson) ===\n");
    std::unique_ptr<GameEngine> eng(new GameEngine());
    if (!eng->init(assets_root, /*skip_title=*/false)) {
        std::fprintf(stderr, "FAIL: solver engine.init() failed\n");
        return false;
    }
    eng->start_new_game(0);
    // Let Kid settle 1 frame? start_new_game spawns at (2577, 1303) cleanly on block top 1312
    // Exact rGuy1 geometry waypoints (Opening -> Cherry Tree -> Left Chimney -> SpikeTrap Elevator -> Spike Maze -> Mike Tyson -> Exit)
    static const SolverWaypoint kWaypoints[] = {
        // 1. S(3,2) -> S(3,1): jump up through ceiling gap x=2496..2592 and land on floor y=1184 (x>=2595)
        {"S(3,2)->S(3,1)",         0, 2594, 1100, 2680, 1180, 2620, 1170, 2420, 1080, 2720, 1340,  40, 24, 4, WP_BEAM,          0},
        // 2. S(3,1): run right past falling fruits & climb right-side ledges up to y=960/928
        {"S(3,1) Climb Right",     0, 3030,  860, 3190,  960, 3140,  910, 2420,  640, 3200, 1220,  80, 24, 6, WP_BEAM,          0},
        // 3. S(3,1) -> S(2,1): cross left along y=928 past cherry tree over x=2368..2432 wall
        {"S(3,1) Cherry Tree",     0, 2260,  640, 2380,  940, 2330,  880, 2240,  620, 3200, 1100,  80, 24, 6, WP_BEAM,          0},
        // 4a. S(2,1): land solidly on KumoPlatform 1 (2184..2295, y=928)
        {"S(2,1) On Cloud 1",      0, 2190,  890, 2290,  925, 2240,  919, 2140,  760, 2420, 1090,  40, 32, 6, WP_BEAM,          0},
        // 4b. S(2,1): hop from Cloud 1 onto KumoPlatform 2 (1984..2095, y=1024)
        {"S(2,1) On Cloud 2",      0, 1990,  960, 2090, 1022, 2040, 1015, 1940,  760, 2320, 1100,  50, 32, 6, WP_BEAM,          0},
        // 4c. S(2,1): bounce off Cloud 3 (1760..1872, y=960) before dropping to Cloud 4
        {"S(2,1) On Cloud 3",      0, 1770,  880, 1872,  958, 1820,  945, 1740,  760, 2120, 1095,  50, 32, 6, WP_BEAM,          0},
        // 4d. S(2,1): drop left from Cloud 3 onto KumoPlatform 4 (1633..1744, y=1088)
        {"S(2,1) On Cloud 4",      0, 1636,  930, 1740, 1086, 1680, 1040, 1600,  760, 1900, 1110,  70, 48, 6, WP_BEAM,          0},
        // 4c. S(2,1): ride KumoPlatform 4 up to y=944 & climb spike-free left chimney onto block (1568..1632, y=896)
        {"S(2,1) Left Ledge",      0, 1585,  820, 1645,  892, 1616,  875, 1570,  760, 1760, 1120,  80, 48, 6, WP_BEAM,          0},
        // 4d. S(2,1): hop right onto block (1664..1760, y=864) to trigger SpikeTrap crusher (0006C4F8 at 1664,856)
        {"S(2,1) Trigger Crusher", 0, 1670,  820, 1725,  860, 1696,  852, 1570,  720, 1760,  940,  60, 32, 6, WP_BEAM,          0},
        // 5. S(2,1): wait/dodge left on block (1568..1632, y=896) while SpikeTrap slams down, then hop onto its safe top right (1704..1716) to clear spikeRight(1664,544)
        {"S(2,1) Board Crusher",   0, 1704,  845, 1716,  856, 1710,  851, 1570,  720, 1760,  940,  80, 48, 6, WP_BOARD_CRUSHER, 0},
        // 6a. Ride SpikeTrap elevator (alarm0=250, vspeed=-1) up to S(2,0) entrance (just below spikeDown 1722,523)
        {"S(2,1)->S(2,0) Elev",    0,    0,    0,    0,  565,    0,    0,    0,    0,    0,    0, 220,  1, 4, WP_WAIT_ELEVATOR, 0},
        // 6b. Ride & weave through the tiny spikeLeft/spikeRight chimney (1678..1690) up to y=345
        {"S(2,0) Elev Top",        0, 1665,  300, 1740,  360, 1684,  343, 1630,  260, 1800,  580,  80, 48, 6, WP_BEAM,          0},
        // 7a. S(2,0): hop across movingPlatform (1728,320) & spike balls to mid x=1900..1975
        {"S(2,0) Mid",             0, 1900,  210, 1975,  330, 1935,  280, 1590,   10, 2050,  600, 100, 48, 6, WP_BEAM,          0},
        // 7b. S(2,0) -> S(3,0): pass remaining spike balls through exit (2400, 288..320)
        {"S(2,0) Spike Maze",      0, 2420,  260, 2520,  330, 2460,  300, 1850,   10, 2550,  600, 120, 48, 6, WP_BEAM,          0},
        // 8a. S(3,0): go OVER block (2752..2784, y=256..352) via movingPlatform (2496,320) / (2592,192)
        {"S(3,0) Over Wall",       0, 2790,  140, 2875,  230, 2816,  180, 2400,   10, 2900,  420, 120, 48, 6, WP_BEAM,          0},
        // 8b. S(3,0): stay high over spikeUp (2880,256 / 2944,256) to land on block (3104..3232, y=320)
        {"S(3,0) Tyson Doorway",   0, 3105,  220, 3195,  315, 3150,  280, 2760,   10, 3230,  380, 120, 48, 6, WP_BEAM,          0},
        // 8c. S(3,0) -> Tyson Arena: walk right through open TysonDoor (3200,256) into Mike Tyson's arena
        {"S(3,0) Pre-Tyson",       0, 3260,  240, 3420,  420, 3320,  310, 3080,  180, 3450,  520,  80, 32, 6, WP_BEAM,          0},
        // 9. Mike Tyson Boss fight (handed off to BossRushBot)
        {"Mike Tyson Defeated",    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 800,  1, 4, WP_BOSS_BOT,      ORB_TYSON},
        // 10. Exit past destroyed right TysonDoor (3968, 256)
        {"Tyson Exit",             0, 4015,  200, 4200,  430, 4080,  340, 3200,  100, 4250,  520,  60, 24, 6, WP_BEAM,          0},
        // 11a. S(5,0): climb up through gap x=4032..4096 over block (4096..4160, y=128) to drop shaft
        {"S(5,0) Shaft Entry",     0, 4168,   60, 4300,  260, 4210,  120, 3980,   10, 4320,  340,  60, 32, 6, WP_BEAM,          0},
        // 11b. S(5,0)->S(5,2): drop down shaft and graze LEFT edge of MoonBigFall trigger (4576, 1465)
        {"S(5,2) Moon Trigger",    0, 4565, 1460, 4600, 1620, 4576, 1520, 4000,   60, 4800, 1730,  80, 24, 6, WP_BEAM,          0},
        // 12. Dodge MoonBigFall while it smashes the x=4768 wall, standing safely on lower block (4448..4540, y=1664)
        {"S(5,2) Moon Cleared",    0, 4450, 1635, 4540, 1660, 4495, 1655, 4000, 1216, 4800, 1730,  80,  8, 6, WP_WAIT_MOON,     0},
        // 13. Enter warp (4800, 1216) -> rZelda (room 2)
        {"Enter rZelda",           2,    0,  900,  120, 1080, 4810, 1580, 4000, 1216, 4840, 1730,  60, 24, 6, WP_BEAM,          0},
        // 14. rZelda -> rGraveyard (room 4) via Lonk & warp (800, 960)
        {"Enter rGraveyard",       4,    0,  800,  160, 1060,  810,  990,    0,  900,  840, 1105, 110, 24, 6, WP_RIDE_LONK,     0},
        // 15a. rGraveyard S(0,1) -> S(1,1)
        {"rGrave S(0,1)->S(1,1)",  4,  810,  820,  960, 1160,  860, 1020,    6,  600,  980, 1200, 100, 24, 6, WP_BEAM,          0},
        // 15b. rGraveyard S(1,1): drop to floor y=1152 and cross lower cycle-spike tunnel to x=1455
        {"rGrave S(1,1) Tunnel",   4, 1430, 1085, 1475, 1148, 1455, 1130,  780,  940, 1520, 1180, 120, 24, 6, WP_BEAM,          0},
        // 15c. rGraveyard S(1,1): climb from tunnel exit (1432,1143) to middle block (1152,896)
        {"rGrave S(1,1) Ledge1",   4, 1140,  830, 1210,  892, 1168,  880, 1100,  800, 1520, 1180, 100, 24, 6, WP_BEAM,          0},
        // 15d. rGraveyard S(1,1): hop left onto block (992,832) safe gap (x=1024..1055)
        {"rGrave S(1,1) LeftStep", 4, 1020,  785, 1058,  828, 1038,  822,  940,  740, 1240,  920,  60, 24, 6, WP_BEAM,          0},
        // 15e. rGraveyard S(1,1): jump up-right over spikeUp (1216,704) onto right end of block (1152,736)
        {"rGrave S(1,1) TopRight", 4, 1248,  715, 1295,  732, 1265,  727,  940,  600, 1340,  860,  80, 24, 6, WP_BEAM,          0},
        // 15f. rGraveyard S(1,1) -> S(1,0): shoot homing BIRDs while climbing into S(1,0) (saveVeryHard 1408,480)
        {"rGrave S(1,1)->S(1,0)",  4, 1340,  420, 1530,  508, 1450,  480, 1140,  360, 1560,  840, 100, 32, 6, WP_SHOOT_BEAM,    0},
        // 15e. rGraveyard S(1,0): cross movingPlatform (1024,480) to left side (saveMedium 928,320)
        {"rGrave S(1,0) Left",     4,  830,  260,  960,  500,  890,  380,  800,  180, 1560,  580, 160, 96, 6, WP_BEAM,          0},
        // 15h. rGraveyard S(1,0): stand on left ledge at x=802..829, y=320..409
        {"rGrave S(1,0) LeftBlock",4,  802,  320,  829,  409,  816,  375,  785,  200, 1020,  540,  60, 16, 6, WP_BEAM,          0},
        // 15i. rGraveyard S(1,0): jump up-right from (816,407) onto upper ledge block (960,320) (y=311)
        {"rGrave S(1,0) UpperLedge",4, 960,  200, 1045,  311,  980,  280,  785,  140, 1120,  460,  60, 20, 6, WP_BEAM,          0},
        // 15j. rGraveyard S(1,0) -> S(2,0): cross upper ledge (block 960,320) into S(2,0)
        {"rGrave S(1,0)->S(2,0)",  4, 1620,   40, 1760,  340, 1660,  220,  940,   10, 1800,  340, 120, 20, 6, WP_SHOOT_BEAM,    0},
        // 15k. rGraveyard S(2,0): run right across block (1632,384) and drop at x=1952..1984 to y=471
        {"rGrave S(2,0) DropRight",4, 1945,  420, 1988,  480, 1968,  465, 1600,  160, 2000,  500,  60, 16, 6, WP_BEAM,          0},
        // 15l. rGraveyard S(2,0): run left and drop to floor y=535 left of block (1824,480)
        {"rGrave S(2,0) DropLeft", 4, 1700,  530, 1820,  542, 1780,  535, 1650,  400, 2000,  550,  80, 16, 6, WP_BEAM,          3},
        // 15m. rGraveyard S(2,0): run right under block (1824,480) to moving-platform shaft bottom
        {"rGrave S(2,0) Shaft",    4, 2085,  440, 2150,  542, 2110,  520, 1660,  440, 2170,  550,  80, 24, 6, WP_SHOOT_BEAM,    0},
        // 15h. rGraveyard S(2,0): climb 3 moving platforms to saveMedium (2016,128)
        {"rGrave S(2,0) Climb",    4, 1980,   40, 2140,  160, 2040,  120, 1940,   10, 2180,  560, 120, 48, 6, WP_SHOOT_BEAM,    0},
        // 15i. rGraveyard S(2,0) -> S(3,0): land on PillarMove (y=119) and hop OVER block (2368,96) into S(3,0)
        {"rGrave S(2,0)->S(3,0)",  4, 2440,   10, 2540,  220, 2460,   60, 1960,   10, 2560,  320, 100, 24, 6, WP_BEAM,          0},
        // 15j. rGraveyard S(3,0): clear SpikeUpExtend pyramid (2720,256) onto block (2816,320), then trigger MoonSmall (3008,352)
        {"rGrave S(3,0) OverPyr",  4, 2800,  140, 2900,  315, 2840,  130, 2380,  -20, 2960,  460, 120, 64, 4, WP_BEAM,          0},
        {"rGrave S(3,0) Moon",     4, 2990,  280, 3080,  440, 3020,  360, 2760,  -20, 3140,  520,  80, 24, 6, WP_BEAM,          0},
        // 15k. rGraveyard S(3,0) -> rMechaBirdoBoss (room 13) via warp (2400,1216)
        {"Enter rMechaBirdo",     13,    0,    0,  800,  608, 3060, 1220, 2400,   10, 3160, 1240, 140, 24, 6, WP_BEAM,          0},
        // 16. Mecha Birdo Boss fight (handed off to BossRushBot -> warps to rFactoryOutskirts room 6 at 32,976)
        {"Mecha Birdo Defeated",  13,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 900,  1, 4, WP_BOSS_BOT,      ORB_BIRDO},
        // 17a. rFactoryOutskirts S(0,1): clear StaticEgg & block (160,992) to mid platforms (x=320..420)
        {"Factory S(0,1) Mid",     6,  300,  860,  460,  990,  380,  975,   10,  700,  500, 1180,  60, 24, 6, WP_BEAM,          0},
        // 17b. rFactoryOutskirts S(0,1) -> S(1,1): double-jump across gap past block (512,992) onto (736,960)
        {"Factory S(0,1)->S(1,1)", 6,  805,  860,  940,  960,  860,  920,  260,  700,  960, 1010,  60, 20, 6, WP_BEAM,          0},
        // 17c. rFactoryOutskirts S(1,1): cross wide corridor to x=1260..1310 (just before 1312 spike gate)
        {"Factory S(1,1) PreGate", 6, 1255,  935, 1308, 1030, 1285,  990,  780,  860, 1320, 1180,  60, 16, 6, WP_BEAM,          0},
        // 17d. rFactoryOutskirts S(1,1): thread spike gate x=1312..1416 and clear spikeUp (1416,992)
        {"Factory S(1,1) OverGate",6, 1445,  935, 1475, 1010, 1455,  965, 1240,  900, 1490, 1120,  60, 20, 6, WP_BEAM,          0},
        // 17e. rFactoryOutskirts S(1,1) -> S(2,1): drop under block (1504,992) along floor (1248,1120)
        {"Factory S(1,1)->S(2,1)", 6, 1610, 1010, 1740, 1120, 1660, 1070, 1360,  920, 1760, 1140,  60, 16, 6, WP_BEAM,          0},
        // 17e. rFactoryOutskirts S(2,1): step up onto block (1760,992) (y=983)
        {"Factory S(2,1) Step1",   6, 1780,  945, 1875,  990, 1835,  978, 1580,  910, 1890, 1130,  60, 16, 6, WP_BEAM,          0},
        // 17f. rFactoryOutskirts S(2,1): drop under block (1888,1024) + spikeDowns to x=1965..2012
        {"Factory S(2,1) Under",   6, 1965, 1085, 2012, 1148, 1995, 1120, 1770,  930, 2040, 1160,  60, 16, 6, WP_BEAM,          0},
        // 17g1. rFactoryOutskirts S(2,1): climb right shaft x=1984..2075 up to y=900..940
        {"Factory S(2,1) ClimbL",  6, 2015,  880, 2080,  940, 2048,  910, 1940,  840, 2110, 1160,  80, 32, 6, WP_SHOOT_BEAM,    2},
        // 17g2. rFactoryOutskirts S(2,1): land on block (1952,896) (y=887) to refresh double-jump
        {"Factory S(2,1) LedgeL",  6, 1984,  875, 2045,  890, 2010,  887, 1970,  820, 2110, 1060,  60, 24, 6, WP_BEAM,          3},
        // 17g3. rFactoryOutskirts S(2,1): double-jump up x=1984..2016 to land on block (2016,768)
        {"Factory S(2,1) OverTop", 6, 2032,  730, 2090,  762, 2060,  759, 1970,  725, 2120,  900,  60, 24, 6, WP_SHOOT_BEAM,    2},
        // 17g3. rFactoryOutskirts S(2,1): run right above block (2016,768) to (2176..2235, 736..780)
        {"Factory S(2,1) TopR",    6, 2206,  835, 2238,  910, 2224,  760, 1970,  725, 2245,  920,  80, 32, 6, WP_SHOOT_BEAM,    0},
        // 17g4. rFactoryOutskirts S(2,1): drop down x=2144..2238 cleanly into lower corridor y=1058..1085
        {"Factory S(2,1) DropGap", 6, 2205, 1058, 2260, 1085, 2215, 1075, 2110,  730, 2270, 1140, 100, 48, 3, WP_BEAM,          0},
        // 17h. rFactoryOutskirts S(2,1) -> S(3,1): double-jump onto block (2208,1088) and run right into S(3,1)
        {"Factory S(2,1)->S(3,1)", 6, 2405, 1040, 2560, 1086, 2460, 1066, 2135,  940, 2600, 1120,  80, 24, 6, WP_BEAM,          0},
        // 17i. rFactoryOutskirts S(3,1): RyuButton / Ryu / FactoryCeiling puzzle (skip entering RyuWind before turning it off!)
        {"Factory S(3,1) Climb1",  6, 2550,  910, 2685,  955, 2665,  945, 2390,  900, 2720, 1095,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) MidL",    6, 2435,  910, 2480,  955, 2450,  945, 2400,  900, 2700,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) Up2",     6, 2435,  850, 2550,  892, 2480,  878, 2400,  835, 2680,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) GapR",    6, 2600,  845, 2685,  892, 2648,  878, 2420,  820, 2700,  900,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) Up3",     6, 2600,  755, 2685,  824, 2648,  800, 2590,  735, 2700,  900,  60, 20, 6, WP_BEAM,          3},
        {"Factory S(3,1) RyuOff",  6, 2410,  725, 2495,  825, 2450,  760, 2400,  720, 2700,  835,  60, 20, 6, WP_RYU_BTN_OFF,   0},
        {"Factory S(3,1) DropOff",   6, 2580,  845, 2685,  892, 2648,  878, 2400,  720, 2700,  900,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) DropL1",    6, 2435,  910, 2480,  955, 2450,  945, 2400,  835, 2700,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) DropFloor", 6, 2610, 1040, 2685, 1086, 2660, 1070, 2400,  900, 2710, 1095,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) RyuTrig2",  6, 2730, 1000, 2820, 1075, 2785, 1055, 2550, 1000, 2900, 1095,  60, 24, 6, WP_RYU_TRIGGER,   0},
        {"Factory S(3,1) RetFloor",  6, 2600, 1040, 2705, 1086, 2660, 1070, 2550, 1000, 2800, 1140,  40, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) Climb2",    6, 2550,  910, 2685,  955, 2610,  945, 2400,  900, 2900, 1140,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) MidL2",     6, 2435,  910, 2480,  955, 2450,  945, 2400,  900, 2700,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) Up2B",      6, 2435,  850, 2550,  892, 2480,  878, 2400,  835, 2680,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) GapRB",     6, 2600,  845, 2685,  892, 2648,  878, 2420,  820, 2700,  900,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) Up3B",      6, 2600,  755, 2685,  824, 2648,  800, 2590,  735, 2700,  900,  60, 20, 6, WP_BEAM,          3},
        {"Factory S(3,1) RyuOn",     6, 2410,  725, 2495,  825, 2450,  760, 2400,  720, 2700,  835,  60, 20, 6, WP_RYU_BTN_ON,    0},
        // 17i3. Drop back down and ride RyuWind shaft up through broken FactoryCeiling to rCastlevania (room 7)
        {"Factory S(3,1) DropOffB",  6, 2580,  845, 2685,  892, 2648,  878, 2400,  720, 2700,  900,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) DropL1B",   6, 2435,  910, 2480,  955, 2450,  945, 2400,  835, 2700,  965,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) DropFlrB",  6, 2610, 1040, 2685, 1086, 2660, 1070, 2400,  900, 2710, 1095,  60, 16, 6, WP_BEAM,          0},
        {"Factory S(3,1) ToExit",    6, 2730, 1000, 2860, 1086, 2790, 1070, 2550, 1000, 2900, 1095,  60, 16, 6, WP_BEAM,          0},
        {"Enter rCastlevania2",    7,    0,    0, 1600, 1216, 2816,  560, 2720,  400, 2910, 1100, 120, 24, 6, WP_BEAM,          0},
        // 18a. rCastlevania S(1,1): stairs left to block (1248,928) -> (1120,1056) -> (928,960) -> (928,832) -> (864,704) -> S(1,0)
        {"Castle S(1,1) Stairs",   7, 1220,  890, 1315,  935, 1265,  918, 1200,  850, 1590, 1050,  60, 16, 6, WP_BEAM,          0},
        {"Castle S(1,1) LowBlk",   7, 1100, 1015, 1165, 1060, 1136, 1046, 1080,  850, 1330, 1150,  60, 16, 6, WP_BEAM,          0},
        {"Castle S(1,1) Mid1",     7,  910,  915,  975,  960,  944,  948,  800,  860, 1170, 1150,  60, 16, 6, WP_BEAM,          0},
        {"Castle S(1,1) Mid2",     7,  910,  785,  975,  832,  944,  820,  800,  740, 1060,  970,  60, 16, 6, WP_BEAM,          0},
        {"Castle S(1,1) Top1L",    7,  860,  680,  898,  700,  880,  695,  800,  600, 1040,  850,  60, 20, 6, WP_BEAM,          3},
        {"Castle S(1,1) FallStair",7,  970,  610, 1065,  670, 1016,  645,  830,  560, 1140,  725,  60, 24, 6, WP_BEAM,          0},
        {"Castle S(1,1) Stairs2",  7,  885,  490,  985,  575,  935,  535,  840,  450, 1160,  725,  80, 48, 6, WP_BEAM,          0},
        // 18b. rCastlevania S(1,0): cross right via movingPlatform (1373,490) to right blocks (1312,416) -> (1328,352) -> movingPlatform (864,288) -> S(0,0)
        {"Castle S(1,0) Right1",   7, 1280,  370, 1390,  420, 1340,  405,  860,  340, 1420,  575, 160, 96, 6, WP_BEAM,          1},
        {"Castle S(1,0) LedgeR",   7, 1306,  310, 1385,  345, 1340,  327, 1240,  240, 1420,  430,  60, 20, 6, WP_BEAM,          0},
        {"Castle S(1,0) BoardP",   7, 1140,  265, 1295,  283, 1220,  279, 1100,  170, 1410,  355, 120, 96, 4, WP_BEAM,          3},
        {"Castle S(1,0) RideL",    7,  905,  240,  975,  302,  935,  279,  880,  160, 1400,  315, 220, 96, 4, WP_BEAM,          1},
        {"Castle S(1,0)->S(0,0)",  7,  730,  400,  820,  480,  768,  468,  720,  220, 1020,  520,  80, 24, 6, WP_BEAM,          0},
        // 18c. rCastlevania S(0,0): cross movingPlatforms left to warp (-32,224) -> rDraculaBoss (room 12)
        {"Castle S(0,0) Mid1",     7,  460,  260,  540,  320,  495,  308,  440,  220,  830,  520, 120, 24, 6, WP_BEAM,          0},
        {"Castle S(0,0) Mid2",     7,  240,  240,  360,  330,  310,  280,  220,  200,  560,  520, 120, 32, 6, WP_BEAM,          3},
        {"Castle S(0,0) LowL",     7,  110,  420,  210,  495,  144,  468,   90,  220,  420,  535, 140, 48, 6, WP_BEAM,          0},
        {"Enter rDraculaBoss",    12,    0,    0,  800,  608,   10,  320,  -40,  200,  220,  535,  80, 20, 6, WP_BEAM,          0},
        // 19. Dracula Boss fight (handed off to BossRushBot -> warps to rFactoryOutskirts room 6 at 2464,1072)
        {"Dracula Defeated",      12,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 900,  1, 4, WP_BOSS_BOT,      ORB_DRACULA},
        // 20a. Post-Dracula: rFactoryOutskirts (2464,1072) -> RyuWind shaft -> warp 002BDFFA -> (3040,624) -> rGuyEntrance (room 8)
        {"Factory PostDrac Shaft", 6, 2740, 1000, 2860, 1086, 2800, 1070, 2440,  980, 2900, 1095,  60, 16, 6, WP_BEAM,          0},
        {"Factory PostDrac Top",   6, 3000,  580, 3190,  800, 3100,  640, 2720,  520, 3210, 1100,  80, 20, 6, WP_BEAM,          0},
        {"Enter rGuyEntrance",     8,    0,    0,  800,  608, 3210,  700, 2980,  580, 3240, 1095,  60, 16, 6, WP_BEAM,          0},
        // 20b. rGuyEntrance (room 8) -> drop into warp (64,512) -> rGuy1 (room 0) at (2577,1303)
        {"Return rGuy1",           0, 2400, 1216, 2800, 1450,  144,  520,    0,    0,  260,  580,  80, 20, 6, WP_BEAM,          0},
        // 20c. rGuy1 S(3,2) -> S(2,2) -> S(1,2) -> S(0,2) -> warp (352,1824) -> rKraidgiefLair (room 3)
        {"rGuy1 Left TrigSpk",     0, 2980, 1420, 3120, 1436, 3050, 1431, 2400, 1260, 3160, 1520,  60, 16, 6, WP_BEAM,          0},
        {"rGuy1 SafeWall1",        0, 3142, 1420, 3164, 1436, 3154, 1431, 3020, 1340, 3166, 1445,  30, 16, 6, WP_WAIT_FIRST_SPIKE, 99},
        {"rGuy1 WaitRetract",      0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 120,  1, 4, WP_WAIT_FIRST_SPIKE, 0},
        {"rGuy1 DropSafe2L",       0, 2436, 1545, 2458, 1562, 2445, 1559, 2432, 1340, 3166, 1568, 120, 16, 6, WP_BEAM,          0},
        {"rGuy1 WaitReset",        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 160,  1, 4, WP_WAIT_FIRST_SPIKE, 1},
        {"rGuy1 ReTrigSpk",        0, 2500, 1420, 2585, 1436, 2544, 1431, 2432, 1340, 2620, 1568,  40, 16, 6, WP_WAIT_FIRST_SPIKE, 99},
        {"rGuy1 DropDodge",        0, 2436, 1545, 2458, 1562, 2445, 1559, 2432, 1340, 2620, 1568,  30, 16, 6, WP_BEAM,          0},
        {"rGuy1 WaitClear",        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,  40,  1, 4, WP_WAIT_FIRST_SPIKE, 2},
        {"rGuy1 ClimbHole1",       0, 2495, 1380, 2585, 1415, 2544, 1400, 2432, 1330, 2620, 1568,  40, 20, 6, WP_BEAM,          0},
        {"rGuy1 Left S(2,2) In",   0, 2240, 1340, 2390, 1440, 2300, 1390, 2200, 1330, 2620, 1568,  60, 16, 6, WP_BEAM,          0},
        {"rGuy1 S(2,2) PlatL",     0, 1720, 1320, 1860, 1500, 1760, 1410, 1680, 1270, 2400, 1620, 100, 24, 6, WP_BEAM,          0},
        {"rGuy1 S(1,2) In",        0, 1490, 1340, 1580, 1410, 1530, 1375, 1440, 1270, 1900, 1620,  80, 24, 6, WP_BEAM,          0},
        {"rGuy1 S(1,2) Mid",       0, 1120, 1560, 1270, 1630, 1180, 1615,  860, 1300, 1600, 1740,  80, 16, 6, WP_BEAM,          0},
        {"rGuy1 S(1,2)->S(0,2)",   0,  720, 1330,  860, 1440,  780, 1390,  680, 1270, 1320, 1740, 100, 20, 6, WP_BEAM,          0},
        {"rGuy1 S(0,2) Safe",      0,  770, 1410,  785, 1435,  780, 1431,  720, 1270,  880, 1460,  40, 16, 6, WP_BEAM,          0},
        {"rGuy1 WaitSnifitF",      0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 120,  1, 4, WP_WAIT_FIRST_SPIKE, 3},
        {"rGuy1 S(0,2) Over512D",  0,  360, 1290,  495, 1465,  420, 1420,  310, 1270,  810, 1620,  50, 48, 6, WP_BEAM,          0},
        // 20d. rGuy1 S(0,2): bounce on SnifitBullet #3, trigger rotato=1 & stand left of Snifit(64,1504) on block(0,1568) so SnifitCannon shoots Snifit, disabling the laser!
        {"rGuy1 S(0,2) Bounce2",   0,  270, 1410,  420, 1500,  340, 1488,  268, 1340,  520, 1660,  50, 48, 6, WP_BEAM,         19},
        {"rGuy1 S(0,2) KillSnifit",0,   16, 1480,  160, 1565,   42, 1559,   16, 1280,  420, 1660,  80, 48, 6, WP_BEAM,         17},
        {"Enter rKraidgiefLair",   3,    0,    0, 6400, 1824,  384, 1820,   16, 1280,  480, 1860,  80, 48, 6, WP_BEAM,          0},
        // 21a. rKraidgiefLair S(0,0): wait safely in empty right column (x=512..544) while Tetris stacks to y=192, then climb & escape!
        {"Kraid S(0,0) SafeCol2",  3,  524,  540,  540,  575,  530,  567,  220,    0,  550,  580,  40, 12, 6, WP_BEAM,          0},
        {"Kraid S(0,0) WaitTet1B", 3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 200,  1, 4, WP_WAIT_FIRST_SPIKE, 5},
        {"Kraid S(0,0) HopCol6",   3,  360,  380,  430,  520,  395,  470,  320,  350,  550,  580,  40, 16, 6, WP_BEAM,          0},
        {"Kraid S(0,0) WaitClear", 3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,  60,  1, 4, WP_WAIT_FIRST_SPIKE, 6},
        {"Kraid S(0,0) BackCol9",  3,  524,  540,  540,  575,  530,  567,  400,  350,  550,  580,  40, 12, 6, WP_BEAM,          0},
        {"Kraid S(0,0) Wait850",   3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 100,  1, 4, WP_WAIT_FIRST_SPIKE, 7},
        {"Kraid S(0,0) OverCol6",  3,  380,  300,  446,  415,  420,  330,  360,  240,  550,  580,  55, 16, 6, WP_BEAM,          0},
        {"Kraid S(0,0) ToCol0",    3,  230,  360,  252,  415,  240,  390,  220,  200,  460,  580,  50, 32, 6, WP_BEAM,          0},
        {"Kraid S(0,0) HugLeft",   3,  230,  360,  244,  415,  236,  407,  220,  340,  260,  430,  10, 12, 6, WP_BEAM,          0},
        {"Kraid S(0,0) Wait1760",  3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 200,  1, 4, WP_WAIT_FIRST_SPIKE, 8},
        {"Kraid S(0,0) Climb1R",   3,  460,  310,  505,  350,  485,  343,  220,  260,  520,  450,  40, 16, 6, WP_BEAM,          0},
        {"Kraid S(0,0) WaitTet2",  3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 100,  1, 4, WP_WAIT_FIRST_SPIKE, 4},
        {"Kraid S(0,0) Climb2",    3,  384,  150,  450,  190,  420,  183,  220,  120,  550,  380,  60, 20, 6, WP_BEAM,          0},
        {"Kraid S(0,0) Exit",      3,  545,   50,  640,   92,  580,   80,  350,    0,  660,  220,  35, 20, 6, WP_BEAM,          0},
        {"Kraid S(0,0)->S(1,0)",   3,  810,   50,  960,  150,  860,   85,  530,   40,  980,  260,  40, 12, 6, WP_BEAM,          0},
        // 21b. rKraidgiefLair S(1,0): drop to floor, cross FlyingSpike, walljump up x=1216, drop into S(2,0)
        {"Kraid S(1,0) Floor",     3,  980,  440, 1060,  540, 1030,  470,  800,   40, 1120,  560,  60, 16, 6, WP_BEAM,          0},
        {"Kraid S(1,0) WallBase",  3, 1220,  320, 1300,  412, 1260,  380,  970,  260, 1360,  550,  80, 20, 6, WP_BEAM,          0},
        {"Kraid S(1,0) OverSpk",   3, 1410,   80, 1520,  240, 1460,  140, 1200,   40, 1560,  430,  80, 24, 6, WP_BEAM,          0},
        {"Kraid S(1,0)->S(2,0)",   3, 1610,  480, 1710,  570, 1650,  535, 1380,   80, 1740,  580,  60, 16, 6, WP_BEAM,          0},
        // 21c. rKraidgiefLair S(2,0): jump spikes, trigger WheelTrap (1888), climb D-stairs (2240,448)->(2368,288) into S(3,0)!
        {"Kraid S(2,0) MidFloor",  3, 1980,  460, 2120,  575, 2040,  455, 1600,  340, 2240,  580,  60, 20, 6, WP_BEAM,          0},
        {"Kraid S(2,0) Stair1",    3, 2235,  390, 2310,  446, 2265,  438, 1950,  320, 2340,  580,  50, 16, 6, WP_BEAM,          0},
        {"Kraid S(2,0)->S(3,0)",   3, 2410,  200, 2540,  380, 2460,  260, 2200,  140, 2600,  460,  60, 16, 6, WP_BEAM,          0},
        // 21d. rKraidgiefLair S(3,0): cross D-bridge (y=480) ahead of WheelTrap, climb WalljumpL (2944) + WalljumpR (3076) into S(4,0)
        {"Kraid S(3,0) Bridge",    3, 2860,  420, 2945,  478, 2910,  465, 2400,  180, 2960,  540,  60, 16, 6, WP_BEAM,          0},
        {"Kraid S(3,0) ClimbW",    3, 2970,  180, 3070,  310, 3010,  240, 2830,   80, 3100,  490,  80, 20, 6, WP_BEAM,          0},
        {"Kraid S(3,0) TopLedge",  3, 3090,   60, 3260,  126, 3150,  110, 2940,   40, 3280,  420,  80, 24, 6, WP_BEAM,          0},
        {"Kraid S(3,0)->S(4,0)",   3, 3490,  240, 3580,  360, 3520,  290, 3080,   40, 3600,  420,  80, 20, 6, WP_BEAM,          0},
        // 21e. rKraidgiefLair S(4,0): climb walljump chimney (3456..3744) through y=224 tunnel at x=3744 -> enter S(5,0)
        {"Kraid S(4,0) Chimney",   3, 3645,  260, 3740,  360, 3700,  290, 3480,  220, 3750,  560,  80, 20, 6, WP_BEAM,          0},
        {"Kraid S(4,0) Under115",  3, 3715,  260, 3742,  350, 3732,  300, 3620,  220, 3750,  420,  40, 20, 6, WP_BEAM,          0},
        {"Kraid S(4,0) OverSpk",   3, 3790,  160, 3960,  254, 3860,  210, 3680,  150, 4000,  420,  90, 24, 6, WP_BEAM,          0},
        {"Kraid S(4,0)->S(5,0)",   3, 4020,  120, 4180,  340, 4080,  240, 3780,   40, 4220,  420,  60, 16, 6, WP_BEAM,          0},
        // 21f. rKraidgiefLair S(5,0): cross D-bridge (y=512) ahead of WheelTrap, hide in L/R alcove (4640..4768), wait for WheelTrap to smash DD wall -> S(6,0)
        {"Kraid S(5,0) Bridge",    3, 4560,  450, 4645,  510, 4610,  495, 4000,  120, 4680,  540,  80, 16, 6, WP_BEAM,          0},
        {"Kraid S(5,0) Alcove",    3, 4670,  240, 4765,  330, 4680,  280, 4560,  210, 4770,  520,  90, 24, 6, WP_BEAM,          0},
        {"Kraid S(5,0) WaitWhl2",  3,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 500,  1, 4, WP_WAIT_FIRST_SPIKE, 9},
        {"Kraid S(5,0)->S(6,0)",   3, 4840,  460, 5050,  575, 4960,  560, 4640,  220, 5080,  580,  80, 20, 6, WP_BEAM,          0},
        // 21g. rKraidgiefLair S(6,0) -> S(6,1): hop ^.^ (5120..5216) then sprint straight down shaft & over ^ (5472,896) past FallingCave
        {"Kraid S(6,0) OverSpk2",  3, 5225,  400, 5310,  570, 5260,  430, 4820,  360, 5320,  580,  80, 20, 6, WP_BEAM,          0},
        // 21h. rKraidgiefLair S(6,1): sprint straight down shaft past FallingCave & over ^ (5472,896) -> drop tx=173 hole -> left under overhang -> climb L(5088)/R(5216) -> cross left -> drop tx=155 -> tx=157 chute -> S(6,2)
        {"Kraid S(6,1) TopR",      3, 5504,  840, 5565,  926, 5530,  880, 5210,  380, 5575,  935,  30, 28, 6, WP_BEAM,          0},
        {"Kraid S(6,1) HoleR",     3, 5440,  995, 5570, 1055, 5552, 1040, 5480,  830, 5590, 1060,  60, 20, 6, WP_BEAM,          0},
        {"Kraid S(6,1) LowL",      3, 5120,  960, 5215, 1055, 5160, 1030, 5100,  940, 5580, 1060,  80, 16, 6, WP_BEAM,          0},
        {"Kraid S(6,1) ClimbM",    3, 5100,  630, 5200,  705, 5130,  665, 5080,  620, 5250, 1060, 100, 24, 6, WP_BEAM,          0},
        {"Kraid S(6,1) LeftTop",   3, 4940,  640, 5020,  780, 4976,  720, 4880,  620, 5200,  820,  60, 20, 6, WP_BEAM,          0},
        {"Kraid S(6,1) DropMid",   3, 5020,  920, 5058, 1020, 5040,  960, 4890,  640, 5070, 1040,  80, 20, 6, WP_BEAM,          0},
        {"Kraid S(6,1)->S(6,2)",   3, 4995, 1320, 5060, 1460, 5030, 1380, 4985,  920, 5070, 1500,  80, 20, 6, WP_BEAM,          0},
        // 21i. rKraidgiefLair S(6,2): drop under L(5056,1472) onto R(5152,1536) -> climb right shaft -> drop into warp (5248,1824) -> rKraidgiefBoss (room 11)
        {"Kraid S(6,2) UnderL2",   3, 5130, 1525, 5155, 1575, 5148, 1545, 4990, 1300, 5165, 1620,  60, 24, 6, WP_BEAM,          0},
        {"Kraid S(6,2) ShaftR",    3, 5160, 1280, 5320, 1370, 5240, 1320, 5050, 1250, 5380, 1620, 100, 24, 6, WP_BEAM,          0},
        {"Enter rKraidgiefBoss",  11,    0,    0, 1600, 1216, 5300, 1820, 5160, 1240, 5420, 1860,  80, 16, 6, WP_BEAM,          0},
        // 22. Kraidgief Boss fight (handed off to BossRushBot -> warps to rMegaman room 1 at 32,400)
        {"Kraidgief Defeated",    11,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 900,  1, 4, WP_BOSS_BOT,      ORB_KRAIDGIEF},
        // 23a. rMegaman S(0,0) -> S(1,0) -> S(2,0) (QuickLaser) -> S(2,1) -> rBowserBoss (room 10)
        {"Mega S(0,0) Entry",      1,  280,  200,  380,  286,  330,  250,    0,  170,  400,  415,  80, 20, 6, WP_BEAM,          0},
        {"Mega S(0,0) Plat1",      1,  530,  180,  620,  260,  560,  230,  260,   60,  650,  540,  80, 20, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(0,0) Plat2",      1,  630,   80,  690,  126,  656,  118,  520,   50,  760,  340,  60, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(0,0)->S(1,0)",    1,  820,  140,  890,  365,  848,  330,  620,   60,  930,  540,  90, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(1,0) Pillar1B",   1, 1032,  140, 1140,  360, 1060,  220,  780,  120, 1160,  540,  90, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(1,0) MidGap",     1, 1210,  330, 1320,  445, 1260,  390,  980,  140, 1340,  540,  90, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(1,0) ClimbR2",    1, 1344,   70, 1440,  154, 1365,  140, 1180,   60, 1500,  540, 100, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(1,0) LedgeR",     1, 1575,  110, 1685,  158, 1640,  148, 1320,   65, 1700,  220,  60, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(1,0)->S(2,0)",    1, 1732,   60, 1800,  210, 1760,  120, 1560,   30, 1820,  220,  60, 20, 6, WP_SHOOT_BEAM,    0},
        // 23b. rMegaman S(2,0) QuickLaser maze: right along y=224 -> drop x=2336 -> left along y=320 -> drop x=1824 -> right along y=448 -> drop x=2350 into S(2,1)
        {"Mega S(2,0) QL1",        1, 2295,  250, 2365,  315, 2335,  290, 1700,   30, 2380,  340, 100, 20, 6, WP_SHOOT_BEAM,    0},
        {"Mega S(2,0) QL2",        1, 1790,  345, 1860,  440, 1825,  390, 1770,  240, 2380,  460, 100, 20, 6, WP_BEAM,          0},
        {"Mega S(2,0)->S(2,1)",    1, 2325,  620, 2370,  730, 2350,  680, 1780,  340, 2380,  750, 120, 20, 6, WP_BEAM,          0},
        // 23c. rMegaman S(2,1): wait on ledge for movingPlatform (00225927) -> ride left -> cross lower platforms -> Hammer -> warp (2400,960) -> rBowserBoss (room 10)
        {"Mega S(2,1) LedgeR",     1, 2310,  710, 2365,  732, 2335,  725, 2290,  610, 2375,  740,  40, 16, 6, WP_BEAM,          0},
        {"Mega S(2,1) WaitP1",     1,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 120,  1, 4, WP_WAIT_FIRST_SPIKE, 10},
        {"Mega S(2,1) TopL",       1, 1790,  700, 1890,  890, 1830,  780, 1760,  620, 2380,  820, 120, 48, 6, WP_BEAM,          1},
        {"Mega S(2,1) LowL",       1, 1790,  980, 1920, 1080, 1860, 1030, 1760,  660, 2000, 1140,  80, 24, 6, WP_BEAM,          0},
        {"Mega S(2,1) LowM",       1, 2040,  960, 2220, 1080, 2140, 1030, 1780,  920, 2260, 1140, 100, 24, 6, WP_BEAM,          0},
        {"Enter rBowserBoss",     10,    0,    0, 1600,  608, 2400,  990, 2020,  900, 2420, 1140, 100, 24, 6, WP_BEAM,          0},
        // 24. Bowser Boss fight (handed off to BossRushBot -> warps to rBowserBoss (832,496) with ORB_BOWSER)
        {"Bowser Defeated",       10,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 3000, 1, 4, WP_BOSS_BOT,      ORB_BOWSER},
        // 25a. rBowserBoss exit corridor (FallingCeiling) -> warp (1600,448) -> rFactoryOutskirts (850,3508)
        {"Bowser Exit Past1120",  10, 1152,  365, 1240,  450, 1180,  395,  810,  220, 1260,  530, 100, 64, 3, WP_BEAM,          0},
        {"Bowser Exit Over1440",  10, 1455,  340, 1520,  460, 1470,  395, 1130,  260, 1540,  560, 130, 64, 3, WP_BEAM,          0},
        {"Bowser Exit Out",        6,    0,    0, 4800, 3648, 1600,  395, 1420,  260, 1620,  560,  60, 24, 3, WP_BEAM,          0},
        // 25b. rFactoryOutskirts (850,3508): climb col 1 S(1,5) -> S(1,4) -> S(1,3) -> S(1,2) -> S(1,1) -> S(2,1) -> S(3,1) -> rGuyEntrance (room 8)
        {"Out S(1,5) Clear",       6, 1005, 3440, 1080, 3515, 1030, 3500,  820, 3420, 1120, 3530,  40,  8, 6, WP_BEAM,          0},
        {"Out S(1,5) Pad0",        6,  900, 3405,  984, 3422,  955, 3415,  820, 3340, 1260, 3530,  50, 10, 6, WP_BEAM,          0},
        {"Out S(1,5) Ledge1",      6, 1105, 3260, 1220, 3326, 1160, 3300,  820, 3180, 1260, 3440,  50, 18, 6, WP_BEAM,          0},
        {"Out S(1,5) Ledge2",      6,  860, 3130,  995, 3198,  920, 3165,  820, 3040, 1260, 3340,  60, 18, 6, WP_BEAM,          0},
        {"Out S(1,5) Ledge3",      6, 1110, 3030, 1215, 3102, 1160, 3075,  820, 2960, 1260, 3210,  60, 18, 6, WP_BEAM,          0},
        {"Out S(1,5)->S(1,4)",     6, 1220, 2900, 1340, 3006, 1280, 2965,  820, 2820, 1420, 3120,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,4) Step0",       6, 1300, 2840, 1410, 2910, 1350, 2895, 1200, 2800, 1480, 3030,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,4) ClearR",      6, 1415, 2940, 1480, 3006, 1440, 2995, 1240, 2880, 1520, 3030,  40, 10, 6, WP_BEAM,          0},
        {"Out S(1,4) Ledge91",     6, 1344, 2850, 1408, 2910, 1375, 2900, 1300, 2810, 1520, 3020,  40, 10, 6, WP_BEAM,          0},
        {"Out S(1,4) Ledge89",     6, 1248, 2780, 1340, 2846, 1280, 2835, 1220, 2740, 1440, 2930,  40, 10, 6, WP_BEAM,          0},
        {"Out S(1,4) Step1",       6, 1050, 2740, 1160, 2814, 1100, 2785,  820, 2660, 1360, 2920,  60, 14, 6, WP_BEAM,          0},
        {"Out S(1,4) Step2",       6,  850, 2650,  910, 2718,  880, 2690,  800, 2560, 1200, 2830,  60, 24, 6, WP_BEAM,          3},
        {"Out S(1,4) Step3",       6,  985, 2550, 1095, 2622, 1040, 2595,  800, 2460, 1260, 2730,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,4) Step4",       6, 1115, 2420, 1235, 2494, 1175, 2470,  800, 2340, 1260, 2630,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,4) TopR",        6, 1255, 2320, 1380, 2398, 1300, 2375, 1080, 2240, 1420, 2510,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,4) Hole49",      6, 1550, 2340, 1598, 2398, 1580, 2385, 1240, 2310, 1610, 2420,  50, 10, 6, WP_BEAM,          0},
        {"Out S(1,4)->S(1,3)",     6, 1480, 2200, 1565, 2270, 1540, 2255, 1460, 2140, 1610, 2410,  50, 14, 6, WP_BEAM,          0},
        {"Out S(1,3) Ledge66",     6, 1310, 2070, 1365, 2142, 1330, 2125, 1220, 2000, 1610, 2280,  60, 14, 6, WP_BEAM,          0},
        {"Out S(1,3) Step66",      6, 1342, 2080, 1378, 2110, 1358, 2100, 1280, 2050, 1410, 2180,  40, 12, 6, WP_BEAM,          0},
        {"Out S(1,3) OverSpin",    6, 1535, 2050, 1595, 2110, 1560, 2095, 1320, 1980, 1610, 2180,  50, 16, 6, WP_BEAM,          0},
        {"Out S(1,3) Pad63R",      6, 1425, 1950, 1480, 2014, 1460, 1995, 1400, 1900, 1610, 2130,  50, 14, 6, WP_BEAM,          0},
        {"Out S(1,3) Pad63L",      6, 1250, 1950, 1305, 2014, 1275, 1995, 1220, 1900, 1500, 2040,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,3) TopL",        6, 1020, 1820, 1180, 1886, 1080, 1870,  900, 1760, 1420, 2050,  70, 14, 6, WP_BEAM,          0},
        {"Out S(1,3) Ride59",      6, 1055, 1902, 1105, 1945, 1070, 1915, 1040, 1850, 1220, 2000,  50, 24, 4, WP_BEAM,          2},
        {"Out S(1,3) Plat59",      6,  925, 1825,  990, 1885,  955, 1885,  820, 1780, 1120, 2040,  80, 36, 4, WP_BEAM,          0},
        {"Out S(1,3)->S(1,2)",     6,  880, 1680,  985, 1758,  940, 1730,  800, 1640, 1080, 1960,  70, 16, 6, WP_BEAM,          0},
        {"Out S(1,2) HitPR",       6,  928, 1750,  975, 1770,  945, 1762,  900, 1680, 1000, 1800,  30, 12, 6, WP_SHOOT_BEAM,   11},
        {"Out S(1,2) Plat33",      6, 1058, 1620, 1086, 1768, 1068, 1645,  900, 1580, 1110, 1800,  60, 16, 6, WP_BEAM,          0},
        {"Out S(1,2) Up33",        6,    0,    0,    0, 1596,    0,    0,    0,    0,    0,    0, 700,  1, 1, WP_WAIT_ELEVATOR, 0},
        {"Out S(1,2) Jump37",      6, 1185, 1565, 1196, 1600, 1189, 1588, 1055, 1550, 1212, 1630,  50, 24, 3, WP_BEAM,          3},
        {"Out S(1,2) Ride37a",     6,    0,    0,    0, 1545,    0,    0,    0,    0,    0,    0, 400,  1, 1, WP_WAIT_ELEVATOR, 0},
        {"Out S(1,2) Step37R",     6, 1196, 1520, 1208, 1550, 1202, 1540, 1180, 1500, 1215, 1560,  20, 12, 3, WP_BEAM,          3},
        {"Out S(1,2) Up37b",       6,    0,    0,    0, 1458,    0,    0,    0,    0,    0,    0, 600,  1, 1, WP_WAIT_ELEVATOR, 0},
        {"Out S(1,2) Jump33b",     6, 1056, 1430, 1086, 1468, 1064, 1448, 1040, 1410, 1212, 1475,  60, 20, 4, WP_BEAM,          3},
        {"Out S(1,2) Edge33L",     6, 1050, 1430, 1054, 1462, 1051, 1446, 1048, 1420, 1090, 1468,  20, 12, 2, WP_BEAM,          3},
        {"Out S(1,2) Jump29",      6,  928, 1415,  965, 1460,  955, 1435,  924, 1405, 1060, 1470,  35, 32, 3, WP_BEAM,          3},
        {"Out S(1,2) Ledge51",     6,  866, 1610,  900, 1630,  880, 1623,  864, 1410,  990, 1640,  60, 20, 4, WP_BEAM,          3},
        {"Out S(1,2) Wait26",      6,    0, 1605,    0, 1618,    0,    0,    0,    0,    0,    0, 4000, 1, 1, WP_WAIT_ELEVATOR, 13},
        {"Out S(1,2) On26",        6,  853, 1585,  858, 1615,  856, 1605,  832, 1560,  910, 1635,  30, 16, 3, WP_BEAM,          3},
        {"Out S(1,2) Ride26",      6,    0,    0,    0, 1425,    0,    0,    0,    0,    0,    0, 1200, 1, 1, WP_WAIT_ELEVATOR, 0},
        {"Out S(1,2) Ledge42",     6,  866, 1318,  894, 1342,  880, 1335,  800, 1280,  910, 1450,  60, 24, 3, WP_BEAM,          3},
        {"Out S(1,2)->S(1,1)",     6,  850, 1170,  940, 1250,  880, 1210,  800, 1150, 1020, 1360,  70, 16, 6, WP_BEAM,          0},
        {"Out S(1,1) ClimbR",      6, 1260, 1040, 1440, 1118, 1360, 1090,  800,  960, 1500, 1290,  80, 12, 6, WP_BEAM,          0},
        {"Out2 S(1,1) PreGate",    6, 1255,  935, 1308, 1030, 1285,  990, 1200,  860, 1320, 1140,  60, 16, 6, WP_BEAM,          0},
        {"Out2 S(1,1) OverGate",   6, 1445,  935, 1475, 1010, 1455,  965, 1240,  900, 1490, 1120,  60, 20, 6, WP_BEAM,          0},
        {"Out2 S(1,1)->S(2,1)",    6, 1610, 1010, 1740, 1120, 1660, 1070, 1360,  920, 1760, 1140,  60, 16, 6, WP_BEAM,          0},
        {"Out2 S(2,1) Step1",      6, 1780,  945, 1875,  990, 1835,  978, 1580,  910, 1890, 1130,  60, 16, 6, WP_BEAM,          0},
        {"Out2 S(2,1) Under",      6, 1965, 1085, 2012, 1148, 1995, 1120, 1770,  930, 2040, 1160,  60, 16, 6, WP_BEAM,          0},
        {"Out2 S(2,1) ClimbMid",   6, 2015,  880, 2080,  955, 2048,  910, 1940,  840, 2110, 1160,  60, 16, 6, WP_SHOOT_BEAM,    2},
        {"Out2 S(2,1) LedgeL",     6, 1984,  875, 2045,  890, 2010,  887, 1970,  820, 2110, 1030,  50, 20, 4, WP_BEAM,          3},
        {"Out2 S(2,1) OverTop",    6, 2032,  730, 2090,  762, 2060,  759, 1970,  725, 2120,  900,  60, 24, 6, WP_SHOOT_BEAM,    2},
        {"Out2 S(2,1) TopR",       6, 2206,  835, 2238,  910, 2224,  760, 1970,  725, 2245,  920,  80, 32, 6, WP_SHOOT_BEAM,    0},
        {"Out2 S(2,1) DropGap",    6, 2205, 1058, 2260, 1085, 2224, 1072, 2110,  730, 2265, 1140,  80, 48, 3, WP_BEAM,          0},
        {"Out2 S(2,1)->S(3,1)",    6, 2405, 1040, 2560, 1086, 2460, 1066, 2135, 1020, 2600, 1100,  60, 12, 6, WP_BEAM,          0},
        {"Out2 PostDrac Shaft",    6, 2740, 1000, 2860, 1086, 2800, 1070, 2390,  980, 2900, 1095,  60, 12, 6, WP_BEAM,          0},
        {"Out2 PostDrac Top",      6, 3000,  580, 3190,  800, 3100,  640, 2720,  520, 3210, 1100,  80, 14, 6, WP_BEAM,          0},
        {"Out2->rGuyEntrance",     8,    0,    0,  800,  608, 3210,  700, 2980,  580, 3240, 1095,  60, 16, 6, WP_BEAM,          0},
        // 25c. rGuyEntrance (room 8) -> rGuy1 (room 0) -> S(1,2) BossTeleporter (896,1600) [kraidgief] -> rMegaman (32,400)
        {"Return2 rGuy1",          0, 2400, 1216, 2800, 1450,  144,  520,    0,    0,  260,  580,  80, 20, 6, WP_BEAM,          0},
        {"rGuy1 R2 TrigSpk",       0, 2980, 1420, 3120, 1436, 3050, 1431, 2400, 1260, 3160, 1520,  60, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 SafeWall1",     0, 3142, 1420, 3164, 1436, 3154, 1431, 3020, 1340, 3166, 1445,  30, 16, 6, WP_WAIT_FIRST_SPIKE, 99},
        {"rGuy1 R2 WaitRetract",   0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 120,  1, 4, WP_WAIT_FIRST_SPIKE, 0},
        {"rGuy1 R2 DropSafe2L",    0, 2436, 1545, 2458, 1562, 2445, 1559, 2432, 1340, 3166, 1568, 120, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 WaitReset",     0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 160,  1, 4, WP_WAIT_FIRST_SPIKE, 1},
        {"rGuy1 R2 ReTrigSpk",     0, 2500, 1420, 2585, 1436, 2544, 1431, 2432, 1340, 2620, 1568,  40, 16, 6, WP_WAIT_FIRST_SPIKE, 99},
        {"rGuy1 R2 DropDodge",     0, 2436, 1545, 2458, 1562, 2445, 1559, 2432, 1340, 2620, 1568,  30, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 WaitClear",     0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,  40,  1, 4, WP_WAIT_FIRST_SPIKE, 2},
        {"rGuy1 R2 ClimbH1",       0, 2495, 1380, 2585, 1435, 2544, 1405, 2432, 1330, 2620, 1568,  40, 16, 6, WP_BEAM,          3},
        {"rGuy1 R2 S(2,2) In",     0, 2240, 1340, 2390, 1440, 2300, 1390, 2200, 1330, 2620, 1568,  60, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 S(2,2) Mid",    0, 2020, 1340, 2140, 1500, 2060, 1410, 1980, 1270, 2400, 1650,  80, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 S(2,2) PlatL",  0, 1720, 1320, 1860, 1500, 1760, 1410, 1680, 1270, 2160, 1650, 100, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 S(1,2) In",     0, 1490, 1340, 1580, 1410, 1530, 1375, 1440, 1270, 1900, 1620,  80, 16, 6, WP_BEAM,          0},
        {"rGuy1 R2 S(1,2) Mid",    0, 1120, 1560, 1270, 1630, 1180, 1615,  860, 1300, 1600, 1740,  80, 16, 6, WP_BEAM,          0},
        {"Tele2 rMegaman",         1,    0,    0,  200,  600,  905, 1610,  840, 1500, 1300, 1700,  60, 16, 6, WP_BEAM,          0},
        // 26. rMegaman Branch 2 -> S(1,1) shaft -> S(2,2) blockYoku -> warp (1952,1824) -> rMetroid (room 5)
        {"Mega2 S(0,0) Entry",     1,  280,  200,  380,  286,  330,  250,    0,  170,  400,  415,  80, 16, 6, WP_BEAM,          0},
        {"Mega2 S(0,0) Plat1",     1,  530,  180,  620,  260,  560,  230,  260,   60,  650,  540,  80, 16, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(0,0) Plat2",     1,  630,   80,  690,  126,  656,  118,  520,   50,  760,  340,  60, 16, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(0,0)->S(1,0)",   1,  820,  140,  890,  365,  848,  330,  620,   60,  930,  540,  90, 16, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(1,0) Pillar1B",  1, 1032,  140, 1140,  360, 1060,  220,  780,  120, 1160,  540,  90, 16, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(1,0) MidGap",    1, 1210,  330, 1320,  445, 1260,  390,  980,  140, 1340,  540,  90, 16, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(1,0) ClimbR2",   1, 1344,   70, 1440,  154, 1365,  140, 1180,   60, 1500,  540, 100, 24, 6, WP_SHOOT_BEAM,    0},
        {"Mega2 S(1,0) OverShaft", 1, 1502,   90, 1538,  220, 1520,  150, 1340,   60, 1560,  260,  60, 20, 4, WP_SHOOT_BEAM,    0},
        {"Mega2 S(1,1) ShaftTop",  1, 1500,  520, 1538,  595, 1518,  560, 1480,   90, 1560,  620,  60, 16, 4, WP_BEAM,          0},
        {"Mega2 S(1,1) RideUp",    1,    0,    0,    0,  150,    0,    0,    0,    0,    0,    0, 300,  1, 1, WP_WAIT_ELEVATOR, 0},
        {"Mega2 S(1,1) StepOff",   1, 1555,  100, 1595,  160, 1575,  145, 1500,   60, 1620,  200,  30, 12, 4, WP_BEAM,          3},
        {"Mega2 S(1,1) WaitGone",  1,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 200,  1, 1, WP_WAIT_ELEVATOR, 14},
        {"Mega2 S(1,1) DropIn",    1, 1502,  560, 1538,  640, 1520,  600, 1495,   80, 1610,  680,  60, 16, 4, WP_BEAM,          0},
        {"Mega2 S(1,1) ShaftMid",  1, 1480,  860, 1560,  980, 1520,  920, 1450,  550, 1590, 1020,  90, 16, 4, WP_BEAM,          0},
        {"Mega2 S(1,1) ShaftBot",  1, 1480, 1450, 1560, 1550, 1520, 1500, 1450,  840, 1590, 1580, 100, 16, 4, WP_BEAM,          0},
        {"Mega2 S(2,2) In",        1, 1615, 1490, 1710, 1565, 1660, 1545, 1470, 1430, 1750, 1580,  60, 16, 6, WP_BEAM,          0},
        {"Mega2 S(2,2) Yoku1",     1, 1758, 1330, 1825, 1375, 1795, 1365, 1600, 1310, 1915, 1580,  80, 16, 6, WP_BEAM,          0},
        {"Mega2 S(2,2) OverWall",  1, 1955, 1280, 2040, 1365, 1995, 1320, 1750, 1240, 2050, 1450,  80, 16, 6, WP_BEAM,          0},
        {"Mega2 S(2,2) TopR",      1, 2334, 1280, 2368, 1420, 2350, 1340, 1945, 1240, 2375, 1440,  90, 16, 6, WP_BEAM,          0},
        {"Mega2 S(2,2) BotR",      1, 2334, 1690, 2368, 1732, 2350, 1715, 2328, 1280, 2375, 1740,  70, 12, 6, WP_BEAM,          0},
        {"Enter rMetroid",         5,    0,    0, 3200, 2432, 1995, 1820, 1945, 1680, 2375, 1860, 100, 16, 6, WP_BEAM,          0},
        // 27. rMetroid (room 5): S(2,1) -> S(2,2) -> S(1,2) ShootyBarriers -> S(0,2) Mother Brain (ORB_MOTHER)
        {"Met S(2,1) DropL",       5, 1740,  860, 1900,  945, 1820,  910, 1660,  600, 2320,  965,  80, 16, 6, WP_BEAM,          0},
        {"Met S(2,1) LedgeM",      5, 2042, 1085, 2056, 1118, 2048, 1111, 1660,  850, 2106, 1140,  80, 24, 6, WP_BEAM,          3},
        {"Met S(2,1) ArcHi",       5, 1935, 1015, 2005, 1080, 1960, 1040, 1660,  960, 2106, 1140,  50, 24, 3, WP_BEAM,          1},
        {"Met S(2,1) JumpL",       5, 1690, 1090, 1848, 1278, 1800, 1120, 1660,  960, 2040, 1295,  70, 48, 2, WP_BEAM,          0},
        {"Met S(2,2) DropMid",     5, 1895, 1415, 2005, 1500, 1950, 1460, 1660, 1100, 2008, 1540,  80, 24, 6, WP_BEAM,          0},
        {"Met S(2,2) FloorL",      5, 1640, 1490, 1820, 1565, 1720, 1530, 1540, 1340, 2008, 1580,  80, 48, 6, WP_SHOOT_BEAM,    0},
        {"Met S(1,2) PreBar1",     5, 1506, 1515, 1560, 1532, 1520, 1527, 1480, 1380, 1840, 1550,  80, 32, 4, WP_SHOOT_BEAM,    3},
        {"Met S(1,2) ShootBar1",   5,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 300,  1, 1, WP_WAIT_ELEVATOR, 15},
        {"Met S(1,2) PastBar1",    5, 1282, 1495, 1345, 1532, 1310, 1525, 1270, 1360, 1570, 1560,  80, 32, 4, WP_SHOOT_BEAM,    0},
        {"Met S(1,2) MidBlock",    5, 1122, 1420, 1210, 1468, 1140, 1460, 1100, 1340, 1360, 1550,  80, 32, 4, WP_SHOOT_BEAM,    0},
        {"Met S(1,2) PreBar2",     5,  992, 1515,  996, 1532,  994, 1527,  980, 1360, 1220, 1560,  80, 32, 4, WP_SHOOT_BEAM,    3},
        {"Met S(1,2) ShootBar2",   5,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 300,  1, 1, WP_WAIT_ELEVATOR, 16},
        {"Met S(1,2) PlatMid",     5,  770, 1495,  880, 1532,  800, 1525,  750, 1360, 1020, 1560,  80, 32, 4, WP_SHOOT_BEAM,    0},
        {"Met S(0,2) OverPillar",  5,  695, 1410,  740, 1468,  720, 1455,  680, 1340,  900, 1560,  80, 32, 4, WP_SHOOT_BEAM,    0},
        {"Met S(0,2) Bridge",      5,  615, 1518,  638, 1532,  628, 1527,  580, 1340,  760, 1560,  80, 32, 4, WP_SHOOT_BEAM,    3},
        {"Mother Brain Defeated",  5,    0,    0, 3200, 2432,    0,    0,    0,    0,    0,    0, 5000, 1, 1, WP_BOSS_BOT,      ORB_MOTHER},
        // 27b. Authentic Tourian Escape (3000-frame timer): drop x=96..192 shaft -> bottom corridor -> right tower -> OrbMother -> warp (2752,64)
        {"Tour S(0,2) Mid320",     5,  315, 1480,  358, 1532,  336, 1510,  290, 1360,  600, 1660,  80, 32, 4, WP_BEAM,          3},
        {"Tour S(0,2) Shaft",      5,  105, 1520,  185, 1600,  144, 1540,   60, 1360,  380, 1640,  80, 32, 4, WP_BEAM,          0},
        {"Tour S(0,3) Ledge",      5,  256, 1880,  286, 1985,  272, 1940,   60, 1500,  310, 2040,  80, 24, 6, WP_BEAM,          0},
        {"Tour S(0,3) Plat512",    5,  520, 2020,  660, 2078,  580, 2065,  220, 1870,  700, 2240, 100, 32, 4, WP_BEAM,          0},
        {"Tour S(1,3) Floor",      5,  940, 2240, 1230, 2300, 1020, 1960,  500, 1880, 1260, 2345, 140, 32, 3, WP_BEAM,          0},
        {"Tour S(1,3) Plat1448",   5, 1430, 2080, 1520, 2145, 1470, 2130,  920, 1940, 1580, 2330, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(2,3) Blk1632",    5, 1640, 2080, 1785, 2140, 1720, 2130, 1400, 1985, 1820, 2260,  80, 24, 6, WP_BEAM,          0},
        {"Tour S(2,3) Plat2056",   5, 2040, 2020, 2140, 2080, 2080, 2068, 1620, 1985, 2220, 2260, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(2,3) Blk2272",    5, 2280, 2240, 2450, 2300, 2360, 2180, 2020, 2000, 2500, 2345,  80, 24, 6, WP_BEAM,          0},
        {"Tour S(3,3) Base",       5, 2650, 2260, 2900, 2332, 2750, 2320, 2260, 2080, 2965, 2350, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,3) Climb1",     5, 2500, 1920, 2950, 2048, 2750, 1975, 2460, 1840, 2965, 2345, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,2) Climb2",     5, 2500, 1660, 3050, 1780, 2750, 1700, 2460, 1580, 3120, 2060, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,2) Climb3",     5, 2500, 1400, 3050, 1520, 2750, 1440, 2460, 1320, 3120, 1800, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,1) Climb4",     5, 2500, 1100, 3050, 1220, 2750, 1140, 2460, 1020, 3120, 1540, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,1) Climb5",     5, 2500,  820, 3050,  940, 2750,  860, 2460,  740, 3120, 1360, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,0) Climb6",     5, 2500,  520, 3050,  650, 2750,  560, 2460,  440, 3120, 1080, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,0) Climb7",     5, 2500,  280, 3050,  390, 2820,  340, 2460,  220, 3120,  820, 100, 24, 6, WP_BEAM,          0},
        {"Tour S(3,0) Plat2984",   5, 2940,  220, 3050,  285, 2984,  270, 2700,  150, 3120,  520,  80, 24, 6, WP_BEAM,          0},
        {"Tour S(3,0) Orb",        5, 2755,  195, 2835,  252, 2784,  224, 2680,  120, 3120,  350,  80, 24, 6, WP_BEAM,          3},
        {"Tour S(3,0) Exit",       6,    0,    0, 3200, 4864, 2784,   64, 2680,    0, 2900,  280, 100, 24, 6, WP_BEAM,          0},
        // 28. Factory Escape: rFactoryOutskirts (928,3600) -> S(2,5) -> S(2,4) -> S(2,3) -> S(2,2) -> S(3,2) -> S(4,2) -> S(5,2) -> S(5,1) -> rGuyEntrance -> rGuyRoad
        {"Esc S(2,5) Floor",       6, 1160, 3550, 1300, 3582, 1220, 3575,  900, 3540, 1340, 3635,  60, 12, 6, WP_BEAM,          0},
        {"Esc S(2,5) RunR",        6, 2150, 3540, 2260, 3582, 2220, 3575, 1140, 3500, 2300, 3600, 100, 12, 6, WP_BEAM,          0},
        {"Esc S(2,5) StairsR",     6, 2240, 3360, 2360, 3425, 2300, 3400, 2100, 3320, 2380, 3590,  80, 16, 6, WP_SHOOT_BEAM,    0},
        {"Esc S(2,5) MidL",        6, 1820, 3280, 1960, 3415, 1880, 3350, 1740, 3240, 2380, 3530,  90, 20, 6, WP_SHOOT_BEAM,    0},
        {"Esc S(2,5) OnPlat52",    6, 1672, 3240, 1726, 3398, 1696, 3340, 1640, 3220, 1980, 3425,  80, 16, 6, WP_BEAM,          3},
        {"Esc S(2,5) Align52",     6, 1694, 3340, 1698, 3395, 1696, 3380, 1670, 3320, 1726, 3405,  50, 16, 3, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_A",    6, 1694, 3340, 1697, 3352, 1696, 3400, 1672, 3200, 1728, 3405,  60, 16, 4, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_B",    6, 1694, 3305, 1697, 3317, 1696, 3370, 1672, 3200, 1726, 3375,  70, 20, 3, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_C",    6, 1694, 3270, 1716, 3292, 1696, 3335, 1685, 3150, 1726, 3340,  70, 20, 3, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_D",    6, 1700, 3210, 1724, 3240, 1712, 3295, 1696, 3120, 1726, 3300,  80, 16, 4, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_E",    6, 1700, 3145, 1724, 3180, 1712, 3245, 1696, 3100, 1726, 3250,  80, 16, 4, WP_BEAM,          3},
        {"Esc S(2,5) Ride52_F",    6, 1700, 3125, 1724, 3150, 1712, 3190, 1696, 3100, 1726, 3195,  60, 16, 4, WP_BEAM,          3},
        {"Esc S(2,5) Edge52R",     6, 1728, 3125, 1736, 3155, 1732, 3145, 1715, 3100, 1740, 3160,  20, 12, 2, WP_BEAM,          3},
        {"Esc S(2,5) MidGap",      6, 1815, 3110, 1885, 3158, 1865, 3140, 1720, 3050, 1920, 3165,  30, 24, 3, WP_BEAM,          1},
        {"Esc S(2,5) TopL",        6, 1916, 3095, 2080, 3165, 1960, 3145, 1810, 3050, 2120, 3175,  50, 20, 4, WP_BEAM,          0},
        {"Esc S(2,4) Entry",       6, 2268, 2940, 2310, 3004, 2288, 2995, 1920, 2900, 2380, 3180,  90, 16, 6, WP_BEAM,          3},
        {"Esc S(2,4) Over70",      6, 2195, 2912, 2248, 2955, 2225, 2930, 2180, 2890, 2380, 3015,  50, 16, 6, WP_BEAM,          0},
        {"Esc S(2,4) MidL",        6, 1664, 2900, 1750, 3005, 1680, 2970, 1650, 2860, 2260, 3015, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(2,4) CouchTop",    6, 1664, 2515, 1740, 2580, 1680, 2545, 1640, 2490, 1790, 3015,  70, 16, 6, WP_BEAM,          0},
        {"Esc S(2,4) Over54",      6, 1756, 2520, 1790, 2595, 1774, 2560, 1650, 2490, 1805, 2630,  40, 16, 4, WP_BEAM,          0},
        {"Esc S(2,4) DropR",       6, 1820, 2740, 1940, 2815, 1875, 2780, 1740, 2510, 2120, 2830,  80, 16, 6, WP_BEAM,          0},
        {"Esc S(2,4)->S(2,3)",     6, 1980, 2340, 2110, 2460, 2040, 2400, 1800, 2320, 2160, 2820, 100, 20, 6, WP_BEAM,          0},
        {"Esc S(2,3) OnLedge71",   6, 2200, 2220, 2268, 2298, 2235, 2280, 2060, 2220, 2380, 2560, 120, 16, 6, WP_BEAM,          3},
        {"Esc S(2,3) Ledge71",     6, 2040, 2220, 2120, 2298, 2070, 2280, 2020, 2200, 2280, 2340,  80, 16, 6, WP_BEAM,          0},
        {"Esc S(2,3) OnPlat60",    6, 1895, 2318, 1950, 2334, 1920, 2327, 1885, 2240, 2150, 2355, 120, 24, 6, WP_BEAM,          3},
        {"Esc S(2,3) WallTop",     6, 1890, 1952, 1965, 2012, 1925, 1980, 1880, 1940, 2000, 2350, 120, 20, 6, WP_BEAM,          0},
        {"Esc S(2,3) Corr58",      6, 1984, 1856, 2060, 1915, 2015, 1880, 1885, 1850, 2140, 2025,  80, 16, 6, WP_BEAM,          0},
        {"Esc S(2,3) Corr58L",     6, 1730, 1856, 1800, 1890, 1760, 1875, 1720, 1850, 2080, 1915,  70, 16, 6, WP_BEAM,          0},
        {"Esc S(2,3)->S(2,2)",     6, 1640, 1700, 1785, 1785, 1740, 1750, 1630, 1680, 1820, 1900,  70, 16, 6, WP_BEAM,          0},
        {"Esc S(2,2)->S(3,2)",     6, 2360, 1540, 2480, 1725, 2410, 1620, 1630, 1340, 2520, 1790, 120, 16, 6, WP_BEAM,          0},
        {"Esc S(3,2) Mid",         6, 2800, 1440, 2940, 1725, 2880, 1580, 2340, 1340, 2980, 1760, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(3,2)->S(4,2)",     6, 3160, 1440, 3290, 1725, 3230, 1620, 2780, 1340, 3320, 1760, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(4,2) Mid",         6, 3580, 1360, 3720, 1725, 3650, 1500, 3140, 1340, 3760, 1760, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(4,2)->S(5,2)",     6, 3980, 1400, 4120, 1495, 4064, 1455, 3560, 1340, 4160, 1760, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(5,2) WaitPlat",      6,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 320,  1, 4, WP_WAIT_FIRST_SPIKE, 11},
        {"Esc S(5,2) OnPlat",      6, 4100, 1735, 4380, 1758, 4180, 1751, 3960, 1400, 4420, 1790, 140, 24, 6, WP_BEAM,          3},
        {"Esc S(5,2) UnderL",      6, 4300, 1640, 4410, 1765, 4380, 1690, 4080, 1600, 4430, 1785, 160, 20, 6, WP_BEAM,          0},
        {"Esc S(5,2) Over44",      6, 4416, 1344, 4540, 1406, 4480, 1375, 4285, 1340, 4580, 1765, 120, 20, 6, WP_BEAM,          0},
        {"Esc S(5,2) DropShaft",   6, 4560, 1640, 4680, 1695, 4610, 1670, 4410, 1340, 4700, 1720,  90, 16, 6, WP_BEAM,          0},
        {"Esc S(5,2) CouchBot",    6, 4695, 1695, 4765, 1758, 4736, 1735, 4540, 1620, 4780, 1765,  80, 16, 6, WP_BEAM,          0},
        {"Esc S(5,2)->S(5,1)",     6, 4695, 1200, 4775, 1310, 4725, 1280, 4685, 1180, 4785, 1765,  90, 16, 4, WP_BEAM,          0},
        {"Esc S(5,1) TopR",        6, 4685,  900, 4790,  990, 4735,  960, 4675,  860, 4800, 1330,  80, 16, 4, WP_BEAM,          0},
        {"Esc S(5,1) Under141",    6, 4450, 1030, 4540, 1245, 4475, 1180, 4445,  920, 4800, 1270, 100, 16, 6, WP_BEAM,          0},
        {"Esc S(5,1) Over138",     6, 4340,  860, 4415,  955, 4380,  900, 4320,  820, 4550, 1180, 100, 20, 6, WP_BEAM,          0},
        {"Esc S(5,1) Ledge34",     6, 4100,  940, 4240, 1085, 4150, 1050, 4080,  820, 4420, 1140, 100, 16, 6, WP_BEAM,          0},
        {"Esc->rGuyEntrance",      8,    0,    0,  800,  608, 3960, 1060, 3940,  608, 4280, 1120,  90, 16, 6, WP_BEAM,          0},
        {"Enter rGuyRoad",         9,    0,    0, 30000, 608,  400,  475,    0,    0,  800,  608,  80, 16, 6, WP_BEAM,          0},
        // 29. rGuyRoad (room 9): sprint & walljump x=401..24288 -> Mecha Dragon (ORB_DRAGON) -> rGuyFortress1 (room 14)
        {"Road Cart x=2500",       9, 2440,  420, 2600,  512, 2500,  480,  350,    0, 2650,  560, 140, 12, 6, WP_BEAM,          0},
        {"Road Over3040",          9, 3060,  280, 3200,  382, 3120,  340, 2400,  180, 3250,  540,  80, 16, 6, WP_BEAM,          0},
        {"Road Thru3584",          9, 3620,  370, 3740,  465, 3680,  420, 3020,  200, 3800,  540,  80, 16, 6, WP_BEAM,          0},
        {"Road Over3872",          9, 3920,  220, 4080,  480, 3980,  300, 3600,  120, 4120,  540,  80, 16, 6, WP_BEAM,          0},
        {"Road Under4384",         9, 4610,  420, 4720,  512, 4650,  470, 3900,  220, 4750,  540, 140, 24, 3, WP_BEAM,          0},
        {"Road x=6000",            9, 5920,  420, 6060,  512, 6000,  475, 4500,  220, 6100,  560, 120, 16, 6, WP_BEAM,          0},
        {"Road x=8000",            9, 7900,  420, 8100,  512, 8000,  475, 5900,  220, 8200,  560, 140, 16, 6, WP_BEAM,          0},
        {"Road Sec8400 OnL265",    9, 8446,  240, 8508,  280, 8454,  255, 7880,  160, 8580,  540, 100, 20, 6, WP_BEAM,          0},
        {"Road Sec8400 Over",      9, 8580,  195, 8680,  254, 8630,  225, 8440,  185, 8800,  540,  80, 24, 4, WP_BEAM,          0},
        {"Road Sec8400 Exit",      9, 8840,  450, 8960,  512, 8900,  495, 8540,  190, 9000,  540,  80, 16, 6, WP_BEAM,          0},
        {"Road OverBills",         9, 10200, 320, 10400, 512, 10300, 360, 8820,  100, 10450, 540, 120, 16, 6, WP_BEAM,          0},
        {"Road x=11500",           9, 11420, 320, 11580, 512, 11500, 360, 10180, 100, 11620, 540, 120, 16, 6, WP_BEAM,          0},
        {"Road Sec11800 Top",      9, 11910,  96, 12050, 180, 11960, 130, 11400,  60, 12100, 520, 120, 20, 6, WP_BEAM,          0},
        {"Road Pit1 Jump1",        9, 12370, 300, 12660, 560, 12450, 420, 11880,  40, 12700, 605, 100, 24, 4, WP_BEAM,          0},
        {"Road Pit1 Land",         9, 12995, 300, 13200, 512, 13080, 460, 12350, 180, 13250, 605, 100, 24, 4, WP_BEAM,          0},
        {"Road WaitCart1",         9,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 300,  1, 4, WP_WAIT_FIRST_SPIKE, 12},
        {"Road BoardCart1",        9, 13080, 458, 13350, 478, 13160, 471, 13000, 320, 13400, 520,  60, 16, 4, WP_BEAM,          3},
        {"Road RideCart1",         9,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 300,  1, 4, WP_WAIT_FIRST_SPIKE, 13},
        {"Road Pit2 Start",        9, 13880, 280, 13950, 382, 13930, 330, 13800, 100, 14020, 540,  80, 16, 6, WP_BEAM,          0},
        {"Road Pit2 Boost1",       9, 14345, 150, 14450, 290, 14410, 220, 13860,  60, 14480, 595, 140, 28, 3, WP_BEAM,          0},
        {"Road Pit2 High2",        9, 14590, 100, 14710, 225, 14660, 160, 14340,  40, 14740, 560, 120, 32, 2, WP_BEAM,          0},
        {"Road Pit2 OverR",        9, 14725,   0, 14860, 120, 14760,  60, 14545,   0, 14880, 360, 140, 32, 3, WP_BEAM,          4},
        {"Road Pit2 Land",         9, 14990, 300, 15150, 512, 15050, 480, 14700,   0, 15200, 595, 160, 24, 4, WP_BEAM,          0},
        {"Road WaitCart2",         9,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 300,  1, 4, WP_WAIT_FIRST_SPIKE, 12},
        {"Road BoardCart2",        9, 14980, 458, 15350, 478, 15120, 471, 14950, 320, 15400, 520,  60, 16, 4, WP_BEAM,          3},
        {"Road RideHyper",         9,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0, 900,  1, 4, WP_WAIT_FIRST_SPIKE, 14},
        {"Road x=23200",           9, 23005, 340, 23060, 512, 23020, 480, 22500, 100, 23100, 540, 160, 16, 6, WP_BEAM,          0},
        {"Mecha Dragon Defeated", 14,    0,    0,  3200, 2432,    0,   0,     0,   0,     0,   0, 6000, 1, 1, WP_BOSS_BOT,      ORB_DRAGON},
        // 30. rGuyFortress1 (room 14, 2400x608): floor fires -> LongForm -> yellowallL -> L/R shaft -> rGuyLabyrinth (room 15)
        {"Fort1 MidFloor",        14,  448,  420,   478,  512,  464, 495,    0, 240,   520, 560, 120, 24, 4, WP_BEAM,          0},
        {"Fort1 Pit30",           14,  860,  400,   985,  544,  940, 380,  440, 280,  1000, 565, 160, 24, 4, WP_BEAM,          0},
        {"Fort1 Over31",          14, 1015,  320,  1140,  446, 1060, 400,  840, 280,  1180, 560,  90, 20, 6, WP_BEAM,          0},
        {"Fort1 WaitLF1",         14,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0, 400,  1, 4, WP_WAIT_FIRST_SPIKE, 15},
        {"Fort1 BoardLF1",        14, 1024,  435,  1200,  454, 1090, 447,  980, 320,  1250, 480,  60, 16, 4, WP_BEAM,          3},
        {"Fort1 RideLF1",         14,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0, 220,  1, 4, WP_WAIT_FIRST_SPIKE, 16},
        {"Fort1 Stand43",         14, 1370,  425,  1412,  445, 1392, 439, 1280, 320,  1450, 565, 100, 20, 4, WP_BEAM,          3},
        {"Fort1 UpHole43",        14, 1400,  310,  1470,  350, 1425, 343, 1340, 250,  1500, 455, 100, 24, 4, WP_BEAM,          3},
        {"Fort1 TopBridge",       14, 1408,  150,  1550,  222, 1460, 215, 1280, 110,  1580, 360, 120, 24, 4, WP_BEAM,          3},
        {"Fort1 BridgeEdge",      14, 1750,  150,  1810,  260, 1776, 215, 1400, 110,  1840, 320,  90, 20, 4, WP_BEAM,          0},
        {"Fort1 DropY50",         14, 1628,  420,  1725,  550, 1660, 490, 1580, 140,  1840, 565, 120, 24, 4, WP_BEAM,          4},
        {"Fort1 Step55",          14, 1745,  450,  1805,  540, 1776, 520, 1610, 410,  1850, 570,  90, 24, 4, WP_BEAM,          0},
        {"Fort1 WallR",           14, 2275,  300,  2308,  545, 2295, 420, 1730, 340,  2320, 570, 200, 32, 4, WP_BEAM,          4},
        {"Fort1 ShaftMid",        14, 2190,  260,  2308,  360, 2250, 300, 2140, 220,  2320, 570, 120, 24, 4, WP_BEAM,          0},
        {"Fort1 ShaftL",          14, 2195,  140,  2265,  255, 2220, 200, 2140, 110,  2320, 420, 100, 24, 4, WP_BEAM,          0},
        {"Fort1 TopPlat",         14, 2240,  130,  2380,  222, 2340, 200, 2160,  96,  2395, 420, 100, 20, 4, WP_BEAM,          0},
        {"Fort1->Labyrinth",      15,    0,    0,  3200, 2432, 2400, 175, 2200,  96,  2410, 240,  80, 16, 6, WP_BEAM,          0},
        // 31. rGuyLabyrinth (room 15, 3200x2432): gravity-aware BFS path from (816,144) to warp (2400,1632) -> rGuyFortress2 (room 16)
        {"Lab TopRun",            15, 1810,  110,  1870,  220, 1840, 160,  780,  64,  1900, 250, 140, 20, 4, WP_BEAM,          0},
        {"Lab DropEast",          15, 1720,  440,  1870,  590, 1744, 560, 1700, 110,  1900, 620, 120, 20, 4, WP_BEAM,          0},
        {"Lab West1",             15, 1495,  520,  1560,  600, 1520, 560, 1470, 420,  1860, 620, 100, 20, 4, WP_BEAM,          0},
        {"Lab Up1Land",           15, 1480,  380,  1545,  444, 1512, 435, 1460, 350,  1600, 600, 100, 24, 4, WP_BEAM,          0},
        {"Lab West2Drop",         15, 1240,  380,  1275,  475, 1264, 432, 1210, 350,  1560, 520, 120, 20, 4, WP_BEAM,          0},
        {"Lab Mid1Land",          15, 1300,  590,  1400,  668, 1340, 640, 1210, 390,  1480, 695, 100, 20, 4, WP_BEAM,          0},
        {"Lab Mid2",              15, 1500,  710,  1640,  790, 1616, 752, 1270, 580,  1680, 820, 120, 20, 4, WP_BEAM,          0},
        {"Lab Corridor",          15, 1880,  810,  1960,  910, 1936, 880, 1500, 710,  1990, 950, 120, 20, 4, WP_BEAM,          0},
        {"Lab Drop2",             15, 1915, 1190,  2090, 1270, 2064,1232, 1880, 810,  2120,1300, 120, 20, 4, WP_BEAM,          0},
        {"Lab East2",             15, 2040, 1190,  2095, 1265, 2064,1232, 1910,1150,  2120,1300,  80, 20, 4, WP_BEAM,          0},
        {"Lab Climb2",            15, 2140, 1030,  2310, 1120, 2288,1072, 2010,1010,  2340,1270, 150, 24, 4, WP_BEAM,          0},
        {"Lab East3",             15, 2265, 1150,  2310, 1240, 2288,1200, 2120,1020,  2335,1270, 100, 20, 4, WP_BEAM,          0},
        {"Lab PastFire",          15, 2170, 1160,  2204, 1245, 2188,1200, 2140,1130,  2330,1275,  80, 20, 4, WP_BEAM,          0},
        {"Lab Drop3",             15, 2170, 1480,  2230, 1560, 2192,1520, 2140,1150,  2260,1590, 100, 20, 4, WP_BEAM,          0},
        {"Lab West3",             15, 2075, 1600,  2130, 1685, 2096,1648, 2050,1480,  2240,1720, 100, 20, 4, WP_BEAM,          0},
        {"Lab ExitHall",          15, 2310, 1600,  2390, 1690, 2360,1648, 2060,1580,  2410,1720, 120, 20, 4, WP_BEAM,          0},
        {"Lab->Fort2",            16,    0,    0,  5600, 1824, 2410,1648, 2280,1580,  2440,1710,  80, 16, 6, WP_BEAM,          0},
        // 32. rGuyFortress2 (room 16, 5600x1824): S(0,0)->S(1,0)->S(2,0)->S(3,0) VicViper->S(3,1)->S(4,1)->S(5,1)->S(5,2)->rGuyTower (17)
        {"Fort2 S0 Wall",         16,  240,  260,   310,  515,  268, 460,    0, 200,   340, 540, 120, 24, 4, WP_BEAM,          0},
        {"Fort2 S0 TopW",         16,  254,  265,   288,  284,  272, 279,  200, 150,   350, 540, 100, 24, 4, WP_BEAM,          3},
        {"Fort2 S0 Mid",          16,  492,  240,   580,  490,  515, 340,  240, 160,   640, 530, 120, 64, 4, WP_BEAM,          0},
        {"Fort2 S0 Exit",         16,  780,  250,   860,  345,  816, 320,  480, 200,   920, 530, 150, 24, 4, WP_BEAM,          0},
        {"Fort2 S1 Board",        16, 1020,  434,  1365,  446, 1140, 439,  780, 220,  1380, 505, 220, 24, 4, WP_BEAM,          3},
        {"Fort2 S1 Ride",         16,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0, 350,  1, 4, WP_WAIT_FIRST_SPIKE, 18},
        {"Fort2 S1 PastW",        16, 1430,  430,  1535,  542, 1490, 460, 1300, 425,  1550, 545,  80, 20, 4, WP_BEAM,          0},
        {"Fort2 S1 Exit",         16, 1580,  250,  1680,  345, 1620, 310, 1380, 140,  1720, 545, 160, 24, 4, WP_BEAM,          0},
        {"Fort2 S2 Drop",         16, 1640,  450,  1780,  510, 1730, 490, 1580, 240,  1840, 535, 100, 20, 4, WP_BEAM,          0},
        {"Fort2 S2 WallR",        16, 2280,  340,  2360,  512, 2325, 500, 1640, 320,  2380, 535, 160, 20, 4, WP_BEAM,          0},
        {"Fort2 S2 Arka",         16,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0, 2500, 1, 4, WP_WAIT_FIRST_SPIKE, 19},
        {"Fort2 S2 Exit",         16, 2405,   32,  2470,  110, 2430,  72, 1720,  24,  2490, 520, 220, 24, 4, WP_BEAM,          0},
        {"Fort2 S3 VicViper",     16, 2555,  280,  2630,  345, 2592, 312, 2380,  24,  2700, 500, 140, 20, 4, WP_BEAM,          0},
        {"Fort2 S3 Gradius",      16,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0, 300,  1, 4, WP_WAIT_FIRST_SPIKE, 17},
        {"Fort2 S3 Drop",         16, 2390,  580,  2460,  710, 2416, 650, 2380, 240,  2680, 740, 120, 20, 4, WP_BEAM,          0},
        {"Fort2 S31 Mid",         16, 2670,  660,  2840,  810, 2740, 740, 2390, 600,  2880, 840, 100, 20, 4, WP_BEAM,          0},
        {"Fort2 S31 OverDj",      16, 2895,  900,  2938, 1035, 2918, 975, 2560, 680,  2960,1115, 140, 24, 4, WP_BEAM,          2},
        {"Fort2 S31 Under2",      16, 2980, 1050,  3100, 1115, 3040,1085, 2885, 900,  3130,1122, 120, 24, 4, WP_BEAM,          0},
        {"Fort2 S31 Right",       16, 2980,  950,  3125, 1025, 3040,1000, 2940, 900,  3160,1122, 120, 24, 4, WP_BEAM,          0},
        {"Fort2 S31 Climb",       16, 3140,  615,  3240,  700, 3200, 660, 2920, 608,  3260,1130, 220, 48, 4, WP_BEAM,          0},
        {"Fort2 S41 Exit",        16, 3960,  940,  4060, 1055, 4020,1020, 3140, 610,  4120,1155, 160, 20, 4, WP_BEAM,          0},
        {"Fort2 S51 Gap",         16, 4490,  940,  4575, 1090, 4528, 990, 3960, 840,  4650,1150, 180, 24, 4, WP_BEAM,          0},
        {"Fort2 S52 Fort3",       16, 4412, 1630,  4455, 1666, 4432,1655, 4390, 940,  4580,1750, 120, 20, 4, WP_BEAM,          0},
        {"Fort2 S52 Fort2",       16, 4220, 1630,  4262, 1666, 4240,1655, 4180,1520,  4480,1750,  90, 20, 4, WP_BEAM,          0},
        {"Fort2 S52 Fort1",       16, 4028, 1630,  4070, 1666, 4048,1655, 3980,1520,  4280,1750,  90, 20, 4, WP_BEAM,          0},
        {"Fort2 S52 BoardLF",     16, 3950, 1664,  4022, 1672, 3990,1667, 3920,1540,  4120,1750, 100, 20, 4, WP_BEAM,          0},
        {"Fort2->Tower",          17,    0,    0,  1600, 3040, 4800,1660, 3920,1540,  4840,1740, 500,  1, 4, WP_WAIT_FIRST_SPIKE, 21},
        // 33. rGuyTower (room 17, 1600x3040): ride AscentPlatform from (0,2848) up to warp (800,384) -> rGuyBoss (room 18)
        {"Tower Board",           17,   90, 2940,   145, 2975,  112,2967,    0,2750,   300,2990, 100, 20, 4, WP_BEAM,          3},
        {"Tower Ascent1",         17,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0,  400, 1, 4, WP_WAIT_FIRST_SPIKE, 20},
        {"Tower Jump2624",        17,  175, 2530,   216, 2620,  196,2615,  150,2510,   560,2750, 160, 24, 4, WP_BEAM,          0},
        {"Tower Jump2464",        17,  360, 2415,   408, 2462,  384,2455,  140,2400,   430,2630, 220, 24, 4, WP_BEAM,          0},
        {"Tower Stair2272",       17,  520, 2215,   595, 2266,  560,2260,  345,2180,   610,2470, 120, 24, 4, WP_BEAM,          0},
        {"Tower Edge2263",        17,  588, 2250,   607, 2266,  600,2263,  510,2200,   620,2280,  40, 16, 4, WP_BEAM,          0},
        {"Tower Land2080",        17,  635, 2020,   670, 2071,  650,2065,  580,2000,   765,2280,  90, 28, 4, WP_BEAM,          0},
        {"Tower Col9Drop",        17,  290, 2085,   318, 2172,  304,2140,  280,2000,   700,2175, 140, 20, 4, WP_BEAM,          0},
        {"Tower DropLeft",        17,   45, 2110,    88, 2172,   64,2167,   32,2040,   330,2175, 120, 20, 4, WP_BEAM,          0},
        {"Tower Reboard",         17,  220, 1960,   254, 2042,  240,2010,   32,1930,   260,2175, 140, 24, 4, WP_BEAM,          0},
        {"Tower Jump1920",        17,   45, 1860,    88, 1915,   64,1911,   32,1850,   260,2050, 140, 24, 4, WP_BEAM,          0},
        {"Tower Jump1792",        17,  224, 1730,   252, 1788,  240,1783,   32,1720,   260,1920, 140, 24, 4, WP_BEAM,          0},
        {"Tower Mid1",            17,  105, 1505,   148, 1560,  128,1535,   32,1495,   260,1795, 220, 24, 4, WP_BEAM,          0},
        {"Tower Mid2Dj",          17,  192, 1345,   220, 1405,  208,1380,   32,1335,   260,1570, 200, 24, 4, WP_BEAM,          2},
        {"Tower Jump1344",        17,  460, 1290,   505, 1340,  480,1335,  190,1270,   540,1450, 160, 24, 4, WP_BEAM,          0},
        {"Tower Land1152",        17,  360, 1085,   412, 1143,  390,1140,  350,1080,   540,1350, 160, 24, 4, WP_BEAM,          0},
        {"Tower Left1152",        17,   36,  860,    80, 1148,   48, 980,   32, 840,   530,1200, 180, 32, 4, WP_BEAM,          0},
        {"Tower HighAscent",      17,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0,  600, 1, 4, WP_WAIT_FIRST_SPIKE, 25},
        {"Tower TopAlcove",       17,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0,  800, 1, 4, WP_WAIT_FIRST_SPIKE, 22},
        {"Tower PassPlat",        17,    0,    0,     0,    0,    0,   0,    0,   0,     0,   0,  120, 1, 4, WP_WAIT_FIRST_SPIKE, 26},
        {"Tower Drop224",         17,  215,  300,   270,  365,  240, 340,    4, 130,   280, 380, 100, 20, 4, WP_BEAM,          0},
        {"Tower Drop503",         17,  445,  475,   482,  510,  464, 503,  200, 310,   505, 580, 120, 24, 4, WP_BEAM,          0},
        {"Tower Drop663",         17,  484,  642,   518,  670,  500, 663,  430, 460,   525, 675,  80, 20, 4, WP_BEAM,          0},
        {"Tower Under608",        17,  640,  642,   670,  670,  656, 663,  475, 640,   675, 675,  80, 16, 4, WP_BEAM,          0},
        {"Tower ClimbExit",       17,  640,  375,   770,  445,  700, 439,  590, 350,   785, 675, 120, 24, 4, WP_BEAM,          0},
        {"Tower->GuyBoss",        18,    0,    0,   800, 1216,  800, 400,  600, 310,   820, 460,  80, 16, 6, WP_BEAM,          0},
        // 34. rGuyBoss (room 18): The Guy (OBJ_GUY_FIRST -> OBJ_GUY_HEAD, ORB_GUY, orbs=0xff) -> rEnding (room 20)
        {"The Guy Defeated",      20,    0,    0,   800,  608,    0,   0,    0,   0,     0,   0, 12000,1, 1, WP_BOSS_BOT,      ORB_GUY},
    };
    static const int kNumWaypoints = int(sizeof(kWaypoints) / sizeof(kWaypoints[0]));

    // Resume only matching leading prefix splits from out_tas_path
    TasRunner tas;
    tas.set_mode(TAS_MODE_STORY);
    tas.set_difficulty(0);
    int loop_start = 0;
    {
        TasRunner prev;
        if (prev.load_file(out_tas_path) && prev.mode() == TAS_MODE_STORY && !prev.splits().empty()) {
            size_t matched = 0;
            while (matched < prev.splits().size() && int(matched) < kNumWaypoints &&
                   prev.splits()[matched].name == kWaypoints[matched].split_name) {
                ++matched;
            }
            if (matched > 0) {
                uint32_t target_f = prev.splits()[matched - 1].frame;
                prev.start_replay();
                tas.start_record();
                size_t last_good_split = 0;
                uint32_t last_good_frame = 0;
                bool died = false;
                for (uint32_t f = 0; f < target_f; ++f) {
                    uint32_t b = prev.next_replay_buttons();
                    eng->step(b);
                    tas.record_buttons(b);
                    if (!eng->player().alive) {
                        std::fprintf(stderr, "WARN: resume died at f=%u; rewinding to last valid split %u (f=%u)\n",
                                     unsigned(f), unsigned(last_good_split), unsigned(last_good_frame));
                        died = true;
                        break;
                    }
                    for (size_t si = 0; si < matched; ++si) {
                        if (prev.splits()[si].frame == f + 1) {
                            tas.add_split(prev.splits()[si].name);
                            last_good_split = si + 1;
                            last_good_frame = f + 1;
                        }
                    }
                }
                if (died && last_good_split > 0) {
                    // Replay cleanly on a fresh engine (identical PRNG & room state) up to last_good_frame
                    eng.reset(new GameEngine());
                    if (!eng->init(assets_root, /*skip_title=*/false)) return false;
                    eng->start_new_game(0);
                    prev.start_replay();
                    tas.start_record();
                    for (uint32_t f = 0; f < last_good_frame; ++f) {
                        uint32_t b = prev.next_replay_buttons();
                        eng->step(b);
                        tas.record_buttons(b);
                        for (size_t si = 0; si < last_good_split; ++si) {
                            if (prev.splits()[si].frame == f + 1) {
                                tas.add_split(prev.splits()[si].name);
                            }
                        }
                    }
                    matched = last_good_split;
                    died = false;
                }
                if (!died) {
                    loop_start = int(matched);
                    std::printf("Resumed %u matching splits (%u frames) from %s; p=(%.0f,%.0f) dj=%d\n",
                                unsigned(matched), unsigned(tas.total_frames()),
                                out_tas_path.c_str(), eng->player().x, eng->player().y,
                                eng->player().djump ? 1 : 0);
                    std::fflush(stdout);
                } else {
                    eng->start_new_game(0);
                    tas.start_record();
                    loop_start = 0;
                }
            } else {
                tas.start_record();
            }
        } else {
            tas.start_record();
        }
    }
    // Optional seed TAS for fast full-run optimization (re-solves all bosses with best-of-N
    // + trims all platforming splits, falling back to beam search whenever state diverges)
    std::vector<std::vector<uint32_t>> seed_splits;
    if (!seed_tas_path.empty()) {
        TasRunner seed;
        if (seed.load_file(seed_tas_path) && seed.mode() == TAS_MODE_STORY &&
            seed.splits().size() == size_t(kNumWaypoints)) {
            bool names_ok = true;
            for (int si = 0; si < kNumWaypoints; ++si) {
                if (seed.splits()[si].name != kWaypoints[si].split_name) {
                    names_ok = false;
                    break;
                }
            }
            if (names_ok) {
                seed_splits.resize(size_t(kNumWaypoints));
                seed.start_replay();
                uint32_t prev_f = 0;
                for (int si = 0; si < kNumWaypoints; ++si) {
                    uint32_t end_f = seed.splits()[si].frame;
                    uint32_t len = (end_f > prev_f) ? (end_f - prev_f) : 0u;
                    seed_splits[si].resize(len);
                    for (uint32_t k = 0; k < len; ++k) {
                        seed_splits[si][k] = seed.next_replay_buttons();
                    }
                    prev_f = end_f;
                }
                std::printf("Loaded seed TAS %s (%u splits, %u frames) for full-run optimization\n",
                            seed_tas_path.c_str(), unsigned(kNumWaypoints), unsigned(seed.total_frames()));
                std::fflush(stdout);
            }
        }
    }

    int room_start_idx = loop_start;
    int room_start_id = eng->current_room_id();
    GameEngine::GameSnapshot room_start_snap = eng->capture_snapshot();
    TasRunner room_start_tas = tas;
    bool room_allow_trim = true;
    bool on_seed_track = true;

    for (int i = loop_start; i < kNumWaypoints; ++i) {
        if (eng->current_room_id() != room_start_id) {
            room_start_idx = i;
            room_start_id = eng->current_room_id();
            room_start_snap = eng->capture_snapshot();
            room_start_tas = tas;
            room_allow_trim = true;
            on_seed_track = true;
        }
        const SolverWaypoint& wp = kWaypoints[i];
        bool ok = false;
        if (wp.kind == WP_BOSS_BOT) {
            uint32_t bstart = tas.total_frames();
            ok = solve_boss_with_bot(*eng, tas, wp);
            if (ok && !seed_splits.empty()) {
                int delta = int(seed_splits[i].size()) - int(tas.total_frames() - bstart);
                std::printf("    -> boss delta vs seed: %+d frames (seed=%u, new=%u)\n",
                            -delta, unsigned(seed_splits[i].size()),
                            unsigned(tas.total_frames() - bstart));
                std::fflush(stdout);
            }
        } else {
            bool used_seed = false;
            if (!seed_splits.empty() && !seed_splits[i].empty()) {
                GameEngine::GameSnapshot start_snap = eng->capture_snapshot();
                const std::vector<uint32_t>& svec = seed_splits[i];
                bool alive_ok = true;
                size_t used_len = 0;
                for (size_t k = 0; k < svec.size(); ++k) {
                    eng->step(svec[k]);
                    if (!eng->player().alive || eng->game_over_active()) {
                        alive_ok = false;
                        break;
                    }
                    if (wp.target_room != start_snap.current_room_id &&
                        eng->current_room_id() == wp.target_room &&
                        in_box(*eng, wp)) {
                        used_len = k + 1;
                        break;
                    }
                }
                bool strict_box = false;
                if (alive_ok && used_len > 0) {
                    strict_box = true;
                } else if (alive_ok && used_len == 0) {
                    if (in_box(*eng, wp)) {
                        used_len = svec.size();
                        strict_box = true;
                    } else if (on_seed_track && eng->current_room_id() == wp.target_room &&
                               (wp.kind == WP_BEAM || wp.kind == WP_SHOOT_BEAM) &&
                               (wp.target_orb == 0 ||
                                (wp.target_orb == 3 && std::fabs(eng->player().vspeed) <= 0.01f && eng->player().djump) ||
                                ((wp.target_orb == 1 || wp.target_orb == 2) && eng->player().djump))) {
                        const PlayerState& cp = eng->player();
                        if ((wp.x0 == 0.0f && wp.y0 == 0.0f) ||
                            (cp.x >= wp.x0 - 8.0f && cp.x <= wp.x1 + 8.0f &&
                             cp.y >= wp.y0 - 8.0f && cp.y <= wp.y1 + 8.0f)) {
                            used_len = svec.size();
                        }
                    }
                }
                if (alive_ok && used_len > 0) {
                    std::vector<uint32_t> cand(svec.begin(), svec.begin() + used_len);
                    GameEngine::GameSnapshot end_snap = eng->capture_snapshot();
                    size_t trimmed = 0;
                    if (strict_box && room_allow_trim && wp.kind != WP_WAIT_ELEVATOR &&
                        wp.kind != WP_WAIT_FIRST_SPIKE) {
                        trimmed = trim_split_inputs(*eng, start_snap, wp, cand, end_snap);
                    }
                    for (size_t k = 0; k < cand.size(); ++k) tas.record_buttons(cand[k]);
                    eng->restore_snapshot(end_snap);
                    tas.add_split(wp.split_name);
                    if (trimmed > 0 || used_len < svec.size()) {
                        on_seed_track = false;
                        std::printf("  [TRIM]  %-24s +%4u frames (total=%5u, -%uf vs seed)\n",
                                    wp.split_name, unsigned(cand.size()),
                                    unsigned(tas.total_frames()),
                                    unsigned(svec.size() - cand.size()));
                        std::fflush(stdout);
                    }
                    used_seed = true;
                    ok = true;
                } else {
                    eng->restore_snapshot(start_snap);
                }
            }
            if (!used_seed) {
                on_seed_track = false;
                if (wp.kind == WP_WAIT_ELEVATOR) ok = solve_wait_elevator(*eng, tas, wp);
                else if (wp.kind == WP_WAIT_FIRST_SPIKE && wp.target_orb != 99) ok = solve_wait_first_spike(*eng, tas, wp);
                else ok = solve_waypoint_beam(*eng, tas, wp, room_allow_trim);
            }
        }
        if (!ok && room_allow_trim) {
            std::printf("  [RETRY] Split '%s' failed after trimming in room %d; rewinding to split %d (untrimmed)\n",
                        wp.split_name, room_start_id, room_start_idx);
            std::fflush(stdout);
            eng->restore_snapshot(room_start_snap);
            tas = room_start_tas;
            room_allow_trim = false;
            on_seed_track = true;
            i = room_start_idx - 1;
            continue;
        }
        if (!ok) {
            // Save partial script for easy debugging
            tas.save_file(out_tas_path);
            eng->shutdown();
            return false;
        }
        // Persist incremental progress after every solved split
        if (seed_splits.empty() || wp.kind == WP_BOSS_BOT || (i % 25) == 0 || i == kNumWaypoints - 1) {
            tas.save_file(out_tas_path);
        }
    }

    float expected_x = eng->player().x;
    float expected_y = eng->player().y;
    uint8_t expected_orbs = eng->boss_orbs();
    uint32_t expected_frames = tas.total_frames();
    eng->shutdown();

    if (!tas.save_file(out_tas_path)) {
        std::fprintf(stderr, "FAIL: could not save %s\n", out_tas_path.c_str());
        return false;
    }
    std::printf("Saved %s (%u frames = %.1fs @ 50 FPS, %u segments, %u splits)\n",
                out_tas_path.c_str(),
                unsigned(expected_frames), float(expected_frames) / 50.0f,
                unsigned(tas.segment_count()), unsigned(tas.splits().size()));

    // Fresh-engine deterministic replay check
    std::unique_ptr<GameEngine> replay(new GameEngine());
    if (!replay->init(assets_root, /*skip_title=*/false)) {
        std::fprintf(stderr, "FAIL: replay engine.init() failed\n");
        return false;
    }
    if (!replay->start_tas_replay(out_tas_path)) {
        std::fprintf(stderr, "FAIL: replay start_tas_replay(%s) failed\n", out_tas_path.c_str());
        replay->shutdown();
        return false;
    }
    if (replay->tas_mode() != TAS_MODE_STORY) {
        std::fprintf(stderr, "FAIL: replay mode mismatch (expected STORY)\n");
        replay->shutdown();
        return false;
    }
    uint32_t total = replay->tas_total_frames();
    for (uint32_t f = 0; f < total; ++f) {
        replay->step(0);
    }
    bool exact_pos = (std::fabs(replay->player().x - expected_x) < 0.01f &&
                      std::fabs(replay->player().y - expected_y) < 0.01f);
    if (replay->deaths() != 0 || replay->boss_orbs() != expected_orbs ||
        !(replay->boss_orbs() & ORB_TYSON) || !(replay->boss_orbs() & ORB_BIRDO) ||
        !(replay->boss_orbs() & ORB_DRACULA) || !(replay->boss_orbs() & ORB_KRAIDGIEF) ||
        !(replay->boss_orbs() & ORB_BOWSER) || !(replay->boss_orbs() & ORB_MOTHER) ||
        !(replay->boss_orbs() & ORB_DRAGON) || !(replay->boss_orbs() & ORB_GUY) ||
        replay->current_room_id() != 20 || !exact_pos) {
        std::fprintf(stderr,
                     "FAIL: Story TAS replay desynced (deaths=%d orbs=0x%02x got=(%.2f,%.2f) exp=(%.2f,%.2f))\n",
                     replay->deaths(), unsigned(replay->boss_orbs()),
                     replay->player().x, replay->player().y, expected_x, expected_y);
        replay->shutdown();
        return false;
    }
    std::printf("PASS: Deterministic Story TAS replay matched identically (%u frames, deaths=0, orbs=0x%02x, p=(%.1f,%.1f))\n",
                unsigned(total), unsigned(replay->boss_orbs()),
                replay->player().x, replay->player().y);
    replay->shutdown();
    return true;
}

} // namespace iwbtgr
