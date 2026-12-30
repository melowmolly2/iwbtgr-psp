#include "engine.h"
#include "tetris_data.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace iwbtgr {

static const char* SAVE_FILENAME = "save.dat";
static const uint32_t SAVE_MAGIC = 0x53425749u; // "IWBS"

uint32_t GameEngine::next_rng() {
    rng_state_ = rng_state_ * 1664525u + 1013904223u;
    return rng_state_;
}

float GameEngine::rand_f(float lo, float hi) {
    float t = float(next_rng() & 0xFFFFu) / 65535.0f;
    return lo + (hi - lo) * t;
}

bool GameEngine::init(const std::string& assets_root, bool skip_title) {
    assets_root_ = assets_root;
    while (!assets_root_.empty() &&
           (assets_root_.back() == '/' || assets_root_.back() == '\\')) {
        assets_root_.pop_back();
    }
    if (!assets_.load_sprites(assets_root_)) {
        std::fprintf(stderr, "Engine init failed: sprites\n");
        return false;
    }

    spr_mask_ = assets_.find_sprite("sprMask");
    spr_idle_ = assets_.find_sprite("sprPlayerIdle");
    spr_run_ = assets_.find_sprite("sprPlayerRunning");
    spr_jump_ = assets_.find_sprite("sprPlayerJump");
    spr_fall_ = assets_.find_sprite("sprPlayerFall");
    spr_sliding_ = assets_.find_sprite("sprPlayerSliding");
    spr_bow_ = assets_.find_sprite("sprBow");
    spr_bullet_ = assets_.find_sprite("sprBullet");
    spr_snifit_bullet_ = assets_.find_sprite("sprBulletBill");
    if (spr_snifit_bullet_ < 0) spr_snifit_bullet_ = assets_.find_sprite("sprSnifitBullet");
    spr_cherry_ = assets_.find_sprite("sprCherry");
    spr_fireball_ = assets_.find_sprite("sprBowserFireClassic");
    spr_tyson_walk_ = assets_.find_sprite("sprTysonWalk");
    spr_tyson_punch_ = assets_.find_sprite("sprTysonPunch");
    spr_tyson_fireball_ = assets_.find_sprite("sprTysonFireball");
    spr_tyson_fall_ = assets_.find_sprite("sprTysonFall");
    spr_tyson_getup_ = assets_.find_sprite("sprTysonGetUp");
    spr_dracula_ = assets_.find_sprite("sprDracula");
    spr_birdo2_ = assets_.find_sprite("sprBirdo2");
    spr_birdo3_ = assets_.find_sprite("sprBirdo3");
    spr_bowser_fire_ = assets_.find_sprite("sprBowserFireClassic");
    spr_kraidgief_walk_ = assets_.find_sprite("sprKraidgiefWalk");
    spr_kraidgief_angry_ = assets_.find_sprite("sprKraidgiefAngryStand");
    spr_kraidgief_debris_ = assets_.find_sprite("sprKraidgiefDebris");
    spr_guy_stand_ = assets_.find_sprite("sprGuyStand");
    spr_guy_jump_ = assets_.find_sprite("sprGuyJump");
    spr_guy_walk_ = assets_.find_sprite("sprGuyWalk");
    spr_guy_shot_ = assets_.find_sprite("sprGuyShot");
    spr_dragon_fire_ = assets_.find_sprite("sprDragonFire");
    spr_blood_ = assets_.find_sprite("sprBlood");
    spr_gib_head_ = assets_.find_sprite("sprGibsHead");
    spr_gib_body_ = assets_.find_sprite("sprGibsBody");
    spr_gib_arm_ = assets_.find_sprite("sprGibsArm");
    spr_gib_foot_ = assets_.find_sprite("sprGibsFoot");
    spr_game_over_ = assets_.find_sprite("sprGameOver");
    spr_first_room_barrier_ = assets_.find_sprite("sprGuySpikeTrapBarrier");
    spr_dumb_bugz_ = assets_.find_sprite("sprDumbBugz");
    spr_bird_ = assets_.find_sprite("sprBIRD");
    spr_turret_ = assets_.find_sprite("sprTurret");
    spr_error_ = assets_.find_sprite("sprError");
    spr_quick_laser_ = assets_.find_sprite("sprQuickLaser");
    spr_fire_marker_ = assets_.find_sprite("sprFireMarker");
    spr_block_ = assets_.find_sprite("sprBlock");
    if (spr_snifit_bullet_ < 0) spr_snifit_bullet_ = spr_cherry_;

    if (spr_mask_ < 0 || spr_idle_ < 0 || spr_run_ < 0 || spr_jump_ < 0 || spr_fall_ < 0) {
        std::fprintf(stderr, "Engine init failed: missing required player sprites\n");
        return false;
    }

    std::string data_root = "data";
    save_path_ = SAVE_FILENAME;
    tas_replay_path_ = "replay.tas";
    story_tas_path_ = "story_speedrun.tas";
    if (assets_root_.size() > 6 &&
        assets_root_.compare(assets_root_.size() - 6, 6, "assets") == 0 &&
        (assets_root_[assets_root_.size() - 7] == '/' ||
         assets_root_[assets_root_.size() - 7] == '\\')) {
        std::string base = assets_root_.substr(0, assets_root_.size() - 6);
        data_root = base + "data";
        save_path_ = base + SAVE_FILENAME;
        tas_replay_path_ = base + "replay.tas";
        story_tas_path_ = base + "story_speedrun.tas";
    }
    has_replay_tas_ = false;
    {
        FILE* tf = std::fopen(tas_replay_path_.c_str(), "rb");
        if (tf) {
            std::fclose(tf);
            has_replay_tas_ = true;
        }
    }
    has_story_tas_ = false;
    {
        FILE* sf = std::fopen(story_tas_path_.c_str(), "rb");
        if (sf) {
            std::fclose(sf);
            has_story_tas_ = true;
        }
    }
    last_split_idx_ = -1;
    plat_audio_init(data_root);

    std::memset(&save_, 0, sizeof(save_));
    load_save_file();
    boss_orbs_ = 0;
    boss_rush_mode_ = false;
    session_has_save_ = false;
    bot_enabled_ = false;
    bot_.reset();
    tas_.stop();

    if (!load_room_by_id(0)) {
        std::fprintf(stderr, "Engine init failed: rGuy1\n");
        return false;
    }

    reset_room_instances();
    spawn_player(spawn_x_, spawn_y_);
    update_camera();

    if (skip_title) {
        state_ = STATE_PLAYING;
        diff_ = 0;
        boss_rush_mode_ = false;
        boss_orbs_ = 0;
        session_has_save_ = false;
        reset_room_instances();
        spawn_player(spawn_x_, spawn_y_);
        update_camera();
    } else {
        state_ = STATE_TITLE;
    }
    return true;
}

bool GameEngine::load_room_by_id(int room_id) {
    const char* rname = room_name_from_id(room_id);
    if (!rname || std::strcmp(rname, "unknown") == 0) return false;
    RoomAsset tmp;
    if (!assets_.load_room(assets_root_, rname, tmp)) {
        return false;
    }
    room_asset_ = std::move(tmp);
    current_room_id_ = room_id;

    // Stream only textures needed by this room + core Kid/FX/active-boss sprites
    std::vector<int> extra_sprs = {
        spr_mask_, spr_idle_, spr_run_, spr_jump_, spr_fall_, spr_sliding_, spr_bow_,
        spr_bullet_, spr_snifit_bullet_, spr_cherry_, spr_fireball_,
        spr_blood_, spr_gib_head_, spr_gib_body_, spr_gib_arm_, spr_gib_foot_, spr_game_over_
    };
    if (room_id == 0) {
        extra_sprs.push_back(spr_first_room_barrier_);
        extra_sprs.push_back(spr_tyson_walk_);
        extra_sprs.push_back(spr_tyson_punch_);
        extra_sprs.push_back(spr_tyson_fireball_);
        extra_sprs.push_back(spr_tyson_fall_);
        extra_sprs.push_back(spr_tyson_getup_);
    } else if (room_id == 1) {
        extra_sprs.push_back(spr_dumb_bugz_);
        extra_sprs.push_back(spr_quick_laser_);
        extra_sprs.push_back(spr_block_);
    } else if (room_id == 3) {
        extra_sprs.push_back(spr_block_);
    } else if (room_id == 4) {
        extra_sprs.push_back(spr_bird_);
    } else if (room_id == 5) {
        extra_sprs.push_back(spr_first_room_barrier_);
    } else if (room_id == 6) {
        extra_sprs.push_back(spr_turret_);
    } else if (room_id == 9) {
        extra_sprs.push_back(spr_dragon_fire_);
    } else if (room_id == 10) {
        extra_sprs.push_back(spr_bowser_fire_);
    } else if (room_id == 11) {
        extra_sprs.push_back(spr_kraidgief_walk_);
        extra_sprs.push_back(spr_kraidgief_angry_);
        extra_sprs.push_back(spr_kraidgief_debris_);
    } else if (room_id == 12) {
        extra_sprs.push_back(spr_dracula_);
    } else if (room_id == 13) {
        extra_sprs.push_back(spr_birdo2_);
        extra_sprs.push_back(spr_birdo3_);
    } else if (room_id == 14) {
        extra_sprs.push_back(spr_fire_marker_);
    } else if (room_id == 16) {
        extra_sprs.push_back(spr_error_);
        extra_sprs.push_back(spr_bowser_fire_);
    } else if (room_id == 18) {
        extra_sprs.push_back(spr_guy_stand_);
        extra_sprs.push_back(spr_guy_jump_);
        extra_sprs.push_back(spr_guy_walk_);
        extra_sprs.push_back(spr_guy_shot_);
    }
    if (!assets_.sync_room_textures(room_asset_, extra_sprs)) {
        return false;
    }

    // Room BGM hook (matches real IWBTGR 1.5.3 data/*.ogg filenames)
    static const char* room_bgm[22] = {
        "ghoulsandgoblins (2)", "megaman1", "zelda", "gradius", "ghoulsandgoblins (2)", "tourian",
        "001 BionicCommando (2)", "castlevania", "castleenterance", "megamanboss", "bowsernormal", "Battle 3",
        "draculafight", "ikaruga", "megaman2", "zeldamusic (2)", "DuckTales", "kirby",
        "contra", "bossrush", "zel3-ending", "montyontherun (2)"
    };
    if (room_id >= 0 && room_id < 22) plat_play_bgm(room_bgm[room_id]);

    // Locate playerStart fallback spawn coordinates
    spawn_x_ = 400.0f;
    spawn_y_ = 304.0f;
    for (size_t i = 0; i < room_asset_.instances.size(); ++i) {
        const auto& d = room_asset_.instances[i];
        if (d.obj_type == OBJ_PLAYER_START) {
            spawn_x_ = d.x + 17.0f;
            spawn_y_ = d.y + 23.0f;
            break;
        }
    }
    return true;
}

bool GameEngine::change_room(int room_id, bool use_dest_x, float dest_x, bool use_dest_y, float dest_y,
                             float xhoff, float yvoff, bool use_player_start_if_zero) {
    float prev_x = player_.x;
    float prev_y = player_.y;
    float prev_xscale = player_.xscale;
    bool prev_djump = player_.djump;

    if (room_id != current_room_id_) {
        if (!load_room_by_id(room_id)) {
            return false;
        }
        reset_room_instances();
    }

    float nx = prev_x;
    float ny = prev_y;
    if (!use_dest_x && !use_dest_y && xhoff == 0.0f && yvoff == 0.0f && use_player_start_if_zero) {
        nx = spawn_x_;
        ny = spawn_y_;
    } else {
        if (xhoff != 0.0f) nx = prev_x + xhoff;
        else if (use_dest_x) nx = dest_x;

        if (yvoff != 0.0f) ny = prev_y + yvoff;
        else if (use_dest_y) ny = dest_y;
    }

    // Clamp into room bounds gently so transitions from adjacent screens never drop outside
    if (nx < 16.0f) nx = 16.0f;
    if (nx > float(room_asset_.header.width) - 16.0f) nx = float(room_asset_.header.width) - 16.0f;
    if (ny < 16.0f) ny = 16.0f;
    if (ny > float(room_asset_.header.height) - 16.0f) ny = float(room_asset_.header.height) - 16.0f;

    player_.x = nx;
    player_.y = ny;
    player_.xprevious = nx;
    player_.yprevious = ny;
    player_.xscale = (prev_xscale != 0.0f) ? prev_xscale : 1.0f;
    player_.djump = prev_djump;
    player_.on_platform = false;
    player_.carted = false;
    player_.hang = false;
    player_.walljump = 0;
    player_.walljump_boost = 0;
    player_.altj = 0;
    player_.alive = true;
    warp_cooldown_ = 15;

    for (int i = 0; i < MAX_BULLETS; ++i) bullets_[i].active = false;
    for (int i = 0; i < MAX_ENEMY_BULLETS; ++i) enemy_bullets_[i].active = false;
    for (int i = 0; i < MAX_PARTICLES; ++i) particles_[i].active = false;
    blood_emitting_ = false;
    game_over_active_ = false;

    update_camera();
    banner_text_ = std::string("ROOM: ") + room_name_from_id(current_room_id_);
    banner_timer_ = 75;
    room_changed_ = true;
    return true;
}

void GameEngine::shutdown() {
    plat_audio_shutdown();
    assets_.unload();
}

