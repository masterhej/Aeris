#include "window.h"
#include "aeris_assets.h"
#include "core/paths.h"
#include "core/utf8.h"
#include <cmath>
#include <nuski/core/url.h>
#include <nuski/gfx/software_backend.h>
#include <nuski/gpu/gpu_presenter.h>
#include <nuski/window/software_presenter.h>

namespace aeris {
using namespace nuski::ui;
using nuski::WeakRef;
namespace nw = nuski::window;
namespace gfx = nuski::gfx;

static gfx::FontFace loadUiFont() {
    if (auto font = gfx::defaultSystemFont())
        if (auto face = gfx::FontFace::loadFile(font->path, font->face_index))
            return *face;
    for (const auto &font : gfx::discoverSystemFonts())
        if (auto face = gfx::FontFace::loadFile(font.path, font.face_index))
            return *face;
    if (auto face = gfx::FontFace::loadFile(paths::executableDir() / "test_sans.ttf"))
        return *face;
#ifdef NUSKI_TEST_FONT
    if (auto face = gfx::FontFace::loadFile(NUSKI_TEST_FONT))
        return *face;
#endif
    throw Error("No readable UI font found.");
}

static const gfx::FontFace &uiFont() {
    static const auto face = loadUiFont();
    return face;
}

nw::WindowConfig Window::config() {
    nw::WindowConfig cfg;
    cfg.title = "Aeris";
    cfg.appId = "com.cyberfracture.aeris";
    cfg.width = 760;
    cfg.height = 570;
    cfg.minWidth = 480;
    cfg.minHeight = 360;
    return cfg;
}

Window::Window(StoreFactory factory, nuski::EventLoop &loop, std::unique_ptr<Native> window,
               bool enablePresenter, std::filesystem::path prefsPath, OtpEngine::Clock clock)
    : factory_(std::move(factory)), loop_(loop),
      window_(window ? std::move(window) : Native::createHeadless(config(), loop)),
      clipboardBackend_(window_.get()), clipboard_(clipboardBackend_, clock), model_(std::move(clock)),
      ctx_(uiFont(), nuski::themeTokens(), &loop), prefsPath_(std::move(prefsPath)),
      systemPalette_(systemPaletteFrom(nw::querySystemTheme())) {
    ctx_.window = window_.get();
    // Discover fonts once, but keep each window's glyph and text caches independent.
    static const auto fallbacks = gfx::defaultFallbackFonts(uiFont());
    ctx_.glyphs.fonts.setFallbackCandidates(fallbacks);
    if (auto icon = gfx::decodePng(assets::appIconPng()))
        window_->setIcon(std::span(&*icon, 1));
    if (enablePresenter) {
        auto handle = window_->surfaceHandle();
        presenter_ = nuski::gpu::createPresenter(handle, nw::RendererPolicy::HybridAuto, window_.get());
        if (!presenter_)
            presenter_ = std::make_unique<nw::SoftwarePresenter>(handle);
        ctx_.presenter = presenter_.get();
    }
    setup();
    loadAppearance();
    setupEvents();
}

Window::Window(Entries preview, nuski::EventLoop &loop, OtpEngine::Clock clock)
    : Window(StoreFactory{}, loop, {}, false, {}, std::move(clock)) {
    apply({std::move(preview), {}});
    list_->setCurrentRow(-1);
}

Window::~Window() {
    detachLifetime();
    window_->setEventCallback({});
    window_->setPlatformEventCallback({});
    window_->setCloseInterceptor({});
    stop();
    worker_.reset(); // Drain and join before releasing the collection.
    model_.replace({});
}

void Window::setupEvents() {
    WeakRef<Window> self(*this);
    window_->setEventCallback(
        [self](const nw::InputEvent &e) { self.invoke([&](Window &w) { w.handleInput(e); }); });
    window_->setPlatformEventCallback(
        [self](const nw::PlatformEvent &e) { self.invoke([&](Window &w) { w.handlePlatform(e); }); });
    window_->setCloseInterceptor([this] {
        clipboard_.clear();
        if (!busy_ && !picking_) {
            while (root_.top())
                root_.close(ctx_);
            ctx_.flushDeferred();
            return true;
        }
        closePending_ = true;
        setStatus(busy_ ? "Finishing save before closing…" : "Close the file picker before closing…");
        return false;
    });
    timer_ = loop_.addTimer(1000, true, [self] { self.invoke(&Window::tick); });
}

void Window::tick() {
    clipboard_.tick();
    window_->requestFrame();
}

void Window::stop() {
    if (timer_)
        loop_.cancelTimer(std::exchange(timer_, 0));
    while (root_.top())
        root_.close(ctx_);
    ctx_.flushDeferred();
    clipboard_.clear();
    list_->onCancel();
    list_->clearFeedback();
    ctx_.presenter = nullptr;
    presenter_.reset();
}

void Window::handleInput(const nw::InputEvent &event) {
    if (std::holds_alternative<nw::CloseEvent>(event)) {
        const bool native = bool(presenter_);
        stop();
        if (native)
            loop_.quit();
        return;
    }
    if (isClosed())
        return;
    if (std::holds_alternative<nw::PaintEvent>(event))
        return paint();
    ctx_.dispatch(root_, event);
    if (std::holds_alternative<nw::ResizeEvent>(event))
        window_->requestFrame();
    if (std::holds_alternative<nw::FocusEvent>(event))
        tick();
}

void Window::handlePlatform(const nw::PlatformEvent &event) {
    if (isClosed())
        return;
    if (const auto *drop = std::get_if<nw::FileDropEvent>(&event))
        return dropFiles(drop->paths);
    if (const auto *change = std::get_if<nw::ThemeChangedEvent>(&event)) {
        nw::SystemThemeInfo info;
        if (change->palette) {
            const auto &p = *change->palette;
            info = {p.dark, p.window, p.surface, p.text, p.muted, p.accent, {}};
        } else {
            info = nw::querySystemTheme();
            if (change->dark != info.dark) {
                const auto t =
                    nuski::themeTokens(change->dark ? nuski::Theme::Midnight : nuski::Theme::Daylight);
                info = {change->dark, t.window, t.surface, t.text, t.textSecondary, t.accent, {}};
            }
        }
        systemPalette_ = systemPaletteFrom(info);
        if (theme_ == "System")
            applyTheme();
        return;
    }
    ctx_.dispatch(root_, event);
}

void Window::show() {
    window_->show();
    window_->requestFrame();
}

void Window::close() {
    window_->close();
}

void Window::resize(unsigned width, unsigned height) {
    window_->injectEvent(nw::ResizeEvent{width, height, 0, 0, window_->scale()});
}

void Window::renderFrame(gfx::DrawList &frame) {
    ctx_.RenderFrame(root_, frame, window_->logicalWidth(), window_->logicalHeight(), window_->scale());
}

void Window::paint() {
    gfx::DrawList frame;
    renderFrame(frame);
    if (!presenter_ || !window_->isExposed())
        return;
    if (!presenter_->resize(window_->physicalWidth(), window_->physicalHeight(), window_->scale()))
        return;
    presenter_->present(frame, ctx_.glyphs.atlas, ctx_.sprites.atlas, UiContext::rgba(ctx_.theme.window));
}

gfx::Image Window::renderImage(float scale) {
    require(std::isfinite(scale) && scale > 0 && scale <= 8, "Invalid image scale.");
    const auto w = window_->logicalWidth(), h = window_->logicalHeight();
    gfx::SoftwareBackend backend;
    require(backend.resize(std::lround(w * scale), std::lround(h * scale), gfx::FramebufferFormat::RGBA8),
            "Cannot allocate screenshot.");
    gfx::DrawList frame;
    ctx_.RenderFrame(root_, frame, w, h, scale);
    backend.render(frame, ctx_.glyphs.atlas, ctx_.sprites.atlas, UiContext::rgba(ctx_.theme.window));
    const auto pixels = backend.pixels();
    return {backend.width(), backend.height(), {pixels.begin(), pixels.end()}};
}

void Window::setup() {
    root_.semanticId = "app/root";
    root_.accessibleName = "Aeris";
    auto &main = root_.emplace<FlexBox>(Direction::Column);
    auto &bar = main.emplace<MenuBar>(&actions_);
    bar.semanticId = "app/menubar";
    bar.flexShrink = 0;
    auto &column = main.emplace<FlexBox>(Direction::Column, 12);
    column.insets = {18, 14, 18, 10};
    column.flexGrow = 1;
    setupHeader(column);
    stack_ = &column.emplace<StackBox>();
    stack_->flexGrow = 1;
    stack_->preferred.height = 1;
    list_ = &stack_->emplace<AccountView>(model_);
    list_->semanticId = "accountList";
    list_->accessibleName = "Authenticator accounts";
    list_->sensitiveData = true;
    list_->keep(list_->activated.connect([this](int) { copyCurrent(); }));
    list_->keep(list_->moveRequested.connect([this](int row, int gap) { reorder(row, gap); }));
    auto &page = stack_->emplace<FlexBox>(Direction::Column);
    page.justify = Justify::Center;
    page.align = Align::Center;
    empty_ = &page.emplace<Label>();
    empty_->semanticId = "emptyState";
    empty_->wordWrap = true;
    setupFooter(column);
    setupMenus(bar);
    refresh();
}

void Window::setupFooter(FlexBox &column) {
    auto &footer = column.emplace<FlexBox>(Direction::Row, 8);
    footer.align = Align::Center;
    footer.flexShrink = 0;
    status_ = &footer.emplace<Label>();
    status_->semanticId = "importStatus";
    status_->wordWrap = true;
    status_->flexGrow = 1;
    retry_ = &footer.emplace<Button>("Retry");
    retry_->visible = false;
    retry_->semanticId = "retryButton";
    retry_->flexShrink = 0;
    retry_->keep(retry_->clicked.connect([this] {
        auto retry = retryAction_;
        if (retry)
            retry();
    }));
    remove_ = &footer.emplace<Button>("Delete all…");
    remove_->semanticId = "deleteAllButton";
    remove_->flexShrink = 0;
    remove_->keep(remove_->clicked.connect([this] { deleteAll(); }));
}

void Window::refresh() {
    refreshControls();
    const auto total = model_.rowCount(), visible = model_.visibleCount();
    count_->accessibleName =
        (visible == total ? "" : std::to_string(visible) + " of ") + std::to_string(total);
    import_->accessibleName = total ? "Replace…" : "Import…";
    empty_->accessibleName =
        total ? "No matching accounts"
              : "Import an authenticator export\n\nYour phone remains the source of truth.";
    stack_->active = visible ? 0 : 1;
    window_->requestFrame();
}

void Window::refreshControls() {
    const bool idle = !busy_ && !picking_;
    import_->states.enabled = idle && ready_;
    remove_->states.enabled = idle && (!ready_ || model_.rowCount() > 0);
    retry_->states.enabled = idle;
    themeButton_->states.enabled = !picking_;
    actions_.setEnabled("help.about", idle);
    actions_.setEnabled("file.import", import_->states.enabled);
    actions_.setEnabled("file.deleteAll", remove_->states.enabled);
    search_->states.enabled = list_->states.enabled = ready_ && (!busy_ || savingOrder_);
    list_->setReorderingEnabled(idle);
}

void Window::setStatus(std::string message) {
    status_->accessibleName = std::move(message);
    window_->requestFrame();
}

static TaskResult runTask(const std::function<TaskResult()> &work) {
    TaskResult result;
    try {
        return work();
    } catch (const Error &e) {
        result.error = e.message();
        result.kind = e.kind();
    } catch (...) {
        result.error = "The operation failed. Retry or reopen Aeris.";
    }
    return result;
}

void Window::start(Work work, Completion done, std::string message) {
    if (busy_ || picking_)
        return;
    busy_ = true;
    clearRetry();
    setStatus(std::move(message));
    refresh();
    // One worker serializes the picker, import and vault operations. submitTo posts to the UI loop.
    (void)worker_->submitTo(
        loop_, WeakRef<Window>(*this), [work = std::move(work)] { return runTask(work); },
        [done = std::move(done)](Window &w, TaskResult result) {
            w.busy_ = w.savingOrder_ = false;
            w.refresh();
            done(std::move(result));
            if (w.closePending_)
                w.close();
        });
}

void Window::clearRetry() {
    retryAction_ = {};
    retry_->visible = false;
}

void Window::showError(std::string message, std::function<void()> retry) {
    retryAction_ = std::move(retry);
    setStatus(std::move(message));
    retry_->visible = bool(retryAction_);
    operationFailed.emit();
}

void Window::load() {
    if (busy_ || picking_ || !factory_)
        return;
    ready_ = false;
    start(
        [factory = factory_] {
            TaskResult result;
            result.vault = factory()->load();
            return result;
        },
        [this](TaskResult r) { finish(std::move(r)); }, "Opening encrypted collection…");
}

void Window::finish(TaskResult result) {
    if (!result.error.empty())
        return showError(std::move(result.error), [this] { load(); });
    apply(std::move(result.vault));
}

void Window::apply(VaultResult result) {
    clipboard_.clear();
    list_->clearFeedback();
    setSearchText("");
    model_.replace(std::move(result.entries));
    ready_ = true;
    list_->setCurrentRow(0);
    list_->scrollTo(0);
    refresh();
    if (result.warning.empty()) {
        clearRetry();
        setStatus(model_.rowCount() ? "Click to copy · Drag to reorder." : "Ready to import.");
    } else {
        showError(std::move(result.warning), [this] { load(); });
    }
    collectionReady.emit();
}

void Window::copyCurrent() {
    if (!ready_ || (busy_ && !savingOrder_))
        return;
    const int row = list_->currentRow();
    auto entry = model_.entry(model_.sourceRow(row));
    if (!entry)
        return;
    try {
        clipboard_.copy(*entry);
        list_->animateCopy(row);
        setStatus(savingOrder_ ? "Saving account order… · Copied"
                               : "Copied · clipboard clears in 30 seconds.");
    } catch (const Error &e) {
        showError(e.message());
    }
}

static bool networkPath(std::string_view path) {
    return path.starts_with("//") || path.starts_with("\\\\");
}

static bool plainPath(std::string_view text) {
    const auto colon = text.find(':');
    if (colon == std::string::npos || text.find_first_of("/\\") < colon)
        return true;
#ifdef _WIN32
    if (colon == 1 && text.size() > 2 && (text[2] == '/' || text[2] == '\\'))
        return true;
#endif
    return false;
}

static bool localPath(std::string &text) {
    if (text.empty() || text.find('\0') != std::string::npos || networkPath(text))
        return false;
    if (plainPath(text))
        return true;
    auto url = nuski::core::Url::parse(text);
    if (!url || (!url->host.empty() && !utf8::equalsIgnoreCaseAscii(url->host, "localhost")))
        return false;
    auto path = url->toLocalPath();
    if (!path)
        return false;
    auto utf = path->u8string();
    text.assign(utf.begin(), utf.end());
    return !networkPath(text);
}

void Window::dropFiles(Paths paths) {
    if (!factory_ || busy_ || !ready_ || picking_ || root_.top() || paths.empty())
        return;
    for (auto &path : paths) {
        if (!localPath(path))
            return showError("Drop local export files only.");
    }
    parse(std::move(paths));
}

void Window::parse(Paths paths, ImportOptions options) {
    start(
        [paths, options] {
            TaskResult result;
            result.imported = Importer::readPaths(paths, options);
            return result;
        },
        [this, paths, options](TaskResult result) { parsed(std::move(result), paths, options); },
        "Reading and validating export…");
}

void Window::parsed(TaskResult result, Paths paths, ImportOptions options) {
    if (closePending_ || isClosed())
        return;
    dismissMenus();
    if (result.error.empty())
        return confirm(std::move(result.imported));
    if (result.kind == ErrorKind::Ambiguous)
        return backupFormat(result.error, std::move(paths), std::move(options));
    if (result.kind == ErrorKind::PasswordRequired)
        return password(std::move(paths), std::move(options));
    showError(std::move(result.error), [this, paths = std::move(paths)] { parse(paths); });
}

void Window::replace(Entries entries) {
    start(
        [factory = factory_, entries = std::move(entries)] {
            TaskResult result;
            result.vault = factory()->replace(entries);
            return result;
        },
        [this](TaskResult r) { finish(std::move(r)); }, "Saving encrypted collection…");
}

void Window::finishDeletion() {
    clipboard_.clear();
    model_.replace({});
    ready_ = false;
    start(
        [factory = factory_] {
            factory()->clear();
            return TaskResult{};
        },
        [this](TaskResult result) {
            if (!result.error.empty())
                return showError(result.error + " Deletion is incomplete. Retry to finish.",
                                 [this] { finishDeletion(); });
            finish(std::move(result));
        },
        "Deleting imported data and credentials…");
}
} // namespace aeris
