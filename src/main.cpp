// SPDX-License-Identifier: GPL-3.0-or-later
#include "airmeter/Version.hpp"
#include "cli/CliRunner.hpp"
#include "ui/MainWindow.hpp"
#include "ui/ThemeManager.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QMessageBox>
#include <QStringList>

int main(int argc, char* argv[]) {
    QStringList rawArgs;
    rawArgs.reserve(argc);
    for (int i = 0; i < argc; ++i) {
        rawArgs.append(QString::fromLocal8Bit(argv[i]));
    }

    if (airmeter::isHeadlessInvocation(rawArgs)) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QString::fromLatin1(airmeter::kAppName));
        QCoreApplication::setApplicationVersion(QString::fromLatin1(airmeter::kAppVersion));
        QCoreApplication::setOrganizationName(QString::fromLatin1(airmeter::kOrganizationName));
        return airmeter::runHeadlessCli(rawArgs);
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QString::fromLatin1(airmeter::kAppName));
    QApplication::setApplicationVersion(QString::fromLatin1(airmeter::kAppVersion));
    QApplication::setOrganizationName(QString::fromLatin1(airmeter::kOrganizationName));
    QApplication::setDesktopFileName(QString::fromLatin1(airmeter::kAppId));

    airmeter::captureInitialSystemTheme();

    QString replayPath;
    for (int i = 1; i < rawArgs.size(); ++i) {
        if (rawArgs[i] == u"--replay" && i + 1 < rawArgs.size()) {
            replayPath = rawArgs[i + 1];
            break;
        }
        if (rawArgs[i].startsWith(u"--replay=")) {
            replayPath = rawArgs[i].mid(9);
            break;
        }
    }

    airmeter::MainWindow window;
    window.show();

    if (!replayPath.isEmpty()) {
        QString err;
        if (!window.loadReplayFile(replayPath, &err)) {
            QMessageBox::warning(&window, QObject::tr("Replay Load Failed"), err);
        }
    }

    return app.exec();
}