void GameEngine::reset_room_instances() {
    instances_.clear();
    pending_spawns_.clear();
    next_spawn_hex_ = 0xC0000001u;
    error_trap_timer_ = 0;
    hex_to_idx_.clear();
    instances_.reserve(room_asset_.instances.size() + 8);
    tile_alive_.assign(room_asset_.tiles.size(), true);

    for (size_t i = 0; i < room_asset_.instances.size(); ++i) {
        const RoomInstanceData& d = room_asset_.instances[i];
        RuntimeInstance inst;
        std::memset(&inst, 0, sizeof(inst));
        inst.hex_id = d.hex_id;
        inst.obj_type = d.obj_type;
        inst.sprite_id = d.sprite_id;
        inst.mask_id = d.mask_id;
        inst.depth = d.depth;
        inst.flags = d.flags;
        inst.x = d.x;
        inst.y = d.y;
        inst.xstart = d.x;
        inst.ystart = d.y;
        inst.xprevious = d.x;
        inst.yprevious = d.y;
        inst.xscale = d.xscale;
        inst.yscale = d.yscale;
        inst.angle = d.angle;
        inst.hspeed = d.hspeed;
        inst.vspeed = d.vspeed;
        if (inst.flags & FLAG_TRIGGER) {
            // Safeguard: convert_assets regex previously leaked quoted t/o="vspeed=..." onto trigger instances
            inst.hspeed = 0.0f;
            inst.vspeed = 0.0f;
        }
        inst.warp_room_id = d.warp_room_id;
        inst.param_i = d.param_i;
        inst.warp_x = d.warp_x;
        inst.warp_y = d.warp_y;
        inst.warp_xhoff = d.warp_xhoff;
        inst.warp_yvoff = d.warp_yvoff;
        inst.trigger_target_hex = d.trigger_target_hex;
        inst.trigger_action_start = d.trigger_action_start;
        inst.trigger_action_count = d.trigger_action_count;
        inst.exists = true;
        inst.active = false;
        inst.lock = false;
        for (int a = 0; a < 4; ++a) inst.alarm[a] = -1;
        inst.timer = 0;
        inst.save_timer = 0;
        inst.target_tile_idx = -1;
        inst.sub_state = 0;

        // Object-specific Create_0 initialization
        if (inst.obj_type == OBJ_SAVE_MEDIUM && diff_ > 0) inst.exists = false;
        if (inst.obj_type == OBJ_SAVE_HARD && diff_ > 1) inst.exists = false;
        if (inst.obj_type == OBJ_SAVE_VERY_HARD && diff_ > 2) inst.exists = false;
        if (inst.obj_type == OBJ_JUMP_REFRESHER) inst.exists = false; // Boshy only
        if (current_room_id_ == 7 && inst.hex_id == 0x000EB81Cu) {
            // FallStair (rCastlevania): solid until player stands on it, then shakes 20f and falls
            inst.flags |= (FLAG_SOLID | FLAG_BLOCK);
        }
        if (current_room_id_ == 6 && inst.hex_id == 0x0027E842u && (boss_orbs_ & ORB_DRACULA)) {
            // FactoryCeiling stays destroyed on return after Dracula is defeated
            inst.exists = false;
        }
        if (inst.obj_type == OBJ_DELICIOUS_FRUIT) inst.image_speed = 0.2f; // mmf_animspeed(20)
        if (inst.obj_type == OBJ_FIRST_ROOM_BARRIER) {
            inst.sprite_id = int16_t(spr_first_room_barrier_);
            inst.image_speed = 0.0f;
            inst.alarm[2] = 3;
        }
        if (inst.obj_type == OBJ_GUY_PLATFORM) {
            inst.vspeed = (int(inst.x) == 1952) ? -1.0f : 3.0f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_KUMO_PLATFORM) {
            inst.image_speed = 0.1f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_SPIKE_TRAP) {
            // Match SpikeTrap.gml: top surface is rideable platform; underside/body kills only while slamming down
            inst.flags |= FLAG_PLATFORM;
            inst.flags &= ~FLAG_KILLER;
            inst.alarm[0] = -1;
        }
        if (inst.obj_type == OBJ_BLOCK_TRAP_DESTRUCTIBLE) {
            inst.flags |= FLAG_SOLID;
            int ix = int(inst.x);
            int iy = int(inst.y);
            for (size_t ti = 0; ti < room_asset_.tiles.size(); ++ti) {
                const RoomTile& rt = room_asset_.tiles[ti];
                if (ix >= rt.x && ix < rt.x + rt.w && iy >= rt.y && iy < rt.y + rt.h) {
                    inst.target_tile_idx = int(ti);
                    if (rt.depth == 1000) break;
                }
            }
        }
        if (inst.obj_type == OBJ_TYSON_BRICK) {
            // Inherits blockTrapDestructible in GM8.2 which spawns a solid collision block
            inst.flags |= FLAG_SOLID | FLAG_BLOCK;
        }
        if (inst.obj_type == OBJ_REAL_YOKU) {
            inst.image_speed = 0.0f;
            inst.image_index = 0.0f;
            inst.flags &= ~FLAG_SOLID;
        }
        if (inst.obj_type == OBJ_REAL_YOKU_CONTROLLER) {
            inst.alarm[0] = 100;
            inst.timer = 0; // pos
            inst.sub_state = 0; // use_sequel
        }
        if (current_room_id_ == 2 && inst.hex_id == 0x0016B013u) {
            // ZeldaCollision.gml: scale 256x480 collision mask to full room
            inst.xscale = float(room_asset_.header.width) / 256.0f;
            inst.yscale = float(room_asset_.header.height) / 480.0f;
        }
        if (current_room_id_ == 2 && inst.hex_id == 0x0009E10Eu) {
            // Lonk.gml: patrolling 5x Link with rideable head platform
            inst.hspeed = 1.2625f;
            inst.xscale = 5.0f;
            inst.yscale = 5.0f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (current_room_id_ == 4 && inst.hex_id == 0x002E36B5u) {
            // PillarMove.gml: sprPillarMove has origin_x=-96, so x=xstart already places top at (xstart+96, y)
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_TYSON_DOOR) {
            if (boss_orbs_ & ORB_TYSON) {
                inst.exists = false;
            } else if (!boss_rush_mode_ && inst.x < 3500.0f) {
                // Keep the left entrance door open in Story Mode until Kid crosses into Tyson's arena
                inst.flags &= ~(FLAG_SOLID | FLAG_VISIBLE);
            } else {
                inst.flags |= FLAG_SOLID;
            }
        }
        if (current_room_id_ == 3 && inst.hex_id == 0x003065DAu) {
            // rKraidgiefLair tetrisController.gml: timer starts at -15, next=l(4)
            inst.timer = -15;
            inst.sub_state = 0;
            inst.phase = 4;     // next piece type (l)
            inst.param_i = 0;   // active piece type (0=none)
            inst.hp = 0;        // active piece angle (0..3)
            inst.warp_x = 384.0f;
            inst.warp_y = 32.0f;
            inst.flags &= ~FLAG_VISIBLE;
        }
        if (inst.obj_type == OBJ_TYSON) {
            if (boss_orbs_ & ORB_TYSON) {
                inst.exists = false;
            } else {
                inst.xscale = 6.0f;
                inst.yscale = 6.0f;
                inst.hp = 5;
                inst.max_hp = 15;
                inst.phase = 0;
                inst.sub_state = 0; // 0=idle/intro, 1=fight, 2=hitstun, 3=ko
                inst.vulnerable = false;
            }
        }
        if (inst.obj_type == OBJ_DRACULA_INTRO) {
            if (boss_orbs_ & ORB_DRACULA) {
                inst.exists = false;
            } else {
                inst.hp = 39;
                inst.max_hp = 39;
                inst.phase = 0;
                inst.sub_state = 0; // 0=intro, 1=active fight
                inst.vulnerable = false;
            }
        }
        if (inst.obj_type == OBJ_MECHA_BIRDO) {
            if (boss_orbs_ & ORB_BIRDO) {
                inst.exists = false;
            } else {
                inst.x = 1068.0f;
                inst.y = 931.0f;
                inst.xstart = inst.x;
                inst.ystart = inst.y;
                inst.xscale = 10.0f;
                inst.yscale = 10.0f;
                inst.hp = 15;
                inst.max_hp = 15;
                inst.phase = 1;
                inst.sub_state = 1; // 1=fight, 2=falling KO
                inst.vulnerable = true;
                inst.timer = 100;
                inst.alarm[0] = -1;
                inst.param_i = -1; // vertical dir
            }
        }
        if (current_room_id_ == 10 && (boss_orbs_ & ORB_BOWSER)) {
            // GM8.2 BowserWall Create: if (savedata("orb_bowser")) instance_destroy()
            if (inst.hex_id == 0x00000FBBu || inst.hex_id == 0x00388ECFu ||
                inst.hex_id == 0x0017766Eu || inst.hex_id == 0x00395DB6u ||
                inst.hex_id == 0x00226B37u) {
                inst.exists = false;
                continue;
            }
        }
        if (inst.obj_type == OBJ_CLOWN_CAR) {
            if (boss_orbs_ & ORB_BOWSER) {
                inst.exists = false;
            } else {
                inst.x = 672.0f;
                inst.y = 246.0f;
                inst.xstart = inst.x;
                inst.ystart = inst.y;
                inst.xscale = -3.0f;
                inst.yscale = 3.0f;
                inst.hp = 24;
                inst.max_hp = 24;
                inst.phase = 0; // 0=Bowser, 1=fast
                inst.sub_state = 0; // 0=intro, 1=fight
                inst.vulnerable = false;
                inst.timer = 0;
                inst.hspeed = 0.0f;
                inst.vspeed = 0.0f;
            }
        }
        if (inst.obj_type == OBJ_GUY_FIRST) {
            if (boss_orbs_ & ORB_GUY) {
                inst.exists = false;
            } else {
                inst.xscale = -1.0f;
                inst.yscale = 1.0f;
                inst.hp = 18;
                inst.max_hp = 18;
                inst.phase = 0;
                inst.sub_state = 0; // 0=intro, 1=fight
                inst.vulnerable = false;
                inst.timer = 0;
                inst.image_speed = 0.2f;
            }
        }
        if (inst.obj_type == OBJ_GUY_HEAD) {
            if (boss_orbs_ & ORB_GUY) {
                inst.exists = false;
            } else {
                inst.xscale = 40.0f;
                inst.yscale = 40.0f;
                inst.hp = 24;
                inst.max_hp = 24;
                inst.phase = 0;
                inst.sub_state = 0; // activated when GuyFirst falls
                inst.vulnerable = false;
                inst.timer = 0;
            }
        }
        if (inst.obj_type == OBJ_MOTHER_BRAIN) {
            if (boss_orbs_ & ORB_MOTHER) {
                inst.exists = false;
            } else {
                inst.hp = 35;
                inst.max_hp = 35;
                inst.phase = 0;
                inst.sub_state = 0; // activates when player enters Mother Brain room
                inst.vulnerable = false;
                inst.timer = 0;
                inst.image_speed = 0.2f;
            }
        }
        if (inst.obj_type == OBJ_DRAGON) {
            if (boss_orbs_ & ORB_DRAGON) {
                inst.exists = false;
            } else {
                if (boss_rush_mode_) {
                    inst.x = 24540.0f;
                    inst.xstart = 24540.0f;
                }
                inst.xscale = 3.0f;
                inst.yscale = 3.0f;
                inst.hp = 28;
                inst.max_hp = 28;
                inst.phase = 0;
                inst.sub_state = 0; // activates when player reaches x >= 23000
                inst.vulnerable = false;
                inst.timer = 0;
                inst.image_speed = 0.2f;
            }
        }
        if (current_room_id_ == 8 && inst.hex_id == 0x000E067Cu) {
            // EntranceTele in rGuyEntrance (requires the 6 main boss orbs)
            const uint16_t required_orbs = ORB_TYSON | ORB_MOTHER | ORB_BOWSER |
                                           ORB_BIRDO | ORB_DRACULA | ORB_KRAIDGIEF;
            inst.xscale = 370.0f / 16.0f;
            inst.flags |= FLAG_WARP;
            if ((boss_orbs_ & required_orbs) == required_orbs) {
                inst.warp_room_id = 9; // rGuyRoad
            } else {
                inst.warp_room_id = -1;
            }
        }
        if (inst.obj_type == OBJ_PLAYER_SIGN) {
            inst.image_index = float(inst.param_i);
        }
        if (inst.obj_type == OBJ_BOSS_TELEPORTER) {
            // Wire exact BossTeleporter.gml destinations & orb unlocks
            uint16_t req_orb = 0;
            int dest_room = -1;
            float dx = 0.0f, dy = 0.0f;
            int unlocked_frame = 0;
            switch (inst.param_i) {
                case 1: req_orb = ORB_TYSON;     unlocked_frame = 1; dest_room = 0;  dx = 4000.0f; dy = 304.0f; break;
                case 2: req_orb = ORB_BOWSER;    unlocked_frame = 2; dest_room = 10; dx = 832.0f;  dy = 496.0f; break;
                case 3: req_orb = ORB_KRAIDGIEF; unlocked_frame = 7; dest_room = 1;  dx = 32.0f;   dy = 400.0f; break;
                case 4: req_orb = ORB_DRACULA;   unlocked_frame = 3; dest_room = 6;  dx = 2464.0f; dy = 1072.0f; break;
                case 5: req_orb = ORB_BIRDO;     unlocked_frame = 6; dest_room = 6;  dx = 32.0f;   dy = 976.0f; break;
                case 6: req_orb = ORB_MOTHER;    unlocked_frame = 5; dest_room = 6;  dx = 928.0f;  dy = 3600.0f; break;
                case 7: req_orb = ORB_GUY;       unlocked_frame = 8; dest_room = 17; dx = 736.0f;  dy = 416.0f; break;
                default: break;
            }
            if (req_orb != 0 && (boss_orbs_ & req_orb)) {
                inst.image_index = float(unlocked_frame);
                inst.warp_room_id = int16_t(dest_room);
                inst.warp_x = dx;
                inst.warp_y = dy;
            } else {
                inst.image_index = 0.0f;
                inst.warp_room_id = -1;
            }
        }
        if (inst.obj_type == OBJ_RUSH_TELEPORTER) {
            // Exact RushTeleporter.gml destinations (active until orb earned)
            uint16_t req_orb = 0;
            int dest_room = -1;
            float dx = 0.0f, dy = 0.0f;
            int active_frame = 0;
            switch (inst.param_i) {
                case 1: req_orb = ORB_TYSON;     active_frame = 1; dest_room = 0;  dx = 3216.0f;  dy = 304.0f;  break;
                case 2: req_orb = ORB_BOWSER;    active_frame = 2; dest_room = 10; dx = 16.0f;    dy = 432.0f;  break;
                case 3: req_orb = ORB_KRAIDGIEF; active_frame = 7; dest_room = 11; dx = 48.0f;    dy = 640.0f;  break;
                case 4: req_orb = ORB_DRACULA;   active_frame = 3; dest_room = 12; dx = 752.0f;   dy = 432.0f;  break;
                case 5: req_orb = ORB_BIRDO;     active_frame = 6; dest_room = 13; dx = 128.0f;   dy = 520.0f;  break;
                case 6: req_orb = ORB_MOTHER;    active_frame = 5; dest_room = 5;  dx = 632.0f;   dy = 1520.0f; break;
                case 7: req_orb = ORB_GUY;       active_frame = 8; dest_room = 18; dx = 16.0f;    dy = 432.0f;  break;
                case 9: req_orb = ORB_DRAGON;    active_frame = 4; dest_room = 9;  dx = 24160.0f; dy = 480.0f;  break;
                default: break;
            }
            if (req_orb != 0 && !(boss_orbs_ & req_orb)) {
                inst.image_index = float(active_frame);
                inst.warp_room_id = int16_t(dest_room);
                inst.warp_x = dx;
                inst.warp_y = dy;
            } else {
                inst.image_index = 0.0f;
                inst.warp_room_id = -1;
            }
        }
        if (inst.obj_type == OBJ_DECO_STAR) {
            inst.image_speed = 0.1f;
        }
        if (inst.obj_type == OBJ_SAVE_MEDIUM || inst.obj_type == OBJ_SAVE_HARD || inst.obj_type == OBJ_SAVE_VERY_HARD) {
            inst.image_speed = 0.0f;
            inst.image_index = 0.0f;
        }
        if (inst.obj_type == OBJ_BLOWN_ENTRANCE && !(boss_orbs_ & ORB_MOTHER)) {
            inst.exists = false;
        }
        if (inst.obj_type == OBJ_TOURIAN_BARRIER) {
            if (boss_orbs_ & ORB_MOTHER) {
                inst.exists = false;
            } else {
                inst.sprite_id = int16_t(spr_first_room_barrier_);
                const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                int fcnt = sa ? int(sa->info.frame_count) : 4;
                inst.image_speed = 0.0f;
                inst.image_index = float(std::max(0, fcnt - 1));
            }
        }
        if (inst.obj_type == OBJ_SHOOTY_BARRIER) {
            inst.image_speed = 0.0f;
            inst.image_index = 0.0f;
            inst.flags |= FLAG_SOLID;
        }
        if (inst.obj_type == OBJ_LONG_FORM) {
            inst.hspeed = 2.0f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_FALLING_FORT) {
            inst.flags |= FLAG_PLATFORM;
            inst.active = false;
            inst.timer = 0;
            inst.sub_state = 0;
        }
        if (current_room_id_ == 6 &&
            (inst.hex_id == 0x0029A89Eu || inst.hex_id == 0x00397BDAu || inst.hex_id == 0x002F6E86u ||
             inst.hex_id == 0x00199D4Cu || inst.hex_id == 0x0003D513u || inst.hex_id == 0x0008AD80u ||
             inst.hex_id == 0x00206875u || inst.hex_id == 0x001205C6u || inst.hex_id == 0x003A6008u)) {
            // couchTrap (couchTrap.gml): static at frame 0 until Kid collides, then launches vspeed=-30
            inst.image_speed = 0.0f;
            inst.image_index = 0.0f;
            inst.active = false;
        }
        if (current_room_id_ == 9 && inst.hex_id == 0x00324725u) {
            // Cart (Cart.gml) in rGuyRoad (room 9): moving minecart platform
            inst.hspeed = 4.0f;
            inst.active = true;
            inst.sub_state = 0; // next CartSpeedup index
            inst.image_speed = 0.5f;
            inst.image_index = 0.0f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_ASCENT_PLATFORM) {
            inst.flags |= FLAG_PLATFORM;
            inst.active = false;
        }
        if ((current_room_id_ == 14 || current_room_id_ == 16) &&
            (inst.flags & FLAG_KILLER) && !(inst.flags & FLAG_VISIBLE) && inst.y < 590.0f) {
            // Fire / FireOnce / FireShort / FireSometimes start hidden & non-lethal until FireChalice shatters
            inst.flags &= ~FLAG_KILLER;
            inst.active = false;
            inst.sub_state = 99;
            inst.timer = 0;
        }
        if (current_room_id_ == 15 || current_room_id_ == 16) {
            // FireSometimesPermanent (FireSometimesPermanent.gml): sprFireMarker @ 0.30/step (18 frames = 60-step cycle;
            // frames 0..4 and 13..17 are empty/non-lethal, frames 5..12 = steps 17..42 are lethal)
            bool is_fsp = false;
            if (current_room_id_ == 15) {
                static const uint32_t kLabFsp[] = {
                    0x0034FA06u, 0x001FAAD4u, 0x003F15FFu, 0x002BDFA2u, 0x0016A76Bu, 0x000A8FD6u,
                    0x003FA7C5u, 0x001E828Cu, 0x0021E999u, 0x001F921Fu, 0x003177E6u, 0x002307B2u,
                    0x003F9D12u, 0x0023FBC0u, 0x003C1839u, 0x002E2F14u
                };
                for (size_t k = 0; k < sizeof(kLabFsp) / sizeof(kLabFsp[0]); ++k) {
                    if (inst.hex_id == kLabFsp[k]) { is_fsp = true; break; }
                }
            } else {
                static const uint32_t kFort2Fsp[] = {
                    0x00064844u, 0x002DF153u, 0x002159BCu, 0x002BD5C5u, 0x001611FAu, 0x00302768u,
                    0x0037D74Eu, 0x0009F0E4u, 0x001CC277u, 0x00260F64u, 0x003340EFu, 0x0037E699u,
                    0x00399A90u, 0x0031FEB4u, 0x00136B3Du, 0x0026FBC1u, 0x001356EFu, 0x002BC59Au,
                    0x00266AABu, 0x00394CA2u, 0x0013C3D9u, 0x0016B32Au
                };
                for (size_t k = 0; k < sizeof(kFort2Fsp) / sizeof(kFort2Fsp[0]); ++k) {
                    if (inst.hex_id == kFort2Fsp[k]) { is_fsp = true; break; }
                }
            }
            if (is_fsp) {
                if (spr_fire_marker_ >= 0) inst.sprite_id = int16_t(spr_fire_marker_);
                inst.image_speed = 0.3f;
                inst.image_index = 0.0f;
                inst.sub_state = 97;
                inst.timer = 0;
                inst.flags &= ~FLAG_KILLER;
            }
        }
        if (current_room_id_ == 16 && inst.hex_id == 0x00066F3Cu) {
            // VicViper (VicViper.gml): Gradius ship in S(3,0)
            inst.xscale = 3.0f;
            inst.yscale = 3.0f;
            inst.active = false;
            inst.sub_state = 0;
            inst.timer = 0;
        }
        if (current_room_id_ == 16 && inst.hex_id == 0x0002F84Du) {
            // GradiusBoss (GradiusBoss.gml): 10-HP turret boss that opens S(3,0) floor on death
            if (spr_turret_ >= 0) inst.sprite_id = int16_t(spr_turret_);
            inst.hp = 10;
            inst.active = false;
            inst.timer = 0;
        }
        if (inst.obj_type == OBJ_GRABBY) {
            inst.flags &= ~FLAG_VISIBLE;
            inst.image_speed = 0.0f;
        }
        if (inst.obj_type == OBJ_WITCH) {
            inst.y = -999.0f;
            inst.image_speed = 0.5f;
        }
        if (inst.obj_type == OBJ_CAT_THING) {
            inst.flags &= ~FLAG_VISIBLE;
            inst.image_speed = 0.0f;
        }
        if (inst.obj_type == OBJ_SAMUS) {
            inst.flags &= ~FLAG_VISIBLE;
        }
        if (inst.obj_type == OBJ_QUICK_LASER) {
            if (spr_quick_laser_ >= 0) inst.sprite_id = int16_t(spr_quick_laser_);
            inst.flags &= ~(FLAG_VISIBLE | FLAG_KILLER);
            inst.active = false;
            inst.timer = -int(inst.warp_y);
        }
        if (inst.obj_type == OBJ_QUICK_LASER_TIMER) {
            inst.active = false;
            inst.xscale = 2.0f;
            inst.timer = 0;
            inst.sub_state = 1;
        }
        if (inst.obj_type == OBJ_LONK) {
            inst.hspeed = 1.2625f;
            inst.xscale = 5.0f;
            inst.yscale = 5.0f;
            inst.flags |= FLAG_PLATFORM;
        }
        if (current_room_id_ == 4 && inst.hex_id == 0x002E36B5u) {
            // PillarMove.gml: sprPillarMove has origin_x=-96, so x=xstart already places top at (xstart+96, y)
            inst.flags |= FLAG_PLATFORM;
        }
        if (inst.obj_type == OBJ_ORB_MOTHER && (boss_orbs_ & ORB_MOTHER)) {
            inst.exists = false;
        }
        if (inst.obj_type == OBJ_ORB_BIRDO && (boss_orbs_ & ORB_BIRDO)) {
            inst.exists = false;
        }
        if (current_room_id_ == 11 && (boss_orbs_ & ORB_KRAIDGIEF)) {
            if (inst.obj_type == OBJ_BLOCK_TRAP_DESTRUCTIBLE ||
                inst.obj_type == OBJ_DESTROYED_BLOCK ||
                inst.obj_type == OBJ_SPIKE_UP) {
                inst.exists = false;
            }
        }

        hex_to_idx_[inst.hex_id] = instances_.size();
        instances_.push_back(inst);
    }

    // Spawn Kraidgief dynamically in rKraidgiefBoss (room 11) if orb not yet earned
    if (current_room_id_ == 11 && !(boss_orbs_ & ORB_KRAIDGIEF)) {
        RuntimeInstance kg;
        std::memset(&kg, 0, sizeof(kg));
        kg.hex_id = 0xBEEF0001u;
        kg.obj_type = OBJ_KRAIDGIEF;
        kg.sprite_id = (spr_kraidgief_walk_ >= 0) ? spr_kraidgief_walk_ : spr_kraidgief_angry_;
        kg.mask_id = -1;
        kg.depth = 950;
        kg.flags = FLAG_VISIBLE | FLAG_KILLER;
        kg.x = 224.0f;
        kg.y = 896.0f;
        kg.xstart = kg.x;
        kg.ystart = kg.y;
        kg.xprevious = kg.x;
        kg.yprevious = kg.y;
        kg.xscale = 5.5f;
        kg.yscale = 5.5f;
        kg.image_speed = 0.15f;
        kg.warp_room_id = -1;
        kg.exists = true;
        kg.active = true;
        kg.hp = 25;
        kg.max_hp = 25;
        kg.phase = 0;
        kg.sub_state = 0; // 0=rising intro, 1=roar/fight
        kg.vulnerable = false;
        kg.timer = 0;
        hex_to_idx_[kg.hex_id] = instances_.size();
        instances_.push_back(kg);
    }

    // Spawn solid invisible cloud floor in rMechaBirdoBoss (room 13) so Kid doesn't fall into blockKill
    if (current_room_id_ == 13) {
        int block_sid = assets_.find_sprite("sprBlock");
        if (block_sid >= 0) {
            RuntimeInstance fl;
            std::memset(&fl, 0, sizeof(fl));
            fl.hex_id = 0xBEEF0002u;
            fl.obj_type = OBJ_BLOCK;
            fl.sprite_id = int16_t(block_sid);
            fl.mask_id = -1;
            fl.depth = 10;
            fl.flags = FLAG_SOLID | FLAG_BLOCK;
            fl.x = 0.0f;
            fl.y = 544.0f;
            fl.xstart = fl.x;
            fl.ystart = fl.y;
            fl.xprevious = fl.x;
            fl.yprevious = fl.y;
            fl.xscale = 25.0f;
            fl.yscale = 1.0f;
            fl.warp_room_id = -1;
            fl.exists = true;
            fl.active = true;
            for (int a = 0; a < 4; ++a) fl.alarm[a] = -1;
            fl.target_tile_idx = -1;
            hex_to_idx_[fl.hex_id] = instances_.size();
            instances_.push_back(fl);
        }
    }

    for (int i = 0; i < MAX_BULLETS; ++i) bullets_[i].active = false;
    for (int i = 0; i < MAX_ENEMY_BULLETS; ++i) enemy_bullets_[i].active = false;
    for (int i = 0; i < MAX_PARTICLES; ++i) particles_[i].active = false;
    blood_emitting_ = false;
    blood_emit_timer_ = 0;
    moon_fall_ = {false, 0, 0, 0.0f, 0.0f, 0.0f};
    game_over_active_ = false;
    game_over_timer_ = 0;
    warp_cooldown_ = 0;
}

void GameEngine::spawn_player(float x, float y) {
    std::memset(&player_, 0, sizeof(player_));
    player_.alive = true;
    player_.djump = true;
    player_.on_platform = false;
    player_.x = x;
    player_.y = y;
    player_.xprevious = x;
    player_.yprevious = y;
    player_.hspeed = 0.0f;
    player_.vspeed = 0.0f;
    player_.xscale = 1.0f;
    player_.sprite_id = spr_idle_;
    player_.old_sprite_id = spr_idle_;
    player_.mask_id = spr_mask_;
    player_.image_index = 0.0f;
    player_.image_speed = 0.2f;
}

void GameEngine::set_player_pos_for_test(float x, float y) {
    player_.x = x;
    player_.y = y;
    player_.xprevious = x;
    player_.yprevious = y;
    player_.hspeed = 0.0f;
    player_.vspeed = 0.0f;
    player_.alive = true;
    game_over_active_ = false;
    update_camera();
}

void GameEngine::force_update_camera() {
    update_camera();
}

void GameEngine::update_camera() {
    int rw = int(room_asset_.header.width);
    int rh = int(room_asset_.header.height);
    float cx = std::floor(player_.x / float(VIRTUAL_W)) * float(VIRTUAL_W);
    float cy = std::floor(player_.y / float(VIRTUAL_H)) * float(VIRTUAL_H);
    cam_x_ = std::max(0.0f, std::min(cx, float(rw - VIRTUAL_W)));
    cam_y_ = std::max(0.0f, std::min(cy, float(rh - VIRTUAL_H)));
}

void GameEngine::load_save_file() {
    std::vector<uint8_t> data;
    if (!plat_read_file(save_path_.empty() ? std::string(SAVE_FILENAME) : save_path_, data)) return;
    if (data.size() < 28) return;
    SaveData tmp;
    std::memset(&tmp, 0, sizeof(tmp));
    size_t ncopy = std::min(data.size(), sizeof(SaveData));
    std::memcpy(&tmp, data.data(), ncopy);
    if (tmp.magic == SAVE_MAGIC && (tmp.version >= 1 && tmp.version <= 3) && tmp.valid) {
        if (tmp.version == 1) tmp.room_id = 0;
        if (tmp.version < 3) tmp.boss_orbs = 0;
        if (tmp.diff < 0 || tmp.diff > 2) return;
        if (tmp.room_id < 0 || tmp.room_id >= 22) return;
        if (!std::isfinite(tmp.px) || !std::isfinite(tmp.py)) return;
        save_ = tmp;
    }
}

void GameEngine::write_save_file() {
    plat_write_file(save_path_.empty() ? std::string(SAVE_FILENAME) : save_path_, &save_, sizeof(SaveData));
}

void GameEngine::save_game(float sx, float sy) {
    save_.magic = SAVE_MAGIC;
    save_.version = 3;
    save_.diff = diff_;
    save_.deaths = deaths_;
    save_.ticks = ticks_;
    save_.px = sx;
    save_.py = sy;
    save_.valid = 1;
    save_.pad0 = 0;
    save_.room_id = int16_t(current_room_id_);
    save_.boss_orbs = boss_orbs_;
    save_.pad1 = 0;
    session_has_save_ = true;
    write_save_file();
    saved_toast_timer_ = 75;
}

void GameEngine::start_new_game(int difficulty) {
    diff_ = difficulty;
    deaths_ = 0;
    ticks_ = 0;
    boss_rush_mode_ = false;
    boss_orbs_ = 0;
    session_has_save_ = false;
    load_room_by_id(0);
    reset_room_instances();
    spawn_player(spawn_x_, spawn_y_);
    update_camera();
    state_ = STATE_PLAYING;
    banner_timer_ = 0;
}

void GameEngine::load_from_save() {
    if (!save_.valid) {
        start_new_game(0);
        return;
    }
    diff_ = save_.diff;
    deaths_ = save_.deaths;
    ticks_ = save_.ticks;
    boss_rush_mode_ = false;
    boss_orbs_ = save_.boss_orbs;
    session_has_save_ = true;
    if (!load_room_by_id(int(save_.room_id))) {
        load_room_by_id(0);
    }
    reset_room_instances();
    spawn_player(save_.px, save_.py);
    update_camera();
    state_ = STATE_PLAYING;
}

void GameEngine::restart_from_save() {
    if (boss_rush_mode_) {
        if (current_room_id_ != 19) load_room_by_id(19);
        reset_room_instances();
        spawn_player(spawn_x_, spawn_y_);
        update_camera();
        return;
    }
    if (session_has_save_ && save_.valid) {
        deaths_ = std::max(deaths_, int(save_.deaths));
        if (int(save_.room_id) != current_room_id_) {
            load_room_by_id(int(save_.room_id));
        }
        reset_room_instances();
        spawn_player(save_.px, save_.py);
    } else {
        if (current_room_id_ != 0) load_room_by_id(0);
        reset_room_instances();
        spawn_player(spawn_x_, spawn_y_);
    }
    update_camera();
}

void GameEngine::on_boss_defeated(uint16_t orb_bit, const char* banner,
                                  int story_room, bool use_story_xy,
                                  float story_x, float story_y) {
    boss_orbs_ |= orb_bit;
    const char* final_banner = banner;
    if (boss_rush_mode_) {
        if ((boss_orbs_ & 0xFFu) == 0xFFu) {
            change_room(20, true, 400.0f, true, 304.0f, 0.0f, 0.0f, false);
            final_banner = "BOSS RUSH CLEARED!";
        } else {
            change_room(19, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
        }
    } else {
        save_.boss_orbs = boss_orbs_;
        if (session_has_save_ && save_.valid) write_save_file();
        if (story_room >= 0) {
            change_room(story_room, use_story_xy, story_x, use_story_xy, story_y,
                        0.0f, 0.0f, !use_story_xy);
        }
    }
    banner_text_ = final_banner;
    banner_timer_ = (orb_bit == ORB_GUY) ? 240 : 120;
}

int GameEngine::active_enemy_bullets() const {
    int c = 0;
    for (int i = 0; i < MAX_ENEMY_BULLETS; ++i) if (enemy_bullets_[i].active) ++c;
    return c;
}

void GameEngine::destroy_instance(RuntimeInstance& inst) {
    if (!inst.exists) return;
    inst.exists = false;
    if (inst.obj_type == OBJ_BLOCK_TRAP_DESTRUCTIBLE) {
        inst.flags &= ~FLAG_SOLID;
        if (inst.target_tile_idx >= 0 && size_t(inst.target_tile_idx) < tile_alive_.size()) {
            tile_alive_[size_t(inst.target_tile_idx)] = false;
        }
        // Disable overlapping WalljumpL/R instances just like GM8 Destroy_0
        for (size_t j = 0; j < instances_.size(); ++j) {
            RuntimeInstance& o = instances_[j];
            if (!o.exists) continue;
            if (o.obj_type != OBJ_WALLJUMP_L && o.obj_type != OBJ_WALLJUMP_R) continue;
            if (std::fabs(o.x - inst.x) < 34.0f && std::fabs(o.y - inst.y) < 34.0f) {
                o.exists = false;
            }
        }
    }
}

bool GameEngine::player_near_obj(float max_dist, uint16_t obj_type) const {
    CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
    const float dirs[4][2] = {{-max_dist, 0.0f}, {max_dist, 0.0f}, {0.0f, -max_dist}, {0.0f, max_dist}};
    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists || inst.obj_type != obj_type) continue;
        int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
        if (sid < 0) continue;
        CollBody ob = {inst.x, inst.y, inst.xscale, inst.yscale, sid, 0};
        if (bodies_collide(assets_, pb, ob)) return true;
        for (int d = 0; d < 4; ++d) {
            CollBody pb2 = {player_.x + dirs[d][0], player_.y + dirs[d][1], 1.0f, 1.0f, player_.mask_id, 0};
            if (bodies_collide(assets_, pb2, ob)) return true;
        }
    }
    return false;
}

const RuntimeInstance* GameEngine::find_instance_by_hex(uint32_t hex_id) const {
    auto it = hex_to_idx_.find(hex_id);
    if (it == hex_to_idx_.end()) return nullptr;
    return &instances_[it->second];
}

RuntimeInstance* GameEngine::find_instance_by_hex_mut(uint32_t hex_id) {
    auto it = hex_to_idx_.find(hex_id);
    if (it == hex_to_idx_.end()) return nullptr;
    return &instances_[it->second];
}

int GameEngine::active_bullets() const {
    int c = 0;
    for (int i = 0; i < MAX_BULLETS; ++i) if (bullets_[i].active) ++c;
    return c;
}

int GameEngine::active_particles() const {
    int c = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) if (particles_[i].active) ++c;
    return c;
}

bool GameEngine::place_free(float x, float y) const {
    CollBody pb = {x, y, 1.0f, 1.0f, player_.mask_id, 0};
    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists || !(inst.flags & FLAG_SOLID)) continue;
        if (inst.sprite_id < 0 && inst.mask_id < 0) continue;
        CollBody ib = {
            inst.x, inst.y, inst.xscale, inst.yscale,
            (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id,
            int(inst.image_index)
        };
        if (bodies_collide(assets_, pb, ib)) return false;
    }
    return true;
}

void GameEngine::move_contact_solid(float dir_deg, float max_dist) {
    float dx = 0.0f, dy = 0.0f;
    if (dir_deg == 0.0f) dx = 1.0f;
    else if (dir_deg == 180.0f) dx = -1.0f;
    else if (dir_deg == 270.0f) dy = 1.0f;
    else if (dir_deg == 90.0f) dy = -1.0f;
    int steps = int(std::ceil(max_dist));
    for (int s = 0; s < steps; ++s) {
        if (!place_free(player_.x + dx, player_.y + dy)) break;
        player_.x += dx;
        player_.y += dy;
    }
}

bool GameEngine::player_meets_flags(float x, float y, uint16_t flag_mask) const {
    CollBody pb = {x, y, 1.0f, 1.0f, player_.mask_id, 0};
    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists || !(inst.flags & flag_mask)) continue;
        if (inst.obj_type == OBJ_WATER2 && !(flag_mask & FLAG_KILLER)) {
            // water2 has no killer flag
        }
        int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
        if (sid < 0) continue;
        CollBody ib = {inst.x, inst.y, inst.xscale, inst.yscale, sid, int(inst.image_index)};
        if (bodies_collide(assets_, pb, ib)) return true;
    }
    return false;
}

void GameEngine::player_jump() {
    bool on_ground = !place_free(player_.x, player_.y + 1.0f) || player_.on_platform;
    bool in_water2 = false;
    if (!on_ground) {
        CollBody pb = {player_.x, player_.y + 1.0f, 1.0f, 1.0f, player_.mask_id, 0};
        for (size_t i = 0; i < instances_.size(); ++i) {
            const auto& inst = instances_[i];
            if (!inst.exists || inst.obj_type != OBJ_WATER2) continue;
            int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            CollBody wb = {inst.x, inst.y, inst.xscale, inst.yscale, sid, 0};
            if (bodies_collide(assets_, pb, wb)) {
                in_water2 = true;
                break;
            }
        }
    }

    if (on_ground) {
        player_.vspeed = -8.5f;
        player_.djump = true;
        player_.on_platform = false;
        plat_play_sfx("jump1");
    } else if (player_.djump || in_water2) {
        player_.vspeed = -7.0f;
        player_.sprite_id = spr_jump_;
        player_.djump = false;
        plat_play_sfx("jump2");
    }
}

void GameEngine::player_shoot() {
    if (active_bullets() < 4) {
        for (int i = 0; i < MAX_BULLETS; ++i) {
            if (!bullets_[i].active) {
                bullets_[i].active = true;
                bullets_[i].x = player_.x;
                bullets_[i].y = player_.y - 2.0f;
                bullets_[i].hspeed = player_.xscale * 16.0f;
                bullets_[i].alarm0 = 42;
                bullets_[i].image_index = 0.0f;
                plat_play_sfx("fire");
                break;
            }
        }
    }

    // Contact save check (matches playerShoot.gml)
    if (!player_meets_flags(player_.x, player_.y, FLAG_KILLER)) {
        bool in_softlock = false;
        CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
        for (size_t i = 0; i < instances_.size(); ++i) {
            if (instances_[i].exists && instances_[i].obj_type == OBJ_SOFTLOCK_BLOCKER) {
                CollBody sb = {instances_[i].x, instances_[i].y, instances_[i].xscale, instances_[i].yscale, instances_[i].sprite_id, 0};
                if (bodies_collide(assets_, pb, sb)) {
                    in_softlock = true;
                    break;
                }
            }
        }
        if (!in_softlock) {
            for (size_t i = 0; i < instances_.size(); ++i) {
                RuntimeInstance& inst = instances_[i];
                if (!inst.exists || !(inst.flags & FLAG_SAVE)) continue;
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, pb, sb)) {
                    fire_user0(inst);
                }
            }
        }
    }
}

void GameEngine::emit_blood_burst(int count, float bx, float by, float base_vx, float base_vy) {
    (void)base_vx;
    (void)base_vy;
    for (int i = 0; i < count; ++i) {
        ParticleEntity& p = particles_[particle_cursor_];
        particle_cursor_ = (particle_cursor_ + 1) % MAX_PARTICLES;
        float dir_deg = float((next_rng() % 36) * 10);
        float dir_rad = dir_deg * 3.14159265f / 180.0f;
        float spd = rand_f(0.0f, 6.0f);
        p.active = true;
        p.attached = false;
        p.is_gib = false;
        p.x = bx;
        p.y = by;
        p.hspeed = std::cos(dir_rad) * spd;
        p.vspeed = -std::sin(dir_rad) * spd;
        p.gravity = 0.1f + rand_f(0.0f, 0.2f);
        p.sprite_id = spr_blood_;
        p.frame_idx = int(next_rng() % 4);
        p.depth = -10;
    }
}

void GameEngine::spawn_gib(int spr_id, float gx, float gy, float base_vx, float base_vy) {
    if (spr_id < 0) return;
    ParticleEntity& p = particles_[particle_cursor_];
    particle_cursor_ = (particle_cursor_ + 1) % MAX_PARTICLES;
    float dir_rad = float((next_rng() % 36) * 10) * 3.14159265f / 180.0f;
    float spd = rand_f(0.0f, 2.0f);
    p.active = true;
    p.attached = false;
    p.is_gib = true;
    p.x = gx;
    p.y = gy;
    p.hspeed = std::cos(dir_rad) * spd + base_vx;
    p.vspeed = -std::sin(dir_rad) * spd + base_vy * 0.5f - 1.0f;
    p.gravity = 0.1f + rand_f(0.0f, 0.2f);
    p.sprite_id = spr_id;
    const SpriteAsset* sa = assets_.get_sprite(spr_id);
    p.frame_idx = (sa && sa->info.frame_count > 1 && spr_id != spr_bow_)
                      ? int(next_rng() % sa->info.frame_count)
                      : 0;
    p.depth = -12;
}

