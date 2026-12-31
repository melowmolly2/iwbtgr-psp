#ifndef IWBTGR_AUDIO_COMMON_H
#define IWBTGR_AUDIO_COMMON_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace iwbtgr {
namespace audio_util {

inline std::string trim_line(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// Parse GM8.2 data/_loop.txt (name=ms) or data/_volume.txt (name=delta)
inline void parse_kv_bytes(const std::vector<uint8_t>& raw, std::unordered_map<std::string, float>& out) {
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = pos;
        while (nl < raw.size() && raw[nl] != '\n') ++nl;
        std::string line(reinterpret_cast<const char*>(raw.data() + pos), nl - pos);
        pos = (nl < raw.size()) ? (nl + 1) : raw.size();
        line = trim_line(line);
        if (line.empty()) continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string key = trim_line(line.substr(0, eq));
        std::string val = trim_line(line.substr(eq + 1));
        if (!key.empty() && !val.empty()) {
            out[key] = float(std::atof(val.c_str()));
        }
    }
}

// Parse GM8.2 data/_voices.txt (one sound name per line)
inline void parse_list_bytes(const std::vector<uint8_t>& raw, std::unordered_set<std::string>& out) {
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = pos;
        while (nl < raw.size() && raw[nl] != '\n') ++nl;
        std::string line(reinterpret_cast<const char*>(raw.data() + pos), nl - pos);
        pos = (nl < raw.size()) ? (nl + 1) : raw.size();
        line = trim_line(line);
        if (!line.empty()) out.insert(line);
    }
}

// GM8.2 load_assets.gml volume curve: median(0, 0.7 + 0.1 * vol, 1)
inline float compute_track_gain(const std::unordered_map<std::string, float>& vol_map, const std::string& name) {
    auto it = vol_map.find(name);
    if (it == vol_map.end()) return 0.7f;
    float g = 0.7f + 0.1f * it->second;
    if (g < 0.0f) g = 0.0f;
    if (g > 1.0f) g = 1.0f;
    return g;
}

