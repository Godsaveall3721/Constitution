#include "campaign_view.h"
#include "form_input.h"
#include "rules.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

namespace {

const QStringList parties{QStringLiteral("人民党"), QStringLiteral("复兴欧洲"), QStringLiteral("社会党")};
const QStringList partyPositions{QStringLiteral("右派"), QStringLiteral("中间派"), QStringLiteral("左派")};
const QStringList regions{QStringLiteral("高卢–法兰西"), QStringLiteral("莱茵–日耳曼"),
                          QStringLiteral("奥匈–多瑙河"), QStringLiteral("波兰–立陶宛"),
                          QStringLiteral("斯堪的纳维亚–卡尔马"), QStringLiteral("伊比利亚"),
                          QStringLiteral("亚平宁–希腊"), QStringLiteral("英格兰–凯尔特")};
const std::array<QString, sim::candidateCount> people{
    QStringLiteral("卢卡·斯泰因"), QStringLiteral("伊莲娜·瓦雷"), QStringLiteral("玛雅·索伦"),
    QStringLiteral("玛尔塔·科瓦奇"), QStringLiteral("阿德里安·莫罗"), QStringLiteral("露西亚·贝里尼"),
    QStringLiteral("海因里希·芬克"), QStringLiteral("安娜·林德霍尔姆"), QStringLiteral("拉乌尔·门德斯"),
    QStringLiteral("索菲娅·德拉克鲁斯"), QStringLiteral("马雷克·诺瓦克"), QStringLiteral("莉迪娅·马林"),
    QStringLiteral("维克托·赫尔曼"), QStringLiteral("卡特琳娜·彼得罗娃"), QStringLiteral("伊莎贝尔·杜桑"),
};

QString memberTitle(int id)
{
    const int party = sim::candidateParty(id);
    return party < 0 ? QStringLiteral("待任命") : people[id] + " · " + parties[party];
}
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

class OfficeBackdrop final : public QWidget {
public:
    explicit OfficeBackdrop(Symbol emblem)
    {
        setObjectName("officeBackdrop");
        fade_.setDuration(420);
        fade_.setEasingCurve(QEasingCurve::OutCubic);
        fade_.setStartValue(0.0);
        fade_.setEndValue(0.14);
        connect(&fade_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            opacity_ = value.toReal();
            update();
        });
        setEmblem(emblem);
    }

    void setEmblem(Symbol emblem)
    {
        if (symbol_ == emblem)
            return;
        symbol_ = emblem;
        auto image = symbolThumbnail(emblem, QSize(640, 640)).toImage();
        if (!image.isNull() && !image.hasAlphaChannel()) {
            // Current crest artwork has a near-uniform paper backdrop. Remove the
            // matte from this display copy so it leaves no square on the page.
            const QRgb paper = image.pixel(0, 0);
            if (std::min({qRed(paper), qGreen(paper), qBlue(paper)}) >= 210) {
                image = image.convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; y < image.height(); ++y) {
                    auto* pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
                    for (int x = 0; x < image.width(); ++x) {
                        const QRgb ink = pixels[x];
                        const int distance = std::max({std::abs(qRed(ink) - qRed(paper)),
                            std::abs(qGreen(ink) - qGreen(paper)), std::abs(qBlue(ink) - qBlue(paper))});
                        pixels[x] = qRgba(qRed(ink), qGreen(ink), qBlue(ink), qBound(0, (distance - 8) * 16, 255));
                    }
                }
            }
        }
        watermark_ = QPixmap::fromImage(image);
        if (isVisible())
            reveal();
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        reveal();
    }

    void hideEvent(QHideEvent* event) override
    {
        fade_.stop();
        QWidget::hideEvent(event);
    }

    void paintEvent(QPaintEvent* event) override
    {
        QWidget::paintEvent(event);
        const int extent = qMin(430, width() - 48);
        if (extent <= 0 || watermark_.isNull() || opacity_ == 0)
            return;
        const auto size = watermark_.size().scaled(QSize(extent, extent), Qt::KeepAspectRatio);
        const int top = qBound(24, (height() - size.height()) / 2, 235);
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(opacity_);
        painter.drawPixmap(QRect(QPoint((width() - size.width()) / 2, top), size), watermark_);
    }

private:
    void reveal()
    {
        fade_.stop();
        opacity_ = 0;
        fade_.start();
        update();
    }

    std::optional<Symbol> symbol_;
    QPixmap watermark_;
    QVariantAnimation fade_;
    qreal opacity_ = 0;
};

struct Page {
    QScrollArea* scroll;
    QVBoxLayout* layout;
    OfficeBackdrop* backdrop;
};

Page panel(const QString& title, const QString& subtitle, std::optional<Symbol> emblem = {})
{
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* backdrop = emblem ? new OfficeBackdrop(*emblem) : nullptr;
    auto* body = backdrop ? static_cast<QWidget*>(backdrop) : new QWidget;
    scroll->setWidget(body);
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(17, 14, 17, 16);
    layout->setSpacing(12);
    layout->addWidget(text(title, "pageTitle"));
    layout->addWidget(text(subtitle, "muted"));
    return {scroll, layout, backdrop};
}

QGroupBox* group(QVBoxLayout* page, const QString& title)
{
    auto* box = new QGroupBox(title);
    page->addWidget(box);
    return box;
}

class PairedForms final : public QWidget {
public:
    explicit PairedForms(QVBoxLayout& page) : layout_(new QBoxLayout(QBoxLayout::TopToBottom, this))
    {
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(12);
        page.addWidget(this);
    }

    QFormLayout* addForm(const QString& title, int stretch)
    {
        auto* box = new QGroupBox(title);
        layout_->addWidget(box, stretch, Qt::AlignTop);
        auto* form = new QFormLayout(box);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        return form;
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        layout_->setDirection(event->size().width() >= 990 ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    }

private:
    QBoxLayout* layout_;
};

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

    void select(int mask) const
    {
        for (int i = 0; i < sim::partyCount; ++i)
            options[i]->setChecked((mask & (1 << i)) != 0);
    }
};

QComboBox* partyPicker(const QStringList& labels = parties)
{
    auto* box = new QComboBox;
    box->addItems(labels);
    return box;
}