void GameEngine::kill_player() {
    if (!player_.alive) return;
    player_.alive = false;
    ++deaths_;
    game_over_active_ = true;
    game_over_timer_ = 0;
    plat_play_sfx("splatter");

    blood_emitting_ = true;
    blood_emit_timer_ = 12;
    blood_emit_x_ = player_.x;
    blood_emit_y_ = player_.y;
    emit_blood_burst(24, player_.x, player_.y, player_.hspeed, player_.vspeed);

    spawn_gib(spr_gib_head_, player_.x, player_.y - 15.0f, player_.hspeed, player_.vspeed);
    spawn_gib(spr_gib_body_, player_.x, player_.y - 10.0f, player_.hspeed, player_.vspeed);
    spawn_gib(spr_gib_arm_,  player_.x, player_.y - 10.0f, player_.hspeed, player_.vspeed);
    spawn_gib(spr_gib_arm_,  player_.x, player_.y - 10.0f, player_.hspeed, player_.vspeed);
    spawn_gib(spr_gib_foot_, player_.x, player_.y,         player_.hspeed, player_.vspeed);
    spawn_gib(spr_gib_foot_, player_.x, player_.y,         player_.hspeed, player_.vspeed);
    if (diff_ == 0) {
        spawn_gib(spr_bow_, player_.x, player_.y, player_.hspeed, player_.vspeed);
    }
}

void GameEngine::fire_user0(RuntimeInstance& inst) {
    if (inst.obj_type == OBJ_SAVE_MEDIUM || inst.obj_type == OBJ_SAVE_HARD || inst.obj_type == OBJ_SAVE_VERY_HARD) {
        if (inst.save_timer <= 0 && player_.alive) {
            inst.save_timer = 50;
            inst.image_index = 1.0f;
            inst.image_speed = 1.0f / 50.0f;
            save_game(player_.x, player_.y);
        }
    } else if (inst.obj_type == OBJ_FIRST_ROOM_SPIKE) {
        inst.alarm[0] = 50; // 2*25 frames delay
    } else if (inst.obj_type == OBJ_FIRST_ROOM_BARRIER) {
        if (inst.alarm[2] < 0) {
            const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
            int fcnt = sa ? int(sa->info.frame_count) : 4;
            inst.image_speed = 0.5f;
            inst.alarm[0] = int(std::ceil(float(fcnt) / 0.5f)) - 1;
        }
    } else if (inst.obj_type == OBJ_REAL_YOKU) {
        const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
        int fcnt = sa ? int(sa->info.frame_count) : 4;
        inst.image_speed = 0.5f;
        inst.image_index = 1.0f;
        inst.flags |= FLAG_SOLID;
        inst.alarm[2] = int(std::ceil(float(std::max(1, fcnt - 1)) / 0.5f));
        inst.alarm[1] = 100;
    } else if (inst.obj_type == OBJ_REVEALING_SPIKES_UP) {
        inst.vspeed = -4.0f;
        inst.alarm[0] = 200;
    } else if (inst.obj_type == OBJ_MOTHER_BRAIN) {
        inst.sub_state = 1;
        inst.vulnerable = true;
    } else if (inst.obj_type == OBJ_SAMUS) {
        inst.flags |= FLAG_VISIBLE;
        inst.active = true;
        inst.hspeed = -8.0f;
    } else if (inst.obj_type == OBJ_FIRE_CHALICE) {
        inst.active = true;
    }
}

void GameEngine::queue_spawn_object(uint16_t obj_type, float x, float y) {
    RuntimeInstance inst;
    std::memset(&inst, 0, sizeof(inst));
    inst.hex_id = (obj_type == OBJ_KRAIDGIEF) ? 0xBEEF0001u : next_spawn_hex_++;
    inst.obj_type = obj_type;
    inst.sprite_id = -1;
    inst.mask_id = -1;
    inst.depth = 0;
    inst.flags = FLAG_VISIBLE;
    inst.x = x;
    inst.y = y;
    inst.xstart = x;
    inst.ystart = y;
    inst.xprevious = x;
    inst.yprevious = y;
    inst.xscale = 1.0f;
    inst.yscale = 1.0f;
    inst.warp_room_id = -1;
    inst.exists = true;
    inst.active = true;
    inst.target_tile_idx = -1;
    for (int a = 0; a < 4; ++a) inst.alarm[a] = -1;

    switch (obj_type) {
        case OBJ_BLOCK:
            inst.sprite_id = int16_t(spr_block_);
            inst.flags = FLAG_SOLID | FLAG_BLOCK;
            break;
        case OBJ_DUMB_BUGZ:
            inst.sprite_id = int16_t(spr_dumb_bugz_);
            inst.flags = FLAG_VISIBLE | FLAG_KILLER;
            inst.image_speed = 0.9f;
            inst.xscale = -1.0f;
            break;
        case OBJ_BIRD:
            inst.sprite_id = int16_t(spr_bird_);
            inst.flags = FLAG_VISIBLE | FLAG_KILLER;
            inst.image_speed = 0.5f;
            inst.xscale = 1.5f;
            inst.yscale = 1.5f;
            inst.timer = 0;
            break;
        case OBJ_HOVER_GUNNER:
            inst.sprite_id = int16_t(spr_turret_);
            inst.flags = FLAG_VISIBLE;
            inst.timer = 90;
            break;
        case OBJ_FIRE_SOMETIMES_UPSIDE:
            inst.sprite_id = int16_t(spr_fire_marker_);
            inst.flags = FLAG_VISIBLE | FLAG_KILLER | FLAG_NONSTICK;
            inst.y += 32.0f;
            inst.yscale = -1.0f;
            inst.image_speed = 0.3f;
            break;
        case OBJ_BOWSER_FIRE_CLASSIC:
            inst.sprite_id = int16_t(spr_bowser_fire_ >= 0 ? spr_bowser_fire_ : spr_fireball_);
            inst.flags = FLAG_VISIBLE | FLAG_KILLER | FLAG_NONSTICK;
            inst.hspeed = 4.375f;
            inst.xscale = 5.0f;
            inst.yscale = 5.0f;
            inst.image_speed = 0.5f;
            break;
        case OBJ_ERROR_TRAP:
            inst.sprite_id = int16_t(spr_error_);
            inst.depth = -100;
            inst.x = cam_x_ + 401.0f;
            inst.y = cam_y_ + 292.0f;
            inst.timer = 45;
            error_trap_timer_ = 45;
            break;
        case OBJ_DELICIOUS_FRUIT:
            inst.sprite_id = int16_t(spr_cherry_);
            inst.flags = FLAG_VISIBLE | FLAG_KILLER;
            inst.image_speed = 0.2f;
            inst.vspeed = 3.75f;
            break;
        case OBJ_KRAIDGIEF:
            inst.sprite_id = int16_t((spr_kraidgief_walk_ >= 0) ? spr_kraidgief_walk_ : spr_kraidgief_angry_);
            inst.depth = 950;
            inst.flags = FLAG_VISIBLE | FLAG_KILLER;
            inst.xscale = 5.5f;
            inst.yscale = 5.5f;
            inst.image_speed = 0.15f;
            inst.hp = 25;
            inst.max_hp = 25;
            inst.sub_state = 0;
            inst.vulnerable = false;
            break;
        default:
            return;
    }
    pending_spawns_.push_back(inst);
}

void GameEngine::flush_pending_spawns() {
    if (pending_spawns_.empty()) return;
    for (size_t i = 0; i < pending_spawns_.size(); ++i) {
        hex_to_idx_[pending_spawns_[i].hex_id] = instances_.size();
        instances_.push_back(pending_spawns_[i]);
    }
    pending_spawns_.clear();
}

void GameEngine::execute_trigger_action(RuntimeInstance& trig, const TriggerActionData& act) {
    uint32_t target_hex = (act.target_hex != 0) ? act.target_hex : trig.trigger_target_hex;
    if (act.op == TRIG_FIRST_ROOM_TRAP) {
        RuntimeInstance* spike = find_instance_by_hex_mut(act.target_hex);
        uint32_t barrier_hex = uint32_t(act.value + 0.5f);
        if (spike && spike->exists && !spike->active) {
            spike->active = true;
            fire_user0(*spike);
            RuntimeInstance* barrier = find_instance_by_hex_mut(barrier_hex);
            if (barrier && barrier->exists) fire_user0(*barrier);
        }
        return;
    }

    RuntimeInstance* tgt = (target_hex != 0 && target_hex != 0xFFFFFFFFu)
                               ? find_instance_by_hex_mut(target_hex)
                               : nullptr;
    switch (act.op) {
        case TRIG_SET_VSPEED:
            if (tgt && tgt->exists) {
                tgt->vspeed = act.value;
                if (tgt->obj_type == OBJ_KUMO_PLATFORM) tgt->active = true;
            }
            break;
        case TRIG_SET_VISIBLE:
            if (tgt && tgt->exists) tgt->flags |= FLAG_VISIBLE;
            break;
        case TRIG_SET_VISIBLE_VSPEED:
            if (tgt && tgt->exists) {
                tgt->flags |= FLAG_VISIBLE;
                tgt->vspeed = act.value;
                if (tgt->obj_type == OBJ_KUMO_PLATFORM) tgt->active = true;
            }
            break;
        case TRIG_SET_ACTIVE:
            if (tgt && tgt->exists) tgt->active = (act.value != 0.0f);
            break;
        case TRIG_FIRE_USER0:
            if (tgt && tgt->exists) fire_user0(*tgt);
            break;
        case TRIG_IF_Y_LT_608_VSPEED:
            if (tgt && tgt->exists && tgt->y < 608.0f && tgt->vspeed <= 0.0f) {
                tgt->vspeed = act.value;
            }
            break;
        case TRIG_SET_IMAGE_LAST:
            if (tgt && tgt->exists) {
                const SpriteAsset* sa = assets_.get_sprite(tgt->sprite_id);
                if (sa && sa->info.frame_count > 0) tgt->image_index = float(sa->info.frame_count - 1);
            }
            break;
        case TRIG_DESTROY_TARGET:
            if (tgt && tgt->exists) {
                destroy_instance(*tgt);
            }
            break;
        case TRIG_SET_HSPEED:
            if (tgt && tgt->exists) tgt->hspeed = act.value;
            break;
        case TRIG_CYCLE_SPIKE_SPEED:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && (o.obj_type == OBJ_CYCLE_SPIKE_UP || o.obj_type == OBJ_CYCLE_SPIKE_DOWN)) {
                    o.image_speed = act.value;
                }
            }
            break;
        case TRIG_FRUIT_AT_TRIG_VSPEED: {
            CollBody tb = {trig.x, trig.y, trig.xscale, trig.yscale, trig.sprite_id, 0};
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (!o.exists || o.obj_type != OBJ_DELICIOUS_FRUIT || o.sprite_id < 0) continue;
                CollBody fb = {o.x, o.y, o.xscale, o.yscale, o.sprite_id, 0};
                if (bodies_collide(assets_, tb, fb)) {
                    o.vspeed = act.value;
                }
            }
            break;
        }
        case TRIG_ACTIVATE_BY_TYPE:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == uint16_t(act.target_hex)) {
                    o.active = true;
                    if (o.obj_type == OBJ_FALLING_SPIKE_10FRAME_UP && act.value > 0.0f) {
                        o.warp_y = act.value;
                    }
                }
            }
            break;
        case TRIG_USER0_BY_TYPE:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == uint16_t(act.target_hex)) {
                    fire_user0(o);
                }
            }
            break;
        case TRIG_USER0_OVERLAP_BY_TYPE: {
            CollBody tb = {trig.x, trig.y, trig.xscale, trig.yscale, trig.sprite_id, 0};
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (!o.exists || o.obj_type != uint16_t(act.target_hex)) continue;
                int osid = (o.mask_id >= 0) ? o.mask_id : o.sprite_id;
                if (osid < 0) continue;
                CollBody ob = {o.x, o.y, o.xscale, o.yscale, osid, 0};
                if (bodies_collide(assets_, tb, ob)) {
                    fire_user0(o);
                }
            }
            break;
        }
        case TRIG_ACTIVATE_OVERLAP_BY_TYPE: {
            CollBody tb = {trig.x, trig.y, trig.xscale, trig.yscale, trig.sprite_id, 0};
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (!o.exists || o.obj_type != uint16_t(act.target_hex)) continue;
                int osid = (o.mask_id >= 0) ? o.mask_id : o.sprite_id;
                if (osid < 0) continue;
                float ox = (o.obj_type == OBJ_FALLING_CAVE) ? (o.x + 8.0f) : o.x;
                CollBody ob = {ox, o.y, o.xscale, o.yscale, osid, 0};
                if (bodies_collide(assets_, tb, ob)) {
                    o.active = true;
                }
            }
            break;
        }
        case TRIG_SNIFIT_SET_PARAM:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == OBJ_SNIFIT_CANNON) {
                    o.param_i |= int16_t(act.value + 0.5f);
                }
            }
            break;
        case TRIG_WARP_IF_ORB:
            if (boss_orbs_ & uint16_t(act.target_hex)) {
                change_room(int(act.value + 0.5f), false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
            }
            break;
        case TRIG_DESTROY_BY_TYPE:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == uint16_t(act.target_hex)) {
                    destroy_instance(o);
                }
            }
            break;
        case TRIG_FACTORY_YOKU_SPEED:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == OBJ_FACTORY_YOKU_CONTROLLER) {
                    o.warp_x = act.value;
                    o.active = true;
                }
            }
            break;
        case TRIG_DESTROY_LONGFORM_NEGX:
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == OBJ_LONG_FORM && o.x < 0.0f) {
                    destroy_instance(o);
                }
            }
            break;
        case TRIG_MEGAMAN_SEAL_LASER:
            queue_spawn_object(OBJ_BLOCK, trig.x, trig.y - 64.0f);
            for (size_t k = 0; k < instances_.size(); ++k) {
                RuntimeInstance& o = instances_[k];
                if (o.exists && o.obj_type == OBJ_QUICK_LASER_TIMER) {
                    o.active = false;
                }
            }
            break;
        case TRIG_SPAWN_KRAIDGIEF:
            if (!(boss_orbs_ & ORB_KRAIDGIEF)) {
                bool found = false;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_KRAIDGIEF) {
                        found = true;
                        break;
                    }
                }
                if (!found) queue_spawn_object(OBJ_KRAIDGIEF, 128.0f, 896.0f);
            }
            break;
        case TRIG_SPAWN_AT_PACKED_XY: {
            float sx = float((act.target_hex >> 16) & 0xFFFFu);
            float sy = float(act.target_hex & 0xFFFFu);
            queue_spawn_object(uint16_t(act.value + 0.5f), sx, sy);
            break;
        }
        default:
            break;
    }
}

void GameEngine::step(uint32_t buttons) {
    const uint32_t ui_mask = BTN_PAUSE | BTN_TOGGLE_ASPECT | BTN_DEBUG;
    uint32_t effective_buttons = buttons;

    if (state_ == STATE_PLAYING) {
        if (tas_.is_replaying()) {
            uint32_t rep = tas_.next_replay_buttons() & ~ui_mask;
            effective_buttons = rep | (buttons & ui_mask);
            int sidx = tas_.current_split_index();
            if (sidx != last_split_idx_ && sidx >= 0) {
                last_split_idx_ = sidx;
                banner_text_ = std::string("SPLIT: ") + tas_.current_split_name();
                banner_timer_ = 75;
            }
        } else if (bot_enabled_) {
            uint32_t bot_btn = bot_.compute_buttons(*this) & ~ui_mask;
            effective_buttons = bot_btn | (buttons & ui_mask);
        }
        if (tas_.is_recording()) {
            tas_.record_buttons(effective_buttons & ~ui_mask);
        }
    }

    prev_buttons_ = buttons_;
    buttons_ = effective_buttons;
    pressed_ = buttons_ & ~prev_buttons_;
    released_ = ~buttons_ & prev_buttons_;

    if (pressed_ & BTN_TOGGLE_ASPECT) {
        display_mode_ = (display_mode_ == DISPLAY_LETTERBOX) ? DISPLAY_STRETCH : DISPLAY_LETTERBOX;
    }
    if (pressed_ & BTN_DEBUG) {
        show_debug_ = !show_debug_;
    }

    ++total_frames_;
    if (state_ == STATE_TITLE) {
        step_title();
    } else if (state_ == STATE_PAUSED) {
        step_paused();
    } else {
        step_playing();
    }
}

void GameEngine::set_bot_enabled(bool on) {
    bot_enabled_ = on;
    if (on) {
        bot_.reset();
        tas_.stop();
    }
}

void GameEngine::start_bot_boss_rush() {
    rng_state_ = 0x12345678u;
    buttons_ = 0;
    prev_buttons_ = 0;
    pressed_ = 0;
    released_ = 0;
    tas_.stop();
    bot_enabled_ = true;
    bot_.reset();
    start_boss_rush();
}

GameEngine::GameSnapshot GameEngine::capture_snapshot() const {
    GameSnapshot s;
    s.current_room_id = current_room_id_;
    s.warp_cooldown = warp_cooldown_;
    s.instances = instances_;
    s.pending_spawns = pending_spawns_;
    s.next_spawn_hex = next_spawn_hex_;
    s.tile_alive = tile_alive_;
    s.instances_count = instances_.size();
    s.player = player_;
    s.spawn_x = spawn_x_;
    s.spawn_y = spawn_y_;
    s.cam_x = cam_x_;
    s.cam_y = cam_y_;
    std::memcpy(s.bullets, bullets_, sizeof(bullets_));
    std::memcpy(s.enemy_bullets, enemy_bullets_, sizeof(enemy_bullets_));
    std::memcpy(s.particles, particles_, sizeof(particles_));
    s.particle_cursor = particle_cursor_;
    s.blood_emitting = blood_emitting_;
    s.blood_emit_timer = blood_emit_timer_;
    s.blood_emit_x = blood_emit_x_;
    s.blood_emit_y = blood_emit_y_;
    s.moon_fall = moon_fall_;
    s.game_over_active = game_over_active_;
    s.game_over_timer = game_over_timer_;
    s.deaths = deaths_;
    s.ticks = ticks_;
    s.boss_orbs = boss_orbs_;
    s.boss_rush_mode = boss_rush_mode_;
    s.room_changed = room_changed_;
    s.buttons = buttons_;
    s.prev_buttons = prev_buttons_;
    s.pressed = pressed_;
    s.released = released_;
    s.banner_timer = banner_timer_;
    s.saved_toast_timer = saved_toast_timer_;
    s.error_trap_timer = error_trap_timer_;
    s.rng_state = rng_state_;
    s.total_frames = total_frames_;
    s.bot = bot_;
    return s;
}

void GameEngine::restore_snapshot(const GameSnapshot& s) {
    if (current_room_id_ != s.current_room_id) {
        load_room_by_id(s.current_room_id);
    }
    bool need_map_rebuild = (current_room_id_ != s.current_room_id) ||
                            (next_spawn_hex_ != s.next_spawn_hex) ||
                            (instances_.size() != s.instances_count);
    current_room_id_ = s.current_room_id;
    warp_cooldown_ = s.warp_cooldown;
    instances_ = s.instances;
    pending_spawns_ = s.pending_spawns;
    next_spawn_hex_ = s.next_spawn_hex;
    tile_alive_ = s.tile_alive;
    if (need_map_rebuild) {
        hex_to_idx_.clear();
        for (size_t i = 0; i < instances_.size(); ++i) {
            hex_to_idx_[instances_[i].hex_id] = i;
        }
    }
    player_ = s.player;
    spawn_x_ = s.spawn_x;
    spawn_y_ = s.spawn_y;
    cam_x_ = s.cam_x;
    cam_y_ = s.cam_y;
    std::memcpy(bullets_, s.bullets, sizeof(bullets_));
    std::memcpy(enemy_bullets_, s.enemy_bullets, sizeof(enemy_bullets_));
    std::memcpy(particles_, s.particles, sizeof(particles_));
    particle_cursor_ = s.particle_cursor;
    blood_emitting_ = s.blood_emitting;
    blood_emit_timer_ = s.blood_emit_timer;
    blood_emit_x_ = s.blood_emit_x;
    blood_emit_y_ = s.blood_emit_y;
    moon_fall_ = s.moon_fall;
    game_over_active_ = s.game_over_active;
    game_over_timer_ = s.game_over_timer;
    deaths_ = s.deaths;
    ticks_ = s.ticks;
    boss_orbs_ = s.boss_orbs;
    boss_rush_mode_ = s.boss_rush_mode;
    room_changed_ = s.room_changed;
    buttons_ = s.buttons;
    prev_buttons_ = s.prev_buttons;
    pressed_ = s.pressed;
    released_ = s.released;
    banner_timer_ = s.banner_timer;
    saved_toast_timer_ = s.saved_toast_timer;
    error_trap_timer_ = s.error_trap_timer;
    rng_state_ = s.rng_state;
    total_frames_ = s.total_frames;
    bot_ = s.bot;
}

bool GameEngine::start_tas_replay(const std::string& path) {
    if (!tas_.load_file(path)) return false;
    bot_enabled_ = false;
    rng_state_ = 0x12345678u;
    buttons_ = 0;
    prev_buttons_ = 0;
    pressed_ = 0;
    released_ = 0;
    last_split_idx_ = -1;
    if (tas_.mode() == TAS_MODE_STORY) {
        start_new_game(tas_.difficulty());
        banner_text_ = "STORY SPEEDRUN TAS";
        banner_timer_ = 90;
    } else {
        start_boss_rush();
    }
    tas_.start_replay();
    return true;
}

void GameEngine::start_tas_record() {
    tas_.start_record();
}

bool GameEngine::save_tas_record(const std::string& path) const {
    return tas_.save_file(path);
}

void GameEngine::stop_tas() {
    tas_.stop();
}

void GameEngine::start_boss_rush() {
    diff_ = 0;
    deaths_ = 0;
    ticks_ = 0;
    boss_rush_mode_ = true;
    boss_orbs_ = 0;
    session_has_save_ = false;
    bot_.reset();
    state_ = STATE_PLAYING;
    if (current_room_id_ != 19) {
        load_room_by_id(19);
    }
    reset_room_instances();
    spawn_player(spawn_x_, spawn_y_);
    update_camera();
    banner_text_ = bot_enabled_ ? "BOT: BOSS RUSH MODE" : "BOSS RUSH MODE";
    banner_timer_ = 90;
}

void GameEngine::step_title() {
    int items = 6 + (save_.valid ? 1 : 0) + (has_story_tas_ ? 1 : 0) + (has_replay_tas_ ? 1 : 0);
    if (pressed_ & BTN_UP) title_cursor_ = (title_cursor_ + items - 1) % items;
    if (pressed_ & BTN_DOWN) title_cursor_ = (title_cursor_ + 1) % items;

    if (pressed_ & (BTN_JUMP | BTN_PAUSE)) {
        int idx = title_cursor_;
        if (save_.valid) {
            if (idx == 0) { bot_enabled_ = false; tas_.stop(); load_from_save(); return; }
            --idx;
        }
        if (idx == 0) { bot_enabled_ = false; tas_.stop(); start_new_game(0); return; }
        if (idx == 1) { bot_enabled_ = false; tas_.stop(); start_new_game(1); return; }
        if (idx == 2) { bot_enabled_ = false; tas_.stop(); start_new_game(2); return; }
        if (idx == 3) { bot_enabled_ = false; tas_.stop(); start_boss_rush(); return; }
        if (idx == 4) { start_bot_boss_rush(); return; }
        idx -= 5;
        if (has_story_tas_) {
            if (idx == 0) { start_tas_replay(story_tas_path_); return; }
            --idx;
        }
        if (has_replay_tas_) {
            if (idx == 0) { start_tas_replay(tas_replay_path_); return; }
            --idx;
        }
        if (idx == 0) {
            display_mode_ = (display_mode_ == DISPLAY_LETTERBOX) ? DISPLAY_STRETCH : DISPLAY_LETTERBOX;
        }
    }
}

void GameEngine::step_paused() {
    const int items = 6;
    if (pressed_ & BTN_UP) pause_cursor_ = (pause_cursor_ + items - 1) % items;
    if (pressed_ & BTN_DOWN) pause_cursor_ = (pause_cursor_ + 1) % items;
    if (pressed_ & BTN_PAUSE) {
        state_ = STATE_PLAYING;
        return;
    }
    if (pressed_ & BTN_JUMP) {
        if (pause_cursor_ == 0) state_ = STATE_PLAYING;
        else if (pause_cursor_ == 1) {
            restart_from_save();
            state_ = STATE_PLAYING;
        } else if (pause_cursor_ == 2) {
            bot_enabled_ = false;
            tas_.stop();
            start_boss_rush();
        } else if (pause_cursor_ == 3) {
            set_bot_enabled(!bot_enabled_);
            state_ = STATE_PLAYING;
        } else if (pause_cursor_ == 4) {
            display_mode_ = (display_mode_ == DISPLAY_LETTERBOX) ? DISPLAY_STRETCH : DISPLAY_LETTERBOX;
        } else if (pause_cursor_ == 5) {
            bot_enabled_ = false;
            tas_.stop();
            state_ = STATE_TITLE;
            title_cursor_ = 0;
        }
    }
}

void GameEngine::step_playing() {
    if (pressed_ & BTN_PAUSE) {
        state_ = STATE_PAUSED;
        pause_cursor_ = 0;
        return;
    }
    if (pressed_ & BTN_RESTART) {
        restart_from_save();
        return;
    }

    ++ticks_;
    if (saved_toast_timer_ > 0) --saved_toast_timer_;
    if (banner_timer_ > 0) --banner_timer_;
    if (warp_cooldown_ > 0) --warp_cooldown_;

    room_changed_ = false;
    step_player();
    if (room_changed_) { update_camera(); return; }
    step_bullets();
    if (room_changed_) { update_camera(); return; }
    step_enemy_bullets();
    step_instances();
    if (room_changed_) { update_camera(); return; }
    step_triggers();
    if (room_changed_) { update_camera(); return; }
    step_particles();

    if (game_over_active_) {
        ++game_over_timer_;
    }

    update_camera();
}

