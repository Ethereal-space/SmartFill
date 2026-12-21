#include "MainWindow.h"
#include "ModelParser.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFont>
#include <QTimer>
#include "TrialLog.h"
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QCryptographicHash>
#include <QMessageBox>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SmartFill"));
    QCoreApplication::setApplicationName(
        QStringLiteral("蜂窝结构自动填胶控制与质量检测系统-仿真联调"));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(QT_STRINGIFY(SMARTFILL_VERSION)));
    application.setFont(QFont(QStringLiteral("Microsoft YaHei"), 10));

    // Windows build has a separate local data directory when started directly.
#ifdef Q_OS_WIN
    if(qEnvironmentVariableIsEmpty("SMARTFILL_DATA_DIR"))
        qputenv("SMARTFILL_DATA_DIR",QDir(QCoreApplication::applicationDirPath()).filePath("data").toUtf8());
#endif
    // 数据目录：默认目录不可写时自动降级；全部不可写时允许用户指定，不再直接退出。
    QString store = resolveSmartFillDataDirectory();
    if (!smartFillDirectoryWritable(store)) {
        const QString detail =
            QStringLiteral("无法写入数据目录：\n%1\n\n已尝试以下目录：\n%2")
                .arg(smartFillPreferredDataDirectory(),
                     smartFillDataDirectoryCandidates().join(QStringLiteral("\n")));
        QMessageBox box(QMessageBox::Critical, QStringLiteral("启动失败"), detail,
                        QMessageBox::Ok, nullptr);
        box.setInformativeText(
            QStringLiteral("常见原因：杀毒软件拦截、目录只读或磁盘空间不足。\n"
                           "点击“确定”后请选择一个可写目录，程序会在该目录保存任务与日志。"));
        box.exec();
        const QString picked = QFileDialog::getExistingDirectory(
            nullptr, QStringLiteral("选择数据目录"), QDir::homePath());
        if (picked.isEmpty() || !smartFillDirectoryWritable(picked)) return 1;
        overrideSmartFillDataDirectory(picked);
        store = resolveSmartFillDataDirectory();
        if (!smartFillDirectoryWritable(store)) return 1;
    }
    // 已从默认目录降级时不弹窗；具体位置由主界面日志说明，避免每次启动都要确认。


    QLockFile lock(store + "/instance.lock");
    const bool locked = lock.tryLock(100);
    if (!locked) {
        if (lock.error() == QLockFile::LockFailedError) {
            const QString serverName="SmartFill-"+QString::fromLatin1(QCryptographicHash::hash(store.toUtf8(),QCryptographicHash::Sha256).toHex().left(24));
            QLocalSocket peer;peer.connectToServer(serverName);
            if(peer.waitForConnected(1500)){peer.write("activate");peer.waitForBytesWritten(1000);return 0;}
            QMessageBox::warning(nullptr,QStringLiteral("程序已运行"),QStringLiteral("现有程序正在启动或未响应，请从托盘恢复窗口。"));return 1;
        }
        // 权限等原因无法建立锁文件时不阻断启动，单实例改由本地套接字保证。
    }
    const QString serverName="SmartFill-"+QString::fromLatin1(QCryptographicHash::hash(store.toUtf8(),QCryptographicHash::Sha256).toHex().left(24));
    QLocalServer::removeServer(serverName);QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QString singleInstanceWarning;
    if(!server.listen(serverName)){
        // 命名管道不可用（权限、杀毒软件或受限环境）不应阻断作业，仅降级为多开风险提示。
        singleInstanceWarning = QStringLiteral("单实例通道不可用（%1），本次允许多开，请勿同时操作同一项目。")
                                    .arg(server.errorString());
    }
    MainWindow window;
    QObject::connect(&window, &MainWindow::modelParsingRequested, &window, [&window] {
        const QString error = openModelParser();
        if (!error.isEmpty()) QMessageBox::warning(&window, QStringLiteral("模型解析"), error);
    });
    window.addStartupWarning(singleInstanceWarning);
    QObject::connect(&server,&QLocalServer::newConnection,&window,[&]{
        while(server.hasPendingConnections()){auto *client=server.nextPendingConnection();client->disconnectFromServer();client->deleteLater();}
        window.showNormal();window.raise();window.activateWindow();
    });
    bool pageOk = false;
    const int startupPage =
        qEnvironmentVariableIntValue("SMARTFILL_PAGE", &pageOk);
    if (pageOk) {
        window.showPage(startupPage);
    }
    const auto args=application.arguments();
    const int camArg=args.indexOf("--cam-plan");
    if(camArg>=0 && camArg+1<args.size()){
        QString error;
        if(!window.importCamPlanningFile(args[camArg+1],&error)) window.addStartupWarning(error);
    }
    window.show();

    const QString screenshotPath = qEnvironmentVariable("SMARTFILL_SCREENSHOT");
    if (!screenshotPath.isEmpty()) {
        QTimer::singleShot(700, &application, [&window, screenshotPath, &application]() {
            window.grab().save(screenshotPath);
            application.quit();
        });
    }

    if (qEnvironmentVariableIsSet("SMARTFILL_SMOKE_TEST")) {
        QTimer::singleShot(1200, &application, &QCoreApplication::quit);
    }

    return application.exec();
}
