#include "campaign_view.h"
#include "rules.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <optional>
#include <utility>

namespace {

const QStringList parties{QStringLiteral("人民党"), QStringLiteral("复兴欧洲"), QStringLiteral("社会党")};
const QStringList partyPositions{QStringLiteral("右派"), QStringLiteral("中间派"), QStringLiteral("左派")};
const QStringList regions{QStringLiteral("高卢–法兰西"), QStringLiteral("莱茵–日耳曼"),
                          QStringLiteral("奥匈–多瑙河"), QStringLiteral("波兰–立陶宛"),
                          QStringLiteral("斯堪的纳维亚–卡尔马"), QStringLiteral("伊比利亚"),
                          QStringLiteral("亚平宁–希腊"), QStringLiteral("英格兰–凯尔特")};
const QStringList leaders{QStringLiteral("卢卡·斯泰因"), QStringLiteral("伊莲娜·瓦雷"),
                          QStringLiteral("玛雅·索伦")};

QString memberTitle(int i) { return i < 0 ? QStringLiteral("待任命") : leaders.value(i) + " · " + parties.value(i); }
QString styleMode(sim::Mode m) { return m == sim::Mode::Direct ? QStringLiteral("公民直选 · 实权半总统制") : QStringLiteral("总统选举大会 · 议会内阁制"); }
QString calendar(int month) { return QStringLiteral("第 %1 年 %2 月").arg(month / 12 + 1).arg(month % 12 + 1); }

QString message(sim::Result result)
{
    switch (result) {
    case sim::Result::Done: return QStringLiteral("已完成");
    case sim::Result::TooSoon: return QStringLiteral("当前日期尚未到达这项程序的时间窗口。");
    case sim::Result::PendingEvent: return QStringLiteral("请先完成当前日期的前置事项。");
    case sim::Result::NoPoints: return QStringLiteral("本轮竞选点已用尽。众议院换届后补充。");
    case sim::Result::NoMajority: return QStringLiteral("未达到多数，或计票平局。调整支持方或投票条件后重试。");
    case sim::Result::Invalid: return QStringLiteral("请核对候选人、所选党团和票数。");
    case sim::Result::Locked: return QStringLiteral("当前宪制模式或任职状态下无法执行此动作。");
    }
    return {};
}

QLabel* text(const QString& value = {}, const QString& style = {})
{
    auto* widget = new QLabel(value);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    widget->setObjectName(style);
    return widget;
}

struct Page {
    QScrollArea* scroll;
    QVBoxLayout* layout;
};

Page panel(const QString& title, const QString& subtitle)
{
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* body = new QWidget;
    scroll->setWidget(body);
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(17, 14, 17, 16);
    layout->setSpacing(12);
    layout->addWidget(text(title, "pageTitle"));
    layout->addWidget(text(subtitle, "muted"));
    return {scroll, layout};
}

QGroupBox* group(QVBoxLayout* page, const QString& title)
{
    auto* box = new QGroupBox(title);
    page->addWidget(box);
    return box;
}

QTableWidget* table(const QStringList& headers, int rows)
{
    auto* result = new QTableWidget(rows, headers.size());
    result->setHorizontalHeaderLabels(headers);
    result->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    result->verticalHeader()->hide();
    result->verticalHeader()->setDefaultSectionSize(30);
    result->setEditTriggers(QAbstractItemView::NoEditTriggers);
    result->setSelectionMode(QAbstractItemView::NoSelection);
    result->setAlternatingRowColors(true);
    result->setMinimumHeight(38 + rows * 30);
    return result;
}

void put(QTableWidget* table, int row, int col, const QString& value)
{
    auto* item = table->item(row, col);
    if (!item) {
        item = new QTableWidgetItem;
        table->setItem(row, col, item);
    }
    item->setText(value);
    if (col > 0)
        item->setTextAlignment(Qt::AlignCenter);
}

struct Bloc {
    QWidget* widget = new QWidget;
    std::array<QCheckBox*, sim::partyCount> options{};

    explicit Bloc(int defaultMask)
    {
        auto* layout = new QGridLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        for (int i = 0; i < sim::partyCount; ++i) {
            options[i] = new QCheckBox(parties[i]);
            options[i]->setChecked((defaultMask & (1 << i)) != 0);
            layout->addWidget(options[i], i / 2, i % 2);
        }
    }

    int mask() const
    {
        int mask = 0;
        for (int i = 0; i < sim::partyCount; ++i) {
            if (options[i]->isChecked())
                mask |= 1 << i;
        }
        return mask;
    }
};

QComboBox* partyPicker(const QStringList& labels = parties)
{
    auto* box = new QComboBox;
    box->addItems(labels);
    return box;
}

QSpinBox* spin(int maximum, int value)
{
    auto* result = new QSpinBox;
    result->setRange(0, maximum);
    result->setValue(value);
    return result;
}

QString tally(const sim::Parties& counts)
{
    QStringList pieces;
    for (int i = 0; i < sim::partyCount; ++i)
        pieces << QStringLiteral("%1 %2").arg(parties[i]).arg(QLocale().toString(counts[i]));
    return pieces.join(QStringLiteral("  ·  "));
}

struct PendingElection {
    QString name;
    GameScreen screen;
};

std::optional<PendingElection> pendingElection(const sim::Campaign& game)
{
    if (game.month >= game.houseDue || (game.month >= game.federalDue && game.houseMonth != game.month))
        return PendingElection{QStringLiteral("理想国众议院选举"), GameScreen::RepublicElection};
    if (game.month >= game.federalDue)
        return PendingElection{QStringLiteral("联邦国会改选"), GameScreen::FederalElection};
    if (game.month >= game.presidentDue)
        return PendingElection{QStringLiteral("理想国总统选举"), GameScreen::RepublicElection};
    return std::nullopt;
}

} // namespace

