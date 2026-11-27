#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSurfaceFormat>
#include <QTimer>

int main(int argc, char *argv[])
{
    QSurfaceFormat fmt;
    fmt.setDepthBufferSize(24);
    fmt.setSamples(4);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("qt-cnc"));
    QApplication::setApplicationName(QStringLiteral("qt-cnc"));
    QApplication::setApplicationVersion(QStringLiteral(QT_CNC_VERSION));
    // Lets Wayland compositors match windows to qt-cnc.desktop (and its icon).
    QGuiApplication::setDesktopFileName(QStringLiteral("qt-cnc"));
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/icons/qt-cnc-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Native Qt controller for Grbl / grblHAL CNC machines"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("G-code file to open"));
    const QCommandLineOption connectOpt(QStringLiteral("connect"),
                                        QStringLiteral("Connect to the controller using the last used settings."));
    parser.addOption(connectOpt);
    // Development aid: save a screenshot of the main window after a delay, then quit.
    QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Save a screenshot and quit."), QStringLiteral("file"));
    shotOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption shotDelayOpt(QStringLiteral("screenshot-delay"), QStringLiteral("Delay in ms."), QStringLiteral("ms"), QStringLiteral("3000"));
    shotDelayOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption autorunOpt(QStringLiteral("autorun"), QStringLiteral("Run the file once connected."));
    autorunOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(autorunOpt);
    parser.addOption(shotOpt);
    parser.addOption(shotDelayOpt);
    parser.process(app);

    MainWindow w;
    w.show();
    if (!parser.positionalArguments().isEmpty())
        w.openFile(parser.positionalArguments().first());
    if (parser.isSet(connectOpt))
        w.connectToController();
    if (parser.isSet(autorunOpt))
        w.runWhenReady();
    if (parser.isSet(shotOpt)) {
        const QString file = parser.value(shotOpt);
        QTimer::singleShot(parser.value(shotDelayOpt).toInt(), &w, [&w, file] {
            w.grab().save(file);
            QApplication::quit();
        });
    }
    return app.exec();
}
