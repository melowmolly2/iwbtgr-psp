#!/usr/bin/env python3
"""
IWBTGR 1.5.3 GM8.2 -> Native PSP Binary Asset & Room Compiler (Milestone 1)

Converts sprites, backgrounds/tilesets (splitting >512px textures for PSP GU),
1-bit pixel collision masks, and rGuy1 room data into compact binary formats:
  - assets/textures/*.ptex   (16-byte aligned T8 CLUT or RGBA8888, POT [16..512])
  - assets/sprites.bin       (sprite metadata, frames, atlas UVs, 1-bit pixel masks)
  - assets/rooms/rGuy1.bin   (tiles, instances, creation overrides, trigger actions)
  - assets/manifest.json     (human-readable stats & RAM budget report)
"""

import json
import os
import re
import struct
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

from PIL import Image

SCRIPT_DIR = Path(__file__).resolve().parent
PROJECT_DIR = SCRIPT_DIR.parent
SOURCE_DIR = PROJECT_DIR.parent / "IWBGTR 1.5.3. source"
ASSETS_DIR = PROJECT_DIR / "assets"
TEX_DIR = ASSETS_DIR / "textures"
ROOMS_DIR = ASSETS_DIR / "rooms"

# Must match src/core/types.h exactly
OBJ_TYPE_MAP = {
    "unknown": 0,
    "player": 1,
    "playerStart": 2,
    "bullet": 3,
    "blood": 4,
    "bloodEmitter": 5,
    "gibParticle": 6,
    "gameOver": 7,
    "block": 10,
    "blockNotMerge": 11,
    "blockNise": 12,
    "blockKill": 13,
    "blockTrapDestructible": 14,
    "blockYokuTile": 15,
    "platform": 20,
    "movingPlatform": 21,
    "GuyPlatform": 22,
    "KumoPlatform": 23,
    "RealYoku": 24,
    "FallingBrick": 25,
    "spikeUp": 30,
    "spikeDown": 31,
    "spikeLeft": 32,
    "spikeRight": 33,
    "deliciousFruit": 34,
    "FallingSpike10frame": 35,
    "FakeFallingSpike": 36,
    "RevealingSpikesUp": 37,
    "FirstRoomSpike": 38,
    "FirstRoomSpikeWall": 39,
    "FirstRoomBarrier": 40,
    "SpikeTrap": 41,
    "BoltTrap": 42,
    "trapStar": 43,
    "TheSpikeYouShoot": 44,
    "saveVeryHard": 50,
    "saveHard": 51,
    "saveMedium": 52,
    "trigger": 60,
    "warp": 61,
    "BossTeleporter": 62,
    "cameraHard": 63,
    "GuySkybox": 64,
    "objWater2": 65,
    "SoftlockBlocker": 66,
    "PlayerSign": 67,
    "TextBlock": 68,
    "JumpRefresher": 69,
    "KillPlane": 70,
    "decoStar": 80,
    "decoGameover": 81,
    "decoKumoLayer": 82,
    "kumoLeft": 83,
    "kumoRight": 84,
    "KumoStopper": 85,
    "MoonBigDeco": 86,
    "StaticEgg": 87,
    "GutsStarSmall": 88,
    "GutsStarMedium": 89,
    "GutsStarLarge": 90,
    "Tyson": 91,
    "TysonBrick": 92,
    "TysonDoor": 93,
    "TysonReferee": 94,
    "TysonStar": 95,
    "Snifit": 96,
    "SnifitCannon": 97,
    "secret1": 98,
    "secret1trophy": 99,
    "secret2trophy": 100,
    "secret3trophy": 101,
    "secret4trophy": 102,
    "secret5trophy": 103,
    "secret6trophy": 104,
    "AndDownIGo": 105,
    "triggerLockControls": 106,
    "RealYokuController": 107,
    "RealYokuEndTrigger": 108,
    "WalljumpL": 109,
    "WalljumpR": 110,
    "WeirdYellowWallL": 111,
    "WeirdYellowWallR": 112,
    "blockMini": 113,
    "blockYoku": 114,
    "FactoryYoku": 115,
    "FactoryPlatform": 116,
    "metroidPlatform": 117,
    "OutskirtPlatform": 118,
    "FallingSpike": 119,
    "FallingSpike10frameUp": 120,
    "CycleSpikeUp": 121,
    "CycleSpikeDown": 122,
    "SpikeUpExtend": 123,
    "GraveTrap": 124,
    "KraidSkybox": 125,
    "GraveyardSkybox": 126,
    "FactorySkybox": 127,
    "CastlevaniaSkybox": 128,
    "SnifitBullet": 129,
    "DestroyedBlock": 130,
    "DraculaIntro": 131,
    "Dracula": 132,
    "Dracform": 133,
    "MechaBirdo": 134,
    "ClownCar": 135,
    "Kraidgief": 136,
    "OrbKraidgief": 137,
    "GuyFirst": 138,
    "GuyHead": 139,
    "Geye": 140,
    "RushTeleporter": 141,
    "EndingSkybox": 142,
    "CreditsSkybox": 143,
    "MommyThinker": 144,
    "Dragon": 145,
    "yellowallL": 109,
    "yellowallR": 110,
    "FallingFort": 146,
    "LongForm": 147,
    "AscentPlatform": 148,
    "ShootyBarrier": 149,
    "TourianBarrier": 150,
    "BlownEntrance": 151,
    "WallCrack": 152,
    "FallingCave": 153,
    "FallingBlockTrap": 154,
    "FactoryYokuController": 155,
    "FactorySpinner1": 156,
    "FactorySpinner2": 157,
    "QuickLaser": 158,
    "QuickLaserTimer": 159,
    "DumbBugz": 160,
    "BIRD": 161,
    "HoverGunner": 162,
    "SniperJohn": 163,
    "Lonk": 164,
    "Witch": 165,
    "Grabby": 166,
    "FireChalice": 167,
    "CatThing": 168,
    "Higger": 169,
    "RoadMoon": 170,
    "Samus": 171,
    "OrbMother": 172,
    "OrbBirdo": 173,
    "FireSometimesUpside": 174,
    "ErrorTrap": 175,
    "BowserFireClassic": 176,
    "FallingCeilingSwitch": 177,
    "FallingCeilingSpike": 178,
    "AscentSpeedMod": 179,
    "musicChanger": 198,
    "secret1": 199,
    "secret2": 199,
    "secret3": 199,
    "secret4": 199,
    "secret5": 199,
    "secret6": 199,
    "secret1trophy": 200,
    "secret2trophy": 200,
    "secret3trophy": 200,
    "secret4trophy": 200,
    "secret5trophy": 200,
    "secret6trophy": 200,
    "ZeldaOldMan": 201,
    "ZeldaSword": 202,
    "ZeldaFire": 203,
    "ZeldaHearts": 204,
    "TourianTurret": 205,
    "SpaghettiosDispenser": 206,
    "Spaghettio": 207,
    "Skwee": 208,
    "SkweeTrigger": 209,
    "Crawler": 210,
    "MotherBrainPlatform": 211,
    "MedusaMaker": 212,
    "MedusaHead": 213,
    "MedusaModifier": 214,
    "GhoulGenerator": 215,
    "Ghoul": 216,
    "metroidTrap": 217,
    "Metroid": 218,
    "ChozoOrb": 219,
    "PaintingTrap": 220,
    "SpinningBirdoFloor": 221,
    "Turbine": 222,
    "blockFake": 223,
    "Kamek": 224,
    "Playstation": 225,
    "BouncyFruit": 226,
    "Eggplant": 227,
    "BounceUp": 228,
    "BounceDown": 229,
    "BounceLeft": 230,
    "BounceRight": 231,
    "SpinningFortBrick": 232,
    "Sinistar": 233,
    "ArkaBrick": 234,
    "ArkaBrickShort": 235,
    "RoadCheep": 236,
    "RoadBulletBill": 237,
    "saveVeryEvil": 238,
    "Guybrow": 196,
    "KraidgiefCeiling": 239,
    "KraidgiefFallingSpike": 240,
    "GradiusBugz": 241,
    "GradiusDrones": 242,
    "LuBooHoo": 243,
    "BiggusBrickus": 244,
    "DragonBlock": 245,
    "NatsCat": 246,
    "HillMove": 247,
    "Fire": 248,
    "FirePermanent": 249,
    "FireShort": 250,
    "FireShortPermanent": 251,
    "FireSometimes": 252,
    "FireSometimesPermanent": 253,
    "FireOnce": 254,
    "FireGlow": 255,
    "Glass1": 256,
    "Glass2": 256,
    "Glass3": 256,
    "Glass4": 256,
    "Glass5": 256,
    "GlAsshole": 257,
    "GuyDarkness": 258,
    "CUTE_KITTY_BOOM": 259,
    "DeadBugz": 260,
}

