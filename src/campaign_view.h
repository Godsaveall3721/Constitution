#pragma once

#include "campaign.h"
#include "symbols.h"

#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

class QWidget;

enum class GameScreen { FederalHome, RepublicHome, FederalElection, RepublicElection, FederalParliament, RepublicParliament, Cabinet };

class CampaignViews {
public:
    using Save = std::function<void(const QString&, const QString&, const QString&)>;
    using Navigate = std::function<void(GameScreen)>;

    CampaignViews(Save save, Navigate navigate, OpenSymbol openSymbol, const QStringList& memberNames,
                  sim::LegislatureConfig legislature, const QStringList& chamberReferences);
    QWidget* make(GameScreen screen);
    void refresh();

private:
    void log(const QString& refs, const QString& event, const QString& detail);
    QWidget* overview(bool federal);
    QWidget* elections(bool federal);
    QWidget* parliament(bool federal);
    QWidget* cabinet();

    sim::Campaign game_;
    Save save_;
    Navigate navigate_;
    OpenSymbol openSymbol_;
    QStringList members_;
    QStringList chamberReferences_;
    std::vector<std::function<void()>> updates_;
    std::vector<std::function<void()>> resetParliaments_;
};
