#include "campaign_view.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

constexpr auto progressKey = "campaign/timeline-v1";
constexpr std::size_t historyLimit = 512;
constexpr int normalDayMilliseconds = 12000;

} // namespace

CampaignViews::CampaignViews(Save save, Navigate navigate, OpenSymbol openSymbol, const QStringList& memberNames,
                             sim::LegislatureConfig legislature, const QStringList& chamberReferences)
    : game_(legislature), save_(std::move(save)), navigate_(std::move(navigate)), openSymbol_(std::move(openSymbol)),
      members_(memberNames), chamberReferences_(chamberReferences)
{
    loadProgress();
    autosave_.setSingleShot(true);
    autosave_.setInterval(1500);
    QObject::connect(&autosave_, &QTimer::timeout, &autosave_, [this] { saveProgress(); });
    playback_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&playback_, &QTimer::timeout, &playback_, [this] {
        advanceClock(game_.elapsedDay() + 1, false);
    });
}

CampaignViews::~CampaignViews()
{
    if (autosave_.isActive())
        saveProgress();
}

QString CampaignViews::gameDate(int day)
{
    const int month = day / sim::daysPerMonth;
    return QStringLiteral("第 %1 年 %2 月 %3 日").arg(month / 12 + 1).arg(month % 12 + 1).arg(day % sim::daysPerMonth + 1);
}

std::optional<CampaignViews::PendingElection> CampaignViews::pendingElection() const
{
    if (game_.month >= game_.houseDue || (game_.month >= game_.federalDue && game_.houseMonth != game_.month))
        return PendingElection{QStringLiteral("理想国众议院选举"), GameScreen::RepublicElection};
    if (game_.month >= game_.federalDue)
        return PendingElection{QStringLiteral("联邦国会改选"), GameScreen::FederalElection};
    if (game_.month >= game_.presidentDue)
        return PendingElection{QStringLiteral("理想国总统选举"), GameScreen::RepublicPresident};
    return std::nullopt;
}

QJsonObject CampaignViews::snapshot() const
{
    QJsonArray bills;
    for (const auto& bill : bills_) {
        QJsonObject value{{"title", bill.title}, {"reason", bill.returnReason}, {"supported", bill.supportedByPlayer},
                          {"stateStage", static_cast<int>(bill.stateStage)}, {"stateKind", static_cast<int>(bill.stateKind)},
                          {"stageDay", bill.stageDay}};
        if (bill.federal) {
            value.insert("federal", QJsonObject{{"kind", static_cast<int>(bill.federal->kind())},
                {"stage", static_cast<int>(bill.federal->stage())}, {"day", bill.federal->lastDay()}});
        }
        bills.append(value);
    }
    return {{"day", game_.elapsedDay()}, {"campaign", QString::fromStdString(game_.encode())}, {"bills", bills}};
}

bool CampaignViews::restore(const QJsonObject& state)
{
    auto game = game_;
    if (!game.decode(state.value("campaign").toString().toStdString())
        || state.value("day").toInt(-1) != game.elapsedDay())
        return false;
    const auto records = state.value("bills").toArray();
    if (records.size() != static_cast<int>(bills_.size()))
        return false;
    auto bills = bills_;
    for (int i = 0; i < records.size(); ++i) {
        const auto record = records[i].toObject();
        const int stage = record.value("stateStage").toInt(-1);
        const int kind = record.value("stateKind").toInt(-1);
        const int stageDay = record.value("stageDay").toInt(game.elapsedDay());
        if (stage < 0 || stage > static_cast<int>(law::Stage::Closed)
            || kind < 0 || kind > static_cast<int>(sim::BillKind::Budget)
            || stageDay < 0 || stageDay > game.elapsedDay())
            return false;
        auto& bill = bills[i];
        bill = {};
        bill.stateStage = static_cast<law::Stage>(stage);
        bill.stateKind = static_cast<sim::BillKind>(kind);
        bill.supportedByPlayer = record.value("supported").toBool();
        bill.stageDay = stageDay;
        bill.title = record.value("title").toString();
        bill.returnReason = record.value("reason").toString();
        if (record.contains("federal")) {
            if (i != 1)
                return false;
            const auto federal = record.value("federal").toObject();
            bill.federal = law::FederalBill::restore(static_cast<law::BillKind>(federal.value("kind").toInt(-1)),
                static_cast<law::Stage>(federal.value("stage").toInt(-1)), federal.value("day").toInt(-1));
            if (!bill.federal)
                return false;
        }
    }
    game_ = game;
    bills_ = std::move(bills);
    return true;
}

