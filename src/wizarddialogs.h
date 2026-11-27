#pragma once

#include "gcodejob.h"
#include "jobplanner.h"
#include "surfacing.h"

#include <QDateTime>
#include <QDialog>

class GrblController;
class JobRunner;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

// Surfacing / flattening wizard: generates a job that is loaded like a file.
class SurfacingDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SurfacingDialog(QWidget *parent = nullptr);
    Surfacing::Params params() const;
    void accept() override;

private:
    void updateSummary();

    QDoubleSpinBox *m_dia, *m_stepover, *m_feed, *m_rpm, *m_width, *m_length, *m_depth, *m_final, *m_safe;
    QComboBox *m_dir;
    QCheckBox *m_coolant, *m_framing;
    QLabel *m_summary;
};

// Start a job part-way through ("recover from line").
class StartFromLineDialog : public QDialog
{
    Q_OBJECT
public:
    StartFromLineDialog(const GCodeJob &job, int suggestedSourceLine, QWidget *parent = nullptr);
    int startIndex() const { return m_index; }
    QStringList preamble() const { return m_preamble; }

private:
    void update();

    const GCodeJob &m_job;
    QSpinBox *m_line;
    QDoubleSpinBox *m_safeZ;
    QDoubleSpinBox *m_delay;
    QLabel *m_info;
    QPlainTextEdit *m_preview;
    QPushButton *m_start;
    int m_index = 0;
    QStringList m_preamble;
    bool m_safeZTouched = false;
};

// Non-modal prompt shown while a job waits at a tool change.
class ToolChangeDialog : public QDialog
{
    Q_OBJECT
public:
    ToolChangeDialog(GrblController *ctl, JobRunner *runner, int tool, const QString &description, int sourceLine,
                     QWidget *parent = nullptr);

private:
    void updateState();

    GrblController *m_ctl;
    JobRunner *m_runner;
    QLabel *m_state;
    QPushButton *m_probe;
    QPushButton *m_continue;
    QPushButton *m_stop;
    bool m_probing = false;
};

// Completed and stopped jobs, newest first (like OpenBuilds' job log).
namespace JobHistory {
struct Entry
{
    QString file;
    QDateTime start;
    QDateTime end;
    bool completed = false;
    QString result;
    qint64 runMs = 0;
};
void record(const Entry &e);
QVector<Entry> load();
void clear();
} // namespace JobHistory

class JobHistoryDialog : public QDialog
{
    Q_OBJECT
public:
    explicit JobHistoryDialog(QWidget *parent = nullptr);
};
