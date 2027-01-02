#include "desk.h"

#include <QApplication>
#include <QFontDatabase>
#include <QGroupBox>
#include <QLabel>
#include <QTreeWidget>

#include <algorithm>

namespace {

bool checkOverviewLayout(Desk& desk)
{
    auto* navigation = desk.findChild<QTreeWidget*>("navigation");
    auto* banner = desk.findChild<QWidget*>("banner");
    const auto clocks = desk.findChildren<QWidget*>("campaignClock");
    if (!navigation || !banner || clocks.size() != 1 || !banner->isAncestorOf(clocks.first()))
        return false;

    const auto* clock = clocks.first();
    const auto boxes = desk.findChildren<QGroupBox*>("overviewInfo");
    const auto flags = banner->findChildren<QWidget*>("clothFlag");
    const auto captions = banner->findChildren<QLabel*>();
    const auto backdrops = desk.findChildren<QWidget*>("officeBackdrop");
    desk.show();
    const int normalWidth = desk.width();
    struct Selection { QString page; QString state; QString office; };
    QList<Selection> selections{
        {QStringLiteral("联邦同盟"), {}, {}},
        {QStringLiteral("理想国"), QStringLiteral("理想国"), {}},
        {QStringLiteral("马耳他"), QStringLiteral("马耳他"), {}},
        {QStringLiteral("联邦总统模拟"), {}, QStringLiteral("联邦总统")},
        {QStringLiteral("州议会模拟"), QStringLiteral("理想国"), QStringLiteral("州议会")},
        {QStringLiteral("州总统模拟"), QStringLiteral("理想国"), QStringLiteral("州总统")},
        {QStringLiteral("联邦同盟"), {}, {}},
    };
    const auto members = navigation->findItems(QStringLiteral("加盟州"), Qt::MatchExactly | Qt::MatchRecursive);
    if (members.size() != 1)
        return false;
    for (int i = 0; i < members.first()->childCount(); ++i) {
        const auto name = members.first()->child(i)->text(0);
        selections.append(Selection{name, name, {}});
    }
    for (const auto& [page, state, office] : selections) {
        const auto matches = navigation->findItems(page, Qt::MatchExactly | Qt::MatchRecursive);
        if (matches.size() != 1)
            return false;
        navigation->setCurrentItem(matches.first());
        for (const int width : {desk.minimumWidth(), normalWidth}) {
            desk.resize(width, desk.minimumHeight());
            QApplication::processEvents();
            const QRect clockBounds(clock->mapTo(banner, QPoint()), clock->size());
            if (!clock->isVisible() || !banner->rect().contains(clockBounds)) {
                qWarning("Campaign controls are clipped at width %d for %s.", width, qPrintable(page));
                return false;
            }
            QStringList visibleFlags;
            for (const auto* flag : flags) {
                if (!flag->isVisible())
                    continue;
                const QRect flagBounds(flag->mapTo(banner, QPoint()), flag->size());
                if (!flag->parentWidget()->rect().contains(flag->geometry())
                    || !banner->rect().contains(flagBounds) || clockBounds.intersects(flagBounds)) {
                    qWarning("Banner flag is clipped or overlaps the controls at width %d: %s",
                             width, qPrintable(flag->accessibleName()));
                    return false;
                }
                visibleFlags.append(flag->accessibleName());
            }
            QStringList expectedFlags{QStringLiteral("联邦同盟旗帜")};
            if (!state.isEmpty())
                expectedFlags.append(state + QStringLiteral("旗帜"));
            if (!office.isEmpty())
                expectedFlags.append(office + QStringLiteral("旗帜"));
            if (visibleFlags != expectedFlags) {
                qWarning("Unexpected overview flags for %s.", qPrintable(page));
                return false;
            }
            for (const auto* caption : captions) {
                if (!caption->isVisible())
                    continue;
                const bool clipped = caption->wordWrap() ? caption->height() < caption->heightForWidth(caption->width())
                                                          : caption->width() < caption->minimumSizeHint().width();
                if (clipped) {
                    qWarning("Banner text is clipped at width %d for %s: %s",
                             width, qPrintable(page), qPrintable(caption->text()));
                    return false;
                }
            }
            int descriptions = 0;
            for (const auto* box : boxes) {
                if (!box->isVisible())
                    continue;
                for (const auto* label : box->findChildren<QLabel*>()) {
                    if (!label->wordWrap())
                        continue;
                    ++descriptions;
                    if (label->height() < label->heightForWidth(label->width())) {
                        qWarning("Overview text is clipped at width %d: %s", width, qPrintable(label->text()));
                        return false;
                    }
                }
            }
            if (office.isEmpty() && descriptions == 0)
                return false;
            const auto visibleBackdrop = std::any_of(backdrops.cbegin(), backdrops.cend(), [](const QWidget* backdrop) {
                return backdrop->isVisible();
            });
            if (visibleBackdrop != !office.isEmpty())
                return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("FederalUnion"));
    app.setApplicationName(QStringLiteral("Constitution"));
    app.setApplicationDisplayName(QStringLiteral("宪政工作台"));
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setPointSize(11);
    app.setFont(font);

    Desk desk;
    if (app.arguments().contains(QStringLiteral("--self-test")))
        return desk.checkData() && checkOverviewLayout(desk) ? 0 : 1;
    desk.show();
    return app.exec();
}
