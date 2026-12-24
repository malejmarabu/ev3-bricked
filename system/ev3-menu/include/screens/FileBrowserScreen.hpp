#ifndef EV3_MENU_FILE_BROWSER_SCREEN_HPP
#define EV3_MENU_FILE_BROWSER_SCREEN_HPP

#include "ListScreen.hpp"
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ev3menu {

/**
 * @brief Filesystem browser supporting directory navigation and file context
 *        actions (Run, View, Copy, Cut, Paste here, Delete, Cancel).
 */
class FileBrowserScreen : public ListScreen {
public:
    explicit FileBrowserScreen(std::filesystem::path dir_path = default_root());
    ~FileBrowserScreen() override;

    void draw(Canvas& canvas) override;
    bool on_key(Key key) override;
    void on_tick() override;
    bool needs_periodic_redraw() const override;

    static std::filesystem::path default_root();

private:
    struct SharedState {
        std::mutex mutex;
        bool dirty{false};
        std::string pending_toast;
    };
    struct FileEntry {
        std::string name;
        std::filesystem::path path;
        bool is_dir{false};
        bool is_exec{false};
        std::string size_str;
    };

    struct ContextOption {
        std::string id;
        std::string label;
        std::string icon;
    };

    enum class ModalMode {
        None,
        ContextMenu
    };

    struct Clipboard {
        std::filesystem::path src_path;
        std::string filename;
        bool is_cut{false};
        bool active{false};
    };

    static Clipboard clipboard_;

    void refresh_entries();
    // All folders are shown by one screen. Going up selects the folder that was left.
    void enter(const std::filesystem::path& dir);
    bool leave();
    void open_context_menu(const FileEntry& entry);
    static std::string make_title(const std::filesystem::path& p);
    static std::string format_size(std::uintmax_t bytes);

    void start_paste(const std::filesystem::path& src, const std::filesystem::path& dst, bool is_cut);
    void draw_context_modal(Canvas& canvas) const;

    std::shared_ptr<SharedState> state_;
    std::filesystem::path dir_path_;
    std::filesystem::path root_; // Escape leaves the browser here
    std::vector<FileEntry> entries_;

    ModalMode modal_mode_{ModalMode::None};
    FileEntry modal_target_;
    std::vector<ContextOption> context_opts_;
    int context_sel_{0};
    int context_top_{0};
};

} // namespace ev3menu

#endif // EV3_MENU_FILE_BROWSER_SCREEN_HPP
