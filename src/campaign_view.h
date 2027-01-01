#pragma once

#include "campaign.h"
#include "rules.h"
#include "symbols.h"

#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <vector>

class QWidget;
class QVBoxLayout;

enum class GameScreen {
    FederalHome, RepublicHome, FederalElection, RepublicElection, FederalParliament, RepublicParliament,
    FederalPresident, RepublicPresident, Government, Count
};

class CampaignViews {
public:
    using Save = std::function<void(const QString&, const QString&, const QString&)>;
    using Navigate = std::function<void(GameScreen)>;

    CampaignViews(Save save, Navigate navigate, OpenSymbol openSymbol, const QStringList& memberNames,
                  sim::LegislatureConfig legislature, const QStringList& chamberReferences);
    QWidget* make(GameScreen screen, const QString& population = {});
    void refresh();
    bool presidentHeadsGovernment() const { return game_.currentMode == sim::Mode::Direct; }

private:
    struct ParliamentBill {
        std::optional<law::FederalBill> federal;
        law::Stage stateStage = law::Stage::Congress;
        sim::BillKind stateKind = sim::BillKind::Ordinary;
        QString title;
        QString returnReason;
        bool supportedByPlayer = false;

        law::Stage stage() const { return federal ? federal->stage() : stateStage; }
    };

    void log(const QString& refs, const QString& event, const QString& detail);
    QWidget* overview(bool federal, const QString& population);
    QWidget* elections(bool federal);
    QWidget* parliament(bool federal);
    QWidget* presidency(bool federal);
    void addPresidentialElection(QVBoxLayout& layout, QWidget* page);
    QWidget* government();

    sim::Campaign game_;
    Save save_;
    Navigate navigate_;
    OpenSymbol openSymbol_;
    QStringList members_;
    QStringList chamberReferences_;
    std::array<ParliamentBill, 2> bills_;
    std::vector<std::function<void()>> updates_;
    std::vector<std::function<void()>> resetDrafts_;
};
