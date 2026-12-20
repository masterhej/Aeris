#include "accounts.h"
#include "brands.h"
#include "core/error.h"
#include "core/utf8.h"
#include <algorithm>
#include <nuski/core/unicode_norm.h>

namespace aeris {
AccountModel::AccountModel(OtpEngine::Clock clock) : engine_(std::move(clock)) {}

void AccountModel::replace(Entries entries) {
    std::vector<Row> rows;
    rows.reserve(entries.size());
    for (const auto &entry : entries) {
        require(entry != nullptr, "Missing account.");
        require(nextId_ != 0, "Account ID space exhausted.");
        auto badge = accountIdentity(entry->issuer, entry->account);
        badge.brand = brandIdentifier(entry->issuer, entry->type == TokenType::Steam);
        rows.push_back(
            {nextId_++, std::move(badge), nuski::core::caseFold(entry->issuer + " " + entry->account)});
    }
    visibleToSource_.reserve(entries.size());
    entries_ = std::move(entries);
    rows_ = std::move(rows);
    refilter();
}

int AccountModel::rowCount() const {
    return static_cast<int>(entries_.size());
}
EntryPtr AccountModel::entry(int row) const {
    return row >= 0 && row < rowCount() ? entries_[row] : nullptr;
}
const AccountIdentity &AccountModel::identity(int row) const {
    return rows_.at(row).identity;
}
std::uint64_t AccountModel::entryId(int row) const {
    return row >= 0 && row < rowCount() ? rows_[row].id : 0;
}
Code AccountModel::code(int row) const {
    return engine_.current(*entries_.at(row));
}

void AccountModel::setFilter(std::string_view text) {
    if (!utf8::isValid(text))
        return;
    auto folded = nuski::core::caseFold(text);
    if (folded == filter_)
        return;
    filter_ = std::move(folded);
    refilter();
}

void AccountModel::refilter() {
    visibleToSource_.clear();
    for (int i = 0; i < rowCount(); ++i)
        if (rows_[i].folded.find(filter_) != std::string::npos)
            visibleToSource_.push_back(i);
    changed.emit();
}

int AccountModel::visibleCount() const {
    return static_cast<int>(visibleToSource_.size());
}

int AccountModel::sourceRow(int visible) const {
    return visible >= 0 && visible < visibleCount() ? visibleToSource_[visible] : -1;
}

int AccountModel::visibleRow(int source) const {
    auto it = std::lower_bound(visibleToSource_.begin(), visibleToSource_.end(), source);
    return it != visibleToSource_.end() && *it == source ? int(it - visibleToSource_.begin()) : -1;
}

int AccountModel::visibleRowForId(std::uint64_t id) const {
    for (int i = 0; i < visibleCount(); ++i)
        if (entryId(sourceRow(i)) == id)
            return i;
    return -1;
}

std::optional<AccountMove> AccountModel::mapVisibleReorder(int s, int d) const {
    if (s < 0 || s >= visibleCount() || d < 0 || d > visibleCount())
        return {};
    // Adjacent visible gaps can have hidden accounts between them.
    if (d == s || d == s + 1)
        return {};
    const int source = sourceRow(s);
    const int gap = d == visibleCount() ? visibleToSource_.back() + 1 : sourceRow(d);
    return AccountMove{source, gap - int(gap > source)};
}

bool AccountModel::canMove(int source, int target) const {
    return source >= 0 && source < rowCount() && target >= 0 && target < rowCount() && source != target;
}

static void moveItem(auto &items, int from, int to) {
    auto first = items.begin();
    if (from < to)
        std::rotate(first + from, first + from + 1, first + to + 1);
    else
        std::rotate(first + to, first + from, first + from + 1);
}

Entries AccountModel::reordered(int source, int target) const {
    if (!canMove(source, target))
        return {};
    auto result = entries_;
    moveItem(result, source, target);
    return result;
}

bool AccountModel::moveRow(int source, int target) {
    if (!canMove(source, target))
        return false;
    moveItem(entries_, source, target);
    moveItem(rows_, source, target);
    refilter();
    return true;
}
} // namespace aeris
