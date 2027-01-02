#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <vector>

class QHideEvent;
class QPaintEvent;
class QPixmap;
class QShowEvent;

class ClothFlag final : public QWidget {
public:
    explicit ClothFlag(const QPixmap& flag, QWidget* parent = nullptr);
    ~ClothFlag() override;
    void setArtwork(const QPixmap& flag);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    struct Simulation;

    void advance();
    void render();

    QImage texture_;
    QImage frame_;
    std::vector<float> depth_;
    std::unique_ptr<Simulation> cloth_;
    QElapsedTimer clock_;
    QTimer timer_;
    double pendingTime_ = 0.0;
};
