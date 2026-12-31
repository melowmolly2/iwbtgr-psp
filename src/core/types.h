#ifndef IWBTGR_TYPES_H
#define IWBTGR_TYPES_H

#include <cstdint>

namespace iwbtgr {

static const int VIRTUAL_W = 800;
static const int VIRTUAL_H = 608;
static const int PSP_W = 480;
static const int PSP_H = 272;
static const int TARGET_FPS = 50;

// Packed binary formats (little-endian, matching convert_assets.py)
#pragma pack(push, 1)

struct PtexHeader {
    char magic[4];       // "PTEX"
    uint16_t tex_w;
    uint16_t tex_h;
    uint16_t src_w;
    uint16_t src_h;
    uint8_t format;      // 1 = T8_CLUT, 2 = RGBA8888
    uint8_t reserved[3];
    uint32_t palette_size;
    uint32_t pixel_size;
    uint32_t pad[2];
};

struct SprbHeader {
    char magic[4];       // "SPRB"
    uint32_t version;
    uint32_t texture_count;
    uint32_t sprite_count;
};

struct SprbSprite {
    char name[48];
    int16_t origin_x;
    int16_t origin_y;
    int16_t bbox_left;
    int16_t bbox_top;
    int16_t bbox_right;
    int16_t bbox_bottom;
    uint16_t frame_w;
    uint16_t frame_h;
    uint8_t collision_shape;  // 0 = precise 1-bit mask, 1 = bbox rect
    uint8_t per_frame_mask;
    uint16_t frame_count;
    uint32_t first_frame_idx;
    uint32_t mask_data_offset; // 0xFFFFFFFF if bbox-only
    uint16_t mask_stride_bytes;
    uint16_t mask_count;
};

struct SprbFrame {
    uint16_t tex_id;
    uint16_t u;
    uint16_t v;
    uint16_t w;
    uint16_t h;
    uint16_t pad;
};

struct RoomHeader {
    char magic[4];       // "ROOM"
    uint32_t version;
    uint16_t width;
    uint16_t height;
    uint16_t speed;
    int16_t bg0_tex_id;
    uint8_t bg0_stretch;
    uint8_t bg0_tile_h;
    uint8_t bg0_tile_v;
    uint8_t pad;
    uint32_t bg_color;
    int16_t home_college_tex_id;
    uint16_t pad2;
    uint32_t tile_count;
    uint32_t instance_count;
    uint32_t trigger_action_count;
};

struct RoomTile {
    int16_t depth;
    uint16_t tex_id;
    int16_t x;
    int16_t y;
    uint16_t u;
    uint16_t v;
    uint16_t w;
    uint16_t h;
};

struct RoomInstanceData {
    uint32_t hex_id;
    uint16_t obj_type;
    int16_t sprite_id;
    int16_t mask_id;
    int16_t depth;
    uint16_t flags;
    float x;
    float y;
    float xscale;
    float yscale;
    float angle;
    float hspeed;
    float vspeed;
    int16_t warp_room_id;
    int16_t param_i;
    float warp_x;
    float warp_y;
    float warp_xhoff;
    float warp_yvoff;
    uint32_t trigger_target_hex;
    uint16_t trigger_action_start;
    uint16_t trigger_action_count;
};

struct TriggerActionData {
    uint8_t mode;        // 0 = o (once), 1 = t (per touch), 2 = c (continuous)
    uint8_t op;
    uint16_t pad;
    uint32_t target_hex;
    float value;
};

#pragma pack(pop)

// Compile-time size sanity checks matching convert_assets.py
static_assert(sizeof(PtexHeader) == 32, "PtexHeader size mismatch");
static_assert(sizeof(SprbHeader) == 16, "SprbHeader size mismatch");
static_assert(sizeof(SprbSprite) == 80, "SprbSprite size mismatch");
static_assert(sizeof(SprbFrame) == 12, "SprbFrame size mismatch");
static_assert(sizeof(RoomHeader) == 40, "RoomHeader size mismatch");
static_assert(sizeof(RoomTile) == 16, "RoomTile size mismatch");
static_assert(sizeof(RoomInstanceData) == 70, "RoomInstanceData size mismatch");
static_assert(sizeof(TriggerActionData) == 12, "TriggerActionData size mismatch");

enum PtexFormat {
    PTEX_T8_CLUT = 1,
    PTEX_RGBA8888 = 2
};

enum ObjType {
    OBJ_UNKNOWN = 0,
    OBJ_PLAYER = 1,
    OBJ_PLAYER_START = 2,
    OBJ_BULLET = 3,
    OBJ_BLOOD = 4,
    OBJ_BLOOD_EMITTER = 5,
    OBJ_GIB_PARTICLE = 6,
    OBJ_GAME_OVER = 7,

