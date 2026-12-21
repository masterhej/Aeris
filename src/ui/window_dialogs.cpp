#include "window.h"
#include "aeris_assets.h"
#include <algorithm>
#include <nuski/desktop/open_external.h>
#include <nuski/ui/desktop_controls.h>
#include <nuski/ui/overlays.h>
#include <nuski/ui/rich_controls.h>

namespace aeris {
using namespace nuski::ui;
using nuski::WeakRef;
namespace {
class FramedDialog final : public ModalDialog {
    SizeF target_;

  public:
    FramedDialog(std::string title, SizeF target) : ModalDialog(std::move(title)), target_(target) {}

    SizeF measure(float width, float height) override {
        // The root overlay passes the window's logical dimensions on each resize.
        constexpr float margin = 24;
        preferred = {std::min(target_.width, std::max(1.f, width - 2 * margin)),
                     std::min(target_.height, std::max(1.f, height - 2 * margin))};
        if (target_.height > 0) {
            const bool compact = preferred.height < 360;
            body.insets.top = body.insets.bottom = compact ? 6 : 16;
            body.gap = compact ? 6 : 8;
            buttonBar.insets.top = compact ? 8 : 12;
            buttonBar.insets.bottom = compact ? 8 : 14;
        }
        return ModalDialog::measure(width, height);
    }
};

Button &buttons(ModalDialog &dialog, std::string caption, std::string id = {}) {
    auto &cancel = dialog.buttonBar.emplace<Button>("Cancel", ButtonVariant::Ghost);
    cancel.semanticId = dialog.semanticId + "/cancel";
    cancel.keep(cancel.clicked.connect([&dialog] { dialog.reject(); }));
    auto &ok = dialog.buttonBar.emplace<Button>(std::move(caption), ButtonVariant::Primary);
    ok.semanticId = id.empty() ? dialog.semanticId + "/ok" : std::move(id);
    ok.keep(ok.clicked.connect([&dialog] { dialog.accept(); }));
    return cancel;
}

void document(Widget &parent, std::string id, std::string text, std::string name) {
    auto &edit = parent.emplace<TextEdit>(std::move(text));
    edit.semanticId = std::move(id);
    edit.accessibleName = std::move(name);
    edit.readOnly = edit.wordWrap = true;
    edit.flexGrow = 1;
    edit.preferred.height = edit.minSize.height = 54;
}

class PasswordInput final : public LineEdit {
    std::size_t peakSize_ = 0;