void CampaignViews::loadProgress()
{
    QSettings settings;
    const auto saved = QJsonDocument::fromJson(settings.value(progressKey).toByteArray()).object();
    if (restore(saved.value("current").toObject())) {
        const auto past = saved.value("history").toArray();
        const int first = std::max(0, static_cast<int>(past.size()) - static_cast<int>(historyLimit));
        for (int i = first; i < past.size(); ++i) {
            const auto state = past[i].toObject();
            const int date = state.value("day").toInt(-1);
            if (date < 0 || date > game_.elapsedDay() || (!history_.empty() && date < history_.back().day))
                continue;
            history_.push_back({date, state});
        }
    } else {
        for (const auto* key : {"campaign/session-v5", "campaign/session-v4", "campaign/session-v3", "campaign/session-v2"}) {
            const auto stored = settings.value(key).toString();
            if (!stored.isEmpty() && game_.decode(stored.toStdString()))
                break;
        }
    }
    committed_ = {game_.elapsedDay(), snapshot()};
}

void CampaignViews::saveProgress() const
{
    QJsonArray past;
    for (const auto& entry : history_)
        past.append(entry.state);
    QSettings settings;
    settings.setValue(progressKey, QJsonDocument(QJsonObject{{"current", committed_.state}, {"history", past}})
        .toJson(QJsonDocument::Compact));
    settings.sync();
}

void CampaignViews::recordCheckpoint(bool keepPrevious)
{
    const auto state = snapshot();
    if (state == committed_.state)
        return;
    if (keepPrevious) {
        history_.push_back(committed_);
        if (history_.size() > historyLimit)
            history_.pop_front();
    }
    committed_ = {game_.elapsedDay(), state};
}

int CampaignViews::dayDuration() const
{
    return normalDayMilliseconds / speed_;
}

double CampaignViews::dayFraction() const
{
    if (!playback_.isActive())
        return pausedDayFraction_;
    const int duration = dayDuration();
    return 1 - qBound(0, playback_.remainingTime(), duration) / double(duration);
}

void CampaignViews::startPlayback(double fraction)
{
    playback_.start(qMax(1, qRound(dayDuration() * (1 - fraction))));
}

void CampaignViews::pausePlayback()
{
    pausedDayFraction_ = dayFraction();
    playback_.stop();
}

void CampaignViews::refreshClock()
{
    if (const int day = game_.elapsedDay(); day != clockDay_) {
        clockDay_ = day;
        pausedDayFraction_ = 0;
        if (playback_.isActive())
            startPlayback(0);
    }
    if (playback_.isActive() && (clockDay_ >= sim::lastCampaignDay || pendingElection())) {
        pausePlayback();
        saveProgress();
    }
    for (const auto& update : clockUpdates_)
        update();
    if (updateClock_)
        updateClock_();
    if (clockChanged_)
        clockChanged_(clockDay_, dayFraction(), playback_.isActive() ? dayDuration() : 0);
}