    OBJ_BLOCK = 10,
    OBJ_BLOCK_NOT_MERGE = 11,
    OBJ_BLOCK_NISE = 12,
    OBJ_BLOCK_KILL = 13,
    OBJ_BLOCK_TRAP_DESTRUCTIBLE = 14,
    OBJ_BLOCK_YOKU_TILE = 15,

    OBJ_PLATFORM = 20,
    OBJ_MOVING_PLATFORM = 21,
    OBJ_GUY_PLATFORM = 22,
    OBJ_KUMO_PLATFORM = 23,
    OBJ_REAL_YOKU = 24,
    OBJ_FALLING_BRICK = 25,

    OBJ_SPIKE_UP = 30,
    OBJ_SPIKE_DOWN = 31,
    OBJ_SPIKE_LEFT = 32,
    OBJ_SPIKE_RIGHT = 33,
    OBJ_DELICIOUS_FRUIT = 34,
    OBJ_FALLING_SPIKE_10FRAME = 35,
    OBJ_FAKE_FALLING_SPIKE = 36,
    OBJ_REVEALING_SPIKES_UP = 37,
    OBJ_FIRST_ROOM_SPIKE = 38,
    OBJ_FIRST_ROOM_SPIKE_WALL = 39,
    OBJ_FIRST_ROOM_BARRIER = 40,
    OBJ_SPIKE_TRAP = 41,
    OBJ_BOLT_TRAP = 42,
    OBJ_TRAP_STAR = 43,
    OBJ_THE_SPIKE_YOU_SHOOT = 44,

    OBJ_SAVE_VERY_HARD = 50,
    OBJ_SAVE_HARD = 51,
    OBJ_SAVE_MEDIUM = 52,

    OBJ_TRIGGER = 60,
    OBJ_WARP = 61,
    OBJ_BOSS_TELEPORTER = 62,
    OBJ_CAMERA_HARD = 63,
    OBJ_GUY_SKYBOX = 64,
    OBJ_WATER2 = 65,
    OBJ_SOFTLOCK_BLOCKER = 66,
    OBJ_PLAYER_SIGN = 67,
    OBJ_TEXT_BLOCK = 68,
    OBJ_JUMP_REFRESHER = 69,
    OBJ_KILL_PLANE = 70,

