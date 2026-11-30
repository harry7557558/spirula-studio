// The Home screen and the recent list.

#include "app/gui/GuiApp.h"

#include "app/gui/DatasetPrep.h"
#include "app/gui/GlLoader.h"
#include "app/gui/GuiAppShared.h"
#include "app/gui/Subprocess.h"
#include "app/gui/Ui.h"
#include "app_generated/app_banner.h"
#include "external/stb_image.h"
#include "i18n/catalog/Brand.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/Render.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace rmsg = spirula::i18n::msg::render;
using spirula::i18n::Msg;

namespace gui {

// ---------------------------------------------------------------------------
// The recent list's words and colours, shared by the home screen and the
// File menu
// ---------------------------------------------------------------------------

std::string recent_name(const RecentItem& it) {
    const fs::path p = fs::u8path(it.path);
    const std::string leaf = p.filename().u8string();
    if (leaf.empty()) return it.path;
    const bool file_kind = it.kind == RecentKind::Model || it.kind == RecentKind::Project;
    const std::string parent = p.parent_path().filename().u8string();
    if (!file_kind || !p.has_extension() || parent.empty()) return leaf;
    return parent + "/" + leaf;
}

const Msg& recent_badge(const RecentItem& it) {
    switch (it.kind) {
        case RecentKind::Dataset:        return msg::home_kind_dataset;
        case RecentKind::Reconstruction: return msg::home_kind_recon;
        case RecentKind::Run:            return msg::home_kind_run;
        case RecentKind::Project:        return msg::home_kind_project;
        case RecentKind::Model:          break;
    }
    switch (it.content) {
        case ModelContent::Splats:  return msg::home_kind_splats;
        case ModelContent::Mesh:    return msg::home_kind_mesh;
        case ModelContent::Points:  return msg::home_kind_points;
        case ModelContent::Unknown: break;
    }
    return msg::home_kind_model;
}

std::vector<std::string> recent_models(const RecentList& r) {
    std::vector<std::string> out;
    for (const RecentItem& it : r.items())
        if (it.kind == RecentKind::Model || it.kind == RecentKind::Run) out.push_back(it.path);
    return out;
}

Icon recent_icon(const RecentItem& it) {
    switch (it.kind) {
        case RecentKind::Dataset:        return Icon::Dataset;
        case RecentKind::Reconstruction: return Icon::Points;
        case RecentKind::Run:            return Icon::Train;
        case RecentKind::Project:        return Icon::Film;
        case RecentKind::Model:          break;
    }
    switch (it.content) {
        case ModelContent::Mesh:   return Icon::Mesh;
        case ModelContent::Points: return Icon::Points;
        default:                   return Icon::Viewer;
    }
}

namespace {

std::tm local_tm(std::time_t t) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}

ImVec4 recent_color(RecentKind k) {
    switch (k) {
        case RecentKind::Dataset:        return kAccentText;
        case RecentKind::Reconstruction: return ink(ImVec4(0.310f, 0.820f, 0.773f, 1.0f));
        case RecentKind::Model:          return ink(ImVec4(0.961f, 0.647f, 0.357f, 1.0f));
        case RecentKind::Run:            return kOk;
        case RecentKind::Project:        return ink(ImVec4(0.816f, 0.635f, 1.0f, 1.0f));
    }
    return kDim;
}

// "Today 14:32", "Yesterday 09:10", or the date. Empty when the entry came
// from a gui.conf that kept no times.
std::string recent_when(int64_t t) {
    if (t <= 0) return {};
    const std::tm then = local_tm((std::time_t)t);
    const std::tm now = local_tm(std::time(nullptr));
    auto same_day = [](const std::tm& a, const std::tm& b) {
        return a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
    };
    char buf[32];
    std::strftime(buf, sizeof buf, "%H:%M", &then);
    if (same_day(then, now)) return i18n::format(msg::home_recent_today, {buf});
    std::tm yesterday = now;
    yesterday.tm_mday -= 1;
    yesterday.tm_isdst = -1;
    std::mktime(&yesterday);   // normalizes, and fills tm_yday
    if (same_day(then, yesterday)) return i18n::format(msg::home_recent_yesterday, {buf});
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &then);
    return buf;
}

}  // namespace

