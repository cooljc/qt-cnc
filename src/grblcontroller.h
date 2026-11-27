#pragma once

#include "gcodejob.h"
#include "statusreport.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>

#include <functional>

class QIODevice;
class QSerialPort;
class QTcpSocket;

struct FirmwareInfo
{
    QString platform;        // "grblHAL", "Grbl" (classic), "FluidNC"
    QString version;         // e.g. "1.1f"
    QString date;            // from [VER:]
    QString options;         // first field of [OPT:]
    int blockBufferSize = 0; // planner blocks
    int rxBufferSize = 0;    // serial receive buffer in bytes
    QString axisLetters;     // from grblHAL [AXS:] or inferred from status reports
};

// Accumulated machine state built from status reports. Unlike a single
// StatusReport, every field here is always valid.
struct MachineStatus
{
    QString state = QStringLiteral("Unknown");
    int subState = -1;
    int axisCount = 3;
    Axes mpos{};
    Axes wpos{};
    Axes wco{};
    int feedOverride = 100;
    int rapidOverride = 100;
    int spindleOverride = 100;
    double feed = 0;
    double spindle = 0;
    int plannerFree = -1;
    int rxFree = -1;
    QString pins;
    QString accessories;
};

// Talks to a Grbl 1.1 / grblHAL controller over a serial port or TCP socket.
//
// Streaming uses Grbl's character-counting protocol: as many blocks are kept
// in flight as fit in the controller's receive buffer, and each "ok"/"error"
// releases the oldest one. '$' system commands are sent one at a time, as
// Grbl recommends.
class GrblController : public QObject
{
    Q_OBJECT
public:
    enum class Connection { Disconnected, Connecting, Connected };
    Q_ENUM(Connection)

    enum class JobState { Idle, Running, Paused, Stopping };
    Q_ENUM(JobState)

    enum class MessageKind { Sent, Received, Info, Success, Warning, Error };
    Q_ENUM(MessageKind)

    explicit GrblController(QObject *parent = nullptr);
    ~GrblController() override;

    // --- Connection -------------------------------------------------------
    void connectSerial(const QString &portName, int baud);
    void connectTcp(const QString &host, quint16 port);
    void disconnectFromController();

    Connection connection() const { return m_connection; }
    bool isReady() const { return m_connection == Connection::Connected; }
    QString connectionDescription() const { return m_connectionDescription; }
    const FirmwareInfo &firmware() const { return m_firmware; }
    const MachineStatus &status() const { return m_status; }
    const QHash<int, QString> &settings() const { return m_settings; }
    double setting(int number, double fallback) const;
    QString modalState() const { return m_modalState; }
    bool isAlarm() const { return m_status.state == QLatin1String("Alarm"); }

    // Called with the reply lines of a query() (status reports and the final
    // "ok"/"error" excluded). ok is false on "error:N" (errorCode N) or when
    // the command was lost to a reset or disconnect (errorCode -1).
    using QueryCallback = std::function<void(bool ok, int errorCode, const QStringList &lines)>;

    // --- Commands -----------------------------------------------------------
    // Queues one or more lines (separated by '\n'). Comments are stripped.
    void sendCommand(const QString &text);
    // Sends one command with nothing else in flight and collects its reply
    // lines; neither the command nor its replies are shown in the console.
    // The callback is skipped if context is destroyed first.
    void query(const QString &command, QObject *context, QueryCallback callback);
    void sendRealtime(char byte);
    void softReset();
    void unlock();
    void home();
    void feedHold();
    void cycleStart();

    void setWorkZero(const QString &axes);           // e.g. "XYZ"
    void setWorkPosition(QChar axis, double value);
    void gotoWorkZero(const QString &axes);           // e.g. "XY"

    // Incremental jog (G91, mm). Only non-zero axes are included.
    void jog(double dx, double dy, double dz, double da, double feed);
    // Starts a jog that keeps going until jogCancel(). dir is -1 or +1.
    void jogContinuous(QChar axis, int dir, double feed);
    // Multi-axis continuous jog; dirs are -1, 0 or +1 for X, Y, Z, A.
    void jogContinuous(const std::array<int, 4> &dirs, double feed);
    void jogCancel();

    void setFeedOverride(int percent);
    void setSpindleOverride(int percent);
    void setRapidOverride(int percent); // 25, 50 or 100

    // --- Jobs -------------------------------------------------------------
    // Returns false (and emits a message) if the job cannot be started.
    bool startJob(const GCodeJob &job);
    void pauseJob();
    void resumeJob();
    void stopJob();

    JobState jobState() const { return m_jobState; }
    int jobLinesTotal() const { return int(m_job.lines.size()); }
    int jobLinesAcked() const { return m_jobAcked; }
    int jobSourceLineAcked() const;
    qint64 jobElapsedMs() const;
    // About the last finished job: whether every line was sent and
    // acknowledged (even if some were rejected), and how many were rejected.
    bool lastJobReachedEnd() const { return m_lastJobReachedEnd; }
    int lastJobErrors() const { return m_lastJobErrors; }

