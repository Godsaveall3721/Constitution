#pragma once

#include <QWidget>
#include <functional>
#include <initializer_list>

class QLabel;
class QListWidget;
class QPushButton;
class QPixmap;
class QSize;
class SymbolPreview;

enum class Symbol {
    FederalFlag,
    FederalPresidentFlag,
    FederalPresidentEmblem,
    RepublicFlag,
    RepublicPresidentFlag,
    RepublicPresidentEmblem,
    RepublicPremierFlag,
    RepublicPremierEmblem,
    RepublicParliamentFlag,
    RepublicParliamentEmblem,
};

using OpenSymbol = std::function<void(Symbol)>;
using OpenArtwork = std::function<void(const QPixmap&, const QString&)>;

bool isFederalSymbol(Symbol symbol);
QPixmap artworkThumbnail(const QPixmap& artwork, const QSize& size);
QPixmap symbolArtwork(Symbol symbol);
QPixmap symbolThumbnail(Symbol symbol, const QSize& size);
QWidget* symbolPreviews(std::initializer_list<Symbol> symbols, const OpenSymbol& open);
QWidget* flagPreviewCard(const QPixmap& image, const QString& title, const OpenArtwork& open);
QWidget* artworkPreviewPage(const std::function<void()>& back, OpenArtwork& show);
bool validateSymbolResources();

class SymbolsPage : public QWidget {
public:
    explicit SymbolsPage(bool federal, QWidget* parent = nullptr);
    bool select(Symbol symbol);

private:
    void showSymbol(Symbol symbol);
    void saveSelected();

    QListWidget* catalog_;
    SymbolPreview* preview_;
    QLabel* name_;
    QLabel* details_;
    QPushButton* save_;
    Symbol current_;
};
