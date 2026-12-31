#ifndef IWBTGR_ENGINE_H
#define IWBTGR_ENGINE_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "assets.h"
#include "bot.h"
#include "collision.h"
#include "tas.h"
#include "types.h"

namespace iwbtgr {

enum GameState {
    STATE_TITLE = 0,
    STATE_PLAYING = 1,
    STATE_PAUSED = 2,
    STATE_FILES = 3
};

struct SaveData {
    uint32_t magic;       // 'IWBS'
    uint32_t version;     // 3
    int32_t diff;         // 0=Medium, 1=Hard, 2=Very Hard, 3=Impossible
    int32_t deaths;
    uint32_t ticks;
    float px;
    float py;
    uint8_t valid;
    uint8_t cleared;      // 1 if The Guy was defeated on this slot
    int16_t room_id;
    uint16_t boss_orbs;
    uint16_t pad1;
};

static_assert(sizeof(SaveData) == 36, "SaveData size mismatch");

struct GlobalProfile {
    uint32_t magic;       // 'IWBP'
    uint32_t version;     // 1
    uint8_t secrets_mask; // bits 0..5 = secret1..secret6
    uint8_t game_cleared; // 1 if player beat the game
    uint8_t bgm_vol;      // 0..100
    uint8_t sfx_vol;      // 0..100
    uint8_t display_mode; // 0=Letterbox, 1=Stretch
    uint8_t pad[3];
    uint32_t reserved[2];
};

static_assert(sizeof(GlobalProfile) == 24, "GlobalProfile size mismatch");

struct RuntimeInstance {
    uint32_t hex_id;
    uint16_t obj_type;
    int16_t sprite_id;
    int16_t mask_id;
    int16_t depth;
    uint16_t flags;

    float x, y;
    float xstart, ystart;
    float xprevious, yprevious;
    float xscale, yscale;
    float angle;
    float hspeed, vspeed;
    float image_index;
    float image_speed;

    int16_t warp_room_id;
    int16_t param_i;
    float warp_x, warp_y;
    float warp_xhoff, warp_yvoff;
    uint32_t trigger_target_hex;
    uint16_t trigger_action_start;
    uint16_t trigger_action_count;

    bool exists;
    bool active;
    bool lock;
    int alarm[4];
    int timer;
    int save_timer;
    int target_tile_idx;
    int sub_state;
    int hp;
    int max_hp;
    int phase;
    bool vulnerable;
};

struct PlayerState {
    bool alive;
    bool djump;
    bool on_platform;
    bool carted;
    bool hang;
    int walljump;
    int walljump_boost;
    int altj;
    float x, y;
    float xprevious, yprevious;
    float hspeed, vspeed;
    float xscale;
    int sprite_id;
    int old_sprite_id;
    int mask_id;
    float image_index;
    float image_speed;
};

struct EnemyBullet {
    bool active;
    float x, y;
    float hspeed, vspeed;
    float xscale, yscale;
    float angle;
    int sprite_id;
    float image_index;
    uint8_t kind;
    int timer;
    float aux;
};

struct BulletEntity {
    bool active;
    float x, y;
    float hspeed;
    float vspeed;
    int alarm0;
    float image_index;
    uint8_t valid;
    uint8_t invalid;
};

struct ParticleEntity {
    bool active;
    bool attached;
    bool is_gib;
    float x, y;
    float hspeed, vspeed;
    float gravity;
    int sprite_id;
    int frame_idx;
    int depth;
};

struct MoonFallState {
    bool active;
    int phase;
    int timer;
    float x, y;
    float vspeed;
};

struct RenderItem {
    int16_t depth;
    uint8_t kind; // 0 = tile, 1 = instance, 2 = player, 3 = bullet, 4 = particle
    uint32_t index;
};

class GameEngine {
    friend class BossRushBot;
public:
    static const int MAX_BULLETS = 8;
    static const int MAX_ENEMY_BULLETS = 64;
    static const int MAX_PARTICLES = 280;

    struct GameSnapshot {
        int current_room_id;
        int warp_cooldown;
        std::vector<RuntimeInstance> instances;
        std::vector<RuntimeInstance> pending_spawns;
        uint32_t next_spawn_hex;
        std::vector<bool> tile_alive;
        size_t instances_count;

        PlayerState player;
        float spawn_x, spawn_y;
        float cam_x, cam_y;

        BulletEntity bullets[MAX_BULLETS];
        EnemyBullet enemy_bullets[MAX_ENEMY_BULLETS];
        ParticleEntity particles[MAX_PARTICLES];
        int particle_cursor;

        bool blood_emitting;
        int blood_emit_timer;
        float blood_emit_x, blood_emit_y;
        MoonFallState moon_fall;