# Must match src/core/types.h
FLAG_VISIBLE  = 1 << 0
FLAG_SOLID    = 1 << 1
FLAG_BLOCK    = 1 << 2
FLAG_PLATFORM = 1 << 3
FLAG_KILLER   = 1 << 4
FLAG_SAVE     = 1 << 5
FLAG_WARP     = 1 << 6
FLAG_TRIGGER  = 1 << 7
FLAG_NONSTICK = 1 << 8

# Must match src/core/types.h
TRIG_NONE                = 0
TRIG_SET_VSPEED          = 1
TRIG_SET_VISIBLE         = 2
TRIG_SET_ACTIVE          = 3
TRIG_FIRE_USER0          = 4
TRIG_FIRST_ROOM_TRAP     = 5
TRIG_IF_Y_LT_608_VSPEED  = 6
TRIG_SPAWN_KILLPLANE     = 7
TRIG_SPAWN_MOONFALL      = 8
TRIG_SPAWN_GUTSMAN       = 9
TRIG_PLAYER_FIRE         = 10
TRIG_SET_VISIBLE_VSPEED  = 11
TRIG_SET_IMAGE_LAST      = 12
TRIG_DESTROY_TARGET      = 13
TRIG_SET_HSPEED          = 14
TRIG_CYCLE_SPIKE_SPEED   = 15
TRIG_FRUIT_AT_TRIG_VSPEED = 16
TRIG_ACTIVATE_BY_TYPE    = 17
TRIG_USER0_BY_TYPE       = 18
TRIG_USER0_OVERLAP_BY_TYPE = 19
TRIG_ACTIVATE_OVERLAP_BY_TYPE = 20
TRIG_SNIFIT_SET_PARAM    = 21
TRIG_WARP_IF_ORB         = 22
TRIG_DESTROY_BY_TYPE     = 23
TRIG_FACTORY_YOKU_SPEED  = 24
TRIG_DESTROY_LONGFORM_NEGX = 25
TRIG_MEGAMAN_SEAL_LASER  = 26
TRIG_SPAWN_KRAIDGIEF     = 27
TRIG_SPAWN_AT_PACKED_XY  = 28

ROOMS_TO_CONVERT = [
    "rGuy1",
    "rMegaman",
    "rZelda",
    "rKraidgiefLair",
    "rGraveyard",
    "rMetroid",
    "rFactoryOutskirts",
    "rCastlevania",
    "rGuyEntrance",
    "rGuyRoad",
    "rBowserBoss",
    "rKraidgiefBoss",
    "rDraculaBoss",
    "rMechaBirdoBoss",
    "rGuyFortress1",
    "rGuyLabyrinth",
    "rGuyFortress2",
    "rGuyTower",
    "rGuyBoss",
    "rBossRush",
    "rEnding",
    "rCredits",
]

ROOM_ID_MAP = {
    "rGuy1": 0,
    "rMegaman": 1,
    "rZelda": 2,
    "rKraidgiefLair": 3,
    "rGraveyard": 4,
    "rMetroid": 5,
    "rFactoryOutskirts": 6,
    "rCastlevania": 7,
    "rGuyEntrance": 8,
    "rGuyRoad": 9,
    "rBowserBoss": 10,
    "rKraidgiefBoss": 11,
    "rDraculaBoss": 12,
    "rMechaBirdoBoss": 13,
    "rGuyFortress1": 14,
    "rGuyLabyrinth": 15,
    "rGuyFortress2": 16,
    "rGuyTower": 17,
    "rGuyBoss": 18,
    "rBossRush": 19,
    "rEnding": 20,
    "rCredits": 21,
    "rDev": 22,
    "rUnlocks": 23,
    "rTitle": 24,
    "rFiles": 25,
}

EXPLICIT_SPRITES = [
    "sprMask",
    "sprPlayerIdle",
    "sprPlayerRunning",
    "sprPlayerJump",
    "sprPlayerFall",
    "sprPlayerSliding",
    "sprBow",
    "sprBullet",
    "sprBlood",
    "sprGibsHead",
    "sprGibsBody",
    "sprGibsArm",
    "sprGibsFoot",
    "sprGameOver",
    "sprSaveMedium",
    "sprSaveNormal",
    "sprSavePoint",
    "sprGuySpikeTrapBarrier",
    "sprCherry",
    "sprSpikeUp",
    "sprSpike",
    "sprSpikeLeft",
    "sprSpikeRight",
    "sprDynamicPlatform01",
    "sprGuyPlatform",
    "sprGuyFallingBrick",
    "sprPlayerSigns",
    "sprWarp",
    "sprBossTele",
    "sprDecoStar",
    "sprKumoLayer",
    "sprKumoLeft",
    "sprKumoRight",
    "sprKumoPlatform",
    "sprMoonBig",
    "sprEgg",
    "sprGutsStarSmall",
    "sprGutsStarMedium",
    "sprGutsStarLarge",
    "sprTextPoint",
    "sprSecret1",
    "sprSecret2",
    "sprSecret3",
    "sprSecret4",
    "sprSecret5",
    "sprSecret6",
    "sprBoltTrap",
    "sprSpikeTrap",
    "sprRealYoku",
    "sprSnifit",
    "sprSnifitBullet",
    "sprSnifitLaser",
    "sprCannon",
    "sprTysonDoor",
    "sprTysonWalk",
    "sprTysonPunch",
    "sprTysonFireball",
    "sprTysonFall",
    "sprTysonGetUp",
    "sprTysonFlex",
    "sprTysonDance",
    "sprDracula",
    "sprDraculaIntro",
    "sprBowserFireClassic",
    "sprBirdo2",
    "sprBirdo3",
    "sprKraidgiefWalk",
    "sprKraidgiefAngryStand",
    "sprKraidgiefDebris",
    "sprGuyJump",
    "sprGuyWalk",
    "sprGuyShot",
    "sprDragonFire",
    "sprGuySpikeTrap",
    "maskTrigger",
    "sprBlock",
    "sprBlockKill",
    "sprBlockNise",
    "sprBlockWana",
    "sprWater",
    "sprSoftlock",
    "sprDumbBugz",
    "sprBIRD",
    "sprTurret",
    "sprError",
    "sprQuickLaser",
    "sprFireMarker",
    "sprControllerMMF2",
    "sprBowser",
    "sprWart",
    "sprWily",
    "sprPropeller",
    "sprBowserRocket",
    "sprClownCarEyes",
    "sprBowserBomb",
    "sprBowserBombFlashing",
    "sprBowserExplosion",
    "sprWartBanzai",
    "sprWilyFireball",
    "sprWilyFirePillar",
    "sprWilyBall",
    "sprDraculaGlass",
    "sprDraculasTrueForm",
    "sprWaddleDeath",
    "sprEctoplasm",
    "sprLaza",
    "sprFlyGuy",
    "sprEggHitbox",
    "sprKraidgiefChop",
    "sprKraidgiefPunch",
    "sprKraidgiefLariet",
    "sprKraidgiefHeadbutt",
    "sprKraidgiefDying",
    "sprKraidgiefFire",
    "sprKGHadouken",
    "sprBlanka",
    "sprKGFireSide",
    "sprKGFireDown",
    "sprDragonDevilism",
    "sprGuyStand",
    "sprGuyDie",
    "sprGeyeNuts",
    "sprGeyePain",
    "sprGeyeSplat",
    "sprGuyTooth",
    "sprGuybrow",
    "sprGuyMouth",
    "sprGrenade",
    "sprTourianDebris",
    "sprZeldaItems",
    "sprMetroidTurretBullet",
    "sprSkreeFreeze",
    "sprSkreeDie",
    "sprCrawlerFrozen",
    "sprMedusa",
    "sprMedusaUp",
    "sprGhoul",
    "sprMetroid",
    "sprKamekPlaystation",
    "sprSaveEvilWake",
    "sprSaveVeryHard",
    "sprDumbBugz",
    "sprDeadBugz",
    "sprTurret",
    "sprTurretDie",
    "sprGradiusBullets",
    "sprFireMarker",
    "sprFireGlow",
    "sprDraculaExplosion",
    "sprCuteKitty",
    "sprKraidgiefSpikeRespawn",
    "sprHillMove",
    "sprGlass1",
    "sprGlass2",
    "sprGlass3",
    "sprGlass4",
    "sprGlass5",
    "sprGlAsshole",
    "sprGuyDarkness",
]

