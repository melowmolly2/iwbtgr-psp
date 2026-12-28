#include "tas.h"
#include "../platform/platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace iwbtgr {

namespace {

static uint32_t token_to_btn(const char* tok) {
    if (std::strcmp(tok, "L") == 0) return BTN_LEFT;
    if (std::strcmp(tok, "R") == 0) return BTN_RIGHT;
    if (std::strcmp(tok, "U") == 0) return BTN_UP;
    if (std::strcmp(tok, "D") == 0) return BTN_DOWN;
    if (std::strcmp(tok, "J") == 0) return BTN_JUMP;
    if (std::strcmp(tok, "S") == 0) return BTN_SHOOT;
    if (std::strcmp(tok, "K") == 0) return BTN_SKIP;
    if (std::strcmp(tok, "T") == 0) return BTN_RESTART;
    if (std::strcmp(tok, "P") == 0) return BTN_PAUSE;
    if (std::strcmp(tok, "A") == 0) return BTN_TOGGLE_ASPECT;
    return 0u;
}

static void append_buttons_str(std::string& out, uint32_t buttons) {
    if (buttons == 0u) {
        out.push_back('.');
        return;
    }
    bool first = true;
    auto emit = [&](uint32_t mask, const char* tok) {
        if (buttons & mask) {
            if (!first) out.push_back(' ');
            out.append(tok);
            first = false;
        }
    };
    emit(BTN_LEFT, "L");
    emit(BTN_RIGHT, "R");
    emit(BTN_UP, "U");
    emit(BTN_DOWN, "D");
    emit(BTN_JUMP, "J");
    emit(BTN_SHOOT, "S");
    emit(BTN_SKIP, "K");
    emit(BTN_RESTART, "T");
    emit(BTN_PAUSE, "P");
    emit(BTN_TOGGLE_ASPECT, "A");
    if (first) out.push_back('.');
}

} // namespace

bool TasRunner::load_file(const std::string& path) {
    std::vector<uint8_t> raw;
    if (!plat_read_file(path, raw)) return false;

    std::string text(raw.begin(), raw.end());
    std::vector<TasSegment> parsed;
    std::vector<TasSplit> parsed_splits;
    TasMode parsed_mode = TAS_MODE_BOSS_RUSH;
    int parsed_diff = 0;
    uint32_t total = 0;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        size_t end = nl;
        while (end > pos && (text[end - 1] == '\r' || text[end - 1] == ' ' || text[end - 1] == '\t')) {
            --end;
        }
        size_t start = pos;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) {
            ++start;
        }
        pos = (nl < text.size()) ? (nl + 1) : text.size();

        if (start >= end) continue;
        if (text[start] == '#') {
            std::string comment = text.substr(start + 1, end - (start + 1));
            size_t cs = 0;
            while (cs < comment.size() && (comment[cs] == ' ' || comment[cs] == '\t')) ++cs;
            comment = comment.substr(cs);
            if (comment.compare(0, 5, "mode:") == 0) {
                std::string val = comment.substr(5);
                size_t vs = 0;
                while (vs < val.size() && (val[vs] == ' ' || val[vs] == '\t')) ++vs;
                val = val.substr(vs);
                if (val == "story") parsed_mode = TAS_MODE_STORY;
                else parsed_mode = TAS_MODE_BOSS_RUSH;
            } else if (comment.compare(0, 5, "diff:") == 0) {
                int d = std::atoi(comment.c_str() + 5);
                if (d >= 0 && d <= 2) parsed_diff = d;
            } else if (comment.compare(0, 6, "split:") == 0) {
                std::string sname = comment.substr(6);
                size_t ss = 0;
                while (ss < sname.size() && (sname[ss] == ' ' || sname[ss] == '\t')) ++ss;
                sname = sname.substr(ss);
                if (!sname.empty()) parsed_splits.push_back({total, sname});
            }
            continue;
        }

        char* num_end = nullptr;
        const char* line_ptr = text.c_str() + start;
        unsigned long cnt = std::strtoul(line_ptr, &num_end, 10);
        if (num_end == line_ptr || cnt == 0ul) continue;

        size_t cur = size_t(num_end - text.c_str());
        uint32_t mask = 0u;
        while (cur < end) {
            while (cur < end && (text[cur] == ' ' || text[cur] == '\t')) ++cur;
            if (cur >= end) break;
            size_t t0 = cur;
            while (cur < end && text[cur] != ' ' && text[cur] != '\t') ++cur;
            std::string tok = text.substr(t0, cur - t0);
            if (tok != ".") {
                mask |= token_to_btn(tok.c_str());
            }
        }

        if (!parsed.empty() && parsed.back().buttons == mask) {
            parsed.back().count += uint32_t(cnt);
        } else {
            parsed.push_back({uint32_t(cnt), mask});
        }
        total += uint32_t(cnt);
    }

    segments_.swap(parsed);
    splits_.swap(parsed_splits);
    mode_ = parsed_mode;
    difficulty_ = parsed_diff;
    total_frames_ = total;
    seg_idx_ = 0;
    seg_rem_ = 0;
    cur_frame_ = 0;
    replaying_ = false;
    recording_ = false;
    return !segments_.empty();
}