QComboBox* candidatePicker(int party = -1)
{
    auto* box = new QComboBox;
    for (int id = 0; id < static_cast<int>(people.size()); ++id) {
        if (party < 0 || sim::candidateParty(id) == party)
            box->addItem(party < 0 ? memberTitle(id) : people[id], id);
    }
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

struct AgendaTopic {
    const char* proposal;
    const char* situation;
    int category;
};

const AgendaTopic& monthlyTopic(bool federal, int month)
{
    static constexpr AgendaTopic federation[] = {
        {"跨州灾害互助预算案", "多个加盟州请求共用应急仓库，理事会关注费用分摊。", 1},
        {"联邦邮政网络更新案", "海外属地反映邮件积压，国会准备审查航线与资费。", 0},
        {"联邦港口数据公开案", "港口之间的货运信息格式各异，商会要求统一查询。", 0},
        {"跨州电网备用容量案", "电力调度机构要求建立备用容量，受益与出资范围有争议。", 1},
        {"联邦机关采购公开案", "数个党团要求公开大型采购的评审与合同变更。", 0},
        {"跨州学历互认框架案", "毕业生要求减少跨州就业手续，各州代表讨论监管责任。", 1},
        {"联邦档案数字化案", "议会希望在开放历史档案的同时保护个人资料。", 0},
        {"海外公共服务协作案", "岛屿代表请求协调公共服务航线和联合采购。", 1},
    };
    static constexpr AgendaTopic republic[] = {
        {"地方铁路运营案", "地方列车减班，居民和运营单位对最低服务标准意见不一。", 0},
        {"州政府基层医院预算案", "基层医院等待拨款，议会应讨论资金优先顺序。", 2},
        {"大区议会选举法修订案", "地方议会请求厘清候选登记期限和公开计票要求。", 1},
        {"社区供水检修案", "数个省区报告管网老化，居民要求公布检修排期。", 0},
        {"历史街区维护预算案", "地方政府提交历史建筑维修清单，预算委员会要求逐项复核。", 2},
        {"省市行政听证程序案", "商户与住户希望在规划决定前获得公开听证。", 0},
        {"省区财政资料公开案", "多个党团要求统一公开地方财政和决算资料。", 0},
        {"公共图书馆网络预算案", "偏远公社希望共享馆藏，议会正在比较建设方案。", 2},
    };
    return federal ? federation[month % std::size(federation)] : republic[month % std::size(republic)];
}

QString politicalActionName(sim::PoliticalAction action)
{
    switch (action) {
    case sim::PoliticalAction::Address: return QStringLiteral("总统已发表政策讲话");
    case sim::PoliticalAction::Consult: return QStringLiteral("总统已召集磋商");
    case sim::PoliticalAction::Hearing: return QStringLiteral("议会已举行公开听证");
    case sim::PoliticalAction::Negotiate: return QStringLiteral("议会已举行跨党团协商");
    case sim::PoliticalAction::None: return {};
    }
    return {};
}

QString billReferences(bool federal)
{
    return federal ? QStringLiteral("FU.10 / FU.13–15") : QStringLiteral("TR.II.x / TR.III.viii / TR.III.xvi / TR.III.xli");
}

} // namespace

QWidget* CampaignViews::make(GameScreen screen, const QString& population)
{
    switch (screen) {
    case GameScreen::FederalHome: return overview(true, population);
    case GameScreen::RepublicHome: return overview(false, population);
    case GameScreen::FederalElection: return elections(true);
    case GameScreen::RepublicElection: return elections(false);
    case GameScreen::FederalParliament: return parliament(true);
    case GameScreen::RepublicParliament: return parliament(false);
    case GameScreen::FederalPresident: return presidency(true);
    case GameScreen::RepublicPresident: return presidency(false);
    case GameScreen::Government: return government();
    case GameScreen::Count: break;
    }
    return nullptr;
}

void CampaignViews::log(const QString& refs, const QString& event, const QString& detail)
{
    recordCheckpoint(true);
    saveProgress();
    save_(refs, event, gameDate(game_.elapsedDay()) + " · " + detail);
    refresh();
}

void CampaignViews::refresh()
{
    for (const auto& update : updates_)
        update();
    refreshClock();
}

