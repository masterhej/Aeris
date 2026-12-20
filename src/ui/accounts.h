#pragma once
#include "core/otp.h"
#include "identity.h"
#include <nuski/core/signal.h>
#include <optional>

namespace aeris {
enum class AccountLayout { List, Compact, Cards };

struct AccountMove {
    int source, target; // Both are source-model rows. Target is the final row after removal.
    bool operator==(const AccountMove &) const = default;
};

class AccountModel final {
  public:
    explicit AccountModel(OtpEngine::Clock clock = {});
    void replace(Entries entries);
    int rowCount() const;
    EntryPtr entry(int row) const;
    const AccountIdentity &identity(int row) const;
    std::uint64_t entryId(int row) const;
    Code code(int row) const;
    void setFilter(std::string_view text);
    int visibleCount() const;
    int sourceRow(int visibleRow) const;
    int visibleRow(int sourceRow) const;
    int visibleRowForId(std::uint64_t id) const;
    std::optional<AccountMove> mapVisibleReorder(int visSrc, int visDest) const;
    Entries reordered(int source, int target) const;
    bool moveRow(int source, int target);
    nuski::Signal<> changed;

  private:
    struct Row {
        std::uint64_t id;
        AccountIdentity identity;
        std::string folded;
    };
    Entries entries_;
    std::vector<Row> rows_;
    std::vector<int> visibleToSource_;
    std::string filter_;
    OtpEngine engine_;
    std::uint64_t nextId_ = 1;
    void refilter();
    bool canMove(int source, int target) const;
};
} // namespace aeris
