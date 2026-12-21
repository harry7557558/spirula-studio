#pragma once

// Which camera folders are one rig, guessed from their names: folders whose
// names differ in exactly one token (left/right, cam0/cam1) and whose image
// file names match are the lenses of one rig. Frame counters (00000, 00001,
// ...) match for any two clips, so those also need a lens-like name. No GUI
// and no disk access.

#include <string>
#include <vector>

namespace gui {

struct RigCandidate {
    std::string name;                  // the folder, e.g. "walk1/left"
    std::vector<std::string> images;   // file stems, sorted and unique
};

// One entry per candidate: -1 for no rig, else the rig's index, numbered in
// order of first appearance.
std::vector<int> guess_rigs(const std::vector<RigCandidate>& folders);

// Split dual-lens video files (e.g. Insta360 VID_*_00_*.insv and
// VID_*_10_*.insv): one rig per matched pair differing only in lens slot
// within the same directory, or -1. Empty paths stay -1.
std::vector<int> guess_video_rigs(const std::vector<std::string>& paths);

}  // namespace gui