bool GuiApp::recent_blocked(const RecentItem& it) const {
    if (it.kind != RecentKind::Reconstruction || !native_work_busy()) return false;
    auto norm = [](const std::string& s) { return fs::u8path(s).lexically_normal().make_preferred(); };
    return !dataset_busy() || norm(it.path) != norm(_workspace);
}

// ===========================================================================
// Home
// ===========================================================================

namespace {

// The masthead texture, decoded and uploaded on the first home screen. There
// is one window and the image never changes, so it outlives every caller and
// the driver frees it with the context.
unsigned banner_texture(int* w, int* h) {
    static int bw = 0, bh = 0;
    static const unsigned tex = [] {
        int comp = 0;
        unsigned char* px = stbi_load_from_memory(
            kAppBanner, (int)kAppBannerSize, &bw, &bh, &comp, 4);
        if (!px) return 0u;
        unsigned id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, bw, bh, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, px);
        stbi_image_free(px);
        return id;
    }();
    *w = bw;
    *h = bh;
    return tex;
}

}  // namespace

// The home masthead: the artwork across the top of the screen, with the
// product name and tagline over its foot. The words are drawn here rather
// than baked into the image so they stay translatable.
void GuiApp::draw_home_banner(float avail, float indent) {
    int bw = 0, bh = 0;
    const unsigned tex = banner_texture(&bw, &bh);
    if (!tex || bw <= 0 || bh <= 0) return;

    // A share of the screen rather than a fixed height, clamped: the floor is
    // what the name and tagline need, the ceiling keeps it a band.
    const float h = std::clamp(ImGui::GetContentRegionAvail().y * 0.27f,
                               px(150.0f), px(300.0f));
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + avail, p0.y + h);

    // Full bleed over the screen's padding on the three sides it touches.
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    const ImVec2 q0(p0.x - pad.x, p0.y - pad.y);
    const ImVec2 q1(p1.x + pad.x, p1.y);
    const float band_w = q1.x - q0.x, band_h = q1.y - q0.y;

    // Cover, not fit: crop to the band's aspect.
    const float want = band_w / band_h, have = (float)bw / (float)bh;
    ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);
    const float f = have > want ? want / have : have / want;
    if (have > want) {
        uv0.x = 0.5f - 0.5f * f;
        uv1.x = 0.5f + 0.5f * f;
    } else {
        uv0.y = 0.5f - 0.5f * f;
        uv1.y = 0.5f + 0.5f * f;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(q0, q1, false);
    dl->AddImage((ImTextureID)(intptr_t)tex, q0, q1, uv0, uv1);
    // The artwork is bright everywhere: the text gets a ground that melts
    // into the screen below it.
    const ImU32 clear = ImGui::GetColorU32(fade(kPanelBg, 0.0f));
    const ImU32 mid = ImGui::GetColorU32(fade(kPanelBg, 0.62f));
    const ImU32 solid = ImGui::GetColorU32(kPanelBg);
    const float y_mid = q0.y + band_h * 0.62f;
    dl->AddRectFilledMultiColor(ImVec2(q0.x, q0.y + band_h * 0.22f), ImVec2(q1.x, y_mid),
                                clear, clear, mid, mid);
    dl->AddRectFilledMultiColor(ImVec2(q0.x, y_mid), q1, mid, mid, solid, solid);
    dl->PopClipRect();

    const float title = ImGui::GetStyle().FontSizeBase * 2.4f;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + indent, p1.y - px(96.0f)));
    ImGui::PushFont(ui::BoldFont(), title);
    ui::Text(spirula::i18n::msg::brand::product);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(p0.x + indent, p1.y - px(36.0f)));
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.1f);
    ui::TextColored(kTextSecondary, spirula::i18n::msg::brand::tagline);
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y + px(8.0f)));
}

