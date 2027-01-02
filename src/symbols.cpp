#include "symbols.h"
#include "cloth_flag.h"

#include <QFile>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QShortcut>
#include <QStackedWidget>
#include <QScrollArea>
#include <QTextBrowser>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <iterator>

namespace {

struct SymbolEntry {
    QString relativePath;
    QString title;
    QString holder;
    bool federal;
};

const std::array<SymbolEntry, 10> entries = {{
    {QStringLiteral("federal-union-flag.png"), QStringLiteral("联邦同盟旗"), QStringLiteral("联邦同盟"), true},
    {QStringLiteral("federal-union-president-flag.png"), QStringLiteral("联邦总统旗帜"), QStringLiteral("联邦总统"), true},
    {QStringLiteral("federal-union-president-emblem.png"), QStringLiteral("联邦总统徽章"), QStringLiteral("联邦总统"), true},
    {QStringLiteral("the_republic/the-republic-flag.png"), QStringLiteral("理想国州旗"), QStringLiteral("理想国"), false},
    {QStringLiteral("the_republic/the-republic-president-flag.png"), QStringLiteral("州总统旗帜"), QStringLiteral("理想国总统"), false},
    {QStringLiteral("the_republic/the-republic-president-emblem.png"), QStringLiteral("州总统徽章"), QStringLiteral("理想国总统"), false},
    {QStringLiteral("the_republic/the-republic-prime-minister-flag.png"), QStringLiteral("州总理旗帜"), QStringLiteral("理想国总理"), false},
    {QStringLiteral("the_republic/the-republic-prime-minister-emblem.png"), QStringLiteral("州总理徽章"), QStringLiteral("理想国总理"), false},
    {QStringLiteral("the_republic/the-republic-parliament-flag.png"), QStringLiteral("州议会旗帜"), QStringLiteral("理想国议会"), false},
    {QStringLiteral("the_republic/the-republic-parliament-emblem.png"), QStringLiteral("州议会徽章"), QStringLiteral("理想国议会"), false}
}};

const auto guidelinesPath = QStringLiteral(":/constitution/assets/heraldry-guidelines.md");

const SymbolEntry& entry(Symbol symbol)
{
    return entries.at(static_cast<std::size_t>(symbol));
}

QString resourcePath(Symbol symbol)
{
    return QStringLiteral(":/constitution/assets/") + entry(symbol).relativePath;
}

QPixmap visibleArtwork(const QPixmap& artwork)
{
    if (!artwork.hasAlphaChannel())
        return artwork;

    const auto image = artwork.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int left = image.width();
    int right = -1;
    int top = image.height();
    int bottom = -1;
    const auto visible = [](QRgb pixel) { return qAlpha(pixel) != 0; };
    for (int y = 0; y < image.height(); ++y) {
        const auto* first = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        const auto* end = first + image.width();
        const auto* start = std::find_if(first, end, visible);
        if (start == end)
            continue;
        const auto last = std::find_if(std::make_reverse_iterator(end), std::make_reverse_iterator(start), visible);
        left = std::min(left, static_cast<int>(start - first));
        right = std::max(right, static_cast<int>(last.base() - first) - 1);
        top = std::min(top, y);
        bottom = y;
    }
    const QRect bounds(QPoint(left, top), QPoint(right, bottom));
    return bounds.isEmpty() || bounds == image.rect() ? artwork : artwork.copy(bounds);
}

QToolButton* symbolCard(const QPixmap& thumbnail, const QString& title, QWidget* parent = nullptr)
{
    auto* button = new QToolButton(parent);
    button->setObjectName("symbolCard");
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setIcon(QIcon(thumbnail));
    button->setIconSize(QSize(144, 76));
    button->setText(title);
    button->setToolTip(QStringLiteral("查看原图 - %1").arg(title));
    return button;
}

} // namespace

class SymbolPreview : public QScrollArea {
public:
    explicit SymbolPreview(QWidget* parent) : QScrollArea(parent), image_(new QLabel)
    {
        setObjectName("symbolPreview");
        setWidget(image_);
        setAlignment(Qt::AlignCenter);
        image_->setAlignment(Qt::AlignCenter);
        image_->setMargin(8);
        setOriginalSize(false);
    }

    void setImage(const QPixmap& pixmap, const QString& name)
    {
        pixmap_ = pixmap;
        visiblePixmap_ = visibleArtwork(pixmap);
        image_->setAccessibleName(name);
        updateImage();
    }

