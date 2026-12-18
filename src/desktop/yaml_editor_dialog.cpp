#include "yaml_editor_dialog.h"
#include "zoomable_text_edit.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QVBoxLayout>

#include <array>
#include <stdexcept>
#include <utility>

namespace {

class YamlHighlighter final : public QSyntaxHighlighter {
public:
    explicit YamlHighlighter(QPlainTextEdit &editor) : QSyntaxHighlighter(editor.document()) {
        const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
        formats_[0].setForeground(QColor(dark ? "#9ad1ab" : "#21734a"));
        formats_[1].setForeground(QColor(dark ? "#a2adbb" : "#637083"));
        formats_[2].setForeground(QColor(dark ? "#9fc8ff" : "#1a529f"));
        formats_[3].setForeground(QColor(dark ? "#c9adff" : "#7845a5"));
        formats_[2].setFontWeight(QFont::DemiBold);
    }

private:
    void highlightBlock(const QString &text) override {
        static const QRegularExpression tokens(QStringLiteral(
            R"yaml(("(?:[^"\\]|\\.)*"|'(?:[^']|'')*')|((?:^|(?<=\s))#.*$)|(^\s*[\w.-]+(?=\s*:))|((?<=[: \t\[,])(?:true|false|null|[-+]?\d+(?:\.\d+)?)(?=$|[\s,\]}])))yaml"));
        auto matches = tokens.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const auto group = match.lastCapturedIndex();
            setFormat(match.capturedStart(group), match.capturedLength(group), formats_[group - 1]);
        }
    }

    std::array<QTextCharFormat, 4> formats_;
};

} // namespace

YamlEditorDialog::YamlEditorDialog(const QString &title, const QString &destination, const QString &text,
                                   std::function<void(const QString &)> save, QWidget *parent,
                                   std::function<QString(const QString &)> reset, const QString &reset_hint)
    : QDialog(parent) {
    setWindowTitle(title);
    resize(570, 380);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    auto *path = new QLabel(destination, this);
    path->setTextFormat(Qt::PlainText);
    path->setWordWrap(true);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(path);

    auto *editor = new ZoomableTextEdit(text, this, Qt::NoModifier);
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setTabChangesFocus(true);
    editor->setAccessibleName(tr("YAML 配置"));
    new YamlHighlighter(*editor);
    layout->addWidget(editor, 1);
    auto *error = new QLabel(this);
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    error->setStyleSheet("color: #c43e47;");
    error->hide();
    layout->addWidget(error);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    if (reset) {
        auto *reset_button = buttons->addButton(tr("重置为默认"), QDialogButtonBox::ResetRole);
        reset_button->setToolTip(reset_hint);
        connect(reset_button, &QPushButton::clicked, this, [this, editor, error, reset = std::move(reset)] {
            try {
                const auto text = reset(editor->toPlainText());
                auto cursor = editor->textCursor();
                cursor.select(QTextCursor::Document);
                cursor.insertText(text);
                error->hide();
            } catch (const std::exception &exception) {
                error->setText(tr("重置失败。%1").arg(QString::fromUtf8(exception.what())));
                error->show();
            }
            editor->setFocus();
        });
    }
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, editor, error, save = std::move(save)] {
        try {
            save(editor->toPlainText());
            accept();
        } catch (const std::exception &exception) {
            error->setText(tr("保存失败。%1").arg(QString::fromUtf8(exception.what())));
            error->show();
            editor->setFocus();
        }
    });
    editor->setFocus();
}