void GuiApp::draw_home() {
    // The ways in on the left, the recent list on the right; one column when
    // the screen is too narrow for both.
    const float avail = ImGui::GetContentRegionAvail().x;
    const float content_w = std::min(avail - px(16.0f), px(1180.0f));
    const float indent = std::max(0.0f, 0.5f * (avail - content_w));
    const float gap = px(28.0f);
    const bool beside = content_w >= px(860.0f);
    const float left_w = beside ? std::floor((content_w - gap) * 0.46f) : content_w;
    const float right_w = beside ? content_w - gap - left_w : content_w;

    draw_home_banner(avail, indent + px(4.0f));

    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
    ImGui::BeginChild("##home", ImVec2(left_w, 0), ImGuiChildFlags_NavFlattened);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float half = std::floor(0.5f * (left_w - spacing));
    const float tile_h = px(76.0f);

    // A session exists: the way back to it leads, and building a dataset
    // joins the other tiles.
    const bool session = _runner.phase() != TrainRunner::Phase::Idle;
    // The newest entry of the recent list, one click away.
    if (!session && !_recent.items().empty() && !recent_blocked(_recent.items().front())) {
        const RecentItem last = _recent.items().front();
        const std::string sub = recent_name(last);
        if (ui::TileRaw(msg::home_continue, recent_icon(last), ImVec2(left_w, tile_h), false,
                        sub.c_str()))
            open_recent(last);
        ui::help_on_hover_raw(last.path.c_str());
    }
    if (session) {
        const Msg& back = training_busy() ? msg::home_back_to_training : msg::home_back_to_trainer;
        if (ui::Tile(back, Icon::Train, ImVec2(left_w, tile_h), true)) go_to(Screen::Train);
    } else {
        // Photos and video are one screen and one input list: a capture can
        // hold both. The list is added to there, or dropped onto the window.
        const float h = ui::TileHeight(msg::home_new_dataset, &msg::home_new_dataset_help,
                                       left_w, tile_h);
        ImGui::BeginDisabled(native_work_busy());
        if (ui::Tile(msg::home_new_dataset, Icon::Dataset, ImVec2(left_w, h), true,
                     &msg::home_new_dataset_help) &&
            !native_work_busy())
            go_to(Screen::NewDataset);
        ImGui::EndDisabled();
    }

    // The rest two to a row, in the order a newcomer reaches for them.
    struct Way {
        const Msg* title;
        const Msg* help;
        Icon icon;
        int action;
        bool disabled;
    };
    std::vector<Way> ways;
    if (session)
        ways.push_back({&msg::home_new_dataset, &msg::home_new_dataset_help, Icon::Dataset, 0,
                        native_work_busy()});
    ways.push_back({&msg::home_open_dataset, &msg::home_open_dataset_help, Icon::Folder, 1, false});
    ways.push_back({&msg::home_open_splat, &msg::home_open_splat_help, Icon::Viewer, 2, false});
    ways.push_back({&msg::home_make_mesh, &msg::home_make_mesh_help, Icon::Mesh, 3, false});
    ways.push_back({&msg::home_batch, &msg::home_batch_help, Icon::Batch, 4, false});
    // Only runs saved with full checkpoints can resume; File menu still has it.
    if (_keep_full_ckpt)
        ways.push_back({&msg::resume_training, &msg::resume_training_help, Icon::Resume, 5,
                        native_work_busy() || training_busy()});
    for (size_t i = 0; i < ways.size(); i++) {
        const Way& w = ways[i];
        if (i % 2) ImGui::SameLine();
        const float h = std::max(ui::TileHeight(*w.title, nullptr, half, tile_h),
                                 i + 1 < ways.size() && i % 2 == 0
                                     ? ui::TileHeight(*ways[i + 1].title, nullptr, half, tile_h)
                                     : 0.0f);
        ImGui::BeginDisabled(w.disabled);
        const bool hit = ui::Tile(*w.title, w.icon, ImVec2(half, h));
        ImGui::EndDisabled();
        ui::help_on_hover_disabled(*w.help);
        if (!hit) continue;
        switch (w.action) {
            case 0: go_to(Screen::NewDataset); break;
            case 1:
                open_pick(PickAction::OpenDataset, msg::menu_open_dataset.get(),
                          FileDialog::Mode::Folder);
                break;
            case 2:
                open_pick(PickAction::SplatFile, msg::viewer_pick_file.get(),
                          FileDialog::Mode::FileOrFolder, kOpenableExtensions);
                break;
            case 3: go_to(Screen::Mesh); break;
            case 4: go_to(Screen::Batch); break;
            case 5:
                open_pick(PickAction::ResumeRun, msg::resume_training.get(),
                          FileDialog::Mode::FileOrFolder, {".tar", ".ply"});
                break;
        }
    }

    ImGui::Dummy(ImVec2(0, px(4.0f)));
    const float drop_h = std::max(px(64.0f), ImGui::GetContentRegionAvail().y - px(4.0f));
    ui::DropZone(msg::home_drop_hint, Icon::Download,
                 ImVec2(left_w, beside ? std::min(drop_h, px(150.0f)) : px(72.0f)));

    // Only worth saying when there is genuinely nothing that can do the job.
    if (!builtin_sfm_available() && !colmap_available()) {
        ImGui::Spacing();
        ui::TextColored(kDim, msg::home_no_engine);
    }

    if (!beside) {
        ImGui::Dummy(ImVec2(0, px(12.0f)));
        draw_home_recent(/*scroll=*/false);
    }
    ImGui::EndChild();

    if (beside) {
        ImGui::SameLine(0.0f, gap);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kCardBg);
        ImGui::BeginChild("##homerecent", ImVec2(right_w, 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleColor();
        draw_home_recent(/*scroll=*/true);
        ImGui::EndChild();
    }
}

void GuiApp::draw_home_recent(bool scroll) {
    probe_recent();
    struct Tab {
        const Msg* label;
        const Msg* about;
        int kind;   // -1: every kind
    };
    static const Tab kTabs[] = {
        {&msg::home_recent, &msg::home_recent_about, -1},
        {&msg::home_tab_datasets, &msg::home_datasets_about, (int)RecentKind::Dataset},
        {&msg::home_tab_recons, &msg::home_recons_about, (int)RecentKind::Reconstruction},
        {&msg::home_tab_models, &msg::home_models_about, (int)RecentKind::Model},
        {&msg::home_tab_runs, &msg::home_runs_about, (int)RecentKind::Run},
        {&msg::home_tab_projects, &msg::home_projects_about, (int)RecentKind::Project},
    };
    // Its own tooltips say what each tab holds, which a truncated label's
    // would only repeat.
    ImGui::SetNextItemWidth(-FLT_MIN);
    ui::InputTextWithHintRaw("##recentsearch", msg::home_search_hint, &_recent_filter);
    // Case-insensitive in ASCII: names and paths, the words people type.
    auto fold = [](std::string t) {
        for (char& c : t)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        return t;
    };
    const std::string want = fold(_recent_filter);
    if (!ImGui::BeginTabBar("##recenttabs", ImGuiTabBarFlags_NoTooltip |
                                                ImGuiTabBarFlags_DrawSelectedOverline))
        return;
    for (const Tab& t : kTabs) {
        const bool open = ui::BeginTabItem(*t.label);
        ui::help_on_hover(*t.about);
        if (!open) continue;

        // A copy: opening, removing and clearing all reorder the list.
        std::vector<RecentItem> rows;
        for (const RecentItem& it : _recent.items())
            if ((t.kind < 0 || (int)it.kind == t.kind) &&
                (want.empty() || fold(recent_name(it) + "\n" + it.path).find(want) != std::string::npos))
                rows.push_back(it);
        if (scroll) ImGui::BeginChild("##rows", ImVec2(0, 0));
        ImGui::Dummy(ImVec2(0, px(4.0f)));
        if (rows.empty()) ui::EmptyState(Icon::Clock, msg::home_recent_empty, t.about, px(260.0f));
        bool picked = false;
        RecentItem go;
        for (const RecentItem& it : rows) {
            ImGui::PushID((int)it.kind);
            ImGui::PushID(it.path.c_str());
            // The Models tab keeps the badge: what a file holds is what tells
            // its entries apart.
            if (draw_recent_row(it, t.kind < 0 || it.kind == RecentKind::Model)) {
                go = it;
                picked = true;
            }
            draw_recent_menu(it, t.kind);
            ImGui::PopID();
            ImGui::PopID();
        }
        if (scroll) ImGui::EndChild();
        ImGui::EndTabItem();
        if (picked) open_recent(go);
    }
    ImGui::EndTabBar();
}

// The kind's icon, then the name over the path; on the right the kind as a
// tag over when it was last used. Drawn rather than laid out so that both
// lines are one item to hover and click.
bool GuiApp::draw_recent_row(const RecentItem& it, bool badge) {
    const float line = ImGui::GetTextLineHeight();
    const float lead = px(3.0f), pad_y = px(7.0f);
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = 2.0f * line + lead + 2.0f * pad_y;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool blocked = recent_blocked(it);
    // Lit while its menu is open, so the menu says which entry it is for.
    const bool menu = ImGui::IsPopupOpen("##menu");
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    const bool clicked = ui::SelectableRaw("##row", menu, ImGuiSelectableFlags_None,
                                           ImVec2(w, h)) &&
                         !blocked;
    ImGui::PopStyleColor(3);
    const bool hot = ImGui::IsItemHovered() || menu;
    if (blocked) ui::help_on_hover(msg::home_recon_busy);
    if (!ImGui::IsItemVisible()) return clicked;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hot && !blocked)
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(kRaisedBg), corner_px(9.0f));
    const ImVec4 color = recent_color(it.kind);
    const float box = 2.0f * line + lead;
    const ImVec2 b0(p.x + px(8.0f), p.y + pad_y);
    dl->AddRectFilled(b0, ImVec2(b0.x + box, b0.y + box), ImGui::GetColorU32(fade(color, 0.14f)),
                      corner_px(8.0f));
    const float is = std::round(box * 0.56f);
    draw_icon(dl, recent_icon(it), ImVec2(b0.x + 0.5f * (box - is), b0.y + 0.5f * (box - is)), is,
              ImGui::GetColorU32(color));

    const float x = b0.x + box + px(12.0f);
    const float right = p.x + w - px(10.0f);
    const float sep = px(14.0f);
    const char* kind = badge ? recent_badge(it).get() : "";
    const std::string when = recent_when(it.time);
    const float chip_pad = px(8.0f);
    const float kind_w = *kind ? ImGui::CalcTextSize(kind).x + 2.0f * chip_pad + sep : 0.0f;
    const float when_w = when.empty() ? 0.0f : ImGui::CalcTextSize(when.c_str()).x + sep;
    const float min_w = px(60.0f);
    // A path is a path in every language. Cut from the middle: the ends are
    // what tell two of them apart.
    const std::string name = elide_middle(recent_name(it), std::max(min_w, right - x - kind_w));
    const std::string path = elide_middle(it.path, std::max(min_w, right - x - when_w));
    if (!blocked && path != it.path) ui::help_on_hover_raw(it.path.c_str());
    const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const float y0 = p.y + pad_y;
    dl->AddText(ImVec2(x, y0), blocked ? dim : ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
    dl->AddText(ImVec2(x, y0 + line + lead), dim, path.c_str());
    if (*kind) {
        const float cx = right - kind_w + sep;
        dl->AddRectFilled(ImVec2(cx, y0 - px(1.0f)), ImVec2(right, y0 + line + px(1.0f)),
                          ImGui::GetColorU32(fade(color, 0.14f)), corner_r(0.5f * line + px(1.0f)));
        dl->AddText(ImVec2(cx + chip_pad, y0), ImGui::GetColorU32(color), kind);
    }
    if (!when.empty())
        dl->AddText(ImVec2(right - when_w + sep, y0 + line + lead), dim, when.c_str());
    return clicked;
}