  public:
    PasswordInput() {
        passwordMode = sensitiveData = true;
        semanticId = "exportPasswordInput";
        accessibleName = "Export password";
        keep(changed.connect([this](const std::string &text) {
            peakSize_ = std::max(peakSize_, text.size());
        }));
    }
    void erase() {
        const auto size = std::max(value.size(), peakSize_);
        wipe(value);
        // Include bytes left in the gap when the password was shortened.
        setText(std::string(size, ' '));
        setText({});
        peakSize_ = 0;
    }
    ~PasswordInput() override {
        wipe(value);
    }
};

std::string exclusions(const ImportResult &result) {
    std::string text = "The following entries will be EXCLUDED:\n";
    for (const auto &entry : result.unsupported)
        text += "\n" + entry.label + " — " + entry.reason;
    return text;
}

TextSpan link(std::string label, const char *url) {
    TextSpan span;
    span.text = std::move(label);
    span.underline = true;
    span.onClick = [url] {
        nuski::desktop::openExternal(url);
    };
    return span;
}

TextSpan separator() {
    TextSpan span;
    span.text = "  ·  ";
    return span;
}

std::string aboutLicenseText() {
    return "Aeris is free software licensed under the GNU General Public License v3.0 only "
           "(GPL-3.0-only). You may redistribute and/or modify it under the terms of the GPL, "
           "version 3 only.\n\n"
           "This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; "
           "without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.\n\n"
           "Full license: LICENSE or https://www.gnu.org/licenses/gpl-3.0.html";
}

std::string aboutDependenciesText() {
    return "Runtime dependencies:\n"
           "• Nuski — GPL-3.0-only OR LicenseRef-Nuski-Commercial (Unicode-3.0)\n"
           "• OpenSSL 3 — Apache-2.0\n"
           "• libsodium — ISC\n"
           "• libzip — BSD-3-Clause\n"
           "• ZXing-C++ — Apache-2.0\n\n"
           "Logos: selfh.st/icons (CC-BY-4.0) and 2FA Directory / vendor marks.\n"
           "Full notices and SBOMs: licenses/ and THIRD_PARTY_NOTICES.md.";
}

void aboutHeader(FlexBox &body) {
    auto &row = body.emplace<FlexBox>(Direction::Row, 16);
    row.align = Align::Center;
    row.flexShrink = 0;
    auto &image = row.emplace<ImageView>("Aeris");
    image.preferred = {96, 96};
    if (auto icon = nuski::gfx::decodePng(assets::appIconPng()))
        image.setImage("aeris", std::move(*icon));
    auto &info = row.emplace<FlexBox>(Direction::Column, 2);
    info.flexGrow = 1;
    info.emplace<Label>("Aeris " AERIS_VERSION, 20.f);
    info.emplace<Label>("CYBER FRACTURE\n© 2026 Aleksandr Oreshkin").wordWrap = true;
    info.emplace<RichText>(
        std::vector<TextSpan>{link("Website", "https://cyberfracture.com"), separator(),
                              link("Source", "https://github.com/masterhej/Aeris"), separator(),
                              link("Releases", "https://github.com/masterhej/Aeris/releases")});
}
} // namespace

void Window::pick() {
    if (!factory_ || !import_->states.enabled || root_.top())
        return;
    nuski::window::FileDialogOptions options;
    options.title = "Import authenticator export";
    options.multiple = true;
    options.filters = {{"Authenticator exports",
                        {"json", "2fas", "txt", "csv", "zip", "aes", "bin", "png", "jpg", "jpeg"}},
                       {"All files", {"*"}}};
    picking_ = true;
    refresh();
    WeakRef<Window> self(*this);
    if (picker_) {
        picker_(options, [self, poster = loop_.poster()](Paths paths) {
            poster.post(self,
                        [paths = std::move(paths)](Window &w) mutable { w.picked(std::move(paths)); });
        });
        return;
    }
    (void)nuski::window::openFileDialogAsync(*worker_, loop_, self, std::move(options), &Window::picked);
}

void Window::picked(Paths paths) {
    picking_ = false;
    if (closePending_)
        return window_->close();
    if (isClosed())
        return;
    dismissMenus();
    refresh();
    dropFiles(std::move(paths));
}

void Window::dismissMenus() {
    while (dynamic_cast<PopupMenu *>(root_.top()))
        root_.close(ctx_);
}

void Window::cancelImport() {
    clearRetry();
    setStatus("Import cancelled. Existing accounts kept.");
}

void Window::backupFormat(std::string message, Paths paths, ImportOptions options) {
    auto dialog = std::make_unique<ModalDialog>("Backup format");
    dialog->semanticId = "backupFormatDialog";
    dialog->body.emplace<Label>(std::move(message)).wordWrap = true;
    auto &current = dialog->body.emplace<RadioButton>("andOTP current (PBKDF2)", "format", true);
    current.semanticId = "backupFormatDialog/current";
    dialog->initialFocus = WeakRef<Widget>(current);
    auto &legacy = dialog->body.emplace<RadioButton>("andOTP legacy (SHA-256)", "format");
    legacy.semanticId = "backupFormatDialog/legacy";
    buttons(*dialog, "OK");
    dialog->keep(
        dialog->finished.connect([this, &current, paths = std::move(paths), options](bool ok) mutable {
            if (!ok)
                return cancelImport();
            options.hint = current.states.checked ? FormatHint::AndOtpCurrent : FormatHint::AndOtpLegacy;
            parse(std::move(paths), std::move(options));
        }));
    root_.push(std::move(dialog), ctx_);
    window_->requestFrame();
}

void Window::password(Paths paths, ImportOptions options) {
    auto dialog = std::make_unique<ModalDialog>("Export password");
    dialog->semanticId = "exportPasswordDialog";
    dialog->body.emplace<Label>("Password for this export:");
    auto &input = dialog->body.emplace<PasswordInput>();
    dialog->initialFocus = WeakRef<Widget>(input);
    input.keep(input.enterPressed.connect([d = dialog.get()] { d->accept(); }));
    input.keep(input.escapePressed.connect([d = dialog.get()] { d->reject(); }));
    buttons(*dialog, "OK");
    dialog->keep(
        dialog->finished.connect([this, &input, paths = std::move(paths), options](bool ok) mutable {
            if (ok)
                options.password = secret(toBytes(input.text()));
            input.erase();
            if (isClosed())
                return;
            if (ok)
                parse(std::move(paths), std::move(options));
            else
                cancelImport();
        }));
    root_.push(std::move(dialog), ctx_);
    window_->requestFrame();
}

void Window::confirm(ImportResult result) {
    const SizeF target{520, result.unsupported.empty() ? 0.f : 390.f};
    auto dialog = std::make_unique<FramedDialog>("Replace collection", target);
    dialog->semanticId = "replacementReview";
    dialog->body
        .emplace<Label>(result.source + ": " + std::to_string(result.entries.size()) +
                        " supported accounts.\n\nReplace all " + std::to_string(model_.rowCount()) +
                        " existing accounts?")
        .wordWrap = true;
    std::string caption = "Replace";
    if (!result.unsupported.empty()) {
        document(dialog->body, "replacementExclusions", exclusions(result), "Excluded entries");
        caption += ", excluding " + std::to_string(result.unsupported.size());
    }
    auto &cancel = buttons(*dialog, caption, "confirmReplacement");
    dialog->initialFocus = WeakRef<Widget>(cancel);
    dialog->keep(dialog->finished.connect([this, entries = std::move(result.entries)](bool ok) mutable {
        if (ok)
            return replace(std::move(entries));
        cancelImport();
    }));
    root_.push(std::move(dialog), ctx_);
    window_->requestFrame();
}

void Window::deleteAll() {
    if (!factory_ || !remove_->states.enabled || root_.top())
        return;
    auto dialog = std::make_unique<ModalDialog>("Delete all accounts");
    dialog->semanticId = "deleteAllDialog";
    dialog->body
        .emplace<Label>("Delete Aeris's imported accounts and saved encryption "
                        "keys?\n\nYour source exports remain untouched.")
        .wordWrap = true;
    auto &cancel = buttons(*dialog, "Delete all", "confirmDeleteAll");
    dialog->initialFocus = WeakRef<Widget>(cancel);
    dialog->keep(dialog->finished.connect([this](bool ok) {
        if (isClosed())
            return;
        if (ok)
            return finishDeletion();
        clearRetry();
        window_->requestFrame();
    }));
    root_.push(std::move(dialog), ctx_);
    window_->requestFrame();
}

void Window::about() {
    if (busy_ || picking_ || root_.top())
        return;
    auto dialog = std::make_unique<FramedDialog>("About Aeris", SizeF{580, 500});
    dialog->semanticId = "aboutDialog";
    aboutHeader(dialog->body);
    auto &tabs = dialog->body.emplace<TabBar>();
    tabs.flexShrink = 0;
    tabs.semanticId = "aboutTabs";
    tabs.addTab("license", "GPL-3.0 license");
    tabs.addTab("dependencies", "Dependencies");
    auto &pages = dialog->body.emplace<StackBox>();
    pages.flexGrow = 1;
    document(pages, "licenseText", aboutLicenseText(), "GPL-3.0 license");
    document(pages, "dependencyText", aboutDependenciesText(), "Dependencies");
    tabs.keep(tabs.changed.connect([this, &pages, &tabs](const std::string &) {
        pages.active = tabs.currentIndex();
        window_->requestFrame();
    }));
    auto &close = dialog->buttonBar.emplace<Button>("Close");
    close.keep(close.clicked.connect([d = dialog.get()] { d->reject(); }));
    root_.push(std::move(dialog), ctx_);
    window_->requestFrame();
}
} // namespace aeris