QWidget* CampaignViews::overview(bool federal, const QString& population)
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
    addInfo(QStringLiteral("配置人口"), population);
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
    auto* president = new QPushButton(QStringLiteral("进入总统模拟"));
    buttons->addWidget(election);
    buttons->addWidget(assembly);
    buttons->addWidget(president);
    if (!federal) {
        auto* government = new QPushButton(QStringLiteral("进入政府模拟"));
        buttons->addWidget(government);
        QObject::connect(government, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::Government); });
    }
    buttons->addStretch();
    page.layout->addLayout(buttons);
    QObject::connect(election, &QPushButton::clicked, page.scroll, [this, federal] {
        navigate_(federal ? GameScreen::FederalElection : GameScreen::RepublicElection);
    });
    QObject::connect(assembly, &QPushButton::clicked, page.scroll, [this, federal] {
        navigate_(federal ? GameScreen::FederalParliament : GameScreen::RepublicParliament);
    });
    QObject::connect(president, &QPushButton::clicked, page.scroll, [this, federal] {
        navigate_(federal ? GameScreen::FederalPresident : GameScreen::RepublicPresident);
    });

    auto* session = new QFormLayout(group(page.layout, QStringLiteral("模拟时间线")));
    auto* timeline = text();
    session->addRow(timeline);
    if (federal) {
        auto* scenario = new QComboBox;
        scenario->addItems({QStringLiteral("议会内阁制 · 组阁谈判"), QStringLiteral("直选总统 · 议会竞选"),
                            QStringLiteral("直选总统 · 共治开局")});
        auto* reset = new QPushButton(QStringLiteral("开始新剧本"));
        session->addRow(QStringLiteral("开局剧本"), scenario);
        session->addRow(randomFill(page.scroll, [=] {
            scenario->setCurrentIndex(roll(0, scenario->count() - 1));
        }, {scenario}));
        session->addRow(reset);
        QObject::connect(reset, &QPushButton::clicked, page.scroll, [=] {
            if (QMessageBox::question(page.scroll, QStringLiteral("开始新剧本"),
                QStringLiteral("开始新剧本会替换当前进度，保留已有审查记录。")) != QMessageBox::Yes)
                return;
            const std::array<sim::Scenario, 3> starts{sim::Scenario::Assembly, sim::Scenario::Direct, sim::Scenario::Coexistence};
            playback_.stop();
            pausedDayFraction_ = 0;
            clockFeedback_.clear();
            game_.reset(starts[scenario->currentIndex()]);
            bills_ = {};
            history_.clear();
            committed_ = {game_.elapsedDay(), snapshot()};
            for (const auto& resetDraft : resetDrafts_)
                resetDraft();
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
        auto draft = std::make_shared<std::optional<sim::StateVoteWeights>>();
        auto* random = randomFill(page.scroll, [=] {
            draft->emplace();
            for (auto& shares : **draft) {
                const int right = roll(59, 67);
                const int centre = roll(27, std::min(35, 98 - right));
                shares = {right, centre, 100 - right - centre};
            }
            feedback->setText(QStringLiteral("已生成各州得票预测，等待确认改选。"));
            refresh();
        }, {votes, electOthers});
        resetDrafts_.push_back([=] { draft->reset(); });
        page.layout->addWidget(go);
        page.layout->addWidget(random);
        page.layout->addWidget(electOthers);
        page.layout->addWidget(renew);
        page.layout->addWidget(feedback);
        QObject::connect(go, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::RepublicElection); });
        QObject::connect(electOthers, &QPushButton::clicked, page.scroll, [=] {
            const auto result = game_.electOtherHouses(*draft ? &draft->value() : nullptr);
            feedback->setText(message(result));
            if (result == sim::Result::Done) {
                draft->reset();
                log("FU.17", QStringLiteral("加盟州公民院同步改选"), QStringLiteral("已产生其余加盟州的新届公民院。"));
                pulse(renew);
            }
        });
        QObject::connect(renew, &QPushButton::clicked, page.scroll, [=] {
            const auto result = game_.renewCongress();
            feedback->setText(result == sim::Result::PendingEvent
                ? QStringLiteral("请先举行理想国众议院和其余加盟州公民院的本轮改选。") : message(result));
            if (result == sim::Result::Done)
                log("FU.17–18", QStringLiteral("联邦国会换届"), QStringLiteral("已固定本届联邦席位。"));
        });
        updates_.push_back([=] {
            const bool due = game_.month >= game_.federalDue;
            const bool forecast = game_.congressMonth < 0 || due;
            const bool coreReady = game_.houseMonth == game_.month;
            const bool othersReady = game_.otherHouseMonth == game_.month;
            electOthers->setEnabled(due && !othersReady);
            random->setEnabled(due && !othersReady);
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
                auto seats = forecast ? game_.forecastFederalDelegation(i) : game_.federalDelegation(i);
                if (*draft && due && i > 0 && !othersReady)
                    seats = sim::apportion(draft->value()[i - 1], sim::total(seats));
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
        auto* form = new QFormLayout(group(page.layout, QStringLiteral("众议院竞选")));
        auto* party = partyPicker();
        auto* region = partyPicker(regions);
        auto* spend = new QPushButton(QStringLiteral("在该大区投入 1 竞选点"));
        auto* referendum = spin(100, game_.referendum);
        referendum->setSuffix("%");
        auto* house = new QPushButton(QStringLiteral("举行众议院选举"));
        auto* next = new QPushButton(QStringLiteral("前往政府模拟"));
        auto* forecast = new QCheckBox(QStringLiteral("查看下次选举席位预测"));
        forecast->setChecked(true);
        resetDrafts_.push_back([=] { party->setCurrentIndex(game_.player); });
        form->addRow(QStringLiteral("竞选党派"), party);
        form->addRow(QStringLiteral("动员大区"), region);
        form->addRow(spend);
        form->addRow(QStringLiteral("附加案赞成（仅定期选举）"), referendum);
        form->addRow(randomFill(page.scroll, [=] {
            if (party->isEnabled())
                party->setCurrentIndex(roll(0, party->count() - 1));
            region->setCurrentIndex(roll(0, region->count() - 1));
            if (referendum->isEnabled())
                referendum->setValue(roll(36, 64));
        }, {party, region, referendum}));
        form->addRow(house);
        form->addRow(next);
        form->addRow(forecast);
        page.layout->addWidget(feedback);
        QStringList headers{QStringLiteral("大区")};
        headers.append(parties);
        auto* results = table(headers, sim::regionCount);
        results->setObjectName("republicPartySeats");
        page.layout->addWidget(results);
        QObject::connect(next, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::Government); });
        QObject::connect(spend, &QPushButton::clicked, page.scroll, [=] {
            const int previousParty = game_.player;
            game_.player = party->currentIndex();
            const auto result = game_.campaignIn(region->currentIndex());
            feedback->setText(message(result));
            if (result == sim::Result::Done)
                log({}, QStringLiteral("大区竞选"), region->currentText() + " · " + party->currentText());
            else
                game_.player = previousParty;
        });
        QObject::connect(house, &QPushButton::clicked, page.scroll, [=] {
            const int previousParty = game_.player;
            game_.player = party->currentIndex();
            const auto result = game_.electHouse(referendum->value());
            feedback->setText(message(result));
            if (result == sim::Result::Done)
                log("FU.17–18 / TR.II.ii / TR.III.vii", QStringLiteral("理想国众议院换届"), tally(game_.election.house));
            else
                game_.player = previousParty;
        });
        auto* federalLink = new QPushButton(QStringLiteral("前往联邦国会改选"));
        auto* presidentLink = new QPushButton(QStringLiteral("前往州总统模拟"));
        page.layout->addWidget(federalLink);
        page.layout->addWidget(presidentLink);
        QObject::connect(presidentLink, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::RepublicPresident); });
        QObject::connect(federalLink, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::FederalElection); });
        const auto refreshElection = [=] {
            current->setText(QStringLiteral("当前 %1  ·  剩余竞选点 %2  ·  接下来总统选举 %3\n%4")
                .arg(calendar(game_.month)).arg(game_.points).arg(calendar(game_.presidentDue),
                    game_.houseMonth < 0 ? QStringLiteral("席位表为开局预测") : QStringLiteral("本届众议院：") + tally(game_.election.house)));
            if (game_.points != 8 && party->currentIndex() != game_.player)
                party->setCurrentIndex(game_.player);
            party->setEnabled(game_.points == 8);
            referendum->setEnabled(game_.month >= game_.houseDue);
            auto previewGame = game_;
            previewGame.player = party->currentIndex();
            const auto prediction = forecast->isChecked() ? previewGame.forecastHouse() : game_.election;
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
        QObject::connect(party, qOverload<int>(&QComboBox::currentIndexChanged), page.scroll, refreshElection);
        page.layout->addWidget(text(QStringLiteral("席位预测及改选按理想国宪法 III.xxvi 的 %1% 门槛计算。默认票源下，社会党在两院均为零席。")
            .arg(sim::republicAdmissionPercent), "muted"));
    }
    page.layout->addStretch();
    return page.scroll;
}

