#pragma once

#include <QMainWindow>
#include <memory>

class CampaignViews;

class Desk : public QMainWindow {
public:
    Desk();
    ~Desk() override;
    bool checkData() const;

private:
    bool dataValid_ = false;
    std::unique_ptr<CampaignViews> campaign_;
};