    // For tests: bytes currently in the controller's receive buffer.
    int bytesInFlight() const { return m_inFlightBytes; }

signals:
    void connectionChanged(GrblController::Connection state);
    void firmwareDetected(const FirmwareInfo &info);
    void statusChanged(const MachineStatus &status);
    void message(GrblController::MessageKind kind, const QString &text);
    void settingsChanged();
    void modalStateChanged(const QString &modals);
    void alarm(int code, const QString &description);
    // An "error:N" reply. jobLine is the 0-based source line if it came from a job, else -1.
    void commandError(int code, const QString &description, const QString &command, int jobLine);
    void jobStateChanged(GrblController::JobState state);
    void jobProgress(int linesAcked, int linesTotal, int sourceLine);
    void jobFinished(bool completed, const QString &reason, qint64 elapsedMs);
    void probeResult(double x, double y, double z, bool success);

private:
    struct Pending
    {
        QByteArray text;   // without '\n'
        int jobIndex = -1; // index into m_job.lines, or -1
        bool exclusive = false;
        bool silent = false; // internal query: don't echo it or its replies
        int queryId = 0;     // query(): collect the reply lines
    };
    struct QueryHandler
    {
        QPointer<QObject> context;
        QueryCallback callback;
    };

    void attachDevice(QIODevice *dev);
    void setConnection(Connection c);
    void resetSession();
    void onReadyRead();
    void handleLine(const QString &line);
    void handleWelcome(const QString &line);
    void handleStatusReport(const StatusReport &r);
    void handleOk(bool isError, int errorCode);
    void handleSetting(const QString &line);
    void pump();
    void enqueue(const QString &line, bool front = false);
    void writeRaw(const QByteArray &bytes);
    void detectionStep();
    void finishDetection();
    void announceFirmware();
    void finishJob(bool completed, QString reason);
    void dropPending();
    bool hasPendingJog() const;
    bool inFlightHasDwell() const;
    void setJobState(JobState s);
    void queueOverrideBytes(int current, int target, char reset, char plus10, char minus10, char plus1, char minus1);
    void controllerWasReset();
    void clearQueue();
    void failQueries(const QQueue<Pending> &lost);

    QIODevice *m_device = nullptr;
    QSerialPort *m_serial = nullptr;
    QTcpSocket *m_socket = nullptr;
    Connection m_connection = Connection::Disconnected;
    QString m_connectionDescription;

    QByteArray m_rxBuffer;
    FirmwareInfo m_firmware;
    MachineStatus m_status;
    QHash<int, QString> m_settings;
    QString m_modalState;

    // Detection
    QTimer m_detectTimer;
    int m_detectAttempt = 0;
    bool m_detected = false;
    bool m_welcomeSeen = false;
    bool m_initPending = false; // $I/$$/$G still to be requested
    bool m_announcePending = false;

    // Streaming
    QQueue<Pending> m_queue;     // not yet sent (manual commands)
    QQueue<Pending> m_inFlight;  // sent, awaiting ok/error
    int m_inFlightBytes = 0;
    bool m_exclusiveInFlight = false;
    bool m_awaitingReset = false; // sent Ctrl-X, waiting for the welcome message
    QTimer m_resetTimer;
    bool m_settingsDirty = false;
    QTimer m_statusTimer;
    QHash<int, QueryHandler> m_queries;
    QStringList m_queryLines;
    int m_nextQueryId = 1;

    // Jobs
    GCodeJob m_job;
    int m_jobNext = 0;   // next job line to send
    int m_jobAcked = 0;  // job lines acknowledged
    JobState m_jobState = JobState::Idle;
    QElapsedTimer m_jobClock;
    qint64 m_jobPausedMs = 0;
    QElapsedTimer m_pauseClock;
    QElapsedTimer m_transitionClock; // ignore stale status right after pause/resume
    bool m_pausedForError = false;
    bool m_waitForIdle = false;  // all lines acked; waiting for motion to finish
    int m_idleReports = 0;
    QTimer m_stopTimer;

    // Real-time override bytes are spaced out because Grbl coalesces repeats
    // that arrive within one main-loop pass.
    QQueue<char> m_overrideBytes;
    QTimer m_overrideTimer;
    QElapsedTimer m_lastOverrideByte;
    int m_feedOvAssumed = 100;    // value after all queued bytes are applied
    int m_spindleOvAssumed = 100;

    bool m_continuousJog = false;
    bool m_jogCancelPending = false;
    bool m_resumePending = false;   // cycle start waits for Hold:0
    QElapsedTimer m_stallClock;     // lost-reply watchdog
    int m_jobErrors = 0;
    bool m_lastJobReachedEnd = false;
    int m_lastJobErrors = 0;
    int m_feedOvTarget = 100;       // what the user last asked for
    int m_spindleOvTarget = 100;
    int m_overrideRetries = 0;
};

Q_DECLARE_METATYPE(FirmwareInfo)
Q_DECLARE_METATYPE(MachineStatus)
