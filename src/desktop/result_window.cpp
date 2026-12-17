#include "result_window.h"

#include "image_windows.h"
#include "zoomable_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {

class ImagePreview final : public QWidget {
public:
    explicit ImagePreview(const QImage &image) : image_(image) {}

private:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#eef3f9"));
        auto size = image_.size();
        if (size.width() > width() || size.height() > height()) {
            size.scale(rect().size(), Qt::KeepAspectRatio);
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size), image_);
    }

    QImage image_;
};

} // namespace

void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original, const QImage &translated, qsizetype skipped) {
    auto *window = new QDialog;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    window->setWindowTitle(title);
    auto *layout = new QVBoxLayout(window);
    auto *content = new ZoomableTextEdit(text, window);
    content->setReadOnly(true);
    QTabWidget *tabs = nullptr;
    if (!translated.isNull()) {
        tabs = new QTabWidget(window);
        tabs->addTab(new ImagePreview(translated), QObject::tr("译图"));
        tabs->addTab(new ImagePreview(original), QObject::tr("原图"));
        tabs->addTab(content, QObject::tr("译文"));
        layout->addWidget(tabs);
        if (skipped > 0) {
            layout->addWidget(new QLabel(QObject::tr("%1 处保留原图文字，完整内容见译文。").arg(skipped), window));
        }
    } else {
        layout->addWidget(content);
    }
    auto *footer = new QHBoxLayout;
    footer->addStretch();
    auto *copy = new QPushButton(tabs ? QObject::tr("复制当前项") : QObject::tr("复制文字"), window);
    QObject::connect(copy, &QPushButton::clicked, window, [tabs, text, original, translated, copy] {
        if (tabs && tabs->currentIndex() < 2) {
            QApplication::clipboard()->setImage(tabs->currentIndex() == 0 ? translated : original);
        } else {
            QApplication::clipboard()->setText(text);
        }
        copy->setText(QObject::tr("已复制"));
    });
    footer->addWidget(copy);
    if (tabs) {
        auto *pin = new QPushButton(QObject::tr("贴图"), window);
        QObject::connect(pin, &QPushButton::clicked, window, [tabs, original, translated] {
            pin_desktop_image(tabs->currentIndex() == 0 ? translated : original, QCursor::pos());
        });
        auto *save = new QPushButton(QObject::tr("保存图片"), window);
        QObject::connect(save, &QPushButton::clicked, window, [window, tabs, original, translated] {
            save_desktop_image(*window, tabs->currentIndex() == 0 ? translated : original);
        });
        footer->addWidget(pin);
        footer->addWidget(save);
        QObject::connect(tabs, &QTabWidget::currentChanged, window, [copy, pin, save](int index) {
            copy->setText(QObject::tr("复制当前项"));
            pin->setEnabled(index < 2);
            save->setEnabled(index < 2);
        });
    }
    auto *close = new QPushButton(QObject::tr("关闭"), window);
    QObject::connect(close, &QPushButton::clicked, window, &QDialog::close);
    footer->addWidget(close);
    layout->addLayout(footer);
    window->resize(tabs ? QSize(720, 510) : QSize(540, 330));
    window->show();
}
