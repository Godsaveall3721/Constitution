#include "desk.h"
#include "campaign_view.h"
#include "cloth_flag.h"
#include "district_map.h"
#include "form_input.h"
#include "map_atlas.h"
#include "rules.h"
#include "symbols.h"
#include <cmath>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVariant>
#include <QVector>
#include <QVBoxLayout>

#include <functional>
#include <limits>
#include <memory>
#include <optional>

namespace {

constexpr auto resource = ":/constitution/";
const auto federalData = QStringLiteral("data/federal_union");
const auto republicData = federalData + QStringLiteral("/member_states/the_republic");
constexpr int payloadRole = Qt::UserRole;
constexpr int filterRole = Qt::UserRole + 1;
constexpr int stateBannerRole = Qt::UserRole + 2;
constexpr int officeBannerRole = Qt::UserRole + 3;
constexpr int noStateBanner = -1;
const auto federalMembersMap = QStringLiteral("Federal_Member_States");
const auto federalDistrictsMap = QStringLiteral("Federal_Districts");
const auto federalTerritoriesMap = QStringLiteral("Federal_Overseas_Territories");

QString readResource(const QString& path)
{
    QFile file(path.startsWith(QChar(':')) ? path : QString(resource) + path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

QStringList csvFields(const QString& line)
{
    QStringList columns;
    QString field;
    bool quoted = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line[i];
        if (ch == QChar('"')) {
            if (quoted && i + 1 < line.size() && line[i + 1] == QChar('"')) {
                field += ch;
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (ch == QChar(',') && !quoted) {
            columns.append(field.trimmed());
            field.clear();
        } else {
            field += ch;
        }
    }
    columns.append(field.trimmed());
    return columns;
}

QList<QStringList> readTable(const QString& path, int columnCount)
{
    QList<QStringList> result;
    for (const auto& line : readResource(path).split(QChar('\n'))) {
        const auto trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QChar('#')))
            continue;
        const auto fields = csvFields(trimmed);
        if (fields.size() != columnCount)
            qWarning("Malformed CSV row in %s", qPrintable(path));
        else
            result.append(fields);
    }
    return result;
}

QString stableId(const QString& name)
{
    const int start = name.lastIndexOf(QStringLiteral(" ("));
    if (start >= 0 && name.endsWith(QChar(')')))
        return name.mid(start + 2, name.size() - start - 3);
    return name;
}

QString displayName(const QString& name)
{
    return name.section(QStringLiteral(" ("), 0, 0);
}

QString displayValue(const QString& value)
{
    return value.isEmpty() || value == "-" ? QStringLiteral("待录") : value;
}

QLabel* label(const QString& text, const QString& name = {})
{
    auto* result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setObjectName(name);
    return result;
}

QSpinBox* number(int min, int max)
{
    auto* result = new QSpinBox;
    result->setRange(min, max);
    result->setGroupSeparatorShown(true);
    return result;
}

QString populationText(qint64 population)
{
    return population < 0 ? QStringLiteral("未划定统计范围") : QLocale().toString(population);
}

using Save = std::function<void(const QString&, const QString&, const QString&)>;

struct Clause {
    QString id;
    QString scope;
    QString section;
    QString text;
};

QVector<Clause> readClauses()
{
    const auto document = readResource("README.md");
    const auto marker = QStringLiteral("<!-- constitution-start -->");
    const auto start = document.indexOf(marker);
    if (start < 0) {
        qWarning("Missing constitution section in README.md.");
        return {};
    }

    static const QRegularExpression federal(R"(^([0-9]+)\.\s*(.+)$)");
    static const QRegularExpression subject(R"(^([A-Z]{1,2})\.\s*(.+)$)");
    static const QRegularExpression title(R"(^([IVX]+)\s+(.+)$)");
    static const QRegularExpression republic(R"(^([ivxl]+)\.\s*(.+)$)");
    static const QRegularExpression subclause(R"(^\(([ivx]+)\)\s*(.+)$)");
    QVector<Clause> result;
    QString scope = "FU";
    QString chapter;
    QString section = QStringLiteral("序言");
    QString lastId;
    bool afterword = false;
    for (const QString& raw : document.mid(start + marker.size()).split(QChar('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("《")))
            continue;
        if (line.startsWith("-----")) {
            if (line.contains(QStringLiteral("加盟州宪法"))) {
                scope = "TR";
                section = QStringLiteral("序言");
                lastId.clear();
            }
            continue;
        }
        if (line == QStringLiteral("序言"))
            continue;
        if (scope == "FU" && (line == QStringLiteral("联邦机构") || line == QStringLiteral("联邦与邦")
            || line == QStringLiteral("联邦宪法修正案"))) {
            section = line;
            continue;
        }
        if (line.startsWith(QStringLiteral("三重动态变轨共和制"))) {
            afterword = true;
            result.append({"TR.NOTE", scope, QStringLiteral("制度说明"), line});
            continue;
        }
        if (afterword) {
            result.last().text += '\n' + line;
            continue;
        }
        const auto chapterMatch = title.match(line);
        if (scope == "TR" && chapterMatch.hasMatch()) {
            chapter = chapterMatch.captured(1);
            section = chapter + "  " + chapterMatch.captured(2);
            continue;
        }
        const auto primary = scope == "FU" ? federal.match(line) : republic.match(line);
        if (primary.hasMatch()) {
            lastId = scope + "." + (scope == "TR" ? chapter + "." : QString()) + primary.captured(1);
            result.append({lastId, scope, section, primary.captured(2)});
            continue;
        }
        const auto secondary = scope == "FU" ? subject.match(line) : subclause.match(line);
        if (secondary.hasMatch() && !lastId.isEmpty()) {
            result.append({lastId + "." + secondary.captured(1), scope, section, secondary.captured(2)});
            continue;
        }
        if (section == QStringLiteral("序言") && lastId.isEmpty()) {
            lastId = scope + ".PRE";
            result.append({lastId, scope, section, line});
        } else if (!result.isEmpty()) {
            result.last().text += '\n' + line;
        }
    }
    return result;
}

bool filterTree(QTreeWidgetItem* item, const QString& search, bool parentMatches = false)
{
    const bool self = parentMatches || item->data(0, filterRole).toString().contains(search, Qt::CaseInsensitive);
    bool hasMatchingChild = false;
    for (int i = 0; i < item->childCount(); ++i)
        hasMatchingChild = filterTree(item->child(i), search, self) || hasMatchingChild;
    const bool show = self || hasMatchingChild;
    item->setHidden(!show);
    if (!search.isEmpty() && hasMatchingChild)
        item->setExpanded(true);
    return show;
}

void attachSearch(QLineEdit* search, QTreeWidget* tree)
{
    QObject::connect(search, &QLineEdit::textChanged, tree, [tree](const QString& text) {
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            filterTree(tree->topLevelItem(i), text.trimmed());
    });
}

struct DistrictData {
    QMap<QString, QStringList> districts;
    QMap<QString, QMap<QString, QSet<QString>>> cantons;
    QVector<DistrictMapArea> mapAreas;
    DistrictBasemap basemap;
    QMap<QString, DistrictHierarchyEntry> hierarchy;
    QMap<QString, qint64> population;
    QMap<QString, DistrictBoundary> boundaries;
    QMap<QString, QStringList> profiles;
    bool valid = true;
};

DistrictMapArea::Kind mapKind(const QString& kind)
{
    using Kind = DistrictMapArea::Kind;
    static const QMap<QString, Kind> kinds{
        {QStringLiteral("联邦"), Kind::FederalGroup},
        {QStringLiteral("加盟州"), Kind::Member}, {QStringLiteral("联邦直辖区"), Kind::FederalDistrict},
        {QStringLiteral("联邦海外属地"), Kind::Territory}, {QStringLiteral("大区"), Kind::Region},
        {QStringLiteral("省"), Kind::Province}, {QStringLiteral("广域市"), Kind::City},
        {QStringLiteral("省区"), Kind::Subdistrict}, {QStringLiteral("公社"), Kind::Commune}
    };
    return kinds.value(kind, Kind::Reference);
}

bool readDistrictPopulations(const QMap<QString, DistrictHierarchyEntry>& hierarchy,
                             QMap<QString, qint64>& population)
{
    QMap<QString, QStringList> children;
    for (auto it = hierarchy.cbegin(); it != hierarchy.cend(); ++it)
        children[it->parent].append(it.key());

    QMap<QString, qint64> leaves;
    for (const auto& row : readTable(federalData + "/population.csv", 2)) {
        bool ok = false;
        const qint64 count = row[1] == "-" ? -1 : row[1].toLongLong(&ok);
        if ((!ok && row[1] != "-") || (ok && count < 0)
            || !hierarchy.contains(row[0]) || children.contains(row[0]) || leaves.contains(row[0])) {
            qWarning("Invalid population record for %s", qPrintable(row[0]));
            return false;
        }
        leaves.insert(row[0], count);
    }

    QMap<QString, qint64> totals;
    const std::function<bool(const QString&)> sum = [&](const QString& id) {
        if (!children.contains(id)) {
            if (!leaves.contains(id)) {
                qWarning("Missing population record for %s", qPrintable(id));
                return false;
            }
            totals.insert(id, leaves.value(id));
            return true;
        }

        qint64 total = -1;
        for (const auto& child : children.value(id)) {
            if (!sum(child))
                return false;
            const auto count = totals.value(child);
            if (count < 0)
                continue;
            total = qMax<qint64>(0, total);
            if (count > std::numeric_limits<qint64>::max() - total)
                return false;
            total += count;
        }
        totals.insert(id, total);
        return true;
    };
    if (!hierarchy.contains("Federal_Union") || !sum(QStringLiteral("Federal_Union"))
        || totals.size() != hierarchy.size())
        return false;
    population = std::move(totals);
    return true;
}

DistrictData readDistricts()
{
    DistrictData data;
    const auto add = [&data](const QString& path) {
        for (const auto& row : readTable(path, 6)) {
            const auto id = stableId(row[0]);
            if (id == row[0] || data.districts.contains(id)) {
                qWarning("Missing or duplicate district ID: %s", qPrintable(id));
                data.valid = false;
                continue;
            }
            data.districts.insert(id, row);
        }
    };
    add(federalData + "/nation.csv");
    for (const auto& entity : {federalData, republicData}) {
        QDirIterator files(QString(resource) + entity + "/administrative_districts",
                           {"*.csv"}, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext())
            add(files.next());
    }
    QDirIterator references(QString(resource) + federalData, {"reference_districts.csv", "profile.csv"},
                            QDir::Files, QDirIterator::Subdirectories);
    while (references.hasNext()) {
        const auto path = references.next();
        if (path.endsWith("/reference_districts.csv")) {
            add(path);
            continue;
        }
        for (const auto& row : readTable(path, 4)) {
            if (!data.districts.contains(row[0]) || data.profiles.contains(row[0])) {
                qWarning("Invalid jurisdiction profile: %s", qPrintable(row[0]));
                data.valid = false;
            } else {
                data.profiles.insert(row[0], row);
            }
        }
    }
    QDirIterator election(QString(resource) + republicData + "/electoral_districts", {"Canton_Constituencies.csv"},
                          QDir::Files, QDirIterator::Subdirectories);
    while (election.hasNext()) {
        for (const auto& row : readTable(election.next(), 7)) {
            data.cantons[stableId(row[5])][row[0]].insert(row[6]);
            if (!data.districts.contains(row[6]))
                data.valid = false;
        }
    }
    for (auto it = data.districts.cbegin(); it != data.districts.cend(); ++it) {
        const auto parent = stableId(it.value()[5]);
        if (it.key() != "Federal_Union" && !data.districts.contains(parent))
            data.valid = false;
    }
    const bool atlasValid = readDistrictAtlas(data.basemap, data.boundaries, data.hierarchy);
    data.valid = atlasValid && readDistrictPopulations(data.hierarchy, data.population) && data.valid;
    for (auto it = data.hierarchy.cbegin(); it != data.hierarchy.cend(); ++it) {
        if (!data.districts.contains(it.key()) && it->kind != QStringLiteral("分组")) {
            data.districts.insert(it.key(), {it->name, it->kind,
                QStringLiteral("依据 SVG 中标注的地理资料"), QStringLiteral("-"), QStringLiteral("-"), it->parent});
        }
    }

    const auto addArea = [&](const QString& id, const QString& name, DistrictMapArea::Kind kind, const QString& parent) {
        const auto boundary = data.boundaries.constFind(id);
        if (boundary != data.boundaries.cend() && !boundary->outline.isEmpty()) {
            const auto color = map_atlas_block_color(id.toUtf8().constData(), data.hierarchy.value(id).depth);
            data.mapAreas.append(DistrictMapArea{id, name, boundary->outline.boundingRect().center(), kind, parent, color});
        }
    };
    for (auto it = data.districts.cbegin(); it != data.districts.cend(); ++it) {
        const auto& row = it.value();
        const auto entry = data.hierarchy.constFind(it.key());
        if (entry == data.hierarchy.cend() || entry->kind != row[1]) {
            data.valid = false;
            continue;
        }
        addArea(it.key(), entry->name, mapKind(entry->kind), entry->parent);
    }
    addArea(federalMembersMap, QStringLiteral("联邦加盟州"), DistrictMapArea::Kind::FederalGroup, "Federal_Union");
    addArea(federalDistrictsMap, QStringLiteral("联邦直辖区"), DistrictMapArea::Kind::FederalGroup, "Federal_Union");
    addArea(federalTerritoriesMap, QStringLiteral("联邦海外属地"), DistrictMapArea::Kind::FederalGroup, "Federal_Union");
    data.valid = data.valid && data.boundaries.contains(QStringLiteral("Federal_Union"))
        && data.boundaries.contains(federalMembersMap) && data.boundaries.contains(federalTerritoriesMap)
        && data.boundaries.contains(federalDistrictsMap) && data.boundaries.contains(QStringLiteral("Federal_Rome_District"))
        && data.hierarchy.contains(QStringLiteral("Federal_Union"));
    return data;
}

QWidget* makeDistrictPage(const DistrictData& data, DistrictMap::Select& selectDistrict, DistrictMap*& map)
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* search = new QLineEdit;
    search->setPlaceholderText(QStringLiteral("搜索区划、驻地、层级或英文 ID"));
    layout->addWidget(search);
    auto* splitter = new QSplitter;
    auto* tree = new QTreeWidget;
    tree->setObjectName("districtTree");
    tree->setHeaderLabels({QStringLiteral("行政区划"), QStringLiteral("类别")});
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree->setUniformRowHeights(true);
    auto* detail = new QTextBrowser;
    detail->setObjectName("districtDetail");
    detail->setOpenLinks(false);
    auto* right = new QSplitter(Qt::Vertical);
    splitter->addWidget(tree);
    splitter->addWidget(right);
    splitter->setSizes({270, 730});
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);

    QMap<QString, QTreeWidgetItem*> nodes;
    for (auto it = data.districts.cbegin(); it != data.districts.cend(); ++it) {
        const auto row = it.value();
        auto* item = new QTreeWidgetItem({data.hierarchy.value(it.key()).name, row[1]});
        item->setData(0, payloadRole, it.key());
        item->setData(0, filterRole, row.mid(0, 4).join(' ') + ' ' + row[5]);
        nodes.insert(it.key(), item);
    }
    auto* unionNode = nodes.value("Federal_Union");
    const auto addGroup = [&](const QString& id) {
        auto* group = new QTreeWidgetItem({data.hierarchy.value(id).name});
        group->setData(0, payloadRole, id);
        group->setData(0, filterRole, group->text(0));
        nodes.insert(id, group);
        return group;
    };
    auto* members = addGroup(federalMembersMap);
    const QList<QTreeWidgetItem*> groups{members, addGroup(federalDistrictsMap), addGroup(federalTerritoriesMap)};
    if (unionNode) {
        tree->addTopLevelItem(unionNode);
        unionNode->addChildren(groups);
    } else {
        tree->addTopLevelItems(groups);
    }
    for (auto it = data.districts.cbegin(); it != data.districts.cend(); ++it) {
        if (it.key() == "Federal_Union")
            continue;
        const auto parentId = data.hierarchy.value(it.key()).parent;
        auto* parent = nodes.value(parentId);
        if (parent && parent != nodes.value(it.key()))
            parent->addChild(nodes.value(it.key()));
        else
            tree->addTopLevelItem(nodes.value(it.key()));
    }
    selectDistrict = [tree, search, nodes](const QString& id) {
        auto* item = nodes.value(id);
        if (!item)
            return;
        if (item->isHidden())
            search->clear();
        for (auto* parent = item->parent(); parent; parent = parent->parent())
            parent->setExpanded(true);
        tree->setCurrentItem(item);
        tree->scrollToItem(item);
    };
    QObject::connect(detail, &QTextBrowser::anchorClicked, page, [selectDistrict](const QUrl& link) {
        if (link.scheme() == QStringLiteral("district"))
            selectDistrict(link.path(QUrl::FullyDecoded));
        else if (link.scheme() == QStringLiteral("https"))
            QDesktopServices::openUrl(link);
    });

    auto* mapPane = new QWidget;
    auto* mapLayout = new QVBoxLayout(mapPane);
    mapLayout->setContentsMargins(0, 0, 0, 0);
    auto* mapControls = new QHBoxLayout;
    auto* layer = new QComboBox;
    layer->setAccessibleName(QStringLiteral("地图范围"));
    layer->setToolTip(QStringLiteral("选择层级查看全图。使用「下级地图」查看当前选区的下级区划。"));
    auto* globe = new QPushButton(QStringLiteral("地球仪"));
    globe->setObjectName("globeToggle");
    globe->setCheckable(true);
    auto* blackHole = new QPushButton(QStringLiteral("黑洞"));
    blackHole->setObjectName("blackHoleSun");
    blackHole->setAccessibleName(QStringLiteral("黑洞太阳彩蛋"));
    blackHole->setToolTip(QStringLiteral("切换太阳的黑洞外观"));
    blackHole->setCheckable(true);
    const auto blackHoleSetting = QStringLiteral("map/blackHoleSun");
    blackHole->setChecked(QSettings().value(blackHoleSetting, false).toBool());
    layer->addItems({QStringLiteral("联邦与海外属地"), QStringLiteral("理想国大区"), QStringLiteral("省与广域市"),
                     QStringLiteral("省区"), QStringLiteral("公社"), QStringLiteral("现实参考区划")});
    auto* zoomOut = new QPushButton(QStringLiteral("−"));
    zoomOut->setAccessibleName(QStringLiteral("缩小地图"));
    auto* zoomIn = new QPushButton(QStringLiteral("+"));
    zoomIn->setAccessibleName(QStringLiteral("放大地图"));
    auto* reset = new QPushButton(QStringLiteral("重置视图"));
    auto* fit = new QPushButton(QStringLiteral("定位选区"));
    auto* drill = new QPushButton(QStringLiteral("下级地图"));
    mapControls->addWidget(layer, 1);
    mapControls->addWidget(globe);
    mapControls->addWidget(blackHole);
    mapControls->addWidget(drill);
    mapControls->addWidget(zoomOut);
    mapControls->addWidget(zoomIn);
    mapControls->addWidget(fit);
    mapControls->addWidget(reset);
    mapLayout->addLayout(mapControls);
    map = new DistrictMap(data.basemap, data.boundaries, data.mapAreas, selectDistrict);
    map->setBlackHoleSun(blackHole->isChecked());
    QObject::connect(blackHole, &QPushButton::toggled, map, [map, blackHoleSetting](bool enabled) {
        map->setBlackHoleSun(enabled);
        QSettings().setValue(blackHoleSetting, enabled);
    });
    QObject::connect(globe, &QPushButton::toggled, blackHole, &QWidget::setVisible);
    const auto flatHelp = QStringLiteral("滚轮缩放，拖动平移，点击区域查看区划。");
    map->setToolTip(flatHelp);
    globe->setToolTip(QStringLiteral("切换地球仪视图"));
    QObject::connect(globe, &QPushButton::toggled, map, [map, globe, flatHelp](bool enabled) {
        map->setGlobeEnabled(enabled);
        globe->setText(enabled ? QStringLiteral("平面地图") : QStringLiteral("地球仪"));
        map->setToolTip(enabled ? QStringLiteral("拖动旋转地球，滚轮缩放，点击区域查看区划。") : flatHelp);
    });
    mapLayout->addWidget(map, 1);
    const QStringList legends{
        QStringLiteral("Wikimedia 世界区划 · 按联邦辖区着色"),
        QStringLiteral("理想国大区"),
        QStringLiteral("理想国二级区划 · 省与广域市"),
        QStringLiteral("理想国省区"),
        QStringLiteral("理想国公社"),
        QStringLiteral("现实行政区划参考")
    };
    const auto boundaryHelp = QStringLiteral(" · 细线：下级区划 · 紫色虚线：参考范围 · 金色高亮：当前选区");
    auto* legend = label(legends[0] + boundaryHelp, "muted");
    mapLayout->addWidget(legend);
    right->addWidget(mapPane);
    right->addWidget(detail);
    right->setSizes({435, 235});
    right->setStretchFactor(0, 3);
    right->setStretchFactor(1, 2);
    QObject::connect(layer, qOverload<int>(&QComboBox::currentIndexChanged), map,
        [map, legend, legends, boundaryHelp](int index) {
        map->setLayer(static_cast<DistrictMap::Layer>(index));
        legend->setText(legends.value(index) + boundaryHelp);
    });
    QObject::connect(layer, qOverload<int>(&QComboBox::activated), map,
        [map](int index) { map->setLayer(static_cast<DistrictMap::Layer>(index)); });
    QObject::connect(zoomOut, &QPushButton::clicked, map, &DistrictMap::zoomOut);
    QObject::connect(zoomIn, &QPushButton::clicked, map, &DistrictMap::zoomIn);
    QObject::connect(fit, &QPushButton::clicked, map, &DistrictMap::fitSelected);
    QObject::connect(reset, &QPushButton::clicked, map, &DistrictMap::resetView);

    QMap<QString, DistrictMap::Layer> mapLayers;
    for (const auto& area : data.mapAreas)
        mapLayers.insert(area.id, DistrictMap::layerFor(area.kind));
    const auto childLayer = [mapLayers](QTreeWidgetItem* item) {
        if (!item)
            return -1;
        const auto current = mapLayers.constFind(item->data(0, payloadRole).toString());
        int next = static_cast<int>(DistrictMap::Layer::Reference) + 1;
        for (int i = 0; i < item->childCount(); ++i) {
            const auto candidate = mapLayers.constFind(item->child(i)->data(0, payloadRole).toString());
            if (candidate != mapLayers.cend() && (current == mapLayers.cend() || *candidate != *current))
                next = qMin(next, static_cast<int>(*candidate));
        }
        return next <= static_cast<int>(DistrictMap::Layer::Reference) ? next : -1;
    };
    drill->setEnabled(false);
    QObject::connect(tree, &QTreeWidget::currentItemChanged, drill,
        [drill, childLayer](QTreeWidgetItem* item, QTreeWidgetItem*) {
            drill->setEnabled(childLayer(item) >= 0);
        });
    QObject::connect(drill, &QPushButton::clicked, map, [map, tree, layer, childLayer] {
        auto* item = tree->currentItem();
        const int target = childLayer(item);
        if (target < 0)
            return;
        item->setExpanded(true);
        layer->setCurrentIndex(target);
        map->showChildren(item->data(0, payloadRole).toString(), static_cast<DistrictMap::Layer>(target));
    });
    QObject::connect(tree, &QTreeWidget::currentItemChanged, map,
        [map, layer, mapLayers](QTreeWidgetItem* item, QTreeWidgetItem*) {
            for (auto* candidate = item; candidate; candidate = candidate->parent()) {
                const auto id = candidate->data(0, payloadRole).toString();
                const auto position = mapLayers.constFind(id);
                if (position != mapLayers.cend()) {
                    layer->setCurrentIndex(static_cast<int>(*position));
                    map->setSelected(id);
                    return;
                }
            }
            if (item && item->text(0) == QStringLiteral("加盟州"))
                layer->setCurrentIndex(static_cast<int>(DistrictMap::Layer::Federal));
            map->setSelected({});
        });

    QObject::connect(tree, &QTreeWidget::currentItemChanged, detail,
        [districts = data.districts, cantons = data.cantons, references = data.profiles,
         boundaries = data.boundaries, population = data.population, detail]
        (QTreeWidgetItem* item, QTreeWidgetItem*) {
            if (!item) {
                detail->clear();
                return;
            }
            const auto id = item->data(0, payloadRole).toString();
            QString html = QStringLiteral("<h2>%1</h2>").arg(item->text(0).toHtmlEscaped());
            const auto row = districts.value(id);
            const auto count = populationText(population.value(id, -1));
            if (row.isEmpty()) {
                html += QStringLiteral("<p>辖区 %1<br><b>配置人口</b> %2</p>").arg(item->childCount()).arg(count);
            } else {
                html += QStringLiteral("<p><b>类别</b> %1<br><b>上级</b> %2<br><b>驻地</b> %3<br>"
                    "<b>配置人口</b> %4<br><b>区划 ID</b> %5<br><b>备注</b> %6</p>")
                    .arg(row[1].toHtmlEscaped(),
                         (item->parent() ? item->parent()->text(0) : row[5]).toHtmlEscaped(),
                         displayValue(row[3]).toHtmlEscaped(), count,
                         id.toHtmlEscaped(), displayValue(row[2]).toHtmlEscaped());
                static const QMap<QString, QString> profiles{
                    {QStringLiteral("大区"), QStringLiteral("理想国 V.ii–vi。大区议会为自由式名单制、四年任期；议会选出主席与委员会，内政部会议任免大区区长。")},
                    {QStringLiteral("省"), QStringLiteral("理想国 V.vii–xi。省议会按县选区实行开放式名单制、五年任期；议会选出主席与委员会，内政部会议任免省长。")},
                    {QStringLiteral("广域市"), QStringLiteral("理想国 V.xii–xvi。议会按县选区实行开放式名单制，市长相对多数直选，两者任期五年。")},
                    {QStringLiteral("省区"), QStringLiteral("理想国 V.xvii–xviii。省下的三级辅助行政区，副省长由内政部会议任免。")},
                    {QStringLiteral("公社"), QStringLiteral("理想国 V.xix–xxii。四级行政区，委员会由公民经单记让渡制选举、任期七年；委员会选出市长并产生市政厅。")},
                    {QStringLiteral("联邦直辖区"), QStringLiteral("联邦第 20、34 条。罗马城内的联邦专属地，与理想国罗马广域市分别建档。")},
                    {QStringLiteral("联邦海外属地"), QStringLiteral("联邦第 34 条列名，由联邦层级管理；驻地和内部分区待资料补充。")}
                };
                QString profile = profiles.value(row[1]);
                if (id == "The_Republic_State") {
                    profile = QStringLiteral("联邦第 1、9、17–18、34 条。首都雅典。理想国总统兼任联邦总统。");
                } else if (row[1] == QStringLiteral("加盟州")) {
                    profile = QStringLiteral("联邦第 9、17–18、34 条。参与联邦选举与理事会。");
                }
                if (!profile.isEmpty())
                    html += "<p>" + profile.toHtmlEscaped() + "</p>";
            }
            const auto reference = references.value(id);
            if (!reference.isEmpty()) {
                html += QStringLiteral("<h3>现实区划参考</h3><p><b>参考驻地</b> %1<br>%2<br>"
                                       "<a href=\"%3\">资料来源</a></p>")
                    .arg(displayValue(reference[1]).toHtmlEscaped(), reference[2].toHtmlEscaped(),
                         reference[3].toHtmlEscaped());
            }
            if (id == "Federal_Rome_District")
                html += QStringLiteral("<p><a href=\"district:Roma_Metropolitan_City\">查看罗马市政区参考</a></p>");
            const auto boundary = boundaries.constFind(id);
            if (boundary != boundaries.cend()) {
                auto note = boundary->reference;
                if (note.isEmpty())
                    note = QStringLiteral("依据 SVG 中的区划路径。");
                html += QStringLiteral("<p><b>地图范围</b> %1</p>").arg(note.toHtmlEscaped());
            }
            else if (!row.isEmpty() || id == federalDistrictsMap)
                html += QStringLiteral("<p><b>地图范围</b> 暂无可核对的独立边界，地图显示上级范围。</p>");
            QStringList children;
            for (int index = 0; index < item->childCount(); ++index) {
                const auto* child = item->child(index);
                const auto childId = child->data(0, payloadRole).toString();
                if (!childId.isEmpty())
                    children.append(QStringLiteral("<li><a href=\"district:%1\">%2</a></li>")
                        .arg(QString::fromLatin1(QUrl::toPercentEncoding(childId)), child->text(0).toHtmlEscaped()));
            }
            if (!children.isEmpty())
                html += QStringLiteral("<h3>下辖区划</h3><ul>%1</ul>").arg(children.join(QString()));
            const auto cantonMap = cantons.value(id);
            if (!cantonMap.isEmpty()) {
                html += QStringLiteral("<h3>县选区</h3><p>供地方议会选举使用。</p><ul>");
                for (auto it = cantonMap.cbegin(); it != cantonMap.cend(); ++it)
                    html += QStringLiteral("<li>%1 · %2 个公社</li>")
                        .arg(displayName(it.key()).toHtmlEscaped()).arg(it.value().size());
                html += "</ul>";
            }
            detail->setHtml(html);
        });
    attachSearch(search, tree);
    if (unionNode) {
        unionNode->setExpanded(true);
        members->setExpanded(true);
        if (auto* core = nodes.value("The_Republic_State"))
            core->setExpanded(true);
        tree->setCurrentItem(unionNode);
    }
    globe->setChecked(true);
    return page;
}

QWidget* makeClausePage(const QVector<Clause>& clauses, const QMap<QString, QStringList>& references,
                        const std::function<void(const QString&)>& openProcedure, const Save& save)
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* search = new QLineEdit;
    search->setPlaceholderText(QStringLiteral("搜索全文，如「州总理」「FU.15」「TR.V.xxiv」"));
    layout->addWidget(search);
    auto* splitter = new QSplitter;
    auto* tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    auto* readerPane = new QWidget;
    auto* readerLayout = new QVBoxLayout(readerPane);
    readerLayout->setContentsMargins(0, 0, 0, 0);
    auto* reader = new QTextBrowser;
    auto* tools = new QComboBox;
    auto* run = new QPushButton(QStringLiteral("打开关联工具"));
    auto* record = new QPushButton(QStringLiteral("登记审查记录"));
    auto* actions = new QHBoxLayout;
    actions->addWidget(tools, 1);
    actions->addWidget(run);
    actions->addWidget(record);
    readerLayout->addWidget(reader, 1);
    readerLayout->addLayout(actions);
    splitter->addWidget(tree);
    splitter->addWidget(readerPane);
    splitter->setSizes({315, 715});
    layout->addWidget(splitter, 1);

    const auto scopeTitle = !clauses.isEmpty() && clauses.first().scope == "FU"
        ? QStringLiteral("联邦同盟宪法") : QStringLiteral("理想国州宪法");
    auto* scope = new QTreeWidgetItem(tree, {scopeTitle});
    scope->setData(0, filterRole, scopeTitle);
    QMap<QString, QTreeWidgetItem*> groups;
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < clauses.size(); ++i) {
        const auto& clause = clauses[i];
        const QString key = clause.scope + ":" + clause.section;
        if (!groups.contains(key)) {
            auto* section = new QTreeWidgetItem(scope, {clause.section});
            section->setData(0, filterRole, clause.section);
            groups.insert(key, section);
        }
        const auto compact = clause.text.left(23).section('\n', 0, 0).trimmed();
        auto* leaf = new QTreeWidgetItem(groups[key], {clause.id + "  " + compact});
        leaf->setData(0, payloadRole, i);
        leaf->setData(0, filterRole, clause.id + " " + clause.text);
        if (!first)
            first = leaf;
    }
    QObject::connect(tree, &QTreeWidget::currentItemChanged, reader,
        [clauses, references, reader, tools, run, record](QTreeWidgetItem* item, QTreeWidgetItem*) {
            tools->clear();
            const auto index = item ? item->data(0, payloadRole) : QVariant();
            record->setEnabled(index.isValid());
            if (!index.isValid()) {
                reader->clear();
                run->setEnabled(false);
                return;
            }
            const auto& clause = clauses.at(index.toInt());
            const auto links = references.value(clause.id);
            tools->addItems(links);
            run->setEnabled(!links.isEmpty());
            const auto note = links.isEmpty() ? QStringLiteral("查阅与人工审查") : QStringLiteral("已关联流程或区划");
            reader->setHtml(QStringLiteral("<h2>%1</h2><p>%2 · %3</p><p style='white-space:pre-wrap'>%4</p>")
                .arg(clause.id.toHtmlEscaped(), clause.section.toHtmlEscaped(),
                     note.toHtmlEscaped(), clause.text.toHtmlEscaped()));
        });
    QObject::connect(run, &QPushButton::clicked, tools, [tools, openProcedure] {
        openProcedure(tools->currentText());
    });
    QObject::connect(record, &QPushButton::clicked, page, [page, tree, clauses, save] {
        const auto index = tree->currentItem()->data(0, payloadRole).toInt();
        bool ok = false;
        const auto note = QInputDialog::getMultiLineText(page, QStringLiteral("登记条文审查"),
            QStringLiteral("记录事实、适用理由或待核问题"), {}, &ok);
        if (ok && !note.trimmed().isEmpty())
            save(clauses[index].id, QStringLiteral("条文审查"), note.trimmed());
    });
    attachSearch(search, tree);
    scope->setExpanded(true);
    if (first) {
        first->parent()->setExpanded(true);
        tree->setCurrentItem(first);
    }
    return page;
}