        bool game_over_active;
        int game_over_timer;
        int deaths;
        uint32_t ticks;
        uint16_t boss_orbs;
        bool boss_rush_mode;
        bool room_changed;

        uint32_t buttons, prev_buttons, pressed, released;
        int banner_timer;
        int saved_toast_timer;
        int error_trap_timer;
        uint32_t rng_state;
        int total_frames;
        BossRushBot bot;
    };

    GameSnapshot capture_snapshot() const;
    void restore_snapshot(const GameSnapshot& snap);

    bool init(const std::string& assets_root, bool skip_title = false);
    void shutdown();

    void step(uint32_t buttons);
    void render();

    void set_display_mode(DisplayMode mode) { display_mode_ = mode; }
    DisplayMode display_mode() const { return display_mode_; }

    // Public accessors for --headless-test verification
    GameState state() const { return state_; }
    const PlayerState& player() const { return player_; }
    int deaths() const { return deaths_; }
    int active_bullets() const;
    int active_particles() const;
    float cam_x() const { return cam_x_; }
    float cam_y() const { return cam_y_; }
    const AssetManager& assets() const { return assets_; }
    const RuntimeInstance* find_instance_by_hex(uint32_t hex_id) const;
    RuntimeInstance* find_instance_by_hex_mut(uint32_t hex_id);
    const std::vector<RuntimeInstance>& instances() const { return instances_; }
    bool has_save() const { return save_.valid != 0; }
    int active_save_slot() const { return active_save_slot_; }
    const SaveData& slot_save(int slot) const {
        return save_slots_[(slot < 0) ? 0 : ((slot > 2) ? 2 : slot)];
    }
    void select_save_slot(int slot);
    void delete_save_slot(int slot);
    uint8_t secrets_mask() const { return profile_.secrets_mask; }
    void set_secrets_mask_for_test(uint8_t mask) { profile_.secrets_mask = uint8_t(mask & 0x3Fu); }
    bool game_over_active() const { return game_over_active_; }
    int diff() const { return diff_; }
    int current_room_id() const { return current_room_id_; }
    int save_room_id() const { return int(save_.room_id); }
    uint16_t boss_orbs() const { return boss_orbs_; }
    const RoomAsset& current_room() const { return room_asset_; }
    int active_enemy_bullets() const;
    const EnemyBullet* enemy_bullets() const { return enemy_bullets_; }
    bool tile_alive(size_t idx) const { return idx < tile_alive_.size() && tile_alive_[idx]; }

    void start_new_game(int difficulty);
    void start_boss_rush();
    void start_bot_boss_rush();
    void set_bot_enabled(bool on);
    bool bot_enabled() const { return bot_enabled_; }
    uint32_t ticks() const { return ticks_; }
    uint32_t total_frames() const { return uint32_t(total_frames_); }
    const BossRushBot& bot() const { return bot_; }
    uint32_t compute_bot_buttons() { return bot_.compute_buttons(*this); }
    void set_bot_variant(int v) { bot_.set_variant(v); }

    bool start_tas_replay(const std::string& path);
    void start_tas_record();
    bool save_tas_record(const std::string& path) const;
    void stop_tas();
    bool tas_replaying() const { return tas_.is_replaying(); }
    bool tas_recording() const { return tas_.is_recording(); }
    uint32_t tas_current_frame() const { return tas_.current_frame(); }
    uint32_t tas_total_frames() const { return tas_.total_frames(); }
    TasMode tas_mode() const { return tas_.mode(); }
    bool boss_rush_mode() const { return boss_rush_mode_; }
    void load_from_save();
    void restart_from_save();
    bool change_room(int room_id, bool use_dest_x, float dest_x, bool use_dest_y, float dest_y,
                     float xhoff = 0.0f, float yvoff = 0.0f, bool use_player_start_if_zero = true);
    void set_player_pos_for_test(float x, float y);
    void set_boss_orbs_for_test(uint16_t orbs) { boss_orbs_ = orbs; }
    void force_update_camera();
    void destroy_instance(RuntimeInstance& inst);

private:
    bool load_room_by_id(int room_id);
    void reset_room_instances();
    void spawn_player(float x, float y);
    void update_camera();
    void step_title();
    void step_files();
    void step_paused();
    void step_playing();
    void step_player();
    void step_bullets();
    void step_enemy_bullets();
    void step_instances();
    void step_triggers();
    void step_particles();
    void execute_trigger_action(RuntimeInstance& trig, const TriggerActionData& act);
    void fire_user0(RuntimeInstance& inst);
    void queue_spawn_object(uint16_t obj_type, float x, float y);
    void flush_pending_spawns();
    void on_boss_defeated(uint16_t orb_bit, const char* banner,
                          int story_room, bool use_story_xy, float story_x, float story_y);
    const char* room_song_for_current_view() const;

