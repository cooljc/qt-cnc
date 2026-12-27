#pragma once

#include "grblcontroller.h"

#include <QWidget>

class QLabel;
class QSpinBox;
class QToolButton;

// Manual spindle and coolant control.
//
// When the machine is idle the buttons send G-code (M3/M4/M5 with S, M7/M8/M9).
// While a job is held, Stop toggles Grbl's spindle-stop override (the
// controller restarts the spindle itself on resume) and the coolant buttons
// use the real-time coolant toggles, which also work while a job runs.
class SpindleWidget : public QWidget
{
    Q_OBJECT
public:
    enum class Mode {
        Disabled,
        Manual,     // idle: full control
        ToolChange, // job waiting at a tool change: stop and coolant only
        JobRunning, // coolant toggles only (speed: use the spindle override)
        JobHeld,    // spindle stop override and coolant toggles
    };

    explicit SpindleWidget(GrblController *ctl, QWidget *parent = nullptr);

    void setMode(Mode mode);
    Mode mode() const { return m_mode; }

private:
    void start(int dir); // +1 CW (M3), -1 CCW (M4)
    void stop();
    void applySpeed();
    void toggleCoolant(bool flood);
    void refreshModal();
    void updateRange();
    void updateFromStatus(const MachineStatus &s);
    void updateFromModal(const QString &gc);
    void updateUi();
    bool holdComplete() const;
    bool laserMode() const;

    GrblController *m_ctl;
    Mode m_mode = Mode::Disabled;

    QSpinBox *m_rpm;
    QToolButton *m_set;
    QToolButton *m_cw;
    QToolButton *m_ccw;
    QToolButton *m_stop;
    QToolButton *m_flood;
    QToolButton *m_mist;
    QLabel *m_state;
    QLabel *m_note;

    // Last known state, from whichever of the status report (A:) and the
    // parser state ([GC:]) changed most recently.
    int m_dir = 0; // 0 off, +1 CW, -1 CCW
    bool m_floodOn = false;
    bool m_mistOn = false;
    double m_programmed = 0; // S from [GC:]
    QString m_lastAccessories;
    bool m_stopOverride = false; // spindle stop override engaged during a hold
};