QString stageTitle(law::Stage stage)
{
    switch (stage) {
    case law::Stage::Congress: return QStringLiteral("国会初审");
    case law::Stage::Council: return QStringLiteral("理事会审议");
    case law::Stage::CongressOverride: return QStringLiteral("国会驳回理事会异议");
    case law::Stage::President: return QStringLiteral("总统签署或退回复议");
    case law::Stage::Reconsideration: return QStringLiteral("议会复议");
    case law::Stage::MandatoryPublication: return QStringLiteral("法案已强制生效，待公布");
    case law::Stage::Published: return QStringLiteral("已签署公布");
    case law::Stage::Closed: return QStringLiteral("表决未通过");
    }
    return {};
}

QString errorTitle(law::Error error)
{
    switch (error) {
    case law::Error::InvalidDay: return QStringLiteral("日期必须不早于上一环节。");
    case law::Error::InvalidCount: return QStringLiteral("请输入有效的赞成票数及全体人数。");
    case law::Error::TooEarly: return QStringLiteral("30 日异议期尚未届满。");
    case law::Error::TooLate: return QStringLiteral("已超过该动作的宪法时限。");
    case law::Error::MissingText: return QStringLiteral("请确认两机构同文，或填写总统退回理由。");
    case law::Error::WrongStage: return QStringLiteral("当前阶段不能执行该动作。");
    case law::Error::None: return {};
    }
    return {};
}