void CampaignViews::addPresidentialElection(QVBoxLayout& layout, QWidget* page)
{
    auto* presidential = new QFormLayout(group(&layout, QStringLiteral("总统选举")));
    std::array<QComboBox*, sim::partyCount> candidates{};
    for (int i = 0; i < sim::partyCount; ++i) {
        candidates[i] = candidatePicker(i);
        presidential->addRow(parties[i] + QStringLiteral("候选人"), candidates[i]);
    }
    const auto ticket = [=] {
        sim::Parties slate{};
        for (int i = 0; i < sim::partyCount; ++i)
            slate[i] = candidates[i]->currentData().toInt();
        return slate;
    };
    auto* federalLean = partyPicker();
    auto* transfer = spin(100, 50);
    transfer->setSuffix("%");
    auto* raceResult = text({}, "result");
    auto* preview = new QPushButton(QStringLiteral("预览计票"));
    auto* elect = new QPushButton(QStringLiteral("举行总统选举并确认结果"));
    presidential->addRow(QStringLiteral("其他加盟州选民偏好 / 排序优先"), federalLean);
    presidential->addRow(QStringLiteral("直选决选流向首轮领先者"), transfer);
    presidential->addRow(randomFill(page, [=] {
        for (auto* picker : candidates) {
            int pick = roll(0, picker->count() - 1);
            if (game_.consecutiveTerms >= 2 && picker->itemData(pick).toInt() == game_.president)
                pick = (pick + 1) % picker->count();
            picker->setCurrentIndex(pick);
        }
        federalLean->setCurrentIndex(roll(0, federalLean->count() - 1));
        if (transfer->isEnabled())
            transfer->setValue(roll(30, 70));
    }, {candidates[0], candidates[1], candidates[2], federalLean, transfer}));
    presidential->addRow(preview);
    presidential->addRow(elect);
    presidential->addRow(raceResult);
    auto previewRace = [=] {
        const auto slate = ticket();
        const auto race = game_.previewPresident(transfer->value(), federalLean->currentIndex(), slate);
        if (!race.valid) {
            raceResult->setText(QStringLiteral("请先完成本剧本首次理想国众议院选举。"));
            return;
        }
        QStringList firstRound;
        for (int i = 0; i < sim::partyCount; ++i)
            firstRound << QStringLiteral("%1 %2").arg(people[slate[i]]).arg(QLocale().toString(race.first[i]));
        auto outcome = styleMode(game_.nextMode) + "\n" + firstRound.join(QStringLiteral(" · "));
        if (race.finalistA >= 0) {
            outcome += QStringLiteral("\n决选票数：%1 %2，%3 %4")
                .arg(people[slate[race.finalistA]]).arg(race.finalA).arg(people[slate[race.finalistB]]).arg(race.finalB);
        }
        outcome += race.winner < 0 ? QStringLiteral("\n平票或尚无胜者。") : QStringLiteral("\n胜者：") + memberTitle(slate[race.winner]);
        raceResult->setText(outcome);
    };
    QObject::connect(preview, &QPushButton::clicked, page, previewRace);
    QObject::connect(elect, &QPushButton::clicked, page, [=] {
        previewRace();
        const auto result = game_.electPresident(transfer->value(), federalLean->currentIndex(), ticket());
        if (result != sim::Result::Done)
            raceResult->setText(raceResult->text() + "\n" + message(result));
        else
            log("FU.1 / FU.9 / TR.II.i–ii", QStringLiteral("总统选举"), raceResult->text());
    });
    updates_.push_back([=] {
        transfer->setEnabled(game_.nextMode == sim::Mode::Direct);
        preview->setEnabled(game_.houseMonth >= 0);
        elect->setEnabled(game_.houseMonth >= 0 && game_.month >= game_.presidentDue);
    });
    resetDrafts_.push_back([=] {
        for (auto* candidate : candidates)
            candidate->setCurrentIndex(0);
        federalLean->setCurrentIndex(0);
        transfer->setValue(50);
        raceResult->clear();
    });
}

void CampaignViews::addPoliticalAgenda(QVBoxLayout& layout, bool federal, bool president,
                                      QLineEdit* proposalTitle, QComboBox* proposalKind)
{
    auto* box = group(&layout, president ? QStringLiteral("总统活动") : QStringLiteral("议会活动"));
    auto* body = new QVBoxLayout(box);
    auto* topic = text();
    auto* situation = text({}, "muted");
    auto* actions = text({}, "muted");
    topic->setObjectName(president ? "presidentialAgenda" : "parliamentAgenda");
    body->addWidget(topic);
    body->addWidget(situation);
    body->addWidget(actions);
    auto* buttons = new QHBoxLayout;
    auto* outreach = new QPushButton(president ? QStringLiteral("发表政策讲话") : QStringLiteral("举行公开听证"));
    auto* negotiate = new QPushButton(president ? QStringLiteral("召集党团磋商") : QStringLiteral("跨党团协商"));
    outreach->setObjectName("agendaOutreach");
    negotiate->setObjectName("agendaNegotiate");
    outreach->setToolTip(QStringLiteral("增加民意支持。总统讲话与公开听证配合时额外获得支持。"));
    negotiate->setToolTip(QStringLiteral("增加少量民意支持。两边都参与磋商时，增加玩家竞选势能。"));
    buttons->addWidget(outreach);
    buttons->addWidget(negotiate);
    QPushButton* load = nullptr;
    if (proposalTitle && proposalKind) {
        load = new QPushButton(QStringLiteral("载入议案表单"));
        load->setObjectName("agendaLoadProposal");
        buttons->addWidget(load);
        QObject::connect(load, &QPushButton::clicked, box, [=] {
            const auto& item = monthlyTopic(federal, game_.month);
            proposalTitle->setText(QString::fromUtf8(item.proposal));
            proposalKind->setCurrentIndex(item.category);
            proposalTitle->setFocus();
        });
    }
    buttons->addStretch();
    body->addLayout(buttons);

    const auto act = [this, federal, president](sim::PoliticalAction action) {
        const int approval = game_.agenda(federal).approval;
        const int mandate = game_.mandate;
        if (game_.politicalAction(federal, action) != sim::Result::Done)
            return;
        const auto& item = monthlyTopic(federal, game_.month);
        const auto detail = QStringLiteral("%1 · 民意支持 %2 → %3 · 竞选势能 %4 → %5")
            .arg(QString::fromUtf8(item.proposal)).arg(approval).arg(game_.agenda(federal).approval)
            .arg(mandate).arg(game_.mandate);
        log({}, (federal ? QStringLiteral("联邦") : QStringLiteral("理想国"))
            + (president ? QStringLiteral("总统活动") : QStringLiteral("议会活动")), politicalActionName(action) + " · " + detail);
    };
    QObject::connect(outreach, &QPushButton::clicked, box, [=] {
        act(president ? sim::PoliticalAction::Address : sim::PoliticalAction::Hearing);
    });
    QObject::connect(negotiate, &QPushButton::clicked, box, [=] {
        act(president ? sim::PoliticalAction::Consult : sim::PoliticalAction::Negotiate);
    });
    updates_.push_back([=] {
        const auto& item = monthlyTopic(federal, game_.month);
        const auto& agenda = game_.agenda(federal);
        topic->setText(QStringLiteral("%1 · 民意支持 %2/100").arg(QString::fromUtf8(item.proposal)).arg(agenda.approval));
        situation->setText(QString::fromUtf8(item.situation));
        QStringList completed;
        if (agenda.president != sim::PoliticalAction::None)
            completed.append(politicalActionName(agenda.president));
        if (agenda.parliament != sim::PoliticalAction::None)
            completed.append(politicalActionName(agenda.parliament));
        const bool seated = (federal ? game_.congressMonth : game_.houseMonth) >= 0;
        if (!president && !seated)
            completed.append(QStringLiteral("待本届议会组成"));
        if (completed.isEmpty())
            completed.append(QStringLiteral("本月议题待处理"));
        actions->setText(completed.join(QStringLiteral(" · ")));
        const bool ready = (president || seated)
            && (president ? agenda.president : agenda.parliament) == sim::PoliticalAction::None;
        outreach->setEnabled(ready);
        negotiate->setEnabled(ready);
        if (load) {
            const auto stage = bills_[federal].stage();
            load->setEnabled(seated && stage != law::Stage::President && stage != law::Stage::Reconsideration
                             && stage != law::Stage::MandatoryPublication);
        }
    });
}

