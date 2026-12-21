#include "account_view.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace aeris {
using namespace nuski::ui;
using nuski::WeakRef;

AccountView::AccountView(AccountModel &model) : model_(model) {
    semanticId = "accounts";
    accessibleName = "Accounts";
    role = SemanticRole::List;
    sensitiveData = true;
    states.focusable = true;
    focusVisual = FocusVisual::Custom;
    overlayScrollbar = true;
    flexGrow = 1;
    keep(model_.changed.connect([this] { modelChanged(); }));
}

AccountView::~AccountView() {
    detachLifetime();
    cancelDrag();
    clearFeedback();
}

void AccountView::requestFrame() {
    if (auto ctx = contextPtr(); ctx && ctx->window)
        ctx->window->requestFrame();
}

void AccountView::modelChanged() {
    onCancel();
    if (copiedId_ && model_.visibleRowForId(copiedId_) < 0)
        clearFeedback();
    arrange(bounds);
    requestFrame();
    if (selectedId_)
        setCurrentRow(model_.visibleRowForId(selectedId_));
}

void AccountView::setCurrentRow(int row) {
    if (row < 0 || row >= model_.visibleCount())
        row = -1;
    auto id = model_.entryId(model_.sourceRow(row));
    if (current_ == row && selectedId_ == id)
        return;
    current_ = row;
    selectedId_ = id;
    requestFrame();
    selectionChanged.emit(row);
}

void AccountView::setAccountLayout(AccountLayout layout) {
    onCancel();
    clearFeedback();
    layout_ = layout;
    arrange(bounds);
    scrollToRow(current_);
    requestFrame();
}

void AccountView::setReorderingEnabled(bool enabled) {
    reordering_ = enabled;
    if (!enabled)
        cancelDrag();
}

static void cancelTimer(WeakRef<UiContext> context, nuski::EventLoop::TimerId &timer) {
    if (timer) {
        context.invoke([id = std::exchange(timer, 0)](UiContext &ctx) {
            if (ctx.loop)
                ctx.loop->cancelTimer(id);
        });
    }
}

void AccountView::clearFeedback() {
    cancelTimer(feedbackContext_, feedbackTimer_);
    animation_.invoke([this](Animator &anim) { anim.cancel(nodeId()); });
    animation_ = {};
    copiedId_ = 0;
    progress_ = 0;
    requestFrame();
}

void AccountView::animateCopy(int row) {
    constexpr int duration = 1100;
    clearFeedback();
    const auto id = model_.entryId(model_.sourceRow(row));
    auto *ctx = contextPtr();
    if (!ctx || !id)
        return;
    if (ctx->reducedMotion && ctx->loop) {
        copiedId_ = id;
        progress_ = 1.f;
        feedbackContext_ = WeakRef<UiContext>(*ctx);
        feedbackTimer_ = ctx->loop->addTimer(duration, false, [self = WeakRef<AccountView>(*this), id] {
            self.invoke([id](AccountView &view) {
                view.feedbackTimer_ = 0;
                if (view.copiedId_ == id)
                    view.clearFeedback();
            });
        });
        requestFrame();
        return;
    }
    auto *anim = ctx->animator();
    if (!anim)
        return;
    animation_ = WeakRef<Animator>(*anim);
    copiedId_ = id;
    anim->tween(
        WeakRef<Widget>(*this), nodeId(), 0, 1, duration, Easing::Linear,
        [this](float p) {
            progress_ = p;
            requestFrame();
        },
        [this] {
            copiedId_ = 0;
            requestFrame();
        });
}

void AccountView::updateLineHeight() {
    if (auto *ctx = contextPtr()) {
        const auto m = ctx->font().metrics();
        lineHeight_ =
            m.units_per_em ? std::ceil(14.f * (m.ascent - m.descent + m.line_gap) / m.units_per_em) : 18.f;
    }
}

SizeF AccountView::measure(float width, float height) {
    updateLineHeight();
    return ScrollArea::measure(width, height);
}

void AccountView::arrange(RectF box) {
    updateLineHeight();
    ScrollArea::arrange(box);
}

int AccountView::columnCount(float width) const {
    if (layout_ != AccountLayout::Cards || !std::isfinite(width))
        return 1;
    return std::max(1, int((width - gutter) / 270));
}
int AccountView::columns() const {
    return columnCount(bounds.width);
}

float AccountView::rowHeight() const {
    if (layout_ == AccountLayout::Cards)
        return std::max(144.f, 2 * lineHeight_ + 104);
    return std::max(layout_ == AccountLayout::Compact ? 54.f : 74.f, 2 * lineHeight_ + 18);
}

float AccountView::contentHeight(float width, float) {
    const int cols = columnCount(width);
    return ((model_.visibleCount() + cols - 1) / cols) * rowHeight();
}

RectF AccountView::rowRect(int row) const {
    if (row < 0 || row >= model_.visibleCount())
        return {};
    const int cols = columns();
    const float w = std::max(1.f, bounds.width - gutter) / cols;
    const float h = rowHeight();
    return {bounds.x + (row % cols) * w, bounds.y + (row / cols) * h - offset(), w, h};
}

void AccountView::scrollToRow(int row) {
    if (bounds.empty())
        return;
    auto r = rowRect(row);
    if (r.empty())
        return;
    if (r.y < bounds.y)
        scrollTo(offset() + r.y - bounds.y);
    else if (r.bottom() > bounds.bottom())
        scrollTo(offset() + r.bottom() - bounds.bottom());
    requestFrame();
}