struct VoteFields {
    QWidget* widget;
    QSpinBox* yes;
    QSpinBox* total;

    law::Vote value() const { return {yes->value(), total->value()}; }
};

VoteFields makeVote()
{
    VoteFields fields{new QWidget, number(0, 999999999), number(0, 999999999)};
    auto* layout = new QHBoxLayout(fields.widget);
    layout->setContentsMargins(0, 0, 0, 0);
    fields.yes->setAccessibleName(QStringLiteral("赞成票"));
    fields.total->setAccessibleName(QStringLiteral("投票基数"));
    layout->addWidget(fields.yes);
    layout->addWidget(label("/"));
    layout->addWidget(fields.total);
    return fields;
}

QWidget* makeBillPage(const QVector<Clause>& clauses, const Save& save)
{
    using law::BillKind;
    using law::Stage;
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(label(QStringLiteral("联邦法案"), "pageTitle"));
    layout->addWidget(label(QStringLiteral("第 10、13–15 条 · 共同立法与联邦专属立法采用不同的理事会程序。")));
    auto* name = new QLineEdit;
    auto* scope = new QComboBox;
    for (const auto& clause : clauses) {
        if (clause.id.startsWith("FU.27.") || clause.id.startsWith("FU.28.")) {
            const bool exclusive = clause.id.startsWith("FU.27.");
            scope->addItem(clause.id + "  " + clause.text.section(QStringLiteral("："), 0, 0),
                exclusive ? 0 : 1);
        }
    }
    scope->addItem(QStringLiteral("联邦宪法修正案"), 1);
    scope->addItem(QStringLiteral("影响各州财政或行政组织的法案"), 1);
    scope->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scope->setMinimumContentsLength(22);
    auto* setup = new QFormLayout;
    setup->addRow(QStringLiteral("案名"), name);
    setup->addRow(QStringLiteral("权限事项"), scope);
    auto* proposer = new QComboBox;
    proposer->addItems({QStringLiteral("联邦国会"), QStringLiteral("联邦理事会")});
    setup->addRow(QStringLiteral("创议机构"), proposer);
    layout->addLayout(setup);

    auto* status = label(QStringLiteral("国会初审"), "pageTitle");
    auto* note = label({});
    layout->addWidget(status);
    layout->addWidget(note);
    auto* controls = new QFormLayout;
    auto* day = number(0, 1000000);
    auto congress = makeVote();
    auto council = makeVote();
    auto* sameText = new QCheckBox(QStringLiteral("确认通过相同文本"));
    auto* action = new QComboBox;
    auto* reason = new QLineEdit;
    auto* feedback = label({}, "result");
    controls->addRow(QStringLiteral("模拟日"), day);
    controls->addRow(QStringLiteral("国会赞成 / 全体"), congress.widget);
    controls->addRow(QStringLiteral("理事会赞成 / 全体"), council.widget);
    controls->addRow(sameText);
    controls->addRow(QStringLiteral("动作"), action);
    controls->addRow(QStringLiteral("退回理由"), reason);
    layout->addLayout(controls);
    auto* buttons = new QHBoxLayout;
    auto* apply = new QPushButton(QStringLiteral("执行本环节"));
    auto* reset = new QPushButton(QStringLiteral("新建法案"));
    buttons->addWidget(apply);
    buttons->addWidget(reset);
    buttons->addStretch();
    layout->addLayout(buttons);
    layout->addWidget(feedback);
    layout->addStretch();

    auto bill = std::make_shared<law::FederalBill>(BillKind::FederalExclusive);
    auto* random = randomFill(page, [=] {
        const auto stage = bill->stage();
        if (stage == Stage::Congress) {
            scope->setCurrentIndex(roll(0, scope->count() - 1));
            proposer->setCurrentIndex(roll(0, proposer->count() - 1));
            name->setText(scope->currentText() + QStringLiteral("议案"));
        }
        if (action->isEnabled())
            action->setCurrentIndex(roll(0, action->count() - 1));
        int offset = roll(0, 5);
        if (stage == Stage::Council && scope->currentData().toInt() == 0 && action->currentIndex() == 1)
            offset = 31;
        day->setValue(qMin(1000000, bill->lastDay() + offset));
        if (congress.widget->isEnabled()) {
            congress.total->setValue(roll(900, 1600));
            congress.yes->setValue(congress.total->value() * roll(42, 85) / 100);
        }
        if (council.widget->isEnabled()) {
            council.total->setValue(9);
            council.yes->setValue(roll(3, 9));
        }
        if (reason->isEnabled())
            reason->setText(QStringLiteral("请补充预算估算和执行期限。"));
    }, {name, scope, day, congress.widget, council.widget, action, reason});
    buttons->insertWidget(0, random);
    const auto update = [=] {
        const auto stage = bill->stage();
        const bool exclusive = scope->currentData().toInt() == 0;
        const bool finished = stage == Stage::Published || stage == Stage::Closed;
        const bool congressVote = stage == Stage::Congress || stage == Stage::CongressOverride
            || stage == Stage::Reconsideration;
        const bool councilVote = !exclusive && (stage == Stage::Council || stage == Stage::Reconsideration);
        name->setEnabled(stage == Stage::Congress);
        scope->setEnabled(stage == Stage::Congress);
        proposer->setEnabled(stage == Stage::Congress);
        day->setEnabled(!finished);
        apply->setEnabled(!finished);
        random->setEnabled(!finished);
        congress.widget->setEnabled(congressVote);
        council.widget->setEnabled(councilVote);
        sameText->setEnabled(councilVote);
        action->clear();
        if (stage == Stage::Council && exclusive) {
            action->addItems({QStringLiteral("记录理事会异议"), QStringLiteral("异议期届满且无异议")});
        } else if (stage == Stage::President) {
            action->addItems({QStringLiteral("签署公布"), QStringLiteral("附理由退回复议")});
        } else {
            action->addItem(stageTitle(stage));
        }
        action->setEnabled(action->count() > 1);
        reason->setEnabled(false);
        status->setText(stageTitle(stage));
        const int deadline = bill->deadline();
        note->setText(deadline >= 0
            ? QStringLiteral("上一环节为第 %1 日。当前动作法定截止日为第 %2 日。")
                .arg(bill->lastDay()).arg(deadline)
            : QStringLiteral("以模型内录入的日期和全部席额核算。普通初审以过半数作为模拟口径。"));
        day->setMinimum(bill->lastDay());
    };
    QObject::connect(action, qOverload<int>(&QComboBox::currentIndexChanged), reason, [=](int i) {
        reason->setEnabled(bill->stage() == Stage::President && i == 1);
    });
    QObject::connect(scope, qOverload<int>(&QComboBox::currentIndexChanged), page, [=] {
        if (bill->stage() == Stage::Congress)
            update();
    });
    QObject::connect(reset, &QPushButton::clicked, page, [=] {
        *bill = law::FederalBill(BillKind::FederalExclusive);
        name->clear();
        reason->clear();
        sameText->setChecked(false);
        feedback->clear();
        update();
        day->setValue(0);
        for (auto fields : {congress, council}) {
            fields.yes->setValue(0);
            fields.total->setValue(0);
        }
        name->setFocus();
    });
    QObject::connect(apply, &QPushButton::clicked, page, [=] {
        if (name->text().trimmed().isEmpty()) {
            feedback->setText(QStringLiteral("请输入案名。"));
            return;
        }
        const bool exclusive = scope->currentData().toInt() == 0;
        const auto stage = bill->stage();
        const auto vote = congress.value();
        const auto councilVote = council.value();
        const int today = day->value();
        const int deadline = bill->deadline();
        const bool consent = sameText->isChecked();
        const auto actionName = action->currentText();
        law::Error result = law::Error::WrongStage;
        switch (stage) {
        case Stage::Congress:
            *bill = law::FederalBill(exclusive ? BillKind::FederalExclusive : BillKind::CouncilConsent);
            result = bill->congress(today, vote);
            break;
        case Stage::CongressOverride:
            result = bill->congress(today, vote);
            break;
        case Stage::Council:
            result = bill->council(today, councilVote, exclusive ? action->currentIndex() == 0 : consent);
            break;
        case Stage::President:
        case Stage::MandatoryPublication:
            result = bill->president(today, stage == Stage::President && action->currentIndex() == 1,
                !reason->text().trimmed().isEmpty());
            break;
        case Stage::Reconsideration:
            result = bill->reconsider(today, vote, councilVote, consent);
            break;
        case Stage::Published:
        case Stage::Closed:
            break;
        }
        if (result != law::Error::None) {
            feedback->setText(errorTitle(result));
            return;
        }
        QString record = QStringLiteral("%1 · %2提案 · %3：%4（第 %5 日）")
            .arg(name->text().trimmed(), proposer->currentText(), scope->currentText(), actionName).arg(today);
        if (stage == Stage::Congress || stage == Stage::CongressOverride || stage == Stage::Reconsideration)
            record += QStringLiteral("；国会 %1/%2").arg(vote.yes).arg(vote.total);
        if (!exclusive && (stage == Stage::Council || stage == Stage::Reconsideration))
            record += QStringLiteral("；理事会 %1/%2").arg(councilVote.yes).arg(councilVote.total);
        if (stage == Stage::President && bill->stage() == Stage::Reconsideration)
            record += QStringLiteral("；理由：") + reason->text().trimmed();
        if (stage == Stage::MandatoryPublication && today > deadline)
            record += QStringLiteral("；逾期公布");
        feedback->setText(record);
        save(QStringLiteral("FU.10 / FU.13–15"), stageTitle(bill->stage()), record);
        for (auto fields : {congress, council}) {
            fields.yes->setValue(0);
            fields.total->setValue(0);
        }
        reason->clear();
        sameText->setChecked(false);
        update();
        pulse(apply);
    });
    update();
    return page;
}

