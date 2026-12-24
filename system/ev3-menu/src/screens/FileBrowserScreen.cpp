#include "screens/FileBrowserScreen.hpp"
#include "screens/RunnerScreen.hpp"
#include "screens/ViewerScreen.hpp"
#include "Files.hpp"
#include "ScreenManager.hpp"
#include "ev3/sound.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <system_error>
#include <thread>

namespace ev3menu {

FileBrowserScreen::Clipboard FileBrowserScreen::clipboard_{};

FileBrowserScreen::FileBrowserScreen(std::filesystem::path dir_path)
    : ListScreen(make_title(dir_path), false),
      state_(std::make_shared<SharedState>()),
      dir_path_(std::move(dir_path)),
      root_(dir_path_) {
    refresh_entries();
}

void FileBrowserScreen::enter(const std::filesystem::path& dir) {
    dir_path_ = dir;
    title_ = make_title(dir);
    selected_idx_ = top_visible_idx_ = 0;
    refresh_entries();
}

bool FileBrowserScreen::leave() {
    if (!dir_path_.has_relative_path()) return false;
    const std::string from = dir_path_.filename().string();
    enter(dir_path_.parent_path());
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].label == from) selected_idx_ = static_cast<int>(i);
    return true;
}

FileBrowserScreen::~FileBrowserScreen() = default;

std::filesystem::path FileBrowserScreen::default_root() {
    std::error_code ec;
    return std::filesystem::is_directory("/home/root", ec) ? "/home/root" : "/";
}

std::string FileBrowserScreen::make_title(const std::filesystem::path& p) {
    if (p == "/") {
        return "File Browser";
    }
    std::string fname = p.filename().string();
    return fname.empty() ? "File Browser" : ("/" + fname);
}