void GameEngine::step_player() {
    if (!player_.alive) return;

    player_.xprevious = player_.x;
    player_.yprevious = player_.y;

    int h = 0;
    if (buttons_ & BTN_RIGHT) h += 1;
    if (buttons_ & BTN_LEFT) h -= 1;

    if (player_.walljump_boost < 0) {
        if (player_.walljump == 0) {
            ++player_.altj;
            if (player_.altj >= 10) {
                if (player_.hspeed > 0.0f) player_.hspeed -= 1.0f;
                else if (player_.hspeed < 0.0f) player_.hspeed += 1.0f;
                player_.altj = 0;
            }
            player_.vspeed += 0.1f;
            if (std::fabs(player_.hspeed) < 4.0f) player_.walljump_boost = 0;
        }
    } else if (h != 0) {
        player_.hspeed = 3.0f * float(h);
        player_.xscale = float(h);
        player_.sprite_id = spr_run_;
        player_.image_speed = 1.0f;
    } else {
        player_.hspeed = 0.0f;
        player_.sprite_id = spr_idle_;
        player_.image_speed = 0.2f;
    }
    if (current_room_id_ == 9 && player_.carted && !player_.on_platform && player_.walljump_boost == 0) {
        const RuntimeInstance* cart = find_instance_by_hex(0x00324725u);
        if (cart && cart->active) {
            player_.hspeed += cart->hspeed;
        } else {
            player_.carted = false;
        }
    }

    if (player_.on_platform) {
        if (!player_meets_flags(player_.x, player_.y + 4.0f, FLAG_PLATFORM)) {
            player_.on_platform = false;
        }
    } else {
        if (player_.vspeed < -0.05f) {
            player_.sprite_id = spr_jump_;
            player_.image_speed = 0.0f;
            player_.image_index += 0.5f;
            if (player_.image_index >= 4.0f) player_.image_index -= 2.0f;
        }
        if (player_.vspeed > 0.05f) {
            player_.sprite_id = spr_fall_;
            player_.image_speed = 0.5f;
        }
    }

    // Apply gravity (GM8 applies gravity before step collision integration)
    if (!(player_.walljump_boost < 0 && player_.walljump > 0)) {
        player_.vspeed = std::min(player_.vspeed + 0.4f, player_.hang ? 2.0f : 9.0f);
    }

    if (pressed_ & BTN_SHOOT) player_shoot();
    if ((pressed_ & BTN_JUMP) && !player_.hang) player_jump();
    if ((released_ & BTN_JUMP) && player_.vspeed < 0.0f) {
        player_.vspeed *= 0.45f;
    }

    // WalljumpL / WalljumpR (and WeirdYellowWallL/R) wall-sliding & wall-jumping (from player.gml)
    player_.hang = false;
    bool near_wl = player_near_obj(2.0f, OBJ_WALLJUMP_L) || player_near_obj(2.0f, OBJ_WEIRD_YELLOW_WALL_L);
    bool near_wr = player_near_obj(2.0f, OBJ_WALLJUMP_R) || player_near_obj(2.0f, OBJ_WEIRD_YELLOW_WALL_R);
    if (near_wl) {
        if (place_free(player_.x, player_.y + 2.0f)) {
            player_.hang = true;
            player_.vspeed = 2.0f;
            if (spr_sliding_ >= 0) player_.sprite_id = spr_sliding_;
            player_.xscale = 1.0f;
        }
        if (player_.hang || place_free(player_.x + player_.xscale, player_.y + 2.0f) || place_free(player_.x - player_.xscale, player_.y + 2.0f)) {
            if ((pressed_ & BTN_RIGHT) || (pressed_ & BTN_JUMP)) {
                if (buttons_ & BTN_JUMP) {
                    player_.sprite_id = spr_jump_;
                    if (current_room_id_ >= 9 && player_near_obj(2.0f, OBJ_WALLJUMP_L)) {
                        player_.carted = false;
                        player_.walljump_boost = -1;
                        player_.hspeed = 10.0f;
                        player_.vspeed = -10.0f;
                        player_.altj = 2;
                    } else {
                        player_.vspeed = -9.0f;
                        player_.hspeed = 15.0f;
                        player_.walljump_boost = 0;
                    }
                    player_.walljump = 2;
                    plat_play_sfx("jump1");
                } else {
                    player_.hspeed = 3.0f;
                    player_.sprite_id = spr_fall_;
                }
                player_.hang = false;
            }
        }
    }
    if (near_wr) {
        if (place_free(player_.x, player_.y + 2.0f)) {
            player_.hang = true;
            player_.vspeed = 2.0f;
            if (spr_sliding_ >= 0) player_.sprite_id = spr_sliding_;
            player_.xscale = -1.0f;
        }
        if (player_.hang || place_free(player_.x + player_.xscale, player_.y + 2.0f) || place_free(player_.x - player_.xscale, player_.y + 2.0f)) {
            if ((pressed_ & BTN_LEFT) || (pressed_ & BTN_JUMP)) {
                if (buttons_ & BTN_JUMP) {
                    player_.sprite_id = spr_jump_;
                    player_.vspeed = -9.0f;
                    player_.hspeed = -15.0f;
                    player_.walljump = 2;
                    plat_play_sfx("jump1");
                } else {
                    player_.hspeed = -3.0f;
                    player_.sprite_id = spr_fall_;
                }
                player_.hang = false;
            }
        }
    }
    if (player_.walljump > 0) --player_.walljump;

    // Solid block collision (matches player.gml Collision_block)
    if (!place_free(player_.x + player_.hspeed, player_.y)) {
        if (player_.hspeed <= 0.0f) move_contact_solid(180.0f, std::fabs(player_.hspeed));
        else move_contact_solid(0.0f, std::fabs(player_.hspeed));
        player_.hspeed = 0.0f;
        player_.carted = false;
        player_.walljump_boost = 0;
    }
    if (!place_free(player_.x, player_.y + player_.vspeed)) {
        if (player_.vspeed > 0.0f) {
            move_contact_solid(270.0f, std::fabs(player_.vspeed));
            player_.djump = true;
            player_.on_platform = false;
            player_.carted = false;
            player_.walljump_boost = 0;
        } else {
            move_contact_solid(90.0f, std::fabs(player_.vspeed));
        }
        player_.vspeed = 0.0f;
    }
    if (!place_free(player_.x + player_.hspeed, player_.y + player_.vspeed)) {
        player_.hspeed = 0.0f;
        player_.carted = false;
        player_.walljump_boost = 0;
    }

    // RyuWind upward wind shaft in rFactoryOutskirts (room 6): (2734, 608, 164x608)
    if (current_room_id_ == 6 && player_.x >= 2728.0f && player_.x <= 2904.0f &&
        player_.y >= 590.0f && player_.y <= 1220.0f) {
        const RuntimeInstance* ryu_btn = find_instance_by_hex(0x000329D5u);
        bool wind_on = (!ryu_btn || ryu_btn->sub_state == 0);
        if (wind_on) {
            player_.vspeed -= 1.5f;
            if (player_.vspeed < -9.0f) player_.vspeed = -9.0f;
        } else {
            // RyuTrigger: entering the shaft with wind off activates Ryu
            for (size_t j = 0; j < instances_.size(); ++j) {
                RuntimeInstance& ryu = instances_[j];
                if (ryu.exists && ryu.hex_id == 0x000369CCu && ryu.sub_state == 0) {
                    ryu.sub_state = 1;
                    break;
                }
            }
        }
    }

    player_.x += player_.hspeed;
    player_.y += player_.vspeed;

    // Clamp horizontally inside room? (Only prevent escaping left/right wildly if needed)
    if (player_.y > float(room_asset_.header.height) + 64.0f) {
        kill_player();
        return;
    }

    // One-way platforms (platform / movingPlatform / GuyPlatform)
    CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists || !(inst.flags & FLAG_PLATFORM) || (inst.flags & FLAG_SOLID)) continue;
        int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
        if (sid < 0) continue;
        CollBody plb = {inst.x, inst.y, inst.xscale, inst.yscale, sid, 0};
        if (bodies_collide(assets_, pb, plb)) {
            float up_pad = (inst.vspeed < 0.0f) ? (std::fabs(inst.vspeed) + 2.0f) : 0.0f;
            if (player_.y - player_.vspeed * 0.5f <= inst.y + up_pad) {
                player_.djump = true;
                float yp = player_.y;
                player_.y = inst.y - 9.0f;
                if (!place_free(player_.x, player_.y)) {
                    player_.y = yp;
                }
                if (inst.hspeed != 0.0f && place_free(player_.x + inst.hspeed, player_.y)) {
                    player_.x += inst.hspeed;
                }
                player_.vspeed = (inst.vspeed >= 0.0f) ? inst.vspeed : 0.0f;
                player_.on_platform = true;
            }
        }
    }

    // Sprite transition reset
    if (player_.sprite_id != player_.old_sprite_id) {
        player_.old_sprite_id = player_.sprite_id;
        player_.image_index = (player_.sprite_id == spr_jump_) ? 2.0f : 0.0f;
    } else {
        player_.image_index += player_.image_speed;
        const SpriteAsset* sa = assets_.get_sprite(player_.sprite_id);
        if (sa && sa->info.frame_count > 0 && player_.image_index >= float(sa->info.frame_count)) {
            if (player_.sprite_id == spr_jump_) player_.image_index = 2.0f;
            else player_.image_index = std::fmod(player_.image_index, float(sa->info.frame_count));
        }
    }

    // Hazard collision (exact pixel-mask check against playerKiller!)
    if (player_meets_flags(player_.x, player_.y, FLAG_KILLER)) {
        kill_player();
        return;
    }

    // Warp / BossTeleporter check (real multi-room & intra-room transitions!)
    if (warp_cooldown_ <= 0) {
        pb.x = player_.x;
        pb.y = player_.y;
        for (size_t i = 0; i < instances_.size(); ++i) {
            const RuntimeInstance& inst = instances_[i];
            if (!inst.exists || !(inst.flags & FLAG_WARP)) continue;
            int sid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (sid < 0) continue;
            CollBody wb = {inst.x, inst.y, inst.xscale, inst.yscale, sid, 0};
            if (bodies_collide(assets_, pb, wb)) {
                int target_room = inst.warp_room_id;
                float wx = inst.warp_x;
                float wy = inst.warp_y;
                float xhoff = inst.warp_xhoff;
                float yvoff = inst.warp_yvoff;
                // rFactoryOutskirts/002BDFFA.gml: only redirect to (3040,624) after Dracula is defeated
                if (current_room_id_ == 6 && inst.hex_id == 0x002BDFFAu) {
                    if (boss_orbs_ & ORB_DRACULA) {
                        target_room = -1;
                        wx = 3040.0f;
                        wy = 624.0f;
                    } else {
                        target_room = 7; // rCastlevania playerStart (1504, 992)
                        wx = 0.0f;
                        wy = 0.0f;
                    }
                    xhoff = 0.0f;
                    yvoff = 0.0f;
                }
                bool has_xy = (wx != 0.0f || wy != 0.0f);
                bool has_off = (xhoff != 0.0f || yvoff != 0.0f);
                if (target_room >= 0) {
                    if (!change_room(target_room, wx != 0.0f, wx,
                                     wy != 0.0f, wy,
                                     xhoff, yvoff, !has_xy && !has_off)) {
                        char buf[96];
                        std::snprintf(buf, sizeof(buf), "WARP FAILED -> %s", room_name_from_id(target_room));
                        banner_text_ = buf;
                        banner_timer_ = 100;
                    }
                } else if (current_room_id_ == 8 && inst.hex_id == 0x000E067Cu) {
                    banner_text_ = "NEED ALL 6 BOSS ORBS!";
                    banner_timer_ = 90;
                    kill_player();
                } else if (has_xy || has_off) {
                    // Intra-room warp (e.g., rZelda cave/stairs, or rFactoryOutskirts post-Dracula)
                    change_room(current_room_id_, wx != 0.0f, wx,
                                wy != 0.0f, wy,
                                xhoff, yvoff, false);
                } else if (inst.obj_type == OBJ_BOSS_TELEPORTER) {
                    banner_text_ = "DEFEAT BOSS TO UNLOCK TELEPORTER";
                    banner_timer_ = 75;
                }
                break;
            }
        }
    }
}

void GameEngine::step_bullets() {
    if (spr_bullet_ < 0) return;
    for (int i = 0; i < MAX_BULLETS; ++i) {
        BulletEntity& b = bullets_[i];
        if (!b.active) continue;
        b.x += b.hspeed;
        b.image_index += 0.5f;
        if (--b.alarm0 <= 0) {
            b.active = false;
            continue;
        }

        CollBody bb = {b.x, b.y, 1.0f, 1.0f, spr_bullet_, int(b.image_index)};
        for (size_t k = 0; k < instances_.size(); ++k) {
            RuntimeInstance& inst = instances_[k];
            if (!inst.exists) continue;
            if ((inst.flags & FLAG_SAVE) && inst.sprite_id >= 0) {
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, bb, sb)) {
                    fire_user0(inst);
                }
            } else if (current_room_id_ == 6 && inst.hex_id == 0x001635D7u && inst.sprite_id >= 0) {
                // PlatformReset (rFactoryOutskirts S(1,2)): toggles S(1,2) movingPlatforms to vspeed=-0.25
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    if (inst.timer <= 0) {
                        inst.timer = 5;
                        inst.active = !inst.active;
                        inst.image_index = inst.active ? 1.0f : 0.0f;
                        for (size_t pi = 0; pi < instances_.size(); ++pi) {
                            RuntimeInstance& mp = instances_[pi];
                            if (!mp.exists || mp.obj_type != OBJ_MOVING_PLATFORM) continue;
                            if (mp.x >= 800.0f && mp.x < 1600.0f &&
                                mp.ystart >= 1216.0f && mp.ystart <= 1824.0f) {
                                if (inst.active) {
                                    mp.vspeed = -0.25f;
                                } else {
                                    mp.y = mp.ystart;
                                    mp.vspeed = 0.0f;
                                }
                            }
                        }
                    }
                }
            } else if (current_room_id_ == 6 && inst.hex_id == 0x000329D5u && inst.sprite_id >= 0) {
                // RyuButton: toggles RyuWind <-> RyuTrigger
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    if (inst.timer <= 0) {
                        inst.timer = 5;
                        inst.sub_state = inst.sub_state ? 0 : 1;
                        inst.image_index = inst.sub_state ? 0.0f : 1.0f;
                    }
                }
            } else if (current_room_id_ == 16 && inst.hex_id == 0x0002F84Du && inst.active) {
                // GradiusBoss hit by player/VicViper bullet
                if (std::fabs(b.x - inst.x) < 36.0f && std::fabs(b.y - inst.y) < 36.0f) {
                    b.active = false;
                    --inst.hp;
                    plat_play_sfx("hit");
                    if (inst.hp <= 0) {
                        inst.exists = false;
                        inst.active = false;
                        plat_play_sfx("vichit");
                        for (size_t di = 0; di < instances_.size(); ++di) {
                            RuntimeInstance& d = instances_[di];
                            if (!d.exists) continue;
                            if (d.obj_type == OBJ_BLOCK_TRAP_DESTRUCTIBLE &&
                                d.x < 2500.0f && d.y >= 460.0f && d.y <= 600.0f) {
                                destroy_instance(d);
                            } else if (d.hex_id == 0x00066F3Cu) {
                                d.sub_state = 2;
                                d.flags |= FLAG_PLATFORM;
                                if (player_.alive) {
                                    player_.y = d.y - 24.0f;
                                    player_.vspeed = 0.0f;
                                    player_.djump = true;
                                }
                            }
                        }
                    }
                }
            } else if ((inst.obj_type == OBJ_TYSON || inst.obj_type == OBJ_DRACULA_INTRO ||
                        inst.obj_type == OBJ_MECHA_BIRDO || inst.obj_type == OBJ_CLOWN_CAR ||
                        inst.obj_type == OBJ_KRAIDGIEF || inst.obj_type == OBJ_GUY_FIRST ||
                        inst.obj_type == OBJ_GUY_HEAD || inst.obj_type == OBJ_MOTHER_BRAIN ||
                        inst.obj_type == OBJ_DRAGON) && inst.vulnerable && inst.sprite_id >= 0) {
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    inst.hp = std::max(0, inst.hp - 1);
                    plat_play_sfx("tysonhitted");
                    if (inst.obj_type == OBJ_TYSON) {
                        inst.vulnerable = false;
                        inst.sub_state = (inst.hp > 0) ? 2 : 3;
                        inst.timer = 0;
                        if (inst.hp <= 0 && spr_tyson_fall_ >= 0) {
                            inst.sprite_id = spr_tyson_fall_;
                            inst.image_speed = 0.0f;
                        }
                    } else if (inst.obj_type == OBJ_DRACULA_INTRO && inst.hp <= 0) {
                        inst.exists = false;
                        on_boss_defeated(ORB_DRACULA, "DRACULA DEFEATED!", 6, true, 2464.0f, 1072.0f);
                        return;
                    } else if (inst.obj_type == OBJ_MECHA_BIRDO) {
                        if (inst.hp <= 5 && inst.phase < 3) {
                            inst.phase = 3;
                            if (spr_birdo3_ >= 0) inst.sprite_id = spr_birdo3_;
                        } else if (inst.hp <= 10 && inst.phase < 2) {
                            inst.phase = 2;
                            if (spr_birdo2_ >= 0) inst.sprite_id = spr_birdo2_;
                        }
                        if (inst.hp <= 0) {
                            inst.vulnerable = false;
                            inst.sub_state = 2; // falling KO
                            inst.timer = 0;
                        }
                    } else if (inst.obj_type == OBJ_CLOWN_CAR) {
                        if (inst.hp <= 12 && inst.phase == 0) {
                            inst.phase = 1;
                        }
                        if (inst.hp <= 0) {
                            inst.exists = false;
                            // GM8.2 ClownCar.gml: with (BowserWall) instance_destroy()
                            for (size_t bi = 0; bi < instances_.size(); ++bi) {
                                uint32_t bh = instances_[bi].hex_id;
                                if (bh == 0x00000FBBu || bh == 0x00388ECFu ||
                                    bh == 0x0017766Eu || bh == 0x00395DB6u ||
                                    bh == 0x00226B37u) {
                                    instances_[bi].exists = false;
                                }
                            }
                            on_boss_defeated(ORB_BOWSER, "BOWSER DEFEATED!", 10, true, 832.0f, 496.0f);
                            return;
                        }
                    } else if (inst.obj_type == OBJ_KRAIDGIEF && inst.hp <= 0) {
                        inst.exists = false;
                        on_boss_defeated(ORB_KRAIDGIEF, "KRAIDGIEF DEFEATED!", 1, true, 32.0f, 400.0f);
                        return;
                    } else if (inst.obj_type == OBJ_GUY_FIRST && inst.hp <= 0) {
                        inst.exists = false;
                        player_.y += 608.0f;
                        player_.yprevious += 608.0f;
                        for (size_t gi = 0; gi < instances_.size(); ++gi) {
                            if (instances_[gi].obj_type == OBJ_GUY_HEAD) {
                                instances_[gi].sub_state = 1;
                                instances_[gi].vulnerable = true;
                                instances_[gi].timer = 0;
                            }
                        }
                        banner_text_ = "PHASE 2: THE GUY!";
                        banner_timer_ = 120;
                    } else if (inst.obj_type == OBJ_GUY_HEAD && inst.hp <= 0) {
                        inst.exists = false;
                        inst.vulnerable = false;
                        on_boss_defeated(ORB_GUY, "YOU ARE THE GUY!", 20, true, 400.0f, 304.0f);
                        return;
                    } else if (inst.obj_type == OBJ_MOTHER_BRAIN && inst.hp <= 0) {
                        inst.exists = false;
                        inst.vulnerable = false;
                        on_boss_defeated(ORB_MOTHER, "MOTHER BRAIN DEFEATED!", 6, true, 928.0f, 3600.0f);
                        return;
                    } else if (inst.obj_type == OBJ_DRAGON && inst.hp <= 0) {
                        inst.exists = false;
                        inst.vulnerable = false;
                        on_boss_defeated(ORB_DRAGON, "MECHA DRAGON DEFEATED!", 14, false, 0.0f, 0.0f);
                        return;
                    }
                    break;
                }
            } else if (inst.obj_type == OBJ_SHOOTY_BARRIER && inst.sprite_id >= 0) {
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                    int fcnt = sa ? int(sa->info.frame_count) : 4;
                    inst.image_index += 0.2f;
                    if (inst.image_index >= float(fcnt)) {
                        destroy_instance(inst);
                    }
                    break;
                }
            } else if (inst.obj_type == OBJ_WALL_CRACK && inst.sprite_id >= 0) {
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    destroy_instance(inst);
                    break;
                }
            } else if ((inst.obj_type == OBJ_DUMB_BUGZ || inst.obj_type == OBJ_BIRD) && inst.sprite_id >= 0) {
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, int(inst.image_index)};
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    plat_play_sfx("splatter");
                    destroy_instance(inst);
                    break;
                }
            } else if (((inst.flags & FLAG_SOLID) || inst.obj_type == OBJ_BLOCK_NISE) && inst.sprite_id >= 0) {
                CollBody sb = {
                    inst.x, inst.y, inst.xscale, inst.yscale,
                    (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id,
                    0
                };
                if (bodies_collide(assets_, bb, sb)) {
                    b.active = false;
                    break;
                }
            }
        }
    }
}

void GameEngine::step_enemy_bullets() {
    CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
    for (int i = 0; i < MAX_ENEMY_BULLETS; ++i) {
        EnemyBullet& b = enemy_bullets_[i];
        if (!b.active) continue;
        b.x += b.hspeed;
        b.y += b.vspeed;
        b.image_index += 0.25f;
        if (b.x < cam_x_ - 128.0f || b.x > cam_x_ + VIRTUAL_W + 128.0f ||
            b.y < cam_y_ - 128.0f || b.y > cam_y_ + VIRTUAL_H + 128.0f) {
            b.active = false;
            continue;
        }
        if (player_.alive && b.sprite_id >= 0) {
            CollBody bb = {b.x, b.y, 1.0f, 1.0f, b.sprite_id, int(b.image_index)};
            if (bodies_collide(assets_, pb, bb)) {
                // Non-aggressive SnifitBullet (rGuy1 S(0,2)): bounce Kid up (SnifitBullet.gml)
                if (current_room_id_ == 0 && b.sprite_id == spr_snifit_bullet_ &&
                    b.vspeed == 0.0f && b.hspeed > 0.0f && b.hspeed < 3.5f) {
                    b.hspeed = 0.0f;
                    b.vspeed = 2.5f;
                    b.angle = 270.0f;
                    player_.djump = true;
                    player_.vspeed = -8.5f;
                    player_.on_platform = false;
                    plat_play_sfx("tysonhitted");
                    continue;
                }
                kill_player();
                return;
            }
        }
    }
}

