#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#ifdef IWBTGR_PLATFORM_PSP
#include <pspdebug.h>
#include <pspkernel.h>
#endif

#include "core/engine.h"
#ifdef IWBTGR_PLATFORM_WIN32
#include "core/tas_solver.h"
#endif
#include "platform/platform.h"

using namespace iwbtgr;

#ifdef IWBTGR_PLATFORM_WIN32
static int run_headless_test(const std::string& assets_root) {
    std::printf("=== IWBTGR PSP Port Milestone 4 Headless Verification ===\n");
    GameEngine engine;
    if (!engine.init(assets_root, /*skip_title=*/true)) {
        std::fprintf(stderr, "FAIL: engine.init() failed\n");
        return 1;
    }

    float ram_mb = float(engine.assets().total_tex_ram_bytes()) / (1024.0f * 1024.0f);
    std::printf("Streamed %u/%u textures for rGuy1 (%.2f MB active RAM, PSP-1000 friendly: %s)\n",
                unsigned(engine.assets().loaded_texture_count()),
                unsigned(engine.assets().texture_count()),
                ram_mb, (ram_mb < 16.0f) ? "YES" : "NO");
    if (ram_mb >= 16.0f) {
        std::fprintf(stderr, "FAIL: rGuy1 active texture RAM %.2f MB exceeds 16 MB PSP-1000 budget\n", ram_mb);
        return 1;
    }

    // 1. Settle Kid onto starting floor block in rGuy1
    for (int f = 0; f < 45; ++f) engine.step(0);
    std::printf("After settle: player=(%.1f, %.1f) vspeed=%.2f cam=(%.0f, %.0f) alive=%d\n",
                engine.player().x, engine.player().y, engine.player().vspeed,
                engine.cam_x(), engine.cam_y(), engine.player().alive);
    if (!engine.player().alive || std::fabs(engine.player().vspeed) > 0.01f) {
        std::fprintf(stderr, "FAIL: player did not settle cleanly onto floor!\n");
        return 1;
    }

    // Dump Letterbox (358x272 in 480x272) and Stretch (480x272) verification screenshots
    engine.set_display_mode(DISPLAY_LETTERBOX);
    engine.render();
    plat_save_screenshot("screenshot_rGuy1_start.bmp");
    engine.set_display_mode(DISPLAY_STRETCH);
    engine.render();
    plat_save_screenshot("screenshot_rGuy1_stretch.bmp");
    engine.set_display_mode(DISPLAY_LETTERBOX);

    // 2. Test single jump (-8.5 + 0.4 gravity = -8.1 after step)
    float y_ground = engine.player().y;
    engine.step(BTN_JUMP);
    if (engine.player().vspeed > -8.0f || engine.player().vspeed < -8.6f) {
        std::fprintf(stderr, "FAIL: single jump vspeed=%.2f expected ~-8.5\n", engine.player().vspeed);
        return 1;
    }
    std::printf("PASS: single jump vspeed=%.2f (y=%.1f -> %.1f)\n",
                engine.player().vspeed, y_ground, engine.player().y);

    // 3. Test variable jump release (vspeed *= 0.45, magnitude drops from 8.5 to ~3.64)
    float v_before_rel = engine.player().vspeed;
    engine.step(0);
    if (std::fabs(engine.player().vspeed) > std::fabs(v_before_rel) * 0.6f || engine.player().vspeed >= 0.0f) {
        std::fprintf(stderr, "FAIL: jump release did not cut upward velocity (before=%.2f after=%.2f)\n",
                     v_before_rel, engine.player().vspeed);
        return 1;
    }
    std::printf("PASS: variable jump release cut vspeed %.2f -> %.2f\n",
                v_before_rel, engine.player().vspeed);

    // 4. Test double jump (-7.0)
    engine.step(BTN_JUMP);
    if (engine.player().vspeed > -6.5f || engine.player().vspeed < -7.5f || engine.player().djump) {
        std::fprintf(stderr, "FAIL: double jump vspeed=%.2f djump=%d\n",
                     engine.player().vspeed, engine.player().djump);
        return 1;
    }
    std::printf("PASS: double jump vspeed=%.2f (djump consumed)\n", engine.player().vspeed);

    // 5. Test shooting
    engine.step(BTN_SHOOT);
    if (engine.active_bullets() < 1) {
        std::fprintf(stderr, "FAIL: bullet did not spawn on BTN_SHOOT\n");
        return 1;
    }
    std::printf("PASS: bullet spawned (active=%d)\n", engine.active_bullets());

    // 6. Test save point (saveVeryHard at 2464, 1248) via shooting near it
    engine.set_player_pos_for_test(2464.0f, 1260.0f);
    engine.step(0);
    engine.step(BTN_SHOOT);
    if (!engine.has_save()) {
        std::fprintf(stderr, "FAIL: shooting near saveVeryHard did not create save.dat\n");
        return 1;
    }
    std::printf("PASS: save point activated & save.dat written\n");

    // 7. Test FirstRoomSpike trigger (0007E8B1 at 2382,1436, w=724, h=5 -> activates spike 0024B048 & barrier 001DCF43)
    engine.set_player_pos_for_test(2600.0f, 1435.0f);
    engine.step(0);
    const RuntimeInstance* spk = engine.find_instance_by_hex(0x0024B048u);
    if (!spk || !spk->active) {
        std::fprintf(stderr, "FAIL: FirstRoomSpike 0024B048 did not activate from trigger 0007E8B1\n");
        return 1;
    }
    std::printf("PASS: FirstRoomSpike trap trigger activated cleanly (alarm0=%d)\n", spk->alarm[0]);

    // 8. Test hazard death + blood/gibs + gameOver + retry
    int deaths_before = engine.deaths();
    // Place Kid directly on spikeUp inside rGuy1 (find one dynamically)
    bool tested_death = false;
    engine.set_player_pos_for_test(2577.0f, 1424.0f);
    for (uint32_t h = 0x00000000u; !tested_death && h < 1; ++h) {
        // Check a known spike position from FirstRoomSpike hitting or falling out of room
        engine.set_player_pos_for_test(2577.0f, 2520.0f);
        engine.step(0);
        if (!engine.player().alive && engine.deaths() == deaths_before + 1 && engine.active_particles() > 0) {
            tested_death = true;
        }
    }
    if (!tested_death) {
        std::fprintf(stderr, "FAIL: kill_player / blood / gameOver failed\n");
        return 1;
    }
    for (int f = 0; f < 22; ++f) engine.step(0);
    engine.render();
    plat_save_screenshot("screenshot_rGuy1_gameover.bmp");
    std::printf("PASS: death triggered (deaths=%d, particles=%d, gameOver=%d)\n",
                engine.deaths(), engine.active_particles(), engine.game_over_active());

    // Retry from save
    engine.step(BTN_RESTART);
    if (!engine.player().alive || engine.game_over_active()) {
        std::fprintf(stderr, "FAIL: BTN_RESTART did not respawn Kid cleanly\n");
        return 1;
    }
    std::printf("PASS: BTN_RESTART respawned Kid at (%.1f, %.1f)\n",
                engine.player().x, engine.player().y);

    // Milestone 5: load all 21 additional rooms (22 total: rGuy1..rCredits) + verify boss AI
    const int test_rooms[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21};
    const char* shot_names[] = {
        "screenshot_rMegaman.bmp",
        "screenshot_rZelda.bmp",
        "screenshot_rKraidgiefLair.bmp",
        "screenshot_rGraveyard.bmp",
        nullptr,
        nullptr,
        nullptr,
        "screenshot_rGuyEntrance.bmp",
        "screenshot_rGuyRoad.bmp",
        "screenshot_rBowserBoss.bmp",
        nullptr,
        "screenshot_rDraculaBoss.bmp",
        "screenshot_rMechaBirdoBoss.bmp",
        nullptr,
        nullptr,
        "screenshot_rGuyFortress2.bmp",
        "screenshot_rGuyTower.bmp",
        "screenshot_rGuyBoss.bmp",
        "screenshot_rBossRush.bmp",
        "screenshot_rEnding.bmp",
        "screenshot_rCredits.bmp"
    };
    for (int ri = 0; ri < 21; ++ri) {
        int rid = test_rooms[ri];
        if (!engine.change_room(rid, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true)) {
            std::fprintf(stderr, "FAIL: change_room(%s) failed\n", room_name_from_id(rid));
            return 1;
        }
        engine.step(0);
        engine.render();
        if (shot_names[ri]) plat_save_screenshot(shot_names[ri]);
        std::printf("PASS: loaded %s (%ux%u, %u tiles, %u insts, %u/%u tex, %.2f MB)\n",
                    room_name_from_id(rid),
                    unsigned(engine.current_room().header.width),
                    unsigned(engine.current_room().header.height),
                    unsigned(engine.current_room().tiles.size()),
                    unsigned(engine.current_room().instances.size()),
                    unsigned(engine.assets().loaded_texture_count()),
                    unsigned(engine.assets().texture_count()),
                    float(engine.assets().total_tex_ram_bytes()) / (1024.0f * 1024.0f));
    }

    auto count_obj = [&](uint16_t ot) {
        int c = 0;
        const auto& insts = engine.instances();
        for (size_t i = 0; i < insts.size(); ++i) {
            if (insts[i].exists && insts[i].obj_type == ot) ++c;
        }
        return c;
    };

    // Verify Dracula boss AI (DraculaIntro + DracGlass -> teleport + 6-attack GM8.2 table)
    engine.change_room(12, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.step(BTN_SKIP);
    if (count_obj(OBJ_DRAC_GLASS) < 1) {
        std::fprintf(stderr, "FAIL: DraculaIntro did not throw DracGlass on skip\n");
        return 1;
    }
    for (int f = 0; f < 25; ++f) engine.step(BTN_LEFT);
    bool drac_attacked = false;
    for (int f = 0; f < 280; ++f) {
        engine.step(0);
        if (engine.active_enemy_bullets() >= 1 || count_obj(OBJ_DRAC_SPIRAL) >= 1) {
            drac_attacked = true;
            break;
        }
    }
    if (!drac_attacked) {
        std::fprintf(stderr, "FAIL: Dracula boss did not fire projectiles (alive=%d, p=(%.0f,%.0f))\n",
                     engine.player().alive ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rDracula_fight.bmp");
    std::printf("PASS: Dracula boss AI active (enemy_bullets=%d, spirals=%d)\n",
                engine.active_enemy_bullets(), count_obj(OBJ_DRAC_SPIRAL));

    // Verify Mecha Birdo AI (room 13): walkable MechaEgg spawn + solid cloud floor keeps Kid alive
    engine.change_room(13, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    bool birdo_egg = false;
    for (int f = 0; f < 420; ++f) {
        engine.step(0);
        if (count_obj(OBJ_MECHA_EGG) >= 1) {
            birdo_egg = true;
            break;
        }
    }
    if (!engine.player().alive) {
        std::fprintf(stderr, "FAIL: Kid died in rMechaBirdoBoss (y=%.1f)\n", engine.player().y);
        return 1;
    }
    if (!birdo_egg) {
        std::fprintf(stderr, "FAIL: Mecha Birdo did not spawn MechaEgg\n");
        return 1;
    }
    // Verify Kid turnaround next to left wall (x=-32..0) does not stick/embed
    engine.set_player_pos_for_test(6.0f, 520.0f);
    engine.step(BTN_LEFT);
    float x_wall = engine.player().x;
    engine.step(BTN_RIGHT);
    if (engine.player().x <= x_wall + 1.0f) {
        std::fprintf(stderr, "FAIL: Kid stuck against wall on turnaround (%.2f -> %.2f)\n",
                     x_wall, engine.player().x);
        return 1;
    }
    std::printf("PASS: wall turnaround clean (%.2f -> %.2f)\n", x_wall, engine.player().x);
    engine.render();
    plat_save_screenshot("screenshot_rMechaBirdo_fight.bmp");
    std::printf("PASS: Mecha Birdo boss AI active & Kid alive (eggs=%d, y=%.1f)\n",
                count_obj(OBJ_MECHA_EGG), engine.player().y);

    // Verify Bowser / ClownCar AI (room 10): pBowserSwoosh -> pBowserDash -> BowserBomb
    engine.change_room(10, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.step(BTN_SKIP);
    bool bowser_bombed = false;
    for (int f = 0; f < 750; ++f) {
        engine.step(0);
        if (count_obj(OBJ_BOWSER_BOMB) >= 1 || count_obj(OBJ_BOWSER_EXPLOSION) >= 1) {
            bowser_bombed = true;
            break;
        }
    }
    if (!bowser_bombed) {
        std::fprintf(stderr, "FAIL: Bowser did not drop BowserBomb\n");
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rBowser_fight.bmp");
    std::printf("PASS: Bowser boss AI active (bombs=%d, explosions=%d)\n",
                count_obj(OBJ_BOWSER_BOMB), count_obj(OBJ_BOWSER_EXPLOSION));

    // Verify Kraidgief dynamic spawn + intro rise + Phase 0 chop/punch debris (room 11)
    engine.change_room(11, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.set_player_pos_for_test(48.0f, 640.0f);
    for (int f = 0; f < 60; ++f) engine.step(0);
    engine.step(BTN_SKIP);
    bool kg_attacked = false;
    for (int f = 0; f < 300; ++f) {
        engine.step(0);
        if (engine.active_enemy_bullets() >= 1) {
            kg_attacked = true;
            break;
        }
    }
    if (!kg_attacked) {
        std::fprintf(stderr, "FAIL: Kraidgief did not fire projectiles (alive=%d, p=(%.0f,%.0f))\n",
                     engine.player().alive ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rKraidgief_fight.bmp");
    std::printf("PASS: Kraidgief boss AI active (enemy_bullets=%d)\n", engine.active_enemy_bullets());

    // Verify The Guy Phase 1 AI (room 18)
    engine.change_room(18, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.step(BTN_SKIP);
    bool guy_attacked = false;
    for (int f = 0; f < 220; ++f) {
        engine.step(0);
        if (engine.active_enemy_bullets() >= 1 || count_obj(OBJ_GUY_FIRE_PILLAR) >= 1) {
            guy_attacked = true;
            break;
        }
    }
    if (!guy_attacked) {
        std::fprintf(stderr, "FAIL: The Guy (Phase 1) did not attack\n");
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rGuyBoss_fight.bmp");
    std::printf("PASS: The Guy Phase 1 AI active (enemy_bullets=%d, pillars=%d)\n",
                engine.active_enemy_bullets(), count_obj(OBJ_GUY_FIRE_PILLAR));

    // Verify Mother Brain AI (rMetroid, room 5, inside Mother Brain's screen 0..800, 1216..1824)
    engine.change_room(5, true, 632.0f, true, 1520.0f, 0.0f, 0.0f, false);
    bool mb_attacked = false;
    for (int f = 0; f < 160; ++f) {
        engine.step(0);
        if (engine.active_enemy_bullets() >= 1) {
            mb_attacked = true;
            break;
        }
    }
    if (!mb_attacked) {
        std::fprintf(stderr, "FAIL: Mother Brain did not fire projectiles (alive=%d, p=(%.0f,%.0f))\n",
                     engine.player().alive ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rMotherBrain_fight.bmp");
    std::printf("PASS: Mother Brain boss AI active (enemy_bullets=%d)\n", engine.active_enemy_bullets());

    // Verify AscentSpeedMod in rGuyTower (room 17): speeds up active AscentPlatform vspeed by -1
    engine.change_room(17, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    int mods_before = count_obj(OBJ_ASCENT_SPEED_MOD);
    if (mods_before != 2) {
        std::fprintf(stderr, "FAIL: expected 2 AscentSpeedMod in rGuyTower, got %d\n", mods_before);
        return 1;
    }
    // Activate AscentPlatform and touch first AscentSpeedMod at (32, 1824)
    RuntimeInstance* ap_mod = engine.find_instance_by_hex_mut(0x00105340u);
    if (ap_mod) {
        ap_mod->active = true;
        ap_mod->vspeed = -1.0f;
    }
    engine.set_player_pos_for_test(40.0f, 1830.0f);
    engine.step(0);
    int mods_after = count_obj(OBJ_ASCENT_SPEED_MOD);
    float ap_vspd = ap_mod ? ap_mod->vspeed : 0.0f;
    if (mods_after != 1 || ap_vspd > -1.9f) {
        std::fprintf(stderr, "FAIL: AscentSpeedMod did not accelerate AscentPlatform (mods=%d, vspeed=%.2f)\n",
                     mods_after, ap_vspd);
        return 1;
    }
    std::printf("PASS: AscentSpeedMod accelerated AscentPlatform (mods=%d->%d, vspeed=%.2f)\n",
                mods_before, mods_after, ap_vspd);

    // Verify musicChanger objects loaded in rMetroid (room 5) + audio volume API
    engine.change_room(5, true, 632.0f, true, 1520.0f, 0.0f, 0.0f, false);
    if (count_obj(OBJ_MUSIC_CHANGER) != 5) {
        std::fprintf(stderr, "FAIL: expected 5 musicChanger in rMetroid, got %d\n",
                     count_obj(OBJ_MUSIC_CHANGER));
        return 1;
    }
    plat_set_bgm_volume(60);
    plat_set_sfx_volume(90);
    if (plat_get_bgm_volume() != 60 || plat_get_sfx_volume() != 90) {
        std::fprintf(stderr, "FAIL: audio volume API mismatch (%d, %d)\n",
                     plat_get_bgm_volume(), plat_get_sfx_volume());
        return 1;
    }
    plat_set_bgm_volume(70);
    plat_set_sfx_volume(80);
    std::printf("PASS: musicChanger (5 in rMetroid) & audio volume API verified\n");

    // Verify Mecha Dragon AI (rGuyRoad, room 9)
    engine.change_room(9, true, 23680.0f, true, 480.0f, 0.0f, 0.0f, false);
    bool dragon_fired = false;
    for (int f = 0; f < 220; ++f) {
        engine.step(0);
        if (engine.active_enemy_bullets() >= 1) {
            dragon_fired = true;
            break;
        }
    }
    if (!dragon_fired) {
        std::fprintf(stderr, "FAIL: Mecha Dragon did not fire projectiles (alive=%d, p=(%.0f,%.0f))\n",
                     engine.player().alive ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_rDragon_fight.bmp");
    std::printf("PASS: Mecha Dragon boss AI active (enemy_bullets=%d)\n", engine.active_enemy_bullets());

    // Verify Mike Tyson boss AI (rGuy1, room 0, arena x=3200..4000)
    engine.change_room(0, true, 3264.0f, true, 300.0f, 0.0f, 0.0f, false);
    const RuntimeInstance* tyson = engine.find_instance_by_hex(0x001D9703u);
    engine.step(BTN_SKIP);
    for (int f = 0; f < 470; ++f) {
        if (tyson && std::fabs(engine.player().x - tyson->x) < 120.0f) {
            float safe_x = (tyson->x < 3600.0f) ? 3936.0f : 3264.0f;
            engine.set_player_pos_for_test(safe_x, 300.0f);
        }
        engine.step(0);
    }
    if (!engine.player().alive) {
        std::fprintf(stderr, "FAIL: Kid died in Mike Tyson arena (p=(%.0f,%.0f))\n",
                     engine.player().x, engine.player().y);
        return 1;
    }
    if (engine.active_enemy_bullets() < 1) {
        std::fprintf(stderr, "FAIL: Mike Tyson did not fire projectiles (alive=%d, p=(%.0f,%.0f))\n",
                     engine.player().alive ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    std::printf("PASS: Mike Tyson boss AI active & arena solid (enemy_bullets=%d, p=(%.0f,%.0f))\n",
                engine.active_enemy_bullets(), engine.player().x, engine.player().y);

    // Verify negative-scale bodies_collide accuracy (sprBlockNise 0x0000BF30 at 4768,1600 yscale=-1)
    const RuntimeInstance* neg_inst = engine.find_instance_by_hex(0x0000BF30u);
    int mask_id = engine.assets().find_sprite("sprMask");
    if (!neg_inst || mask_id < 0) {
        std::fprintf(stderr, "FAIL: negative-scale test instance 0x0000BF30 or sprMask missing\n");
        return 1;
    }
    CollBody nb = {neg_inst->x, neg_inst->y, neg_inst->xscale, neg_inst->yscale, neg_inst->sprite_id, 0};
    CollBody pb_hit = {4784.0f, 1580.0f, 1.0f, 1.0f, mask_id, 0};
    CollBody pb_miss = {4784.0f, 1616.0f, 1.0f, 1.0f, mask_id, 0};
    if (!bodies_collide(engine.assets(), pb_hit, nb) || bodies_collide(engine.assets(), pb_miss, nb)) {
        std::fprintf(stderr, "FAIL: negative-scale bodies_collide mismatch\n");
        return 1;
    }
    std::printf("PASS: negative-scale collision bounds exact\n");

    // Verify rGuyEntrance EntranceTele (0x000E067C) locks without 6 orbs and unlocks with all 6
    engine.set_boss_orbs_for_test(0);
    engine.change_room(8, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    const RuntimeInstance* tele_locked = engine.find_instance_by_hex(0x000E067Cu);
    if (!tele_locked || tele_locked->warp_room_id != -1) {
        std::fprintf(stderr, "FAIL: EntranceTele should be locked without 6 boss orbs (warp=%d)\n",
                     tele_locked ? int(tele_locked->warp_room_id) : -999);
        return 1;
    }
    engine.set_boss_orbs_for_test(ORB_TYSON | ORB_MOTHER | ORB_BOWSER | ORB_BIRDO | ORB_DRACULA | ORB_KRAIDGIEF);
    engine.change_room(0, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.change_room(8, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    const RuntimeInstance* tele_open = engine.find_instance_by_hex(0x000E067Cu);
    if (!tele_open || tele_open->warp_room_id != 9) {
        std::fprintf(stderr, "FAIL: EntranceTele should unlock rGuyRoad (9) with 6 boss orbs (warp=%d)\n",
                     tele_open ? int(tele_open->warp_room_id) : -999);
        return 1;
    }
    engine.set_boss_orbs_for_test(0);
    std::printf("PASS: EntranceTele orb gate verified (locked=-1, unlocked=9)\n");

    // Milestone 6: verify newly mapped objects & parsed triggers
    // 1. yellowallL in rGuyRoad (room 9) maps to OBJ_WALLJUMP_L and engages Kid wall-slide
    engine.change_room(9, true, 3909.0f, true, 428.0f, 0.0f, 0.0f, false);
    const RuntimeInstance* yl = engine.find_instance_by_hex(0x000DE5DAu);
    if (!yl || yl->obj_type != OBJ_WALLJUMP_L) {
        std::fprintf(stderr, "FAIL: yellowallL 0x000DE5DA missing or wrong obj_type (%d)\n",
                     yl ? int(yl->obj_type) : -1);
        return 1;
    }
    engine.set_player_pos_for_test(3909.0f, 428.0f);
    engine.step(0);
    if (!engine.player().hang) {
        std::fprintf(stderr, "FAIL: yellowallL did not engage Kid wall-slide (hang=%d, p=(%.1f,%.1f))\n",
                     engine.player().hang ? 1 : 0, engine.player().x, engine.player().y);
        return 1;
    }
    std::printf("PASS: yellowallL wall-slide engaged (0x000DE5DA, type=%d)\n", int(yl->obj_type));

    // 2. ShootyBarrier in rMetroid (room 5) shatters after 20 bullet hits (4 frames / 0.2 per hit, dmg=1)
    engine.change_room(5, true, 1310.0f, true, 1504.0f, 0.0f, 0.0f, false);
    const RuntimeInstance* sb = engine.find_instance_by_hex(0x0035A517u);
    if (!sb || !sb->exists || sb->obj_type != OBJ_SHOOTY_BARRIER) {
        std::fprintf(stderr, "FAIL: ShootyBarrier 0x0035A517 missing in rMetroid\n");
        return 1;
    }
    for (int shot = 0; shot < 22 && sb->exists; ++shot) {
        engine.set_player_pos_for_test(1310.0f, 1504.0f);
        engine.step(BTN_RIGHT);
        engine.step(BTN_SHOOT);
        for (int wf = 0; wf < 5; ++wf) {
            engine.set_player_pos_for_test(1310.0f, 1504.0f);
            engine.step(0);
        }
    }
    if (sb->exists) {
        std::fprintf(stderr, "FAIL: ShootyBarrier 0x0035A517 did not shatter after bullets (img=%.2f)\n",
                     sb->image_index);
        return 1;
    }
    std::printf("PASS: ShootyBarrier shattered cleanly after bullet hits\n");

    // 3. BlownEntrance in rMegaman (room 1) absent without ORB_MOTHER, present with ORB_MOTHER
    engine.set_boss_orbs_for_test(0);
    engine.change_room(1, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    const RuntimeInstance* be_absent = engine.find_instance_by_hex(0x00163C00u);
    if (!be_absent || be_absent->exists) {
        std::fprintf(stderr, "FAIL: BlownEntrance 0x00163C00 should be absent without ORB_MOTHER\n");
        return 1;
    }
    engine.set_boss_orbs_for_test(ORB_MOTHER);
    engine.change_room(0, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.change_room(1, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    const RuntimeInstance* be_present = engine.find_instance_by_hex(0x00163C00u);
    if (!be_present || !be_present->exists) {
        std::fprintf(stderr, "FAIL: BlownEntrance 0x00163C00 should be present with ORB_MOTHER\n");
        return 1;
    }
    engine.set_boss_orbs_for_test(0);
    std::printf("PASS: BlownEntrance orb-gated presence verified\n");

    // 4. AscentPlatform in rGuyTower (room 17) activates and moves upward when Kid stands on it
    engine.change_room(17, true, 200.0f, true, 2966.0f, 0.0f, 0.0f, false);
    const RuntimeInstance* ap = engine.find_instance_by_hex(0x00105340u);
    if (!ap || ap->obj_type != OBJ_ASCENT_PLATFORM) {
        std::fprintf(stderr, "FAIL: AscentPlatform 0x00105340 missing in rGuyTower\n");
        return 1;
    }
    for (int f = 0; f < 10; ++f) engine.step(0);
    if (!ap->active || ap->vspeed >= 0.0f) {
        std::fprintf(stderr, "FAIL: AscentPlatform did not activate upward (active=%d, vspeed=%.2f, p=(%.1f,%.1f))\n",
                     ap->active ? 1 : 0, ap->vspeed, engine.player().x, engine.player().y);
        return 1;
    }
    std::printf("PASS: AscentPlatform activated upward (vspeed=%.2f)\n", ap->vspeed);

    // 5. rGuyRoad warp trigger 0x002F5B89 transitions to rGuyFortress1 (14) with ORB_DRAGON
    engine.set_boss_orbs_for_test(ORB_DRAGON);
    engine.change_room(9, true, 22856.0f, true, 300.0f, 0.0f, 0.0f, false);
    engine.step(0);
    if (engine.current_room_id() != 14) {
        std::fprintf(stderr, "FAIL: rGuyRoad trigger 0x002F5B89 did not warp to rGuyFortress1 with ORB_DRAGON (room=%d)\n",
                     engine.current_room_id());
        return 1;
    }
    engine.set_boss_orbs_for_test(0);
    std::printf("PASS: rGuyRoad dragon-orb trigger warped to rGuyFortress1 (room 14)\n");

    // Phase 3: verify 3 save slots, Impossible difficulty (diff=3), and secret item + trophy unlocks
    engine.set_secrets_mask_for_test(0);
    engine.change_room(0, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    int secrets_before = count_obj(OBJ_SECRET_ITEM);
    int trophies_before = count_obj(OBJ_SECRET_TROPHY);
    if (secrets_before != 1 || trophies_before != 0) {
        std::fprintf(stderr, "FAIL: rGuy1 secrets/trophies mismatch before unlock (secrets=%d trophies=%d)\n",
                     secrets_before, trophies_before);
        return 1;
    }
    // Touch secret1 at (390, 490) in rGuy1
    engine.set_player_pos_for_test(390.0f, 490.0f);
    engine.step(0);
    if ((engine.secrets_mask() & 1u) == 0 || count_obj(OBJ_SECRET_ITEM) != 0) {
        std::fprintf(stderr, "FAIL: secret1 did not unlock on touch (mask=0x%02x)\n",
                     unsigned(engine.secrets_mask()));
        return 1;
    }
    // Reload rGuy1: secret1 stays gone, secret1trophy now appears
    engine.change_room(1, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    engine.change_room(0, false, 0.0f, false, 0.0f, 0.0f, 0.0f, true);
    if (count_obj(OBJ_SECRET_ITEM) != 0 || count_obj(OBJ_SECRET_TROPHY) != 1) {
        std::fprintf(stderr, "FAIL: secret1trophy did not appear after secret1 unlock (secrets=%d trophies=%d)\n",
                     count_obj(OBJ_SECRET_ITEM), count_obj(OBJ_SECRET_TROPHY));
        return 1;
    }
    engine.set_secrets_mask_for_test(0);
    std::printf("PASS: secret1 collection & secret1trophy unlock verified\n");

    // Verify Impossible mode (diff=3) removes all save points in rGuy1
    engine.start_new_game(3);
    int total_saves = count_obj(OBJ_SAVE_MEDIUM) + count_obj(OBJ_SAVE_HARD) + count_obj(OBJ_SAVE_VERY_HARD);
    if (engine.diff() != 3 || total_saves != 0) {
        std::fprintf(stderr, "FAIL: Impossible mode (diff=3) should have 0 save points (diff=%d saves=%d)\n",
                     engine.diff(), total_saves);
        return 1;
    }
    std::printf("PASS: Impossible mode (diff=3) removes all save points\n");

    // Verify 3 save slots independence (slot 1 save + delete without touching slot 0)
    engine.select_save_slot(1);
    engine.start_new_game(1);
    engine.set_player_pos_for_test(2464.0f, 1260.0f);
    engine.step(0);
    engine.step(BTN_SHOOT);
    if (!engine.slot_save(1).valid || engine.slot_save(1).diff != 1) {
        std::fprintf(stderr, "FAIL: save slot 2 did not persist save (valid=%d diff=%d)\n",
                     int(engine.slot_save(1).valid), int(engine.slot_save(1).diff));
        return 1;
    }
    engine.delete_save_slot(1);
    if (engine.slot_save(1).valid) {
        std::fprintf(stderr, "FAIL: delete_save_slot(1) did not clear slot 2\n");
        return 1;
    }
    engine.select_save_slot(0);
    std::printf("PASS: 3-slot save & delete verified\n");

    // Batch 1 verification: rZelda (OldMan, Sword, Fire, Hearts) + rMetroid enemies + Full Tourian Escape
    {
        engine.change_room(2, true, 400.0f, true, 480.0f, 0.0f, 0.0f, false);
        int z_old = count_obj(OBJ_ZELDA_OLD_MAN);
        int z_swd = count_obj(OBJ_ZELDA_SWORD);
        int z_fir = count_obj(OBJ_ZELDA_FIRE);
        int z_hrt = count_obj(OBJ_ZELDA_HEARTS);
        if (z_old < 1 || z_swd < 1 || z_fir < 2 || z_hrt < 1) {
            std::fprintf(stderr, "FAIL: rZelda Batch 1 objects missing (old=%d swd=%d fir=%d hrt=%d)\n",
                         z_old, z_swd, z_fir, z_hrt);
            return 1;
        }
        float fire_xs0 = 0.0f;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && inst.obj_type == OBJ_ZELDA_FIRE) { fire_xs0 = inst.xscale; break; }
        }
        for (int f = 0; f < 12; ++f) engine.step(0);
        int old_chars = 0;
        float fire_xs1 = 0.0f;
        float swd_x = 0.0f, swd_y = 0.0f;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && inst.obj_type == OBJ_ZELDA_OLD_MAN) old_chars = inst.sub_state;
            if (inst.exists && inst.obj_type == OBJ_ZELDA_FIRE && fire_xs1 == 0.0f) fire_xs1 = inst.xscale;
            if (inst.exists && inst.obj_type == OBJ_ZELDA_SWORD) { swd_x = inst.x; swd_y = inst.y; }
        }
        if (old_chars <= 0 || fire_xs0 * fire_xs1 >= 0.0f) {
            std::fprintf(stderr, "FAIL: rZelda typewriter/fire check failed (chars=%d xs=%.2f->%.2f)\n",
                         old_chars, fire_xs0, fire_xs1);
            return 1;
        }
        engine.set_player_pos_for_test(swd_x, swd_y);
        engine.step(0);
        if (engine.player().alive) {
            std::fprintf(stderr, "FAIL: ZeldaSword did not kill Kid in Story Mode\n");
            return 1;
        }
        std::printf("PASS: Batch 1 rZelda verified (OldMan chars=%d, Fire flip, Sword trap)\n", old_chars);

        // rMetroid enemies + Skwee/Crawler bullet freeze + Full Tourian Escape
        engine.change_room(5, true, 632.0f, true, 1520.0f, 0.0f, 0.0f, false);
        int n_turret = count_obj(OBJ_TOURIAN_TURRET);
        int n_disp = count_obj(OBJ_SPAGHETTIOS_DISPENSER);
        int n_skwee = count_obj(OBJ_SKWEE);
        int n_crawler = count_obj(OBJ_CRAWLER);
        int n_mbplat = count_obj(OBJ_MOTHER_BRAIN_PLATFORM);
        if (n_turret != 10 || n_disp != 14 || n_skwee != 4 || n_crawler != 2 || n_mbplat != 1) {
            std::fprintf(stderr, "FAIL: rMetroid Batch 1 counts wrong (turret=%d disp=%d skwee=%d crawler=%d plat=%d)\n",
                         n_turret, n_disp, n_skwee, n_crawler, n_mbplat);
            return 1;
        }
        // Test bullet-freezing Skwee into a solid walkable block
        uint32_t sk_hex = 0;
        float sk_x = 0.0f, sk_y = 0.0f;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && inst.obj_type == OBJ_SKWEE) {
                sk_hex = inst.hex_id; sk_x = inst.x; sk_y = inst.y; break;
            }
        }
        engine.set_player_pos_for_test(sk_x - 28.0f, sk_y + 14.0f);
        engine.step(BTN_RIGHT | BTN_SHOOT);
        for (int f = 0; f < 10; ++f) engine.step(0);
        const RuntimeInstance* sk_after = engine.find_instance_by_hex(sk_hex);
        if (!sk_after || sk_after->sub_state != 4 || !(sk_after->flags & FLAG_SOLID) || (sk_after->flags & FLAG_KILLER)) {
            std::fprintf(stderr, "FAIL: Skwee did not freeze into solid block on bullet hit (s=%d flags=0x%x)\n",
                         sk_after ? sk_after->sub_state : -1, sk_after ? int(sk_after->flags) : 0);
            return 1;
        }
        // Test bullet-freezing Crawler into a solid walkable block
        uint32_t cr_hex = 0;
        float cr_x = 0.0f, cr_y = 0.0f;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && inst.obj_type == OBJ_CRAWLER) {
                cr_hex = inst.hex_id; cr_x = inst.x; cr_y = inst.y; break;
            }
        }
        engine.set_player_pos_for_test(cr_x - 28.0f, cr_y);
        engine.step(BTN_RIGHT | BTN_SHOOT);
        for (int f = 0; f < 10; ++f) engine.step(0);
        const RuntimeInstance* cr_after = engine.find_instance_by_hex(cr_hex);
        if (!cr_after || cr_after->sub_state != 1 || !(cr_after->flags & FLAG_SOLID) || (cr_after->flags & FLAG_KILLER)) {
            std::fprintf(stderr, "FAIL: Crawler did not freeze into solid block on bullet hit (s=%d flags=0x%x)\n",
                         cr_after ? cr_after->sub_state : -1, cr_after ? int(cr_after->flags) : 0);
            return 1;
        }
        // Test Full Tourian Escape transition on Mother Brain death in Story Mode
        engine.change_room(5, true, 632.0f, true, 1520.0f, 0.0f, 0.0f, false);
        uint32_t mb_hex = 0, plat_hex = 0;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && inst.obj_type == OBJ_MOTHER_BRAIN) mb_hex = inst.hex_id;
            if (inst.exists && inst.obj_type == OBJ_MOTHER_BRAIN_PLATFORM) plat_hex = inst.hex_id;
        }
        RuntimeInstance* mb_mut = engine.find_instance_by_hex_mut(mb_hex);
        if (mb_mut) { mb_mut->sub_state = 2; mb_mut->timer = 29; mb_mut->hp = 0; }
        engine.step(0);
        engine.step(0);
        const RuntimeInstance* mb_esc = engine.find_instance_by_hex(mb_hex);
        const RuntimeInstance* plat_esc = engine.find_instance_by_hex(plat_hex);
        if (!mb_esc || mb_esc->sub_state != 3 || mb_esc->timer < 2990 ||
            count_obj(OBJ_TOURIAN_TURRET) != 0 || count_obj(OBJ_SPAGHETTIOS_DISPENSER) != 0 ||
            !plat_esc || plat_esc->vspeed <= 0.0f) {
            std::fprintf(stderr, "FAIL: Full Tourian Escape transition failed (mb_s=%d tm=%d tur=%d disp=%d plat_vy=%.2f)\n",
                         mb_esc ? mb_esc->sub_state : -1, mb_esc ? mb_esc->timer : -1,
                         count_obj(OBJ_TOURIAN_TURRET), count_obj(OBJ_SPAGHETTIOS_DISPENSER),
                         plat_esc ? plat_esc->vspeed : 0.0f);
            return 1;
        }
        std::printf("PASS: Batch 1 rMetroid verified (Skwee/Crawler freeze + Tourian Escape timer=%d, plat_vy=%.2f)\n",
                    mb_esc->timer, plat_esc->vspeed);
    }

    // Batch 2 verification: remaining traps, enemies, and room gimmicks
    {
        auto find_first_obj = [&](int obj_type) -> const RuntimeInstance* {
            for (const auto& inst : engine.instances()) {
                if (inst.exists && inst.obj_type == obj_type) return &inst;
            }
            return nullptr;
        };

        // 1. rCastlevania (7): MedusaMaker -> spawns MedusaHead, bullet kills MedusaHead
        engine.change_room(7, true, 160.0f, true, 100.0f, 0.0f, 0.0f, false);
        int n_mm = count_obj(OBJ_MEDUSA_MAKER);
        int n_mmod = count_obj(OBJ_MEDUSA_MODIFIER);
        if (n_mm < 1 || n_mmod < 1) {
            std::fprintf(stderr, "FAIL: rCastlevania Batch 2 missing (mm=%d mmod=%d)\n", n_mm, n_mmod);
            return 1;
        }
        const RuntimeInstance* mm = find_first_obj(OBJ_MEDUSA_MAKER);
        engine.set_player_pos_for_test(mm->x + 120.0f, mm->y - 200.0f);
        for (int f = 0; f < 130 && count_obj(OBJ_MEDUSA_HEAD) == 0; ++f) engine.step(0);
        const RuntimeInstance* mh = find_first_obj(OBJ_MEDUSA_HEAD);
        if (!mh) {
            std::fprintf(stderr, "FAIL: MedusaMaker did not spawn MedusaHead\n");
            return 1;
        }
        uint32_t mh_hex = mh->hex_id;
        engine.set_player_pos_for_test(mh->x - 24.0f, mh->y);
        engine.step(BTN_RIGHT | BTN_SHOOT);
        for (int f = 0; f < 10; ++f) {
            engine.step(0);
            const RuntimeInstance* chk = engine.find_instance_by_hex(mh_hex);
            if (!chk || !chk->exists) break;
        }
        if (const RuntimeInstance* chk = engine.find_instance_by_hex(mh_hex)) {
            if (chk->exists) {
                std::fprintf(stderr, "FAIL: bullet did not destroy MedusaHead\n");
                return 1;
            }
        }

        // 2. rGraveyard (4): GhoulGenerator -> spawns Ghoul
        engine.change_room(4, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* gg = find_first_obj(OBJ_GHOUL_GENERATOR);
        if (!gg) {
            std::fprintf(stderr, "FAIL: rGraveyard missing GhoulGenerator\n");
            return 1;
        }
        engine.set_player_pos_for_test(gg->x, gg->y - 64.0f);
        for (int f = 0; f < 200 && count_obj(OBJ_GHOUL) == 0; ++f) engine.step(0);
        if (count_obj(OBJ_GHOUL) < 1) {
            std::fprintf(stderr, "FAIL: GhoulGenerator did not spawn Ghoul\n");
            return 1;
        }

        // 3. rMetroid (5): metroidTrap + ChozoOrb shatter -> secret4
        engine.change_room(5, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* mtrap = find_first_obj(OBJ_METROID_TRAP);
        const RuntimeInstance* corb = find_first_obj(OBJ_CHOZO_ORB);
        if (!mtrap || !corb) {
            std::fprintf(stderr, "FAIL: rMetroid Batch 2 missing (trap=%d orb=%d)\n",
                         mtrap ? 1 : 0, corb ? 1 : 0);
            return 1;
        }
        uint32_t corb_hex = corb->hex_id;
        engine.set_secrets_mask_for_test(uint8_t(engine.secrets_mask() & ~(1u << 3)));
        engine.set_player_pos_for_test(corb->x + 40.0f, corb->y + 12.0f);
        engine.step(BTN_LEFT | BTN_SHOOT);
        for (int f = 0; f < 10; ++f) {
            engine.step(0);
            const RuntimeInstance* chk = engine.find_instance_by_hex(corb_hex);
            if (!chk || !chk->exists) break;
        }
        const RuntimeInstance* corb_after = engine.find_instance_by_hex(corb_hex);
        if ((corb_after && corb_after->exists) || !(engine.secrets_mask() & (1u << 3))) {
            std::fprintf(stderr, "FAIL: ChozoOrb shatter or secret4 unlock failed (exists=%d mask=0x%X)\n",
                         (corb_after && corb_after->exists) ? 1 : 0, int(engine.secrets_mask()));
            return 1;
        }

        // 4. rFactoryOutskirts (6): PaintingTrap, SpinningBirdoFloor, Turbine, blockFake
        engine.change_room(6, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* pt = find_first_obj(OBJ_PAINTING_TRAP);
        if (!pt || count_obj(OBJ_SPINNING_BIRDO_FLOOR) < 1 ||
            count_obj(OBJ_TURBINE) < 1 || count_obj(OBJ_BLOCK_FAKE) < 1) {
            std::fprintf(stderr, "FAIL: rFactoryOutskirts Batch 2 objects missing\n");
            return 1;
        }
        uint32_t pt_hex = pt->hex_id;
        float pt_y0 = pt->y;
        engine.set_player_pos_for_test(pt->x + 16.0f, pt->y + 40.0f);
        for (int f = 0; f < 10; ++f) engine.step(0);
        const RuntimeInstance* pt_after = engine.find_instance_by_hex(pt_hex);
        if (!pt_after || pt_after->y <= pt_y0) {
            std::fprintf(stderr, "FAIL: PaintingTrap did not drop (y0=%.1f y=%.1f)\n",
                         pt_y0, pt_after ? pt_after->y : -1.0f);
            return 1;
        }

        // 5. rGuyLabyrinth (15): Kamek -> spawns Playstation
        engine.change_room(15, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* km = find_first_obj(OBJ_KAMEK);
        if (!km) {
            std::fprintf(stderr, "FAIL: rGuyLabyrinth missing Kamek\n");
            return 1;
        }
        engine.set_player_pos_for_test(km->x - 160.0f, km->y);
        for (int f = 0; f < 120 && count_obj(OBJ_PLAYSTATION) == 0; ++f) engine.step(0);
        if (count_obj(OBJ_PLAYSTATION) < 1) {
            std::fprintf(stderr, "FAIL: Kamek did not spawn Playstation\n");
            return 1;
        }

        // 6. rGuyFortress2 (16): BouncyFruit, Eggplant, SpinningFortBrick, ArkaBrick -> Sinistar
        engine.change_room(16, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* sini = find_first_obj(OBJ_SINISTAR);
        if (!sini || count_obj(OBJ_BOUNCY_FRUIT) < 1 || count_obj(OBJ_EGGPLANT) < 1 ||
            count_obj(OBJ_SPINNING_FORT_BRICK) < 1 ||
            (count_obj(OBJ_ARKA_BRICK) + count_obj(OBJ_ARKA_BRICK_SHORT)) < 1) {
            std::fprintf(stderr, "FAIL: rGuyFortress2 Batch 2 objects missing\n");
            return 1;
        }
        uint32_t sini_hex = sini->hex_id;
        float sini_x = sini->x, sini_y = sini->y;
        std::vector<uint32_t> arka_hexes;
        for (const auto& inst : engine.instances()) {
            if (inst.exists && (inst.obj_type == OBJ_ARKA_BRICK || inst.obj_type == OBJ_ARKA_BRICK_SHORT)) {
                arka_hexes.push_back(inst.hex_id);
            }
        }
        for (size_t i = 0; i < arka_hexes.size(); ++i) {
            if (RuntimeInstance* b = engine.find_instance_by_hex_mut(arka_hexes[i])) b->exists = false;
        }
        engine.set_player_pos_for_test(sini_x, sini_y + 120.0f);
        for (int f = 0; f < 5; ++f) engine.step(0);
        const RuntimeInstance* sini_after = engine.find_instance_by_hex(sini_hex);
        if (!sini_after || !sini_after->active) {
            std::fprintf(stderr, "FAIL: Sinistar did not awaken after ArkaBricks cleared\n");
            return 1;
        }

        // 7. rGuyRoad (9): RoadCheep & RoadBulletBill
        engine.change_room(9, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_ROAD_CHEEP) < 1 || count_obj(OBJ_ROAD_BULLET_BILL) < 1) {
            std::fprintf(stderr, "FAIL: rGuyRoad Batch 2 objects missing\n");
            return 1;
        }

        // 8. rGuyTower (17): saveVeryEvil 4 hits -> spawns real OBJ_SAVE_VERY_HARD
        engine.change_room(17, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* sve = find_first_obj(OBJ_SAVE_VERY_EVIL);
        if (!sve) {
            std::fprintf(stderr, "FAIL: rGuyTower missing saveVeryEvil\n");
            return 1;
        }
        uint32_t sve_hex = sve->hex_id;
        int svh_before = count_obj(OBJ_SAVE_VERY_HARD);
        for (int shot = 0; shot < 8; ++shot) {
            const RuntimeInstance* cur = engine.find_instance_by_hex(sve_hex);
            if (!cur || !cur->exists) break;
            engine.set_player_pos_for_test(cur->x + 96.0f, cur->y + 16.0f);
            engine.step(BTN_LEFT | BTN_SHOOT);
            for (int f = 0; f < 8; ++f) {
                engine.step(0);
                cur = engine.find_instance_by_hex(sve_hex);
                if (!cur || !cur->exists) break;
            }
        }
        const RuntimeInstance* sve_after = engine.find_instance_by_hex(sve_hex);
        if ((sve_after && sve_after->exists) || count_obj(OBJ_SAVE_VERY_HARD) <= svh_before) {
            std::fprintf(stderr, "FAIL: saveVeryEvil did not transform into OBJ_SAVE_VERY_HARD (exists=%d svh=%d->%d)\n",
                         (sve_after && sve_after->exists) ? 1 : 0, svh_before, count_obj(OBJ_SAVE_VERY_HARD));
            return 1;
        }
        std::printf("PASS: Batch 2 verified (Castlevania, Graveyard, Metroid, Factory, Labyrinth, Fortress2, Road, Tower)\n");
    }

    // Batch 3 verification: KraidgiefCeiling/FallingSpike, GradiusBugz/Drones, BiggusBrickus/DragonBlock,
    // NatsCat, HillMove, Fire cycles, The Guy Glass1-5/GlAsshole/Guybrow/GuyDarkness
    {
        auto find_first_obj = [&](int obj_type) -> const RuntimeInstance* {
            for (const auto& inst : engine.instances()) {
                if (inst.exists && inst.obj_type == obj_type) return &inst;
            }
            return nullptr;
        };

        // 1. rKraidgiefBoss (11): KraidgiefCeiling & KraidgiefFallingSpike
        engine.change_room(11, true, 400.0f, true, 500.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_KRAIDGIEF_CEILING) < 10 || count_obj(OBJ_KRAIDGIEF_FALLING_SPIKE) < 10) {
            std::fprintf(stderr, "FAIL: rKraidgiefBoss Batch 3 missing (ceil=%d fspike=%d)\n",
                         count_obj(OBJ_KRAIDGIEF_CEILING), count_obj(OBJ_KRAIDGIEF_FALLING_SPIKE));
            return 1;
        }
        const RuntimeInstance* kfs = find_first_obj(OBJ_KRAIDGIEF_FALLING_SPIKE);
        uint32_t kfs_hex = kfs->hex_id;
        float kfs_y0 = kfs->y;
        if (RuntimeInstance* m = engine.find_instance_by_hex_mut(kfs_hex)) m->active = true;
        for (int f = 0; f < 60; ++f) engine.step(0);
        const RuntimeInstance* kfs_after = engine.find_instance_by_hex(kfs_hex);
        if (!kfs_after || kfs_after->y <= kfs_y0) {
            std::fprintf(stderr, "FAIL: KraidgiefFallingSpike did not drop after 50f shake\n");
            return 1;
        }

        // 2. rGuyFortress2 (16): GradiusBugz, GradiusDrones, LuBooHoo, Fire/FireGlow
        engine.change_room(16, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_GRADIUS_BUGZ) < 1 || count_obj(OBJ_GRADIUS_DRONES) < 1 ||
            count_obj(OBJ_LU_BOO_HOO) < 1 || count_obj(OBJ_FIRE) < 1 || count_obj(OBJ_FIRE_GLOW) < 1) {
            std::fprintf(stderr, "FAIL: rGuyFortress2 Batch 3 missing (bugz=%d drones=%d lubu=%d fire=%d glow=%d)\n",
                         count_obj(OBJ_GRADIUS_BUGZ), count_obj(OBJ_GRADIUS_DRONES),
                         count_obj(OBJ_LU_BOO_HOO), count_obj(OBJ_FIRE), count_obj(OBJ_FIRE_GLOW));
            return 1;
        }

        // 3. rGuyRoad (9): BiggusBrickus, DragonBlock, NatsCat
        engine.change_room(9, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_BIGGUS_BRICKUS) < 1 || count_obj(OBJ_DRAGON_BLOCK) < 1 || count_obj(OBJ_NATS_CAT) < 1) {
            std::fprintf(stderr, "FAIL: rGuyRoad Batch 3 missing (bb=%d db=%d cat=%d)\n",
                         count_obj(OBJ_BIGGUS_BRICKUS), count_obj(OBJ_DRAGON_BLOCK), count_obj(OBJ_NATS_CAT));
            return 1;
        }

        // 4. rGraveyard (4): HillMove rises 32px when activated
        engine.change_room(4, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        const RuntimeInstance* hm = find_first_obj(OBJ_HILL_MOVE);
        if (!hm) {
            std::fprintf(stderr, "FAIL: rGraveyard missing HillMove\n");
            return 1;
        }
        uint32_t hm_hex = hm->hex_id;
        float hm_y0 = hm->y;
        if (RuntimeInstance* m = engine.find_instance_by_hex_mut(hm_hex)) m->active = true;
        for (int f = 0; f < 30; ++f) engine.step(0);
        const RuntimeInstance* hm_after = engine.find_instance_by_hex(hm_hex);
        if (!hm_after || hm_after->y > hm_y0 - 30.0f) {
            std::fprintf(stderr, "FAIL: HillMove did not rise 32px (y0=%.1f y=%.1f)\n",
                         hm_y0, hm_after ? hm_after->y : -1.0f);
            return 1;
        }

        // 5. rGuyFortress1 (14): FirePermanent / FireShortPermanent / FireOnce
        engine.change_room(14, true, 100.0f, true, 100.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_FIRE_PERMANENT) < 1 || count_obj(OBJ_FIRE_SHORT_PERMANENT) < 1 ||
            count_obj(OBJ_FIRE_ONCE) < 1) {
            std::fprintf(stderr, "FAIL: rGuyFortress1 Batch 3 Fire variants missing\n");
            return 1;
        }

        // 6. rGuyBoss (18): Glass1-5, GlAsshole, Guybrow, GuyDarkness
        engine.change_room(18, true, 100.0f, true, 500.0f, 0.0f, 0.0f, false);
        if (count_obj(OBJ_GUY_GLASS) < 5 || count_obj(OBJ_GLASSHOLE) < 1 ||
            count_obj(OBJ_GUY_BROW) < 2 || count_obj(OBJ_GUY_DARKNESS) < 1) {
            std::fprintf(stderr, "FAIL: rGuyBoss Batch 3 missing (glass=%d hole=%d brow=%d dark=%d)\n",
                         count_obj(OBJ_GUY_GLASS), count_obj(OBJ_GLASSHOLE),
                         count_obj(OBJ_GUY_BROW), count_obj(OBJ_GUY_DARKNESS));
            return 1;
        }
        std::printf("PASS: Batch 3 verified (Kraidgief ceiling/spikes, Gradius, Road blocks, NatsCat, HillMove, Fire, Guy glass/brows)\n");
    }

    // Verify GM8.2 audio data/ assets (30 BGM .ogg tracks + metadata)
    {
        std::string data_root = "data";
        if (assets_root.size() > 6 &&
            assets_root.compare(assets_root.size() - 6, 6, "assets") == 0 &&
            (assets_root[assets_root.size() - 7] == '/' ||
             assets_root[assets_root.size() - 7] == '\\')) {
            data_root = assets_root.substr(0, assets_root.size() - 6) + "data";
        }
        if (!plat_audio_has_external_data()) {
            std::fprintf(stderr, "FAIL: plat_audio_has_external_data() is false (data_root=%s)\n", data_root.c_str());
            return 1;
        }
        static const char* kMetaFiles[3] = {
            "_loop.txt", "_volume.txt", "_voices.txt"
        };
        for (int i = 0; i < 3; ++i) {
            std::string p = data_root + "/" + kMetaFiles[i];
            FILE* f = std::fopen(p.c_str(), "rb");
            if (!f) {
                std::fprintf(stderr, "FAIL: Missing audio metadata file: %s\n", p.c_str());
                return 1;
            }
            std::fclose(f);
        }
        static const char* kBgmTracks[30] = {
            "12", "001 megaman2", "zeldamusic (2)", "kirby", "ghoulsandgoblins (2)",
            "tourian", "001 BionicCommando (2)", "castlevania", "castleenterance", "DuckTales",
            "montyontherun (2)", "bolbox", "bossrush", "mariofall", "zel3-ending",
            "tetrismusic (2)", "motherbrain", "itemroom", "tourianescape (2)", "draculafight",
            "ikaruga", "bowsernormal", "bowserfast (2)", "bowserfastest", "Battle 3",
            "megamanboss", "contra", "gradius", "zelda", "saveselect"
        };
        for (int i = 0; i < 30; ++i) {
            std::string p = data_root + "/" + kBgmTracks[i] + ".ogg";
            FILE* f = std::fopen(p.c_str(), "rb");
            if (!f) {
                std::fprintf(stderr, "FAIL: Missing BGM track: %s\n", p.c_str());
                return 1;
            }
            std::fclose(f);
        }
        std::printf("PASS: Audio data/ verified (30 BGM .ogg tracks + loop/volume/voices metadata)\n");
    }

    float peak_mb = float(engine.assets().peak_tex_ram_bytes()) / (1024.0f * 1024.0f);
    std::printf("PASS: Peak streamed texture RAM across all 22 rooms = %.2f MB (PSP-1000 friendly: %s)\n",
                peak_mb, (peak_mb < 16.0f) ? "YES" : "NO");
    if (peak_mb >= 16.0f) {
        std::fprintf(stderr, "FAIL: peak texture RAM %.2f MB exceeds 16 MB PSP-1000 budget\n", peak_mb);
        return 1;
    }

    // Verify title screen & 3-slot file select screen render cleanly
    engine.shutdown();
    if (!engine.init(assets_root, /*skip_title=*/false)) return 1;
    engine.render();
    plat_save_screenshot("screenshot_title.bmp");
    engine.step(BTN_JUMP); // Enter STATE_FILES
    if (engine.state() != STATE_FILES) {
        std::fprintf(stderr, "FAIL: pressing JUMP on title did not enter STATE_FILES (state=%d)\n",
                     int(engine.state()));
        return 1;
    }
    engine.render();
    plat_save_screenshot("screenshot_files.bmp");
    engine.shutdown();

    std::printf("=== ALL MILESTONE 5, 6 & PHASE 3 CHECKS PASSED ===\n");
    return 0;
}

static int run_headless_bot_test(const std::string& assets_root) {
    std::printf("=== IWBTGR Boss Rush Bot + Deterministic TAS Test ===\n");
    const char* tas_path = "boss_rush_bot.tas";

    {
        std::unique_ptr<GameEngine> engine(new GameEngine());
        if (!engine->init(assets_root, /*skip_title=*/false)) {
            std::fprintf(stderr, "FAIL: engine.init() failed\n");
            return 1;
        }
        engine->start_bot_boss_rush();
        engine->start_tas_record();

        uint16_t prev_orbs = 0;
        int prev_room = engine->current_room_id();
        int prev_deaths = engine->deaths();
        int room_deaths = 0;
        const int MAX_FRAMES = 50000;
        int cleared_frame = -1;
        for (int f = 1; f <= MAX_FRAMES; ++f) {
            engine->step(0);
            uint16_t orbs = engine->boss_orbs();
            if (engine->deaths() != prev_deaths) {
                if (room_deaths < 5) {
                    int btype = -1, bphase = -1, bsub = -1, bhp = -1, btimer = -1;
                    float bx = 0.0f, by = 0.0f;
                    const auto& insts = engine->instances();
                    for (size_t ii = 0; ii < insts.size(); ++ii) {
                        uint16_t ot = insts[ii].obj_type;
                        if (insts[ii].exists &&
                            (ot == OBJ_TYSON || ot == OBJ_CLOWN_CAR || ot == OBJ_DRACULA_INTRO ||
                             ot == OBJ_MECHA_BIRDO || ot == OBJ_KRAIDGIEF || ot == OBJ_MOTHER_BRAIN ||
                             ot == OBJ_DRAGON || ot == OBJ_GUY_FIRST || ot == OBJ_GUY_HEAD)) {
                            btype = int(ot); bphase = insts[ii].phase; bsub = insts[ii].sub_state;
                            bhp = insts[ii].hp; btimer = insts[ii].timer;
                            bx = insts[ii].x; by = insts[ii].y;
                            break;
                        }
                    }
                    std::printf("  [f=%5d] Died in %s at p=(%.0f,%.0f) eb=%d deaths=%d boss(t=%d p=%d s=%d hp=%d tm=%d xy=%.0f,%.0f)\n",
                                f, room_name_from_id(engine->current_room_id()),
                                engine->player().x, engine->player().y,
                                engine->active_enemy_bullets(), engine->deaths(),
                                btype, bphase, bsub, bhp, btimer, bx, by);
                }
                ++room_deaths;
                prev_deaths = engine->deaths();
                if (room_deaths >= 10) {
                    std::fprintf(stderr, "FAIL: Too many deaths (%d) in %s\n",
                                 room_deaths, room_name_from_id(engine->current_room_id()));
                    break;
                }
            }
            if (orbs != prev_orbs) {
                std::printf("  [f=%5d] Orb earned! orbs=0x%02x deaths=%d room=%s\n",
                            f, unsigned(orbs), engine->deaths(),
                            room_name_from_id(engine->current_room_id()));
                prev_orbs = orbs;
                room_deaths = 0;
            }
            if (engine->current_room_id() != prev_room) {
                std::printf("  [f=%5d] Room -> %s (orbs=0x%02x deaths=%d)\n",
                            f, room_name_from_id(engine->current_room_id()),
                            unsigned(orbs), engine->deaths());
                prev_room = engine->current_room_id();
            }
            if ((orbs & 0xFFu) == 0xFFu && engine->current_room_id() == 20) {
                cleared_frame = f;
                break;
            }
        }
        if (cleared_frame < 0) {
            std::fprintf(stderr, "FAIL: Bot did not clear all 8 bosses within %d frames (orbs=0x%02x room=%s p=(%.0f,%.0f) deaths=%d)\n",
                         MAX_FRAMES, unsigned(engine->boss_orbs()),
                         room_name_from_id(engine->current_room_id()),
                         engine->player().x, engine->player().y, engine->deaths());
            engine->save_tas_record(tas_path);
            engine->shutdown();
            return 1;
        }
        if (!engine->save_tas_record(tas_path)) {
            std::fprintf(stderr, "FAIL: could not save %s\n", tas_path);
            engine->shutdown();
            return 1;
        }
        std::printf("PASS: Bot cleared ALL 8 bosses in %d frames (%.1fs @ 50 FPS, deaths=%d), saved %s\n",
                    cleared_frame, float(cleared_frame) / 50.0f, engine->deaths(), tas_path);
        engine->shutdown();
    }

    // Deterministic TAS replay verification on a fresh engine instance
    {
        std::unique_ptr<GameEngine> replay(new GameEngine());
        if (!replay->init(assets_root, /*skip_title=*/false)) {
            std::fprintf(stderr, "FAIL: replay engine.init() failed\n");
            return 1;
        }
        if (!replay->start_tas_replay(tas_path)) {
            std::fprintf(stderr, "FAIL: start_tas_replay(%s) failed\n", tas_path);
            replay->shutdown();
            return 1;
        }
        uint32_t total = replay->tas_total_frames();
        for (uint32_t f = 0; f < total; ++f) {
            replay->step(0);
        }
        if ((replay->boss_orbs() & 0xFFu) != 0xFFu || replay->current_room_id() != 20) {
            std::fprintf(stderr, "FAIL: TAS replay desynced (orbs=0x%02x room=%s deaths=%d frames=%u)\n",
                         unsigned(replay->boss_orbs()),
                         room_name_from_id(replay->current_room_id()),
                         replay->deaths(), unsigned(total));
            replay->shutdown();
            return 1;
        }
        std::printf("PASS: Deterministic TAS replay cleared ALL 8 bosses in %u frames (deaths=%d)\n",
                    unsigned(total), replay->deaths());
        replay->shutdown();
    }

    // Bowser timing perturbation stress-test (simulates PSP/Win32 entry-frame differences)
    static const int bowser_delays[5] = {0, 7, 17, 29, 43};
    for (int di = 0; di < 5; ++di) {
        int delay = bowser_delays[di];
        std::unique_ptr<GameEngine> eng(new GameEngine());
        if (!eng->init(assets_root, /*skip_title=*/false)) {
            std::fprintf(stderr, "FAIL: bowser stress engine.init() failed (delay=%d)\n", delay);
            return 1;
        }
        eng->start_bot_boss_rush();
        eng->set_boss_orbs_for_test(ORB_TYSON);
        eng->set_bot_enabled(false);
        eng->change_room(10, true, 16.0f, true, 432.0f, 0.0f, 0.0f, false);
        for (int w = 0; w < delay; ++w) eng->step(0);
        eng->set_bot_enabled(true);
        bool cleared = false;
        int f_used = 0;
        for (int f = 1; f <= 12000; ++f) {
            eng->step(0);
            f_used = f;
            if (eng->deaths() > 0) break;
            if (eng->boss_orbs() & ORB_BOWSER) { cleared = true; break; }
        }
        if (!cleared || eng->deaths() > 0) {
            std::fprintf(stderr, "FAIL: Bowser perturbation delay=%d failed (cleared=%d f=%d deaths=%d p=(%.0f,%.0f))\n",
                         delay, cleared ? 1 : 0, f_used, eng->deaths(),
                         eng->player().x, eng->player().y);
            eng->shutdown();
            return 1;
        }
        std::printf("PASS: Bowser perturbation delay=%2d cleared in %4d frames (deaths=0)\n", delay, f_used);
        eng->shutdown();
    }

    std::printf("=== ALL BOT & TAS CHECKS PASSED ===\n");
    return 0;
}

static int run_headless_tas_replay(const std::string& assets_root, const std::string& tas_path) {
    std::printf("=== IWBTGR Headless TAS Replay: %s ===\n", tas_path.c_str());
    std::unique_ptr<GameEngine> replay(new GameEngine());
    if (!replay->init(assets_root, /*skip_title=*/false)) {
        std::fprintf(stderr, "FAIL: replay engine.init() failed\n");
        return 1;
    }
    if (!replay->start_tas_replay(tas_path)) {
        std::fprintf(stderr, "FAIL: start_tas_replay(%s) failed\n", tas_path.c_str());
        replay->shutdown();
        return 1;
    }
    uint32_t total = replay->tas_total_frames();
    int prev_room = replay->current_room_id();
    uint16_t prev_orbs = replay->boss_orbs();
    int prev_deaths = replay->deaths();
    int death_log_count = 0;
    for (uint32_t f = 0; f < total; ++f) {
        replay->step(0);
        int r = replay->current_room_id();
        uint16_t o = replay->boss_orbs();
        int d = replay->deaths();
        if (d != prev_deaths) {
            if (death_log_count < 15) {
                std::printf("  [f=%6u] DEATH #%d in %s at p=(%.0f,%.0f) orbs=0x%02x\n",
                            unsigned(f), d, room_name_from_id(r),
                            replay->player().x, replay->player().y, unsigned(o));
            }
            ++death_log_count;
            prev_deaths = d;
        }
        if (o != prev_orbs) {
            std::printf("  [f=%6u] Orb earned! orbs=0x%02x deaths=%d room=%s\n",
                        unsigned(f), unsigned(o), d, room_name_from_id(r));
            prev_orbs = o;
        }
        if (r != prev_room) {
            std::printf("  [f=%6u] Room -> %s (orbs=0x%02x deaths=%d)\n",
                        unsigned(f), room_name_from_id(r), unsigned(o), d);
            prev_room = r;
        }
    }
    bool cleared = ((replay->boss_orbs() & 0xFFu) == 0xFFu && replay->current_room_id() == 20);
    std::printf("RESULT: %s | frames=%u (%.1fs @ 50 FPS) | final_room=%s p=(%.0f,%.0f) | orbs=0x%02x | deaths=%d\n",
                cleared ? "PASS (CLEARED)" : "DESYNCED",
                unsigned(total), float(total) / 50.0f,
                room_name_from_id(replay->current_room_id()),
                replay->player().x, replay->player().y,
                unsigned(replay->boss_orbs()), replay->deaths());
    replay->shutdown();
    return cleared ? 0 : 1;
}
#endif

int main(int argc, char** argv) {
    bool headless = false;
    bool headless_bot = false;
    bool bot_boss_rush = false;
    std::string solve_story_file;
    std::string optimize_seed_file;
    std::string replay_tas_file;
    std::string tas_replay_file;
    std::string tas_record_file;
    std::string assets_root = "assets";
    bool explicit_assets = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless-test") == 0) headless = true;
        else if (std::strcmp(argv[i], "--headless-bot-test") == 0) headless_bot = true;
        else if (std::strcmp(argv[i], "--bot-boss-rush") == 0) bot_boss_rush = true;
        else if (std::strcmp(argv[i], "--solve-story-tas") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-') solve_story_file = argv[++i];
            else solve_story_file = "story_speedrun.tas";
        }
        else if (std::strcmp(argv[i], "--optimize-story-tas") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-') optimize_seed_file = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') solve_story_file = argv[++i];
            else solve_story_file = "story_speedrun.tas";
        }
        else if (std::strcmp(argv[i], "--replay-tas") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-') replay_tas_file = argv[++i];
            else replay_tas_file = "story_speedrun.tas";
        }
        else if (std::strcmp(argv[i], "--tas") == 0 && i + 1 < argc) tas_replay_file = argv[++i];
        else if (std::strcmp(argv[i], "--record-tas") == 0 && i + 1 < argc) tas_record_file = argv[++i];
        else if (std::strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            assets_root = argv[++i];
            explicit_assets = true;
        }
    }

#ifdef IWBTGR_PLATFORM_PSP
    if (!explicit_assets && argc > 0 && argv[0]) {
        std::string exe_path(argv[0]);
        size_t slash = exe_path.find_last_of("/\\");
        if (slash != std::string::npos) {
            std::string dir = exe_path.substr(0, slash + 1);
            FILE* f = std::fopen((dir + "assets/sprites.bin").c_str(), "rb");
            if (f) {
                std::fclose(f);
                assets_root = dir + "assets";
            }
        }
    }
#else
    (void)explicit_assets;
#endif

    if (!plat_init("IWBTGR 1.5.3 - PSP Port Preview (480x272 @ 50 FPS)")) {
        std::fprintf(stderr, "Platform init failed\n");
        return 1;
    }

#ifdef IWBTGR_PLATFORM_WIN32
    if (headless) {
        int rc = run_headless_test(assets_root);
        plat_shutdown();
        return rc;
    }
    if (headless_bot) {
        int rc = run_headless_bot_test(assets_root);
        plat_shutdown();
        return rc;
    }
    if (!solve_story_file.empty()) {
        bool ok = solve_story_tas(assets_root, solve_story_file, optimize_seed_file);
        plat_shutdown();
        return ok ? 0 : 1;
    }
    if (!replay_tas_file.empty()) {
        int rc = run_headless_tas_replay(assets_root, replay_tas_file);
        plat_shutdown();
        return rc;
    }
#else
    (void)headless;
    (void)headless_bot;
    (void)solve_story_file;
    (void)optimize_seed_file;
    (void)replay_tas_file;
#endif

    std::unique_ptr<GameEngine> engine(new GameEngine());
    if (!engine->init(assets_root, false)) {
        std::fprintf(stderr, "Failed to initialize game engine from '%s'\n", assets_root.c_str());
#ifdef IWBTGR_PLATFORM_PSP
        pspDebugScreenInit();
        pspDebugScreenPrintf("IWBTGR PSP: Failed to load assets from:\n  %s\n", assets_root.c_str());
        pspDebugScreenPrintf("Make sure assets/ is next to EBOOT.PBP!\n");
        sceKernelDelayThread(5000000);
#endif
        plat_shutdown();
        return 1;
    }

    if (!tas_replay_file.empty()) {
        if (!engine->start_tas_replay(tas_replay_file)) {
            std::fprintf(stderr, "Failed to load TAS file '%s'\n", tas_replay_file.c_str());
        }
    } else if (bot_boss_rush) {
        engine->start_bot_boss_rush();
    }
    if (!tas_record_file.empty()) {
        engine->start_tas_record();
    }

    const uint64_t frame_us = 1000000ull / uint64_t(TARGET_FPS); // 20,000 us = 50 FPS
    uint64_t next_tick = plat_get_time_us();

    while (!plat_should_quit()) {
        uint32_t buttons = plat_poll_input();
        engine->step(buttons);
        engine->render();

        next_tick += frame_us;
        uint64_t now = plat_get_time_us();
        if (now < next_tick) {
            plat_sleep_us(next_tick - now);
        } else if (now > next_tick + frame_us * 4) {
            next_tick = now;
        }
    }

    if (!tas_record_file.empty()) {
        engine->save_tas_record(tas_record_file);
    }
    engine->shutdown();
    plat_shutdown();
    return 0;
}