void CampaignViews::advanceClock(int target, bool manual)
{
    const int previousMonth = game_.month;
    const int start = game_.elapsedDay();
    if (manual)
        pausePlayback();
    if (game_.advanceTo(target) != sim::Result::Done) {
        pausePlayback();
        clockFeedback_ = pendingElection() ? QString()
            : QStringLiteral("日期超出可推进的范围。");
        refreshClock();
        return;
    }
    clockFeedback_.clear();
    const bool newMonth = game_.month != previousMonth;
    if (manual) {
        if (game_.elapsedDay() < target)
            clockFeedback_ = QStringLiteral("已在法定选举节点暂停。");
        log({}, QStringLiteral("跳转时间"), QStringLiteral("从 %1 推进。").arg(gameDate(start)));
        return;
    }
    recordCheckpoint(newMonth || keepPlaybackStart_);
    keepPlaybackStart_ = false;
    if (!autosave_.isActive())
        autosave_.start();
    if (newMonth)
        refresh();
    else
        refreshClock();
}

bool CampaignViews::rewindTo(int day, bool previous)
{
    pausePlayback();
    const auto end = previous ? history_.end() : std::upper_bound(history_.begin(), history_.end(), day,
        [](int target, const Checkpoint& checkpoint) { return target < checkpoint.day; });
    if (end == history_.begin()) {
        clockFeedback_ = QStringLiteral("目标日期早于目前保留的时间检查点。");
        refreshClock();
        return false;
    }

    const auto point = std::prev(end);
    const int start = game_.elapsedDay();
    if (!restore(point->state)) {
        clockFeedback_ = QStringLiteral("无法读取该时间检查点。");
        refreshClock();
        return false;
    }
    if (!previous && day > game_.elapsedDay())
        game_.advanceTo(day);
    pausedDayFraction_ = 0;
    history_.erase(point, history_.end());
    committed_ = {game_.elapsedDay(), snapshot()};
    saveProgress();
    for (const auto& reset : resetDrafts_)
        reset();
    clockFeedback_ = QStringLiteral("已恢复 %1 的剧本状态。").arg(gameDate(game_.elapsedDay()));
    save_({}, QStringLiteral("回退时间"), QStringLiteral("从 %1 回到 %2。")
        .arg(gameDate(start), gameDate(game_.elapsedDay())));
    refresh();
    return true;
}