void GameEngine::step_instances() {
    bool has_snifit = false;
    for (size_t i = 0; i < instances_.size(); ++i) {
        if (instances_[i].exists && instances_[i].obj_type == OBJ_SNIFIT) {
            has_snifit = true;
            break;
        }
    }

    for (size_t i = 0; i < instances_.size(); ++i) {
        RuntimeInstance& inst = instances_[i];
        if (!inst.exists) continue;

        inst.xprevious = inst.x;
        inst.yprevious = inst.y;

        // Alarms
        for (int a = 0; a < 4; ++a) {
            if (inst.alarm[a] >= 0) {
                if (inst.alarm[a] == 0) {
                    inst.alarm[a] = -1;
                    if (inst.obj_type == OBJ_FIRST_ROOM_SPIKE) {
                        if (a == 0) {
                            inst.hspeed = 35.0f * inst.xscale;
                            inst.alarm[2] = 200; // 8*25
                        } else if (a == 2) {
                            inst.hspeed = -2.5f * inst.xscale;
                            inst.alarm[3] = 250; // 10*25
                        } else if (a == 3) {
                            inst.active = false;
                        }
                    } else if (inst.obj_type == OBJ_FIRST_ROOM_BARRIER) {
                        const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                        int fcnt = sa ? int(sa->info.frame_count) : 4;
                        if (a == 0) {
                            inst.image_speed = 0.0f;
                            inst.alarm[1] = 250 - int(std::ceil(float(fcnt) / 0.5f)) - 1;
                        } else if (a == 1) {
                            inst.image_speed = -0.5f;
                            inst.alarm[2] = int(inst.image_index / 0.5f);
                        } else if (a == 2) {
                            inst.image_index = 0.0f;
                            inst.image_speed = 0.0f;
                        }
                    } else if (inst.obj_type == OBJ_REAL_YOKU) {
                        const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                        int fcnt = sa ? int(sa->info.frame_count) : 4;
                        if (a == 1) {
                            inst.image_speed = -0.5f;
                            inst.alarm[2] = std::max(1, int(std::ceil(inst.image_index / 0.5f)));
                        } else if (a == 2) {
                            if (inst.image_speed > 0.0f) {
                                inst.image_index = float(fcnt - 1);
                                inst.flags |= FLAG_SOLID;
                            } else {
                                inst.image_index = 0.0f;
                                inst.flags &= ~FLAG_SOLID;
                            }
                            inst.image_speed = 0.0f;
                        }
                    } else if (inst.obj_type == OBJ_REAL_YOKU_CONTROLLER && a == 0) {
                        static const char* seq1 = "012345";
                        static const char* seq2 = "31302945";
                        const char* seq = inst.sub_state ? seq2 : seq1;
                        int len = int(std::strlen(seq));
                        inst.timer = (inst.timer % len) + 1;
                        int blok = seq[inst.timer - 1] - '0';
                        for (size_t k = 0; k < instances_.size(); ++k) {
                            RuntimeInstance& yk = instances_[k];
                            if (!yk.exists || yk.obj_type != OBJ_REAL_YOKU) continue;
                            if (blok == 9 ? (yk.param_i == 2 || yk.param_i == 3) : (yk.param_i == blok)) {
                                fire_user0(yk);
                            }
                        }
                        inst.alarm[0] = 100;
                    } else if (inst.obj_type == OBJ_REVEALING_SPIKES_UP && a == 0) {
                        inst.vspeed = 4.0f;
                    } else if (inst.obj_type == OBJ_TRIGGER && a == 0) {
                        inst.active = false;
                        RuntimeInstance* tgt = find_instance_by_hex_mut(inst.trigger_target_hex);
                        if (tgt) tgt->active = false;
                    }
                } else {
                    --inst.alarm[a];
                }
            }
        }

        // Save point cooldown
        if (inst.save_timer > 0) --inst.save_timer;

        // FallingSpike10frame / FallingSpike / FallingSpike10frameUp shake & drop
        if (inst.obj_type == OBJ_FALLING_SPIKE_10FRAME && (inst.active || inst.timer > 0)) {
            if (inst.timer < 10) {
                float off = (inst.timer % 2 == 0) ? -1.0f : 1.0f;
                inst.x = inst.xstart + off;
                inst.y = inst.ystart + off;
            } else if (inst.timer == 10) {
                inst.x = inst.xstart;
                inst.y = inst.ystart;
                inst.vspeed = 10.0f;
            }
            ++inst.timer;
        } else if (inst.obj_type == OBJ_FALLING_SPIKE && (inst.active || inst.timer > 0)) {
            if (inst.timer < 4) {
                float off = (inst.timer % 2 == 0) ? -1.0f : 1.0f;
                inst.x = inst.xstart + off;
                inst.y = inst.ystart + off;
            } else if (inst.timer == 4) {
                inst.x = inst.xstart;
                inst.y = inst.ystart;
                inst.vspeed = 10.0f;
            }
            ++inst.timer;
        } else if (inst.obj_type == OBJ_FALLING_SPIKE_10FRAME_UP && (inst.active || inst.timer > 0)) {
            if (inst.timer < 10) {
                float off = (inst.timer % 2 == 0) ? -1.0f : 1.0f;
                inst.x = inst.xstart + off;
                inst.y = inst.ystart + off;
            } else if (inst.timer == 10) {
                inst.x = inst.xstart;
                inst.y = inst.ystart;
                inst.vspeed = -(inst.warp_y > 0.0f ? inst.warp_y : 10.0f);
            }
            ++inst.timer;
        }

        // movingPlatform / LongForm bounces off solid blocks
        if ((inst.obj_type == OBJ_MOVING_PLATFORM || inst.obj_type == OBJ_LONG_FORM) &&
            (inst.hspeed != 0.0f || inst.vspeed != 0.0f)) {
            int psid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (psid >= 0) {
                if (inst.hspeed != 0.0f) {
                    CollBody pb_next = {inst.x + inst.hspeed, inst.y, inst.xscale, inst.yscale, psid, 0};
                    for (size_t j = 0; j < instances_.size(); ++j) {
                        const RuntimeInstance& b = instances_[j];
                        bool is_fort_blocker = (current_room_id_ == 16 && inst.obj_type == OBJ_LONG_FORM &&
                                                b.obj_type == OBJ_FALLING_FORT && !b.active && b.y >= 1600.0f);
                        if (!b.exists || (!(b.flags & FLAG_SOLID) && !is_fort_blocker) || b.sprite_id < 0 || j == i) continue;
                        CollBody bb = {b.x, b.y, b.xscale, b.yscale, (b.mask_id >= 0) ? b.mask_id : b.sprite_id, 0};
                        if (bodies_collide(assets_, pb_next, bb)) {
                            inst.hspeed = -inst.hspeed;
                            break;
                        }
                    }
                }
                if (inst.vspeed != 0.0f) {
                    CollBody pb_next = {inst.x, inst.y + inst.vspeed, inst.xscale, inst.yscale, psid, 0};
                    for (size_t j = 0; j < instances_.size(); ++j) {
                        const RuntimeInstance& b = instances_[j];
                        if (!b.exists || !(b.flags & FLAG_SOLID) || b.sprite_id < 0 || j == i) continue;
                        CollBody bb = {b.x, b.y, b.xscale, b.yscale, (b.mask_id >= 0) ? b.mask_id : b.sprite_id, 0};
                        if (bodies_collide(assets_, pb_next, bb)) {
                            inst.vspeed = -inst.vspeed;
                            break;
                        }
                    }
                }
            }
        }

        // Non-solid moving platforms (movingPlatform / GuyPlatform / KumoPlatform) carry Kid
        if ((inst.flags & FLAG_PLATFORM) && !(inst.flags & FLAG_SOLID) &&
            (inst.hspeed != 0.0f || inst.vspeed < 0.0f) &&
            player_.alive && player_.on_platform) {
            int psid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (psid >= 0) {
                CollBody kb = {player_.x, player_.y + 2.0f, 1.0f, 1.0f, player_.mask_id, 0};
                CollBody mb = {inst.x, inst.y, inst.xscale, inst.yscale, psid, 0};
                if (bodies_collide(assets_, kb, mb)) {
                    if (inst.hspeed != 0.0f && place_free(player_.x + inst.hspeed, player_.y)) {
                        player_.x += inst.hspeed;
                    }
                    if (inst.vspeed < 0.0f && place_free(player_.x, player_.y + inst.vspeed)) {
                        player_.y += inst.vspeed;
                    }
                }
            }
        }

        // Integrate velocity
        inst.x += inst.hspeed;
        inst.y += inst.vspeed;

        // Cart (Cart.gml) in rGuyRoad (room 9)
        if (current_room_id_ == 9 && inst.hex_id == 0x00324725u && inst.active) {
            // Keep Cart synced with Kid at the exits of the 3 walljump gauntlets (Sec8400, Pit1, Pit2)
            bool wait_gate = (inst.x >= 8840.0f && inst.x < 8900.0f && player_.x < 8830.0f) ||
                             (inst.x >= 13000.0f && inst.x < 13060.0f && player_.x < 12990.0f) ||
                             (inst.x >= 14980.0f && inst.x < 15040.0f && player_.x < 14970.0f);
            if (wait_gate) {
                inst.x -= inst.hspeed;
            }
            static const float kCartSpeedupX[20] = {
                15072.0f, 15232.0f, 15392.0f, 15648.0f, 15904.0f,
                16064.0f, 16160.0f, 16256.0f, 16352.0f, 16544.0f,
                16768.0f, 16864.0f, 17024.0f, 17216.0f, 17856.0f,
                18688.0f, 18848.0f, 19200.0f, 19456.0f, 20096.0f
            };
            while (inst.sub_state < 20 && inst.x >= kCartSpeedupX[inst.sub_state]) {
                inst.hspeed += 1.0f;
                ++inst.sub_state;
            }
            if (inst.image_index >= 2.0f) inst.image_index = 0.0f;
            if (player_.alive && player_.on_platform) {
                int psid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
                if (psid >= 0) {
                    CollBody kb = {player_.x, player_.y + 2.0f, 1.0f, 1.0f, player_.mask_id, 0};
                    CollBody mb = {inst.x, inst.y, inst.xscale, inst.yscale, psid, 0};
                    if (bodies_collide(assets_, kb, mb)) {
                        player_.carted = true;
                        if (inst.hspeed > 5.0f) {
                            if (player_.x < inst.x + 34.0f) player_.x = inst.x + 34.0f;
                            if (player_.x > inst.x + 76.0f) player_.x = inst.x + 76.0f;
                        }
                    }
                }
            }
            if (inst.x >= 22624.0f) {
                inst.x = 22624.0f;
                inst.hspeed = 0.0f;
                inst.active = false;
                inst.image_speed = 0.0f;
                inst.flags &= ~FLAG_PLATFORM;
                plat_play_sfx("metal2short");
                player_.carted = false;
                if (player_.alive && std::fabs(player_.x - 22677.0f) < 120.0f && player_.y >= 420.0f) {
                    player_.x = 22640.0f;
                    player_.y = 432.0f;
                    player_.hspeed = 15.0f;
                    player_.vspeed = -10.0f;
                    player_.djump = true;
                }
            }
        }

        // FireChalice (FireChalice.gml) in rGuyFortress1 (room 14): falls on trigger, shatters at floor & lights Fire*
        if (current_room_id_ == 14 && inst.obj_type == OBJ_FIRE_CHALICE) {
            if (inst.active && inst.vspeed == 0.0f) inst.vspeed = 6.25f;
            if (inst.y >= 480.0f || (player_.alive && player_.x > 800.0f)) {
                plat_play_sfx("shatter");
                for (size_t j = 0; j < instances_.size(); ++j) {
                    RuntimeInstance& f = instances_[j];
                    if (!f.exists || f.sub_state != 99 || f.active) continue;
                    if (f.y >= 440.0f && f.y <= 490.0f && f.x <= 768.0f) {
                        f.active = true;
                        f.flags |= FLAG_VISIBLE;
                        f.sub_state = 98; // igniting (sprFireMarker frames 0..7)
                        f.timer = 20;     // 20 frames before flame becomes lethal
                    }
                }
                inst.exists = false;
            }
        }
        if (current_room_id_ == 14 && inst.sub_state == 98 && inst.timer > 0) {
            if (--inst.timer == 0) {
                inst.flags |= FLAG_KILLER;
                inst.sub_state = 99;
                if (inst.hex_id == 0x00247484u || inst.hex_id == 0x000B48CEu || inst.hex_id == 0x001EB605u ||
                    inst.hex_id == 0x00121E7Eu || inst.hex_id == 0x003EF8EFu || inst.hex_id == 0x000AA3E8u ||
                    inst.hex_id == 0x0018AA6Bu || inst.hex_id == 0x000C1FBFu) {
                    inst.timer = 40; // FireOnce burns out cleanly
                }
            }
        } else if (current_room_id_ == 14 && inst.sub_state == 99 && inst.timer > 0) {
            if (--inst.timer == 0) inst.exists = false;
        }
        // FireSometimesPermanent cycle in rGuyLabyrinth (15) & rGuyFortress2 (16)
        if ((current_room_id_ == 15 || current_room_id_ == 16) && inst.sub_state == 97) {
            int phase = inst.timer % 60;
            if (phase >= 17 && phase < 43) {
                inst.flags |= (FLAG_KILLER | FLAG_VISIBLE);
            } else {
                inst.flags &= ~FLAG_KILLER;
            }
            ++inst.timer;
        }
        // ArkaPlatform (0x002B0422) + ArkaBall (0x002AD6C7) in rGuyFortress2 S(2,0)
        if (current_room_id_ == 16 && inst.hex_id == 0x002B0422u) {
            bool act = (player_.alive && player_.x > 1728.0f && player_.x < 2336.0f && player_.y > 200.0f);
            inst.active = act;
            if (act) {
                float px = player_.x;
                if (px < 1776.0f) px = 1776.0f;
                if (px > 2288.0f) px = 2288.0f;
                inst.x = px;
            }
        }
        if (current_room_id_ == 16 && inst.hex_id == 0x002AD6C7u) {
            const RuntimeInstance* plat = nullptr;
            for (size_t pi = 0; pi < instances_.size(); ++pi) {
                if (instances_[pi].exists && instances_[pi].hex_id == 0x002B0422u) {
                    plat = &instances_[pi];
                    break;
                }
            }
            if (plat && plat->active && inst.hspeed == 0.0f && inst.vspeed == 0.0f) {
                inst.hspeed = 2.65f;
                inst.vspeed = -2.65f;
            }
            if (inst.hspeed != 0.0f || inst.vspeed != 0.0f) {
                if (inst.x < 1740.0f) { inst.x = 1740.0f; inst.hspeed = std::fabs(inst.hspeed); }
                if (inst.x > 2324.0f) { inst.x = 2324.0f; inst.hspeed = -std::fabs(inst.hspeed); }
                if (inst.y < 44.0f) { inst.y = 44.0f; inst.vspeed = std::fabs(inst.vspeed); }
                if (inst.y > 500.0f) { inst.y = 500.0f; inst.vspeed = -std::fabs(inst.vspeed); }
                if (plat && inst.vspeed > 0.0f &&
                    std::fabs(inst.x - plat->x) < 52.0f && std::fabs(inst.y - plat->y) < 22.0f) {
                    float spd = std::sqrt(inst.hspeed * inst.hspeed + inst.vspeed * inst.vspeed);
                    if (spd < 3.75f) spd = 3.75f;
                    if (spd > 8.0f) spd = 8.0f;
                    float dx = (inst.x - plat->x) / 52.0f;
                    if (dx < -0.85f) dx = -0.85f;
                    if (dx > 0.85f) dx = 0.85f;
                    inst.hspeed = dx * spd;
                    inst.vspeed = -std::sqrt(std::max(1.0f, spd * spd - inst.hspeed * inst.hspeed));
                    plat_play_sfx("hit");
                }
                bool right_blocked = false;
                bool hit_one = false;
                for (size_t bi = 0; bi < instances_.size(); ++bi) {
                    RuntimeInstance& b = instances_[bi];
                    if (!b.exists || !(b.flags & FLAG_SOLID)) continue;
                    if (b.x < 1720.0f || b.x > 2336.0f || b.y < 90.0f || b.y > 300.0f) continue;
                    float bw = 64.0f;
                    float bh = 32.0f;
                    if (!hit_one && inst.x + 12.0f > b.x && inst.x - 12.0f < b.x + bw &&
                        inst.y + 12.0f > b.y && inst.y - 12.0f < b.y + bh) {
                        b.exists = false;
                        b.flags &= ~FLAG_SOLID;
                        float cy = b.y + bh * 0.5f;
                        if (std::fabs(inst.y - cy) <= bh * 0.5f) inst.hspeed = -inst.hspeed;
                        else inst.vspeed = -inst.vspeed;
                        plat_play_sfx("break");
                        hit_one = true;
                        continue;
                    }
                    if (b.x >= 2230.0f && b.x <= 2335.0f) right_blocked = true;
                }
                if (!right_blocked) inst.sub_state = 1;
            }
        }
        // VicViper + GradiusBoss (rGuyFortress2 S(3,0))
        if (current_room_id_ == 16 && inst.hex_id == 0x00066F3Cu) {
            if (inst.sub_state == 0 && player_.alive &&
                std::fabs(player_.x - inst.x) < 48.0f && std::fabs(player_.y - inst.y) < 40.0f) {
                inst.active = true;
                inst.sub_state = 1;
                inst.timer = 0;
                for (size_t gi = 0; gi < instances_.size(); ++gi) {
                    if (instances_[gi].exists && instances_[gi].hex_id == 0x0002F84Du) {
                        instances_[gi].active = true;
                        instances_[gi].hp = 10;
                        instances_[gi].x = 3240.0f;
                        instances_[gi].y = 312.0f;
                        instances_[gi].hspeed = -3.0f;
                        instances_[gi].timer = 0;
                    }
                }
            } else if (inst.sub_state == 1 && player_.alive) {
                float dx = ((buttons_ & BTN_RIGHT) ? 4.0f : 0.0f) - ((buttons_ & BTN_LEFT) ? 4.0f : 0.0f);
                float dy = ((buttons_ & BTN_DOWN) ? 4.0f : 0.0f) - ((buttons_ & BTN_UP) ? 4.0f : 0.0f);
                inst.x += dx;
                inst.y += dy;
                if (inst.x < 2456.0f) inst.x = 2456.0f;
                if (inst.x > 3120.0f) inst.x = 3120.0f;
                if (inst.y < 56.0f) inst.y = 56.0f;
                if (inst.y > 496.0f) inst.y = 496.0f;
                player_.x = inst.x;
                player_.y = inst.y;
                player_.hspeed = 0.0f;
                player_.vspeed = 0.0f;
                player_.xscale = 1.0f;
                player_.djump = true;
            } else if (inst.sub_state == 2) {
                float dx = inst.xstart - inst.x;
                float dy = inst.ystart - inst.y;
                if (std::fabs(dx) > 2.0f) inst.x += (dx > 0.0f ? 2.0f : -2.0f); else inst.x = inst.xstart;
                if (std::fabs(dy) > 2.0f) inst.y += (dy > 0.0f ? 2.0f : -2.0f); else inst.y = inst.ystart;
            }
        }
        if (current_room_id_ == 16 && inst.hex_id == 0x0002F84Du && inst.active) {
            if (inst.x <= 2960.0f) {
                inst.x = 2960.0f;
                inst.hspeed = 0.0f;
            }
            ++inst.timer;
        }

        // Lonk (rZelda): patrol x=140..658 and sword-swing kill window
        if (current_room_id_ == 2 && inst.hex_id == 0x0009E10Eu) {
            if (inst.x > 658.0f) inst.hspeed = -std::fabs(inst.hspeed);
            if (inst.x < 140.0f) inst.hspeed = std::fabs(inst.hspeed);
            inst.xscale = (inst.hspeed >= 0.0f) ? 5.0f : -5.0f;
            if (inst.timer > 0) {
                --inst.timer;
                if (player_.alive && std::fabs(player_.x - inst.x) < 42.0f &&
                    std::fabs(player_.y - (inst.y + 40.0f)) < 48.0f) {
                    kill_player();
                }
            }
        }

        // MoonSmall (rGraveyard 0x00160B1A): falls at vspeed=6 when triggered, smashing floor to rMechaBirdoBoss
        if (current_room_id_ == 4 && inst.hex_id == 0x00160B1Au) {
            if (inst.active && inst.vspeed == 0.0f) {
                inst.vspeed = 6.0f;
                inst.flags |= FLAG_KILLER;
            }
            if (inst.vspeed > 0.0f) {
                for (size_t j = 0; j < instances_.size(); ++j) {
                    RuntimeInstance& b = instances_[j];
                    if (!b.exists || b.obj_type != OBJ_BLOCK_TRAP_DESTRUCTIBLE) continue;
                    if (b.y < inst.y + 64.0f) destroy_instance(b);
                }
                if (inst.y > 1280.0f) inst.exists = false;
            }
        }

        // PillarMove (rGraveyard 0x002E36B5): slides left 88px (from xstart+96 to xstart+8 via origin_x=-96) when active
        if (current_room_id_ == 4 && inst.hex_id == 0x002E36B5u && inst.active) {
            if (inst.timer < 20) ++inst.timer;
            float f = float(inst.timer) * 0.05f;
            if (f > 1.0f) f = 1.0f;
            inst.x = inst.xstart - 88.0f * (f * f);
        }

        if (current_room_id_ == 6 && inst.hex_id == 0x001635D7u && inst.timer > 0) {
            --inst.timer;
        }
        if (current_room_id_ == 6 &&
            (inst.hex_id == 0x0029A89Eu || inst.hex_id == 0x00397BDAu || inst.hex_id == 0x002F6E86u ||
             inst.hex_id == 0x00199D4Cu || inst.hex_id == 0x0003D513u || inst.hex_id == 0x0008AD80u ||
             inst.hex_id == 0x00206875u || inst.hex_id == 0x001205C6u || inst.hex_id == 0x003A6008u)) {
            // couchTrap (couchTrap.gml): launches Kid upward (vspeed=-30, djump=1) on touch
            if (!inst.active && player_.alive && inst.sprite_id >= 0) {
                CollBody kb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
                CollBody cb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
                if (bodies_collide(assets_, kb, cb)) {
                    inst.active = true;
                    inst.image_speed = 0.6f;
                    player_.vspeed = -30.0f;
                    player_.djump = true;
                    plat_play_sfx("tysonhitted");
                }
            } else if (inst.active && inst.image_speed > 0.0f) {
                const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                int fcnt = sa ? int(sa->info.frame_count) : 1;
                if (inst.image_index >= float(std::max(0, fcnt - 1))) {
                    inst.image_index = float(std::max(0, fcnt - 1));
                    inst.image_speed = 0.0f;
                }
            }
        }

        // rFactoryOutskirts RyuButton / Ryu / FactoryCeiling puzzle
        if (current_room_id_ == 6 && inst.hex_id == 0x000329D5u && inst.timer > 0) {
            --inst.timer;
        }
        if (current_room_id_ == 6 && inst.hex_id == 0x000369CCu) {
            const RuntimeInstance* ryu_btn = find_instance_by_hex(0x000329D5u);
            bool wind_on = (!ryu_btn || ryu_btn->sub_state == 0);
            if (inst.sub_state == 1 && wind_on) {
                inst.sub_state = 2;
                inst.flags |= FLAG_VISIBLE;
                inst.vspeed = -2.0f;
            }
            if (inst.sub_state == 2) {
                inst.vspeed -= 0.5f;
                if (inst.vspeed < -10.0f) inst.vspeed = -10.0f;
                if (inst.y <= 640.0f) {
                    for (size_t j = 0; j < instances_.size(); ++j) {
                        RuntimeInstance& ceil = instances_[j];
                        if (ceil.exists && ceil.hex_id == 0x0027E842u && (ceil.flags & FLAG_SOLID)) {
                            ceil.flags &= uint16_t(~FLAG_SOLID);
                            ceil.vspeed = inst.vspeed;
                            break;
                        }
                    }
                    inst.sub_state = 3;
                }
            }
            if (inst.sub_state == 3 && inst.y < 420.0f) {
                inst.exists = false;
                inst.vspeed = 0.0f;
            }
        }
        if (current_room_id_ == 6 && inst.hex_id == 0x0027E842u && inst.vspeed < 0.0f && inst.y < 420.0f) {
            inst.exists = false;
            inst.vspeed = 0.0f;
        }

        // FirstRoomSpike stops on FirstRoomSpikeWall
        if (inst.obj_type == OBJ_FIRST_ROOM_SPIKE && inst.hspeed != 0.0f) {
            CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
            for (size_t j = 0; j < instances_.size(); ++j) {
                const RuntimeInstance& w = instances_[j];
                if (!w.exists || w.obj_type != OBJ_FIRST_ROOM_SPIKE_WALL) continue;
                CollBody wb = {w.x, w.y, w.xscale, w.yscale, w.sprite_id, 0};
                if (bodies_collide(assets_, sb, wb)) {
                    inst.x = inst.xprevious;
                    inst.hspeed = 0.0f;
                    if (!inst.active) inst.x = inst.xstart;
                    break;
                }
            }
        }

        // GuyPlatform wraps vertically between 1240 and 1792
        if (inst.obj_type == OBJ_GUY_PLATFORM) {
            if (inst.vspeed > 0.0f && inst.y > 1792.0f) inst.y = 1240.0f;
            if (inst.vspeed < 0.0f && inst.y < 1240.0f) inst.y = 1792.0f;
        }

        // SpikeTrap crusher-elevator (SpikeTrap.gml: slam down at vspeed=36, wait 250f, rise at vspeed=-1)
        if (inst.obj_type == OBJ_SPIKE_TRAP) {
            if (inst.alarm[0] > 0) {
                if (--inst.alarm[0] == 0) {
                    inst.vspeed = -1.0f;
                }
            }
            if (inst.y > 860.0f) {
                inst.vspeed = 0.0f;
                inst.y = 860.0f;
                inst.alarm[0] = 250;
            }
            if (inst.y < inst.ystart) {
                inst.vspeed = 0.0f;
                inst.y = inst.ystart;
            }
            if (inst.vspeed > 0.0f) inst.flags |= FLAG_KILLER;
            else inst.flags &= ~FLAG_KILLER;
        }

        // KumoPlatform returns to ystart when inactive and stops on KumoStopper
        if (inst.obj_type == OBJ_KUMO_PLATFORM) {
            if (!inst.active) {
                float diff_y = inst.y - inst.ystart;
                if (diff_y > 0.5f) inst.vspeed = -1.0f;
                else if (diff_y < -0.5f) inst.vspeed = 1.0f;
                else { inst.vspeed = 0.0f; inst.y = inst.ystart; }
            }
            CollBody kb = {inst.x, inst.y, inst.xscale, inst.yscale, (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id, 0};
            for (size_t j = 0; j < instances_.size(); ++j) {
                const RuntimeInstance& st = instances_[j];
                if (!st.exists || st.obj_type != OBJ_KUMO_STOPPER) continue;
                int ssid = (st.mask_id >= 0) ? st.mask_id : st.sprite_id;
                if (ssid < 0) continue;
                CollBody sb = {st.x, st.y, st.xscale, st.yscale, ssid, 0};
                if (bodies_collide(assets_, kb, sb)) {
                    inst.hspeed = 0.0f;
                    inst.vspeed = 0.0f;
                    break;
                }
            }
        }

        // RealYokuController sequel switch on player overlap
        if (inst.obj_type == OBJ_REAL_YOKU_CONTROLLER && player_.alive && inst.timer == 5 && !inst.sub_state) {
            int csid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (csid >= 0) {
                CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
                CollBody cb = {inst.x, inst.y, inst.xscale, inst.yscale, csid, 0};
                if (bodies_collide(assets_, pb, cb)) {
                    inst.sub_state = 1;
                    inst.timer = 0;
                }
            }
        }

        // SnifitCannon fires SnifitBullet when inside camera view and Snifit exists
        if (inst.obj_type == OBJ_SNIFIT_CANNON && has_snifit) {
            bool in_view = (inst.x >= cam_x_ && inst.x <= cam_x_ + VIRTUAL_W &&
                            inst.y >= cam_y_ && inst.y <= cam_y_ + VIRTUAL_H);
            if (in_view) {
                bool rotato = (inst.param_i & 1) != 0;
                bool lase = (inst.param_i & 2) != 0;
                if (!lase) {
                    if (++inst.timer > (rotato ? 60 : 100)) {
                        inst.timer = 0;
                        float ang_deg = inst.angle;
                        if (rotato) {
                            ang_deg = std::atan2(-(player_.y - inst.y), player_.x - inst.x) * 180.0f / 3.14159265f;
                            inst.angle = ang_deg;
                        }
                        float rad = ang_deg * 3.14159265f / 180.0f;
                        float spd = (20.0f + (rotato ? 20.0f : 0.0f)) / 8.0f;
                        for (int bi = 0; bi < MAX_ENEMY_BULLETS; ++bi) {
                            if (!enemy_bullets_[bi].active) {
                                enemy_bullets_[bi].active = true;
                                enemy_bullets_[bi].x = inst.x;
                                enemy_bullets_[bi].y = inst.y;
                                enemy_bullets_[bi].hspeed = std::cos(rad) * spd;
                                enemy_bullets_[bi].vspeed = -std::sin(rad) * spd;
                                enemy_bullets_[bi].angle = ang_deg;
                                enemy_bullets_[bi].sprite_id = spr_snifit_bullet_;
                                enemy_bullets_[bi].image_index = 0.0f;
                                break;
                            }
                        }
                    }
                }
            }
        }

        // Boss #1: Mike Tyson (rGuy1)
        if (inst.obj_type == OBJ_TYSON) {
            auto spawn_eb = [&](float ex, float ey, float vx, float vy, int sid) {
                if (sid < 0) return;
                for (int bi = 0; bi < MAX_ENEMY_BULLETS; ++bi) {
                    if (!enemy_bullets_[bi].active) {
                        enemy_bullets_[bi].active = true;
                        enemy_bullets_[bi].x = ex;
                        enemy_bullets_[bi].y = ey;
                        enemy_bullets_[bi].hspeed = vx;
                        enemy_bullets_[bi].vspeed = vy;
                        enemy_bullets_[bi].angle = 0.0f;
                        enemy_bullets_[bi].sprite_id = sid;
                        enemy_bullets_[bi].image_index = 0.0f;
                        break;
                    }
                }
            };
            bool in_arena = (player_.x >= 3200.0f && player_.x < 4000.0f && player_.y < 608.0f);
            if (in_arena && player_.x >= 3248.0f) {
                for (size_t dk = 0; dk < instances_.size(); ++dk) {
                    RuntimeInstance& d = instances_[dk];
                    if (d.exists && d.obj_type == OBJ_TYSON_DOOR && d.x < 3500.0f) {
                        d.flags |= FLAG_SOLID | FLAG_VISIBLE;
                    }
                }
            }
            if (inst.sub_state == 0 && (inst.active || in_arena)) {
                inst.flags |= FLAG_VISIBLE;
                if (++inst.timer >= 60 || (pressed_ & BTN_SKIP)) {
                    inst.sub_state = 1;
                    inst.timer = 0;
                    inst.y = inst.ystart;
                    if (spr_tyson_walk_ >= 0) inst.sprite_id = spr_tyson_walk_;
                }
            } else if (inst.sub_state == 2) {
                // Hitstun recoil
                inst.hspeed = 0.0f;
                if (inst.timer < 10) {
                    inst.vspeed = 0.0f;
                } else if (inst.timer < 15) {
                    if (spr_tyson_fall_ >= 0) inst.sprite_id = spr_tyson_fall_;
                    inst.vspeed = -6.0f;
                } else if (inst.timer < 20) {
                    inst.vspeed = 6.0f;
                } else {
                    inst.y = inst.ystart;
                    inst.vspeed = 0.0f;
                    inst.sub_state = 1;
                    inst.timer = 470;
                }
                ++inst.timer;
            } else if (inst.sub_state == 3) {
                // Phase KO / Defeat
                if (inst.timer < 60) {
                    inst.vspeed = 4.0f;
                    inst.hspeed = (inst.xscale >= 0.0f ? 2.0f : -2.0f);
                } else if (inst.phase < 2) {
                    inst.phase += 1;
                    inst.hp = 5;
                    inst.x = 3584.0f;
                    inst.y = inst.ystart;
                    inst.hspeed = 0.0f;
                    inst.vspeed = 0.0f;
                    inst.sub_state = 1;
                    inst.timer = 0;
                    if (spr_tyson_getup_ >= 0) inst.sprite_id = spr_tyson_getup_;
                } else {
                    // Victory!
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        if (instances_[k].obj_type == OBJ_TYSON_DOOR || instances_[k].obj_type == OBJ_TYSON_REFEREE) {
                            instances_[k].exists = false;
                        }
                    }
                    inst.exists = false;
                    on_boss_defeated(ORB_TYSON, "TYSON DEFEATED!", -1, false, 0.0f, 0.0f);
                    if (room_changed_) return;
                }
                ++inst.timer;
            } else if (inst.sub_state == 1 && !player_.alive) {
                inst.hspeed = 0.0f;
                inst.vspeed = 0.0f;
            } else if (inst.sub_state == 1 && player_.alive) {
                int punch = 0;
                int punchtimer = 0;
                int t = inst.timer;
                if (t >= 100 && t < 120) { punch = 1; punchtimer = t - 100; }
                else if (t >= 200 && t < 220) { punch = 1; punchtimer = t - 200; }
                else if (t >= 300 && t < 320) { punch = (inst.phase < 2) ? 1 : 2; punchtimer = t - 300; }
                else if (t >= 350 && t < 380) { punch = 2; punchtimer = t - 350; }
                else if (t >= 450 && t < 510) { punch = 3; punchtimer = t - 450; }
                else if (t >= 510) { inst.timer = -5; }
                ++inst.timer;

                inst.vulnerable = false;
                float pdir = (player_.x >= inst.x) ? 1.0f : -1.0f;
                float bspd = float(inst.phase);
                if (punch == 0) {
                    if (spr_tyson_walk_ >= 0) inst.sprite_id = spr_tyson_walk_;
                    inst.image_speed = 0.1f;
                    inst.hspeed = bspd * pdir;
                    inst.vspeed = 0.0f;
                    inst.y = inst.ystart;
                } else if (punch == 1) {
                    if (spr_tyson_punch_ >= 0) inst.sprite_id = spr_tyson_punch_;
                    inst.image_speed = 0.0f;
                    inst.image_index = (punchtimer >= 10) ? 1.0f : 0.0f;
                    inst.hspeed = (bspd + 5.0f) * pdir;
                    inst.vspeed = (punchtimer >= 10) ? -7.0f : 7.0f;
                    if (punchtimer >= 10 && std::fabs(player_.x - inst.x) < 42.0f && std::fabs(player_.y - (inst.y + 225.0f)) < 48.0f) {
                        kill_player();
                    }
                } else if (punch == 2) {
                    if (spr_tyson_punch_ >= 0) inst.sprite_id = spr_tyson_punch_;
                    inst.image_speed = 0.0f;
                    inst.image_index = (punchtimer < 10) ? 0.0f : 2.0f;
                    inst.hspeed = bspd * pdir;
                    inst.vspeed = 0.0f;
                    if (punchtimer == 17 || punchtimer == 27) {
                        for (size_t k = 0; k < instances_.size(); ++k) {
                            RuntimeInstance& br = instances_[k];
                            if (br.exists && br.obj_type == OBJ_TYSON_BRICK && std::fabs(br.x - inst.x) < 64.0f) {
                                br.exists = false;
                                break;
                            }
                        }
                    }
                } else if (punch == 3) {
                    if (spr_tyson_fireball_ >= 0) inst.sprite_id = spr_tyson_fireball_;
                    inst.image_speed = 0.0f;
                    inst.vulnerable = true;
                    inst.hspeed = 0.0f;
                    inst.vspeed = 0.0f;
                    if (punchtimer == 10) {
                        int fsid = (spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_;
                        for (int fi = -1; fi <= 1; ++fi) {
                            float ang = std::atan2(player_.y - (inst.y + 120.0f), player_.x - inst.x) + float(fi) * 0.22f;
                            spawn_eb(inst.x, inst.y + 120.0f, std::cos(ang) * 4.5f, std::sin(ang) * 4.5f, fsid);
                        }
                    }
                }
                if (inst.x < 3264.0f) inst.x = 3264.0f;
                if (inst.x > 3936.0f) inst.x = 3936.0f;
                if (punch != 2) inst.xscale = 6.0f * pdir;
            }
        }

        // Boss #2: Dracula (rDraculaBoss)
        if (inst.obj_type == OBJ_DRACULA_INTRO) {
            auto spawn_eb = [&](float ex, float ey, float vx, float vy, int sid) {
                if (sid < 0) return;
                for (int bi = 0; bi < MAX_ENEMY_BULLETS; ++bi) {
                    if (!enemy_bullets_[bi].active) {
                        enemy_bullets_[bi].active = true;
                        enemy_bullets_[bi].x = ex;
                        enemy_bullets_[bi].y = ey;
                        enemy_bullets_[bi].hspeed = vx;
                        enemy_bullets_[bi].vspeed = vy;
                        enemy_bullets_[bi].angle = 0.0f;
                        enemy_bullets_[bi].sprite_id = sid;
                        enemy_bullets_[bi].image_index = 0.0f;
                        break;
                    }
                }
            };
            if (inst.sub_state == 0) {
                if (++inst.timer >= 50 || (pressed_ & BTN_SKIP)) {
                    inst.sub_state = 1;
                    inst.timer = 90;
                    if (spr_dracula_ >= 0) inst.sprite_id = spr_dracula_;
                    inst.xscale = 3.0f;
                    inst.yscale = 3.0f;
                    inst.y = 543.0f;
                    inst.image_speed = 0.0f;
                    inst.image_index = 0.0f;
                }
            } else if (inst.sub_state == 1 && player_.alive) {
                static const float drac_cols[7] = {112.0f, 208.0f, 304.0f, 400.0f, 496.0f, 592.0f, 688.0f};
                if (inst.timer == 100) {
                    inst.x = drac_cols[next_rng() % 7];
                    inst.xscale = (player_.x < inst.x) ? -3.0f : 3.0f;
                    inst.flags |= FLAG_VISIBLE;
                    inst.vulnerable = true;
                } else if (inst.timer == 145) {
                    inst.image_speed = 0.2f;
                } else if (inst.timer == 175) {
                    inst.image_speed = 0.0f;
                    float dir = (inst.xscale >= 0.0f) ? 1.0f : -1.0f;
                    uint32_t choice = next_rng() % 3;
                    if (choice == 0) {
                        // Horizontal apple volley (DracHorizApple)
                        spawn_eb(inst.x, inst.y - 10.0f,  3.75f * dir, 0.0f, spr_cherry_);
                        spawn_eb(inst.x, inst.y - 42.0f,  3.75f * dir, 0.0f, spr_cherry_);
                        spawn_eb(inst.x, inst.y - 110.0f, 5.0f * dir,  0.0f, spr_cherry_);
                        spawn_eb(inst.x, inst.y - 142.0f, 5.0f * dir,  0.0f, spr_cherry_);
                        spawn_eb(inst.x, inst.y - 200.0f, 6.25f * dir, 0.0f, spr_cherry_);
                    } else if (choice == 1) {
                        // Falling fireball rain across arena columns
                        int fsid = (spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_;
                        for (int c = 0; c < 7; ++c) {
                            spawn_eb(drac_cols[c], 16.0f, 0.0f, 4.5f, fsid);
                        }
                    } else {
                        // Aimed 3-way apple fan toward Kid
                        float base = std::atan2(player_.y - (inst.y - 115.0f), player_.x - inst.x);
                        for (int fi = -1; fi <= 1; ++fi) {
                            float a = base + float(fi) * 0.25f;
                            spawn_eb(inst.x, inst.y - 115.0f, std::cos(a) * 5.0f, std::sin(a) * 5.0f, spr_cherry_);
                        }
                    }
                } else if (inst.timer >= 260) {
                    inst.flags &= ~FLAG_VISIBLE;
                    inst.vulnerable = false;
                    inst.image_index = 0.0f;
                    inst.timer = 40;
                }
                ++inst.timer;
            }
        }

        // Shared enemy bullet spawner for bosses #3-#6
        auto spawn_boss_eb = [&](float ex, float ey, float vx, float vy, int sid) {
            if (sid < 0) return;
            for (int bi = 0; bi < MAX_ENEMY_BULLETS; ++bi) {
                if (!enemy_bullets_[bi].active) {
                    enemy_bullets_[bi].active = true;
                    enemy_bullets_[bi].x = ex;
                    enemy_bullets_[bi].y = ey;
                    enemy_bullets_[bi].hspeed = vx;
                    enemy_bullets_[bi].vspeed = vy;
                    enemy_bullets_[bi].angle = 0.0f;
                    enemy_bullets_[bi].sprite_id = sid;
                    enemy_bullets_[bi].image_index = 0.0f;
                    break;
                }
            }
        };

        // Boss #3: Mecha Birdo (rMechaBirdoBoss)
        if (inst.obj_type == OBJ_MECHA_BIRDO) {
            if (inst.sub_state == 1 && player_.alive) {
                // Slow march left + vertical oscillation scaled by phase
                if (inst.x > 620.0f) inst.x -= 0.4f;
                inst.y += float(inst.param_i) * float(inst.phase);
                if (inst.y < 739.0f) inst.param_i = 1;
                if (inst.y > 963.0f) inst.param_i = -1;

                if (--inst.timer <= 0) {
                    float bx = inst.x - 235.0f;
                    float by = inst.y - 447.0f;
                    int esid = (spr_snifit_bullet_ >= 0) ? spr_snifit_bullet_ : spr_cherry_;
                    float espeed = (inst.phase >= 2) ? 6.0f : 4.5f;
                    spawn_boss_eb(bx, by, -espeed, 0.0f, esid);
                    if (inst.phase >= 2) {
                        int fsid = (spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_;
                        spawn_boss_eb(bx, by - 40.0f, -6.5f, 0.5f, fsid);
                    }
                    if (inst.phase >= 3) {
                        float a = std::atan2(player_.y - by, player_.x - bx);
                        spawn_boss_eb(bx, by, std::cos(a) * 5.2f, std::sin(a) * 5.2f, spr_cherry_);
                    }
                    inst.timer = (inst.phase == 1) ? 140 : (inst.phase == 2 ? 105 : 80);
                }
            } else if (inst.sub_state == 2) {
                inst.y += 4.0f;
                if (inst.y > 1300.0f) {
                    inst.exists = false;
                    on_boss_defeated(ORB_BIRDO, "MECHA BIRDO DEFEATED!", 6, true, 32.0f, 976.0f);
                    return;
                }
            }
        }

        // Boss #4: Bowser / Clown Car (rBowserBoss)
        if (inst.obj_type == OBJ_CLOWN_CAR) {
            if (inst.sub_state == 0) {
                if (++inst.timer >= 50 || (pressed_ & BTN_SKIP)) {
                    inst.sub_state = 1;
                    inst.vulnerable = true;
                    inst.timer = 0;
                    inst.hspeed = -3.2f;
                    inst.vspeed = 2.0f;
                }
            } else if (inst.sub_state == 1 && !player_.alive) {
                inst.hspeed = 0.0f;
                inst.vspeed = 0.0f;
            } else if (inst.sub_state == 1 && player_.alive) {
                // Base 1.0x hspeed/vspeed already integrated above; add extra delta for phase 2
                if (inst.phase == 1) {
                    inst.x += inst.hspeed * 0.45f;
                    inst.y += inst.vspeed * 0.45f;
                }
                if (inst.x < 120.0f) { inst.x = 120.0f; inst.hspeed = std::fabs(inst.hspeed); inst.xscale = 3.0f; }
                if (inst.x > 680.0f) { inst.x = 680.0f; inst.hspeed = -std::fabs(inst.hspeed); inst.xscale = -3.0f; }
                if (inst.y < 140.0f) { inst.y = 140.0f; inst.vspeed = std::fabs(inst.vspeed); }
                if (inst.y > 460.0f) { inst.y = 460.0f; inst.vspeed = -std::fabs(inst.vspeed); }

                int cadence = (inst.phase == 1) ? 65 : 95;
                if (++inst.timer % cadence == 0) {
                    int fsid = (spr_bowser_fire_ >= 0) ? spr_bowser_fire_ : ((spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_);
                    float base = std::atan2(player_.y - (inst.y - 60.0f), player_.x - inst.x);
                    spawn_boss_eb(inst.x, inst.y - 60.0f, std::cos(base) * 4.8f, std::sin(base) * 4.8f, fsid);
                    if (inst.phase == 1) {
                        spawn_boss_eb(inst.x, inst.y - 60.0f, std::cos(base - 0.28f) * 4.4f, std::sin(base - 0.28f) * 4.4f, fsid);
                        spawn_boss_eb(inst.x, inst.y - 60.0f, std::cos(base + 0.28f) * 4.4f, std::sin(base + 0.28f) * 4.4f, fsid);
                    }
                }
            }
        }

        // Boss #5: Kraidgief (rKraidgiefBoss)
        if (inst.obj_type == OBJ_KRAIDGIEF) {
            if (inst.sub_state == 0) {
                // Non-lethal during rising intro from pit (y=896) to arena height (y=384)
                inst.flags &= ~FLAG_KILLER;
                inst.y -= 6.0f;
                if (inst.y <= 384.0f || (pressed_ & BTN_SKIP)) {
                    inst.y = 384.0f;
                    inst.sub_state = 1;
                    inst.vulnerable = true;
                    inst.flags |= FLAG_KILLER;
                    inst.timer = 0;
                    inst.hspeed = 2.0f;
                }
            } else if (inst.sub_state == 1 && !player_.alive) {
                inst.hspeed = 0.0f;
            } else if (inst.sub_state == 1 && player_.alive) {
                // Keep xscale=+5.5f so the 830px hitbox stays inside the spike pit [96..1472]
                // and clear of Kid's safe left ledge (x=0..96)
                inst.xscale = 5.5f;
                if (inst.x < 180.0f) { inst.x = 180.0f; inst.hspeed = 2.0f; }
                if (inst.x > 580.0f) { inst.x = 580.0f; inst.hspeed = -2.0f; }

                if (++inst.timer % 85 == 0) {
                    int dsid = (spr_kraidgief_debris_ >= 0) ? spr_kraidgief_debris_ : spr_cherry_;
                    float ox = inst.x + 140.0f;
                    float oy = inst.y + 270.0f;
                    float dir = (player_.x >= ox) ? 1.0f : -1.0f;
                    spawn_boss_eb(ox, oy, dir * 5.0f, 0.0f, dsid);
                    spawn_boss_eb(ox, oy, dir * 4.2f, -1.6f, dsid);
                }
            }
        }

        // Boss #6a: The Guy - Phase 1 (GuyFirst, upper arena y=0..608)
        if (inst.obj_type == OBJ_GUY_FIRST) {
            if (inst.sub_state == 0) {
                if (++inst.timer >= 50 || (pressed_ & BTN_SKIP)) {
                    inst.sub_state = 1;
                    inst.vulnerable = true;
                    inst.timer = 0;
                    // Match GuyFirst.gml: after intro, jump down from right pillar (724,447) to floor (y=576)
                    inst.x = 650.0f;
                    inst.y = 576.0f;
                    inst.hspeed = -4.0f;
                    inst.xscale = -1.0f;
                    if (spr_guy_walk_ >= 0) inst.sprite_id = spr_guy_walk_;
                }
            } else if (inst.sub_state == 1 && !player_.alive) {
                inst.hspeed = 0.0f;
            } else if (inst.sub_state == 1 && player_.alive) {
                // sprGuyWalk is 100px wide (origin_x=50); match GuyFirst.gml bbox_left<=91 / bbox_right>=708
                if (inst.x < 146.0f) { inst.x = 146.0f; inst.hspeed = 4.0f; inst.xscale = 1.0f; }
                if (inst.x > 654.0f) { inst.x = 654.0f; inst.hspeed = -4.0f; inst.xscale = -1.0f; }
                if (++inst.timer % 70 == 0) {
                    int gsid = (spr_guy_shot_ >= 0) ? spr_guy_shot_ : spr_cherry_;
                    float base = std::atan2(player_.y - (inst.y - 32.0f), player_.x - inst.x);
                    spawn_boss_eb(inst.x, inst.y - 32.0f, std::cos(base) * 5.5f, std::sin(base) * 5.5f, gsid);
                }
            }
        }

        // Boss #6b: The Guy - Phase 2 (GuyHead, lower arena y=608..1216)
        if (inst.obj_type == OBJ_GUY_HEAD) {
            if (inst.sub_state == 1 && player_.alive) {
                if (++inst.timer % 85 == 0) {
                    int gsid = (spr_guy_shot_ >= 0) ? spr_guy_shot_ : spr_cherry_;
                    float base = std::atan2(player_.y - (inst.y + 40.0f), player_.x - inst.x);
                    for (int fi = -1; fi <= 1; ++fi) {
                        float a = base + float(fi) * 0.24f;
                        spawn_boss_eb(inst.x, inst.y + 40.0f, std::cos(a) * 5.2f, std::sin(a) * 5.2f, gsid);
                    }
                }
            }
        }

        // Boss #7: Mother Brain (rMetroid, x=0..1600, y=1216..1824)
        if (inst.obj_type == OBJ_MOTHER_BRAIN && current_room_id_ == 5) {
            if (inst.sub_state == 0 && player_.alive) {
                if (player_.x < 800.0f && player_.y >= 1216.0f && player_.y < 1824.0f) {
                    inst.sub_state = 1;
                    inst.vulnerable = true;
                    inst.timer = 0;
                }
            } else if (inst.sub_state == 1 && player_.alive) {
                if (++inst.timer % 70 == 0) {
                    int msid = (spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_;
                    float ox = inst.x + 64.0f;
                    float oy = inst.y + 48.0f;
                    float base = std::atan2(player_.y - oy, player_.x - ox);
                    spawn_boss_eb(ox, oy, std::cos(base) * 4.6f, std::sin(base) * 4.6f, msid);
                    if (inst.hp <= 18) {
                        spawn_boss_eb(ox, oy, std::cos(base - 0.25f) * 4.2f, std::sin(base - 0.25f) * 4.2f, spr_cherry_);
                        spawn_boss_eb(ox, oy, std::cos(base + 0.25f) * 4.2f, std::sin(base + 0.25f) * 4.2f, spr_cherry_);
                    }
                }
            }
        }

        // Boss #8: Mecha Dragon (rGuyRoad, x >= 23000)
        if (inst.obj_type == OBJ_DRAGON) {
            if (inst.sub_state == 0 && player_.alive) {
                if (player_.x >= 23000.0f) {
                    inst.sub_state = 1;
                    inst.flags &= ~FLAG_KILLER;
                    inst.timer = 0;
                }
            } else if (inst.sub_state == 1) {
                // Swoop down to y=128
                inst.y += 8.0f;
                if (inst.y >= 128.0f) {
                    inst.y = 128.0f;
                    inst.sub_state = 2;
                    inst.vulnerable = true;
                    inst.flags |= FLAG_KILLER;
                    inst.hspeed = 2.5f;
                    inst.timer = 0;
                }
            } else if (inst.sub_state == 2 && !player_.alive) {
                inst.hspeed = 0.0f;
            } else if (inst.sub_state == 2 && player_.alive) {
                inst.y = 110.0f + std::sin(float(inst.timer) * 0.05f) * 28.0f;
                float min_x = boss_rush_mode_ ? 24480.0f : 23200.0f;
                float max_x = boss_rush_mode_ ? 24680.0f : 26100.0f;
                if (inst.x < min_x) { inst.x = min_x; inst.hspeed = 2.5f; inst.xscale = 3.0f; }
                if (inst.x > max_x) { inst.x = max_x; inst.hspeed = -2.5f; inst.xscale = -3.0f; }
                if (++inst.timer % 60 == 30) {
                    int dsid = (spr_dragon_fire_ >= 0) ? spr_dragon_fire_ : ((spr_fireball_ >= 0) ? spr_fireball_ : spr_cherry_);
                    float ox = inst.x + ((inst.xscale >= 0.0f) ? 60.0f : -60.0f);
                    float oy = inst.y + 40.0f;
                    float base = std::atan2(player_.y - oy, player_.x - ox);
                    for (int fi = -1; fi <= 1; ++fi) {
                        float a = base + float(fi) * 0.22f;
                        spawn_boss_eb(ox, oy, std::cos(a) * 5.0f, std::sin(a) * 5.0f, dsid);
                    }
                }
            }
        }

        // DeliciousFruit destroys when leaving room
        if (inst.obj_type == OBJ_DELICIOUS_FRUIT) {
            if (inst.x < -64.0f || inst.x > float(room_asset_.header.width) + 64.0f ||
                inst.y < -64.0f || inst.y > float(room_asset_.header.height) + 64.0f) {
                inst.exists = false;
            }
        }

        // RevealingSpikesUp clamps to [ystart - 32, ystart]
        if (inst.obj_type == OBJ_REVEALING_SPIKES_UP) {
            if (inst.y < inst.ystart - 32.0f) { inst.y = inst.ystart - 32.0f; inst.vspeed = 0.0f; }
            if (inst.y > inst.ystart) { inst.y = inst.ystart; inst.vspeed = 0.0f; }
        }

        // TourianBarrier recedes once Mother Brain orb is earned
        if (inst.obj_type == OBJ_TOURIAN_BARRIER && (boss_orbs_ & ORB_MOTHER)) {
            inst.image_index -= 0.25f;
            if (inst.image_index <= 0.0f) destroy_instance(inst);
        }

        // FallingFort drops when Kid stands on it, flashes and destroys on solid hit
        if (inst.obj_type == OBJ_FALLING_FORT) {
            int psid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (!inst.active && player_.alive && player_.on_platform && psid >= 0) {
                CollBody kb = {player_.x, player_.y + 2.0f, 1.0f, 1.0f, player_.mask_id, 0};
                CollBody fb = {inst.x, inst.y, inst.xscale, inst.yscale, psid, 0};
                if (bodies_collide(assets_, kb, fb)) {
                    inst.active = true;
                    inst.vspeed = 2.0f;
                }
            }
            if (inst.active) {
                if (inst.sub_state == 0 && psid >= 0) {
                    CollBody fb = {inst.x, inst.y, inst.xscale, inst.yscale, psid, 0};
                    for (size_t j = 0; j < instances_.size(); ++j) {
                        const RuntimeInstance& b = instances_[j];
                        if (!b.exists || !(b.flags & FLAG_SOLID) || b.sprite_id < 0 || j == i) continue;
                        CollBody bb = {b.x, b.y, b.xscale, b.yscale, (b.mask_id >= 0) ? b.mask_id : b.sprite_id, 0};
                        if (bodies_collide(assets_, fb, bb)) {
                            inst.sub_state = 25;
                            inst.vspeed = 0.0f;
                            break;
                        }
                    }
                } else if (inst.sub_state > 0) {
                    --inst.sub_state;
                    if ((inst.sub_state % 4) != 0) inst.flags |= FLAG_VISIBLE;
                    else inst.flags &= ~FLAG_VISIBLE;
                    if (inst.sub_state <= 0) destroy_instance(inst);
                }
            }
        }

        // AscentPlatform lifts Kid upward when stood upon
        if (inst.obj_type == OBJ_ASCENT_PLATFORM) {
            int psid = (inst.mask_id >= 0) ? inst.mask_id : inst.sprite_id;
            if (!inst.active && player_.alive && player_.on_platform && psid >= 0) {
                CollBody kb = {player_.x, player_.y + 2.0f, 1.0f, 1.0f, player_.mask_id, 0};
                CollBody ab = {inst.x, inst.y, inst.xscale, inst.yscale, psid, 0};
                if (bodies_collide(assets_, kb, ab)) {
                    inst.active = true;
                    inst.vspeed = -1.0f;
                }
            }
            if (inst.active && inst.y <= -64.0f) {
                inst.y = -64.0f;
                inst.vspeed = 0.0f;
            }
        }

        // WallCrack breaks on player touch
        if (inst.obj_type == OBJ_WALL_CRACK && player_.alive && inst.sprite_id >= 0) {
            CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
            CollBody wb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
            if (bodies_collide(assets_, pb, wb)) {
                destroy_instance(inst);
            }
        }

        // FallingCave shakes for 20 frames then drops at 7.5 px/frame
        if (inst.obj_type == OBJ_FALLING_CAVE && (inst.active || inst.timer > 0)) {
            if (inst.timer < 20) {
                inst.y = inst.ystart + ((inst.timer % 2 == 0) ? -1.0f : 0.0f);
            } else if (inst.timer == 20) {
                inst.x = inst.xstart;
                inst.y = inst.ystart;
                inst.vspeed = 7.5f;
            }
            ++inst.timer;
        }

        // rKraidgiefLair gimmicks (room 3): tetrisController, FlyingSpike, WheelTrap, FunnySpikeMan
        if (current_room_id_ == 3) {
            if (inst.hex_id == 0x003065DAu) {
                // tetrisController.gml: full 249-tick deterministic Tetris sequence
                if (cam_x_ > 0.0f) {
                    if (inst.timer > 0) {
                        queue_spawn_object(OBJ_BLOCK, 763.0f, 64.0f);
                    }
                    destroy_instance(inst);
                } else {
                    int t_now = inst.timer;
                    if (inst.timer < 3000) ++inst.timer;
                    int ev_idx = inst.sub_state;
                    while (ev_idx < kNumTetrisEvts && kTetrisEvts[ev_idx].t < t_now) ++ev_idx;
                    if (ev_idx < kNumTetrisEvts && kTetrisEvts[ev_idx].t == t_now) {
                        const TetrisEvt& ev = kTetrisEvts[ev_idx];
                        inst.sub_state = ev_idx + 1;
                        auto tet_offsets = [](int type, int ang, float out[4][2]) {
                            static const float kL0[4][2] = {{-32,-64},{-32,-32},{-32,0},{0,0}};
                            static const float kL1[4][2] = {{32,-32},{0,-32},{-32,-32},{-32,0}};
                            static const float kL2[4][2] = {{-32,-64},{0,-64},{0,-32},{0,0}};
                            static const float kZ0[4][2] = {{0,-32},{0,0},{-32,0},{-32,32}};
                            static const float kZ1[4][2] = {{-64,0},{-32,0},{-32,32},{0,32}};
                            static const float kT0[4][2] = {{-32,-32},{-32,0},{0,0},{-32,32}};
                            static const float kT1[4][2] = {{-64,0},{-32,0},{-32,32},{0,0}};
                            static const float kT2[4][2] = {{-32,-32},{-32,0},{-64,0},{-32,32}};
                            static const float kT3[4][2] = {{-64,0},{-32,0},{-32,-32},{0,0}};
                            static const float kJ0[4][2] = {{0,-64},{0,-32},{-32,0},{0,0}};
                            static const float kJ1[4][2] = {{-64,-32},{-64,0},{-32,0},{0,0}};
                            static const float kJ2[4][2] = {{0,-64},{-32,-64},{-32,-32},{-32,0}};
                            static const float kI0[4][2] = {{0,-64},{0,-32},{0,0},{0,32}};
                            static const float kI1[4][2] = {{-64,-32},{-32,-32},{0,-32},{32,-32}};
                            static const float kO0[4][2] = {{-32,-32},{0,-32},{-32,0},{0,0}};
                            static const float kS0[4][2] = {{-32,-32},{-32,0},{0,0},{0,32}};
                            const float (*src)[2] = kO0;
                            if (type == 4) src = (ang == 1) ? kL1 : ((ang == 2) ? kL2 : kL0);
                            else if (type == 7) src = (ang == 1) ? kZ1 : kZ0;
                            else if (type == 2) src = (ang == 1) ? kT1 : ((ang == 2) ? kT2 : ((ang == 3) ? kT3 : kT0));
                            else if (type == 5) src = (ang == 1) ? kJ1 : ((ang == 2) ? kJ2 : kJ0);
                            else if (type == 1) src = (ang == 1) ? kI1 : kI0;
                            else if (type == 6) src = kO0;
                            else if (type == 3) src = kS0;
                            for (int q = 0; q < 4; ++q) { out[q][0] = src[q][0]; out[q][1] = src[q][1]; }
                        };
                        bool moved_or_rot = false;
                        if (inst.param_i > 0 && (ev.dx != 0 || ev.dy != 0)) {
                            inst.warp_x += float(ev.dx) * 32.0f;
                            inst.warp_y += float(ev.dy) * 32.0f;
                            moved_or_rot = true;
                        }
                        if (inst.param_i > 0 && ev.rot != 0) {
                            inst.hp = (inst.hp + (ev.rot > 0 ? 1 : 3)) & 3;
                            moved_or_rot = true;
                        }
                        if (moved_or_rot) {
                            float offs[4][2];
                            tet_offsets(inst.param_i, inst.hp, offs);
                            for (size_t k = 0; k < instances_.size(); ++k) {
                                if (instances_[k].exists &&
                                    instances_[k].hex_id >= 0x7E700001u &&
                                    instances_[k].hex_id <= 0x7E700004u) {
                                    int qi = int(instances_[k].hex_id - 0x7E700001u);
                                    instances_[k].x = inst.warp_x + offs[qi][0];
                                    instances_[k].y = inst.warp_y + offs[qi][1];
                                    if (player_.alive && spr_block_ >= 0) {
                                        CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
                                        CollBody bb = {instances_[k].x, instances_[k].y, 1.0f, 1.0f, spr_block_, 0};
                                        if (bodies_collide(assets_, pb, bb)) kill_player();
                                    }
                                }
                            }
                        }
                        if (ev.clear > 0) {
                            float shift_y = float(ev.clear) * 32.0f;
                            for (size_t k = 0; k < instances_.size(); ++k) {
                                if (instances_[k].exists && instances_[k].hex_id == 0x7E710000u) {
                                    instances_[k].y += shift_y;
                                    if (instances_[k].y >= 576.0f) destroy_instance(instances_[k]);
                                }
                            }
                        }
                        if (ev.next_type > 0) {
                            // Lock previous active piece's blocks permanently
                            for (size_t k = 0; k < instances_.size(); ++k) {
                                if (instances_[k].exists &&
                                    instances_[k].hex_id >= 0x7E700001u &&
                                    instances_[k].hex_id <= 0x7E700004u) {
                                    instances_[k].hex_id = 0x7E710000u;
                                }
                            }
                            int cur_type = inst.phase;
                            inst.phase = ev.next_type;
                            if (cur_type >= 1 && cur_type <= 7) {
                                inst.param_i = int16_t(cur_type);
                                inst.hp = 0;
                                inst.warp_x = 384.0f;
                                inst.warp_y = 32.0f;
                                float offs[4][2];
                                tet_offsets(cur_type, 0, offs);
                                // Do not use `inst` reference after push_back below
                                for (int ti = 0; ti < 4; ++ti) {
                                    RuntimeInstance tb;
                                    std::memset(&tb, 0, sizeof(tb));
                                    tb.hex_id = 0x7E700001u + uint32_t(ti);
                                    tb.obj_type = OBJ_BLOCK;
                                    tb.sprite_id = int16_t(spr_block_);
                                    tb.mask_id = -1;
                                    tb.flags = FLAG_SOLID | FLAG_VISIBLE;
                                    tb.x = tb.xstart = 384.0f + offs[ti][0];
                                    tb.y = tb.ystart = 32.0f + offs[ti][1];
                                    tb.xscale = 1.0f;
                                    tb.yscale = 1.0f;
                                    tb.exists = true;
                                    instances_.push_back(tb);
                                    if (player_.alive && spr_block_ >= 0) {
                                        CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
                                        CollBody bb = {tb.x, tb.y, 1.0f, 1.0f, spr_block_, 0};
                                        if (bodies_collide(assets_, pb, bb)) kill_player();
                                    }
                                }
                                continue;
                            } else {
                                inst.param_i = 0;
                            }
                        }
                    }
                }
            }
            if (inst.hex_id == 0x003014E9u && inst.active) {
                // FlyingSpike.gml: rises from y=512 to 334 at mmf_speed(50) = 6.25 px/f
                inst.y = std::max(334.0f, inst.y - 6.25f);
            }
            if (inst.hex_id == 0x00339AB8u) {
                // WheelTrap.gml: rotates -3.6/f to -90, pauses 25f, then rolls right at 1.75 px/f
                if (inst.active && inst.sub_state == 0) {
                    inst.sub_state = 1;
                    inst.timer = 0;
                }
                if (inst.sub_state == 1) {
                    inst.angle = std::max(-90.0f, inst.angle - 3.6f);
                    if (inst.angle <= -90.0f) {
                        inst.angle = -90.0f;
                        inst.sub_state = 2;
                        inst.timer = 0;
                    }
                } else if (inst.sub_state == 2) {
                    if (++inst.timer > 25) inst.sub_state = 3;
                } else if (inst.sub_state == 3) {
                    inst.hspeed = 1.75f; // mmf_speed(14)
                }
                if (inst.sub_state == 3 || (inst.angle > -20.0f && inst.angle < 0.0f)) {
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        RuntimeInstance& o = instances_[k];
                        if (!o.exists) continue;
                        if (o.obj_type == OBJ_BLOCK_TRAP_DESTRUCTIBLE) {
                            if (o.x < inst.x + 24.0f && o.x + 32.0f > inst.x - 24.0f &&
                                o.y >= 360.0f && o.y <= 576.0f) {
                                if (std::fabs(o.x - 2944.0f) < 4.0f) {
                                    for (size_t s = 0; s < instances_.size(); ++s) {
                                        if (instances_[s].exists && instances_[s].hex_id == 0x0035E7AEu) {
                                            destroy_instance(instances_[s]);
                                        }
                                    }
                                }
                                destroy_instance(o);
                            }
                        } else if (o.obj_type == OBJ_DELICIOUS_FRUIT && !o.active &&
                                   o.hex_id != 0x003C301Bu && o.hex_id != 0x003E3951u &&
                                   o.hex_id != 0x0016FA5Au && o.hex_id != 0x003CAAF7u &&
                                   o.hex_id != 0x002F8208u) {
                            if (o.x < inst.x + 28.0f && o.x > inst.x - 28.0f &&
                                o.y >= 380.0f && o.y <= 576.0f) {
                                o.active = true;
                                float dx = player_.x - o.x;
                                float dy = player_.y - o.y;
                                float len = std::sqrt(dx * dx + dy * dy);
                                if (len > 0.001f) {
                                    o.hspeed = (dx / len) * 7.5f; // mmf_speed(60)
                                    o.vspeed = (dy / len) * 7.5f;
                                }
                            }
                        }
                    }
                }
            }
            if (inst.hex_id == 0x0019A60Du && player_.alive) {
                // FunnySpikeMan.gml: trigger 00121707 (4896..5150, 1600..1822) sets in_range
                bool in_rng = (player_.x >= 4896.0f && player_.x <= 5150.0f &&
                               player_.y >= 1600.0f && player_.y <= 1822.0f);
                if (in_rng) {
                    if (inst.timer < 10) {
                        ++inst.timer;
                    } else {
                        if (player_.x < inst.x) inst.x = std::max(4880.0f, inst.x - 4.0f);
                        else if (player_.x > inst.x) inst.x = std::min(5104.0f, inst.x + 4.0f);
                    }
                } else if (inst.timer > 0) {
                    --inst.timer;
                }
            }
        }

        // FallingBlockTrap shakes and drops at frame 40
        if (inst.obj_type == OBJ_FALLING_BLOCK_TRAP && (inst.active || inst.timer > 0)) {
            if (inst.timer >= 40) inst.vspeed = 6.25f;
            if (inst.timer % 4 == 0) inst.y -= 1.0f;
            if (inst.timer % 4 == 2) inst.y += 1.0f;
            ++inst.timer;
        }

        // FallingCeilingSwitch activates FallingCeilingSpike when stepped on
        if (inst.obj_type == OBJ_FALLING_CEILING_SWITCH && !inst.active && player_.alive && inst.sprite_id >= 0) {
            CollBody pb = {player_.x, player_.y + 1.0f, 1.0f, 1.0f, player_.mask_id, 0};
            CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
            if (bodies_collide(assets_, pb, sb)) {
                inst.active = true;
                for (size_t k = 0; k < instances_.size(); ++k) {
                    if (instances_[k].exists && instances_[k].obj_type == OBJ_FALLING_CEILING_SPIKE) {
                        instances_[k].active = true;
                    }
                }
            }
        }

        // FallingCeilingSpike stretches 31px downward when activated (GM8.2 FallingCeilingSpike.gml)
        if (inst.obj_type == OBJ_FALLING_CEILING_SPIKE && inst.active && inst.timer < 31) {
            if (inst.timer == 0) {
                inst.timer = 1;
                inst.y += 1.0f;
            }
            inst.timer += 2;
            inst.y += 2.0f;
        }

        // DumbBugz homes toward Kid when in view
        if (inst.obj_type == OBJ_DUMB_BUGZ && player_.alive) {
            bool in_view = (inst.x >= cam_x_ - 64.0f && inst.x <= cam_x_ + VIRTUAL_W + 64.0f &&
                            inst.y >= cam_y_ - 64.0f && inst.y <= cam_y_ + VIRTUAL_H + 64.0f);
            if (in_view) {
                float dx = player_.x - inst.x;
                float dy = player_.y - inst.y;
                float len = std::sqrt(dx * dx + dy * dy);
                if (len > 0.001f) {
                    inst.hspeed = (dx / len) * 6.25f;
                    inst.vspeed = (dy / len) * 6.25f;
                }
            }
        }

        // BIRD re-aims toward Kid every 10 frames
        if (inst.obj_type == OBJ_BIRD && player_.alive) {
            if (inst.timer <= 0) {
                float dx = player_.x - inst.x;
                float dy = player_.y - inst.y;
                float len = std::sqrt(dx * dx + dy * dy);
                if (len > 0.001f) {
                    inst.hspeed = (dx / len) * 7.5f;
                    inst.vspeed = (dy / len) * 7.5f;
                }
                inst.xscale = (inst.hspeed >= 0.0f) ? 1.5f : -1.5f;
                inst.timer = 10;
            } else {
                --inst.timer;
            }
        }

        // HoverGunner descends when active, then fires aimed bursts every 90 frames
        if (inst.obj_type == OBJ_HOVER_GUNNER && player_.alive) {
            if (inst.active) {
                inst.y = std::min(inst.ystart + 637.0f, inst.y + 1.75f);
                if (inst.y >= inst.ystart + 637.0f) inst.active = false;
            } else {
                bool in_view = (inst.x >= cam_x_ && inst.x <= cam_x_ + VIRTUAL_W &&
                                inst.y >= cam_y_ && inst.y <= cam_y_ + VIRTUAL_H);
                if (in_view && --inst.timer <= 0) {
                    inst.timer = 90;
                    float ang = std::atan2(player_.y - inst.y, player_.x - inst.x);
                    static const float spds[4] = {3.75f, 6.25f, 8.75f, 10.625f};
                    for (int si = 0; si < 4; ++si) {
                        spawn_boss_eb(inst.x + 16.0f, inst.y + 10.0f,
                                      std::cos(ang) * spds[si], std::sin(ang) * spds[si], spr_cherry_);
                    }
                }
            }
        }

        // SniperJohn fires aimed bursts every 75 frames when active & in view
        if (inst.obj_type == OBJ_SNIPER_JOHN && inst.active && player_.alive) {
            bool in_view = (inst.x >= cam_x_ && inst.x <= cam_x_ + VIRTUAL_W &&
                            inst.y >= cam_y_ && inst.y <= cam_y_ + VIRTUAL_H);
            if (in_view && --inst.timer <= 0) {
                inst.timer = 75;
                float ang = std::atan2(player_.y - inst.y, player_.x - inst.x);
                static const float spds[4] = {3.75f, 6.25f, 8.75f, 10.625f};
                for (int si = 0; si < 4; ++si) {
                    spawn_boss_eb(inst.x, inst.y, std::cos(ang) * spds[si], std::sin(ang) * spds[si], spr_cherry_);
                }
            }
        }

        // Grabby becomes visible and ping-pongs its animation when activated
        if (inst.obj_type == OBJ_GRABBY) {
            if (inst.active && inst.image_speed == 0.0f) {
                inst.flags |= FLAG_VISIBLE;
                inst.image_speed = 0.3f;
            }
            if (inst.image_speed != 0.0f && inst.sprite_id >= 0) {
                const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
                if (sa && sa->info.frame_count > 1) {
                    float next_idx = inst.image_index + inst.image_speed;
                    if (next_idx >= float(sa->info.frame_count) || next_idx < 0.0f) {
                        inst.image_speed = -inst.image_speed;
                    }
                }
            }
        }

        // Witch flies horizontally at ystart once activated
        if (inst.obj_type == OBJ_WITCH && inst.active && inst.sub_state == 0) {
            inst.sub_state = 1;
            inst.y = inst.ystart;
            inst.hspeed = 6.25f;
        }

        // FallStair (rCastlevania 0x000EB81C): solid until stepped on, shakes 20 frames, then drops
        if (current_room_id_ == 7 && inst.hex_id == 0x000EB81Cu) {
            if (!inst.active && player_.alive &&
                player_.x >= inst.x - 8.0f && player_.x <= inst.x + 104.0f &&
                player_.y >= inst.y - 16.0f && player_.y <= inst.y + 4.0f) {
                inst.active = true;
            }
            if (inst.active) {
                if (inst.timer < 20) {
                    inst.x = (inst.timer % 2 == 0) ? (inst.xstart - 1.0f) : inst.xstart;
                } else if (inst.timer == 20) {
                    inst.x = inst.xstart;
                    inst.flags &= uint16_t(~(FLAG_SOLID | FLAG_BLOCK));
                    inst.vspeed = 6.25f;
                }
                ++inst.timer;
                if (inst.y > 1280.0f) inst.exists = false;
            }
        }

        // CatThing animates, drops a fruit at frame 5, then destroys at end
        if (inst.obj_type == OBJ_CAT_THING && inst.active) {
            inst.flags |= FLAG_VISIBLE;
            inst.image_speed = 0.2f;
            if (inst.image_index >= 5.0f && inst.sub_state == 0) {
                inst.sub_state = 1;
                queue_spawn_object(OBJ_DELICIOUS_FRUIT, inst.x + 31.0f, inst.y + 44.0f);
            }
            const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
            if (sa && sa->info.frame_count > 0 && inst.image_index + inst.image_speed >= float(sa->info.frame_count)) {
                destroy_instance(inst);
            }
        }

        // Lonk patrols between x=140 and x=658 in rZelda
        if (inst.obj_type == OBJ_LONK) {
            if (inst.x > 658.0f) inst.hspeed = -std::fabs(inst.hspeed);
            if (inst.x < 140.0f) inst.hspeed = std::fabs(inst.hspeed);
            inst.xscale = (inst.hspeed >= 0.0f) ? 5.0f : -5.0f;
        }

        // Higger grows/drops for 90 frames when activated then destroys
        if (inst.obj_type == OBJ_HIGGER && inst.active) {
            inst.flags |= FLAG_KILLER;
            inst.timer += 1;
            inst.yscale = std::min(8.25f, inst.yscale + 0.08f);
            inst.xscale = std::min(11.0f, inst.xscale + 0.04f);
            if (inst.timer >= 90) destroy_instance(inst);
        }

        // RoadMoon enlarges to 9x then wakes Mecha Dragon
        if (inst.obj_type == OBJ_ROAD_MOON && inst.active) {
            if (inst.xscale < 9.0f) {
                inst.xscale = std::min(9.0f, inst.xscale + 0.2f);
                inst.yscale = inst.xscale;
                if (inst.xscale >= 9.0f) {
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        if (instances_[k].exists && instances_[k].obj_type == OBJ_DRAGON) {
                            instances_[k].active = true;
                        }
                    }
                }
            }
        }

        // BowserFireClassic cleans up off room bounds
        if (inst.obj_type == OBJ_BOWSER_FIRE_CLASSIC) {
            if (inst.x < -128.0f || inst.x > float(room_asset_.header.width) + 128.0f ||
                inst.y < -128.0f || inst.y > float(room_asset_.header.height) + 128.0f) {
                destroy_instance(inst);
            }
        }

        // ErrorTrap non-softlocking popup duration
        if (inst.obj_type == OBJ_ERROR_TRAP) {
            if (error_trap_timer_ > 0) --error_trap_timer_;
            if (--inst.timer <= 0) destroy_instance(inst);
        }

        // QuickLaserTimer activates on player contact, then fires QuickLaser beams in exact GM8.2 sequence
        if (inst.obj_type == OBJ_QUICK_LASER_TIMER) {
            if (!inst.active && player_.alive) {
                if (player_.x + 5.0f >= inst.x && player_.x - 5.0f <= inst.x + 32.0f * inst.xscale &&
                    player_.y + 9.0f >= inst.y && player_.y - 12.0f <= inst.y + 32.0f * inst.yscale) {
                    inst.active = true;
                }
            }
            if (inst.active) {
                static const int laser_sched[7] = {10, 140, 200, 210, 350, 400, 590};
                ++inst.timer;
                if (inst.sub_state >= 1 && inst.sub_state <= 7 && inst.timer >= laser_sched[inst.sub_state - 1]) {
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        if (instances_[k].exists && instances_[k].obj_type == OBJ_QUICK_LASER &&
                            instances_[k].param_i == inst.sub_state) {
                            instances_[k].active = true;
                        }
                    }
                    ++inst.sub_state;
                    if (inst.sub_state >= 8) destroy_instance(inst);
                }
            }
        }

        // FactoryPlatform.gml: starts moving up (-2) or down (+2) when Kid stands on it
        if (inst.obj_type == OBJ_FACTORY_PLATFORM) {
            if (!inst.active && player_.alive && player_.on_platform) {
                float pw = 32.0f * std::fabs(inst.xscale);
                if (std::fabs((player_.y + 9.0f) - inst.y) <= 4.0f &&
                    player_.x + 6.0f >= inst.x && player_.x - 6.0f <= inst.x + pw) {
                    bool is_up = (inst.hex_id == 0x0009B50Cu || inst.hex_id == 0x001B47F8u ||
                                  inst.hex_id == 0x003C6EE7u || inst.hex_id == 0x003AA194u ||
                                  inst.hex_id == 0x00001510u || inst.hex_id == 0x002275AFu ||
                                  inst.hex_id == 0x000B2EDBu || inst.hex_id == 0x003A20F2u ||
                                  inst.hex_id == 0x003C535Cu || inst.hex_id == 0x001E3683u ||
                                  inst.hex_id == 0x002AF8E8u || inst.hex_id == 0x003C8D9Bu);
                    inst.active = true;
                    inst.vspeed = is_up ? -2.0f : 2.0f;
                }
            }
            if (inst.active && (inst.y > cam_y_ + float(VIRTUAL_H) || inst.y < cam_y_ - 32.0f)) {
                destroy_instance(inst);
            }
        }

        // OutskirtPlatform.gml: moves down (+2) when Kid stands on it
        if (inst.obj_type == OBJ_OUTSKIRT_PLATFORM && !inst.active && player_.alive && player_.on_platform) {
            float pw = 32.0f * std::fabs(inst.xscale);
            if (std::fabs((player_.y + 9.0f) - inst.y) <= 4.0f &&
                player_.x + 6.0f >= inst.x && player_.x - 6.0f <= inst.x + pw) {
                inst.active = true;
                inst.vspeed = 2.0f;
            }
        }

        // rBowserBoss FallingCeiling bounce at y=448 / y=160 (GM8.2 FallingCeiling.gml)
        if (current_room_id_ == 10 && inst.hex_id == 0x003E859Au && inst.vspeed != 0.0f) {
            if (inst.y + inst.vspeed > 448.0f || inst.y + inst.vspeed < 160.0f) {
                for (size_t k = 0; k < instances_.size(); ++k) {
                    RuntimeInstance& o = instances_[k];
                    if (o.exists && o.vspeed != 0.0f &&
                        (o.obj_type == OBJ_FALLING_CEILING_SPIKE ||
                         o.obj_type == OBJ_SPIKE_DOWN ||
                         ((o.flags & FLAG_KILLER) && !(o.flags & FLAG_BLOCK)))) {
                        o.vspeed = -o.vspeed;
                    }
                }
            }
        }

        // rBowserBoss trigger 001883D8: lowers FallingCeiling corridor at mmf_speed(7) = 0.875 px/f
        if (current_room_id_ == 10 && inst.hex_id == 0x001883D8u && player_.alive) {
            if (player_.x + 5.0f >= inst.x && player_.x - 5.0f <= inst.x + 32.0f &&
                player_.y + 9.0f >= inst.y && player_.y - 12.0f <= inst.y + 260.0f) {
                for (size_t k = 0; k < instances_.size(); ++k) {
                    RuntimeInstance& o = instances_[k];
                    if (!o.exists) continue;
                    if (o.obj_type == OBJ_FALLING_CEILING_SPIKE ||
                        (o.obj_type == OBJ_SPIKE_DOWN && o.x >= 832.0f && o.x <= 1568.0f &&
                         o.y >= 192.0f && o.y <= 224.0f) ||
                        ((o.flags & FLAG_KILLER) && !(o.flags & FLAG_BLOCK) &&
                         o.x >= 800.0f && o.x <= 1568.0f &&
                         std::fabs(o.y - 160.0f) < 2.0f)) {
                        o.vspeed = 0.875f;
                    }
                }
                destroy_instance(inst);
            }
        }

        // rMegaman HammerTrigger (00175430) & Hammer (002975DB)
        if (current_room_id_ == 1) {
            if (inst.hex_id == 0x00175430u && player_.alive) {
                if (player_.x + 6.0f >= inst.x && player_.x - 6.0f <= inst.x + 32.0f &&
                    player_.y + 9.0f >= inst.y - 32.0f && player_.y - 12.0f <= inst.y + 32.0f) {
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        if (instances_[k].exists && instances_[k].hex_id == 0x002975DBu) {
                            instances_[k].vspeed = 6.25f; // mmf_speed(50)
                        }
                    }
                    destroy_instance(inst);
                }
            }
            if (inst.hex_id == 0x002975DBu && inst.vspeed > 0.0f && inst.y >= 927.0f) {
                inst.y = 927.0f;
                inst.vspeed = 0.0f;
                inst.flags = (inst.flags & ~FLAG_KILLER) | FLAG_SOLID | FLAG_BLOCK;
            }
            // rMegaman S(2,2) trigger 002300A5 (1952,1632, xscale=3): drops 3 trap blocks/spikes at mmf_speed(50)
            if (inst.hex_id == 0x002300A5u && player_.alive) {
                if (player_.x + 6.0f >= inst.x && player_.x - 6.0f <= inst.x + 96.0f &&
                    player_.y + 9.0f >= inst.y && player_.y - 12.0f <= inst.y + 32.0f) {
                    for (size_t k = 0; k < instances_.size(); ++k) {
                        RuntimeInstance& t = instances_[k];
                        if (!t.exists) continue;
                        if (t.hex_id == 0x001DE91Bu || t.hex_id == 0x0022A489u || t.hex_id == 0x001AA51Fu) {
                            t.vspeed = 6.25f; // mmf_speed(50)
                        }
                    }
                    destroy_instance(inst);
                }
            }
            // blockYoku: invisible solid block that reveals when Kid comes within 2px
            if (inst.obj_type == OBJ_BLOCK_YOKU && !(inst.flags & FLAG_VISIBLE) && player_.alive) {
                if (player_.x + 8.0f >= inst.x && player_.x - 8.0f <= inst.x + 32.0f * inst.xscale &&
                    player_.y + 11.0f >= inst.y && player_.y - 14.0f <= inst.y + 32.0f * inst.yscale) {
                    inst.flags |= FLAG_VISIBLE;
                }
            }
        }

        // QuickLaser extends by 12.5 px/frame up to length*32
        if (inst.obj_type == OBJ_QUICK_LASER && inst.active) {
            int max_len = std::max(1, int(std::floor(inst.warp_x * 32.0f + 0.5f)));
            inst.timer = std::min(max_len, inst.timer + 12);
            if (inst.timer > 1) {
                inst.flags |= FLAG_VISIBLE | FLAG_KILLER;
                inst.xscale = float(inst.timer);
            }
        }

        // OrbMother / OrbBirdo pickup grants boss orb
        if ((inst.obj_type == OBJ_ORB_MOTHER || inst.obj_type == OBJ_ORB_BIRDO) &&
            (inst.flags & FLAG_VISIBLE) && player_.alive && inst.sprite_id >= 0) {
            CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};
            CollBody ob = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
            if (bodies_collide(assets_, pb, ob)) {
                if (inst.obj_type == OBJ_ORB_MOTHER) boss_orbs_ |= ORB_MOTHER;
                else boss_orbs_ |= ORB_BIRDO;
                destroy_instance(inst);
            }
        }

        // Advance sprite animation
        if (inst.image_speed != 0.0f && inst.sprite_id >= 0) {
            const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
            if (sa && sa->info.frame_count > 1) {
                inst.image_index += inst.image_speed;
                if (inst.image_index >= float(sa->info.frame_count)) {
                    if (inst.obj_type == OBJ_SAVE_MEDIUM || inst.obj_type == OBJ_SAVE_HARD || inst.obj_type == OBJ_SAVE_VERY_HARD) {
                        inst.image_index = 0.0f;
                        inst.image_speed = 0.0f;
                    } else if (inst.obj_type == OBJ_FIRST_ROOM_BARRIER) {
                        inst.image_index = float(sa->info.frame_count - 1);
                    } else {
                        inst.image_index = std::fmod(inst.image_index, float(sa->info.frame_count));
                    }
                } else if (inst.image_index < 0.0f) {
                    inst.image_index = 0.0f;
                }
            }
        }
    }
    // MoonBigFall (rGuy1 S(5,2)): two moon slams that smash blockTrapDestructible walls to rZelda
    if (current_room_id_ == 0 && moon_fall_.active) {
        ++moon_fall_.timer;
        if (moon_fall_.phase == 0) {
            moon_fall_.y += 24.0f;
            if (moon_fall_.y >= 1517.0f) {
                moon_fall_.y = 1517.0f;
                moon_fall_.phase = 1;
                moon_fall_.timer = 0;
            }
        } else if (moon_fall_.phase == 1) {
            moon_fall_.x -= 6.0f;
            moon_fall_.y = 1517.0f + float(moon_fall_.timer) * 0.25f -
                           std::fabs(std::sin(float(moon_fall_.timer) * 0.25f)) * 28.0f;
            if (moon_fall_.x <= 3872.0f) {
                moon_fall_.phase = 2;
                moon_fall_.x = 4672.0f;
                moon_fall_.y = 637.0f;
                moon_fall_.timer = 0;
            }
        } else if (moon_fall_.phase == 2) {
            moon_fall_.y += 12.0f;
            if (moon_fall_.y >= 1517.0f) {
                moon_fall_.y = 1517.0f;
                moon_fall_.phase = 3;
                moon_fall_.timer = 0;
            }
        } else if (moon_fall_.phase == 3) {
            moon_fall_.x -= 6.0f;
            moon_fall_.y = 1517.0f + float(moon_fall_.timer) * 1.1f -
                           std::fabs(std::sin(float(moon_fall_.timer) * 0.25f)) * 24.0f;
            if (moon_fall_.x <= 4144.0f) {
                moon_fall_.phase = 4;
                moon_fall_.vspeed = 0.0f;
            }
        } else {
            moon_fall_.vspeed += 0.4f;
            moon_fall_.y += moon_fall_.vspeed;
            if (moon_fall_.y > 2050.0f) moon_fall_.active = false;
        }
        if (moon_fall_.active && moon_fall_.phase < 4) {
            for (size_t j = 0; j < instances_.size(); ++j) {
                RuntimeInstance& b = instances_[j];
                if (!b.exists || b.obj_type != OBJ_BLOCK_TRAP_DESTRUCTIBLE) continue;
                float dx = (b.x + 16.0f) - moon_fall_.x;
                float dy = (b.y + 16.0f) - moon_fall_.y;
                if (dx * dx + dy * dy <= 122.0f * 122.0f) {
                    destroy_instance(b);
                }
            }
            if (player_.alive) {
                float pdx = player_.x - moon_fall_.x;
                float pdy = player_.y - moon_fall_.y;
                if (pdx * pdx + pdy * pdy <= 102.0f * 102.0f) {
                    kill_player();
                }
            }
        }
    }

    flush_pending_spawns();
}