    void setOriginalSize(bool original)
    {
        original_ = original;
        setHorizontalScrollBarPolicy(original ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(original ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        updateImage();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QScrollArea::resizeEvent(event);
        if (!original_)
            updateImage();
    }

private:
    void updateImage()
    {
        if (pixmap_.isNull()) {
            image_->setText(QStringLiteral("素材无法读取"));
            image_->resize(image_->sizeHint());
            return;
        }
        const auto size = viewport()->size() - QSize(16, 16);
        if (!original_ && size.isEmpty())
            return;
        image_->setPixmap(original_ ? pixmap_ : visiblePixmap_.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        image_->resize(image_->sizeHint());
    }

    QLabel* image_;
    QPixmap pixmap_;
    QPixmap visiblePixmap_;
    bool original_ = false;
};

bool isFederalSymbol(Symbol symbol)
{
    return entry(symbol).federal;
}

QPixmap artworkThumbnail(const QPixmap& artwork, const QSize& size)
{
    return visibleArtwork(artwork).scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QPixmap symbolArtwork(Symbol symbol)
{
    return QPixmap(resourcePath(symbol));
}

QPixmap symbolThumbnail(Symbol symbol, const QSize& size)
{
    return artworkThumbnail(symbolArtwork(symbol), size);
}

QWidget* symbolPreviews(std::initializer_list<Symbol> symbols, const OpenSymbol& open)
{
    auto* strip = new QWidget;
    auto* layout = new QHBoxLayout(strip);
    layout->setContentsMargins(0, 0, 0, 0);
    for (const auto symbol : symbols) {
        auto* button = symbolCard(symbolThumbnail(symbol, QSize(192, 96)), entry(symbol).title, strip);
        QObject::connect(button, &QToolButton::clicked, strip, [open, symbol] { open(symbol); });
        layout->addWidget(button);
    }
    layout->addStretch();
    return strip;
}

QWidget* flagPreviewCard(const QPixmap& image, const QString& title, const OpenArtwork& open)
{
    auto* button = symbolCard(artworkThumbnail(image, QSize(192, 96)), title);
    button->setToolTip(QStringLiteral("放大预览 %1").arg(title));
    QObject::connect(button, &QToolButton::clicked, button, [open, image, title] { open(image, title); });
    return button;
}

QWidget* artworkPreviewPage(const std::function<void()>& back, OpenArtwork& show)
{
    auto* page = new QWidget;
    page->setObjectName("bannerArtworkPreview");
    auto* layout = new QVBoxLayout(page);
    auto* header = new QHBoxLayout;
    auto* title = new QLabel;
    title->setObjectName("pageTitle");
    title->setWordWrap(true);
    auto* close = new QPushButton(QStringLiteral("返回页面"));
    header->addWidget(title, 1);
    header->addWidget(close);
    layout->addLayout(header);
    auto* views = new QStackedWidget(page);
    auto* flag = new ClothFlag({}, views);
    views->addWidget(flag);

    auto* preview = new SymbolPreview(page);
    preview->setOriginalSize(true);
    views->addWidget(preview);
    layout->addWidget(views, 1);

    auto* controls = new QHBoxLayout;
    auto* animate = new QPushButton(QStringLiteral("飘动预览"));
    auto* original = new QPushButton(QStringLiteral("原始像素"));
    animate->setEnabled(false);
    controls->addWidget(animate);
    controls->addWidget(original);
    controls->addStretch();
    layout->addLayout(controls);
    QObject::connect(close, &QPushButton::clicked, page, back);
    QObject::connect(animate, &QPushButton::clicked, views, [views, flag] { views->setCurrentWidget(flag); });
    QObject::connect(original, &QPushButton::clicked, views, [views, preview] { views->setCurrentWidget(preview); });
    QObject::connect(views, &QStackedWidget::currentChanged, page, [=] {
        const bool animated = views->currentWidget() == flag;
        animate->setEnabled(!animated);
        original->setEnabled(animated);
    });
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), page);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(escape, &QShortcut::activated, page, back);
    show = [=](const QPixmap& image, const QString& name) {
        title->setText(name);
        flag->setAccessibleName(name);
        flag->setArtwork(visibleArtwork(image));
        preview->setImage(image, name);
        views->setCurrentWidget(flag);
        close->setFocus();
    };
    return page;
}

bool validateSymbolResources()
{
    for (std::size_t index = 0; index < entries.size(); ++index) {
        QImageReader reader(resourcePath(static_cast<Symbol>(index)));
        if (reader.read().isNull()) {
            qWarning("Cannot decode symbol resource: %s", qPrintable(reader.fileName()));
            return false;
        }
    }
    QFile guidelines(guidelinesPath);
    return guidelines.open(QIODevice::ReadOnly) && guidelines.size() > 0;
}

SymbolsPage::SymbolsPage(bool federal, QWidget* parent)
    : QWidget(parent), catalog_(new QListWidget), preview_(new SymbolPreview(this)),
      name_(new QLabel), details_(new QLabel), save_(new QPushButton(QStringLiteral("保存原图"))),
      current_(federal ? Symbol::FederalFlag : Symbol::RepublicFlag)
{
    auto* layout = new QVBoxLayout(this);
    auto* title = new QLabel(federal ? QStringLiteral("联邦同盟旗帜与徽章") : QStringLiteral("理想国旗帜与徽章"));
    title->setObjectName("pageTitle");
    layout->addWidget(title);

    auto* content = new QHBoxLayout;
    catalog_->setIconSize(QSize(48, 36));
    catalog_->setMaximumWidth(194);
    catalog_->setMinimumWidth(142);
    catalog_->setAccessibleName(QStringLiteral("旗帜与徽章目录"));
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto symbol = static_cast<Symbol>(index);
        if (isFederalSymbol(symbol) != federal)
            continue;
        auto* item = new QListWidgetItem(QIcon(symbolThumbnail(symbol, catalog_->iconSize())), entry(symbol).title, catalog_);
        item->setData(Qt::UserRole, static_cast<int>(index));
        item->setSizeHint(QSize(0, 54));
    }
    content->addWidget(catalog_);

    auto* viewer = new QVBoxLayout;
    name_->setObjectName("symbolTitle");
    details_->setObjectName("muted");
    viewer->addWidget(name_);
    viewer->addWidget(details_);
    viewer->addWidget(preview_, 1);
    auto* controls = new QHBoxLayout;
    auto* fit = new QPushButton(QStringLiteral("适应窗口"));
    auto* original = new QPushButton(QStringLiteral("原始像素"));
    auto* rules = new QPushButton(QStringLiteral("视觉规范"));
    controls->addWidget(fit);
    controls->addWidget(original);
    controls->addWidget(save_);
    controls->addStretch();
    controls->addWidget(rules);
    viewer->addLayout(controls);
    content->addLayout(viewer, 1);
    layout->addLayout(content, 1);

    connect(catalog_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item)
            showSymbol(static_cast<Symbol>(item->data(Qt::UserRole).toInt()));
    });
    connect(fit, &QPushButton::clicked, this, [this] { preview_->setOriginalSize(false); });
    connect(original, &QPushButton::clicked, this, [this] { preview_->setOriginalSize(true); });
    connect(save_, &QPushButton::clicked, this, [this] { saveSelected(); });
    connect(rules, &QPushButton::clicked, this, [this] {
        QFile file(guidelinesPath);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, QStringLiteral("视觉规范"), QStringLiteral("无法读取视觉规范文件。"));
            return;
        }
        auto* dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("徽章旗帜视觉规范"));
        auto* layout = new QVBoxLayout(dialog);
        auto* text = new QTextBrowser(dialog);
        text->setOpenLinks(false);
        text->setMarkdown(QString::fromUtf8(file.readAll()));
        layout->addWidget(text);
        dialog->resize(780, 660);
        dialog->show();
    });
    select(current_);
}