QWidget* CampaignViews::makeClock(ClockChanged changed)
{
    clockChanged_ = std::move(changed);
    auto* bar = new QWidget;
    bar->setObjectName("campaignClock");
    auto* layout = new QVBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    auto* row = new QHBoxLayout;
    auto* date = new QLabel;
    date->setObjectName("campaignDate");
    auto* rewind = new QPushButton(QStringLiteral("回退"));
    rewind->setObjectName("clockRewind");
    auto* play = new QPushButton;
    play->setObjectName("clockPlayback");
    auto* speed = new QComboBox;
    speed->setObjectName("clockSpeed");
    speed->setAccessibleName(QStringLiteral("时间速度"));
    for (const int rate : {1, 4, 12})
        speed->addItem(QStringLiteral("×%1").arg(rate), rate);
    auto* jump = new QPushButton(QStringLiteral("跳转日期"));
    jump->setObjectName("clockJump");
    jump->setCheckable(true);
    auto* next = new QPushButton;
    next->setObjectName("clockNext");
    row->addStretch();
    row->addWidget(rewind);
    row->addWidget(play);
    row->addWidget(speed);
    row->addWidget(jump);
    row->addWidget(next);

    auto* status = new QLabel;
    status->setObjectName("clockStatus");
    status->setWordWrap(true);
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* summary = new QHBoxLayout;
    summary->addWidget(date);
    summary->addWidget(status, 1);
    layout->addLayout(summary);
    layout->addLayout(row);
    auto* dateEntry = new QWidget;
    auto* fields = new QHBoxLayout(dateEntry);
    fields->setContentsMargins(0, 0, 0, 0);
    auto* year = new QSpinBox;
    year->setObjectName("clockYear");
    year->setAccessibleName(QStringLiteral("跳转年份"));
    year->setRange(1, sim::lastCampaignMonth / 12 + 1);
    year->setSuffix(QStringLiteral(" 年"));
    auto* month = new QSpinBox;
    month->setObjectName("clockMonth");
    month->setAccessibleName(QStringLiteral("跳转月份"));
    month->setRange(1, 12);
    month->setSuffix(QStringLiteral(" 月"));
    auto* day = new QSpinBox;
    day->setObjectName("clockDay");
    day->setAccessibleName(QStringLiteral("跳转日"));
    day->setRange(1, sim::daysPerMonth);
    day->setSuffix(QStringLiteral(" 日"));
    for (auto* field : {year, month, day})
        fields->addWidget(field);
    auto* go = new QPushButton(QStringLiteral("前往"));
    go->setObjectName("clockGoToDate");
    fields->addWidget(go);
    fields->insertStretch(0);
    dateEntry->hide();
    layout->addWidget(dateEntry);

    QObject::connect(jump, &QPushButton::toggled, bar, [=](bool open) {
        dateEntry->setVisible(open);
        if (open) {
            if (playback_.isActive()) {
                pausePlayback();
                saveProgress();
                refreshClock();
            }
            year->setValue(game_.month / 12 + 1);
            month->setValue(game_.month % 12 + 1);
            day->setValue(game_.elapsedDay() % sim::daysPerMonth + 1);
            year->setFocus();
        }
    });
    QObject::connect(go, &QPushButton::clicked, bar, [=] {
        const int target = ((year->value() - 1) * 12 + month->value() - 1) * sim::daysPerMonth + day->value() - 1;
        if (target < game_.elapsedDay()) {
            if (!rewindTo(target, false))
                return;
        } else if (target > game_.elapsedDay()) {
            advanceClock(target, true);
        }
        jump->setChecked(false);
    });
    QObject::connect(rewind, &QPushButton::clicked, bar, [this] { rewindTo(0, true); });
    QObject::connect(play, &QPushButton::clicked, bar, [this] {
        clockFeedback_.clear();
        if (playback_.isActive()) {
            pausePlayback();
            saveProgress();
        } else if (!pendingElection() && game_.elapsedDay() < sim::lastCampaignDay) {
            keepPlaybackStart_ = true;
            startPlayback(pausedDayFraction_);
        }
        refreshClock();
    });
    QObject::connect(speed, qOverload<int>(&QComboBox::currentIndexChanged), bar, [this, speed] {
        const double fraction = dayFraction();
        speed_ = speed->currentData().toInt();
        if (playback_.isActive())
            startPlayback(fraction);
        refreshClock();
    });
    QObject::connect(next, &QPushButton::clicked, bar, [this] {
        if (const auto event = pendingElection())
            navigate_(event->screen);
        else
            advanceClock(std::min(game_.nextElectionDay(), sim::lastCampaignDay), true);
    });

    updateClock_ = [=] {
        const auto event = pendingElection();
        const bool running = playback_.isActive();
        date->setText(gameDate(game_.elapsedDay()));
        play->setText(running ? QStringLiteral("暂停") : QStringLiteral("播放"));
        play->setEnabled(!event && game_.elapsedDay() < sim::lastCampaignDay);
        rewind->setEnabled(!history_.empty());
        rewind->setToolTip(history_.empty() ? QStringLiteral("暂无时间检查点")
            : QStringLiteral("恢复到 %1 的上一检查点").arg(gameDate(history_.back().day)));
        next->setText(event ? QStringLiteral("办理待办") : QStringLiteral("跳至下个选举"));
        next->setEnabled(event || game_.elapsedDay() < sim::lastCampaignDay);
        auto nextDate = gameDate(std::min(game_.nextElectionDay(), sim::lastCampaignDay));
        nextDate.remove(QLatin1Char(' '));
        const auto timeline = event ? QStringLiteral("已暂停 · 待办：%1").arg(event->name)
            : QStringLiteral("%1 · 下个选举 %2")
                .arg(running ? QStringLiteral("运行中") : QStringLiteral("已暂停"), nextDate);
        status->setText(clockFeedback_.isEmpty() ? timeline : timeline + QStringLiteral(" · ") + clockFeedback_);
    };
    refreshClock();
    return bar;
}
