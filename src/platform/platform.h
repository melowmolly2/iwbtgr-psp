#ifndef IWBTGR_PLATFORM_H
#define IWBTGR_PLATFORM_H

#include <cstdint>
#include <string>
#include <vector>
#include "../core/types.h"

namespace iwbtgr {

enum ButtonBits {
    BTN_LEFT          = 1 << 0,
    BTN_RIGHT         = 1 << 1,
    BTN_UP            = 1 << 2,
    BTN_DOWN          = 1 << 3,
    BTN_JUMP          = 1 << 4,  // PSP Cross / PC Z or Shift
    BTN_SHOOT         = 1 << 5,  // PSP Square / PC X
    BTN_RESTART       = 1 << 6,  // PSP Triangle or L / PC R
    BTN_PAUSE         = 1 << 7,  // PSP Start / PC Esc or Enter
    BTN_TOGGLE_ASPECT = 1 << 8,  // PSP Select / PC F2
    BTN_SKIP          = 1 << 9,  // PSP Circle / PC S
    BTN_DEBUG         = 1 << 10  // PSP R / PC F3
};

struct PtexImage {
    uint16_t tex_w;
    uint16_t tex_h;
    uint16_t src_w;
    uint16_t src_h;
    uint8_t format; // PTEX_T8_CLUT or PTEX_RGBA8888
    std::vector<uint8_t> palette; // 1024 bytes for T8_CLUT, empty for RGBA8888
    std::vector<uint8_t> pixels;
};

// Viewport math shared identically by PSP GU and Win32 preview backends
struct ViewportRect {
    int x, y, w, h;
};

inline ViewportRect compute_viewport(DisplayMode mode) {
    if (mode == DISPLAY_STRETCH) {
        ViewportRect r = {0, 0, PSP_W, PSP_H};
        return r;
    }
    // 800x608 scaled to fit height 272 -> width = round(800 * 272 / 608) = 358, centered at x=61
    int vw = 358;
    ViewportRect r = {(PSP_W - vw) / 2, 0, vw, PSP_H};
    return r;
}

bool plat_init(const char* window_title);
void plat_shutdown();
bool plat_should_quit();
uint32_t plat_poll_input();

bool plat_upload_texture(int tex_id, const PtexImage& img);
bool plat_upload_ptex_file(int tex_id, const std::string& full_path,
                           uint16_t& out_src_w, uint16_t& out_src_h, size_t& out_ram_bytes);
void plat_free_texture(int tex_id);
void plat_free_textures();

void plat_begin_frame(uint32_t clear_rgba, DisplayMode mode);
void plat_draw_rect_grad(float x, float y, float w, float h, uint32_t c_top, uint32_t c_bot);
void plat_draw_rect_screen(int sx, int sy, int sw, int sh, uint32_t rgba);
void plat_draw_tex_region(int tex_id, int u, int v, int sw, int sh,
                          float dx, float dy, float dw, float dh,
                          bool flip_x, bool flip_y, uint32_t tint_rgba = 0xFFFFFFFFu);
void plat_draw_text_screen(int sx, int sy, const char* text, uint32_t rgba, int scale = 1);
void plat_end_frame();

bool plat_read_file(const std::string& path, std::vector<uint8_t>& out);
bool plat_write_file(const std::string& path, const void* data, size_t size);

// Audio backend (GM8.2 data/*.ogg + *.wav + _loop.txt/_volume.txt/_voices.txt, with retro SFX fallback)
bool plat_audio_init(const std::string& data_root);
void plat_audio_shutdown();
void plat_play_sfx(const char* name);
void plat_play_sfx_pitch(const char* name, float pitch);
void plat_play_bgm(const char* name);
void plat_pause_bgm();
void plat_resume_bgm();
void plat_stop_bgm();
void plat_play_important(const char* name);
void plat_stop_jingle();
bool plat_is_important_playing();
void plat_set_bgm_volume(int vol_0_100);
void plat_set_sfx_volume(int vol_0_100);
int  plat_get_bgm_volume();
int  plat_get_sfx_volume();
bool plat_audio_has_external_data();

uint64_t plat_get_time_us();
void plat_sleep_us(uint64_t us);

// Win32 preview helper (no-op on PSP)
void plat_save_screenshot(const char* bmp_path);
const char* plat_name();

} // namespace iwbtgr

#endif // IWBTGR_PLATFORM_H
