#include "desk.h"

#include <QApplication>
#include <QFontDatabase>
#include <QGroupBox>
#include <QLabel>
#include <QTreeWidget>

namespace {

bool checkOverviewLayout(Desk& desk)
{
    auto* navigation = desk.findChild<QTreeWidget*>("navigation");
    if (!navigation)
        return false;

    const auto boxes = desk.findChildren<QGroupBox*>("overviewInfo");
    desk.show();
    const int normalWidth = desk.width();
    for (const auto& page : {QStringLiteral("联邦同盟"), QStringLiteral("理想国")}) {
        const auto matches = navigation->findItems(page, Qt::MatchExactly | Qt::MatchRecursive);
        if (matches.size() != 1)
            return false;
        navigation->setCurrentItem(matches.first());
        for (const int width : {desk.minimumWidth(), normalWidth}) {
            desk.resize(width, desk.minimumHeight());
            QApplication::processEvents();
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
            if (descriptions == 0)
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
    app.setApplicationDisplayName(QStringLiteral("联邦同盟 · 宪法工作台"));
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setPointSize(11);
    app.setFont(font);

    Desk desk;
    if (app.arguments().contains(QStringLiteral("--self-test")))
        return desk.checkData() && checkOverviewLayout(desk) ? 0 : 1;
    desk.show();
    return app.exec();
}
