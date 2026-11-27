#pragma once

#include "settingsmodel.h"

#include <QDialog>
#include <QHash>
#include <QPointer>

class GrblController;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;

// Editor for the controller's $ settings: typed editors, descriptions,
// change tracking, backup/restore, OpenBuilds machine profiles and resets.
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(GrblController *ctl, QWidget *parent = nullptr);

    // Puts a value into the editor as an unsaved change (e.g. from calibration).
    void setPendingValue(int id, const QString &value);
    QString currentValue(int id) const { return m_values.value(id); }

    void reject() override;

private:
    struct Row
    {
        SettingDef def;
        QTreeWidgetItem *item = nullptr;
        QWidget *editor = nullptr;
    };

    void reload();
    void loadValues(const QVector<SettingDef> &defs, const QVector<SettingGroup> &groups);
    void build(const QVector<SettingDef> &defs, const QVector<SettingGroup> &groups);
    QWidget *makeEditor(Row &row);
    QString editorValue(const Row &row) const;
    void setEditorValue(Row &row, const QString &value);
    void updateChanged();
    void filter(const QString &text);
    void showDescription();
    void writeChanges();
    void writeNext(QList<QPair<int, QString>> todo, QStringList failed, bool needReboot);
    void discardChanges();
    void backup();
    void restore();
    void applyProfile(int index);
    void resetSettings(const QString &cmd, const QString &what);
    void calibrate(int axis);
    bool machineReady(QString *why = nullptr) const;
    void setBusy(bool busy, const QString &text = {});

    GrblController *m_ctl;
    QHash<int, QString> m_values; // as read from the controller
    QVector<Row> m_rows;
    QHash<int, int> m_rowIndex; // id -> index into m_rows
    bool m_busy = false;
    bool m_selfDescribed = false; // grblHAL $ES

    QLineEdit *m_search;
    QTreeWidget *m_tree;
    QTextBrowser *m_desc;
    QLabel *m_status;
    QPushButton *m_write;
    QPushButton *m_discard;
    QPushButton *m_reload;
    QPushButton *m_more;
};

// Steps-per-mm calibration: a calculator from the drive train, and a
// measured fine-tune (move a known distance, measure, correct).
class CalibrationDialog : public QDialog
{
    Q_OBJECT
public:
    CalibrationDialog(GrblController *ctl, int axis, double currentStepsPerMm, QWidget *parent = nullptr);
    double result() const { return m_result; }

private:
    GrblController *m_ctl;
    int m_axis;
    double m_current;
    double m_result = 0;
};