QWidget* CampaignViews::parliament(bool federal)
{
    const auto page = panel(federal ? QStringLiteral("联邦国会与联邦理事会") : QStringLiteral("理想国议会"),
        federal ? QStringLiteral("先组织国会党团支持，再按加盟州投理事会票。理事会在此剧本中按一州一票推演。")
                : QStringLiteral("按众议院和参议院分别组织支持。两院同文案、普通议案和预算案走不同路径。"),
        federal ? std::nullopt : std::optional{Symbol::RepublicParliamentEmblem});
    if (!federal)
        page.layout->addWidget(symbolPreviews({Symbol::RepublicParliamentFlag, Symbol::RepublicParliamentEmblem}, openSymbol_));
    auto* seats = table(federal
        ? QStringList{QStringLiteral("党团"), QStringLiteral("理想国双重议员"), QStringLiteral("其他州双重议员"), QStringLiteral("联邦国会")}
        : QStringList{QStringLiteral("党团"), QStringLiteral("众议院"), QStringLiteral("直选参议员"), QStringLiteral("间选参议员")},
        sim::partyCount);
    if (!federal) {
        seats->setObjectName("officeSeatTable");
        seats->viewport()->setAutoFillBackground(false);
    }
    page.layout->addWidget(seats);
    auto* title = new QLineEdit;
    title->setPlaceholderText(federal ? QStringLiteral("例如：跨州电网预算") : QStringLiteral("例如：地方预算拨款"));
    auto* category = new QComboBox;
    addPoliticalAgenda(*page.layout, federal, false, title, category);
    auto* proposal = new QFormLayout(group(page.layout, QStringLiteral("议案推演")));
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
    using law::Stage;
    auto* bill = &bills_[federal];
    const auto refs = billReferences(federal);
    auto* reconsiderDays = spin(999999, 0);
    if (federal)
        proposal->addRow(QStringLiteral("距总统退回（日）"), reconsiderDays);
    else
        reconsiderDays->setParent(page.scroll);
    auto* randomProposal = randomFill(page.scroll, [=] {
        if (category->isEnabled())
            category->setCurrentIndex(roll(0, category->count() - 1));
        const QStringList topics = federal
            ? QStringList{QStringLiteral("联邦邮政网络更新案"), QStringLiteral("加盟州灾害互助预算案")}
            : QStringList{QStringLiteral("地方铁路运营案"), QStringLiteral("大区议会选举法修订案"), QStringLiteral("州政府公共服务预算案")};
        if (bill->stage() != Stage::Reconsideration)
            title->setText(topics.at(category->currentIndex()));
        else if (federal)
            reconsiderDays->setValue(roll(0, qMin(10, reconsiderDays->maximum())));
        lower.select(roll(1, 7));
        upper.select(roll(1, 7));
        for (auto* state : stateVote)
            state->setChecked(roll(0, 3) != 0);
        federalOverride->setChecked(roll(0, 1));
        houseOverride->setChecked(roll(0, 1));
    }, {title, category, lower.widget, upper.widget});
    proposal->addRow(randomProposal);
    proposal->addRow(execute);
    proposal->addRow(feedback);

    auto* presidentLink = new QPushButton(QStringLiteral("前往总统模拟"));
    proposal->addRow(presidentLink);
    QObject::connect(presidentLink, &QPushButton::clicked, page.scroll, [=] {
        navigate_(federal ? GameScreen::FederalPresident : GameScreen::RepublicPresident);
    });

    const auto updateLegislation = [=] {
        const auto stage = bill->stage();
        const bool reconsidering = stage == Stage::Reconsideration;
        const bool reviewing = stage == Stage::President || stage == Stage::MandatoryPublication;
        const bool active = reconsidering || reviewing;
        title->setEnabled(!active);
        category->setEnabled(!active);
        execute->setEnabled(!reviewing);
        execute->setText(reconsidering ? QStringLiteral("表决维持原案") : QStringLiteral("举行表决"));
        randomProposal->setEnabled(!reviewing);
        lower.widget->setEnabled(!reviewing);
        upper.widget->setEnabled(!reviewing);
        for (auto* vote : stateVote)
            vote->setEnabled(!reviewing);
        federalOverride->setEnabled(!active);
        houseOverride->setEnabled(!active);
        reconsiderDays->setVisible(federal && reconsidering);
        if (federal)
            proposal->labelForField(reconsiderDays)->setVisible(reconsidering);
        if (bill->federal)
            reconsiderDays->setMaximum(1000000 - bill->federal->lastDay());
        presidentLink->setText(reviewing ? QStringLiteral("办理总统审议") : QStringLiteral("前往总统模拟"));
        if (reconsidering)
            feedback->setText(bill->title + QStringLiteral(" · 总统已退回，待议会复议")
                + (bill->returnReason.isEmpty() ? QString() : "\n" + bill->returnReason));
        else if (stage == Stage::Published)
            feedback->setText(bill->title + QStringLiteral(" · 总统已签署公布"));
    };

    const auto votes = [=] {
        if (!federal) {
            const auto senate = game_.senate();
            return std::pair{law::Vote{sim::support(game_.election.house, lower.mask()), sim::total(game_.election.house)},
                             law::Vote{sim::support(senate, upper.mask()), sim::total(senate)}};
        }
        sim::Parties congress{};
        for (int state = 0; state < members_.size(); ++state) {
            const auto delegation = game_.federalDelegation(state);
            for (int p = 0; p < sim::partyCount; ++p)
                congress[p] += delegation[p];
        }
        int councilYes = 0;
        for (const auto* state : stateVote)
            councilYes += state->isChecked() ? 1 : 0;
        return std::pair{law::Vote{sim::support(congress, lower.mask()), sim::total(congress)},
                         law::Vote{councilYes, static_cast<int>(members_.size())}};
    };
    const auto voteSummary = [=](law::Vote first, law::Vote second) {
        return (federal ? QStringLiteral("国会 %1/%2 · 理事会 %3/%4") : QStringLiteral("众议院 %1/%2 · 参议院 %3/%4"))
            .arg(first.yes).arg(first.total).arg(second.yes).arg(second.total);
    };
    resetDrafts_.push_back([=] {
        title->clear();
        feedback->clear();
        reconsiderDays->setMinimum(0);
        reconsiderDays->setValue(0);
    });
    if (federal) {
        clockUpdates_.push_back([=] {
            if (bill->stage() == Stage::Reconsideration)
                reconsiderDays->setMinimum(qMin(reconsiderDays->maximum(), bill->daysSinceStage(game_.elapsedDay())));
        });
    }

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
            ? QStringLiteral("国会席位快照 %1").arg(game_.congressMonth < 0 ? QStringLiteral("尚未改选") : calendar(game_.congressMonth))
            : QStringLiteral("按两院选任议员全员出席推演。预算以众议院为主。"));
        updateLegislation();
    });
    QObject::connect(execute, &QPushButton::clicked, page.scroll, [=] {
        if (bill->stage() == Stage::Reconsideration) {
            const auto [first, second] = votes();
            QString outcome;
            if (bill->federal) {
                auto& pending = *bill->federal;
                if (pending.reconsider(pending.lastDay() + reconsiderDays->value(), first, second, true) != law::Error::None)
                    return;
                if (pending.inForce())
                    game_.recordFederalBill(bill->supportedByPlayer);
                outcome = pending.inForce() ? QStringLiteral("维持原案，法案强制生效，待联邦总统公布")
                                             : QStringLiteral("复议未通过");
            } else {
                const bool maintained = game_.maintainsStateBill(bill->stateKind, lower.mask(), upper.mask());
                bill->stateStage = maintained ? Stage::President : Stage::Closed;
                outcome = maintained ? QStringLiteral("维持原案，仍须州总统签署") : QStringLiteral("复议未通过");
            }
            bill->stageDay = game_.elapsedDay();
            reconsiderDays->setMinimum(0);
            reconsiderDays->setValue(0);
            feedback->setText(bill->title + " · " + outcome + "\n" + voteSummary(first, second));
            log(refs, QStringLiteral("议会复议"), feedback->text());
            if (bill->stage() != Stage::Closed)
                pulse(presidentLink);
            return;
        }
        if (bill->stage() == Stage::President || bill->stage() == Stage::MandatoryPublication)
            return;
        if (title->text().trimmed().isEmpty()) {
            feedback->setText(QStringLiteral("请先填写案名。"));
            return;
        }
        if (federal && game_.congressMonth < 0) {
            feedback->setText(QStringLiteral("先完成联邦国会改选。"));
            return;
        }
        if (!federal && game_.houseMonth < 0) {
            feedback->setText(QStringLiteral("先举行理想国众议院选举。"));
            return;
        }
        *bill = {};
        bill->stageDay = game_.elapsedDay();
        reconsiderDays->setMinimum(0);
        reconsiderDays->setValue(0);
        bill->title = title->text().trimmed();
        bill->supportedByPlayer = (lower.mask() & (1 << game_.player)) != 0;
        const auto [first, second] = votes();
        QString result;
        if (federal) {
            const bool common = category->currentIndex() == 1;
            law::FederalBill pending(common ? law::BillKind::CouncilConsent : law::BillKind::FederalExclusive);
            pending.congress(0, first);
            const bool objection = !common && !second.reaches(law::Threshold::Majority);
            if (pending.stage() == Stage::Council)
                pending.council(common || objection ? 1 : 31, second, common || objection);
            if (pending.stage() == Stage::CongressOverride && federalOverride->isChecked())
                pending.congress(2, first);
            if (pending.stage() == Stage::President)
                bill->federal = pending;
            result = bill->federal ? QStringLiteral("两机构程序完成，待联邦总统签署")
                : pending.stage() == Stage::CongressOverride ? QStringLiteral("理事会提出异议，等待国会驳回")
                : QStringLiteral("议案未通过立法审议");
        } else {
            bill->stateKind = static_cast<sim::BillKind>(category->currentIndex());
            switch (game_.stateBill(bill->stateKind, lower.mask(), upper.mask(), houseOverride->isChecked())) {
            case sim::BillStatus::HouseRejected: result = QStringLiteral("众议院未通过"); break;
            case sim::BillStatus::SenateRejected: result = QStringLiteral("两院同文案缺少参议院同意"); break;
            case sim::BillStatus::Reconsideration:
                result = QStringLiteral("参议院反对，可重新组织支持后再表决");
                break;
            case sim::BillStatus::Passed:
                bill->stateStage = Stage::President;
                result = QStringLiteral("议会审议通过，待州总统签署");
                break;
            }
        }
        const auto note = title->text().trimmed() + " · " + result + "\n" + voteSummary(first, second);
        feedback->setText(note);
        log(refs, result, note);
        if (bill->stage() == Stage::President) {
            page.scroll->ensureWidgetVisible(presidentLink);
            pulse(presidentLink);
        }
    });
    page.layout->addStretch();
    return page.scroll;
}

