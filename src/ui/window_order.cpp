#include "window.h"

namespace aeris {
void Window::reorder(int source, int gap) {
    if (busy_ || picking_ || !ready_ || !factory_)
        return;
    auto move = model_.mapVisibleReorder(source, gap);
    if (!move)
        return;
    auto entries = model_.reordered(move->source, move->target);
    savingOrder_ = true;
    start(
        [factory = factory_, entries = std::move(entries)] {
            TaskResult result;
            result.vault = factory()->replace(entries);
            return result;
        },
        [this, move = *move](TaskResult result) { finishReorder(std::move(result), move); },
        "Saving account order…");
}

void Window::finishReorder(TaskResult result, AccountMove move) {
    ctx_.focus(list_);
    if (!result.error.empty()) {
        showError("Could not save account order. " + result.error, [this] { load(); });
        return;
    }
    model_.moveRow(move.source, move.target);
    const int row = model_.visibleRow(move.target);
    list_->setCurrentRow(row);
    list_->scrollToRow(row);
    setStatus("Order saved · Drag to reorder.");
    if (result.vault.warning.empty())
        clearRetry();
    else
        showError(result.vault.warning, [this] { load(); });
    orderSaved.emit();
}
} // namespace aeris
