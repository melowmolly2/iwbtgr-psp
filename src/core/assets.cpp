#include "assets.h"
#include <cstdio>
#include <cstring>

namespace iwbtgr {

bool AssetManager::load_ptex(const std::string& full_path, PtexImage& out) {
    std::vector<uint8_t> data;
    if (!plat_read_file(full_path, data)) {
        std::fprintf(stderr, "Failed to read texture: %s\n", full_path.c_str());
        return false;
    }
    if (data.size() < sizeof(PtexHeader)) {
        std::fprintf(stderr, "Truncated PTEX header: %s\n", full_path.c_str());
        return false;
    }
    PtexHeader hdr;
    std::memcpy(&hdr, data.data(), sizeof(hdr));
    if (std::memcmp(hdr.magic, "PTEX", 4) != 0) {
        std::fprintf(stderr, "Bad PTEX magic: %s\n", full_path.c_str());
        return false;
    }
    if (data.size() < sizeof(PtexHeader) + hdr.palette_size + hdr.pixel_size) {
        std::fprintf(stderr, "Truncated PTEX payload: %s\n", full_path.c_str());
        return false;
    }
    out.tex_w = hdr.tex_w;
    out.tex_h = hdr.tex_h;
    out.src_w = hdr.src_w;
    out.src_h = hdr.src_h;
    out.format = hdr.format;

    size_t off = sizeof(PtexHeader);
    out.palette.clear();
    if (hdr.palette_size > 0) {
        out.palette.assign(data.data() + off, data.data() + off + hdr.palette_size);
        off += hdr.palette_size;
    }
    if (hdr.pixel_size > 0) {
        std::memmove(data.data(), data.data() + off, hdr.pixel_size);
    }
    data.resize(hdr.pixel_size);
    out.pixels.swap(data);
    return true;
}

bool AssetManager::load_sprites(const std::string& assets_root) {
    unload();

    std::string spr_path = assets_root + "/sprites.bin";
    std::vector<uint8_t> data;
    if (!plat_read_file(spr_path, data)) {
        std::fprintf(stderr, "Failed to read %s\n", spr_path.c_str());
        return false;
    }
    if (data.size() < sizeof(SprbHeader)) return false;

    SprbHeader hdr;
    std::memcpy(&hdr, data.data(), sizeof(hdr));
    if (std::memcmp(hdr.magic, "SPRB", 4) != 0 || hdr.version != 1) {
        std::fprintf(stderr, "Invalid sprites.bin header\n");
        return false;
    }

    size_t off = sizeof(SprbHeader);
    if (off + hdr.texture_count * 64 + hdr.sprite_count * sizeof(SprbSprite) > data.size()) {
        std::fprintf(stderr, "Truncated sprites.bin tables\n");
        return false;
    }

    texture_paths_.resize(hdr.texture_count);
    for (uint32_t i = 0; i < hdr.texture_count; ++i) {
        char buf[65];
        std::memcpy(buf, data.data() + off, 64);
        buf[64] = '\0';
        texture_paths_[i] = buf;
        off += 64;
    }

    std::vector<SprbSprite> spr_infos(hdr.sprite_count);
    std::memcpy(spr_infos.data(), data.data() + off, hdr.sprite_count * sizeof(SprbSprite));
    off += hdr.sprite_count * sizeof(SprbSprite);

    uint32_t total_frames = 0;
    for (uint32_t i = 0; i < hdr.sprite_count; ++i) {
        uint32_t end_f = spr_infos[i].first_frame_idx + spr_infos[i].frame_count;
        if (end_f > total_frames) total_frames = end_f;
    }

    if (off + total_frames * sizeof(SprbFrame) > data.size()) {
        std::fprintf(stderr, "Truncated sprites.bin frame table\n");
        return false;
    }
    std::vector<SprbFrame> all_frames(total_frames);
    if (total_frames > 0) {
        std::memcpy(all_frames.data(), data.data() + off, total_frames * sizeof(SprbFrame));
    }
    off += total_frames * sizeof(SprbFrame);

    if (off < data.size()) {
        mask_blob_.assign(data.data() + off, data.data() + data.size());
    }

    sprites_.resize(hdr.sprite_count);
    for (uint32_t i = 0; i < hdr.sprite_count; ++i) {
        sprites_[i].info = spr_infos[i];
        sprites_[i].info.name[47] = '\0';
        sprites_[i].frames.resize(spr_infos[i].frame_count);
        for (uint16_t f = 0; f < spr_infos[i].frame_count; ++f) {
            sprites_[i].frames[f] = all_frames[spr_infos[i].first_frame_idx + f];
        }
        sprite_name_map_[sprites_[i].info.name] = int(i);
    }

    // Defer texture uploads until sync_room_textures() so only active room textures reside in RAM
    assets_root_ = assets_root;
    loaded_tex_count_ = 0;
    total_tex_ram_bytes_ = 0;
    peak_tex_ram_bytes_ = 0;
    texture_sizes_.assign(hdr.texture_count, std::make_pair(uint16_t(0), uint16_t(0)));
    texture_loaded_.assign(hdr.texture_count, uint8_t(0));
    texture_ram_bytes_.assign(hdr.texture_count, size_t(0));

    return true;
}

bool AssetManager::ensure_texture(int tex_id) {
    if (tex_id < 0 || tex_id >= int(texture_paths_.size())) return true;
    if (texture_loaded_[tex_id]) return true;
    std::string full_tex = assets_root_ + "/" + texture_paths_[tex_id];
    uint16_t src_w = 0, src_h = 0;
    size_t bytes = 0;
    if (!plat_upload_ptex_file(tex_id, full_tex, src_w, src_h, bytes)) {
        std::fprintf(stderr, "Failed to stream/upload texture %d (%s)\n", tex_id, full_tex.c_str());
        return false;
    }
    texture_sizes_[tex_id] = std::make_pair(src_w, src_h);
    texture_loaded_[tex_id] = 1;
    texture_ram_bytes_[tex_id] = bytes;
    total_tex_ram_bytes_ += bytes;
    ++loaded_tex_count_;
    if (total_tex_ram_bytes_ > peak_tex_ram_bytes_) {
        peak_tex_ram_bytes_ = total_tex_ram_bytes_;
    }
    return true;
}

void AssetManager::release_texture(int tex_id) {
    if (tex_id < 0 || tex_id >= int(texture_paths_.size())) return;
    if (!texture_loaded_[tex_id]) return;
    plat_free_texture(tex_id);
    texture_loaded_[tex_id] = 0;
    if (total_tex_ram_bytes_ >= texture_ram_bytes_[tex_id]) {
        total_tex_ram_bytes_ -= texture_ram_bytes_[tex_id];
    } else {
        total_tex_ram_bytes_ = 0;
    }
    texture_ram_bytes_[tex_id] = 0;
    if (loaded_tex_count_ > 0) --loaded_tex_count_;
}

bool AssetManager::sync_room_textures(const RoomAsset& room, const std::vector<int>& extra_sprite_ids) {
    const size_t n = texture_paths_.size();
    std::vector<uint8_t> needed(n, 0);

    auto mark_tex = [&](int tid) {
        if (tid >= 0 && size_t(tid) < n) needed[tid] = 1;
    };
    auto mark_sprite = [&](int sid) {
        const SpriteAsset* sa = get_sprite(sid);
        if (!sa) return;
        for (size_t f = 0; f < sa->frames.size(); ++f) {
            mark_tex(int(sa->frames[f].tex_id));
        }
    };

    mark_tex(int(room.header.bg0_tex_id));
    mark_tex(int(room.header.home_college_tex_id));
    for (size_t i = 0; i < room.tiles.size(); ++i) {
        mark_tex(int(room.tiles[i].tex_id));
    }
    for (size_t i = 0; i < room.instances.size(); ++i) {
        mark_sprite(int(room.instances[i].sprite_id));
    }
    for (size_t i = 0; i < extra_sprite_ids.size(); ++i) {
        mark_sprite(extra_sprite_ids[i]);
    }

    // Free unused textures BEFORE uploading new ones to minimize peak RAM on PSP-1000
    for (size_t i = 0; i < n; ++i) {
        if (texture_loaded_[i] && !needed[i]) {
            release_texture(int(i));
        }
    }
    for (size_t i = 0; i < n; ++i) {
        if (needed[i] && !texture_loaded_[i]) {
            if (!ensure_texture(int(i))) return false;
        }
    }
    return true;
}

bool AssetManager::load_room(const std::string& assets_root, const std::string& room_name, RoomAsset& out) {
    std::string path = assets_root + "/rooms/" + room_name + ".bin";
    std::vector<uint8_t> data;
    if (!plat_read_file(path, data)) {
        std::fprintf(stderr, "Failed to read room: %s\n", path.c_str());
        return false;
    }
    if (data.size() < sizeof(RoomHeader)) return false;

    std::memcpy(&out.header, data.data(), sizeof(RoomHeader));
    if (std::memcmp(out.header.magic, "ROOM", 4) != 0 || out.header.version != 1) {
        std::fprintf(stderr, "Invalid room header: %s\n", path.c_str());
        return false;
    }

    size_t off = sizeof(RoomHeader);
    size_t tiles_bytes = out.header.tile_count * sizeof(RoomTile);
    size_t insts_bytes = out.header.instance_count * sizeof(RoomInstanceData);
    size_t acts_bytes = out.header.trigger_action_count * sizeof(TriggerActionData);
    if (off + tiles_bytes + insts_bytes + acts_bytes > data.size()) {
        std::fprintf(stderr, "Truncated room data: %s\n", path.c_str());
        return false;
    }

    out.tiles.resize(out.header.tile_count);
    if (tiles_bytes > 0) std::memcpy(out.tiles.data(), data.data() + off, tiles_bytes);
    off += tiles_bytes;

    out.instances.resize(out.header.instance_count);
    if (insts_bytes > 0) std::memcpy(out.instances.data(), data.data() + off, insts_bytes);
    off += insts_bytes;

    out.trigger_actions.resize(out.header.trigger_action_count);
    if (acts_bytes > 0) std::memcpy(out.trigger_actions.data(), data.data() + off, acts_bytes);
    return true;
}

void AssetManager::unload() {
    plat_free_textures();
    assets_root_.clear();
    texture_paths_.clear();
    texture_sizes_.clear();
    texture_loaded_.clear();
    texture_ram_bytes_.clear();
    sprites_.clear();
    sprite_name_map_.clear();
    mask_blob_.clear();
    loaded_tex_count_ = 0;
    total_tex_ram_bytes_ = 0;
    peak_tex_ram_bytes_ = 0;
}

bool AssetManager::get_tex_size(int tex_id, int& w, int& h) const {
    if (tex_id < 0 || tex_id >= int(texture_sizes_.size())) return false;
    w = int(texture_sizes_[tex_id].first);
    h = int(texture_sizes_[tex_id].second);
    return true;
}

int AssetManager::find_sprite(const char* name) const {
    if (!name) return -1;
    auto it = sprite_name_map_.find(name);
    if (it == sprite_name_map_.end()) return -1;
    return it->second;
}

const SpriteAsset* AssetManager::get_sprite(int id) const {
    if (id < 0 || id >= int(sprites_.size())) return nullptr;
    return &sprites_[id];
}

const uint8_t* AssetManager::get_mask_ptr(int sprite_id, int frame_idx) const {
    const SpriteAsset* sp = get_sprite(sprite_id);
    if (!sp || sp->info.collision_shape != 0 || sp->info.mask_data_offset == 0xFFFFFFFFu || sp->info.mask_count == 0) {
        return nullptr;
    }
    int mi = sp->info.per_frame_mask ? (frame_idx % int(sp->info.mask_count)) : 0;
    if (mi < 0) mi += int(sp->info.mask_count);
    size_t frame_bytes = size_t(sp->info.mask_stride_bytes) * size_t(sp->info.frame_h);
    size_t off = size_t(sp->info.mask_data_offset) + size_t(mi) * frame_bytes;
    if (off + frame_bytes > mask_blob_.size()) return nullptr;
    return mask_blob_.data() + off;
}

} // namespace iwbtgr