// Synthesize crisp retro 44.1 kHz stereo 16-bit PCM fallback SFX when external data/ files are absent
inline bool synth_fallback_sfx(const std::string& name, std::vector<int16_t>& out_stereo_44k) {
    out_stereo_44k.clear();
    const int sr = 44100;

    auto gen_sweep = [&](float f0, float f1, int ms, float amp, bool square, bool noise_mix) {
        int frames = (sr * ms) / 1000;
        if (frames < 1) return;
        out_stereo_44k.resize(size_t(frames) * 2u);
        double phase = 0.0;
        uint32_t lfsr = 0xACE1u;
        for (int i = 0; i < frames; ++i) {
            float t = float(i) / float(frames);
            float freq = f0 + (f1 - f0) * t;
            phase += double(freq) / double(sr);
            if (phase >= 1.0) phase -= std::floor(phase);
            float env = (1.0f - t);
            if (i < 60) env *= float(i) / 60.0f;
            float s = square ? ((phase < 0.5) ? 1.0f : -1.0f)
                             : float(std::sin(phase * 6.28318530718));
            if (noise_mix) {
                uint32_t bit = ((lfsr >> 0) ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1u;
                lfsr = (lfsr >> 1) | (bit << 15);
                float n = (lfsr & 1u) ? 1.0f : -1.0f;
                s = s * 0.35f + n * 0.65f;
            }
            int32_t v = int32_t(s * env * amp * 32767.0f);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            out_stereo_44k[size_t(i) * 2u] = int16_t(v);
            out_stereo_44k[size_t(i) * 2u + 1u] = int16_t(v);
        }
    };

    auto gen_notes = [&](const float* freqs, int count, int note_ms, float amp) {
        int nf = (sr * note_ms) / 1000;
        int total = nf * count;
        if (total < 1) return;
        out_stereo_44k.resize(size_t(total) * 2u);
        for (int n = 0; n < count; ++n) {
            double phase = 0.0;
            for (int i = 0; i < nf; ++i) {
                float t = float(i) / float(nf);
                phase += double(freqs[n]) / double(sr);
                if (phase >= 1.0) phase -= std::floor(phase);
                float env = (1.0f - t * 0.65f);
                if (i < 40) env *= float(i) / 40.0f;
                float s = (phase < 0.25) ? 1.0f : -1.0f; // 25% NES pulse
                int32_t v = int32_t(s * env * amp * 32767.0f);
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                size_t idx = size_t(n * nf + i) * 2u;
                out_stereo_44k[idx] = int16_t(v);
                out_stereo_44k[idx + 1u] = int16_t(v);
            }
        }
    };

    if (name == "jump1") {
        gen_sweep(260.0f, 640.0f, 90, 0.28f, true, false);
        return true;
    }
    if (name == "jump2" || name == "jump3") {
        gen_sweep(390.0f, 880.0f, 80, 0.26f, true, false);
        return true;
    }
    if (name == "fire" || name == "vicshoot" || name == "marioshoot") {
        gen_sweep(920.0f, 220.0f, 60, 0.24f, true, false);
        return true;
    }
    if (name == "splatter" || name == "vicdie" || name == "mmdie") {
        gen_sweep(180.0f, 55.0f, 175, 0.34f, true, true);
        return true;
    }
    if (name == "hit" || name == "tysonhitted" || name == "vichit" || name == "motherhit" || name == "thud") {
        gen_sweep(420.0f, 140.0f, 65, 0.28f, true, true);
        return true;
    }
    if (name == "shatter" || name == "break" || name == "paintboom" || name == "bigexp" || name == "snd_boom") {
        gen_sweep(320.0f, 65.0f, 150, 0.32f, false, true);
        return true;
    }
    if (name == "click" || name == "switch") {
        gen_sweep(780.0f, 1040.0f, 35, 0.22f, true, false);
        return true;
    }
    if (name == "teleport") {
        gen_sweep(320.0f, 1280.0f, 140, 0.22f, false, false);
        return true;
    }
    if (name == "BOWSERFIRE" || name == "quicklaser" || name == "spitfire") {
        gen_sweep(680.0f, 180.0f, 110, 0.24f, true, true);
        return true;
    }
    if (name == "metal2short" || name == "metal2" || name == "pound" || name == "kraidgiefroar" || name == "earthquaketest (2)") {
        gen_sweep(140.0f, 52.0f, 160, 0.30f, true, true);
        return true;
    }
    if (name == "megamanappear") {
        const float notes[2] = {523.25f, 783.99f};
        gen_notes(notes, 2, 45, 0.22f);
        return true;
    }
    if (name == "28" || name == "loludied") {
        const float notes[4] = {392.0f, 369.99f, 349.23f, 311.13f};
        gen_notes(notes, 4, 130, 0.26f);
        return true;
    }
    if (name == "tysonorb" || name == "bowserorb" || name == "birdoorb" ||
        name == "zanbeat" || name == "motherorb (2)" || name == "itemget" ||
        name == "item get 1" || name == "megawin" || name == "BrowserBeat1" || name == "tko") {
        const float notes[5] = {523.25f, 659.25f, 783.99f, 1046.50f, 1318.51f};
        gen_notes(notes, 5, 110, 0.26f);
        return true;
    }
    if (name == "zeldatext") {
        gen_sweep(980.0f, 1040.0f, 28, 0.18f, true, false);
        return true;
    }
    if (name == "alarm") {
        const float notes[2] = {880.0f, 660.0f};
        gen_notes(notes, 2, 70, 0.24f);
        return true;
    }
    if (name == "magic") {
        const float notes[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
        gen_notes(notes, 4, 42, 0.22f);
        return true;
    }
    if (name == "item" || name == "Sound Effect (4)") {
        const float notes[3] = {587.33f, 783.99f, 1174.66f};
        gen_notes(notes, 3, 65, 0.24f);
        return true;
    }
    if (name == "explode") {
        gen_sweep(160.0f, 35.0f, 260, 0.32f, true, true);
        return true;
    }
    if (name == "kraidgiefroarfast" || name == "dra_aghh") {
        gen_sweep(240.0f, 75.0f, 180, 0.30f, true, true);
        return true;
    }
    if (name == "metroid_noise") {
        gen_sweep(1100.0f, 620.0f, 140, 0.22f, false, true);
        return true;
    }
    if (name == "beware_i" || name == "run_cowd" || name == "aargh") {
        float f0 = (name == "beware_i") ? 190.0f : ((name == "run_cowd") ? 260.0f : 320.0f);
        gen_sweep(f0, 62.0f, 220, 0.30f, true, true);
        return true;
    }
    if (name == "song162") {
        gen_sweep(620.0f, 220.0f, 75, 0.22f, true, false);
        return true;
    }
    if (name == "meow") {
        const float notes[3] = {620.0f, 940.0f, 700.0f};
        gen_notes(notes, 3, 45, 0.22f);
        return true;
    }
    return false;
}

// Wrap 44.1 kHz stereo 16-bit PCM into a standard RIFF WAVE buffer (for Win32 PlaySoundA SND_MEMORY)
inline void wrap_pcm_as_wav(const std::vector<int16_t>& pcm, int vol_0_100, std::vector<uint8_t>& out_wav) {
    uint32_t data_bytes = uint32_t(pcm.size() * 2u);
    out_wav.resize(44u + data_bytes);
    uint8_t* h = out_wav.data();
    std::memcpy(h + 0, "RIFF", 4);
    uint32_t riff_sz = 36u + data_bytes;
    std::memcpy(h + 4, &riff_sz, 4);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    uint32_t fmt_sz = 16u;
    uint16_t fmt = 1u, ch = 2u, block_align = 4u, bps = 16u;
    uint32_t sr = 44100u, byte_rate = 44100u * 4u;
    std::memcpy(h + 16, &fmt_sz, 4);
    std::memcpy(h + 20, &fmt, 2);
    std::memcpy(h + 22, &ch, 2);
    std::memcpy(h + 24, &sr, 4);
    std::memcpy(h + 28, &byte_rate, 4);
    std::memcpy(h + 32, &block_align, 2);
    std::memcpy(h + 34, &bps, 2);
    std::memcpy(h + 36, "data", 4);
    std::memcpy(h + 40, &data_bytes, 4);
    int16_t* dst = reinterpret_cast<int16_t*>(h + 44);
    int clamped = std::max(0, std::min(100, vol_0_100));
    for (size_t i = 0; i < pcm.size(); ++i) {
        dst[i] = int16_t((int32_t(pcm[i]) * clamped) / 100);
    }
}

} // namespace audio_util
} // namespace iwbtgr

#endif // IWBTGR_AUDIO_COMMON_H
