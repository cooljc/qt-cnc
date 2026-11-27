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
    explicit JogWidget(GrblController *ctl, QWidget *parent = nullptr);

private:
    QToolButton *makeJogButton(const QString &text, const QString &tip, std::array<int, 4> dir);
    void pressed(const std::array<int, 4> &dir);
    void released();
    double stepSize() const;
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
    bool m_jogging = false;
};
