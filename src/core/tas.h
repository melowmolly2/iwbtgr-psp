#ifndef IWBTGR_TAS_H
#define IWBTGR_TAS_H

#include <cstdint>
#include <string>
#include <vector>

namespace iwbtgr {

enum TasMode {
    TAS_MODE_BOSS_RUSH = 0,
    TAS_MODE_STORY = 1
};

struct TasSplit {
    uint32_t frame;
    std::string name;
};

struct TasSegment {
    uint32_t count;
    uint32_t buttons;
};

class TasRunner {
public:
    bool load_file(const std::string& path);
    bool save_file(const std::string& path) const;

    void start_replay();
    void start_record();
    void stop();

    void set_mode(TasMode mode) { mode_ = mode; }
    void set_difficulty(int diff) { difficulty_ = diff; }
    TasMode mode() const { return mode_; }
    int difficulty() const { return difficulty_; }

    void add_split(const std::string& name);
    void clear_splits() { splits_.clear(); }
    const std::vector<TasSplit>& splits() const { return splits_; }
    const char* current_split_name() const;
    int current_split_index() const;

    bool is_replaying() const { return replaying_; }
    bool is_recording() const { return recording_; }

    uint32_t next_replay_buttons();
    void record_buttons(uint32_t buttons);

    uint32_t current_frame() const { return cur_frame_; }
    uint32_t total_frames() const { return total_frames_; }
    size_t segment_count() const { return segments_.size(); }

private:
    std::vector<TasSegment> segments_;
    std::vector<TasSplit> splits_;
    TasMode mode_ = TAS_MODE_BOSS_RUSH;
    int difficulty_ = 0;
    bool replaying_ = false;
    bool recording_ = false;
    size_t seg_idx_ = 0;
    uint32_t seg_rem_ = 0;
    uint32_t cur_frame_ = 0;
    uint32_t total_frames_ = 0;
};

} // namespace iwbtgr

#endif // IWBTGR_TAS_H
