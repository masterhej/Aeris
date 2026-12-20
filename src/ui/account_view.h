#pragma once
#include "accounts.h"
#include <nuski/ui/scroll_area.h>

namespace aeris {
class AccountView final : public nuski::ui::ScrollArea {
  public:
    explicit AccountView(AccountModel &model);
    ~AccountView() override;
    AccountLayout accountLayout() const {
        return layout_;
    }
    void setAccountLayout(AccountLayout layout);
    void setReorderingEnabled(bool enabled);
    void animateCopy(int visibleRow);
    void clearFeedback();
    bool copyFeedbackActive() const {
        return copiedId_ != 0;
    }
    int currentRow() const {
        return current_;
    }
    void setCurrentRow(int visibleRow);
    void scrollToRow(int visibleRow);
    int columns() const;
    float rowHeight() const;
    nuski::gfx::RectF rowRect(int visibleRow) const;
    int indexAt(float x, float y) const;

    // Signal rows are visible indices. The second move argument is a visible gap.
    nuski::Signal<int> activated, selectionChanged;
    nuski::Signal<int, int> moveRequested;

    nuski::gfx::SizeF measure(float width, float height) override;
    void arrange(nuski::gfx::RectF) override;
    void paint(nuski::gfx::Painter &, nuski::ui::UiContext &) override;
    bool onPointer(const nuski::window::PointerButtonEvent &, nuski::ui::UiContext &) override;
    bool onMove(const nuski::window::PointerMoveEvent &, nuski::ui::UiContext &) override;
    bool onKey(const nuski::window::KeyEvent &, nuski::ui::UiContext &) override;
    void onCancel() override;
    void onFocus(bool focused) override;
    nuski::window::CursorShape cursorShape() const override;

  private:
    AccountModel &model_;
    AccountLayout layout_ = AccountLayout::List;
    float lineHeight_ = 18;
    int current_ = -1, hover_ = -1, pressed_ = -1, insertion_ = -1;
    std::uint64_t selectedId_ = 0, copiedId_ = 0;
    float progress_ = 0;
    bool reordering_ = true, dragging_ = false;
    nuski::gfx::Vec2 start_, pointer_;
    nuski::EventLoop::TimerId timer_{};
    nuski::WeakRef<nuski::ui::UiContext> timerContext_;
    nuski::WeakRef<nuski::ui::Animator> animation_;
    nuski::EventLoop::TimerId feedbackTimer_{};
    nuski::WeakRef<nuski::ui::UiContext> feedbackContext_;

    void updateLineHeight();
    float contentHeight(float width, float height) override;
    int columnCount(float width) const;
    void modelChanged();
    void requestFrame();
    void cancelDrag();
    void startDrag(nuski::ui::UiContext &);
    void release(float x, float y);
    void scrollDrag();
    void scheduleScroll(nuski::ui::UiContext &);
    int insertionAt(float x, float y) const;
    void paintInsertion(nuski::gfx::Painter &, nuski::ui::UiContext &) const;
    void paintRow(nuski::gfx::Painter &, nuski::ui::UiContext &, int visibleRow) const;
};
} // namespace aeris