bool SymbolsPage::select(Symbol symbol)
{
    for (int row = 0; row < catalog_->count(); ++row) {
        if (catalog_->item(row)->data(Qt::UserRole).toInt() == static_cast<int>(symbol)) {
            catalog_->setCurrentRow(row);
            return true;
        }
    }
    return false;
}

void SymbolsPage::showSymbol(Symbol symbol)
{
    current_ = symbol;
    const auto& selection = entry(symbol);
    const QPixmap pixmap(resourcePath(symbol));
    name_->setText(selection.title);
    details_->setText(pixmap.isNull() ? selection.holder
        : QStringLiteral("%1 · %2 × %3 · PNG").arg(selection.holder).arg(pixmap.width()).arg(pixmap.height()));
    preview_->setImage(pixmap, selection.title);
    save_->setEnabled(!pixmap.isNull());
}

void SymbolsPage::saveSelected()
{
    const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("保存旗帜或徽章"),
        QFileInfo(entry(current_).relativePath).fileName(), QStringLiteral("PNG 图片 (*.png)"));
    if (path.isEmpty())
        return;
    QFile input(resourcePath(current_));
    QSaveFile output(path);
    if (input.open(QIODevice::ReadOnly) && output.open(QIODevice::WriteOnly)) {
        const auto bytes = input.readAll();
        if (!bytes.isEmpty() && output.write(bytes) == bytes.size() && output.commit())
            return;
    }
    QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("无法写入所选位置。"));
}