CampaignViews::CampaignViews(Save save, Navigate navigate, OpenSymbol openSymbol, const QStringList& memberNames,
                             sim::LegislatureConfig legislature, const QStringList& chamberReferences)
    : game_(legislature), save_(std::move(save)), navigate_(std::move(navigate)), openSymbol_(std::move(openSymbol)),
      members_(memberNames), chamberReferences_(chamberReferences)
{
    QSettings settings;
    for (const auto* key : {"campaign/session-v4", "campaign/session-v3", "campaign/session-v2"}) {
        const auto stored = settings.value(key).toString();
        if (!stored.isEmpty() && game_.decode(stored.toStdString()))
            break;
    }
}

QWidget* CampaignViews::make(GameScreen screen)
{
    switch (screen) {
    case GameScreen::FederalHome: return overview(true);
    case GameScreen::RepublicHome: return overview(false);
    case GameScreen::FederalElection: return elections(true);
    case GameScreen::RepublicElection: return elections(false);
    case GameScreen::FederalParliament: return parliament(true);
    case GameScreen::RepublicParliament: return parliament(false);
    case GameScreen::Cabinet: return cabinet();
    }
    return nullptr;
}

void CampaignViews::log(const QString& refs, const QString& event, const QString& detail)
{
    QSettings settings;
    settings.setValue("campaign/session-v4", QString::fromStdString(game_.encode()));
    settings.sync();
    save_(refs, event, calendar(game_.month) + " · " + detail);
    refresh();
}

void CampaignViews::refresh()
{
    for (const auto& update : updates_)
        update();
}