CORE_OBJECTS = [
    "player", "bullet", "blood", "bloodEmitter", "gibParticle", "gameOver",
    "saveMedium", "saveHard", "saveVeryHard", "movingPlatform",
    "DestroyedBlock", "blockNotMerge", "KillPlane", "MoonBigFall",
    "GutsMan", "WalljumpL", "WalljumpR", "playerKiller", "decoParent",
]


def next_pow2_clamped(n: int) -> int:
    p = 16
    while p < n and p < 512:
        p *= 2
    return min(p, 512)


def parse_kv(path: Path) -> Dict[str, str]:
    out = {}
    if not path.exists():
        return out
    for raw in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw.strip()
        if not line or "=" not in line:
            continue
        k, v = line.split("=", 1)
        out[k.strip()] = v.strip()
    return out


def eval_num(expr: str) -> float:
    s = expr.strip()
    m = re.fullmatch(r"mmf_speed\(([-+0-9.eE]+)\)", s)
    if m:
        return float(m.group(1)) / 8.0
    if re.fullmatch(r"[-+0-9./* ()]+", s):
        return float(eval(s, {"__builtins__": {}}, {}))
    raise ValueError(f"Cannot evaluate numeric expression: {expr!r}")


def write_ptex(path: Path, img: Image.Image, force_rgba: bool = False) -> Tuple[int, int, str, int]:
    """Write a POT [16..512] .ptex file. Returns (tex_w, tex_h, fmt_name, total_bytes)."""
    rgba = img.convert("RGBA")
    src_w, src_h = rgba.size
    if src_w > 512 or src_h > 512:
        raise ValueError(f"Image exceeds PSP GU 512x512 limit: {path} ({src_w}x{src_h})")

    tex_w = next_pow2_clamped(src_w)
    tex_h = next_pow2_clamped(src_h)
    canvas = Image.new("RGBA", (tex_w, tex_h), (0, 0, 0, 0))
    canvas.paste(rgba, (0, 0))

    raw_pixels = list(canvas.get_flattened_data() if hasattr(canvas, "get_flattened_data") else canvas.getdata())
    # Treat alpha == 0 pixels as canonical transparent (0,0,0,0) for tighter palettes
    norm_pixels = [(0, 0, 0, 0) if p[3] == 0 else p for p in raw_pixels]

    unique = None
    if not force_rgba:
        unique = set(norm_pixels)
        unique.discard((0, 0, 0, 0))

    path.parent.mkdir(parents=True, exist_ok=True)
    if unique is not None and len(unique) <= 255:
        fmt = 1  # PTEX_T8_CLUT
        fmt_name = "T8_CLUT"
        pal_list = [(0, 0, 0, 0)] + sorted(unique)
        color_to_idx = {c: i for i, c in enumerate(pal_list)}
        while len(pal_list) < 256:
            pal_list.append((0, 0, 0, 0))

        pal_bytes = bytearray()
        for r, g, b, a in pal_list:
            pal_bytes.extend((r, g, b, a))

        pix_bytes = bytes(color_to_idx[p] for p in norm_pixels)
        pal_size = len(pal_bytes)  # 1024
        pix_size = len(pix_bytes)  # tex_w * tex_h
        header = struct.pack(
            "<4sHHHHB3sIIII",
            b"PTEX", tex_w, tex_h, src_w, src_h,
            fmt, b"\x00\x00\x00",
            pal_size, pix_size, 0, 0
        )
        assert len(header) == 32
        data = header + bytes(pal_bytes) + pix_bytes
    else:
        fmt = 2  # PTEX_RGBA8888
        fmt_name = "RGBA8888"
        pix_bytes = bytearray()
        for r, g, b, a in norm_pixels:
            pix_bytes.extend((r, g, b, a))
        pal_size = 0
        pix_size = len(pix_bytes)
        header = struct.pack(
            "<4sHHHHB3sIIII",
            b"PTEX", tex_w, tex_h, src_w, src_h,
            fmt, b"\x00\x00\x00",
            pal_size, pix_size, 0, 0
        )
        assert len(header) == 32
        data = header + bytes(pix_bytes)

    path.write_bytes(data)
    return tex_w, tex_h, fmt_name, len(data)


def load_objects() -> Dict[str, dict]:
    objs = {}
    obj_dir = SOURCE_DIR / "objects"
    for p in obj_dir.glob("*.txt"):
        kv = parse_kv(p)
        objs[p.stem] = {
            "name": p.stem,
            "sprite": kv.get("sprite", ""),
            "visible": int(kv.get("visible", "1") or "1"),
            "solid": int(kv.get("solid", "0") or "0"),
            "depth": int(kv.get("depth", "0") or "0"),
            "parent": kv.get("parent", ""),
            "mask": kv.get("mask", ""),
        }
    return objs


def resolve_ancestors(objs: Dict[str, dict], name: str) -> List[str]:
    chain = []
    cur = name
    seen = set()
    while cur and cur not in seen:
        seen.add(cur)
        chain.append(cur)
        cur = objs.get(cur, {}).get("parent", "")
    return chain


