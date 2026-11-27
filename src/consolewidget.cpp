#include "consolewidget.h"

#include <QCheckBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTime>
#include <QVBoxLayout>

ConsoleWidget::ConsoleWidget(QWidget *parent)
    : QWidget(parent)
{
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_log->setFont(mono);
    m_log->setLineWrapMode(QPlainTextEdit::WidgetWidth);

    m_input = new QLineEdit(this);
    m_input->setFont(mono);
    m_input->setPlaceholderText(tr("Send a command (e.g. $$, G0 X10, $H)  -  Up/Down for history"));
    m_input->installEventFilter(this);
    m_input->setClearButtonEnabled(true);

    m_send = new QPushButton(tr("Send"), this);
    m_showSent = new QCheckBox(tr("Show sent"), this);
    m_showSent->setChecked(true);
    auto *clear = new QPushButton(tr("Clear"), this);

    connect(m_input, &QLineEdit::returnPressed, this, &ConsoleWidget::submit);
    connect(m_send, &QPushButton::clicked, this, &ConsoleWidget::submit);
    connect(clear, &QPushButton::clicked, m_log, &QPlainTextEdit::clear);

    auto *row = new QHBoxLayout;
    row->addWidget(m_input, 1);
    row->addWidget(m_send);
    row->addWidget(m_showSent);
    row->addWidget(clear);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->addWidget(m_log, 1);
    lay->addLayout(row);

    setInputEnabled(false);
}

void ConsoleWidget::appendMessage(GrblController::MessageKind kind, const QString &text)
{
    using K = GrblController::MessageKind;
    if (kind == K::Sent && !m_showSent->isChecked())
        return;

    QString color;
    QString prefix;
    bool bold = false;
    switch (kind) {
    case K::Sent: color = QStringLiteral("#7c8aa0"); prefix = QStringLiteral("&gt; "); break;
    case K::Received: break;
    case K::Info: color = QStringLiteral("#3b82f6"); break;
    case K::Success: color = QStringLiteral("#16a34a"); bold = true; break;
    case K::Warning: color = QStringLiteral("#d97706"); break;
    case K::Error: color = QStringLiteral("#dc2626"); bold = true; break;
    }

    QScrollBar *sb = m_log->verticalScrollBar();
    const bool atBottom = sb->value() >= sb->maximum() - 4;

    QString html = QStringLiteral("<span style=\"color:#8a8a8a\">%1</span> ")
                       .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
    QString body = prefix + text.toHtmlEscaped();
    if (bold)
        body = QStringLiteral("<b>%1</b>").arg(body);
    if (!color.isEmpty())
        body = QStringLiteral("<span style=\"color:%1\">%2</span>").arg(color, body);
    m_log->appendHtml(html + body);

    if (atBottom)
        sb->setValue(sb->maximum());
}

void ConsoleWidget::setInputEnabled(bool enabled)
{
    m_input->setEnabled(enabled);
    m_send->setEnabled(enabled);
}

void ConsoleWidget::submit()
{
    const QString cmd = m_input->text().trimmed();
    if (cmd.isEmpty())
        return;
    if (m_history.isEmpty() || m_history.last() != cmd)
        m_history.append(cmd);
    while (m_history.size() > 200)
        m_history.removeFirst();
    m_historyPos = int(m_history.size());
    m_input->clear();
    emit commandEntered(cmd);
}

bool ConsoleWidget::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Up && !m_history.isEmpty()) {
            m_historyPos = std::max(0, m_historyPos - 1);
            m_input->setText(m_history.at(m_historyPos));
            return true;
        }
        if (ke->key() == Qt::Key_Down && !m_history.isEmpty()) {
            m_historyPos = std::min(int(m_history.size()), m_historyPos + 1);
            m_input->setText(m_historyPos < m_history.size() ? m_history.at(m_historyPos) : QString());
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void ConsoleWidget::focusInput()
{
    m_input->setFocus(Qt::ShortcutFocusReason);
    m_input->selectAll();
}