QWidget* CampaignViews::overview(bool federal)
{
    const auto page = panel(federal ? QStringLiteral("联邦同盟") : QStringLiteral("理想国"),
        federal ? QStringLiteral("Federal Union  /  联邦首都罗马  /  9 个加盟州")
                : QStringLiteral("The Republic  /  联邦核心加盟州  /  州首都雅典"));
    auto* summary = text({}, "result");
    page.layout->addWidget(summary);
    page.layout->addWidget(federal
        ? symbolPreviews({Symbol::FederalFlag, Symbol::FederalPresidentEmblem, Symbol::FederalPresidentFlag}, openSymbol_)
        : symbolPreviews({Symbol::RepublicFlag, Symbol::RepublicPresidentEmblem, Symbol::RepublicPresidentFlag}, openSymbol_));
    auto* infoBox = group(page.layout, QStringLiteral("基本信息"));
    infoBox->setObjectName("overviewInfo");
    auto* info = new QGridLayout(infoBox);
    info->setColumnStretch(1, 1);
    info->setHorizontalSpacing(14);
    info->setVerticalSpacing(8);
    int row = 0;
    const auto addInfo = [&](const QString& heading, const QString& value) {
        auto* headingLabel = new QLabel(heading);
        auto* description = text(value);
        description->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        info->addWidget(headingLabel, row, 0, Qt::AlignLeft | Qt::AlignTop);
        info->addWidget(description, row, 1);
        ++row;
    };
    if (federal) {
        addInfo(QStringLiteral("构成"), QStringLiteral("九加盟州 · 联邦罗马专区 · 二十九海外属地"));
        addInfo(QStringLiteral("行政"), QStringLiteral("联邦总统由理想国总统兼任。理事会主席由各州行政首长按人口顺序每年轮值。"));
        addInfo(QStringLiteral("立法"), QStringLiteral("联邦国会四年一届，与联邦理事会共同立法。专属立法的理事会异议与共同立法的理事会同意适用不同程序。"));
        addInfo(QStringLiteral("司法"), QStringLiteral("联邦最高法院"));
        addInfo(QStringLiteral("加盟州"), members_.join(QStringLiteral("、")));
    } else {
        addInfo(QStringLiteral("地位"), QStringLiteral("联邦同盟加盟州；州内实行单一制。"));
        addInfo(QStringLiteral("区划"), QStringLiteral("8 大区 · 85 个列名省 · 42 广域市。模拟另设巴黎省。省区为辅助行政区，县为选区。"));
        addInfo(QStringLiteral("行政"), QStringLiteral("总统六年一届，可连任一届。由本届国民授权方式决定行政首长及组阁模式。"));
        addInfo(QStringLiteral("立法与司法"), QStringLiteral("众议院与参议院组成州议会；宪法法院、最高法院与各级法院行使州司法权。"));
    }
    QStringList system;
    for (int p = 0; p < sim::partyCount; ++p) {
        system.append(federal
            ? QStringLiteral("%1（%2）%3%").arg(parties[p], partyPositions[p]).arg(sim::federalPartyBaseline[p])
            : QStringLiteral("%1（%2）").arg(parties[p], partyPositions[p]));
    }
    addInfo(federal ? QStringLiteral("三党基础票源") : QStringLiteral("三党体系"), system.join(QStringLiteral(" · ")));
    auto* buttons = new QHBoxLayout;
    auto* election = new QPushButton(federal ? QStringLiteral("进入联邦国会改选") : QStringLiteral("开始竞选与投票"));
    auto* assembly = new QPushButton(federal ? QStringLiteral("进入联邦国会与理事会") : QStringLiteral("进入理想国议会"));
    auto* cabinet = new QPushButton(QStringLiteral("前往总理组阁"));
    buttons->addWidget(election);
    buttons->addWidget(assembly);
    if (!federal)
        buttons->addWidget(cabinet);
    buttons->addStretch();
    page.layout->addLayout(buttons);
    QObject::connect(election, &QPushButton::clicked, page.scroll, [this, federal] {
        navigate_(federal ? GameScreen::FederalElection : GameScreen::RepublicElection);
    });
    QObject::connect(assembly, &QPushButton::clicked, page.scroll, [this, federal] {
        navigate_(federal ? GameScreen::FederalParliament : GameScreen::RepublicParliament);
    });
    QObject::connect(cabinet, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::Cabinet); });
    if (federal)
        cabinet->hide();

    auto* session = new QFormLayout(group(page.layout, QStringLiteral("模拟时间线")));
    auto* timeline = text();
    auto* feedback = text({}, "result");
    auto* advance = new QPushButton(QStringLiteral("推进至下个节点（最多 6 个月）"));
    auto* nextEvent = new QPushButton;
    session->addRow(timeline);
    session->addRow(advance);
    session->addRow(nextEvent);
    session->addRow(feedback);
    QObject::connect(nextEvent, &QPushButton::clicked, page.scroll, [this] {
        if (const auto event = pendingElection(game_))
            navigate_(event->screen);
    });
    QObject::connect(advance, &QPushButton::clicked, page.scroll, [=] {
        const auto result = game_.advance();
        if (result == sim::Result::Done) {
            feedback->setText(calendar(game_.month));
            log({}, QStringLiteral("推进时间"), QStringLiteral("抵达新的模拟日期。"));
        } else {
            feedback->setText(QStringLiteral("当前有法定选举待办，完成以后才能推进。"));
        }
    });
    if (federal) {
        auto* scenario = new QComboBox;
        scenario->addItems({QStringLiteral("议会内阁制 · 组阁谈判"), QStringLiteral("直选总统 · 议会竞选"),
                            QStringLiteral("直选总统 · 共治开局")});
        auto* reset = new QPushButton(QStringLiteral("开始新剧本"));
        session->addRow(QStringLiteral("开局剧本"), scenario);
        session->addRow(reset);
        QObject::connect(reset, &QPushButton::clicked, page.scroll, [=] {
            if (QMessageBox::question(page.scroll, QStringLiteral("开始新剧本"),
                QStringLiteral("开始新剧本会替换当前进度，保留已有审查记录。")) != QMessageBox::Yes)
                return;
            const std::array<sim::Scenario, 3> starts{sim::Scenario::Assembly, sim::Scenario::Direct, sim::Scenario::Coexistence};
            game_.reset(starts[scenario->currentIndex()]);
            feedback->clear();
            log({}, QStringLiteral("新剧本"), scenario->currentText());
            navigate_(GameScreen::RepublicElection);
        });
    }
    updates_.push_back([=] {
        summary->setText(federal
            ? QStringLiteral("联邦总统  %1\n联邦国会  %2").arg(memberTitle(game_.president),
                game_.congressMonth < 0 ? QStringLiteral("等待改选，先举行理想国众议院选举") : QStringLiteral("任期始于 ") + calendar(game_.congressMonth))
            : QStringLiteral("州总统  %1\n州总理  %2\n%3").arg(memberTitle(game_.president),
                game_.premier < 0 && game_.caretaker >= 0 ? QStringLiteral("看守内阁 · ") + memberTitle(game_.caretaker) : memberTitle(game_.premier),
                styleMode(game_.currentMode)));
        timeline->setText(QStringLiteral("当前 %1\n众议院定期改选 %2  ·  联邦国会改选 %3  ·  总统选举 %4")
            .arg(calendar(game_.month), calendar(game_.houseDue), calendar(game_.federalDue), calendar(game_.presidentDue)));
        const auto event = pendingElection(game_);
        advance->setEnabled(!event);
        nextEvent->setVisible(event.has_value());
        if (event)
            nextEvent->setText(QStringLiteral("待办：%1").arg(event->name));
    });
    page.layout->addStretch();
    return page.scroll;
}

