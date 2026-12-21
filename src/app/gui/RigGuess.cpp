#include "app/gui/RigGuess.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <tuple>

namespace fs = std::filesystem;

namespace gui {

namespace {

// "Walk1_frontLeft/cam0" -> walk 1 front left cam 0
std::vector<std::string> tokenize(const std::string& name) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
    };
    for (size_t i = 0; i < name.size(); i++) {
        const unsigned char c = (unsigned char)name[i];
        if (!std::isalnum(c)) { flush(); continue; }
        if (!cur.empty()) {
            const unsigned char prev = (unsigned char)name[i - 1];
            const bool kind_change = (bool)std::isdigit(c) != (bool)std::isdigit(prev);
            const bool camel = std::isupper(c) && std::islower(prev);
            if (kind_change || camel) flush();
        }
        cur += (char)std::tolower(c);
    }
    flush();
    return out;
}

bool camera_word(const std::string& t) {
    static const char* const kWords[] = {
        "left", "right", "front", "back", "rear", "top", "bottom", "up", "down",
        "l", "r", "f", "b", "cam", "camera", "lens", "fisheye", "sensor", "view",
    };
    for (const char* w : kWords)
        if (t == w) return true;
    return false;
}

// A frame counter: one name around a number that starts within two steps of
// zero (00000, 00006, ...). Any two clips of a similar length share these.
bool counter_names(const std::vector<std::string>& stems) {
    if (stems.size() < 2) return false;
    std::string head, tail;
    std::vector<long long> n;
    for (const std::string& s : stems) {
        size_t end = s.size();
        while (end > 0 && !std::isdigit((unsigned char)s[end - 1])) end--;
        size_t begin = end;
        while (begin > 0 && std::isdigit((unsigned char)s[begin - 1])) begin--;
        if (begin == end || end - begin > 18) return false;
        if (n.empty()) {
            head = s.substr(0, begin);
            tail = s.substr(end);
        } else if (s.compare(0, begin, head) != 0 || s.compare(end, std::string::npos, tail) != 0 ||
                   begin != head.size()) {
            return false;
        }
        n.push_back(std::stoll(s.substr(begin, end - begin)));
    }
    std::sort(n.begin(), n.end());
    long long step = 0;
    for (size_t i = 1; i < n.size(); i++)
        if (n[i] > n[i - 1] && (step == 0 || n[i] - n[i - 1] < step)) step = n[i] - n[i - 1];
    return step > 0 && n[0] <= 2 * step;
}

// Rig members are matched by file name, so a rig whose folders share few
// names is no rig. The larger folder is the denominator: a clip twice as long
// under the same frame numbering is another capture, not a lens.
bool same_frames(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    size_t common = 0;
    for (size_t i = 0, j = 0; i < a.size() && j < b.size();) {
        if (a[i] < b[j]) i++;
        else if (b[j] < a[i]) j++;
        else { common++; i++; j++; }
    }
    return common > 0 && common * 5 >= std::max(a.size(), b.size()) * 4;
}

struct Split {
    std::vector<std::vector<int>> rigs;
    // Ranked in this order: folders covered, lens-like names at the varying
    // token, rigs whose lenses hold exactly as many images, a later token.
    std::tuple<size_t, int, int, size_t> score{0, 0, 0, 0};
};

Split split_at(const std::vector<RigCandidate>& folders,
               const std::vector<std::vector<std::string>>& tokens,
               const std::vector<bool>& counter, const std::vector<int>& members, size_t p) {
    std::map<std::string, std::vector<int>> buckets;
    for (int i : members) {
        std::string key;
        for (size_t k = 0; k < tokens[(size_t)i].size(); k++)
            if (k != p) key += tokens[(size_t)i][k] + '\x1f';
        buckets[key].push_back(i);
    }
    Split s;
    size_t covered = 0;
    int hint = 0, even = 0;
    for (auto& [key, b] : buckets) {
        std::vector<int> rig;
        for (int i : b) {
            const auto& t = tokens[(size_t)i];
            // Counter names coincide for any two clips, so only a lens-like name says rig.
            const auto& t0 = tokens[rig.empty() ? (size_t)i : (size_t)rig[0]];
            const bool lens = (camera_word(t[p]) && camera_word(t0[p])) ||
                              (p > 0 && camera_word(t[p - 1]));
            bool fits = rig.empty() || ((lens || !counter[(size_t)i] || !counter[(size_t)rig[0]]) &&
                                        same_frames(folders[(size_t)rig[0]].images,
                                                    folders[(size_t)i].images));
            for (int j : rig) fits = fits && tokens[(size_t)j][p] != t[p];
            if (fits) rig.push_back(i);
        }
        if (rig.size() < 2) continue;
        covered += rig.size();
        bool same_size = true;
        for (int i : rig) {
            const auto& t = tokens[(size_t)i];
            if (camera_word(t[p]) || (p > 0 && camera_word(t[p - 1]))) hint++;
            same_size = same_size && folders[(size_t)i].images.size() ==
                                         folders[(size_t)rig[0]].images.size();
        }
        even += same_size;
        s.rigs.push_back(std::move(rig));
    }
    s.score = {covered, hint, even, p};
    return s;
}

}  // namespace