law::Threshold threshold(const QString& token)
{
    using law::Threshold;
    const QMap<QString, Threshold> thresholds = {
        {"half", Threshold::Half}, {"twoThirds", Threshold::TwoThirds}, {"oneThird", Threshold::OneThird},
        {"overTwoThirds", Threshold::OverTwoThirds}, {"threeQuarters", Threshold::ThreeQuarters},
        {"fourSevenths", Threshold::FourSevenths}, {"fiveSevenths", Threshold::FiveSevenths}
    };
    return thresholds.value(token, Threshold::Majority);
}

struct CheckResult { bool passed; QString detail; };
using Check = std::function<CheckResult()>;

Check addCheck(QFormLayout* form, const QJsonArray& descriptor, QVector<std::function<void()>>& fillers)
{
    const auto kind = descriptor[0].toString();
    const auto title = descriptor[1].toString();
    auto* titleLabel = label(title);
    if (kind == "check") {
        auto* box = new QCheckBox(QStringLiteral("已确认"));
        box->setAccessibleName(title);
        form->addRow(titleLabel, box);
        fillers.append([box] { box->setChecked(false); });
        return [box, title] { return CheckResult{box->isChecked(), title}; };
    }
    if (kind == "vote" || kind == "quorum") {
        auto fields = makeVote();
        fields.yes->setAccessibleName(title + QStringLiteral("的分子"));
        fields.total->setAccessibleName(title + QStringLiteral("的基数"));
        form->addRow(titleLabel, fields.widget);
        const auto rule = threshold(descriptor[2].toString());
        fillers.append([fields, rule] {
            const int total = roll(40, 120);
            fields.total->setValue(total);
            fields.yes->setValue(qBound(0, law::requiredVotes(total, rule) + roll(-8, 8), total));
            pulse(fields.widget);
        });
        return [fields, rule, title, kind] {
            const auto value = fields.value();
            const int minimum = law::requiredVotes(value.total, rule);
            const bool valid = value.total > 0 && (kind == "quorum" || value.valid());
            const bool passed = valid && value.yes >= minimum;
            return CheckResult{passed, valid
                ? QStringLiteral("%1：%2 / %3，门槛 %4").arg(title).arg(value.yes).arg(value.total).arg(minimum)
                : QStringLiteral("%1：需要有效票数和正数基数").arg(title)};
        };
    }
    auto* value = number(-1, 1000000000);
    value->setValue(-1);
    value->setSpecialValueText(QStringLiteral("待输入"));
    value->setAccessibleName(title);
    form->addRow(titleLabel, value);
    const int low = descriptor[2].toInt();
    const int high = descriptor.size() > 3 ? descriptor[3].toInt() : low;
    fillers.append([value, low, high] {
        value->setValue(roll(qMax(0, low - 3), qMin(value->maximum(), high + 3)));
        pulse(value);
    });
    return [kind, value, title, low, high] {
        const int entered = value->value();
        const bool passed = entered >= 0 && (kind == "min" ? entered >= low
            : kind == "max" ? entered <= high : (entered >= low && entered <= high));
        const auto range = kind == "min" ? QStringLiteral("至少 %1").arg(low)
            : kind == "max" ? QStringLiteral("至多 %1").arg(high)
            : QStringLiteral("%1–%2").arg(low).arg(high);
        const auto shown = entered < 0 ? QStringLiteral("待输入") : QString::number(entered);
        return CheckResult{passed, QStringLiteral("%1：%2（%3）").arg(title, shown, range)};
    };
}