QWidget* CampaignViews::elections(bool federal)
{
    const auto page = panel(federal ? QStringLiteral("联邦国会改选") : QStringLiteral("理想国选举模拟"),
        federal ? QStringLiteral("按联邦第 17–18 条，各州公民院改选后，新届议员兼任联邦议员。州提前改选时，本届联邦席位仍以登记名单为准。")
                : QStringLiteral("各大区按配置公民人口除以 45 万计算众议员席位，余数舍去。参议院席位另计。"));
    auto* current = text({}, "result");
    auto* feedback = text({}, "result");
    page.layout->addWidget(current);
    if (federal) {
        const int totalRow = members_.size();
        auto* votes = table({QStringLiteral("加盟州"), QStringLiteral("国会席位"), QStringLiteral("党团分布")}, totalRow + 1);
        votes->setObjectName("federalDelegations");
        votes->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        page.layout->addWidget(votes);
        auto* renew = new QPushButton(QStringLiteral("登记州议员并组成新一届联邦国会"));
        auto* go = new QPushButton(QStringLiteral("前往理想国众议院选举"));
        auto* electOthers = new QPushButton(QStringLiteral("举行其余加盟州公民院改选"));
        page.layout->addWidget(go);
        page.layout->addWidget(electOthers);
        page.layout->addWidget(renew);
        page.layout->addWidget(feedback);
        QObject::connect(go, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::RepublicElection); });
        QObject::connect(electOthers, &QPushButton::clicked, page.scroll, [=] {
            const auto result = game_.electOtherHouses();
            feedback->setText(message(result));
            if (result == sim::Result::Done)
                log("FU.17", QStringLiteral("加盟州公民院同步改选"), QStringLiteral("已产生其余加盟州的新届公民院。"));
        });
        QObject::connect(renew, &QPushButton::clicked, page.scroll, [=] {
            const auto result = game_.renewCongress();
            feedback->setText(result == sim::Result::PendingEvent
                ? QStringLiteral("请先举行理想国众议院和其余加盟州公民院的本轮改选。") : message(result));
            if (result == sim::Result::Done)
                log("FU.17–18", QStringLiteral("联邦国会换届"), QStringLiteral("已固定本届联邦席位。"));
        });
        updates_.push_back([=] {
            const bool forecast = game_.congressMonth < 0;
            const bool due = game_.month >= game_.federalDue;
            const bool coreReady = game_.houseMonth == game_.month;
            const bool othersReady = game_.otherHouseMonth == game_.month;
            electOthers->setEnabled(due && !othersReady);
            renew->setEnabled(due && coreReady && othersReady);
            current->setText(QStringLiteral("当前 %1  ·  联邦改选 %2\n%3%4")
                .arg(calendar(game_.month), calendar(game_.federalDue),
                     forecast ? QStringLiteral("下表为改选预测，待各州新届议员产生后登记。")
                              : QStringLiteral("下表为本届联邦国会席位。"),
                     due ? QStringLiteral("\n本轮就绪状态　理想国：%1　其余加盟州：%2")
                               .arg(coreReady ? QStringLiteral("已改选") : QStringLiteral("待改选"),
                                    othersReady ? QStringLiteral("已改选") : QStringLiteral("待改选")) : QString{}));
            sim::Parties totalSeats{};
            for (int i = 0; i < totalRow; ++i) {
                const auto seats = forecast ? game_.forecastFederalDelegation(i) : game_.federalDelegation(i);
                put(votes, i, 0, members_[i]);
                put(votes, i, 1, QString::number(sim::total(seats)));
                put(votes, i, 2, tally(seats));
                for (int column = 0; column < votes->columnCount(); ++column)
                    votes->item(i, column)->setToolTip(chamberReferences_.value(i));
                for (int p = 0; p < sim::partyCount; ++p)
                    totalSeats[p] += seats[p];
            }
            put(votes, totalRow, 0, forecast ? QStringLiteral("全联邦预测") : QStringLiteral("全联邦合计"));
            put(votes, totalRow, 1, QString::number(sim::total(totalSeats)));
            put(votes, totalRow, 2, tally(totalSeats));
            votes->setMinimumHeight(votes->horizontalHeader()->height()
                                    + votes->verticalHeader()->length() + votes->frameWidth() * 2 + 8);
        });
    } else {
        page.layout->addWidget(symbolPreviews({Symbol::RepublicPresidentFlag, Symbol::RepublicPresidentEmblem}, openSymbol_));
        auto* form = new QFormLayout(group(page.layout, QStringLiteral("众议院竞选")));
        auto* party = partyPicker();
        auto* region = partyPicker(regions);
        auto* spend = new QPushButton(QStringLiteral("在该大区投入 1 竞选点"));
        auto* threshold = new QComboBox;
        threshold->addItems({QStringLiteral("现行 10% · VII.ii"), QStringLiteral("对照 5% · III.xxvi")});
        auto* referendum = spin(100, game_.referendum);
        referendum->setSuffix("%");
        auto* house = new QPushButton(QStringLiteral("举行众议院选举"));
        auto* next = new QPushButton(QStringLiteral("完成选举后前往总理组阁"));
        auto* forecast = new QCheckBox(QStringLiteral("查看下次选举席位预测"));
        forecast->setChecked(true);
        form->addRow(QStringLiteral("竞选党派"), party);
        form->addRow(QStringLiteral("动员大区"), region);
        form->addRow(spend);
        form->addRow(QStringLiteral("预测采用的门槛"), threshold);
        form->addRow(QStringLiteral("附加案赞成（仅定期选举）"), referendum);
        form->addRow(house);
        form->addRow(next);
        form->addRow(forecast);
        page.layout->addWidget(feedback);
        QStringList headers{QStringLiteral("大区")};
        headers.append(parties);
        auto* results = table(headers, sim::regionCount);
        results->setObjectName("republicPartySeats");
        page.layout->addWidget(results);
        QObject::connect(next, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::Cabinet); });
        QObject::connect(spend, &QPushButton::clicked, page.scroll, [=] {
            game_.player = party->currentIndex();
            const auto result = game_.campaignIn(region->currentIndex());
            feedback->setText(message(result));
            if (result == sim::Result::Done)
                log({}, QStringLiteral("大区竞选"), region->currentText() + " · " + party->currentText());
        });
        QObject::connect(house, &QPushButton::clicked, page.scroll, [=] {
            game_.player = party->currentIndex();
            const auto result = game_.electHouse(referendum->value(), sim::republicAdmissionPercent);
            feedback->setText(message(result));
            if (result == sim::Result::Done)
                log("FU.17–18 / TR.II.ii / TR.III.vii", QStringLiteral("理想国众议院换届"), tally(game_.election.house));
        });
        auto* presidential = new QFormLayout(group(page.layout, QStringLiteral("总统选举")));
        auto* federalLean = partyPicker();
        auto* transfer = spin(100, 50);
        transfer->setSuffix("%");
        auto* raceResult = text({}, "result");
        auto* preview = new QPushButton(QStringLiteral("预览计票"));
        auto* elect = new QPushButton(QStringLiteral("举行总统选举并确认结果"));
        auto* clock = new QPushButton(QStringLiteral("推进 6 个月或抵达下个选举"));
        auto* federalLink = new QPushButton(QStringLiteral("前往联邦国会改选"));
        presidential->addRow(QStringLiteral("其他加盟州选民偏好 / 排序优先"), federalLean);
        presidential->addRow(QStringLiteral("直选决选流向首轮领先者"), transfer);
        presidential->addRow(preview);
        presidential->addRow(elect);
        presidential->addRow(raceResult);
        page.layout->addWidget(clock);
        page.layout->addWidget(federalLink);
        auto previewRace = [=] {
            const auto race = game_.previewPresident(transfer->value(), federalLean->currentIndex());
            if (!race.valid) {
                raceResult->setText(QStringLiteral("请先完成本剧本首次理想国众议院选举。"));
                return;
            }
            auto outcome = styleMode(game_.nextMode) + "\n" + tally(race.first);
            if (race.finalistA >= 0) {
                outcome += QStringLiteral("\n决选票数：%1 %2，%3 %4")
                    .arg(leaders[race.finalistA]).arg(race.finalA).arg(leaders[race.finalistB]).arg(race.finalB);
            }
            outcome += race.winner < 0 ? QStringLiteral("\n平票或尚无胜者。") : QStringLiteral("\n胜者：") + memberTitle(race.winner);
            raceResult->setText(outcome);
        };
        QObject::connect(preview, &QPushButton::clicked, page.scroll, previewRace);
        QObject::connect(elect, &QPushButton::clicked, page.scroll, [=] {
            previewRace();
            const auto result = game_.electPresident(transfer->value(), federalLean->currentIndex());
            if (result != sim::Result::Done)
                raceResult->setText(raceResult->text() + "\n" + message(result));
            else
                log("FU.1 / FU.9 / TR.II.i–ii", QStringLiteral("总统选举"), raceResult->text());
        });
        QObject::connect(clock, &QPushButton::clicked, page.scroll, [=] {
            const auto result = game_.advance();
            feedback->setText(result == sim::Result::Done ? calendar(game_.month) : QStringLiteral("请先完成当期众议院、联邦国会或总统选举。"));
            if (result == sim::Result::Done)
                log({}, QStringLiteral("推进时间"), calendar(game_.month));
        });
        QObject::connect(federalLink, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::FederalElection); });
        const auto refreshElection = [=] {
            current->setText(QStringLiteral("当前 %1  ·  剩余竞选点 %2  ·  接下来总统选举 %3\n%4")
                .arg(calendar(game_.month)).arg(game_.points).arg(calendar(game_.presidentDue),
                    game_.houseMonth < 0 ? QStringLiteral("席位表为开局预测") : QStringLiteral("本届众议院：") + tally(game_.election.house)));
            if (party->currentIndex() != game_.player)
                party->setCurrentIndex(game_.player);
            party->setEnabled(game_.points == 8);
            referendum->setEnabled(game_.month >= game_.houseDue);
            const auto prediction = forecast->isChecked()
                ? game_.forecastHouse(threshold->currentIndex() == 0 ? sim::republicAdmissionPercent : 5) : game_.election;
            if (forecast->isChecked())
                current->setText(current->text() + QStringLiteral("\n按当前动员预测：") + tally(prediction.house));
            for (int i = 0; i < sim::regionCount; ++i) {
                put(results, i, 0, regions[i]);
                for (int j = 0; j < sim::partyCount; ++j)
                    put(results, i, j + 1, QString::number(prediction.regionSeats[i][j]));
            }
        };
        updates_.push_back(refreshElection);
        QObject::connect(forecast, &QCheckBox::toggled, page.scroll, refreshElection);
        QObject::connect(threshold, qOverload<int>(&QComboBox::currentIndexChanged), page.scroll, refreshElection);
        QObject::connect(party, qOverload<int>(&QComboBox::currentIndexChanged), page.scroll, [=](int index) {
            if (game_.points != 8 || index < 0)
                return;
            game_.player = index;
            refreshElection();
        });
        page.layout->addWidget(text(QStringLiteral("理想国正式改选按宪法修正案 VII.ii 的 10% 门槛执行。预测可对照 III.xxvi 的 5%。三党均可竞选；默认票源下，社会党未达到进入两院的门槛。"), "muted"));
    }
    page.layout->addStretch();
    return page.scroll;
}