std::string FileBrowserScreen::format_size(std::uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024) {
        std::snprintf(buf, sizeof(buf), "%lluB", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1fK", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1fM", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

// A copy of big files takes long, so it runs in another thread.
void FileBrowserScreen::start_paste(const std::filesystem::path& src, const std::filesystem::path& dst, bool is_cut) {
    std::thread([st = state_, src, dst, is_cut] {
        std::error_code ec;
        constexpr auto options = std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing;
        if (is_cut) {
            std::filesystem::rename(src, dst, ec);
            if (ec) { // to another partition
                ec.clear();
                std::filesystem::copy(src, dst, options, ec);
                if (!ec) std::filesystem::remove_all(src, ec);
            }
        } else {
            std::filesystem::copy(src, dst, options, ec);
        }
        std::lock_guard<std::mutex> lk(st->mutex);
        st->dirty = true;
        st->pending_toast = std::string(is_cut ? "Move" : "Copy") + (ec ? " failed" : " done");
    }).detach();
}

void FileBrowserScreen::refresh_entries() {
    entries_.clear();
    for (const auto& de : list_directory(dir_path_)) {
        std::string name = de.path().filename().string();
        if (name.empty() || name[0] == '.') {
            continue;
        }
        std::error_code type_ec;
        bool is_dir = de.is_directory(type_ec);
        bool is_exec = false;
        std::string size_s;

        if (!is_dir) {
            std::error_code sz_ec;
            auto sz = de.file_size(sz_ec);
            size_s = sz_ec ? "" : format_size(sz);
            auto perms = de.status(type_ec).permissions();
            using p = std::filesystem::perms;
            std::string ext = de.path().extension().string();
            if ((perms & (p::owner_exec | p::group_exec | p::others_exec)) != p::none ||
                ext == ".jar" || ext == ".sh" || ext == ".py") {
                is_exec = true;
            }
        }

        entries_.push_back({std::move(name), de.path(), is_dir, is_exec, std::move(size_s)});
    }

    std::sort(entries_.begin(), entries_.end(), [](const FileEntry& a, const FileEntry& b) {
        if (a.is_dir != b.is_dir) return a.is_dir; // directories first
        return a.name < b.name;
    });

    std::vector<MenuItem> menu_items;
    menu_items.reserve(entries_.size() + 2);

    // If we have an active item in clipboard, offer Paste/Move and Cancel at the top
    if (clipboard_.active) {
        std::string paste_lbl = (clipboard_.is_cut ? "Move: " : "Paste: ") + clipboard_.filename;
        menu_items.push_back(MenuItem::Action(
            paste_lbl,
            [this]() {
                if (!clipboard_.active) return;
                std::error_code ec;
                auto src = clipboard_.src_path;
                auto dst = dir_path_ / clipboard_.filename;
                bool is_cut = clipboard_.is_cut;

                if (src == dst) {
                    if (is_cut) {
                        ScreenManager::instance().toast("Same directory");
                        return;
                    }
                    // For Copy in same directory, generate <stem>_copy<ext>
                    std::string stem = dst.stem().string();
                    std::string ext = dst.extension().string();
                    for (int n = 1; n <= 99; ++n) {
                        std::string cand = stem + (n == 1 ? "_copy" : ("_copy" + std::to_string(n))) + ext;
                        auto cand_path = dir_path_ / cand;
                        if (!std::filesystem::exists(cand_path, ec)) {
                            dst = cand_path;
                            break;
                        }
                    }
                }
                // a folder in itself would be copied without an end
                const auto inside = dst.lexically_relative(src);
                if (dst != src && !inside.empty() && *inside.begin() != "..") {
                    ScreenManager::instance().toast("Not into itself");
                    return;
                }
                auto paste = [this, src, dst, is_cut] {
                    clipboard_.active = false;
                    start_paste(src, dst, is_cut);
                    refresh_entries();
                };
                if (std::filesystem::exists(dst, ec)) {
                    ScreenManager::instance().open_confirm("Replace " + clipboard_.filename + "?", paste, "It is already here");
                    return;
                }
                paste();
            },
            "exec"
        ));
        menu_items.push_back(MenuItem::Action(
            "Cancel paste",
            [this]() {
                clipboard_.active = false;
                ScreenManager::instance().toast("Cancelled");
                refresh_entries();
            },
            "close"
        ));
    }

    // Parent directory navigation if not at filesystem root
    if (dir_path_ != "/" && dir_path_.has_parent_path()) {
        menu_items.push_back(MenuItem::Action(
            "..",
            [this]() { leave(); },
            "folder"
        ));
    }

    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        if (e.is_dir) {
            auto path = e.path;
            menu_items.push_back(MenuItem::Action(
                e.name,
                [this, path]() { enter(path); },
                "folder"));
        } else {
            menu_items.push_back(MenuItem::Action(
                e.name,
                [this, i]() {
                    if (i < entries_.size()) {
                        open_context_menu(entries_[i]);
                    }
                },
                e.is_exec ? "exec" : "file",
                e.size_str));
        }
    }

    if (menu_items.empty()) {
        menu_items.push_back(MenuItem::Info("(empty directory)", "", "folder"));
    }

    set_items(std::move(menu_items));
}

void FileBrowserScreen::open_context_menu(const FileEntry& entry) {
    modal_target_ = entry;
    context_opts_.clear();
    if (entry.is_exec && !entry.is_dir) {
        context_opts_.push_back({"run", "Run", "exec"});
    }
    std::string ext = entry.path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    if (ext == ".wav" || ext == ".rsf") {
        context_opts_.push_back({"play", "Play", "sound"});
    }
    if (entry.is_dir) context_opts_.push_back({"open", "Open", "folder"});
    else context_opts_.push_back({"view", "View", "file"});
    context_opts_.push_back({"copy", "Copy", "file"});
    context_opts_.push_back({"cut", "Cut (Move)", "folder"});
    context_opts_.push_back({"del", "Delete", "close"});
    context_opts_.push_back({"cancel", "Cancel", "close"});
    context_sel_ = 0;
    context_top_ = 0;
    modal_mode_ = ModalMode::ContextMenu;
}

void FileBrowserScreen::draw_context_modal(Canvas& canvas) const {
    constexpr int row_h = 17;
    constexpr int max_vis = 5;
    const int count = static_cast<int>(context_opts_.size());
    const int vis = std::min(count, max_vis);
    const bool scrollable = count > vis;
    const int pad = scrollable ? 9 : 6;
    const int bh = pad * 2 + vis * row_h;
    constexpr int bw = 126;
    const int bx = (LCD_WIDTH - bw) >> 1;
    const int by = std::max(12, (LCD_HEIGHT - bh) >> 1);

    canvas.frame(bx, by, bw, bh);

    int top = std::clamp(context_top_, 0, std::max(0, count - vis));
    const int item_w = scrollable ? (bw - 17) : (bw - 12);
    for (int i = 0; i < vis; ++i) {
        int idx = top + i;
        int oy = by + pad + i * row_h;
        if (context_sel_ == idx) {
            canvas.round_rect(bx + 6, oy, item_w, 15, 2, true);
        }
        int tx = bx + 12;
        if (!context_opts_[idx].icon.empty()) {
            canvas.icon7(context_opts_[idx].icon, bx + 11, oy + 4, true);
            tx = bx + 23;
        }
        canvas.text(context_opts_[idx].label, tx, oy + 4, true, item_w - (tx - (bx + 6)) - 2);
    }

    canvas.frame_scrollbar(bx, by, bw, bh, pad, top, vis, count);
}

void FileBrowserScreen::draw(Canvas& canvas) {
    ListScreen::draw(canvas);
    if (modal_mode_ == ModalMode::ContextMenu) {
        draw_context_modal(canvas);
    }
}

bool FileBrowserScreen::on_key(Key key) {
    if (modal_mode_ == ModalMode::ContextMenu) {
        const int count = static_cast<int>(context_opts_.size());
        constexpr int max_vis = 5;
        const int vis = std::min(count, max_vis);
        auto sync_scroll = [&]() {
            if (context_sel_ < context_top_) context_top_ = context_sel_;
            else if (context_sel_ >= context_top_ + vis) context_top_ = context_sel_ - vis + 1;
        };
        if (key == Key::Up) {
            context_sel_ = (context_sel_ + count - 1) % count;
            sync_scroll();
            return true;
        }
        if (key == Key::Down) {
            context_sel_ = (context_sel_ + 1) % count;
            sync_scroll();
            return true;
        }
        if (key == Key::Escape) {
            modal_mode_ = ModalMode::None;
            return true;
        }
        if (key == Key::Enter) {
            std::string act = context_opts_[context_sel_].id;
            FileEntry target = modal_target_;
            modal_mode_ = ModalMode::None;

            if (act == "run") {
                ScreenManager::instance().push_screen(
                    std::make_unique<RunnerScreen>(target.name, target.path));
            } else if (act == "play") {
                if (ev3::Sound::play_file(target.path.string(), false)) ScreenManager::instance().toast("Playing");
                else ScreenManager::instance().toast(ev3::Sound::last_error(), 4000);
            } else if (act == "open") {
                enter(target.path);
            } else if (act == "view") {
                ScreenManager::instance().push_screen(
                    std::make_unique<ViewerScreen>(target.path));
            } else if (act == "copy") {
                clipboard_ = {target.path, target.name, false, true};
                ScreenManager::instance().toast("Copied. Go & Paste");
                refresh_entries();
            } else if (act == "cut") {
                clipboard_ = {target.path, target.name, true, true};
                ScreenManager::instance().toast("Cut. Go & Move");
                refresh_entries();
            } else if (act == "del") {
                auto st = state_;
                ScreenManager::instance().open_confirm(
                    "Delete " + target.name + "?",
                    [st, target]() {
                        std::thread([st, target]() {
                            std::error_code ec;
                            const bool ok = std::filesystem::remove_all(target.path, ec) > 0 && !ec;
                            std::lock_guard<std::mutex> lk(st->mutex);
                            if (ok) {
                                st->dirty = true;
                                st->pending_toast = "Deleted";
                            } else {
                                st->pending_toast = "Delete failed";
                            }
                        }).detach();
                    },
                    target.is_dir ? "with everything inside" : "");
            }
            return true;
        }
        return true;
    }

    // Right opens the actions, for a folder it is the only way
    if (key == Key::Right && !items_.empty()) {
        const std::string& name = items_[static_cast<size_t>(selected_idx_)].label;
        for (const auto& e : entries_) {
            if (e.name != name) continue;
            open_context_menu(e);
            return true;
        }
    }
    if (key == Key::Escape && dir_path_ != root_ && leave()) return true;
    return ListScreen::on_key(key);
}

void FileBrowserScreen::on_tick() {
    bool dirty = false;
    std::string toast_msg;
    {
        std::lock_guard<std::mutex> lk(state_->mutex);
        dirty = state_->dirty;
        state_->dirty = false;
        if (!state_->pending_toast.empty()) {
            toast_msg = std::move(state_->pending_toast);
            state_->pending_toast.clear();
        }
    }
    if (!toast_msg.empty()) {
        ScreenManager::instance().toast(toast_msg);
    }
    if (dirty) {
        refresh_entries();
    }
}

bool FileBrowserScreen::needs_periodic_redraw() const {
    std::lock_guard<std::mutex> lk(state_->mutex);
    return state_->dirty || !state_->pending_toast.empty();
}

} // namespace ev3menu