    OBJ_DECO_STAR = 80,
    OBJ_DECO_GAMEOVER = 81,
    OBJ_DECO_KUMO_LAYER = 82,
    OBJ_KUMO_LEFT = 83,
    OBJ_KUMO_RIGHT = 84,
    OBJ_KUMO_STOPPER = 85,
    OBJ_MOON_BIG_DECO = 86,
    OBJ_STATIC_EGG = 87,
    OBJ_GUTS_STAR_SMALL = 88,
    OBJ_GUTS_STAR_MEDIUM = 89,
    OBJ_GUTS_STAR_LARGE = 90,
    OBJ_TYSON = 91,
    OBJ_TYSON_BRICK = 92,
    OBJ_TYSON_DOOR = 93,
    OBJ_TYSON_REFEREE = 94,
    OBJ_TYSON_STAR = 95,
    OBJ_SNIFIT = 96,
    OBJ_SNIFIT_CANNON = 97,
    OBJ_SECRET1 = 98,
    OBJ_SECRET1_TROPHY = 99,
    OBJ_SECRET2_TROPHY = 100,
    OBJ_SECRET3_TROPHY = 101,
    OBJ_SECRET4_TROPHY = 102,
    OBJ_SECRET5_TROPHY = 103,
    OBJ_SECRET6_TROPHY = 104,
    OBJ_AND_DOWN_I_GO = 105,
    OBJ_TRIGGER_LOCK_CONTROLS = 106,
    OBJ_REAL_YOKU_CONTROLLER = 107,
    OBJ_REAL_YOKU_END_TRIGGER = 108,
    OBJ_WALLJUMP_L = 109,
    OBJ_WALLJUMP_R = 110,
    OBJ_WEIRD_YELLOW_WALL_L = 111,
    OBJ_WEIRD_YELLOW_WALL_R = 112,
    OBJ_BLOCK_MINI = 113,
    OBJ_BLOCK_YOKU = 114,
    OBJ_FACTORY_YOKU = 115,
    OBJ_FACTORY_PLATFORM = 116,
    OBJ_METROID_PLATFORM = 117,
    OBJ_OUTSKIRT_PLATFORM = 118,
    OBJ_FALLING_SPIKE = 119,
    OBJ_FALLING_SPIKE_10FRAME_UP = 120,
    OBJ_CYCLE_SPIKE_UP = 121,
    OBJ_CYCLE_SPIKE_DOWN = 122,
    OBJ_SPIKE_UP_EXTEND = 123,
    OBJ_GRAVE_TRAP = 124,
    OBJ_KRAID_SKYBOX = 125,
    OBJ_GRAVEYARD_SKYBOX = 126,
    OBJ_FACTORY_SKYBOX = 127,
    OBJ_CASTLEVANIA_SKYBOX = 128,
    OBJ_SNIFIT_BULLET = 129,
    OBJ_DESTROYED_BLOCK = 130,
    OBJ_DRACULA_INTRO = 131,
    OBJ_DRACULA = 132,
    OBJ_DRACFORM = 133,
    OBJ_MECHA_BIRDO = 134,
    OBJ_CLOWN_CAR = 135,
    OBJ_KRAIDGIEF = 136,
    OBJ_ORB_KRAIDGIEF = 137,
    OBJ_GUY_FIRST = 138,
    OBJ_GUY_HEAD = 139,
    OBJ_GEYE = 140,
    OBJ_RUSH_TELEPORTER = 141,
    OBJ_ENDING_SKYBOX = 142,
    OBJ_CREDITS_SKYBOX = 143,
    OBJ_MOTHER_BRAIN = 144,
    OBJ_DRAGON = 145,
    OBJ_FALLING_FORT = 146,
    OBJ_LONG_FORM = 147,
    OBJ_ASCENT_PLATFORM = 148,
    OBJ_SHOOTY_BARRIER = 149,
    OBJ_TOURIAN_BARRIER = 150,
    OBJ_BLOWN_ENTRANCE = 151,
    OBJ_WALL_CRACK = 152,
    OBJ_FALLING_CAVE = 153,
    OBJ_FALLING_BLOCK_TRAP = 154,
    OBJ_FACTORY_YOKU_CONTROLLER = 155,
    OBJ_FACTORY_SPINNER1 = 156,
    OBJ_FACTORY_SPINNER2 = 157,
    OBJ_QUICK_LASER = 158,
    OBJ_QUICK_LASER_TIMER = 159,
    OBJ_DUMB_BUGZ = 160,
    OBJ_BIRD = 161,
    OBJ_HOVER_GUNNER = 162,
    OBJ_SNIPER_JOHN = 163,
    OBJ_LONK = 164,
    OBJ_WITCH = 165,
    OBJ_GRABBY = 166,
    OBJ_FIRE_CHALICE = 167,
    OBJ_CAT_THING = 168,
    OBJ_HIGGER = 169,
    OBJ_ROAD_MOON = 170,
    OBJ_SAMUS = 171,
    OBJ_ORB_MOTHER = 172,
    OBJ_ORB_BIRDO = 173,
    OBJ_FIRE_SOMETIMES_UPSIDE = 174,
    OBJ_ERROR_TRAP = 175,
    OBJ_BOWSER_FIRE_CLASSIC = 176,
    OBJ_FALLING_CEILING_SWITCH = 177,
    OBJ_FALLING_CEILING_SPIKE = 178,
    OBJ_ASCENT_SPEED_MOD = 179,
    OBJ_BOWSER_BOMB = 180,
    OBJ_BOWSER_EXPLOSION = 181,
    OBJ_WART_BANZAI = 182,
    OBJ_WILY_FIREBALL = 183,
    OBJ_WILY_FIRE_PILLAR = 184,
    OBJ_WILY_BALL = 185,
    OBJ_DRAC_GLASS = 186,
    OBJ_DRAC_SPIRAL = 187,
    OBJ_DRAC_PLASM = 188,
    OBJ_MECHA_EGG = 189,
    OBJ_FLY_GUY = 190,
    OBJ_BLANKA = 191,
    OBJ_KG_FIRE = 192,
    OBJ_DRAGON_DEVILISM = 193,
    OBJ_GUY_BOUNCE_BULLET = 194,
    OBJ_GUY_TOOTH = 195,
    OBJ_GUY_BROW = 196,
    OBJ_GUY_FIRE_PILLAR = 197,
    OBJ_MUSIC_CHANGER = 198,
    OBJ_SECRET_ITEM = 199,
    OBJ_SECRET_TROPHY = 200,
    OBJ_ZELDA_OLD_MAN = 201,
    OBJ_ZELDA_SWORD = 202,
    OBJ_ZELDA_FIRE = 203,
    OBJ_ZELDA_HEARTS = 204,
    OBJ_TOURIAN_TURRET = 205,
    OBJ_SPAGHETTIOS_DISPENSER = 206,
    OBJ_SPAGHETTIO = 207,
    OBJ_SKWEE = 208,
    OBJ_SKWEE_TRIGGER = 209,
    OBJ_CRAWLER = 210,
    OBJ_MOTHER_BRAIN_PLATFORM = 211,
    OBJ_MEDUSA_MAKER = 212,
    OBJ_MEDUSA_HEAD = 213,
    OBJ_MEDUSA_MODIFIER = 214,
    OBJ_GHOUL_GENERATOR = 215,
    OBJ_GHOUL = 216,
    OBJ_METROID_TRAP = 217,
    OBJ_METROID = 218,
    OBJ_CHOZO_ORB = 219,
    OBJ_PAINTING_TRAP = 220,
    OBJ_SPINNING_BIRDO_FLOOR = 221,
    OBJ_TURBINE = 222,
    OBJ_BLOCK_FAKE = 223,
    OBJ_KAMEK = 224,
    OBJ_PLAYSTATION = 225,
    OBJ_BOUNCY_FRUIT = 226,
    OBJ_EGGPLANT = 227,
    OBJ_BOUNCE_UP = 228,
    OBJ_BOUNCE_DOWN = 229,
    OBJ_BOUNCE_LEFT = 230,
    OBJ_BOUNCE_RIGHT = 231,
    OBJ_SPINNING_FORT_BRICK = 232,
    OBJ_SINISTAR = 233,
    OBJ_ARKA_BRICK = 234,
    OBJ_ARKA_BRICK_SHORT = 235,
    OBJ_ROAD_CHEEP = 236,
    OBJ_ROAD_BULLET_BILL = 237,
    OBJ_SAVE_VERY_EVIL = 238,
    OBJ_KRAIDGIEF_CEILING = 239,
    OBJ_KRAIDGIEF_FALLING_SPIKE = 240,
    OBJ_GRADIUS_BUGZ = 241,
    OBJ_GRADIUS_DRONES = 242,
    OBJ_LU_BOO_HOO = 243,
    OBJ_BIGGUS_BRICKUS = 244,
    OBJ_DRAGON_BLOCK = 245,
    OBJ_NATS_CAT = 246,
    OBJ_HILL_MOVE = 247,
    OBJ_FIRE = 248,
    OBJ_FIRE_PERMANENT = 249,
    OBJ_FIRE_SHORT = 250,
    OBJ_FIRE_SHORT_PERMANENT = 251,
    OBJ_FIRE_SOMETIMES = 252,
    OBJ_FIRE_SOMETIMES_PERMANENT = 253,
    OBJ_FIRE_ONCE = 254,
    OBJ_FIRE_GLOW = 255,
    OBJ_GUY_GLASS = 256,
    OBJ_GLASSHOLE = 257,
    OBJ_GUY_DARKNESS = 258,
    OBJ_CUTE_KITTY_BOOM = 259,
    OBJ_DEAD_BUGZ = 260
};

enum BossOrbFlags {
    ORB_TYSON     = 1 << 0,
    ORB_BOWSER    = 1 << 1,
    ORB_KRAIDGIEF = 1 << 2,
    ORB_DRACULA   = 1 << 3,
    ORB_BIRDO     = 1 << 4,
    ORB_MOTHER    = 1 << 5,
    ORB_DRAGON    = 1 << 6,
    ORB_GUY       = 1 << 7
};

enum ObjFlags {
    FLAG_VISIBLE  = 1 << 0,
    FLAG_SOLID    = 1 << 1,
    FLAG_BLOCK    = 1 << 2,
    FLAG_PLATFORM = 1 << 3,
    FLAG_KILLER   = 1 << 4,
    FLAG_SAVE     = 1 << 5,
    FLAG_WARP     = 1 << 6,
    FLAG_TRIGGER  = 1 << 7,
    FLAG_NONSTICK = 1 << 8
};

enum TriggerOp {
    TRIG_NONE                = 0,
    TRIG_SET_VSPEED          = 1,
    TRIG_SET_VISIBLE         = 2,
    TRIG_SET_ACTIVE          = 3,
    TRIG_FIRE_USER0          = 4,
    TRIG_FIRST_ROOM_TRAP     = 5,
    TRIG_IF_Y_LT_608_VSPEED  = 6,
    TRIG_SPAWN_KILLPLANE     = 7,
    TRIG_SPAWN_MOONFALL      = 8,
    TRIG_SPAWN_GUTSMAN       = 9,
    TRIG_PLAYER_FIRE         = 10,
    TRIG_SET_VISIBLE_VSPEED  = 11,
    TRIG_SET_IMAGE_LAST      = 12,
    TRIG_DESTROY_TARGET      = 13,
    TRIG_SET_HSPEED          = 14,
    TRIG_CYCLE_SPIKE_SPEED   = 15,
    TRIG_FRUIT_AT_TRIG_VSPEED = 16,
    TRIG_ACTIVATE_BY_TYPE    = 17,
    TRIG_USER0_BY_TYPE       = 18,
    TRIG_USER0_OVERLAP_BY_TYPE = 19,
    TRIG_ACTIVATE_OVERLAP_BY_TYPE = 20,
    TRIG_SNIFIT_SET_PARAM    = 21,
    TRIG_WARP_IF_ORB         = 22,
    TRIG_DESTROY_BY_TYPE     = 23,
    TRIG_FACTORY_YOKU_SPEED  = 24,
    TRIG_DESTROY_LONGFORM_NEGX = 25,
    TRIG_MEGAMAN_SEAL_LASER  = 26,
    TRIG_SPAWN_KRAIDGIEF     = 27,
    TRIG_SPAWN_AT_PACKED_XY  = 28
};

enum DisplayMode {
    DISPLAY_LETTERBOX = 0,  // 358x272 centered in 480x272
    DISPLAY_STRETCH   = 1   // 480x272 fullscreen
};

// RGBA helper: packed 0xAABBGGRR (matches PSP GU GU_COLOR_8888 little-endian bytes R,G,B,A)
static inline uint32_t make_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

// Convert GM8 BGR color literal (e.g. 0x641902 -> R=0x02, G=0x19, B=0x64) to RGBA
static inline uint32_t gm_bgr_to_rgba(uint32_t bgr, uint8_t a = 255) {
    uint8_t r = uint8_t(bgr & 0xFF);
    uint8_t g = uint8_t((bgr >> 8) & 0xFF);
    uint8_t b = uint8_t((bgr >> 16) & 0xFF);
    return make_rgba(r, g, b, a);
}

inline const char* room_name_from_id(int id) {
    static const char* names[] = {
        "rGuy1", "rMegaman", "rZelda", "rKraidgiefLair", "rGraveyard",
        "rMetroid", "rFactoryOutskirts", "rCastlevania", "rGuyEntrance", "rGuyRoad",
        "rBowserBoss", "rKraidgiefBoss", "rDraculaBoss", "rMechaBirdoBoss",
        "rGuyFortress1", "rGuyLabyrinth", "rGuyFortress2", "rGuyTower",
        "rGuyBoss", "rBossRush", "rEnding", "rCredits", "rDev", "rUnlocks",
        "rTitle", "rFiles"
    };
    if (id >= 0 && id < int(sizeof(names) / sizeof(names[0]))) return names[id];
    return "unknown";
}

} // namespace iwbtgr

#endif // IWBTGR_TYPES_H