QWidget* CampaignViews::parliament(bool federal)
{
    const auto page = panel(federal ? QStringLiteral("联邦国会与联邦理事会") : QStringLiteral("理想国议会"),
        federal ? QStringLiteral("先组织国会党团支持，再按加盟州投理事会票。理事会在此剧本中按一州一票推演。")
                : QStringLiteral("按众议院和参议院分别组织支持。两院同文案、普通议案和预算案走不同路径。"));
    if (!federal)
        page.layout->addWidget(symbolPreviews({Symbol::RepublicParliamentFlag, Symbol::RepublicParliamentEmblem}, openSymbol_));
    auto* seats = table(federal
        ? QStringList{QStringLiteral("党团"), QStringLiteral("理想国双重议员"), QStringLiteral("其他州双重议员"), QStringLiteral("联邦国会")}
        : QStringList{QStringLiteral("党团"), QStringLiteral("众议院"), QStringLiteral("直选参议员"), QStringLiteral("间选参议员")},
        sim::partyCount);
    page.layout->addWidget(seats);
    auto* proposal = new QFormLayout(group(page.layout, QStringLiteral("议案推演")));
    auto* title = new QLineEdit;
    title->setPlaceholderText(federal ? QStringLiteral("例如：跨州电网预算") : QStringLiteral("例如：地方预算拨款"));
    auto* category = new QComboBox;
    auto* feedback = text({}, "result");
    const Bloc lower(3);
    const Bloc upper(5);
    proposal->addRow(QStringLiteral("案名"), title);
    proposal->addRow(QStringLiteral("议案类型"), category);
    proposal->addRow(federal ? QStringLiteral("联邦国会赞成党团") : QStringLiteral("众议院赞成党团"), lower.widget);
    auto* federalOverride = new QCheckBox(QStringLiteral("理事会提出异议后，由同一国会多数驳回异议"));
    auto* houseOverride = new QCheckBox(QStringLiteral("参议院反对时，众议院以同一支持阵容复议原案"));
    std::vector<QCheckBox*> stateVote;
    if (federal) {
        category->addItems({QStringLiteral("专属立法 · 理事会异议权"), QStringLiteral("共同立法或涉州财政 · 理事会同意")});
        auto* rollCall = new QWidget;
        auto* grid = new QGridLayout(rollCall);
        grid->setContentsMargins(0, 0, 0, 0);
        for (int i = 0; i < members_.size(); ++i) {
            auto* state = new QCheckBox(members_[i]);
            state->setChecked(i < 5);
            grid->addWidget(state, i / 3, i % 3);
            stateVote.push_back(state);
        }
        proposal->addRow(QStringLiteral("赞成议案的州理事"), rollCall);
        proposal->addRow(federalOverride);
        houseOverride->hide();
        upper.widget->setParent(page.scroll);
        upper.widget->hide();
    } else {
        category->addItems({QStringLiteral("常规法案"), QStringLiteral("绝对双轨 · 两院通过同一文本"), QStringLiteral("预算与供应 · 众议院主审")});
        proposal->addRow(QStringLiteral("参议院赞成党团"), upper.widget);
        proposal->addRow(houseOverride);
        federalOverride->hide();
    }
    if (federal)
        houseOverride->setParent(page.scroll);
    else
        federalOverride->setParent(page.scroll);
    auto* execute = new QPushButton(QStringLiteral("举行表决"));
    auto* subtitle = text();
    proposal->addRow(subtitle);
    proposal->addRow(execute);
    proposal->addRow(feedback);

    updates_.push_back([=] {
        sim::Parties others{};
        for (int s = 1; s < members_.size(); ++s) {
            const auto delegation = game_.federalDelegation(s);
            for (int p = 0; p < sim::partyCount; ++p)
                others[p] += delegation[p];
        }
        for (int p = 0; p < sim::partyCount; ++p) {
            put(seats, p, 0, parties[p]);
            put(seats, p, 1, QString::number(federal ? game_.federalHouse[p] : game_.election.house[p]));
            put(seats, p, 2, QString::number(federal ? others[p] : game_.election.directSenate[p]));
            put(seats, p, 3, QString::number(federal ? others[p] + game_.federalHouse[p] : game_.indirectSenate[p]));
        }
        subtitle->setText(federal
            ? QStringLiteral("快照日期 %1。点票结果止于立法机构；总统签署、退回及复议可在「正式法案流程」继续单独演练。")
                .arg(game_.congressMonth < 0 ? QStringLiteral("尚未改选") : calendar(game_.congressMonth))
            : QStringLiteral("本届样本以两院选任议员全员出席推演。预算审议及普通法案复议以众议院为主。"));
    });
    QObject::connect(execute, &QPushButton::clicked, page.scroll, [=] {
        if (title->text().trimmed().isEmpty()) {
            feedback->setText(QStringLiteral("请先填写案名。"));
            return;
        }
        QString result;
        QString counts;
        if (federal) {
            if (game_.congressMonth < 0) {
                feedback->setText(QStringLiteral("先完成联邦国会改选。"));
                return;
            }
            sim::Parties congress{};
            for (int s = 0; s < members_.size(); ++s) {
                const auto delegation = game_.federalDelegation(s);
                for (int p = 0; p < sim::partyCount; ++p)
                    congress[p] += delegation[p];
            }
            int councilYes = 0;
            for (const auto* state : stateVote)
                councilYes += state->isChecked() ? 1 : 0;
            const law::Vote vote{sim::support(congress, lower.mask()), sim::total(congress)};
            const law::Vote council{councilYes, static_cast<int>(members_.size())};
            const bool common = category->currentIndex() == 1;
            auto bill = law::FederalBill(common ? law::BillKind::CouncilConsent : law::BillKind::FederalExclusive);
            bill.congress(0, vote);
            const bool objection = !common && !council.reaches(law::Threshold::Majority);
            if (bill.stage() == law::Stage::Council)
                bill.council(common || objection ? 1 : 31, council, common || objection);
            if (bill.stage() == law::Stage::CongressOverride && federalOverride->isChecked())
                bill.congress(2, vote);
            const bool passed = bill.stage() == law::Stage::President;
            result = passed ? QStringLiteral("两机构程序完成，待联邦总统签署")
                : bill.stage() == law::Stage::CongressOverride ? QStringLiteral("理事会异议已提出，等待国会复议")
                : QStringLiteral("议案未通过立法审议");
            counts = QStringLiteral("国会 %1/%2 · 理事会 %3/%4").arg(vote.yes).arg(vote.total).arg(council.yes).arg(council.total);
            game_.recordFederalBill(passed && (lower.mask() & (1 << game_.player)));
        } else {
            if (game_.houseMonth < 0) {
                feedback->setText(QStringLiteral("先举行理想国众议院选举。"));
                return;
            }
            const auto vote = game_.stateBill(static_cast<sim::BillKind>(category->currentIndex()), lower.mask(), upper.mask(),
                houseOverride->isChecked());
            switch (vote) {
            case sim::BillStatus::HouseRejected: result = QStringLiteral("众议院未通过"); break;
            case sim::BillStatus::SenateRejected: result = QStringLiteral("绝对双轨案缺少参议院同意"); break;
            case sim::BillStatus::Reconsideration: result = QStringLiteral("参议院反对，等待众议院复议"); break;
            case sim::BillStatus::Passed: result = QStringLiteral("议会审议通过，待州总统签署"); break;
            }
            const auto senate = game_.senate();
            counts = QStringLiteral("众议院 %1/%2 · 参议院 %3/%4").arg(sim::support(game_.election.house, lower.mask()))
                .arg(sim::total(game_.election.house)).arg(sim::support(senate, upper.mask())).arg(sim::total(senate));
        }
        const auto note = title->text().trimmed() + " · " + result + "\n" + counts;
        feedback->setText(note);
        log(federal ? "FU.10 / FU.13–15" : "TR.III.viii / TR.III.xvi", result, note);
    });
    page.layout->addStretch();
    return page.scroll;
}

