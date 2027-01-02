#pragma once

#include "campaign.h"
#include "rules.h"
#include "symbols.h"

#include <QJsonObject>
#include <QString>
#include <QTimer>
#include <deque>
#include <QStringList>
#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QLineEdit;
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
    using ClockChanged = std::function<void(int day, double fraction, int millisecondsPerDay)>;

    CampaignViews(Save save, Navigate navigate, OpenSymbol openSymbol, const QStringList& memberNames,
                  sim::LegislatureConfig legislature, const QStringList& chamberReferences);
    ~CampaignViews();
    QWidget* make(GameScreen screen, const QString& population = {});
    QWidget* makeClock(ClockChanged changed);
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
        int stageDay = 0;

        int daysSinceStage(int day) const { return day - stageDay; }

        law::Stage stage() const { return federal ? federal->stage() : stateStage; }
    };

    struct PendingElection {
        QString name;
        GameScreen screen;
    };

    struct Checkpoint {
        int day = 0;
        QJsonObject state;
    };

    static QString gameDate(int day);
    std::optional<PendingElection> pendingElection() const;
    QJsonObject snapshot() const;
    bool restore(const QJsonObject& state);
    void loadProgress();
    void saveProgress() const;
    void recordCheckpoint(bool keepPrevious);
    void advanceClock(int target, bool manual);
    bool rewindTo(int day, bool previous);
    void refreshClock();
    int dayDuration() const;
    double dayFraction() const;
    void startPlayback(double fraction);
    void pausePlayback();
    void addPoliticalAgenda(QVBoxLayout& layout, bool federal, bool president,
                            QLineEdit* proposalTitle = nullptr, QComboBox* proposalKind = nullptr);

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
    std::vector<std::function<void()>> clockUpdates_;
    std::deque<Checkpoint> history_;
    Checkpoint committed_;
    QTimer playback_;
    QTimer autosave_;
    ClockChanged clockChanged_;
    std::function<void()> updateClock_;
    QString clockFeedback_;
    int speed_ = 1;
    int clockDay_ = -1;
    double pausedDayFraction_ = 0;
    bool keepPlaybackStart_ = false;
};