void GuiApp::draw_recent_menu(const RecentItem& it, int tab_kind) {
    if (!ImGui::BeginPopupContextItem("##menu")) return;
    if (ui::MenuItem(msg::home_recent_open, nullptr, false, !recent_blocked(it)))
        open_recent(it);
    const bool model = it.kind == RecentKind::Model || it.kind == RecentKind::Run;
    const bool splats = it.kind == RecentKind::Run || it.content == ModelContent::Splats;
    if (model) {
        if (ui::MenuItem(rmsg::train_render)) {
            _render_after_open = true;
            request_open_splat(it.path);
        }
        if (ui::MenuItem(rmsg::train_edit)) {
            _edit_after_open = true;
            request_open_splat(it.path);
        }
    }
    if (model && splats &&
        ui::MenuItem(msg::home_make_mesh, nullptr, false, !_mesh.busy())) {
        set_mesh_source(it.path);
        go_to(Screen::Mesh);
    }
    ImGui::Separator();
    if (ui::MenuItem(msg::home_recent_show)) {
        std::error_code ec;
        const fs::path p = fs::u8path(it.path);
        open_url((fs::is_directory(p, ec) ? p : p.parent_path()).u8string());
    }
    if (ui::MenuItem(msg::home_recent_copy)) ImGui::SetClipboardText(it.path.c_str());
    ImGui::Separator();
    if (ui::MenuItem(msg::home_recent_remove)) {
        _recent.remove(it.kind, it.path);
        save_settings();
    }
    if (ui::MenuItem(msg::home_recent_clear)) {
        if (tab_kind < 0) _recent.clear();
        else _recent.clear((RecentKind)tab_kind);
        save_settings();
    }
    ImGui::EndPopup();
}

