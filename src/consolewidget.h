#pragma once

#include "grblcontroller.h"

#include <QStringList>
#include <QWidget>

class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

// Serial console: log of traffic plus a command line with history.
class ConsoleWidget : public QWidget
{
    Q_OBJECT
public:
    explicit ConsoleWidget(QWidget *parent = nullptr);

    void appendMessage(GrblController::MessageKind kind, const QString &text);
    void setInputEnabled(bool enabled);
    void focusInput();

signals:
    void commandEntered(const QString &command);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    void submit();

    QPlainTextEdit *m_log;
    QLineEdit *m_input;
    QPushButton *m_send;
    QCheckBox *m_showSent;
    QStringList m_history;
    int m_historyPos = 0;
};
