
#include <QtWidgets>
#include "TrialLog.h"
#include "ModelParseExchange.h"
#define private public
#include "MainWindow.h"
#include "FillReport.h"
#include "WorkflowPages.h"
#undef private
#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir root;
    if (!root.isValid()) return 2;
    qputenv("SMARTFILL_DATA_DIR", root.path().toUtf8());
    resolveSmartFillDataDirectory(true);
    QCoreApplication::setOrganizationName("SmartFillRegression");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path());
    int failures = 0;
    auto check = [&](bool pass, const char *message) {
        std::printf("%s %s\n", pass ? "PASS" : "FAIL", message);
        if (!pass) ++failures;
    };
    MainWindow w;
    const QString task = w.m_reportDialog->taskId();
    auto feedback = [&](QString state) {
        return QJsonObject{{"task", task}, {"taskState", state}, {"feedbackIntervalMs", 60000}};
    };
    QObject::connect(&w, &MainWindow::taskCommandRequested, [](const QString &, const QString &) {});
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("idle"));
    w.sendTaskCommand("start");
    QMetaObject::invokeMethod(w.m_commandTimer, "timeout", Qt::DirectConnection);
    check(w.taskInProgress() && !w.canSwitchTask(), "unacknowledged command keeps task locked");
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("running"));
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Disconnected, {});
    check(w.taskInProgress() && !w.canSwitchTask(), "disconnect preserves active task uncertainty");
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal,
                             {{"task","another-task"},{"taskState","idle"},{"feedbackIntervalMs",60000}});
    check(w.taskInProgress(), "other task feedback cannot release the uncertain task");
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("running"));
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("stopped"));
    check(!w.taskInProgress() && w.canSwitchTask(), "matching stopped feedback releases task lock");
    w.m_restoring = true;
    check(!w.canSwitchTask(), "project loading blocks task switching and exit");
    w.m_restoring = false;

    QImage image(100, 100, QImage::Format_RGB32);
    image.fill(Qt::white);
    QString imagePath = root.filePath("input.png");
    image.save(imagePath);
    const auto points = QJsonArray{QJsonArray{20,20}, QJsonArray{40,40}};
    QJsonObject result{{"schema","smartfill-model-result-v1"}, {"imagePath",imagePath},
                       {"points",points}, {"path",points}};
    QString error;
    QDir().mkpath(ModelParseExchange::resultsDirectory());
    QString resultPath = ModelParseExchange::resultPath(w.m_projectId);
    auto write = [&](const QJsonObject &doc) {
        QSaveFile file(resultPath);
        auto bytes = QJsonDocument(doc).toJson();
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    };
    check(write(result), "write anonymous parser response fixture");
    w.m_parseState.status = "requested";
    w.pollModelParseResult();
    w.pollModelParseResult();
    check(w.m_parseState.status == "failed" &&
          static_cast<PathPlanningPage *>(w.m_pages->widget(MainWindow::Planning))->previewImage().isNull(),
          "automatic parser response requires project and task identity");
    result["projectId"] = w.m_projectId;
    result["task"] = task;
    check(write(result), "write associated parser response fixture");
    w.m_parseState.status = "requested";
    w.m_pendingResultSignature.clear();
    w.pollModelParseResult();
    w.pollModelParseResult();
    if (w.m_parseState.status != "imported")
        std::fprintf(stderr, "Parser status=%s error=%s\n", qPrintable(w.m_parseState.status), qPrintable(w.m_parseState.message));
    check(w.m_parseState.status == "imported" && w.m_reportDialog->taskId() == task,
          "associated parser response updates current task");
    check(write(result), "write parser response for persistence retry");
    w.m_parseState.status = "requested";
    w.m_pendingResultSignature.clear();
    w.m_projectName = "persistence retry";
    check(QFile::remove(w.autosavePath()) && QDir().mkpath(w.autosavePath()),
          "simulate unavailable project pointer");
    w.pollModelParseResult();
    w.pollModelParseResult();
    check(w.m_parseState.pending() && QFileInfo::exists(resultPath),
          "failed persistence retains pending parser result for retry");
    check(QDir().rmdir(w.autosavePath()), "restore writable project pointer");
    w.pollModelParseResult();
    check(w.m_parseState.status == "imported" && QFileInfo::exists(w.autosavePath()) &&
          !QFileInfo::exists(resultPath),
          "parser result saves and archives after storage recovers");
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("running"));
    if (w.m_trayIcon && w.m_trayIcon->isVisible()) {
        w.m_trayIcon->contextMenu()->actions().last()->trigger();
        check(w.m_trayIcon->isVisible(), "tray exit is blocked while task is running");
    }
    w.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, feedback("stopped"));
    return failures ? 1 : 0;
}