QWidget* makeProcedurePage(const QJsonArray& descriptions, QComboBox*& selector, const Save& save)
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* procedures = new QComboBox;
    selector = procedures;
    procedures->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    procedures->setMinimumContentsLength(25);
    for (const auto& entry : descriptions)
        procedures->addItem(entry.toObject().value("title").toString());
    layout->addWidget(procedures);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    layout->addWidget(scroll, 1);
    const auto load = [=](int i) {
        if (i < 0)
            return;
        const auto entry = descriptions[i].toObject();
        const auto refs = entry.value("refs").toString();
        auto* formPage = new QWidget;
        auto* container = new QVBoxLayout(formPage);
        const auto title = entry.value("title").toString();
        container->addWidget(label(title, "pageTitle"));
        container->addWidget(label(refs, "muted"));
        if (entry.contains("note"))
            container->addWidget(label(entry.value("note").toString()));
        auto* form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        QVector<Check> checks;
        QVector<std::function<void()>> fillers;
        for (const auto& descriptor : entry.value("checks").toArray())
            checks.append(addCheck(form, descriptor.toArray(), fillers));
        container->addLayout(form);
        auto* subject = new QLineEdit;
        subject->setPlaceholderText(QStringLiteral("可填案号、涉事州、议院或地方区划"));
        container->addWidget(subject);
        auto* evidence = new QPlainTextEdit;
        evidence->setPlaceholderText(QStringLiteral("记录批准依据、决议或待核事实"));
        evidence->setMaximumHeight(90);
        container->addWidget(evidence);
        container->addWidget(randomFill(formPage, [=] {
            subject->setText(QStringLiteral("模拟样本 %1").arg(roll(100, 999)));
            for (const auto& fill : fillers)
                fill();
        }, {subject}));
        auto* evaluate = new QPushButton(QStringLiteral("核对并保存结果"));
        container->addWidget(evaluate);
        auto* output = label({}, "result");
        container->addWidget(output);
        container->addStretch();
        QObject::connect(evaluate, &QPushButton::clicked, formPage, [=] {
            bool all = true;
            QStringList lines;
            for (const auto& check : checks) {
                const auto result = check();
                all = all && result.passed;
                lines << (result.passed ? QStringLiteral("满足 · ") : QStringLiteral("待核 · ")) + result.detail;
            }
            const QString outcome = all ? QStringLiteral("录入条件均满足") : QStringLiteral("部分条件未满足");
            const auto summary = lines.join('\n');
            output->setText(outcome + "\n" + summary);
            save(refs, title + " · " + outcome, subject->text().trimmed() + '\n' + summary
                 + '\n' + evidence->toPlainText().trimmed());
        });
        scroll->setWidget(formPage);
    };
    QObject::connect(procedures, qOverload<int>(&QComboBox::currentIndexChanged), scroll, load);
    load(procedures->currentIndex());
    return page;
}

QWidget* makeElectionPage(const Save& save)
{
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* page = new QWidget;
    scroll->setWidget(page);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(label(QStringLiteral("总统产生与议会选举"), "pageTitle"));
    auto* modeBox = new QGroupBox(QStringLiteral("总统产生模式 · FU.9 / TR.II.i–ii"));
    auto* modeLayout = new QFormLayout(modeBox);
    auto modeVote = makeVote();
    auto* regular = new QCheckBox(QStringLiteral("本次为宪法规定日期的定期议会选举"));
    regular->setChecked(true);
    auto* previous = new QComboBox;
    previous->addItems({QStringLiteral("总统选举大会"), QStringLiteral("公民直选")});
    auto* modeResult = label({}, "result");
    auto* calculate = new QPushButton(QStringLiteral("判定总统产生模式"));
    modeLayout->addRow(regular);
    modeLayout->addRow(QStringLiteral("现行模式"), previous);
    modeLayout->addRow(QStringLiteral("附加案赞成 / 有效票"), modeVote.widget);
    modeLayout->addRow(randomFill(page, [=] {
        regular->setChecked(roll(0, 3) != 0);
        previous->setCurrentIndex(roll(0, 1));
        modeVote.total->setValue(1000);
        modeVote.yes->setValue(roll(380, 650));
    }, {regular, previous, modeVote.widget}));
    modeLayout->addRow(calculate);
    modeLayout->addRow(modeResult);
    layout->addWidget(modeBox);

    auto* election = new QGroupBox(QStringLiteral("总统选举大会 · 排序复选"));
    auto* ranked = new QVBoxLayout(election);
    ranked->addWidget(label(QStringLiteral("输入用逗号分隔的候选人。每行填「票数: 候选人 > 候选人」。同一行表示相同排序的一组票。"
        "最低票并列时暂停并登记选举机关的处理。")));
    auto* candidates = new QLineEdit;
    candidates->setPlaceholderText(QStringLiteral("如 甲, 乙, 丙"));
    auto* ballots = new QPlainTextEdit;
    ballots->setMaximumHeight(135);
    ballots->setPlaceholderText(QStringLiteral("7: 甲 > 乙 > 丙\n6: 乙 > 甲 > 丙\n2: 丙 > 乙 > 甲"));
    auto* count = new QPushButton(QStringLiteral("逐轮计票"));
    auto* counts = new QPlainTextEdit;
    counts->setReadOnly(true);
    counts->setMaximumHeight(135);
    ranked->addWidget(candidates);
    ranked->addWidget(ballots);
    ranked->addWidget(randomFill(page, [=] {
        const QStringList names{QStringLiteral("玛尔塔·科瓦奇"), QStringLiteral("阿德里安·莫罗"), QStringLiteral("露西亚·贝里尼")};
        candidates->setText(names.join(QStringLiteral("，")));
        QStringList grouped;
        for (int i = 0; i < names.size(); ++i) {
            const int next = (i + roll(1, 2)) % names.size();
            grouped << QStringLiteral("%1: %2 > %3 > %4").arg(roll(3, 17))
                .arg(names[i], names[next], names[3 - i - next]);
        }
        ballots->setPlainText(grouped.join('\n'));
    }, {candidates, ballots}));
    ranked->addWidget(count);
    ranked->addWidget(counts);
    layout->addWidget(election);

    auto* partyBox = new QGroupBox(QStringLiteral("政党得票门槛 · TR.III.xxvi"));
    auto* partyLayout = new QFormLayout(partyBox);
    auto party = makeVote();
    auto* checkAdmission = new QPushButton(QStringLiteral("核验得票门槛"));
    auto* partyResult = label({}, "result");
    partyLayout->addRow(QStringLiteral("政党所得票 / 有效票"), party.widget);
    partyLayout->addRow(randomFill(page, [=] {
        party.total->setValue(1000);
        party.yes->setValue(roll(70, 130));
    }, {party.widget}));
    partyLayout->addRow(checkAdmission);
    partyLayout->addRow(partyResult);
    layout->addWidget(partyBox);
    auto* governmentBox = new QGroupBox(QStringLiteral("三重动态变轨 · 政体、组阁、共治"));
    auto* governmentLayout = new QFormLayout(governmentBox);
    auto* presidentMode = new QComboBox;
    presidentMode->addItems({QStringLiteral("总统选举大会"), QStringLiteral("公民直选")});
    auto* days = number(0, 365);
    auto senate = makeVote();
    auto* sameParty = new QComboBox;
    sameParty->addItems({QStringLiteral("待确认"), QStringLiteral("同党"), QStringLiteral("不同党")});
    auto* governmentResult = label({}, "result");
    auto* governmentButton = new QPushButton(QStringLiteral("判定本届组阁模式"));
    governmentLayout->addRow(QStringLiteral("总统产生模式"), presidentMode);
    governmentLayout->addRow(QStringLiteral("新一届众议院开会后（日）"), days);
    governmentLayout->addRow(QStringLiteral("直选参议员赞成参与组阁 / 全体直选席"), senate.widget);
    governmentLayout->addRow(QStringLiteral("总统与众议院多数"), sameParty);
    governmentLayout->addRow(randomFill(page, [=] {
        presidentMode->setCurrentIndex(roll(0, 1));
        days->setValue(roll(2, 10));
        senate.total->setValue(56);
        senate.yes->setValue(roll(22, 35));
        sameParty->setCurrentIndex(roll(1, 2));
    }, {presidentMode, days, senate.widget, sameParty}));
    governmentLayout->addRow(governmentButton);
    governmentLayout->addRow(governmentResult);
    layout->addWidget(governmentBox);
    layout->addStretch();

    const auto showGovernmentInputs = [=](int mode) {
        days->setEnabled(mode == 0);
        senate.widget->setEnabled(mode == 0);
        sameParty->setEnabled(mode == 1);
    };
    showGovernmentInputs(0);
    QObject::connect(presidentMode, qOverload<int>(&QComboBox::currentIndexChanged), page, showGovernmentInputs);
    QObject::connect(regular, &QCheckBox::toggled, modeVote.widget, &QWidget::setEnabled);
    QObject::connect(calculate, &QPushButton::clicked, page, [=] {
        const auto vote = modeVote.value();
        if (regular->isChecked() && !vote.valid()) {
            modeResult->setText(QStringLiteral("请输入有效的附加案票数。"));
            return;
        }
        const bool direct = regular->isChecked() ? vote.reaches(law::Threshold::Half) : previous->currentIndex() == 1;
        presidentMode->setCurrentIndex(direct ? 1 : 0);
        const auto mode = direct ? QStringLiteral("公民直选；其他加盟州获得本次选举的临时投票身份，结果确认后终止。")
                                 : QStringLiteral("总统选举大会；其他加盟州代表按人口比例折算，各州至少三个完整票。");
        const auto prefix = regular->isChecked()
            ? QStringLiteral("定期选举附加案 %1/%2。").arg(vote.yes).arg(vote.total)
            : QStringLiteral("提前改选延续原模式。");
        modeResult->setText(prefix + mode);
        save("FU.9 / TR.II.i–ii", QStringLiteral("总统产生模式"), prefix + mode);
    });
    QObject::connect(governmentButton, &QPushButton::clicked, page, [=] {
        QString outcome;
        if (presidentMode->currentIndex() == 1) {
            if (sameParty->currentIndex() == 0) {
                governmentResult->setText(QStringLiteral("已确定为实权半总统制。请补充总统和众议院多数的党派关系。"));
                return;
            }
            outcome = sameParty->currentIndex() == 1
                ? QStringLiteral("实权半总统制 · 总统与众议院多数同党。")
                : QStringLiteral("实权半总统制 · 总统与众议院多数不同党，进入共治。");
        } else if (days->value() > 7) {
            outcome = QStringLiteral("未在七日内作出参与决议 · 由众议院单独组阁。如已有时限内决议，请按决议当日重新录入。");
        } else {
            const auto vote = senate.value();
            if (!vote.valid()) {
                governmentResult->setText(QStringLiteral("请录入有效的直选参议员团表决。七日内未作决议时仍处在组阁选择期。"));
                return;
            }
            outcome = vote.reaches(law::Threshold::Majority)
                ? QStringLiteral("议会内阁制 · 参众联合组阁，本届众议院任期内绑定。")
                : QStringLiteral("议会内阁制 · 众议院单独组阁。");
        }
        governmentResult->setText(outcome);
        save("TR.II.i / TR.III.lii / TR.NOTE", QStringLiteral("组阁模式判定"), outcome);
    });
    QObject::connect(checkAdmission, &QPushButton::clicked, page, [=] {
        const auto vote = party.value();
        if (!vote.valid()) {
            partyResult->setText(QStringLiteral("请输入有效票数。"));
            return;
        }
        const auto status = sim::reachesRepublicAdmission(vote.yes, vote.total)
            ? QStringLiteral("达到门槛") : QStringLiteral("未达到门槛");
        const auto outcome = QStringLiteral("%1/%2 · III.xxvi 最低得票 %3% · %4")
            .arg(vote.yes).arg(vote.total).arg(sim::republicAdmissionPercent).arg(status);
        partyResult->setText(outcome);
        save("TR.III.xxvi", QStringLiteral("政党门槛核验"), outcome);
    });
    QObject::connect(count, &QPushButton::clicked, page, [=] {
        auto names = candidates->text().split(QRegularExpression(QStringLiteral("[,，]")));
        QSet<QString> distinct;
        bool valid = names.size() >= 2 && names.size() <= 64;
        for (auto& name : names) {
            name = name.trimmed();
            if (name.isEmpty() || distinct.contains(name))
                valid = false;
            distinct.insert(name);
        }
        std::vector<law::RankedBallot> parsed;
        for (const auto& line : ballots->toPlainText().split('\n')) {
            if (line.trimmed().isEmpty())
                continue;
            const int delimiter = line.indexOf(':');
            bool ok = false;
            const int weight = line.left(delimiter).trimmed().toInt(&ok);
            if (delimiter < 1 || !ok) {
                valid = false;
                break;
            }
            law::RankedBallot ballot{weight, {}};
            for (const auto& name : line.mid(delimiter + 1).split('>'))
                ballot.ranking.push_back(names.indexOf(name.trimmed()));
            parsed.push_back(ballot);
        }
        const auto result = valid && !parsed.empty() ? law::rankedRunoff(names.size(), parsed)
                                                    : law::RankedResult{{}, -1, false};
        if (!result.valid) {
            counts->setPlainText(QStringLiteral("请核对候选人、票数和排序，每张票内的候选人不得重复。"));
            return;
        }
        QStringList lines;
        for (int i = 0; i < static_cast<int>(result.rounds.size()); ++i) {
            const auto& round = result.rounds[i];
            QStringList tally;
            for (int j = 0; j < names.size(); ++j)
                tally << QStringLiteral("%1 %2").arg(names[j]).arg(round.counts[j]);
            lines << QStringLiteral("第 %1 轮（%2 张有效排序票） · %3")
                .arg(i + 1).arg(round.activeVotes).arg(tally.join(QStringLiteral(" / ")));
            if (round.eliminated >= 0)
                lines << QStringLiteral("淘汰 %1").arg(names[round.eliminated]);
        }
        lines << (result.winner >= 0 ? QStringLiteral("当选：%1").arg(names[result.winner])
                                     : QStringLiteral("未产生胜者，选举机关须处理平票或用尽的排序。"));
        counts->setPlainText(lines.join('\n'));
        save("FU.9 / TR.II.i", QStringLiteral("总统选举大会计票"), lines.join('\n'));
    });
    return scroll;
}