void GameEngine::step_triggers() {
    if (!player_.alive) return;
    CollBody pb = {player_.x, player_.y, 1.0f, 1.0f, player_.mask_id, 0};

    for (size_t i = 0; i < instances_.size(); ++i) {
        RuntimeInstance& trig = instances_[i];
        if (!trig.exists || !(trig.flags & FLAG_TRIGGER)) continue;
        if (trig.sprite_id < 0) continue;
        CollBody tb = {trig.x, trig.y, trig.xscale, trig.yscale, trig.sprite_id, 0};
        if (!bodies_collide(assets_, pb, tb)) continue;

        bool was_active = trig.active;
        if (!was_active) {
            trig.active = true;
            trig.alarm[0] = 2;
            RuntimeInstance* tgt = find_instance_by_hex_mut(trig.trigger_target_hex);
            if (tgt) tgt->active = true;
            for (uint16_t k = 0; k < trig.trigger_action_count; ++k) {
                const TriggerActionData& act = room_asset_.trigger_actions[trig.trigger_action_start + k];
                if (act.mode == 1) execute_trigger_action(trig, act);
            }
        }

        if (!trig.lock) {
            trig.lock = true;
            if (current_room_id_ == 0 && trig.hex_id == 0x000B7852u && !moon_fall_.active) {
                moon_fall_.active = true;
                moon_fall_.phase = 0;
                moon_fall_.timer = 0;
                moon_fall_.x = 4608.0f;
                moon_fall_.y = 589.0f;
                moon_fall_.vspeed = 0.0f;
            }
            if (current_room_id_ == 2 && (trig.hex_id == 0x0001CF81u || trig.hex_id == 0x00233998u)) {
                RuntimeInstance* lonk = find_instance_by_hex_mut(0x0009E10Eu);
                if (lonk && lonk->exists && lonk->timer == 0) lonk->timer = 12;
            }
            for (uint16_t k = 0; k < trig.trigger_action_count; ++k) {
                const TriggerActionData& act = room_asset_.trigger_actions[trig.trigger_action_start + k];
                if (act.mode == 0) execute_trigger_action(trig, act);
            }
        }

        for (uint16_t k = 0; k < trig.trigger_action_count; ++k) {
            const TriggerActionData& act = room_asset_.trigger_actions[trig.trigger_action_start + k];
            if (act.mode == 2) execute_trigger_action(trig, act);
        }
    }
    flush_pending_spawns();
}