def object_flags(objs: Dict[str, dict], name: str) -> int:
    info = objs.get(name, {})
    chain = set(resolve_ancestors(objs, name))
    flags = 0
    if info.get("visible", 1):
        flags |= FLAG_VISIBLE
    if info.get("solid", 0):
        flags |= FLAG_SOLID
    if "block" in chain or name in ("block", "blockNotMerge", "blockMini", "blockYokuTile", "blockYoku", "FactoryYoku", "FirstRoomBarrier", "TysonDoor", "blockTrapDestructible", "RealYoku"):
        flags |= FLAG_BLOCK
    if "platform" in chain or name in ("platform", "movingPlatform", "GuyPlatform", "KumoPlatform", "FactoryPlatform", "metroidPlatform", "OutskirtPlatform", "RealYoku", "FallingBrick"):
        flags |= FLAG_PLATFORM
    if "playerKiller" in chain:
        flags |= FLAG_KILLER
    if "saveVeryHard" in chain or name in ("saveVeryHard", "saveHard", "saveMedium"):
        flags |= FLAG_SAVE
    if "warp" in chain or name in ("warp", "BossTeleporter", "RushTeleporter"):
        flags |= FLAG_WARP
    if name == "trigger":
        flags |= FLAG_TRIGGER
    return flags


def parse_sprite(name: str) -> Optional[dict]:
    sdir = SOURCE_DIR / "sprites" / name
    stxt = sdir / "sprite.txt"
    if not stxt.exists():
        return None
    kv = parse_kv(stxt)
    frame_count = int(kv.get("frames", "0"))
    if frame_count <= 0:
        return None
    frames = []
    for i in range(frame_count):
        fp = sdir / f"{i}.png"
        if not fp.exists():
            break
        frames.append(Image.open(fp).convert("RGBA"))
    if not frames:
        return None
    fw, fh = frames[0].size
    return {
        "name": name,
        "origin_x": int(kv.get("origin_x", "0")),
        "origin_y": int(kv.get("origin_y", "0")),
        "bbox_left": int(kv.get("bbox_left", "0")),
        "bbox_top": int(kv.get("bbox_top", "0")),
        "bbox_right": int(kv.get("bbox_right", str(fw - 1))),
        "bbox_bottom": int(kv.get("bbox_bottom", str(fh - 1))),
        "collision_shape": int(kv.get("collision_shape", "1")),
        "alpha_tolerance": int(kv.get("alpha_tolerance", "0")),
        "per_frame_colliders": int(kv.get("per_frame_colliders", "0")),
        "frame_w": fw,
        "frame_h": fh,
        "images": frames,
    }


class ShelfPacker:
    """Packs sprite frames into 512x512 (or smaller POT) sheets with 1px padding."""

    def __init__(self, max_w: int = 512, max_h: int = 512):
        self.max_w = max_w
        self.max_h = max_h
        self.sheets: List[Image.Image] = []
        self.placements: List[Tuple[int, int, int, int, int]] = []
        self.cur_x = 1
        self.cur_y = 1
        self.row_h = 0
        self._new_sheet()

    def _new_sheet(self):
        self.sheets.append(Image.new("RGBA", (self.max_w, self.max_h), (0, 0, 0, 0)))
        self.cur_x = 1
        self.cur_y = 1
        self.row_h = 0

    def pack(self, img: Image.Image) -> Tuple[int, int, int, int, int]:
        w, h = img.size
        pad = 1
        if w + pad * 2 > self.max_w or h + pad * 2 > self.max_h:
            raise ValueError(f"Frame too large for atlas: {w}x{h}")
        if self.cur_x + w + pad > self.max_w:
            self.cur_x = 1
            self.cur_y += self.row_h + pad
            self.row_h = 0
        if self.cur_y + h + pad > self.max_h:
            self._new_sheet()
        sheet_idx = len(self.sheets) - 1
        u, v = self.cur_x, self.cur_y
        self.sheets[sheet_idx].paste(img, (u, v))
        self.cur_x += w + pad
        self.row_h = max(self.row_h, h)
        return sheet_idx, u, v, w, h

    def crop_sheet_height(self, sheet: Image.Image) -> Image.Image:
        bbox = sheet.getbbox()
        if not bbox:
            return sheet.crop((0, 0, 16, 16))
        max_x = min(self.max_w, max(16, bbox[2] + 1))
        max_y = min(self.max_h, max(16, bbox[3] + 1))
        return sheet.crop((0, 0, next_pow2_clamped(max_x), next_pow2_clamped(max_y)))


def resolve_source_dir(explicit: Optional[str] = None) -> Path:
    candidates: List[Path] = []
    if explicit:
        candidates.append(Path(explicit))
    env_dir = os.environ.get("IWBTGR_SOURCE_DIR", "").strip()
    if env_dir:
        candidates.append(Path(env_dir))
    candidates.append(PROJECT_DIR.parent / "IWBGTR 1.5.3. source")
    candidates.append(PROJECT_DIR.parent / "IWBTGR Source 1.5.3 (1)" / "IWBGTR 1.5.3. source")
    candidates.extend(sorted(PROJECT_DIR.parent.glob("*IWBTGR*Source*/IWBGTR 1.5.3. source")))
    for cand in candidates:
        if cand.exists() and (cand / "rooms").exists() and (cand / "objects").exists():
            return cand.resolve()
    return candidates[0] if candidates else (PROJECT_DIR.parent / "IWBGTR 1.5.3. source")