QWidget* CampaignViews::cabinet()
{
    const auto page = panel(QStringLiteral("理想国总理与组阁"),
        QStringLiteral("先定组阁途径，再组织票数、推举总理和完成任命。如果多数改变，可发起不信任案。"));
    page.layout->addWidget(symbolPreviews({Symbol::RepublicPremierFlag, Symbol::RepublicPremierEmblem}, openSymbol_));
    auto* current = text({}, "result");
    auto* feedback = text({}, "result");
    page.layout->addWidget(current);
    auto* senateForm = new QFormLayout(group(page.layout, QStringLiteral("直选参议员是否共同组阁")));
    auto* elapsed = spin(30, 3);
    auto* senateYes = spin(56, 31);
    auto* senateChoice = new QComboBox;
    senateChoice->addItems({QStringLiteral("表决参与组阁"), QStringLiteral("拒绝参加或逾期")});
    auto* decide = new QPushButton(QStringLiteral("登记直选参议员团决定"));
    senateForm->addRow(QStringLiteral("众议院开会后（日）"), elapsed);
    senateForm->addRow(QStringLiteral("赞成 / 全体 56 席"), senateYes);
    senateForm->addRow(QStringLiteral("决议"), senateChoice);
    senateForm->addRow(decide);
    auto* formation = new QFormLayout(group(page.layout, QStringLiteral("总理选举与任命")));
    auto* candidate = partyPicker(leaders);
    const Bloc coalition(3);
    const QStringList agendas{QStringLiteral("人民党 · 控制公共支出"), QStringLiteral("复兴欧洲 · 改善公共服务"),
                              QStringLiteral("社会党 · 扩大社会保障")};
    Bloc concessions(2);
    for (int i = 0; i < sim::partyCount; ++i)
        concessions.options[i]->setText(agendas[i]);
    auto* preview = text();
    auto* nominate = new QPushButton(QStringLiteral("总统提名并启动众议院信任投票"));
    auto* appoint = new QPushButton(QStringLiteral("总统任命"));
    auto* refuse = new QPushButton(QStringLiteral("总统拒绝任命"));
    formation->addRow(QStringLiteral("总理候选人"), candidate);
    formation->addRow(QStringLiteral("支持组阁的党团"), coalition.widget);
    formation->addRow(QStringLiteral("联合组阁承诺"), concessions.widget);
    formation->addRow(text(QStringLiteral("候选人本党自动支持；每个加入的其他党团需要一项对应的政策承诺，最多可签两项。")));
    formation->addRow(preview);
    formation->addRow(nominate);
    formation->addRow(appoint);
    formation->addRow(refuse);
    page.layout->addWidget(feedback);
    auto* confidence = new QFormLayout(group(page.layout, QStringLiteral("不信任案与提前改选")));
    auto* chamber = new QComboBox;
    chamber->addItems({QStringLiteral("众议院"), QStringLiteral("直选参议员团")});
    auto* remove = new QPushButton(QStringLiteral("以所选党团表决不信任案"));
    auto* waiting = spin(365, 21);
    auto* exceptional = new QCheckBox(QStringLiteral("已核对总理请求、相关协商与宪法对解散的限制"));
    auto* early = new QPushButton(QStringLiteral("举行众议院提前选举"));
    confidence->addRow(QStringLiteral("表决机构"), chamber);
    confidence->addRow(remove);
    confidence->addRow(QStringLiteral("未产生继任总理的天数"), waiting);
    confidence->addRow(exceptional);
    confidence->addRow(early);
    auto* endFeedback = text({}, "result");
    confidence->addRow(endFeedback);
    const auto refreshVotes = [=] {
        const auto mask = coalition.mask();
        preview->setText(QStringLiteral("票数估算 · 众议院 %1/%2 · 直选参议员团 %3/%4")
            .arg(sim::support(game_.election.house, mask)).arg(sim::total(game_.election.house))
            .arg(sim::support(game_.election.directSenate, mask)).arg(sim::total(game_.election.directSenate)));
    };
    for (auto* option : coalition.options)
        QObject::connect(option, &QCheckBox::toggled, page.scroll, refreshVotes);
    QObject::connect(decide, &QPushButton::clicked, page.scroll, [=] {
        const auto result = game_.chooseSenate(senateChoice->currentIndex() == 0, senateYes->value(), elapsed->value());
        feedback->setText(message(result));
        if (result == sim::Result::Done)
            log("TR.III.lii.i–iii", QStringLiteral("参议员组阁决定"), game_.senateChoice == sim::SenateChoice::Joint
                ? QStringLiteral("参众联合组阁，本届绑定。") : QStringLiteral("众议院单独组阁。"));
    });
    QObject::connect(nominate, &QPushButton::clicked, page.scroll, [=] {
        const auto pledged = concessions.mask();
        const auto partners = coalition.mask() & ~(1 << candidate->currentIndex());
        if ((pledged & partners) != partners || sim::support({1, 1, 1}, pledged) > 2) {
            feedback->setText(QStringLiteral("请确认每个联盟伙伴的政策承诺，最多签两项。"));
            return;
        }
        const auto result = game_.nominatePremier(candidate->currentIndex(), coalition.mask(), pledged);
        feedback->setText(message(result));
        if (result == sim::Result::Done) {
            QStringList backers;
            QStringList promises;
            for (int i = 0; i < agendas.size(); ++i) {
                if (coalition.mask() & (1 << i))
                    backers.append(parties[i]);
                if (pledged & (1 << i))
                    promises.append(agendas[i]);
            }
            log("TR.III.xiii / TR.III.lii", QStringLiteral("总理人选获多数"), memberTitle(game_.nominee)
                + QStringLiteral("\n支持党团：") + backers.join(QStringLiteral("、"))
                + QStringLiteral("\n承诺：") + promises.join(QStringLiteral("、")));
        }
    });
    QObject::connect(appoint, &QPushButton::clicked, page.scroll, [=] {
        const auto result = game_.appointPremier(false);
        feedback->setText(message(result));
        if (result == sim::Result::Done)
            log("TR.II.ix / TR.III.lii", QStringLiteral("总理正式就任"), memberTitle(game_.premier));
    });
    QObject::connect(refuse, &QPushButton::clicked, page.scroll, [=] {
        const auto result = game_.appointPremier(true);
        feedback->setText(message(result));
        if (result == sim::Result::Done)
            log("TR.III.lii.ii–iii", QStringLiteral("总统拒绝任命"), QStringLiteral("累计 %1 次").arg(game_.refusedAppointments));
    });
    QObject::connect(remove, &QPushButton::clicked, page.scroll, [=] {
        const auto result = game_.noConfidence(candidate->currentIndex(), coalition.mask(), chamber->currentIndex() == 1);
        endFeedback->setText(message(result));
        if (result == sim::Result::Done)
            log("TR.III.xiv / TR.III.lii", QStringLiteral("不信任案通过"), QStringLiteral("现任总理：") + memberTitle(game_.premier));
    });
    QObject::connect(early, &QPushButton::clicked, page.scroll, [=] {
        const auto result = exceptional->isChecked() ? game_.earlyElection(waiting->value(), sim::republicAdmissionPercent) : sim::Result::Invalid;
        endFeedback->setText(message(result));
        if (result == sim::Result::Done)
            log("FU.18 / TR.III.xxiv / TR.III.lii", QStringLiteral("众议院提前改选"),
                QStringLiteral("总统产生模式、定期换届日期与本届联邦国会席次保持。"));
    });
    updates_.push_back([=] {
        const bool assembly = game_.currentMode == sim::Mode::Assembly;
        const bool pending = game_.senateChoice == sim::SenateChoice::Pending;
        const bool joint = game_.senateChoice == sim::SenateChoice::Joint;
        current->setText(styleMode(game_.currentMode) + "\n" + QStringLiteral("总理：%1 · 看守状态：%2\n%3")
            .arg(memberTitle(game_.premier), game_.caretaker < 0 ? QStringLiteral("无") : memberTitle(game_.caretaker),
                !assembly ? QStringLiteral("总统提名，以众议院信任票确认")
                    : pending ? QStringLiteral("待直选参议员团作出组阁决定")
                    : joint ? QStringLiteral("参众联合组阁，本届绑定") : QStringLiteral("众议院单独组阁")));
        decide->setEnabled(assembly && pending && game_.houseMonth >= 0);
        nominate->setEnabled(game_.houseMonth >= 0 && game_.premier < 0 && game_.nominee < 0);
        nominate->setText(!assembly ? QStringLiteral("总统提名并启动众议院信任投票")
            : joint ? QStringLiteral("联合组阁会议选举总理") : QStringLiteral("众议院选举总理"));
        appoint->setEnabled(game_.nominee >= 0);
        appoint->setText(game_.refusedAppointments >= 2 ? QStringLiteral("议会确认任命") : QStringLiteral("总统任命"));
        refuse->setEnabled(assembly && game_.nominee >= 0 && game_.refusedAppointments < 2);
        remove->setEnabled(game_.premier >= 0);
        chamber->setEnabled(assembly && joint);
        if (!chamber->isEnabled())
            chamber->setCurrentIndex(0);
        refreshVotes();
    });
    page.layout->addStretch();
    return page.scroll;
}
