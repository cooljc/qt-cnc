#pragma once

#include "grblcontroller.h"

#include <QWidget>
#include <array>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QSlider;
class QToolButton;

// Jog pad: XY directions (incl. diagonals), Z and optional A, step size,
// jog speed and continuous (press-and-hold) mode.
class JogWidget : public QWidget
{
    Q_OBJECT
public:
    using Dirs = std::array<int, 4>; // -1, 0 or +1 for X, Y, Z, A

    explicit JogWidget(GrblController *ctl, QWidget *parent = nullptr);

    bool isContinuous() const;
    void setContinuous(bool on);
    double stepSize() const;
    void changeStep(int delta);    // next/previous step size
    void changeRate(int deltaPct); // jog speed, 5..100 %
    bool jogAllowed() const;

    // One incremental step in the given direction.
    void stepJog(const Dirs &dir);
    // Continuous jogging: keep moving in this direction until it changes
    // (all zero = stop). Changing direction stops first, then restarts once
    // the machine is idle.
    void setHeld(const Dirs &dir);

private:
    QToolButton *makeJogButton(const QString &text, const QString &tip, Dirs dir);
    void pressed(const Dirs &dir);
    void released();
    void reconcile();
    double feedFor(const std::array<int, 4> &dir) const;
    void updateRateLabel();
    void updateEnabled();

    GrblController *m_ctl;
    QButtonGroup *m_steps;
    QSlider *m_rate;
    QLabel *m_rateLabel;
    QCheckBox *m_continuous;
    QWidget *m_aAxis;
    QList<QToolButton *> m_buttons;
    Dirs m_desired{};          // direction being held (buttons or keys)
    Dirs m_active{};           // continuous jog we started
    bool m_cancelSent = false; // waiting for the machine to stop
};