    // Phase 1 GM8.2 Boss Parity (src/core/bosses.cpp)
    void spawn_boss_eb_ex(float ex, float ey, float vx, float vy, int sid,
                          float xs = 1.0f, float ys = 1.0f, uint8_t kind = 0, float aux = 0.0f);
    RuntimeInstance& queue_boss_subobject(uint16_t obj_type, float x, float y,
                                          int spr_id, float xs, float ys,
                                          uint16_t flags, int16_t depth);
    void step_boss_dracula(RuntimeInstance& inst);
    void step_boss_birdo(RuntimeInstance& inst);
    void step_boss_clown_car(RuntimeInstance& inst);
    void step_boss_kraidgief(RuntimeInstance& inst);
    void step_boss_mother_brain(RuntimeInstance& inst);
    void step_boss_dragon(RuntimeInstance& inst);
    void step_boss_guy(RuntimeInstance& inst);
    void step_boss_subobject(RuntimeInstance& inst);
    bool handle_bullet_vs_boss(BulletEntity& b, RuntimeInstance& inst);
    void render_boss_overlays();

    bool place_free(float x, float y) const;
    void move_contact_solid(float dir_deg, float max_dist);
    bool player_meets_flags(float x, float y, uint16_t flag_mask) const;
    bool player_near_obj(float max_dist, uint16_t obj_type) const;
    void player_jump();
    void player_shoot();
    void kill_player();
    void save_game(float sx, float sy);
    std::string save_slot_path(int slot) const;
    void load_all_save_slots();
    void load_save_file();
    void write_save_file();
    void load_profile_file();
    void save_profile_file();
    void emit_blood_burst(int count, float bx, float by, float base_vx, float base_vy);
    void spawn_gib(int spr_id, float gx, float gy, float base_vx, float base_vy);

    float rand_f(float lo, float hi);
    uint32_t next_rng();

    std::string assets_root_;
    std::string save_dir_;
    std::string save_path_;
    std::string settings_path_;
    AssetManager assets_;
    RoomAsset room_asset_;
    int current_room_id_ = 0;
    int warp_cooldown_ = 0;
    std::vector<RuntimeInstance> instances_;
    std::vector<RuntimeInstance> pending_spawns_;
    uint32_t next_spawn_hex_ = 0xC0000001u;
    std::vector<bool> tile_alive_;
    std::unordered_map<uint32_t, size_t> hex_to_idx_;
    std::vector<RenderItem> render_queue_;

    // Cached sprite IDs
    int spr_mask_ = -1;
    int spr_idle_ = -1;
    int spr_run_ = -1;
    int spr_jump_ = -1;
    int spr_fall_ = -1;
    int spr_sliding_ = -1;
    int spr_bow_ = -1;
    int spr_bullet_ = -1;
    int spr_snifit_bullet_ = -1;
    int spr_cherry_ = -1;
    int spr_fireball_ = -1;
    int spr_tyson_walk_ = -1;
    int spr_tyson_punch_ = -1;
    int spr_tyson_fireball_ = -1;
    int spr_tyson_fall_ = -1;
    int spr_tyson_getup_ = -1;
    int spr_dracula_ = -1;
    int spr_birdo2_ = -1;
    int spr_birdo3_ = -1;
    int spr_bowser_fire_ = -1;
    int spr_kraidgief_walk_ = -1;
    int spr_kraidgief_angry_ = -1;
    int spr_kraidgief_debris_ = -1;
    int spr_guy_stand_ = -1;
    int spr_guy_jump_ = -1;
    int spr_guy_walk_ = -1;
    int spr_guy_shot_ = -1;
    int spr_dragon_fire_ = -1;
    int spr_blood_ = -1;
    int spr_gib_head_ = -1;
    int spr_gib_body_ = -1;
    int spr_gib_arm_ = -1;
    int spr_gib_foot_ = -1;
    int spr_game_over_ = -1;
    int spr_first_room_barrier_ = -1;
    int spr_dumb_bugz_ = -1;
    int spr_bird_ = -1;
    int spr_turret_ = -1;
    int spr_error_ = -1;
    int spr_quick_laser_ = -1;
    int spr_fire_marker_ = -1;
    int spr_block_ = -1;

