#pragma once

#include "probeprograms.h"

#include <QDialog>

class GrblController;
class JobRunner;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QToolButton;

// Probe wizard (XYZ Probe Plus, Z touch plate, custom XYZ probes), like
// OpenBuilds CONTROL's. Non-modal so the machine can be jogged into place.
class ProbeDialog : public QDialog
{
    Q_OBJECT
public:
    ProbeDialog(GrblController *ctl, JobRunner *runner, QWidget *parent = nullptr);

    // Z probe program for the configured probe (for tool changes).
    static QStringList savedZProbeProgram();

private:
    enum ProbeType { XyzProbePlus, ZPlate, Custom };
    enum Op { OpAuto, OpXYZ, OpX, OpY, OpZ };

    void updateUi();
    void save();
    QStringList currentProgram() const;
    ProbePrograms::Probe probe() const;
    void run();
    void onProgramFinished(const QString &name, bool completed, const QString &reason);
    void onStatus();

    GrblController *m_ctl;
    JobRunner *m_runner;

    QComboBox *m_type;
    QComboBox *m_op;
    QDoubleSpinBox *m_thickness;
    QDoubleSpinBox *m_cx;
    QDoubleSpinBox *m_cy;
    QDoubleSpinBox *m_cz;
    QDoubleSpinBox *m_bit;
    QComboBox *m_bitUnit;
    QComboBox *m_corner;
    QDoubleSpinBox *m_stockW;
    QDoubleSpinBox *m_stockL;
    QFormLayout *m_form;
    QLabel *m_instructions;
    QLabel *m_test;
    QCheckBox *m_skipTest;
    QToolButton *m_showCode;
    QPlainTextEdit *m_code;
    QPushButton *m_run;
    QLabel *m_result;

    bool m_probeTouched = false;
    bool m_running = false;
    bool m_auto = false;
    ProbePrograms::AutoState m_autoState;
    double m_lastProbe[3] = {0, 0, 0};
    bool m_lastProbeOk = false;
};
