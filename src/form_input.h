#pragma once

#include <functional>
#include <initializer_list>

class QPushButton;
class QWidget;

int roll(int minimum, int maximum);
void pulse(QWidget* widget);
QPushButton* randomFill(QWidget* owner, std::function<void()> fill,
                        std::initializer_list<QWidget*> fields = {});
