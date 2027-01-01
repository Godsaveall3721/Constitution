#include "form_input.h"

#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QVector>

#include <utility>

int roll(int minimum, int maximum)
{
    return QRandomGenerator::global()->bounded(minimum, maximum + 1);
}

void pulse(QWidget* widget)
{
    if (!widget->isVisible() || !widget->isEnabled() || widget->graphicsEffect())
        return;
    auto* light = new QGraphicsOpacityEffect(widget);
    light->setOpacity(1.0);
    widget->setGraphicsEffect(light);
    auto* animation = new QPropertyAnimation(light, "opacity", widget);
    animation->setDuration(540);
    animation->setStartValue(1.0);
    animation->setKeyValueAt(0.38, 0.64);
    animation->setEndValue(1.0);
    QObject::connect(animation, &QPropertyAnimation::finished, widget, [widget, light] {
        if (widget->graphicsEffect() == light)
            widget->setGraphicsEffect(nullptr);
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

QPushButton* randomFill(QWidget* owner, std::function<void()> fill, std::initializer_list<QWidget*> fields)
{
    auto* button = new QPushButton(QStringLiteral("随机填充"), owner);
    QVector<QPointer<QWidget>> targets;
    for (auto* field : fields)
        targets.append(field);
    QObject::connect(button, &QPushButton::clicked, owner, [fill = std::move(fill), targets] {
        fill();
        for (const auto& target : targets) {
            if (target)
                pulse(target);
        }
    });
    return button;
}