    // Phase 1 GM8.2 Boss Parity cached sprites
    int spr_bowser_ = -1;
    int spr_wart_ = -1;
    int spr_wily_ = -1;
    int spr_propeller_ = -1;
    int spr_bowser_rocket_ = -1;
    int spr_clown_car_eyes_ = -1;
    int spr_bowser_bomb_ = -1;
    int spr_bowser_bomb_flash_ = -1;
    int spr_bowser_explosion_ = -1;
    int spr_wart_banzai_ = -1;
    int spr_wily_fireball_ = -1;
    int spr_wily_fire_pillar_ = -1;
    int spr_wily_ball_ = -1;
    int spr_drac_glass_ = -1;
    int spr_drac_true_form_ = -1;
    int spr_waddle_death_ = -1;
    int spr_ectoplasm_ = -1;
    int spr_laza_ = -1;
    int spr_fly_guy_ = -1;
    int spr_egg_ = -1;
    int spr_egg_hitbox_ = -1;
    int spr_kraidgief_chop_ = -1;
    int spr_kraidgief_punch_ = -1;
    int spr_kraidgief_lariet_ = -1;
    int spr_kraidgief_headbutt_ = -1;
    int spr_kraidgief_dying_ = -1;
    int spr_kraidgief_fire_ = -1;
    int spr_kg_hadouken_ = -1;
    int spr_blanka_ = -1;
    int spr_kg_fire_side_ = -1;
    int spr_kg_fire_down_ = -1;
    int spr_dragon_devilism_ = -1;
    int spr_guy_die_ = -1;
    int spr_geye_nuts_ = -1;
    int spr_geye_pain_ = -1;
    int spr_geye_splat_ = -1;
    int spr_guy_tooth_ = -1;
    int spr_guy_brow_ = -1;
    int spr_guy_mouth_ = -1;
    int spr_grenade_ = -1;
    int spr_tourian_debris_ = -1;

    // Batch 1 gameplay parity cached sprites (rZelda + rMetroid)
    int spr_zelda_items_ = -1;
    int spr_turret_bullet_ = -1;
    int spr_skree_freeze_ = -1;
    int spr_skree_die_ = -1;
    int spr_crawler_frozen_ = -1;
    int spr_spaghettios_ = -1;

    // Batch 2 gameplay parity cached sprites
    int spr_medusa_ = -1;
    int spr_medusa_up_ = -1;
    int spr_ghoul_ = -1;
    int spr_metroid_ = -1;
    int spr_kamek_ps_ = -1;
    int spr_save_evil_wake_ = -1;
    int spr_save_very_hard_ = -1;

    // Batch 3 gameplay parity cached sprites
    int spr_dead_bugz_ = -1;
    int spr_turret_die_ = -1;
    int spr_gradius_bullets_ = -1;
    int spr_drac_explosion_ = -1;

    GameState state_ = STATE_TITLE;
    DisplayMode display_mode_ = DISPLAY_LETTERBOX;
    int diff_ = 0; // 0=Medium, 1=Hard, 2=Very Hard, 3=Impossible
    uint16_t boss_orbs_ = 0;
    bool boss_rush_mode_ = false;
    bool session_has_save_ = false;
    bool room_changed_ = false;
    int title_cursor_ = 0;
    int files_slot_cursor_ = 0;
    int files_sub_mode_ = 0;   // 0=browse slots, 1=slot actions, 2=delete confirm
    int files_action_cursor_ = 0;
    int files_diff_cursor_ = 0; // 0..3
    int files_confirm_del_ = 0; // 0=NO, 1=YES
    int pause_cursor_ = 0;
    bool show_debug_ = false;

    uint32_t buttons_ = 0;
    uint32_t prev_buttons_ = 0;
    uint32_t pressed_ = 0;
    uint32_t released_ = 0;

    PlayerState player_;
    float spawn_x_ = 2577.0f;
    float spawn_y_ = 1303.0f;
    float cam_x_ = 0.0f;
    float cam_y_ = 0.0f;

    BulletEntity bullets_[MAX_BULLETS];
    EnemyBullet enemy_bullets_[MAX_ENEMY_BULLETS];
    ParticleEntity particles_[MAX_PARTICLES];
    int particle_cursor_ = 0;

    bool blood_emitting_ = false;
    int blood_emit_timer_ = 0;
    float blood_emit_x_ = 0.0f;
    float blood_emit_y_ = 0.0f;
    MoonFallState moon_fall_ = {false, 0, 0, 0.0f, 0.0f, 0.0f};

    bool game_over_active_ = false;
    int game_over_timer_ = 0;
    int deaths_ = 0;
    uint32_t ticks_ = 0;

    int banner_timer_ = 0;
    std::string banner_text_;
    int saved_toast_timer_ = 0;
    int error_trap_timer_ = 0;

    SaveData save_;
    SaveData save_slots_[3];
    int active_save_slot_ = 0;
    GlobalProfile profile_;
    BossRushBot bot_;
    TasRunner tas_;
    bool bot_enabled_ = false;
    std::string tas_replay_path_;
    std::string story_tas_path_;
    bool has_replay_tas_ = false;
    bool has_story_tas_ = false;
    int last_split_idx_ = -1;
    uint32_t rng_state_ = 0x12345678u;
    int total_frames_ = 0;
};

} // namespace iwbtgr

#endif // IWBTGR_ENGINE_H