QWidget* makeJournal(Save& save)
{
    constexpr auto key = "journal";
    const auto emptyMessage = QStringLiteral("暂无审查与剧本记录。");
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* reset = new QPushButton(QStringLiteral("重置记录"));
    layout->addWidget(reset, 0, Qt::AlignRight);
    auto* splitter = new QSplitter;
    auto* journal = new QTreeWidget;
    journal->setRootIsDecorated(false);
    journal->setHeaderLabels({QStringLiteral("本地时间"), QStringLiteral("事项")});
    journal->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    journal->header()->setStretchLastSection(true);
    auto* details = new QTextBrowser;
    splitter->addWidget(journal);
    splitter->addWidget(details);
    splitter->setSizes({525, 500});
    layout->addWidget(splitter, 1);
    QObject::connect(journal, &QTreeWidget::currentItemChanged, details,
        [details](QTreeWidgetItem* item, QTreeWidgetItem*) {
            details->setPlainText(item ? item->data(0, payloadRole).toString() : QString());
        });
    QSettings settings;
    const auto history = settings.value(key).toList();
    for (auto it = history.crbegin(); it != history.crend(); ++it) {
        const auto value = it->toMap();
        auto* item = new QTreeWidgetItem(journal, {value.value("time").toString(), value.value("title").toString()});
        item->setData(0, payloadRole, value.value("detail"));
    }
    reset->setEnabled(!history.isEmpty());
    if (history.isEmpty())
        details->setPlainText(emptyMessage);
    else
        journal->setCurrentItem(journal->topLevelItem(0));

    QObject::connect(reset, &QPushButton::clicked, page, [=] {
        QMessageBox confirm(QMessageBox::Warning, QStringLiteral("重置记录"),
            QStringLiteral("清除本机全部审查与剧本记录？此操作无法撤销。"),
            QMessageBox::NoButton, page);
        auto* clear = confirm.addButton(QStringLiteral("清除记录"), QMessageBox::DestructiveRole);
        auto* cancel = confirm.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
        confirm.setDefaultButton(cancel);
        confirm.setEscapeButton(cancel);
        confirm.exec();
        if (confirm.clickedButton() != clear)
            return;

        QSettings store;
        const auto previous = store.value(key);
        store.setValue(key, QVariantList{});
        store.sync();
        if (store.status() != QSettings::NoError) {
            store.setValue(key, previous);
            QMessageBox::warning(page, QStringLiteral("重置失败"), QStringLiteral("本机设置目录不可写。"));
            return;
        }
        journal->clear();
        details->setPlainText(emptyMessage);
        reset->setEnabled(false);
    });

    save = [=](const QString& refs, const QString& title, const QString& contents) {
        QSettings store;
        auto history = store.value(key).toList();
        const auto now = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
        const auto detail = refs + "\n\n" + contents.trimmed();
        history.append(QVariantMap{{"time", now}, {"title", title}, {"detail", detail}});
        store.setValue(key, history);
        store.sync();
        if (store.status() != QSettings::NoError) {
            QMessageBox::warning(page, QStringLiteral("记录未保存"), QStringLiteral("本机设置目录不可写。"));
            return;
        }
        auto* item = new QTreeWidgetItem({now, title});
        item->setData(0, payloadRole, detail);
        journal->insertTopLevelItem(0, item);
        journal->setCurrentItem(item);
        reset->setEnabled(true);
    };
    return page;
}

QWidget* flagMount(const QPixmap& artwork, const QString& name, const std::function<void()>& preview)
{
    auto* mount = new QPushButton;
    mount->setObjectName("bannerFlagMount");
    const auto description = QStringLiteral("放大预览 %1").arg(name);
    mount->setToolTip(description);
    mount->setAccessibleName(description);
    mount->setCursor(Qt::PointingHandCursor);
    mount->setEnabled(!artwork.isNull());
    QObject::connect(mount, &QPushButton::clicked, mount, preview);
    auto* mountLayout = new QHBoxLayout(mount);
    mountLayout->setContentsMargins(4, 2, 6, 4);
    mountLayout->setSizeConstraint(QLayout::SetFixedSize);
    auto* image = new ClothFlag(artwork, mount);
    image->setFixedSize(104, 64);
    image->setAccessibleName(name);
    mountLayout->addWidget(image);
    return mount;
}

QWidget* flag(const QPixmap& artwork, const QString& title, const QString& subtitle,
              const std::function<void()>& preview)
{
    auto* card = new QWidget;
    auto* layout = new QHBoxLayout(card);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(14);
    auto* copy = new QWidget(card);
    auto* identity = new QVBoxLayout(copy);
    identity->setContentsMargins(0, 0, 0, 0);
    identity->setSpacing(3);
    identity->addStretch();
    auto* name = label(title, "identity");
    name->setWordWrap(false);
    identity->addWidget(name);
    auto* detail = label(subtitle, "muted");
    detail->setMinimumHeight(detail->heightForWidth(detail->sizeHint().width()));
    identity->addWidget(detail);
    identity->addStretch();
    layout->addWidget(flagMount(artwork, title + QStringLiteral("旗帜"), preview), 0, Qt::AlignVCenter);
    layout->addWidget(copy, 1);
    return card;
}

class DeskBanner : public QWidget {
public:
    explicit DeskBanner(QWidget* flags)
        : flags_(flags), layout_(new QBoxLayout(QBoxLayout::LeftToRight, this))
    {
        setObjectName("banner");
        layout_->setContentsMargins(18, 9, 18, 9);
        layout_->setSpacing(16);
        layout_->addWidget(flags_, 1);
    }

    void setClock(QWidget* clock)
    {
        clock_ = clock;
        layout_->addWidget(clock_);
        fitContents();
    }

    QSize minimumSizeHint() const override
    {
        return {0, QWidget::minimumSizeHint().height()};
    }

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest)
            fitContents();
        return QWidget::event(event);
    }

private:
    void fitContents()
    {
        if (!clock_)
            return;
        const int available = width() - layout_->contentsMargins().left() - layout_->contentsMargins().right();
        const int required = flags_->sizeHint().width() + layout_->spacing() + clock_->minimumSizeHint().width();
        const auto direction = required > available ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (layout_->direction() != direction) {
            layout_->setDirection(direction);
            updateGeometry();
            if (parentWidget() && parentWidget()->layout())
                parentWidget()->layout()->activate();
        }
    }

    QWidget* flags_;
    QBoxLayout* layout_;
    QWidget* clock_ = nullptr;
};

bool validateData(const DistrictData& data, const QVector<Clause>& clauses,
                  const QMap<QString, QStringList>& references, const QJsonArray& procedures)
{
    QMap<QString, int> totals;
    int originalProvinces = 0;
    for (const auto& row : data.districts) {
        ++totals[row[1]];
        if (row[1] == QStringLiteral("省") && !row[2].startsWith(QStringLiteral("规划增补")))
            ++originalProvinces;
    }
    QSet<QString> ids;
    for (const auto& clause : clauses)
        ids.insert(clause.id);
    bool routesValid = ids.size() == clauses.size();
    for (auto it = references.cbegin(); it != references.cend(); ++it) {
        if (!ids.contains(it.key())) {
            qWarning("Unknown constitutional reference: %s", qPrintable(it.key()));
            routesValid = false;
        }
    }
    return data.valid && routesValid && clauses.size() == 206 && procedures.size() >= 30
        && totals.value(QStringLiteral("加盟州")) == 9 && totals.value(QStringLiteral("联邦直辖区")) == 1
        && totals.value(QStringLiteral("联邦海外属地")) == 29 && totals.value(QStringLiteral("大区")) == 8
        && originalProvinces == 86 && totals.value(QStringLiteral("广域市")) == 42;
}

} // namespace