bool TasRunner::save_file(const std::string& path) const {
    std::string out;
    out.reserve(segments_.size() * 16 + splits_.size() * 24 + 192);
    out.append("# IWBTGR-PSP TAS input script (RLE format)\n");
    out.append("# mode: ");
    out.append((mode_ == TAS_MODE_STORY) ? "story\n" : "boss_rush\n");
    char numbuf[32];
    std::snprintf(numbuf, sizeof(numbuf), "# diff: %d\n", difficulty_);
    out.append(numbuf);
    out.append("# <frames> <L R U D J S K T P A | .>\n");

    uint32_t cum = 0;
    size_t sp_i = 0;
    for (size_t i = 0; i < segments_.size(); ++i) {
        while (sp_i < splits_.size() && splits_[sp_i].frame <= cum) {
            out.append("# split: ");
            out.append(splits_[sp_i].name);
            out.push_back('\n');
            ++sp_i;
        }
        std::snprintf(numbuf, sizeof(numbuf), "%u ", unsigned(segments_[i].count));
        out.append(numbuf);
        append_buttons_str(out, segments_[i].buttons);
        out.push_back('\n');
        cum += segments_[i].count;
    }
    while (sp_i < splits_.size()) {
        out.append("# split: ");
        out.append(splits_[sp_i].name);
        out.push_back('\n');
        ++sp_i;
    }
    return plat_write_file(path, out.data(), out.size());
}

void TasRunner::add_split(const std::string& name) {
    if (name.empty()) return;
    splits_.push_back({cur_frame_, name});
}

int TasRunner::current_split_index() const {
    int idx = -1;
    for (size_t i = 0; i < splits_.size(); ++i) {
        if (splits_[i].frame <= cur_frame_) idx = int(i);
        else break;
    }
    return idx;
}

const char* TasRunner::current_split_name() const {
    int idx = current_split_index();
    return (idx >= 0) ? splits_[size_t(idx)].name.c_str() : "";
}

void TasRunner::start_replay() {
    recording_ = false;
    seg_idx_ = 0;
    cur_frame_ = 0;
    if (segments_.empty()) {
        replaying_ = false;
        seg_rem_ = 0;
        return;
    }
    replaying_ = true;
    seg_rem_ = segments_[0].count;
}

void TasRunner::start_record() {
    segments_.clear();
    splits_.clear();
    replaying_ = false;
    recording_ = true;
    seg_idx_ = 0;
    seg_rem_ = 0;
    cur_frame_ = 0;
    total_frames_ = 0;
}

void TasRunner::stop() {
    replaying_ = false;
    recording_ = false;
    seg_idx_ = 0;
    seg_rem_ = 0;
}

uint32_t TasRunner::next_replay_buttons() {
    if (!replaying_ || seg_idx_ >= segments_.size()) {
        replaying_ = false;
        return 0u;
    }
    uint32_t b = segments_[seg_idx_].buttons;
    ++cur_frame_;
    if (seg_rem_ > 0) --seg_rem_;
    if (seg_rem_ == 0) {
        ++seg_idx_;
        if (seg_idx_ < segments_.size()) {
            seg_rem_ = segments_[seg_idx_].count;
        } else {
            replaying_ = false;
        }
    }
    return b;
}

void TasRunner::record_buttons(uint32_t buttons) {
    if (!recording_) return;
    if (!segments_.empty() && segments_.back().buttons == buttons) {
        segments_.back().count += 1u;
    } else {
        segments_.push_back({1u, buttons});
    }
    ++cur_frame_;
    ++total_frames_;
}

} // namespace iwbtgr