QWidget* CampaignViews::presidency(bool federal)
{
    using law::Stage;
    const auto page = panel(federal ? QStringLiteral("联邦总统模拟") : QStringLiteral("州总统模拟"),
        federal ? QStringLiteral("由理想国州总统兼任，行使联邦总统职权。")
                : QStringLiteral("由理想国选举产生，并兼任联邦总统。"),
        federal ? Symbol::FederalPresidentEmblem : Symbol::RepublicPresidentEmblem);
    auto* holder = text({}, "result");
    page.layout->addWidget(holder);
    page.layout->addWidget(federal
        ? symbolPreviews({Symbol::FederalPresidentFlag, Symbol::FederalPresidentEmblem}, openSymbol_)
        : symbolPreviews({Symbol::RepublicPresidentFlag, Symbol::RepublicPresidentEmblem}, openSymbol_));
    addPoliticalAgenda(*page.layout, federal, true);

    auto* bill = &bills_[federal];
    auto* review = new QFormLayout(group(page.layout, federal ? QStringLiteral("联邦总统审议") : QStringLiteral("州总统审议")));
    auto* billName = text();
    auto* status = text({}, "result");
    auto* error = text({}, "result");
    auto* days = spin(999999, 0);
    auto* reason = new QLineEdit;
    auto* sign = new QPushButton;
    auto* veto = new QPushButton(QStringLiteral("退回复议"));
    auto* legislature = new QPushButton;
    review->addRow(QStringLiteral("议案"), billName);
    review->addRow(status);
    if (federal)
        review->addRow(QStringLiteral("距上一环节（日）"), days);
    else
        days->setParent(page.scroll);
    review->addRow(federal ? QStringLiteral("退回理由") : QStringLiteral("退回说明（可选）"), reason);
    auto* randomReview = randomFill(page.scroll, [=] {
        if (bill->stage() == Stage::President) {
            const QStringList reasons{QStringLiteral("请复核预算来源及后续支出。"),
                                      QStringLiteral("请补充实施期限和过渡安排。"),
                                      QStringLiteral("请厘清执行机关的职责。")};
            reason->setText(reasons.at(roll(0, reasons.size() - 1)));
        }
        if (federal) {
            const int limit = bill->stage() == Stage::President ? 10 : 5;
            days->setValue(roll(0, qMin(limit, days->maximum())));
        }
    }, {reason, days});
    review->addRow(randomReview);
    auto* buttons = new QWidget;
    auto* layout = new QHBoxLayout(buttons);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(sign);
    layout->addWidget(veto);
    layout->addWidget(legislature);
    review->addRow(buttons);
    review->addRow(error);

    updates_.push_back([=] {
        const auto stage = bill->stage();
        const bool waiting = stage == Stage::President;
        const bool mandatory = stage == Stage::MandatoryPublication;
        holder->setText(QStringLiteral("现任 %1\n连续任期第 %2 届 · 下次选举 %3")
            .arg(memberTitle(game_.president)).arg(game_.consecutiveTerms).arg(calendar(game_.presidentDue)));
        billName->setText(stage == Stage::Congress ? QStringLiteral("暂无待审议案") : bill->title);
        days->setVisible(federal);
        days->setEnabled(waiting || mandatory);
        if (bill->federal)
            days->setMaximum(1000000 - bill->federal->lastDay());
        reason->setEnabled(waiting);
        randomReview->setEnabled(waiting || mandatory);
        sign->setEnabled(waiting || mandatory);
        sign->setText(mandatory ? QStringLiteral("签署公布") : QStringLiteral("同意并签署公布"));
        veto->setEnabled(waiting);
        legislature->setText(stage == Stage::Reconsideration ? QStringLiteral("前往议会复议") : QStringLiteral("前往议会模拟"));

        QString detail;
        switch (stage) {
        case Stage::President:
            detail = federal ? QStringLiteral("待总统签署。附理由退回的期限为收到后 10 日。")
                             : QStringLiteral("待州总统签署或退回复议。");
            break;
        case Stage::Reconsideration:
            detail = QStringLiteral("已退回，等待议会复议。") + (bill->returnReason.isEmpty() ? QString() : "\n" + bill->returnReason);
            break;
        case Stage::MandatoryPublication: detail = QStringLiteral("原案已强制生效，应在 5 日内签署公布。"); break;
        case Stage::Published: detail = QStringLiteral("已签署公布，法案生效。"); break;
        case Stage::Closed: detail = QStringLiteral("复议未通过，议案结束。"); break;
        default: break;
        }
        status->setText(detail);
        status->setVisible(!detail.isEmpty());
    });
    if (federal) {
        clockUpdates_.push_back([=] {
            const auto stage = bill->stage();
            if (stage != Stage::President && stage != Stage::MandatoryPublication)
                return;
            const int elapsed = bill->daysSinceStage(game_.elapsedDay());
            days->setMinimum(qMin(days->maximum(), elapsed));
            if (stage == Stage::President) {
                veto->setEnabled(elapsed <= 10);
                if (elapsed > 10)
                    status->setText(QStringLiteral("收到议案已超过 10 日，退回期限已届满。"));
            } else if (elapsed > 5) {
                status->setText(QStringLiteral("原案已强制生效，签署公布已超过 5 日期限。"));
            }
        });
    }
    const auto clearInputs = [=] {
        reason->clear();
        days->setMinimum(0);
        days->setValue(0);
        error->clear();
    };
    resetDrafts_.push_back(clearInputs);
    QObject::connect(legislature, &QPushButton::clicked, page.scroll, [=] {
        navigate_(federal ? GameScreen::FederalParliament : GameScreen::RepublicParliament);
    });
    QObject::connect(sign, &QPushButton::clicked, page.scroll, [=] {
        QString detail = QStringLiteral("签署公布，法案生效");
        if (bill->federal) {
            auto& pending = *bill->federal;
            const int day = pending.lastDay() + days->value();
            const bool late = pending.stage() == Stage::MandatoryPublication && day > pending.deadline();
            if (pending.president(day, false, false) != law::Error::None)
                return;
            game_.recordFederalBill(bill->supportedByPlayer);
            if (late)
                detail = QStringLiteral("法案已强制生效，本次逾期签署公布");
        } else {
            if (bill->stateStage != Stage::President)
                return;
            bill->stateStage = Stage::Published;
            game_.recordStateBill(bill->stateKind, bill->supportedByPlayer);
        }
        clearInputs();
        log(billReferences(federal), QStringLiteral("总统签署公布"), bill->title + " · " + detail);
    });
    QObject::connect(veto, &QPushButton::clicked, page.scroll, [=] {
        const auto explanation = reason->text().trimmed();
        if (bill->federal) {
            auto& pending = *bill->federal;
            const auto result = pending.president(pending.lastDay() + days->value(), true, !explanation.isEmpty());
            if (result != law::Error::None) {
                error->setText(result == law::Error::TooLate ? QStringLiteral("已超过联邦总统退回的 10 日期限。")
                                                             : QStringLiteral("请填写总统退回理由。"));
                return;
            }
        } else {
            if (bill->stateStage != Stage::President)
                return;
            bill->stateStage = Stage::Reconsideration;
        }
        bill->returnReason = explanation;
        bill->stageDay = game_.elapsedDay();
        clearInputs();
        log(billReferences(federal), QStringLiteral("总统退回复议"),
            bill->title + (explanation.isEmpty() ? QStringLiteral(" · 退回复议") : " · " + explanation));
        pulse(legislature);
    });

    if (federal) {
        auto* election = new QPushButton(QStringLiteral("前往理想国总统选举"));
        page.layout->addWidget(election);
        QObject::connect(election, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::RepublicPresident); });
    } else {
        addPresidentialElection(*page.layout, page.scroll);
        auto* government = new QPushButton(QStringLiteral("前往政府模拟"));
        page.layout->addWidget(government);
        QObject::connect(government, &QPushButton::clicked, page.scroll, [this] { navigate_(GameScreen::Government); });
    }
    page.layout->addStretch();
    return page.scroll;
}