void GuiApp::open_recent(RecentItem it) {
    switch (it.kind) {
        case RecentKind::Dataset:        request_open_dataset(it.path); break;
        case RecentKind::Reconstruction: open_reconstruction(it.path); break;
        case RecentKind::Model:
        case RecentKind::Run:            request_open_splat(it.path); break;
        case RecentKind::Project:
            if (!open_render_project(it.path))
                log(i18n::format(rmsg::project_open_failed, {it.path}));
            break;
    }
}

void GuiApp::open_reconstruction(const std::string& workspace) {
    if (recent_blocked({RecentKind::Reconstruction, workspace})) return;
    if (dataset_busy()) {
        go_to(Screen::NewDataset);
        return;
    }
    std::error_code ec;
    std::vector<std::string> inputs;
    for (const PrepInput& in :
         decode_record_inputs(read_dataset_record(workspace).inputs, workspace).rows)
        if (!in.path.empty() && fs::exists(fs::u8path(in.path), ec)) inputs.push_back(in.path);
    forget_redo_requests();
    clear_lidar_sources();
    if (!inputs.empty()) {
        add_sources(inputs, /*replace=*/true);
        _workspace = workspace;
    } else if (folder_looks_like_dataset(workspace)) {
        // Its inputs are gone, but what they made is a dataset: add to it.
        add_existing_dataset(workspace);
    } else {
        close_native_previews();
        close_splat();
        clear_sources();
        refresh_sources();
        _workspace = workspace;
    }
    remember(RecentKind::Reconstruction, workspace);
    go_to(Screen::NewDataset);
}

void GuiApp::probe_recent() {
    if (_recent.poll_probe()) save_settings();
    const double now = ImGui::GetTime();
    if (_recent.probing() || now - _recent_probed_at < 3.0) return;
    _recent_probed_at = now;
    _recent.start_probe(classify_recent_model);
}

}  // namespace gui
