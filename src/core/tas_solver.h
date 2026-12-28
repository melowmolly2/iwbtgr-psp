#ifndef IWBTGR_TAS_SOLVER_H
#define IWBTGR_TAS_SOLVER_H

#include <string>

namespace iwbtgr {

// Solves a deathless Story-Mode speedrun TAS (currently rGuy1 Opening -> Mike Tyson -> Exit)
// using beam search with GameEngine snapshots + BossRushBot handoff, writes it to out_tas_path,
// and deterministically re-verifies it on a fresh GameEngine instance.
bool solve_story_tas(const std::string& assets_root, const std::string& out_tas_path);

} // namespace iwbtgr

#endif // IWBTGR_TAS_SOLVER_H