void GameEngine::step_particles() {
    if (blood_emitting_) {
        emit_blood_burst(18, blood_emit_x_, blood_emit_y_, 0.0f, 0.0f);
        if (--blood_emit_timer_ <= 0) blood_emitting_ = false;
    }

    for (int i = 0; i < MAX_PARTICLES; ++i) {
        ParticleEntity& p = particles_[i];
        if (!p.active || p.attached) continue;
        p.vspeed += p.gravity;
        float nx = p.x + p.hspeed;
        float ny = p.y + p.vspeed;

        // Attach blood cleanly on solid blocks
        if (!p.is_gib) {
            CollBody bb = {nx, ny, 1.0f, 1.0f, p.sprite_id, p.frame_idx};
            for (size_t k = 0; k < instances_.size(); ++k) {
                const RuntimeInstance& inst = instances_[k];
                if (!inst.exists || !(inst.flags & FLAG_SOLID) || inst.sprite_id < 0) continue;
                CollBody sb = {inst.x, inst.y, inst.xscale, inst.yscale, inst.sprite_id, 0};
                if (bodies_collide(assets_, bb, sb)) {
                    p.attached = true;
                    p.hspeed = 0.0f;
                    p.vspeed = 0.0f;
                    break;
                }
            }
        }
        p.x = nx;
        p.y = ny;

        if (p.x < cam_x_ - 128.0f || p.x > cam_x_ + VIRTUAL_W + 128.0f ||
            p.y < cam_y_ - 128.0f || p.y > cam_y_ + VIRTUAL_H + 128.0f) {
            p.active = false;
        }
    }
}