std::vector<int> guess_rigs(const std::vector<RigCandidate>& folders) {
    std::vector<std::vector<std::string>> tokens;
    std::vector<bool> counter;
    std::map<size_t, std::vector<int>> by_length;
    for (size_t i = 0; i < folders.size(); i++) {
        tokens.push_back(tokenize(folders[i].name));
        counter.push_back(counter_names(folders[i].images));
        if (!folders[i].images.empty() && !tokens.back().empty())
            by_length[tokens.back().size()].push_back((int)i);
    }

    std::vector<std::vector<int>> rigs;
    for (const auto& [len, members] : by_length) {
        if (members.size() < 2) continue;
        Split best;
        for (size_t p = 0; p < len; p++) {
            Split s = split_at(folders, tokens, counter, members, p);
            if (s.score > best.score) best = std::move(s);
        }
        for (auto& r : best.rigs) rigs.push_back(std::move(r));
    }

    std::sort(rigs.begin(), rigs.end(),
              [](const std::vector<int>& a, const std::vector<int>& b) {
                  return *std::min_element(a.begin(), a.end()) <
                         *std::min_element(b.begin(), b.end());
              });
    std::vector<int> out(folders.size(), -1);
    for (size_t r = 0; r < rigs.size(); r++)
        for (int i : rigs[r]) out[(size_t)i] = (int)r;
    return out;
}

namespace {

std::string lower_str(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool lens_slot_pair(const std::string& a, const std::string& b,
                    const std::string* prev) {
    if (a == b) return false;
    auto has = [&](const char* x, const char* y) {
        return (a == x && b == y) || (a == y && b == x);
    };
    if (has("00", "10") || has("front", "back") || has("left", "right")) return true;
    return prev && camera_word(*prev) &&
           (has("0", "1") || has("1", "2") || has("f", "b") || has("l", "r"));
}

}  // namespace

std::vector<int> guess_video_rigs(const std::vector<std::string>& paths) {
    struct Item {
        size_t at = 0;
        std::string dir;
        std::string ext;
        std::vector<std::string> tokens;
    };
    std::map<std::tuple<std::string, std::string, size_t>, std::vector<Item>> groups;
    for (size_t i = 0; i < paths.size(); i++) {
        if (paths[i].empty()) continue;
        const fs::path p(paths[i]);
        std::vector<std::string> tok = tokenize(p.stem().string());
        if (tok.size() < 2) continue;
        const std::string dir = p.parent_path().lexically_normal().generic_string();
        const std::string ext = lower_str(p.extension().string());
        groups[{dir, ext, tok.size()}].push_back({i, dir, ext, std::move(tok)});
    }

    std::vector<std::pair<size_t, size_t>> matched;
    for (const auto& [key, items] : groups) {
        if (items.size() < 2) continue;
        const size_t ntok = std::get<2>(key);
        std::tuple<size_t, size_t, size_t> best_score{0, 0, 0};
        std::vector<std::pair<size_t, size_t>> best_pairs;
        for (size_t p = 0; p < ntok; p++) {
            std::map<std::string, std::vector<size_t>> buckets;
            for (size_t m = 0; m < items.size(); m++) {
                std::string k;
                for (size_t j = 0; j < ntok; j++)
                    if (j != p) k += items[m].tokens[j] + '\x1f';
                buckets[k].push_back(m);
            }
            std::vector<std::pair<size_t, size_t>> pairs;
            size_t hint = 0;
            for (const auto& [bk, b] : buckets) {
                if (b.size() != 2) continue;
                const Item& ia = items[b[0]];
                const Item& ib = items[b[1]];
                const std::string* prev = p > 0 ? &ia.tokens[p - 1] : nullptr;
                if (lens_slot_pair(ia.tokens[p], ib.tokens[p], prev)) {
                    pairs.push_back({ia.at, ib.at});
                    if (prev && camera_word(*prev)) ++hint;
                }
            }
            if (pairs.empty()) continue;
            const std::tuple<size_t, size_t, size_t> score{pairs.size(), hint, p};
            if (score > best_score) {
                best_score = score;
                best_pairs = std::move(pairs);
            }
        }
        matched.insert(matched.end(), best_pairs.begin(), best_pairs.end());
    }

    for (auto& pr : matched)
        if (pr.first > pr.second) std::swap(pr.first, pr.second);
    std::sort(matched.begin(), matched.end());
    std::vector<int> out(paths.size(), -1);
    int next_id = 0;
    for (const auto& [a, b] : matched) {
        if (out[a] >= 0 || out[b] >= 0) continue;
        out[a] = out[b] = next_id++;
    }
    return out;
}

}  // namespace gui