def parse_gml_creation_code(path: Path, inst_x: float = 0.0, inst_y: float = 0.0) -> Tuple[dict, List[Tuple[int, int, int, float]]]:
    """
    Parse an instance's <hex>.gml file.
    Returns (props_dict, actions_list) where each action is (mode, op, target_hex, value).
    """
    props = {}
    actions: List[Tuple[int, int, int, float]] = []
    if not path.exists():
        return props, actions

    text = path.read_text(encoding="utf-8", errors="ignore")
    # Strip // comments
    lines = []
    for line in text.splitlines():
        idx = line.find("//")
        if idx != -1:
            line = line[:idx]
        lines.append(line)
    clean = "\n".join(lines).strip()
    if not clean:
        return props, actions

    # Extract quoted strings for o="...", t="...", c="...", type="...", str="..."
    str_props = {}
    for key in ("o", "t", "c", "type", "str", "song"):
        m = re.search(rf'\b{key}\s*=\s*"([^"]*)"', clean, re.DOTALL)
        if m:
            str_props[key] = m.group(1)

    unquoted = re.sub(r'"[^"]*"', '""', clean, flags=re.DOTALL)
    for key in ("image_xscale", "image_yscale", "image_angle", "depth", "visible", "hspeed", "vspeed",
                "warpX", "warpY", "warpXhoff", "warpYvoff", "my_id", "noFirst", "nonstick",
                "rotato", "lase", "length", "delay"):
        m = re.search(rf'\b{key}\s*=\s*([-+0-9./* ()]+)', unquoted)
        if m:
            val_s = m.group(1).strip().rstrip(";")
            if val_s == "false":
                props[key] = 0.0
            elif val_s == "true":
                props[key] = 1.0
            else:
                try:
                    props[key] = eval_num(val_s)
                except ValueError:
                    pass
    if "c" not in str_props:
        m_c = re.search(r'\bc\s*=\s*([-+0-9./* ()]+)', clean)
        if m_c:
            val_s = m_c.group(1).strip().rstrip(";")
            try:
                props["c_num"] = eval_num(val_s)
            except ValueError:
                pass
    for key in ("visible", "nonstick"):
        m = re.search(rf'\b{key}\s*=\s*(true|false)', clean)
        if m:
            props[key] = 1.0 if m.group(1) == "true" else 0.0

    m_room = re.search(r'\broomTo\s*=\s*([A-Za-z0-9_]+)', clean)
    if m_room:
        props["roomTo"] = m_room.group(1)

    m_i = re.search(r'\bi\s*=\s*([A-Za-z0-9_]+)', clean)
    if m_i:
        target = m_i.group(1)
        if target == "id":
            props["trigger_target_hex"] = 0
        elif target == "player":
            props["trigger_target_hex"] = 0xFFFFFFFF
        elif target == "instance_place":
            props["trigger_target_name"] = "instance_place_fruit"
            props["trigger_target_hex"] = 0
        elif re.match(r'^r[A-Za-z0-9]+_[0-9A-Fa-f]+$', target):
            props["trigger_target_hex"] = int(target.split("_", 1)[1], 16)
        else:
            # Named object like Tyson / SnifitCannon
            props["trigger_target_name"] = target
            props["trigger_target_hex"] = 0

    if "type" in str_props:
        props["type"] = str_props["type"]
    if "song" in str_props:
        props["song"] = str_props["song"]
    if "str" in str_props:
        props["str"] = str_props["str"]

    default_target = int(props.get("trigger_target_hex", 0))
    target_name = props.get("trigger_target_name", "")

    def eval_xy_expr(expr: str) -> float:
        s = re.sub(r'\bx\b', f"({inst_x})", expr.strip())
        s = re.sub(r'\by\b', f"({inst_y})", s)
        return eval_num(s)

    for mode_key, mode_id in (("o", 0), ("t", 1), ("c", 2)):
        body = str_props.get(mode_key, "").strip()
        if not body:
            continue

        # Multi-target FirstRoomSpike + FirstRoomBarrier trap
        m_fr = re.search(
            r'with\s*\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\s*\{[^}]*with\s*\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\s*event_user\(0\)',
            body, re.DOTALL
        )
        if m_fr:
            spike_hex = int(m_fr.group(1), 16)
            barrier_hex = int(m_fr.group(2), 16)
            actions.append((mode_id, TRIG_FIRST_ROOM_TRAP, spike_hex, float(barrier_hex)))
            continue

        # Megaman QuickLaser seal trigger
        if "QuickLaserTimer.active=0" in body or "QuickLaserTimer.active = 0" in body:
            actions.append((mode_id, TRIG_MEGAMAN_SEAL_LASER, 0, 0.0))
            continue

        # rGuyRoad dragon-orb gate warp trigger
        if "savedata('orb_dragon')" in body or 'savedata("orb_dragon")' in body:
            m_go = re.search(r'room_goto\s*\(\s*([A-Za-z0-9_]+)\s*\)', body)
            if m_go and m_go.group(1) in ROOM_ID_MAP:
                actions.append((mode_id, TRIG_WARP_IF_ORB, 1 << 6, float(ROOM_ID_MAP[m_go.group(1)])))
                continue

        # rKraidgiefBoss dynamic Kraidgief spawn trigger
        if re.search(r'instance_create\s*\(\s*128\s*,\s*896\s*,\s*Kraidgief\s*\)', body):
            actions.append((mode_id, TRIG_SPAWN_KRAIDGIEF, 0, 0.0))
            continue

        # rFactoryOutskirts FactoryYokuController speed changes
        m_fys = re.search(r'FactoryYokuController\.blk_spd\s*=\s*([-+0-9./* ()]+)', body)
        if m_fys:
            actions.append((mode_id, TRIG_FACTORY_YOKU_SPEED, 0, eval_num(m_fys.group(1))))
            continue

        # rFactoryOutskirts FactoryYoku teardown
        if "with (FactoryYoku) instance_destroy()" in body:
            actions.append((mode_id, TRIG_DESTROY_BY_TYPE, OBJ_TYPE_MAP["FactoryYoku"], 0.0))
            actions.append((mode_id, TRIG_DESTROY_BY_TYPE, OBJ_TYPE_MAP["FactoryYokuController"], 0.0))
            continue

        # rKraidgiefLair FallingCave overlap activation
        if "with (FallingCave)" in body and "place_meeting" in body:
            actions.append((mode_id, TRIG_ACTIVATE_OVERLAP_BY_TYPE, OBJ_TYPE_MAP["FallingCave"], 1.0))
            continue

        # rMetroid RevealingSpikesUp overlap event_user(0)
        if "with (RevealingSpikesUp)" in body and "event_user(0)" in body:
            actions.append((mode_id, TRIG_USER0_OVERLAP_BY_TYPE, OBJ_TYPE_MAP["RevealingSpikesUp"], 0.0))
            continue

        # rGuy1 SnifitCannon param triggers
        if target_name == "SnifitCannon":
            if re.search(r'\blase\s*=\s*1\b', body):
                actions.append((mode_id, TRIG_SNIFIT_SET_PARAM, 0, 2.0))
                continue
            if re.search(r'\brotato\s*=\s*1\b', body):
                actions.append((mode_id, TRIG_SNIFIT_SET_PARAM, 0, 1.0))
                continue

        # rGuyTower LongForm off-screen cleanup
        if target_name == "LongForm" and "if (x<0) instance_destroy()" in body:
            actions.append((mode_id, TRIG_DESTROY_LONGFORM_NEGX, 0, 0.0))
            continue

        # if (y<608 && vspeed<=0) {vspeed=36 ...}
        m_if = re.search(r'if\s*\(y<608.*?vspeed\s*=\s*([-+0-9.]+)', body)
        if m_if:
            actions.append((mode_id, TRIG_IF_Y_LT_608_VSPEED, default_target, float(m_if.group(1))))
            continue

        # with (rXXX_XXXX) active=true/1
        matched_any = False
        for m_act in re.finditer(r'with\s*\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\s*active\s*=\s*(true|1)', body):
            actions.append((mode_id, TRIG_SET_ACTIVE, int(m_act.group(1), 16), 1.0))
            matched_any = True

        # with (rXXX_XXXX) event_user(0)
        for m_eu in re.finditer(r'with\s*\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\s*event_user\(0\)', body):
            actions.append((mode_id, TRIG_FIRE_USER0, int(m_eu.group(1), 16), 0.0))
            matched_any = True

        # with (rXXX_XXXX) instance_destroy()  (also supports braced blocks)
        for m_des in re.finditer(r'with\s*\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\s*(?:\{[^}]*)?instance_destroy\(\)', body, re.DOTALL):
            actions.append((mode_id, TRIG_DESTROY_TARGET, int(m_des.group(1), 16), 0.0))
            matched_any = True

        # (rXXX_XXXX).vspeed=mmf_speed(...)
        for m_tv in re.finditer(r'\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\.vspeed\s*=\s*([A-Za-z0-9_()+\-.]+)', body):
            actions.append((mode_id, TRIG_SET_VSPEED, int(m_tv.group(1), 16), eval_num(m_tv.group(2))))
            matched_any = True

        # (rXXX_XXXX).hspeed=mmf_speed(...)
        for m_th in re.finditer(r'\(r[A-Za-z0-9]+_([0-9A-Fa-f]+)\)\.hspeed\s*=\s*([A-Za-z0-9_()+\-.]+)', body):
            actions.append((mode_id, TRIG_SET_HSPEED, int(m_th.group(1), 16), eval_num(m_th.group(2))))
            matched_any = True

        # with (CycleSpikeUp) image_speed=mmf_animspeed(...)
        m_cs = re.search(r'with\s*\(CycleSpikeUp\)\s*image_speed\s*=\s*mmf_animspeed\(([-+0-9.]+)\)', body)
        if m_cs:
            actions.append((mode_id, TRIG_CYCLE_SPIKE_SPEED, 0, float(m_cs.group(1)) / 100.0))
            matched_any = True

        if matched_any:
            continue

        if target_name == "instance_place_fruit":
            m_vs = re.search(r'\bvspeed\s*=\s*([A-Za-z0-9_()+\-.]+)', body)
            if m_vs:
                actions.append((mode_id, TRIG_FRUIT_AT_TRIG_VSPEED, 0, eval_num(m_vs.group(1))))
                continue

        if "instance_destroy()" in body and default_target not in (0, 0xFFFFFFFF):
            actions.append((mode_id, TRIG_DESTROY_TARGET, default_target, 0.0))
        elif "instance_create(3200,412,KillPlane)" in body:
            actions.append((mode_id, TRIG_SPAWN_KILLPLANE, 0, 0.0))
        elif "instance_create(0,0,MoonBigFall)" in body:
            actions.append((mode_id, TRIG_SPAWN_MOONFALL, 0, 0.0))
        elif "instance_create(3627,1719,GutsMan)" in body:
            actions.append((mode_id, TRIG_SPAWN_GUTSMAN, 0, 0.0))
        elif "if (fire=0) fire=1" in body:
            actions.append((mode_id, TRIG_PLAYER_FIRE, 0xFFFFFFFF, 1.0))
        elif "if (fire=1) fire=2" in body:
            actions.append((mode_id, TRIG_PLAYER_FIRE, 0xFFFFFFFF, 2.0))
        elif "image_index=image_number-1" in body:
            actions.append((mode_id, TRIG_SET_IMAGE_LAST, default_target, 0.0))
        elif target_name in OBJ_TYPE_MAP and "event_user(0)" in body:
            actions.append((mode_id, TRIG_USER0_BY_TYPE, OBJ_TYPE_MAP[target_name], 0.0))
        elif target_name in OBJ_TYPE_MAP and re.search(r'\bspd\s*=\s*([A-Za-z0-9_()+\-.]+)', body):
            m_spd = re.search(r'\bspd\s*=\s*([A-Za-z0-9_()+\-.]+)', body)
            actions.append((mode_id, TRIG_ACTIVATE_BY_TYPE, OBJ_TYPE_MAP[target_name], eval_num(m_spd.group(1))))
        elif target_name in OBJ_TYPE_MAP and re.search(r'\bgo\s*=\s*1\b', body):
            actions.append((mode_id, TRIG_ACTIVATE_BY_TYPE, OBJ_TYPE_MAP[target_name], 1.0))
        else:
            # General instance_create(expr_x, expr_y, ObjName) spawners (may appear multiple times)
            spawn_matches = list(re.finditer(r'instance_create\s*\(([^,]+),([^,]+),\s*([A-Za-z0-9_]+)\s*\)', body))
            spawned_any = False
            for m_sp in spawn_matches:
                obj_cls = m_sp.group(3)
                if obj_cls not in OBJ_TYPE_MAP:
                    continue
                try:
                    sx = max(0, min(65535, int(round(eval_xy_expr(m_sp.group(1))))))
                    sy = max(0, min(65535, int(round(eval_xy_expr(m_sp.group(2))))))
                except ValueError:
                    continue
                packed = (sx << 16) | sy
                actions.append((mode_id, TRIG_SPAWN_AT_PACKED_XY, packed, float(OBJ_TYPE_MAP[obj_cls])))
                spawned_any = True
            if spawned_any:
                continue

            m_vis = re.search(r'\bvisible\s*=\s*1', body)
            m_vs = re.search(r'\bvspeed\s*=\s*([A-Za-z0-9_()+\-.]+)', body)
            if m_vis and m_vs:
                actions.append((mode_id, TRIG_SET_VISIBLE_VSPEED, default_target, eval_num(m_vs.group(1))))
            elif m_vs:
                actions.append((mode_id, TRIG_SET_VSPEED, default_target, eval_num(m_vs.group(1))))
            elif m_vis:
                actions.append((mode_id, TRIG_SET_VISIBLE, default_target, 1.0))

    return props, actions


