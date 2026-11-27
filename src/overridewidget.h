#pragma once

#include "grblcontroller.h"

#include <QElapsedTimer>
#include <QWidget>

class QButtonGroup;
class QLabel;
class QSlider;
class QTimer;

// Feed / spindle / rapid overrides (Grbl real-time override commands).
class OverrideWidget : public QWidget
{
    Q_OBJECT
public:
    explicit OverrideWidget(GrblController *ctl, QWidget *parent = nullptr);

private:
    struct Control
    {
        QSlider *slider = nullptr;
        QLabel *value = nullptr;
        QTimer *debounce = nullptr;
        QElapsedTimer lastUserChange;
    };

    void setupControl(Control &c, const QString &name, void (GrblController::*setter)(int), class QGridLayout *grid, int row);
    void updateStatus(const MachineStatus &s);
    void updateEnabled();

    GrblController *m_ctl;
    Control m_feed;
    Control m_spindle;
    QButtonGroup *m_rapid;
};
