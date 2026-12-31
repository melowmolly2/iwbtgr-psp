#ifndef IWBTGR_BOT_H
#define IWBTGR_BOT_H

#include <cstdint>

namespace iwbtgr {

class GameEngine;

class BossRushBot {
public:
    void reset();
    void set_variant(int v) { variant_ = v; }
    uint32_t compute_buttons(const GameEngine& engine);

private:
    uint32_t step_hub(const GameEngine& engine);
    uint32_t step_combat(const GameEngine& engine,
                         float min_x, float max_x, float floor_y,
                         float desired_x, int desired_face,
                         bool want_shoot, bool want_skip,
                         bool prefer_jump_align, float align_y,
                         bool allow_double_jump, float extra_hazard_x,
                         float extra_hazard_y, float extra_hazard_rx, float extra_hazard_ry,
                         float extra_hazard_vx, int extra_hazard_active);

    int frame_ = 0;
    int shoot_cd_ = 0;
    int jump_hold_ = 0;
    int retry_cd_ = 0;
    int last_room_ = -1;
    int tyson_side_ = -1;
    int variant_ = 0;
    bool prev_jump_ = false;
};

} // namespace iwbtgr

#endif // IWBTGR_BOT_H