int AccountView::indexAt(float x, float y) const {
    if (!contains(bounds, x, y) || x >= bounds.right() - gutter)
        return -1;
    const int cols = columns();
    const int col = std::min(cols - 1, int((x - bounds.x) * cols / (bounds.width - gutter)));
    const int row = int((y - bounds.y + offset()) / rowHeight()) * cols + col;
    return row < model_.visibleCount() ? row : -1;
}

int AccountView::insertionAt(float x, float y) const {
    if (!contains(bounds, x, y))
        return -1;
    int row = indexAt(std::min(x, bounds.right() - gutter - .01f), y);
    if (row < 0)
        return model_.visibleCount();
    auto r = rowRect(row);
    bool after = layout_ == AccountLayout::Cards ? x >= r.x + r.width / 2 : y >= r.y + r.height / 2;
    return row + int(after);
}

void AccountView::cancelDrag() {
    cancelTimer(timerContext_, timer_);
    pressed_ = insertion_ = -1;
    dragging_ = false;
    requestFrame();
}

void AccountView::onCancel() {
    ScrollArea::onCancel();
    hover_ = -1;
    cancelDrag();
}

void AccountView::onFocus(bool focused) {
    if (focused)
        requestFrame();
    else
        onCancel();
}

void AccountView::scheduleScroll(UiContext &ctx) {
    if (!ctx.loop)
        return;
    timerContext_ = WeakRef<UiContext>(ctx);
    // One-shot callbacks cannot leave a repeating timer behind if the context disappears.
    timer_ = ctx.loop->addTimer(40, false, [self = WeakRef<AccountView>(*this)] {
        self.invoke([](AccountView &view) { view.scrollDrag(); });
    });
}

void AccountView::scrollDrag() {
    timer_ = 0;
    if (!dragging_ || !interactive()) {
        cancelDrag();
        return;
    }
    float step = 0;
    if (pointer_.y < bounds.y + 28)
        step = -16;
    else if (pointer_.y >= bounds.bottom() - 28)
        step = 16;
    if (scrollTo(offset() + step)) {
        insertion_ = insertionAt(pointer_.x, pointer_.y);
        requestFrame();
    }
    timerContext_.invoke([this](UiContext &ctx) { scheduleScroll(ctx); });
}

void AccountView::startDrag(UiContext &ctx) {
    clearFeedback();
    dragging_ = true;
    scheduleScroll(ctx);
}

bool AccountView::onMove(const PointerMoveEvent &e, UiContext &ctx) {
    if (tracking_)
        return ScrollArea::onMove(e, ctx);
    auto old = std::exchange(hover_, indexAt(e.x, e.y));
    if (pressed_ < 0)
        return old != hover_;
    pointer_ = {e.x, e.y};
    if (!dragging_ && std::hypot(e.x - start_.x, e.y - start_.y) >= 8) {
        if (!reordering_) {
            cancelDrag();
            return true;
        }
        startDrag(ctx);
    }
    if (dragging_)
        insertion_ = insertionAt(e.x, e.y);
    return true;
}

void AccountView::release(float x, float y) {
    const int src = pressed_, dest = insertionAt(x, y);
    const bool dragged = dragging_;
    cancelDrag();
    if (src < 0 || dest < 0)
        return;
    if (dragged) {
        if (model_.mapVisibleReorder(src, dest))
            moveRequested.emit(src, dest);
    } else if (indexAt(x, y) == src && std::hypot(x - start_.x, y - start_.y) < 8) {
        activated.emit(src);
    }
}

bool AccountView::onPointer(const PointerButtonEvent &e, UiContext &ctx) {
    if (ScrollArea::onPointer(e, ctx))
        return true;
    if (e.button != MouseButton::Left)
        return false;
    if (!e.pressed) {
        if (pressed_ < 0)
            return false;
        release(e.x, e.y);
        return true;
    }
    cancelDrag();
    pressed_ = indexAt(e.x, e.y);
    if (pressed_ < 0)
        return false;
    start_ = {e.x, e.y};
    setCurrentRow(pressed_);
    return true;
}

static std::optional<int> navigation(Key key, int row, int cols, int count) {
    switch (key) {
    case Key::Home:
        return 0;
    case Key::End:
        return count - 1;
    case Key::Left:
        return row - 1;
    case Key::Right:
        return row + 1;
    case Key::Up:
        return row - cols;
    case Key::Down:
        return row < 0 ? 0 : row + cols;
    case Key::PageUp:
    case Key::PageDown:
        // Leave page scrolling to ScrollArea.
        return -1;
    default:
        return {};
    }
}

bool AccountView::onKey(const KeyEvent &e, UiContext &ctx) {
    if (!e.pressed || e.mods)
        return false;
    if (pressed_ >= 0) {
        if (e.key != Key::Escape)
            return false;
        onCancel();
        return true;
    }
    // Nuski maps both Enter keys to Return.
    if (e.key == Key::Return && current_ >= 0) {
        activated.emit(current_);
        return true;
    }
    const auto next = navigation(e.key, current_, columns(), model_.visibleCount());
    if (!next)
        return false;
    ctx.setFocusVisible(true);
    if (*next < 0 || *next >= model_.visibleCount())
        return ScrollArea::onKey(e, ctx);
    scrollToRow(*next);
    setCurrentRow(*next);
    return true;
}

nuski::window::CursorShape AccountView::cursorShape() const {
    using nuski::window::CursorShape;
    if (dragging_)
        return CursorShape::Grabbing;
    return hover_ >= 0 ? CursorShape::Pointer : CursorShape::Default;
}
} // namespace aeris
