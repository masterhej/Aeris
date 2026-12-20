#pragma once
#include "core/entry.h"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aeris {

class CredentialStore {
  public:
    virtual ~CredentialStore() = default;
    virtual SecretPtr read(std::string_view id) = 0;
    virtual void write(std::string_view id, ByteView key) = 0;
    virtual void remove(std::string_view id) = 0;
};

class SystemCredentials final : public CredentialStore {
  public:
    SecretPtr read(std::string_view id) override;
    void write(std::string_view id, ByteView key) override;
    void remove(std::string_view id) override;
};

class SnapshotFiles {
  public:
    virtual ~SnapshotFiles() = default;
    virtual Bytes read(std::string_view name) = 0;
    virtual void write(std::string_view name, ByteView data) = 0;
    virtual void remove(std::string_view name) = 0;
};

class DiskFiles final : public SnapshotFiles {
  public:
    explicit DiskFiles(std::filesystem::path directory);
    Bytes read(std::string_view name) override;
    void write(std::string_view name, ByteView data) override;
    void remove(std::string_view name) override;

  private:
    std::filesystem::path directory_;
};

struct VaultResult {
    Entries entries;
    std::string warning;
};

class VaultStore final {
  public:
    VaultStore(std::shared_ptr<CredentialStore> credentials, std::shared_ptr<SnapshotFiles> files);
    VaultResult load();
    VaultResult replace(const Entries &entries);
    void clear();

  private:
    std::shared_ptr<CredentialStore> credentials_;
    std::shared_ptr<SnapshotFiles> files_;
    void recover();
    std::string activeId();
    void journal(std::string_view oldId, std::string_view newId, bool deleting = false);
    void retire(const std::vector<std::string> &ids, std::string_view keep);
};

} // namespace aeris