void GameEngine::render() {
    uint32_t clear_col = (current_room_id_ == 0) ? make_rgba(0, 0, 0, 255)
                                                 : gm_bgr_to_rgba(room_asset_.header.bg_color, 255);
    plat_begin_frame(clear_col, display_mode_);

    // 1. Room background (stretch / tile / static using actual source dimensions)
    if (room_asset_.header.bg0_tex_id >= 0) {
        int bw = 0, bh = 0;
        if (!assets_.get_tex_size(room_asset_.header.bg0_tex_id, bw, bh) || bw <= 0 || bh <= 0) {
            bw = 6; bh = 4;
        }
        if (room_asset_.header.bg0_stretch) {
            int cols = std::max(1, int(room_asset_.header.width) / VIRTUAL_W);
            int rows = std::max(1, int(room_asset_.header.height) / VIRTUAL_H);
            int cx = std::max(0, std::min(cols - 1, int(cam_x_) / VIRTUAL_W));
            int cy = std::max(0, std::min(rows - 1, int(cam_y_) / VIRTUAL_H));
            int cw = std::max(1, bw / cols);
            int ch = std::max(1, bh / rows);
            int su = std::min(bw - 1, cx * cw);
            int sv = std::min(bh - 1, cy * ch);
            plat_draw_tex_region(room_asset_.header.bg0_tex_id, su, sv, cw, ch,
                                 0.0f, 0.0f, float(VIRTUAL_W), float(VIRTUAL_H),
                                 false, false, 0xFFFFFFFFu);
        } else if (room_asset_.header.bg0_tile_h || room_asset_.header.bg0_tile_v) {
            int ox = room_asset_.header.bg0_tile_h ? (-(int(cam_x_) % bw)) : 0;
            int oy = room_asset_.header.bg0_tile_v ? (-(int(cam_y_) % bh)) : 0;
            int max_x = room_asset_.header.bg0_tile_h ? VIRTUAL_W : bw;
            int max_y = room_asset_.header.bg0_tile_v ? VIRTUAL_H : bh;
            for (int ty = oy; ty < max_y; ty += bh) {
                for (int tx = ox; tx < max_x; tx += bw) {
                    plat_draw_tex_region(room_asset_.header.bg0_tex_id, 0, 0, bw, bh,
                                         float(tx), float(ty), float(bw), float(bh),
                                         false, false, 0xFFFFFFFFu);
                }
            }
        } else {
            // Static background (e.g., rZelda bgZelda)
            float sc = (bw < VIRTUAL_W && bh < VIRTUAL_H) ? float(VIRTUAL_W) / float(bw) : 1.0f;
            float dw = float(bw) * sc;
            float dh = float(bh) * sc;
            plat_draw_tex_region(room_asset_.header.bg0_tex_id, 0, 0, bw, bh,
                                 0.0f, 0.0f, dw, dh, false, false, 0xFFFFFFFFu);
        }
    }

    // 2. Room skybox gradients (BGR->RGBA from *Skybox.gml)
    auto draw_sky_rect = [this](float rx, float ry, float rw, float rh, uint32_t c_top_bgr, uint32_t c_bot_bgr) {
        float sx = rx - cam_x_;
        float sy = ry - cam_y_;
        if (sx + rw < 0 || sx > VIRTUAL_W || sy + rh < 0 || sy > VIRTUAL_H) return;
        plat_draw_rect_grad(sx, sy, rw, rh, gm_bgr_to_rgba(c_top_bgr), gm_bgr_to_rgba(c_bot_bgr));
    };
    if (current_room_id_ == 0) {
        // GuySkybox (rGuy1)
        const uint32_t col1 = 0x641902u;
        const uint32_t col2 = 0xF7D7C3u;
        const uint32_t col3 = 0x000000u;
        draw_sky_rect(0, 784, 800, 256, col1, col2);
        draw_sky_rect(1600, 304, 2400, 256, col1, col2);
        draw_sky_rect(1600, 560, 2400, 48, col2, col2);
        draw_sky_rect(3200, 912, 1600, 256, col1, col2);
        draw_sky_rect(3200, 1168, 1600, 48, col2, col2);
        draw_sky_rect(800, 1088, 800, 128, col2, col3);
        draw_sky_rect(800, 1216, 800, 64, col3, col3);
        draw_sky_rect(4000, 0, 800, 608, col3, col1);
        draw_sky_rect(0, 1696, 800, 128, 0xBECAD6u, 0x000000u);

        if (room_asset_.header.home_college_tex_id >= 0) {
            float hx = 0.0f - cam_x_;
            float hy = 841.0f - cam_y_;
            float hw = 320.0f * 2.5f;
            float hh = 160.0f * 2.5f;
            if (hx + hw >= 0 && hx <= VIRTUAL_W && hy + hh >= 0 && hy <= VIRTUAL_H) {
                plat_draw_tex_region(room_asset_.header.home_college_tex_id, 0, 0, 320, 160,
                                     hx, hy, hw, hh, false, false, gm_bgr_to_rgba(0xB0B0B0u));
            }
        }
    } else if (current_room_id_ == 3) {
        // KraidSkybox (rKraidgiefLair)
        draw_sky_rect(800, 0, 4000, 576, 0xFFFFFFu, 0xC38282u);
        draw_sky_rect(4800, 64, 1600, 544, 0x244E7Du, 0x000000u);
        draw_sky_rect(4800, 608, 800, 608, 0x000000u, 0x00003Fu);
        draw_sky_rect(4800, 1216, 800, 608, 0x00003Fu, 0x000000u);
    } else if (current_room_id_ == 4) {
        // GraveyardSkybox (rGraveyard)
        draw_sky_rect(0, 608, 4000, 608, 0x000000u, 0x8B0000u);
    } else if (current_room_id_ == 6) {
        // FactorySkybox (rFactoryOutskirts)
        draw_sky_rect(0, 608, 1600, 608, 0xFFFFFFu, 0xC07B7Bu);
        draw_sky_rect(0, 1216, 1600, 608, 0xC07B7Bu, 0x000000u);
        draw_sky_rect(0, 2432, 1600, 608, 0x000000u, 0x750000u);
        draw_sky_rect(0, 3040, 1600, 608, 0x750000u, 0x0000FFu);
        draw_sky_rect(4000, 1216, 800, 608, 0x000000u, 0xC07B7Bu);
    } else if (current_room_id_ == 7) {
        // CastlevaniaSkybox (rCastlevania)
        draw_sky_rect(800, 0, 800, 608, 0x000000u, 0x640000u);
        draw_sky_rect(800, 608, 800, 608, 0x640000u, 0x000000u);
    } else if (current_room_id_ == 20) {
        // EndingSkybox (rEnding)
        draw_sky_rect(0, 0, 800, 608, 0x8B0000u, 0x000000u);
        draw_sky_rect(0, 2432, 800, 608, 0x000000u, 0x8B0000u);
        draw_sky_rect(0, 3616, 800, 608, 0x000000u, 0x8B0000u);
    } else if (current_room_id_ == 21) {
        // CreditsSkybox (rCredits)
        draw_sky_rect(0, 768, 1600, 608, 0xF7D7C4u, 0xF7D7C4u);
        draw_sky_rect(0, 1408, 800, 304, 0x651903u, 0x651903u);
        draw_sky_rect(0, 1712, 800, 256, 0x641902u, 0xF7D7C3u);
        draw_sky_rect(0, 1968, 800, 48, 0xF7D7C3u, 0xF7D7C3u);
        draw_sky_rect(832, 1376, 800, 608, 0xBECAD6u, 0xBECAD6u);
        draw_sky_rect(1664, 2880, 800, 608, 0x000000u, 0x640000u);
        draw_sky_rect(1760, 1376, 1600, 608, 0x000000u, 0x8B0000u);
        draw_sky_rect(1792, 2112, 800, 608, 0xFFFFFFu, 0xC38282u);
        draw_sky_rect(2592, 2112, 800, 608, 0x244E7Du, 0x000000u);
        draw_sky_rect(64, 3968, 2400, 228, 0x000000u, 0xFF0000u);
        draw_sky_rect(3168, 3680, 800, 608, 0x000000u, 0x750000u);
        draw_sky_rect(3168, 4288, 800, 163, 0x750000u, 0x0000FFu);
    }

    // 3. Collect culled tiles + instances + player + bullets + particles and depth-sort (desc)
    render_queue_.clear();
    const float cull_l = cam_x_ - 64.0f;
    const float cull_r = cam_x_ + VIRTUAL_W + 64.0f;
    const float cull_t = cam_y_ - 64.0f;
    const float cull_b = cam_y_ + VIRTUAL_H + 64.0f;

    for (size_t i = 0; i < room_asset_.tiles.size(); ++i) {
        if (!tile_alive_[i]) continue;
        const RoomTile& t = room_asset_.tiles[i];
        if (t.x + t.w < cull_l || t.x > cull_r || t.y + t.h < cull_t || t.y > cull_b) continue;
        render_queue_.push_back({t.depth, 0, uint32_t(i)});
    }
    for (size_t i = 0; i < instances_.size(); ++i) {
        const RuntimeInstance& inst = instances_[i];
        if (!inst.exists || !(inst.flags & FLAG_VISIBLE) || inst.sprite_id < 0) continue;
        if (inst.obj_type == OBJ_GUY_SKYBOX || inst.obj_type == OBJ_KRAID_SKYBOX ||
            inst.obj_type == OBJ_GRAVEYARD_SKYBOX || inst.obj_type == OBJ_FACTORY_SKYBOX ||
            inst.obj_type == OBJ_CASTLEVANIA_SKYBOX || inst.obj_type == OBJ_ENDING_SKYBOX ||
            inst.obj_type == OBJ_CREDITS_SKYBOX) continue;
        const SpriteAsset* sa = assets_.get_sprite(inst.sprite_id);
        if (!sa || sa->frames.empty()) continue;
        float dw = float(sa->info.frame_w) * std::fabs(inst.xscale);
        float dh = float(sa->info.frame_h) * std::fabs(inst.yscale);
        float ox = float(sa->info.origin_x) * inst.xscale;
        float oy = float(sa->info.origin_y) * inst.yscale;
        float dx = std::floor(inst.x) - cam_x_ - ((inst.xscale < 0.0f) ? (ox + dw) : ox);
        float dy = std::floor(inst.y) - cam_y_ - ((inst.yscale < 0.0f) ? (oy + dh) : oy);
        if (dx + dw < 0.0f || dx > float(VIRTUAL_W) || dy + dh < 0.0f || dy > float(VIRTUAL_H)) continue;
        render_queue_.push_back({inst.depth, 1, uint32_t(i)});
    }
    if (player_.alive) {
        render_queue_.push_back({-10, 2, 0});
    }
    for (int i = 0; i < MAX_BULLETS; ++i) {
        if (bullets_[i].active) render_queue_.push_back({-11, 3, uint32_t(i)});
    }
    for (int i = 0; i < MAX_ENEMY_BULLETS; ++i) {
        if (enemy_bullets_[i].active) render_queue_.push_back({-12, 5, uint32_t(i)});
    }
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles_[i].active) render_queue_.push_back({int16_t(particles_[i].depth), 4, uint32_t(i)});
    }

    std::sort(render_queue_.begin(), render_queue_.end(),
              [](const RenderItem& a, const RenderItem& b) {
                  if (a.depth != b.depth) return a.depth > b.depth;
                  return a.kind < b.kind;
              });

    auto draw_sprite_at = [this](int spr_id, int frame_idx, float wx, float wy, float xs, float ys) {
        const SpriteAsset* sa = assets_.get_sprite(spr_id);
        if (!sa || sa->frames.empty()) return;
        int fi = frame_idx % int(sa->frames.size());
        if (fi < 0) fi += int(sa->frames.size());
        const SprbFrame& fr = sa->frames[fi];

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

    for (size_t q = 0; q < render_queue_.size(); ++q) {
        const RenderItem& item = render_queue_[q];
        if (item.kind == 0) {
            const RoomTile& t = room_asset_.tiles[item.index];
            plat_draw_tex_region(t.tex_id, t.u, t.v, t.w, t.h,
                                 float(t.x) - cam_x_, float(t.y) - cam_y_,
                                 float(t.w), float(t.h), false, false, 0xFFFFFFFFu);
        } else if (item.kind == 1) {
            const RuntimeInstance& inst = instances_[item.index];
            draw_sprite_at(inst.sprite_id, int(inst.image_index), inst.x, inst.y, inst.xscale, inst.yscale);
        } else if (item.kind == 2) {
            draw_sprite_at(player_.sprite_id, int(player_.image_index), player_.x, player_.y, player_.xscale, 1.0f);
            if (diff_ == 0 && spr_bow_ >= 0) {
                float bx = std::floor(player_.x) - 6.0f * player_.xscale;
                float by = std::floor(player_.y) - 9.0f + ((player_.sprite_id == spr_idle_ && int(player_.image_index) == 3) ? 1.0f : 0.0f);
                draw_sprite_at(spr_bow_, 0, bx, by, player_.xscale, 1.0f);
            }
        } else if (item.kind == 3) {
            const BulletEntity& b = bullets_[item.index];
            draw_sprite_at(spr_bullet_, int(b.image_index), b.x, b.y, 1.0f, 1.0f);
        } else if (item.kind == 4) {
            const ParticleEntity& p = particles_[item.index];
            draw_sprite_at(p.sprite_id, p.frame_idx, p.x, p.y, 1.0f, 1.0f);
        } else if (item.kind == 5) {
            const EnemyBullet& eb = enemy_bullets_[item.index];
            draw_sprite_at(eb.sprite_id, int(eb.image_index), eb.x, eb.y, 1.0f, 1.0f);
        }
    }

    // MoonBigFall (rGuy1 S(5,2)) visual
    if (current_room_id_ == 0 && moon_fall_.active) {
        float mx = moon_fall_.x - cam_x_;
        float my = moon_fall_.y - cam_y_;
        if (mx > -140.0f && mx < VIRTUAL_W + 140.0f && my > -140.0f && my < VIRTUAL_H + 140.0f) {
            plat_draw_rect_grad(mx - 110.0f, my - 80.0f, 220.0f, 160.0f,
                                make_rgba(235, 235, 245, 255), make_rgba(190, 190, 210, 255));
            plat_draw_rect_grad(mx - 80.0f, my - 110.0f, 160.0f, 220.0f,
                                make_rgba(245, 245, 255, 255), make_rgba(200, 200, 220, 255));
            plat_draw_rect_grad(mx - 45.0f, my - 35.0f, 24.0f, 24.0f,
                                make_rgba(30, 30, 40, 255), make_rgba(30, 30, 40, 255));
            plat_draw_rect_grad(mx + 20.0f, my - 35.0f, 24.0f, 24.0f,
                                make_rgba(30, 30, 40, 255), make_rgba(30, 30, 40, 255));
            plat_draw_rect_grad(mx - 40.0f, my + 25.0f, 80.0f, 18.0f,
                                make_rgba(40, 20, 20, 255), make_rgba(40, 20, 20, 255));
        }
    }

    // 4. Game Over overlay (visible after 20 frames, matching gameOver.gml)
    if (game_over_active_ && game_over_timer_ >= 20 && spr_game_over_ >= 0) {
        draw_sprite_at(spr_game_over_, 0, cam_x_ + 400.0f, cam_y_ + 304.0f, 1.0f, 1.0f);
        plat_draw_rect_screen(122, 224, 236, 16, make_rgba(0, 0, 0, 200));
        plat_draw_text_screen(130, 228, "PRESS TRIANGLE / L TO RETRY", make_rgba(255, 220, 220), 1);
    }

    // 5. Screen-space crisp HUD / banners
    if (state_ == STATE_PLAYING) {
        if (saved_toast_timer_ > 0) {
            plat_draw_rect_screen(198, 6, 84, 16, make_rgba(0, 0, 0, 190));
            plat_draw_text_screen(216, 10, "SAVED!", make_rgba(120, 255, 140), 1);
        }
        // Active Boss HP bar (all 8 bosses)
        for (size_t i = 0; i < instances_.size(); ++i) {
            const RuntimeInstance& b = instances_[i];
            if (!b.exists || b.sub_state == 0) continue;
            const char* bname = nullptr;
            int cur_hp = b.hp;
            if (b.obj_type == OBJ_TYSON) {
                bname = "MIKE TYSON";
                cur_hp = (2 - b.phase) * 5 + b.hp;
            } else if (b.obj_type == OBJ_DRACULA_INTRO) {
                bname = "DRACULA";
            } else if (b.obj_type == OBJ_MECHA_BIRDO) {
                bname = "MECHA BIRDO";
            } else if (b.obj_type == OBJ_CLOWN_CAR) {
                bname = (b.phase == 1) ? "BOWSER (PHASE 2)" : "BOWSER";
            } else if (b.obj_type == OBJ_KRAIDGIEF) {
                bname = "KRAIDGIEF";
            } else if (b.obj_type == OBJ_GUY_FIRST) {
                bname = "THE GUY";
            } else if (b.obj_type == OBJ_GUY_HEAD) {
                bname = "THE GUY - HEAD";
            } else if (b.obj_type == OBJ_MOTHER_BRAIN) {
                bname = "MOTHER BRAIN";
            } else if (b.obj_type == OBJ_DRAGON) {
                bname = "MECHA DRAGON";
            }
            if (bname) {
                int max_hp = std::max(1, b.max_hp);
                int bar_w = 180;
                int fill = std::max(0, std::min(bar_w, (cur_hp * bar_w) / max_hp));
                plat_draw_rect_screen(146, 250, 188, 18, make_rgba(0, 0, 0, 210));
                plat_draw_rect_screen(150, 260, bar_w, 5, make_rgba(60, 20, 20, 255));
                if (fill > 0) plat_draw_rect_screen(150, 260, fill, 5, make_rgba(240, 60, 60, 255));
                plat_draw_text_screen(150, 251, bname, make_rgba(255, 230, 180), 1);
                break;
            }
        }
        if (banner_timer_ > 0) {
            int bw = int(banner_text_.size()) * 8 + 16;
            int bx = (PSP_W - bw) / 2;
            plat_draw_rect_screen(bx, 24, bw, 18, make_rgba(0, 0, 0, 210));
            plat_draw_text_screen(bx + 8, 29, banner_text_.c_str(), make_rgba(255, 240, 120), 1);
        }
        if (show_debug_) {
            char hud[128];
            std::snprintf(hud, sizeof(hud), "%s D:%d P:(%.0f,%.0f) %s %.2fMB",
                          room_name_from_id(current_room_id_), deaths_, player_.x, player_.y,
                          (display_mode_ == DISPLAY_LETTERBOX) ? "4:3" : "FULL",
                          float(assets_.total_tex_ram_bytes()) / (1024.0f * 1024.0f));
            plat_draw_rect_screen(2, 2, 476, 12, make_rgba(0, 0, 0, 180));
            plat_draw_text_screen(6, 4, hud, make_rgba(255, 255, 255), 1);
        }
        if (bot_enabled_ || tas_.is_replaying()) {
            int right_edge = (display_mode_ == DISPLAY_LETTERBOX) ? 419 : PSP_W;
            if (tas_.is_replaying()) {
                uint32_t f = tas_.current_frame();
                uint32_t total_sec = f / 50u;
                uint32_t mins = total_sec / 60u;
                uint32_t secs = total_sec % 60u;
                uint32_t tenths = ((f % 50u) * 10u) / 50u;
                char tbuf[32];
                std::snprintf(tbuf, sizeof(tbuf), "TAS %02u:%02u.%u",
                              unsigned(mins), unsigned(secs), unsigned(tenths));
                int tx = right_edge - 106;
                plat_draw_rect_screen(tx, 16, 102, 12, make_rgba(0, 0, 0, 195));
                plat_draw_text_screen(tx + 5, 18, tbuf, make_rgba(255, 230, 100), 1);
            } else {
                int bx = right_edge - 44;
                plat_draw_rect_screen(bx, 16, 40, 12, make_rgba(0, 0, 0, 195));
                plat_draw_text_screen(bx + 8, 18, "BOT", make_rgba(110, 230, 255), 1);
            }
        }
    } else if (state_ == STATE_TITLE) {
        plat_draw_rect_screen(0, 0, PSP_W, PSP_H, make_rgba(8, 10, 20, 220));
        plat_draw_text_screen(88, 28, "I WANNA BE THE GUY", make_rgba(255, 80, 80), 2);
        plat_draw_text_screen(128, 52, "REMASTERED 1.5.3 - PSP PORT", make_rgba(220, 220, 240), 1);
        plat_draw_text_screen(100, 66, "ALL 22 ROOMS + 8 BOSSES + BOSS RUSH", make_rgba(150, 200, 255), 1);

        int y = 82;
        int idx = 0;
        auto item = [&](const char* label) {
            bool sel = (idx == title_cursor_);
            uint32_t col = sel ? make_rgba(255, 255, 100) : make_rgba(200, 200, 210);
            if (sel) plat_draw_text_screen(126, y, ">", col, 1);
            plat_draw_text_screen(142, y, label, col, 1);
            y += 15;
            ++idx;
        };
        if (save_.valid) item("CONTINUE SAVE");
        item("NEW GAME - MEDIUM");
        item("NEW GAME - HARD");
        item("NEW GAME - VERY HARD");
        item("BOSS RUSH (8 BOSSES)");
        item("BOT: BOSS RUSH (8 BOSSES)");
        if (has_story_tas_) item("SPEEDRUN: STORY.TAS");
        if (has_replay_tas_) item("PLAY REPLAY.TAS");
        item((display_mode_ == DISPLAY_LETTERBOX) ? "ASPECT: LETTERBOX (358x272)" : "ASPECT: STRETCH (480x272)");

        plat_draw_text_screen(64, 222, "X/Z:JUMP  []/X:SHOOT  TRI/L:RETRY  START:PAUSE", make_rgba(160, 170, 190), 1);
        plat_draw_text_screen(84, 238, "SELECT/F2: ASPECT   R/F3: DEBUG HUD", make_rgba(140, 150, 170), 1);
        char mem[96];
        std::snprintf(mem, sizeof(mem), "%s | TEX RAM: %.2f MB",
                      plat_name(), float(assets_.total_tex_ram_bytes()) / (1024.0f * 1024.0f));
        int mx = std::max(8, (PSP_W - int(std::strlen(mem)) * 8) / 2);
        plat_draw_text_screen(mx, 254, mem, make_rgba(110, 180, 130), 1);
    } else if (state_ == STATE_PAUSED) {
        plat_draw_rect_screen(124, 42, 232, 188, make_rgba(0, 0, 0, 225));
        plat_draw_text_screen(216, 52, "PAUSED", make_rgba(255, 255, 255), 1);
        const char* opts[6] = {
            "RESUME",
            "RETRY SAVE",
            "BOSS RUSH",
            bot_enabled_ ? "BOT AUTO-PLAY: ON" : "BOT AUTO-PLAY: OFF",
            (display_mode_ == DISPLAY_LETTERBOX) ? "ASPECT: LETTERBOX" : "ASPECT: STRETCH",
            "TITLE MENU"
        };
        for (int i = 0; i < 6; ++i) {
            bool sel = (i == pause_cursor_);
            uint32_t col = sel ? make_rgba(255, 255, 100) : make_rgba(200, 200, 200);
            if (sel) plat_draw_text_screen(142, 74 + i * 18, ">", col, 1);
            plat_draw_text_screen(156, 74 + i * 18, opts[i], col, 1);
        }
        char dline[48];
        std::snprintf(dline, sizeof(dline), "DEATHS: %d  DIFF: %d", deaths_, diff_);
        plat_draw_text_screen(164, 200, dline, make_rgba(180, 180, 200), 1);
    }

    plat_end_frame();
}

} // namespace iwbtgr