Desk::Desk()
{
    setWindowTitle(QStringLiteral("宪政工作台"));
    resize(1150, 855);
    setMinimumSize(760, 620);

    auto* page = new QWidget;
    setCentralWidget(page);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(22, 16, 22, 18);
    layout->setSpacing(13);
    auto* navigation = new QTreeWidget;
    auto* decks = new QStackedWidget;
    const auto returnToPage = [navigation, decks] {
        const auto* current = navigation->currentItem();
        if (current && current->data(0, payloadRole).isValid()) {
            decks->setCurrentIndex(current->data(0, payloadRole).toInt());
            navigation->setFocus();
        }
    };
    OpenArtwork showArtwork;
    auto* artworkPage = artworkPreviewPage(returnToPage, showArtwork);
    decks->addWidget(artworkPage);
    const OpenArtwork openArtwork = [decks, artworkPage, showArtwork](const QPixmap& image, const QString& name) {
        if (image.isNull())
            return;
        decks->setCurrentWidget(artworkPage);
        showArtwork(image, name);
    };
    QObject::connect(navigation, &QTreeWidget::itemClicked, this, [=] {
        if (decks->currentWidget() == artworkPage)
            returnToPage();
    });
    const auto previewSymbol = [openArtwork](Symbol symbol, const QString& name) {
        return [openArtwork, symbol, name] { openArtwork(symbolArtwork(symbol), name); };
    };
    auto* flags = new QWidget;
    auto* banner = new DeskBanner(flags);
    auto* identity = new QHBoxLayout(flags);
    identity->setContentsMargins(0, 0, 0, 0);
    identity->setSpacing(20);
    identity->addWidget(flag(symbolThumbnail(Symbol::FederalFlag, QSize(312, 208)),
        QStringLiteral("联邦同盟"), QStringLiteral("Federal Union · 罗马"),
        previewSymbol(Symbol::FederalFlag, QStringLiteral("联邦同盟旗帜"))), 1);
    const auto addDivider = [flags, identity] {
        auto* divider = new QWidget(flags);
        divider->setObjectName("bannerDivider");
        divider->setAttribute(Qt::WA_StyledBackground);
        divider->setFixedSize(1, 46);
        identity->addWidget(divider, 0, Qt::AlignVCenter);
        return divider;
    };
    auto* stateDivider = addDivider();
    auto* stateBanners = new QStackedWidget;
    const int republicBanner = stateBanners->addWidget(flag(symbolThumbnail(Symbol::RepublicFlag, QSize(312, 208)),
        QStringLiteral("理想国"), QStringLiteral("加盟州 · The Republic · 雅典"),
        previewSymbol(Symbol::RepublicFlag, QStringLiteral("理想国州旗"))));
    identity->addWidget(stateBanners, 1);
    auto* officeDivider = addDivider();
    auto* officeBanners = new QStackedWidget;
    const auto addOfficeFlag = [officeBanners, previewSymbol](Symbol symbol, const QString& name) {
        return officeBanners->addWidget(flagMount(symbolThumbnail(symbol, QSize(312, 208)), name,
                                                previewSymbol(symbol, name)));
    };
    const int federalPresidentBanner = addOfficeFlag(Symbol::FederalPresidentFlag, QStringLiteral("联邦总统旗帜"));
    const int republicPresidentBanner = addOfficeFlag(Symbol::RepublicPresidentFlag, QStringLiteral("州总统旗帜"));
    const int premierBanner = addOfficeFlag(Symbol::RepublicPremierFlag, QStringLiteral("州总理旗帜"));
    const int parliamentBanner = addOfficeFlag(Symbol::RepublicParliamentFlag, QStringLiteral("州议会旗帜"));
    identity->addWidget(officeBanners, 0, Qt::AlignVCenter);
    layout->addWidget(banner);
    auto* desk = new QSplitter;
    navigation->setObjectName("navigation");
    navigation->setHeaderHidden(true);
    navigation->setMinimumWidth(197);
    navigation->setIndentation(16);
    navigation->setAnimated(false);
    desk->addWidget(navigation);
    desk->addWidget(decks);
    desk->setSizes({230, 880});
    desk->setStretchFactor(0, 0);
    desk->setStretchFactor(1, 1);
    desk->setChildrenCollapsible(false);
    layout->addWidget(desk, 1);
    layout->addWidget(label(QStringLiteral("F.U.–T.R. v3.5  ·  本地宪制模拟"), "muted"));

    Save save;
    auto* journalPage = makeJournal(save);

    const auto clauses = readClauses();
    const auto districts = readDistricts();
    const auto procedures = QJsonDocument::fromJson(readResource("data/procedures.json").toUtf8()).array();
    QMap<QString, QStringList> references;
    const QString billName = QStringLiteral("正式法案流程");
    const QString districtName = QStringLiteral("行政区划地图");
    const QString electionName = QStringLiteral("选举计票工具");
    const QString federalElectionName = QStringLiteral("联邦改选");
    const QString republicElectionName = QStringLiteral("州选举模拟");
    const QString federalPresidentName = QStringLiteral("联邦总统模拟");
    const QString republicPresidentName = QStringLiteral("州总统模拟");
    const QString governmentName = QStringLiteral("政府模拟");
    const QString federalFlagName = QStringLiteral("联邦同盟旗");
    const QString republicFlagName = QStringLiteral("理想国州旗");
    for (const auto& procedure : procedures) {
        const auto obj = procedure.toObject();
        for (const auto& ref : obj.value("refs").toString().split(' ', Qt::SkipEmptyParts))
            references[ref].append(obj.value("title").toString());
    }
    for (const auto& clause : clauses) {
        if (clause.id.startsWith("FU.27") || clause.id.startsWith("FU.28")
            || QStringList{"FU.10", "FU.13", "FU.14", "FU.15"}.contains(clause.id))
            references[clause.id].append(billName);
        if (clause.id.startsWith("TR.VI.") || clause.id.startsWith("TR.V.") || clause.id == "FU.34"
            || clause.id == "FU.20" || clause.id == "TR.I.iv")
            references[clause.id].append(districtName);
        if (QStringList{"FU.9", "TR.II.i", "TR.II.ii", "TR.III.xxvi", "TR.III.lii", "TR.NOTE"}.contains(clause.id))
            references[clause.id].append(electionName);
        if (clause.id == "FU.17" || clause.id == "FU.18")
            references[clause.id].append(federalElectionName);
        if (clause.id == "TR.VII.i")
            references[clause.id].append(republicElectionName);
        if (QStringList{"FU.1", "FU.8", "FU.9", "FU.15"}.contains(clause.id))
            references[clause.id].append(federalPresidentName);
        if (QStringList{"TR.II.i", "TR.II.ii", "TR.II.x", "TR.III.xli"}.contains(clause.id))
            references[clause.id].append(republicPresidentName);
        if (QStringList{"TR.II.i", "TR.III.xiii", "TR.III.xiv", "TR.III.lii"}.contains(clause.id))
            references[clause.id].append(governmentName);
        if (clause.id == "FU.40")
            references[clause.id].append(federalFlagName);
        if (clause.id == "TR.I.iv")
            references[clause.id].append(republicFlagName);
    }
    auto* federal = new QTreeWidgetItem(navigation, {QStringLiteral("联邦同盟")});
    auto* memberBranch = new QTreeWidgetItem(federal, {QStringLiteral("加盟州")});
    auto* republic = new QTreeWidgetItem(memberBranch, {QStringLiteral("理想国")});
    QJsonArray federalProcedures;
    QJsonArray republicProcedures;
    for (const auto& procedure : procedures) {
        if (procedure.toObject().value("title").toString().startsWith(QStringLiteral("联邦")))
            federalProcedures.append(procedure);
        else
            republicProcedures.append(procedure);
    }
    QVector<Clause> federalClauses;
    QVector<Clause> republicClauses;
    for (const auto& clause : clauses) {
        if (clause.scope == "FU")
            federalClauses.append(clause);
        else
            republicClauses.append(clause);
    }
    auto gameRoutes = std::make_shared<QMap<GameScreen, QTreeWidgetItem*>>();
    QStringList memberNames{QStringLiteral("理想国")};
    const auto members = readTable(federalData + "/administrative_districts/member_states.csv", 6);
    sim::LegislatureConfig legislature;
    const char* regionIds[] = {
        "Gaul-France_Region", "Rhine-Germania_Region", "Austria-Hungary-Danubia_Region", "Polonia-Lithuania_Region",
        "Scandinavia-Kalmar_Region", "Iberian_Region", "Italia-Hellas_Region", "England-Celtic-Realm_Region"
    };
    static_assert(sizeof(regionIds) / sizeof(*regionIds) == sim::regionCount);
    bool legislatureValid = true;
    for (int i = 0; i < sim::regionCount; ++i) {
        const auto count = districts.population.value(QString::fromLatin1(regionIds[i]), -1);
        const bool valid = count >= sim::citizensPerHouseSeat && count <= std::numeric_limits<int>::max();
        legislature.population[i] = valid ? static_cast<int>(count) : 0;
        legislatureValid = legislatureValid && valid;
    }
    QMap<QString, QStringList> chamberRows;
    for (const auto& row : readTable(federalData + "/legislature_seats.csv", 3)) {
        legislatureValid = legislatureValid && !chamberRows.contains(row[0]);
        chamberRows.insert(row[0], row);
    }
    QStringList chamberReferences{QStringLiteral("理想国宪法 VII.i：各大区公民人口每 45 万人一席，余数舍去。")};
    for (const auto& row : members) {
        const auto name = displayName(row[0]);
        if (memberNames.contains(name))
            continue;
        const auto index = memberNames.size() - 1;
        memberNames.append(name);
        const auto chamber = chamberRows.take(stableId(row[0]));
        bool ok = false;
        const int seats = chamber.value(1).toInt(&ok);
        legislatureValid = legislatureValid && ok && seats >= 0 && index < sim::otherStateCount;
        if (index < sim::otherStateCount)
            legislature.otherHouseSeats[index] = qMax(0, seats);
        chamberReferences.append(chamber.value(2));
    }
    legislatureValid = legislatureValid && chamberRows.isEmpty();
    const auto bind = [decks](QTreeWidgetItem* item, QWidget* widget, int banner) {
        item->setData(0, payloadRole, decks->addWidget(widget));
        if (banner != noStateBanner)
            item->setData(0, stateBannerRole, banner);
        return item;
    };
    const auto addPage = [bind](QTreeWidgetItem* parent, const QString& title, QWidget* widget, int banner) {
        return bind(new QTreeWidgetItem(parent, {title}), widget, banner);
    };
    auto* federalSymbols = new SymbolsPage(true, decks);
    auto* republicSymbols = new SymbolsPage(false, decks);
    auto* federalSymbolsRoute = addPage(federal, QStringLiteral("联邦旗帜与徽章"), federalSymbols, noStateBanner);
    auto* republicSymbolsRoute = addPage(republic, QStringLiteral("州旗帜与徽章"), republicSymbols, republicBanner);
    const OpenSymbol openSymbol = [=](Symbol symbol) {
        const bool federalAsset = isFederalSymbol(symbol);
        auto* gallery = federalAsset ? federalSymbols : republicSymbols;
        if (gallery->select(symbol))
            navigation->setCurrentItem(federalAsset ? federalSymbolsRoute : republicSymbolsRoute);
    };
    campaign_ = std::make_unique<CampaignViews>(save, [navigation, gameRoutes](GameScreen screen) {
        if (auto* item = gameRoutes->value(screen))
            navigation->setCurrentItem(item);
    }, openSymbol, memberNames, legislature, chamberReferences);
    const auto addGame = [&](GameScreen screen, QTreeWidgetItem* parent, const QString& title, int banner,
                             const QString& population = {}) {
        auto* page = campaign_->make(screen, population);
        auto* item = title.isEmpty() ? bind(parent, page, banner) : addPage(parent, title, page, banner);
        gameRoutes->insert(screen, item);
        return item;
        return item;
    };
    addGame(GameScreen::FederalHome, federal, {}, noStateBanner,
        populationText(districts.population.value("Federal_Union", -1)));
    addGame(GameScreen::FederalElection, federal, federalElectionName, noStateBanner);
    addGame(GameScreen::FederalParliament, federal, QStringLiteral("联邦议会模拟"), noStateBanner);
    addGame(GameScreen::FederalPresident, federal, federalPresidentName, noStateBanner)
        ->setData(0, officeBannerRole, federalPresidentBanner);
    auto* billRoute = addPage(federal, billName, makeBillPage(clauses, save), noStateBanner);
    DistrictMap::Select selectDistrict;
    DistrictMap* districtMap = nullptr;
    auto* districtRoute = addPage(federal, districtName, makeDistrictPage(districts, selectDistrict, districtMap), noStateBanner);
    banner->setClock(campaign_->makeClock([districtMap](int day, double fraction, int millisecondsPerDay) {
        districtMap->setCampaignClock(day, fraction, millisecondsPerDay);
    }));
    memberBranch->setData(0, payloadRole, districtRoute->data(0, payloadRole));
    addGame(GameScreen::RepublicHome, republic, {}, republicBanner,
        populationText(districts.population.value("The_Republic_State", -1)));
    addGame(GameScreen::RepublicElection, republic, republicElectionName, republicBanner);
    addGame(GameScreen::RepublicParliament, republic, QStringLiteral("州议会模拟"), republicBanner)
        ->setData(0, officeBannerRole, parliamentBanner);
    addGame(GameScreen::RepublicPresident, republic, republicPresidentName, republicBanner)
        ->setData(0, officeBannerRole, republicPresidentBanner);
    auto* governmentRoute = addGame(GameScreen::Government, republic, governmentName, republicBanner);
    for (const auto& row : members) {
        const auto name = displayName(row[0]);
        if (name == QStringLiteral("理想国"))
            continue;
        const auto state = stableId(row[0]);
        const auto reference = districts.profiles.value(state);
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        auto* profile = new QWidget;
        scroll->setWidget(profile);
        auto* details = new QVBoxLayout(profile);
        details->setContentsMargins(17, 14, 17, 16);
        details->setSpacing(12);
        details->addWidget(label(name, "pageTitle"));
        details->addWidget(label(QStringLiteral("联邦同盟 / 加盟州"), "muted"));

        QString asset = state;
        asset.chop(QStringLiteral("_State").size());
        const auto directory = asset.toLower();
        const auto basename = QString(directory).replace('_', '-');
        const QPixmap flagImage(QString(resource) + "assets/" + directory + '/' + basename + "-flag.png");
        const auto seat = displayValue(reference.value(1));
        const auto flagTitle = name + QStringLiteral("州旗");
        const int stateBanner = stateBanners->addWidget(flag(artworkThumbnail(flagImage, QSize(312, 208)),
            name, QStringLiteral("加盟州 · 驻地 %1").arg(seat),
            [openArtwork, flagImage, flagTitle] { openArtwork(flagImage, flagTitle); }));
        if (!flagImage.isNull())
            details->addWidget(flagPreviewCard(flagImage, flagTitle, openArtwork), 0, Qt::AlignLeft);

        auto* basic = new QGroupBox(QStringLiteral("基本信息"));
        basic->setObjectName("overviewInfo");
        auto* info = new QGridLayout(basic);
        info->setColumnStretch(1, 1);
        info->setHorizontalSpacing(14);
        info->setVerticalSpacing(8);
        int infoRow = 0;
        const auto addInfo = [&](const QString& heading, const QString& value) {
            auto* description = label(value);
            description->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            info->addWidget(new QLabel(heading), infoRow, 0, Qt::AlignLeft | Qt::AlignTop);
            info->addWidget(description, infoRow, 1);
            ++infoRow;
        };
        addInfo(QStringLiteral("参考驻地"), seat);
        addInfo(QStringLiteral("配置人口"), populationText(districts.population.value(state, -1)));
        if (!reference.value(2).isEmpty())
            addInfo(QStringLiteral("区划"), reference[2]);
        addInfo(QStringLiteral("联邦职权"), QStringLiteral("参与联邦总统选举和联邦国会改选，由相关部级官员参加联邦理事会。"));
        details->addWidget(basic);

        auto* actions = new QHBoxLayout;
        auto* showDistricts = new QPushButton(QStringLiteral("在地图中查看区划"));
        actions->addWidget(showDistricts);
        QObject::connect(showDistricts, &QPushButton::clicked, profile,
            [navigation, districtRoute, selectDistrict, state] {
                navigation->setCurrentItem(districtRoute);
                selectDistrict(state);
            });
        auto* federalElection = new QPushButton(QStringLiteral("查看本届联邦国会代表"));
        actions->addWidget(federalElection);
        actions->addStretch();
        details->addLayout(actions);
        details->addStretch();
        QObject::connect(federalElection, &QPushButton::clicked, profile, [navigation, gameRoutes] {
            navigation->setCurrentItem(gameRoutes->value(GameScreen::FederalElection));
        });
        addPage(memberBranch, name, scroll, stateBanner);
    }
    auto* electionRoute = addPage(republic, electionName, makeElectionPage(save), republicBanner);
    QComboBox* federalSelector = nullptr;
    QComboBox* republicSelector = nullptr;
    auto* federalReview = makeProcedurePage(federalProcedures, federalSelector, save);
    auto* republicReview = makeProcedurePage(republicProcedures, republicSelector, save);
    auto* federalReviewRoute = addPage(federal, QStringLiteral("联邦条款审查"), federalReview, noStateBanner);
    auto* republicReviewRoute = addPage(republic, QStringLiteral("州条款审查"), republicReview, republicBanner);
    const auto open = [=](const QString& title) {
        if (title == districtName)
            navigation->setCurrentItem(districtRoute);
        else if (title == billName)
            navigation->setCurrentItem(billRoute);
        else if (title == electionName)
            navigation->setCurrentItem(electionRoute);
        else if (title == federalElectionName)
            navigation->setCurrentItem(gameRoutes->value(GameScreen::FederalElection));
        else if (title == republicElectionName)
            navigation->setCurrentItem(gameRoutes->value(GameScreen::RepublicElection));
        else if (title == federalPresidentName)
            navigation->setCurrentItem(gameRoutes->value(GameScreen::FederalPresident));
        else if (title == republicPresidentName)
            navigation->setCurrentItem(gameRoutes->value(GameScreen::RepublicPresident));
        else if (title == governmentName)
            navigation->setCurrentItem(gameRoutes->value(GameScreen::Government));
        else if (title == federalFlagName)
            openSymbol(Symbol::FederalFlag);
        else if (title == republicFlagName)
            openSymbol(Symbol::RepublicFlag);
        else if (federalSelector->findText(title) >= 0) {
            federalSelector->setCurrentText(title);
            navigation->setCurrentItem(federalReviewRoute);
        } else {
            republicSelector->setCurrentText(title);
            navigation->setCurrentItem(republicReviewRoute);
        }
    };
    auto* fedConstitution = addPage(federal, QStringLiteral("联邦宪法"), makeClausePage(federalClauses, references, open, save), noStateBanner);
    auto* stateConstitution = addPage(republic, QStringLiteral("理想国州宪法"), makeClausePage(republicClauses, references, open, save), republicBanner);
    addPage(federal, QStringLiteral("审查与剧本记录"), journalPage, noStateBanner);
    federal->removeChild(fedConstitution);
    federal->insertChild(3, fedConstitution);
    republic->removeChild(stateConstitution);
    republic->insertChild(3, stateConstitution);
    QObject::connect(navigation, &QTreeWidget::currentItemChanged, this,
        [=](QTreeWidgetItem* item, QTreeWidgetItem*) {
        if (!item || !item->data(0, payloadRole).isValid())
            return;
        decks->setCurrentIndex(item->data(0, payloadRole).toInt());
        const auto state = item->data(0, stateBannerRole);
        if (state.isValid())
            stateBanners->setCurrentIndex(state.toInt());
        stateBanners->setVisible(state.isValid());
        stateDivider->setVisible(state.isValid());

        auto office = item->data(0, officeBannerRole);
        if (item == governmentRoute)
            office = campaign_->presidentHeadsGovernment() ? republicPresidentBanner : premierBanner;
        if (office.isValid())
            officeBanners->setCurrentIndex(office.toInt());
        identity->setSpacing(state.isValid() && office.isValid() ? 10 : 20);
        officeBanners->setVisible(office.isValid());
        officeDivider->setVisible(office.isValid());
    });
    navigation->expandAll();
    navigation->setCurrentItem(federal);
    campaign_->refresh();

    setStyleSheet(R"(
        QMainWindow, QScrollArea, QScrollArea > QWidget > QWidget { background: #f4f5f6; }
        QWidget { color: #182b3d; }
        QWidget#banner { background: #162b54; border: 1px solid #c7a24b; border-radius: 9px; }
        QWidget#banner QLabel { color: #f4f2ec; }
        QWidget#bannerDivider { background: #697c98; }
        QPushButton#bannerFlagMount {
            padding: 0;
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1, stop: 0 #8191a8, stop: 1 #566b86);
            border: 1px solid #95a5b9;
            border-radius: 6px;
        }
        QPushButton#bannerFlagMount:hover, QPushButton#bannerFlagMount:focus { border-color: #f0d494; }
        QWidget#banner QLabel#campaignDate { color: #fff4d4; font-size: 14pt; font-weight: 700; }
        QWidget#banner QLabel#clockStatus { color: #d0dceb; }
        QWidget#campaignClock QPushButton { background: #284367; border-color: #5c7292; }
        QWidget#campaignClock QPushButton:hover { background: #38567d; }
        QWidget#campaignClock QPushButton:checked, QWidget#campaignClock QPushButton:focus { border-color: #edcc83; }
        QWidget#campaignClock QPushButton:disabled { color: #a5b4c9; background: #203554; border-color: #475d7e; }
        QLabel#identity { font-size: 20pt; font-weight: 700; }
        QLabel#pageTitle { font-size: 17pt; font-weight: 700; }
        QLabel#symbolTitle { font-size: 14pt; font-weight: 700; }
        QLabel#muted { color: #4f6072; }
        QLabel#result { color: #214e63; padding: 8px 0; }
        QTreeWidget#navigation { padding: 10px 5px; background: #e9eef3; }
        QTreeWidget#navigation::item { padding: 5px 4px; min-height: 18px; }
        QTreeWidget#navigation::item:selected { background: #153650; color: #fff; }
        QTreeWidget, QListWidget, QTextBrowser, QLineEdit, QPlainTextEdit, QComboBox, QSpinBox, QTableWidget {
            background: #fff; border: 1px solid #bdcbd8; border-radius: 4px; padding: 5px;
            selection-background-color: #194b68; selection-color: #fff;
        }
        QTableWidget#officeSeatTable { background: transparent; alternate-background-color: rgba(225, 231, 238, 150); }
        QTextBrowser { padding: 18px; }
        QScrollArea#symbolPreview, QScrollArea#symbolPreview > QWidget { background: #f4f2ec; }
        QToolButton#symbolCard { background: #f4f2ec; border: 1px solid #cad4de; border-radius: 5px; padding: 6px; }
        QToolButton#symbolCard:hover, QToolButton#symbolCard:focus { border-color: #a3833d; }
        QPushButton { background: #153650; color: #fff; padding: 7px 12px; border: 1px solid #153650; border-radius: 4px; }
        QPushButton:hover { background: #235672; }
        QPushButton#blackHoleSun:checked { background: #303752; border-color: #e5b56c; color: #fff3da; }
        QPushButton:disabled { color: #667583; background: #e5ebf0; border-color: #c6d1dc; }
        QLineEdit:focus, QComboBox:focus, QPushButton:focus, QSpinBox:focus { border: 1px solid #ab781e; }
        QGroupBox { border: 1px solid #cbd6e0; margin-top: 1em; padding: 7px; border-radius: 5px; }
        QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0px 4px; font-weight: bold; }
    )");
    dataValid_ = validateData(districts, clauses, references, procedures) && validateSymbolResources()
        && memberNames.size() == sim::otherStateCount + 1 && legislatureValid
        && memberBranch->parent() == federal && republic->parent() == memberBranch
        && fedConstitution->parent() == federal && stateConstitution->parent() == republic
        && federalSymbolsRoute->parent() == federal && republicSymbolsRoute->parent() == republic
        && gameRoutes->size() == static_cast<int>(GameScreen::Count);
    if (!dataValid_)
        qWarning("Validation failed. Loaded %d clauses and %d districts.",
            static_cast<int>(clauses.size()), static_cast<int>(districts.districts.size()));
}

bool Desk::checkData() const
{
    return dataValid_;
}

Desk::~Desk() = default;