QWidget* CampaignViews::government()
{
    const auto page = panel(QStringLiteral("理想国政府模拟"),
        QStringLiteral("先定组阁途径，再组织票数、推举总理和完成任命。如果多数改变，可发起不信任案。"),
        presidentHeadsGovernment() ? Symbol::RepublicPresidentEmblem : Symbol::RepublicPremierEmblem);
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
    auto* randomSenate = randomFill(page.scroll, [=] {
        elapsed->setValue(roll(0, 9));
        senateYes->setValue(roll(18, 46));
        senateChoice->setCurrentIndex(roll(0, 1));
    }, {elapsed, senateYes, senateChoice});
    senateForm->addRow(randomSenate);
    senateForm->addRow(decide);
    auto* formation = new QFormLayout(group(page.layout, QStringLiteral("总理选举与任命")));
    auto* candidate = candidatePicker();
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
    formation->addRow(text(QStringLiteral("支持名单须含候选人所属党团。每个联盟伙伴需要一项对应的政策承诺。")));
    auto* randomCabinet = randomFill(page.scroll, [=] {
        candidate->setCurrentIndex(roll(0, candidate->count() - 1));
        const int own = 1 << sim::candidateParty(candidate->currentData().toInt());
        const int partners = roll(0, 7) & ~own;
        coalition.select(own | partners);
        concessions.select(partners);
    }, {candidate, coalition.widget, concessions.widget});
    formation->addRow(randomCabinet);
    formation->addRow(preview);
    formation->addRow(nominate);
    formation->addRow(appoint);
    formation->addRow(refuse);
    page.layout->addWidget(feedback);
    auto* cabinetReview = new PairedForms(*page.layout);
    auto* confidence = cabinetReview->addForm(QStringLiteral("不信任案"), 3);
    auto* chamber = new QComboBox;
    chamber->addItems({QStringLiteral("众议院"), QStringLiteral("直选参议员团")});
    auto* successor = candidatePicker();
    const Bloc challengers(3);
    auto* remove = new QPushButton(QStringLiteral("以所选党团表决不信任案"));
    auto* waiting = spin(365, 21);
    auto* exceptional = new QCheckBox(QStringLiteral("已核对总理请求、相关协商与宪法对解散的限制"));
    auto* early = new QPushButton(QStringLiteral("举行众议院提前选举"));
    confidence->addRow(QStringLiteral("表决机构"), chamber);
    confidence->addRow(QStringLiteral("继任候选人"), successor);
    confidence->addRow(QStringLiteral("赞成不信任案的党团"), challengers.widget);
    confidence->addRow(randomFill(page.scroll, [=] {
        if (chamber->isEnabled())
            chamber->setCurrentIndex(roll(0, 1));
        if (successor->isEnabled()) {
            int selected = roll(0, successor->count() - 1);
            if (successor->itemData(selected).toInt() == game_.premier)
                selected = (selected + sim::partyCount) % successor->count();
            successor->setCurrentIndex(selected);
        }
        const int own = successor->isEnabled() ? 1 << sim::candidateParty(successor->currentData().toInt()) : 0;
        challengers.select(roll(1, 7) | own);
    }, {chamber, successor, challengers.widget}));
    confidence->addRow(remove);
    auto* endFeedback = text({}, "result");
    confidence->addRow(endFeedback);
    auto* dissolution = cabinetReview->addForm(QStringLiteral("解散与提前改选"), 2);
    dissolution->addRow(QStringLiteral("未产生继任总理的天数"), waiting);
    dissolution->addRow(exceptional);
    dissolution->addRow(randomFill(page.scroll, [=] { waiting->setValue(roll(14, 35)); }, {waiting}));
    dissolution->addRow(early);
    auto* dissolutionFeedback = text({}, "result");
    dissolution->addRow(dissolutionFeedback);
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
        const int candidateId = candidate->currentData().toInt();
        const auto pledged = concessions.mask();
        const auto partners = coalition.mask() & ~(1 << sim::candidateParty(candidateId));
        if ((pledged & partners) != partners || sim::support({1, 1, 1}, pledged) > 2) {
            feedback->setText(QStringLiteral("请确认每个联盟伙伴的政策承诺，最多签两项。"));
            return;
        }
        const auto result = game_.nominatePremier(candidateId, coalition.mask(), pledged);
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
            pulse(appoint);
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
        const auto result = game_.noConfidence(successor->currentData().toInt(), challengers.mask(), chamber->currentIndex() == 1);
        endFeedback->setText(message(result));
        if (result == sim::Result::Done)
            log("TR.III.xiv / TR.III.lii", QStringLiteral("不信任案通过"), QStringLiteral("现任总理：") + memberTitle(game_.premier));
    });
    QObject::connect(early, &QPushButton::clicked, page.scroll, [=] {
        const auto result = exceptional->isChecked() ? game_.earlyElection(waiting->value()) : sim::Result::Invalid;
        dissolutionFeedback->setText(message(result));
        if (result == sim::Result::Done)
            log("FU.18 / TR.III.xxiv / TR.III.lii", QStringLiteral("众议院提前改选"),
                QStringLiteral("总统产生模式、定期换届日期与本届联邦国会席次保持。"));
    });
    updates_.push_back([=] {
        const bool assembly = game_.currentMode == sim::Mode::Assembly;
        page.backdrop->setEmblem(assembly ? Symbol::RepublicPremierEmblem : Symbol::RepublicPresidentEmblem);
        const bool pending = game_.senateChoice == sim::SenateChoice::Pending;
        const bool joint = game_.senateChoice == sim::SenateChoice::Joint;
        const auto head = !assembly ? QStringLiteral("州总统 · ") + memberTitle(game_.president)
            : game_.premier >= 0 ? QStringLiteral("州总理 · ") + memberTitle(game_.premier)
            : game_.caretaker >= 0 ? QStringLiteral("看守总理 · ") + memberTitle(game_.caretaker)
            : QStringLiteral("待产生总理");
        current->setText(styleMode(game_.currentMode) + "\n" + QStringLiteral("政府首脑：%1\n总理：%2 · 看守状态：%3\n%4")
            .arg(head, memberTitle(game_.premier), game_.caretaker < 0 ? QStringLiteral("无") : memberTitle(game_.caretaker),
                !assembly ? QStringLiteral("州总统提名总理，由众议院信任票确认")
                    : pending ? QStringLiteral("待直选参议员团作出组阁决定")
                    : joint ? QStringLiteral("参众联合组阁，本届绑定") : QStringLiteral("众议院单独组阁")));
        decide->setEnabled(assembly && pending && game_.houseMonth >= 0);
        randomSenate->setEnabled(decide->isEnabled());
        nominate->setEnabled(game_.houseMonth >= 0 && game_.premier < 0 && game_.nominee < 0);
        randomCabinet->setEnabled(nominate->isEnabled());
        nominate->setText(!assembly ? QStringLiteral("总统提名并启动众议院信任投票")
            : joint ? QStringLiteral("联合组阁会议选举总理") : QStringLiteral("众议院选举总理"));
        appoint->setEnabled(game_.nominee >= 0);
        appoint->setText(game_.refusedAppointments >= 2 ? QStringLiteral("议会确认任命") : QStringLiteral("总统任命"));
        refuse->setEnabled(assembly && game_.nominee >= 0 && game_.refusedAppointments < 2);
        remove->setEnabled(game_.premier >= 0);
        chamber->setEnabled(assembly && joint);
        successor->setEnabled(assembly);
        if (!chamber->isEnabled())
            chamber->setCurrentIndex(0);
        refreshVotes();
    });
    page.layout->addStretch();
    return page.scroll;
}
