#pragma once
#include "account_view.h"
#include "appearance.h"
#include "clipboard.h"
#include "import/importer.h"
#include "storage/vault.h"
#include <array>
#include <nuski/core/event_loop.h>
#include <nuski/core/signal.h>
#include <nuski/core/weak_ref.h>
#include <nuski/ui/app_chrome.h>
#include <nuski/ui/text_controls.h>
#include <nuski/window/window.h>

namespace aeris {
struct TaskResult {
    VaultResult vault;
    ImportResult imported;
    std::string error;
    ErrorKind kind = ErrorKind::Invalid;
};

class Window final : public nuski::WeakAnchor {
  public:
    using Native = nuski::window::Window;
    using StoreFactory = std::function<std::shared_ptr<VaultStore>()>;
    using Paths = std::vector<std::string>;
    using FilePicker =
        std::function<void(const nuski::window::FileDialogOptions &, std::function<void(Paths)>)>;

    static nuski::window::WindowConfig config();
    Window(StoreFactory factory, nuski::EventLoop &loop, std::unique_ptr<Native> window = {},
           bool enablePresenter = false, std::filesystem::path prefsPath = {}, OtpEngine::Clock clock = {});
    Window(Entries preview, nuski::EventLoop &loop, OtpEngine::Clock clock);
    ~Window();
    void load();
    void show();
    void close();
    void resize(unsigned width, unsigned height);
    void renderFrame(nuski::gfx::DrawList &frame);
    nuski::gfx::Image renderImage(float scale = 1.f);
    bool triggerAction(std::string_view id) {
        return actions_.trigger(id);
    }
    void setTheme(std::string_view name);
    void setLayout(AccountLayout layout);
    const std::string &theme() const {
        return theme_;
    }
    AccountLayout layout() const {
        return list_->accountLayout();
    }
    const std::string &statusText() const {
        return status_->accessibleName;
    }
    const std::string &countText() const {
        return count_->accessibleName;
    }
    const std::string &searchText() const {
        return search_->text();
    }
    void setSearchText(std::string_view text) {
        search_->setText(std::string(text));
    }
    void setFilePickerOverride(FilePicker picker) {
        picker_ = std::move(picker);
    }
    void dropFiles(Paths paths);
    nuski::ui::OverlayStack &root() {
        return root_;
    }
    nuski::ui::UiContext &uiContext() {
        return ctx_;
    }
    AccountModel &model() {
        return model_;
    }
    AccountView &view() {
        return *list_;
    }
    CodeClipboard &clipboard() {
        return clipboard_;
    }
    Native &nativeWindow() {
        return *window_;
    }
    bool isClosed() const {
        return window_->isClosed();
    }
    bool isBusy() const {
        return busy_;
    }
    bool isReady() const {
        return ready_;
    }
    nuski::Signal<> collectionReady, operationFailed, orderSaved;

  private:
    StoreFactory factory_;
    nuski::EventLoop &loop_;
    std::unique_ptr<Native> window_;
    std::unique_ptr<nuski::window::Presenter> presenter_;
    WindowClipboardBackend clipboardBackend_;
    CodeClipboard clipboard_;
    AccountModel model_;
    nuski::ui::UiContext ctx_;
    nuski::ui::ActionRegistry actions_;
    nuski::ui::OverlayStack root_;
    nuski::ui::StackBox *stack_{};
    nuski::ui::LineEdit *search_{};
    nuski::ui::Label *status_{}, *count_{}, *empty_{};
    nuski::ui::Button *import_{}, *remove_{}, *retry_{}, *themeButton_{};
    std::array<nuski::ui::Button *, 3> layoutButtons_{};
    AccountView *list_{};
    std::filesystem::path prefsPath_;
    AerisPalette systemPalette_;
    std::string theme_ = "System";
    FilePicker picker_;
    std::function<void()> retryAction_;
    bool busy_ = false, ready_ = false, savingOrder_ = false, closePending_ = false;
    bool picking_ = false;
    nuski::EventLoop::TimerId timer_{};
    std::unique_ptr<nuski::ThreadPool> worker_ = std::make_unique<nuski::ThreadPool>(1);

    void setup();
    void setupMenus(nuski::ui::MenuBar &bar);
    void setupHeader(nuski::ui::FlexBox &column);
    void setupFooter(nuski::ui::FlexBox &column);
    void setupEvents();
    void handleInput(const nuski::window::InputEvent &event);
    void handlePlatform(const nuski::window::PlatformEvent &event);
    void tick();
    void stop();
    void paint();
    void setStatus(std::string message);
    void refresh();
    void refreshControls();
    void applyTheme();
    void updateLayout(AccountLayout layout);
    void loadAppearance();
    void saveAppearance();
    void themeMenu();
    void pick();
    void picked(Paths paths);
    void dismissMenus();
    void cancelImport();
    void copyCurrent();
    void reorder(int source, int gap);
    void finishReorder(TaskResult result, AccountMove move);
    void about();
    void deleteAll();
    void finishDeletion();
    using Work = std::function<TaskResult()>;
    using Completion = std::function<void(TaskResult)>;
    void start(Work work, Completion done, std::string message);
    void finish(TaskResult result);
    void apply(VaultResult result);
    void clearRetry();
    void showError(std::string message, std::function<void()> retry = {});
    void parse(Paths paths, ImportOptions options = {});
    void parsed(TaskResult result, Paths paths, ImportOptions options);
    void backupFormat(std::string message, Paths paths, ImportOptions options);
    void password(Paths paths, ImportOptions options);
    void confirm(ImportResult result);
    void replace(Entries entries);
};
} // namespace aeris
