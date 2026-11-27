#pragma once

#include "grblcontroller.h"

#include <QVector>
#include <QWidget>

class QGridLayout;
class QLabel;
class QToolButton;

// Digital read-out: work/machine position per axis, machine state, feed and
// spindle, plus zero / go-to-zero buttons.
class DroWidget : public QWidget
{
    Q_OBJECT
public:
    explicit DroWidget(GrblController *ctl, QWidget *parent = nullptr);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    struct Row
    {
        QChar axis;
        QLabel *name;
        QLabel *work;
        QLabel *machine;
        QToolButton *zero;
        QToolButton *gotoZero;
    };

    void rebuildRows(const QString &axes);
    void updateStatus(const MachineStatus &s);
    void updateEnabled();
    void editPosition(int row);

    GrblController *m_ctl;
    QLabel *m_state;
    QLabel *m_details;
    QGridLayout *m_grid;
    QVector<Row> m_rows;
    QString m_axes;
    QToolButton *m_zeroAll;
    QToolButton *m_gotoXY;
};
