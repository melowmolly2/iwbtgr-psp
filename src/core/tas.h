#ifndef IWBTGR_TAS_H
#define IWBTGR_TAS_H

#include <cstdint>
#include <string>
#include <vector>

namespace iwbtgr {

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

    bool is_replaying() const { return replaying_; }
    bool is_recording() const { return recording_; }

    uint32_t next_replay_buttons();
    void record_buttons(uint32_t buttons);

    uint32_t current_frame() const { return cur_frame_; }
    uint32_t total_frames() const { return total_frames_; }
    size_t segment_count() const { return segments_.size(); }

private:
    std::vector<TasSegment> segments_;
    bool replaying_ = false;
    bool recording_ = false;
    size_t seg_idx_ = 0;
    uint32_t seg_rem_ = 0;
    uint32_t cur_frame_ = 0;
    uint32_t total_frames_ = 0;
};

} // namespace iwbtgr

#endif // IWBTGR_TAS_H
