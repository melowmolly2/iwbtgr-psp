#ifndef IWBTGR_ASSETS_H
#define IWBTGR_ASSETS_H

#include <string>
#include <unordered_map>
#include <vector>
#include "types.h"
#include "../platform/platform.h"

namespace iwbtgr {

struct SpriteAsset {
    SprbSprite info;
    std::vector<SprbFrame> frames;
};

struct RoomAsset {
    RoomHeader header;
    std::vector<RoomTile> tiles;
    std::vector<RoomInstanceData> instances;
    std::vector<TriggerActionData> trigger_actions;
};

class AssetManager {
public:
    bool load_sprites(const std::string& assets_root);
    bool load_room(const std::string& assets_root, const std::string& room_name, RoomAsset& out);
    bool sync_room_textures(const RoomAsset& room, const std::vector<int>& extra_sprite_ids);
    void unload();

    int find_sprite(const char* name) const;
    const SpriteAsset* get_sprite(int id) const;
    const uint8_t* get_mask_ptr(int sprite_id, int frame_idx) const;
    bool get_tex_size(int tex_id, int& w, int& h) const;

    size_t texture_count() const { return texture_paths_.size(); }
    size_t loaded_texture_count() const { return loaded_tex_count_; }
    size_t total_tex_ram_bytes() const { return total_tex_ram_bytes_; }
    size_t peak_tex_ram_bytes() const { return peak_tex_ram_bytes_; }

private:
    bool load_ptex(const std::string& full_path, PtexImage& out);
    bool ensure_texture(int tex_id);
    void release_texture(int tex_id);

    std::string assets_root_;
    std::vector<std::string> texture_paths_;
    std::vector<std::pair<uint16_t, uint16_t>> texture_sizes_;
    std::vector<uint8_t> texture_loaded_;
    std::vector<size_t> texture_ram_bytes_;
    std::vector<SpriteAsset> sprites_;
    std::unordered_map<std::string, int> sprite_name_map_;
    std::vector<uint8_t> mask_blob_;
    size_t loaded_tex_count_ = 0;
    size_t total_tex_ram_bytes_ = 0;
    size_t peak_tex_ram_bytes_ = 0;
};

} // namespace iwbtgr

#endif // IWBTGR_ASSETS_H