def convert_all_rooms():
    if not SOURCE_DIR.exists():
        print(f"ERROR: Source directory not found: {SOURCE_DIR}", file=sys.stderr)
        sys.exit(1)

    TEX_DIR.mkdir(parents=True, exist_ok=True)
    ROOMS_DIR.mkdir(parents=True, exist_ok=True)

    for old in TEX_DIR.glob("*.ptex"):
        old.unlink()
    for old in ROOMS_DIR.glob("*.bin"):
        old.unlink()

    objs = load_objects()

    # Pass 1: parse metadata, instances, tiles, and gather union of objects/sprites/backgrounds
    rooms_parsed = []
    used_objects = set(CORE_OBJECTS)
    needed_bgs = {"bgHomeCollege"}

    for rname in ROOMS_TO_CONVERT:
        rdir = SOURCE_DIR / "rooms" / rname
        if not rdir.exists():
            print(f"WARNING: room directory missing: {rdir}")
            continue
        room_kv = parse_kv(rdir / "room.txt")
        bg0_source = room_kv.get("bg_source0", "")
        if bg0_source:
            needed_bgs.add(bg0_source)

        raw_instances = []
        inst_file = rdir / "instances.txt"
        if inst_file.exists():
            for line in inst_file.read_text(encoding="utf-8", errors="ignore").splitlines():
                line = line.strip()
                if not line:
                    continue
                p = line.split(",")
                if len(p) < 10:
                    continue
                obj_name = p[0]
                used_objects.add(obj_name)
                raw_instances.append({
                    "obj_name": obj_name,
                    "x": float(p[1]),
                    "y": float(p[2]),
                    "hex_str": p[3],
                    "hex_id": int(p[3], 16),
                    "xscale": float(p[5]),
                    "yscale": float(p[6]),
                    "angle": float(p[8]),
                })

        layers_file = rdir / "layers.txt"
        layers = [int(x.strip()) for x in layers_file.read_text().splitlines() if x.strip()] if layers_file.exists() else []
        raw_tiles = []
        for depth in layers:
            tf = rdir / f"{depth}.txt"
            if not tf.exists():
                continue
            for line in tf.read_text(encoding="utf-8", errors="ignore").splitlines():
                p = line.strip().split(",")
                if len(p) < 7:
                    continue
                bg_name = p[0]
                needed_bgs.add(bg_name)
                raw_tiles.append((
                    depth, bg_name,
                    int(float(p[1])), int(float(p[2])),
                    int(float(p[3])), int(float(p[4])),
                    int(float(p[5])), int(float(p[6])),
                ))

        rooms_parsed.append({
            "name": rname,
            "dir": rdir,
            "kv": room_kv,
            "bg0_source": bg0_source,
            "raw_instances": raw_instances,
            "raw_tiles": raw_tiles,
        })

    # Collect required sprites
    sprite_names = set(EXPLICIT_SPRITES)
    for oname in used_objects:
        info = objs.get(oname)
        if not info:
            continue
        if info["sprite"]:
            sprite_names.add(info["sprite"])
        if info["mask"]:
            sprite_names.add(info["mask"])

    textures_meta = []

    def register_texture(rel_path: str, img: Image.Image, force_rgba: bool = False) -> int:
        full = ASSETS_DIR / rel_path
        tw, th, fmt_name, nbytes = write_ptex(full, img, force_rgba=force_rgba)
        tid = len(textures_meta)
        textures_meta.append({
            "id": tid,
            "path": rel_path.replace("\\", "/"),
            "tex_w": tw,
            "tex_h": th,
            "src_w": img.size[0],
            "src_h": img.size[1],
            "format": fmt_name,
            "bytes": nbytes,
        })
        return tid

    packer = ShelfPacker(512, 512)
    standalone_spr_frames = []
    parsed_sprites = []
    frame_placements: Dict[Tuple[str, int], Tuple[int, int, int, int, int]] = {}

    for sname in sorted(sprite_names):
        sp = parse_sprite(sname)
        if not sp:
            continue
        parsed_sprites.append(sp)
        for fi, fimg in enumerate(sp["images"]):
            fw, fh = fimg.size
            if fw > 508 or fh > 508:
                if fw > 512 or fh > 512:
                    scale = min(512.0 / fw, 512.0 / fh)
                    nw, nh = max(1, int(round(fw * scale))), max(1, int(round(fh * scale)))
                    simg = fimg.resize((nw, nh), Image.NEAREST)
                else:
                    simg = fimg
                standalone_spr_frames.append((sname, fi, simg))
            else:
                sh_idx, u, v, w, h = packer.pack(fimg)
                frame_placements[(sname, fi)] = (sh_idx, u, v, w, h)

    sheet_tex_ids = []
    for si, sh in enumerate(packer.sheets):
        cropped = packer.crop_sheet_height(sh)
        tid = register_texture(f"textures/spr_sheet_{si}.ptex", cropped)
        sheet_tex_ids.append(tid)

    standalone_tex_map = {}
    for sname, fi, simg in standalone_spr_frames:
        safe = re.sub(r"[^A-Za-z0-9_]", "_", sname)
        tid = register_texture(f"textures/spr_{safe}_{fi}.ptex", simg)
        standalone_tex_map[(sname, fi)] = (tid, 0, 0, simg.size[0], simg.size[1])

    # Load and split backgrounds/tilesets
    bg_quads: Dict[str, List[Tuple[int, int, int, int, int]]] = {}
    for bg_name in sorted(needed_bgs):
        bp = SOURCE_DIR / "backgrounds" / f"{bg_name}.png"
        if not bp.exists():
            print(f"WARNING: background missing: {bp}")
            continue
        bimg = Image.open(bp).convert("RGBA")
        bw, bh = bimg.size
        quads = []
        cols = (bw + 511) // 512
        rows = (bh + 511) // 512
        for qy in range(rows):
            for qx in range(cols):
                x0, y0 = qx * 512, qy * 512
                x1, y1 = min(bw, x0 + 512), min(bh, y0 + 512)
                crop = bimg.crop((x0, y0, x1, y1))
                if crop.getbbox() is None:
                    continue
                suffix = f"_q{qx}_{qy}" if (cols > 1 or rows > 1) else ""
                tid = register_texture(f"textures/bg_{bg_name}{suffix}.ptex", crop)
                quads.append((qx, qy, tid, x1 - x0, y1 - y0))
        bg_quads[bg_name] = quads

    def resolve_bg_quad(bg_name: str, qx: int, qy: int) -> int:
        for (cx, cy, tid, _, _) in bg_quads.get(bg_name, []):
            if cx == qx and cy == qy:
                return tid
        return -1

    # Write sprites.bin
    sprite_id_map: Dict[str, int] = {}
    frames_bin = bytearray()
    mask_blob = bytearray()
    sprites_bin_entries = bytearray()
    total_frames = 0

    for sid, sp in enumerate(parsed_sprites):
        sname = sp["name"]
        sprite_id_map[sname] = sid
        first_frame = total_frames
        fcount = len(sp["images"])
        for fi in range(fcount):
            if (sname, fi) in standalone_tex_map:
                tid, u, v, w, h = standalone_tex_map[(sname, fi)]
            else:
                sh_idx, u, v, w, h = frame_placements[(sname, fi)]
                tid = sheet_tex_ids[sh_idx]
            frames_bin.extend(struct.pack("<HHHHHH", tid, u, v, w, h, 0))
            total_frames += 1

        fw, fh = sp["frame_w"], sp["frame_h"]
        stride = (fw + 7) // 8
        if sp["collision_shape"] == 0:
            mask_offset = len(mask_blob)
            mask_count = fcount if sp["per_frame_colliders"] else 1
            tol = sp["alpha_tolerance"]
            for mi in range(mask_count):
                pix = sp["images"][mi].load()
                for y in range(fh):
                    row_byte = 0
                    bit = 7
                    for x in range(fw):
                        a = pix[x, y][3]
                        if a > tol:
                            row_byte |= (1 << bit)
                        bit -= 1
                        if bit < 0:
                            mask_blob.append(row_byte)
                            row_byte = 0
                            bit = 7
                    if bit != 7:
                        mask_blob.append(row_byte)
        else:
            mask_offset = 0xFFFFFFFF
            mask_count = 0

        name_b = sname.encode("ascii", errors="ignore")[:47].ljust(48, b"\x00")
        sprites_bin_entries.extend(struct.pack(
            "<48shhhhhhHHBBHIIHH",
            name_b,
            sp["origin_x"], sp["origin_y"],
            sp["bbox_left"], sp["bbox_top"], sp["bbox_right"], sp["bbox_bottom"],
            fw, fh,
            sp["collision_shape"], 1 if sp["per_frame_colliders"] else 0,
            fcount, first_frame, mask_offset, stride, mask_count
        ))

    spr_hdr = struct.pack("<4sIII", b"SPRB", 1, len(textures_meta), len(parsed_sprites))
    tex_tbl = bytearray()
    for tm in textures_meta:
        tex_tbl.extend(tm["path"].encode("ascii")[:63].ljust(64, b"\x00"))
    (ASSETS_DIR / "sprites.bin").write_bytes(
        spr_hdr + bytes(tex_tbl) + bytes(sprites_bin_entries) + bytes(frames_bin) + bytes(mask_blob)
    )

    hc_tid = resolve_bg_quad("bgHomeCollege", 0, 0)
    rooms_manifest = {}

    for rp in rooms_parsed:
        rname = rp["name"]
        rdir = rp["dir"]
        room_kv = rp["kv"]
        room_w = int(room_kv["width"])
        room_h = int(room_kv["height"])
        room_speed = int(room_kv.get("roomspeed", "50"))
        bg_color = int(room_kv.get("bg_color", "0"))
        bg0_source = rp["bg0_source"]
        bg0_stretch = int(room_kv.get("bg_stretch0", "0"))
        bg0_tile_h = int(room_kv.get("bg_tile_h0", "0"))
        bg0_tile_v = int(room_kv.get("bg_tile_v0", "0"))

        out_tiles = []
        for (depth, bg_name, tx, ty, u, v, w, h) in rp["raw_tiles"]:
            if tx < -2048 or ty < -2048 or tx > room_w + 2048 or ty > room_h + 2048:
                continue
            cdepth = max(-32767, min(32767, depth))
            y_rem = h
            cur_v = v
            cur_ty = ty
            while y_rem > 0:
                qy = cur_v // 512
                lv = cur_v % 512
                sh = min(y_rem, 512 - lv)
                x_rem = w
                cur_u = u
                cur_tx = tx
                while x_rem > 0:
                    qx = cur_u // 512
                    lu = cur_u % 512
                    sw = min(x_rem, 512 - lu)
                    tid = resolve_bg_quad(bg_name, qx, qy)
                    if tid >= 0:
                        out_tiles.append((cdepth, tid, cur_tx, cur_ty, lu, lv, sw, sh))
                    cur_u += sw
                    cur_tx += sw
                    x_rem -= sw
                cur_v += sh
                cur_ty += sh
                y_rem -= sh

        out_tiles.sort(key=lambda t: -t[0])

        out_instances = []
        out_actions = []
        unparsed_triggers = 0

        for inst in rp["raw_instances"]:
            oname = inst["obj_name"]
            oinfo = objs.get(oname, {"sprite": "", "visible": 1, "solid": 0, "depth": 0, "mask": ""})
            otype = OBJ_TYPE_MAP.get(oname, 0)
            spr_id = sprite_id_map.get(oinfo["sprite"], -1)
            msk_id = sprite_id_map.get(oinfo["mask"], -1)
            depth = int(oinfo["depth"])
            flags = object_flags(objs, oname)
            xs = inst["xscale"]
            ys = inst["yscale"]
            hs = 0.0
            vs = 0.0
            warp_room = -1
            warp_x = 0.0
            warp_y = 0.0
            warp_xhoff = 0.0
            warp_yvoff = 0.0
            param_i = 0
            trig_target = 0

            gml_path = rdir / f"{inst['hex_str']}.gml"
            props, actions = parse_gml_creation_code(gml_path, inst["x"], inst["y"])
            inst_angle = inst["angle"]
            if "image_xscale" in props:
                xs = props["image_xscale"]
            if "image_yscale" in props:
                ys = props["image_yscale"]
            if "image_angle" in props:
                inst_angle = props["image_angle"]
            if "depth" in props:
                depth = int(props["depth"])
            if "visible" in props:
                if props["visible"] == 0.0:
                    flags &= ~FLAG_VISIBLE
                else:
                    flags |= FLAG_VISIBLE
            if "nonstick" in props and props["nonstick"] != 0.0:
                flags |= FLAG_NONSTICK
            if "hspeed" in props:
                hs = props["hspeed"]
            if "vspeed" in props:
                vs = props["vspeed"]
            if "roomTo" in props:
                warp_room = ROOM_ID_MAP.get(props["roomTo"], -1)
            if "warpX" in props:
                warp_x = props["warpX"]
            if "warpY" in props:
                warp_y = props["warpY"]
            if "warpXhoff" in props:
                warp_xhoff = props["warpXhoff"]
            if "warpYvoff" in props:
                warp_yvoff = props["warpYvoff"]
            if oname == "QuickLaser":
                if "c_num" in props:
                    param_i = int(props["c_num"])
                if "length" in props:
                    warp_x = props["length"]
                if "delay" in props:
                    warp_y = props["delay"]
            elif "my_id" in props:
                param_i = int(props["my_id"])
            elif "noFirst" in props:
                param_i = int(props["noFirst"])
            elif "rotato" in props or "lase" in props:
                param_i = (1 if props.get("rotato", 0.0) != 0.0 else 0) | (2 if props.get("lase", 0.0) != 0.0 else 0)
            elif oname in ("secret1", "secret2", "secret3", "secret4", "secret5", "secret6"):
                param_i = int(oname[-1])
            elif oname in ("secret1trophy", "secret2trophy", "secret3trophy",
                           "secret4trophy", "secret5trophy", "secret6trophy"):
                param_i = int(oname[6])
            elif oname == "musicChanger":
                mc_map = {
                    "": 0,
                    "tetrismusic (2)": 1,
                    "motherbrain": 2,
                    "itemroom": 3,
                    "tourianescape (2)": 4,
                }
                param_i = mc_map.get(props.get("song", ""), 0)
            elif "type" in props:
                boss_map = {"tyson": 1, "bowser": 2, "kraidgief": 3, "dracula": 4, "birdo": 5, "mother": 6, "guy": 7, "dev": 8, "dragon": 9}
                param_i = boss_map.get(props["type"], 0)
            if "trigger_target_hex" in props:
                trig_target = int(props["trigger_target_hex"])

            act_start = len(out_actions)
            for act in actions:
                out_actions.append(act)
            act_count = len(actions)
            if oname == "trigger" and act_count == 0 and gml_path.exists():
                if trig_target != 0:
                    out_actions.append((1, TRIG_SET_ACTIVE, trig_target, 1.0))
                    act_count = 1
                elif props.get("trigger_target_name", "") in OBJ_TYPE_MAP:
                    out_actions.append((1, TRIG_ACTIVATE_BY_TYPE, OBJ_TYPE_MAP[props["trigger_target_name"]], 1.0))
                    act_count = 1
                else:
                    unparsed_triggers += 1

            out_instances.append(struct.pack(
                "<IHhhhHfffffffhhffffIHH",
                inst["hex_id"],
                otype,
                spr_id,
                msk_id,
                max(-32767, min(32767, depth)),
                flags,
                inst["x"], inst["y"], xs, ys, inst_angle, hs, vs,
                warp_room, param_i,
                warp_x, warp_y, warp_xhoff, warp_yvoff,
                trig_target,
                act_start, act_count
            ))

        bg0_tid = resolve_bg_quad(bg0_source, 0, 0) if bg0_source else -1
        room_hdr = struct.pack(
            "<4sIHHHhBBBB I hH III",
            b"ROOM", 1,
            room_w, room_h, room_speed,
            bg0_tid,
            bg0_stretch, bg0_tile_h, bg0_tile_v, 0,
            bg_color,
            hc_tid if rname == "rGuy1" else -1, 0,
            len(out_tiles), len(out_instances), len(out_actions)
        )
        tiles_bin = bytearray()
        for t in out_tiles:
            tiles_bin.extend(struct.pack("<hHhhHHHH", *t))
        actions_bin = bytearray()
        for (mode, op, target_hex, value) in out_actions:
            actions_bin.extend(struct.pack("<BBHIf", mode, op, 0, target_hex, value))

        out_path = ROOMS_DIR / f"{rname}.bin"
        out_path.write_bytes(
            room_hdr + bytes(tiles_bin) + b"".join(out_instances) + bytes(actions_bin)
        )
        rooms_manifest[rname] = {
            "width": room_w,
            "height": room_h,
            "speed": room_speed,
            "tiles": len(out_tiles),
            "instances": len(out_instances),
            "trigger_actions": len(out_actions),
            "unparsed_triggers": unparsed_triggers,
            "bin_bytes": out_path.stat().st_size,
        }

    total_tex_bytes = sum(t["bytes"] for t in textures_meta)
    total_tex_ram = sum(
        (t["tex_w"] * t["tex_h"] + 1024) if t["format"] == "T8_CLUT" else (t["tex_w"] * t["tex_h"] * 4)
        for t in textures_meta
    )
    manifest = {
        "textures": textures_meta,
        "texture_count": len(textures_meta),
        "total_ptex_file_bytes": total_tex_bytes,
        "total_decoded_tex_ram_mb": round(total_tex_ram / (1024 * 1024), 2),
        "sprite_count": len(parsed_sprites),
        "frame_count": total_frames,
        "mask_blob_bytes": len(mask_blob),
        "sprites_bin_bytes": (ASSETS_DIR / "sprites.bin").stat().st_size,
        "rooms": rooms_manifest,
    }
    (ASSETS_DIR / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    print(f"=== IWBTGR -> PSP Asset Conversion Complete (Milestone 2) ===")
    print(f"Textures packed: {len(textures_meta)} files ({total_tex_bytes/1024:.1f} KB on disk, {total_tex_ram/(1024*1024):.2f} MB in PSP RAM)")
    print(f"Sprites: {len(parsed_sprites)} ({total_frames} frames, {len(mask_blob)/1024:.1f} KB 1-bit masks, sprites.bin={manifest['sprites_bin_bytes']/1024:.1f} KB)")
    for rname, rm in rooms_manifest.items():
        print(f"Room {rname:20s}: {rm['width']}x{rm['height']}@{rm['speed']}fps, {rm['tiles']:4d} tiles, {rm['instances']:4d} insts, {rm['trigger_actions']:3d} acts (unparsed={rm['unparsed_triggers']})")


def main():
    global SOURCE_DIR
    explicit_source = None
    args = sys.argv[1:]
    for idx, arg in enumerate(args):
        if arg == "--source" and idx + 1 < len(args):
            explicit_source = args[idx + 1]
    SOURCE_DIR = resolve_source_dir(explicit_source)
    print(f"Using GM8.2 source directory: {SOURCE_DIR}")
    convert_all_rooms()


if __name__ == "__main__":
    main()
