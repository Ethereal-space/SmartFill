#include "TrialLog.h"
#include <QtWidgets>
#include <QCryptographicHash>
#include <QThread>
#include <QTcpServer>
#include <QTcpSocket>
#include "BackgroundRead.h"
#include <cstdio>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

// Exercise persistence without driving native file dialogs.
#define private public
#include "MainWindow.h"
#include "FillReport.h"
#include "WorkflowPages.h"
#undef private

namespace {

bool writeFixture(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(bytes) == bytes.size();
}

QByteArray readFixture(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Drive the real Qt file pickers with paths inside the temporary test project.
bool chooseFiles(QStringList selections, const std::function<void()> &action)
{
    QTimer timer;
    timer.setInterval(35);
    QElapsedTimer elapsed;
    elapsed.start();
    bool ok = true;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        if (elapsed.elapsed() > 7000) {
            std::fprintf(stderr, "Picker timed out: %s\n", qPrintable(dialog->windowTitle()));
            ok = false; dialog->reject(); return;
        }
        if (auto *picker = qobject_cast<QFileDialog *>(dialog)) {
            if (picker->property("fixtureSelected").toBool()) return;
            if (selections.isEmpty()) return;
            picker->setProperty("fixtureSelected", true);
            const QString path = selections.takeFirst();
            picker->setDirectory(QFileInfo(path).absolutePath());
            QTimer::singleShot(150, dialog, [dialog, picker, path] {
                picker->selectFile(path);
                if (auto *entry = picker->findChild<QLineEdit *>("fileNameEdit")) entry->setText(path);
                dialog->accept();
            });
        } else if (qobject_cast<QMessageBox *>(dialog)) {
            dialog->accept();
        }
    });
    timer.start();
    action();
    return ok && selections.isEmpty();
}

} // namespace

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication app(argc, argv);
    QTemporaryDir temporary;
    if (!temporary.isValid()) return 1;
    qputenv("SMARTFILL_DATA_DIR", QDir::toNativeSeparators(temporary.path()).toLocal8Bit());
    resolveSmartFillDataDirectory(true);
    QCoreApplication::setOrganizationName(QStringLiteral("SmartFillTests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temporary.path());
    const QDir root(temporary.path());

    const auto check = [](bool passed, const char *label) {
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", label);
        if (!passed) std::exit(1);
    };
    {
        QTemporaryDir fixture;
        qputenv("SMARTFILL_DATA_DIR",fixture.path().toLocal8Bit());
    resolveSmartFillDataDirectory(true);
        MainWindow ui;
        auto *plan=static_cast<PathPlanningPage *>(ui.m_pages->widget(MainWindow::Planning));
        auto *parameters=static_cast<ParameterPage *>(ui.m_pages->widget(MainWindow::Parameters));
        auto spinUntil=[](const std::function<bool()> &done) {
            QElapsedTimer timer;
            timer.start();
            while (!done() && timer.elapsed()<6000) {
                QApplication::processEvents(QEventLoop::AllEvents,20);
                QThread::msleep(5);
            }
            return done();
        };
        QImage sample(120,80,QImage::Format_RGB32);
        sample.fill(Qt::white);
        QPainter paint(&sample);
        for (int x : {20,60,95}) paint.fillRect(x,30,7,7,Qt::black);
        paint.end();
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        sample.save(&buffer,"PNG");
        QTcpServer server;
        check(server.listen(QHostAddress::LocalHost,0),"camera fixture listens");
        int frames=0;
        QObject::connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto *client=server.nextPendingConnection();
            QObject::connect(client,&QTcpSocket::readyRead,client,[&,client] {
                client->readAll();
                ++frames;
                client->write("HTTP/1.0 200 OK\r\nContent-Type: image/png\r\nContent-Length: "+QByteArray::number(png.size())+"\r\n\r\n"+png);
                client->disconnectFromHost();
            });
            QObject::connect(client,&QTcpSocket::disconnected,client,&QObject::deleteLater);
        });
        qputenv("SMARTFILL_CAMERA_URL",QByteArray("http://127.0.0.1:")+QByteArray::number(server.serverPort())+"/frame");
        ui.m_openCamera->click();
        check(spinUntil([&] { return frames>=2 && ui.m_takePhoto->isEnabled(); }),"platform HTTP frames refresh live");
        ui.m_takePhoto->click();
        auto session=ui.m_cameraSession;
        auto different=sample;
        different.fill(Qt::red);
        ui.updateCameraFrame(session,different);
        check(ui.m_cameraCanvas->image()==sample && ui.m_frame==different,"capture freezes original while live frames continue");
        ui.m_closeCamera->click();
        ui.updateCameraFrame(session,different);
        check(ui.m_cameraCanvas->image()==sample && ui.m_recognize->isEnabled(),"close preserves capture and rejects late frames");
        qunsetenv("SMARTFILL_CAMERA_URL");
        ui.m_recognize->click();
        check(spinUntil([&] {return !ui.m_recognizing;}) && plan->previewResult().points.size()==3,
              "background recognition returns three measured centers");
        const auto holes=plan->previewResult().points;
        ui.startRouteEdit(false);
        for (int i=holes.size()-1;i>=0;--i) ui.routeClick(holes[i],Qt::LeftButton);
        ui.finishRouteEdit(true);
        check(plan->previewResult().path.first()==holes.last(),"manual secondary path saves click order");
        ui.startRouteEdit(true);
        ui.routeClick(holes.last(),Qt::LeftButton);
        ui.routeClick(holes.first(),Qt::LeftButton);
        ui.finishRouteEdit(true);
        check(plan->previewResult().path.first()==holes.first(),"modify swaps two route nodes");
        ui.m_routeLevel->setCurrentIndex(0);
        ui.startRouteEdit(false);
        ui.routeClick(holes.first(),Qt::LeftButton);
        ui.routeClick(holes.last(),Qt::LeftButton);
        ui.finishRouteEdit(true);
        const auto route=plan->snapshot().value("primaryPath");
        check(route.toArray().size()==2,"primary route editable independently");
        for (int i=0;i<4;++i) {
            ui.m_layers[i]->setChecked(true);
            ui.m_layers[i]->setChecked(false);
            check(!ui.m_overallCanvas->m_layers[i],"visibility toggle reaches correct overlay");
        }
        const auto task=ui.m_reportDialog->taskId();
        check(ui.loadProject(ui.autosavePath()) && plan->snapshot()["primaryPath"]==route &&
              ui.m_reportDialog->taskId()==task,"saved routes and task identity survive reload");
        QStringList commands;
        QObject::connect(&ui,&MainWindow::taskCommandRequested,[&](const QString &id,const QString &cmd) {
            if (id==task) commands<<cmd;
        });
        auto reportState=[&](const QString &state) {
            ui.updatePlatformFeedback(MainWindow::DeviceHealth::Normal,{{"task",task},{"taskState",state}});
        };
        auto confirm=[&](bool accept) {
            QTimer::singleShot(0,&ui,[=] {
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                check(box && box->text()==QStringLiteral("是否完成蜂窝板固定夹紧"),"exact clamp confirmation");
                for (auto *button : box->buttons())
                    if (box->buttonRole(button)==(accept?QMessageBox::AcceptRole:QMessageBox::RejectRole)) { button->click(); break; }
            });
            ui.startTask();
        };
        reportState("idle");
        confirm(false);
        check(commands.isEmpty(),"cancel never dispatches start");
        confirm(true);
        check(commands==QStringList{"start"},"confirmed start dispatches once");
        reportState("running");
        ui.m_pauseButton->click();
        check(commands.last()=="pause" && !ui.m_pauseButton->isEnabled(),"pause request waits for device");
        reportState("paused");
        check(ui.m_pauseButton->text()==QStringLiteral("恢复任务"),"paused feedback toggles label");
        ui.m_pauseButton->click();
        reportState("running");
        check(commands.last()=="resume" && ui.m_pauseButton->text()==QStringLiteral("暂停任务"),"resume toggles back");
        reportState("idle");
        ui.handleAction(QStringLiteral("补填"));
        ui.updatePlatformFeedback(MainWindow::DeviceHealth::Normal,{{"task",task},{"taskState","idle"},{"ackCommand","refill"}});
        ui.handleAction(QStringLiteral("清扫"));
        check(commands.contains("refill") && commands.last()=="clean","refill and cleaning use task-scoped requests");
        check(!ui.loadProject(ui.autosavePath()),"task switch waits for active device request");
        ui.updatePlatformFeedback(MainWindow::DeviceHealth::Normal,{{"task",task},{"taskState","idle"},{"ackCommand","clean"}});
        auto *tasks=static_cast<TaskManagementPage *>(ui.m_pages->widget(MainWindow::TaskManagement));
        tasks->newTaskRequested();
        check(ui.m_reportDialog->taskId()!=task,"new task has independent identity");
        QTimer picker;
        QObject::connect(&picker,&QTimer::timeout,[&] {
            auto *dialog=qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            const auto options=dialog->comboBoxItems().filter(task);
            if (options.size()==1) { dialog->setTextValue(options.first());dialog->accept(); }
            else dialog->reject();
        });
        picker.start(20);
        ui.m_chooseTask->click();
        picker.stop();
        check(ui.m_reportDialog->taskId()==task && plan->snapshot().value("primaryPath")==route,
              "dashboard task picker restores selected archived route");
        auto data=plan->snapshot();
        const auto input=fixture.filePath("board.png");
        check(sample.save(input),"write overlay fixture");
        data["imagePath"]=input;
        data["holeIds"]=QJsonArray{"H1","H2","H3"};
        data["inserts"]=QJsonArray{QJsonObject{{"id","M17"},{"point",QJsonArray{20,30}}}};
        QString error;
        check(ui.acceptExternalHoleResult(data,&error) && ui.m_overallCanvas->m_inserts.size()==1 &&
              ui.m_overallCanvas->m_holeIds.at(2).toString()=="H3","projected insert and hole IDs reach right pane");
        data["holeIds"]=QJsonArray{"H1","H1","H2"};
        check(!ui.acceptExternalHoleResult(data,&error) && ui.m_overallCanvas->m_holeIds.at(2).toString()=="H3",
              "invalid identifiers preserve current preview");
        QJsonObject critical{{"platform",QJsonObject{{"max_speed_mm_s",123}}}};
        check(!parameters->m_maxSpeed->isEnabled() && !parameters->allowParameterChanges(critical,&error),
              "critical controls and imported values locked");
        const auto password=[&](const QString &value) {
            QTimer timer;
            QObject::connect(&timer,&QTimer::timeout,[&] {
                auto *input=qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                if (input) {input->setTextValue(value); input->accept();}
            });
            timer.start(10);
            return parameters->unlockParameters();
        };
        check(password("fixture-only-A12") && parameters->m_airPressure->isEnabled(),"initial administrator setup unlocks critical fields");
        parameters->lockParameters();
        check(!password("wrong-password") && !parameters->m_maxSpeed->isEnabled(),"wrong password keeps parameters locked");
        check(password("fixture-only-A12") && parameters->allowParameterChanges(critical,&error),"saved credential permits critical changes");
        ui.showPage(MainWindow::Parameters);
        ui.show();
        ui.showPage(MainWindow::Dashboard);
        check(!parameters->m_maxSpeed->isEnabled(),"leaving parameter page locks controls");
    }
    qputenv("SMARTFILL_DATA_DIR",QDir::toNativeSeparators(temporary.path()).toLocal8Bit());
    resolveSmartFillDataDirectory(true);
    MainWindow window;
    auto *report = window.m_reportDialog;
    QString error;
    const bool desktopDialogs = QApplication::platformName() == QStringLiteral("windows");
    auto *parameters = static_cast<ParameterPage *>(window.m_pages->widget(MainWindow::Parameters));
    check(parameters->buildDocument().value("vision_hole_fit").toObject().value("fillable").isNull(),
          "unmeasured opening produces no fillability conclusion");

    const auto waitForEvents = [](int milliseconds) {
        QEventLoop events;
        QTimer::singleShot(milliseconds, &events, &QEventLoop::quit);
        events.exec();
    };
    window.m_feedbackTimer->setTimerType(Qt::PreciseTimer);
    window.showFeedback(QStringLiteral("较早提示"));
    waitForEvents(1600);
    window.showFeedback(QStringLiteral("最新警告"), true);
    waitForEvents(1450);
    check(window.m_feedbackLabel->text().contains(QStringLiteral("最新警告")) &&
          window.m_feedbackLabel->property("warning").toBool(),
          "old feedback cannot dismiss a newer warning");
    waitForEvents(1300);
    check(window.m_feedbackLabel->text() == QStringLiteral("系统等待操作") &&
          !window.m_feedbackLabel->property("warning").toBool(),
          "latest feedback expires and clears warning style");
    const QJsonObject deviceSnapshot{{"actualPositionMm", QJsonArray{1, 2, 3}},
        {"completedInserts", 3}, {"totalInserts", 10}, {"currentInsertId", "I-04"}};
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, deviceSnapshot);
    check(window.m_actualPosition[0]->text().contains(QStringLiteral("1.00 mm")) &&
          window.m_insertProgressLabel->text() == QStringLiteral("3 / 10") &&
          window.m_currentInsertLabel->text() == QStringLiteral("I-04"),
          "connected platform shows measured progress");
    auto currentPacket = deviceSnapshot;
    currentPacket["task"] = report->taskId();
    currentPacket["operationMode"] = "auto";
    currentPacket["targetPositionMm"] = QJsonArray{4, 5, 6};
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, currentPacket);
    auto oldPacket = currentPacket;
    oldPacket["task"] = "previous-task";
    oldPacket["targetPositionMm"] = QJsonArray{90, 91, 92};
    oldPacket["actualPositionMm"] = QJsonArray{8, 9, 10};
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, oldPacket);
    check(window.m_insertProgressLabel->text() == QStringLiteral("3 / 10") &&
          window.m_currentInsertLabel->text() == QStringLiteral("I-04") &&
          window.m_targetPosition[0]->text().contains(QStringLiteral("4.00 mm")) &&
          window.m_actualPosition[0]->text().contains(QStringLiteral("8.00 mm")),
          "late foreign feedback preserves active target and progress while updating measured position");
    window.addLog(QStringLiteral("模式回归"));
    const auto lastEntry = QJsonDocument::fromJson(readFixture(root.filePath("trial-events.jsonl"))
                               .trimmed().split('\n').last()).object();
    check(window.findChild<QLabel *>("subtitle")->text().contains(QStringLiteral("运行正常")) &&
          lastEntry.value("mode").toString() == QStringLiteral("自动模式"),
          "header and stored log agree with live device feedback");
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Disconnected, deviceSnapshot);
    check(window.m_actualPosition[0]->text().contains(QStringLiteral("未采集")) &&
          window.m_insertProgressLabel->text() == QStringLiteral("— / —") &&
          window.m_currentInsertLabel->text() == QStringLiteral("未采集"),
          "disconnect clears stale coordinates and insert progress");
    check(!window.m_platformWatchdog->isActive() && window.m_platformWatchdog->interval() == 3000,
          "explicit disconnect disarms the watchdog and restores its default");
    auto heartbeat = deviceSnapshot;
    heartbeat["feedbackIntervalMs"] = 200;
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, heartbeat);
    waitForEvents(300);
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, deviceSnapshot);
    const auto lastFeedback = window.m_lastPlatformFeedbackLabel->text();
    waitForEvents(400);
    check(window.m_platformWatchdog->isActive() && window.m_deviceIndicator->styleSheet().contains("#00c853"),
          "fresh feedback extends the configured watchdog deadline");
    waitForEvents(320);
    check(window.m_deviceConnectionLabel->text() == QStringLiteral("通信超时") &&
          window.m_deviceIndicator->styleSheet().contains("#ffca28") &&
          window.m_lastPlatformFeedbackLabel->text() == lastFeedback &&
          window.m_actualPosition[0]->text().contains(QStringLiteral("未采集")) &&
          window.m_insertProgressLabel->text() == QStringLiteral("— / —"),
          "silent device turns yellow and clears stale data while retaining last receipt time");
    check(window.findChild<QLabel *>("subtitle")->text().contains(QStringLiteral("通信超时")),
          "header exposes communication timeout");
    waitForEvents(650);
    check(window.m_logView->toPlainText().count(QStringLiteral("移动平台通信超时")) == 1,
          "a single outage produces a single timeout log");
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Fault, deviceSnapshot);
    check(window.m_deviceIndicator->styleSheet().contains("#f44336") && window.m_platformWatchdog->isActive(),
          "a fault packet after a timeout restores communication with a red indicator");
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, deviceSnapshot);
    check(window.m_deviceIndicator->styleSheet().contains("#00c853") &&
          window.m_actualPosition[0]->text().contains(QStringLiteral("1.00 mm")),
          "normal feedback restores green indicator and coordinates");
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Disconnected, {});

    QImage image(100, 100, QImage::Format_RGB32);
    image.fill(Qt::white);
    const auto pluginPaths = QCoreApplication::libraryPaths();
    const auto releaseBin = qEnvironmentVariable("SMARTFILL_PACKAGE_BIN");
    if (!releaseBin.isEmpty()) {
        QCoreApplication::setLibraryPaths({releaseBin});
        const auto jpeg = root.filePath("camera.jpg");
        check(image.save(jpeg, "JPEG") && QImage(jpeg).size() == image.size(),
              "deployed plugin reads and writes a camera JPEG");
        QCoreApplication::setLibraryPaths(pluginPaths);
    }
    bool parserRequested = false;
    QObject::connect(&window, &MainWindow::modelParsingRequested, [&] { parserRequested = true; });
    window.handleAction(QStringLiteral("模型解析"));
    check(parserRequested, "model toolbar dispatches external parser signal");
    auto live = deviceSnapshot;
    live["operationMode"] = "semi-auto";
    live["task"] = "different";
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, live);
    check(window.m_mode->currentText() == QStringLiteral("半自动模式") &&
          window.m_insertProgressLabel->text() == QStringLiteral("— / —"),
          "mode comes from device and foreign task progress is ignored");
    window.show();
    QApplication::processEvents();
    QStringList modeRequests;
    QObject::connect(&window, &MainWindow::operationModeRequested, [&](const QString &mode) {
        modeRequests.append(mode);
    });
    auto chooseWithKey = [&](int key) {
        window.m_mode->setFocus();
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(window.m_mode, &press);
    };
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Disconnected, {});
    check(window.m_mode->isVisible() && window.m_mode->isEnabled() && window.m_mode->count() == 3,
          "toolbar offers exactly three selectable modes");
    chooseWithKey(Qt::Key_Down);
    check(window.m_mode->currentData() == "auto" && modeRequests == QStringList{"auto"} &&
          window.m_deviceModeLabel->text() == QStringLiteral("未连接") &&
          window.m_deviceIndicator->styleSheet().contains("#ffca28"),
          "operator selects automatic offline without changing device health");
    chooseWithKey(Qt::Key_Down);
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, currentPacket);
    check(window.m_mode->currentData() == "semi-auto" && modeRequests == QStringList({"auto", "semi-auto"}) &&
          window.m_deviceModeLabel->text() == QStringLiteral("自动模式"),
          "device heartbeat reports actual mode without undoing the selection or repeating requests");
    window.addLog(QStringLiteral("核对模式反馈"));
    check(QJsonDocument::fromJson(readFixture(root.filePath("trial-events.jsonl")).trimmed().split('\n').last())
              .object().value("mode") == QStringLiteral("自动模式"),
          "log records confirmed mode while a different mode is selected");
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, live);
    check(window.m_deviceModeLabel->text() == QStringLiteral("半自动模式") && modeRequests.size() == 2,
          "matching device feedback confirms half automatic without sending another request");
    chooseWithKey(Qt::Key_Home);
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Disconnected, {});
    check(modeRequests == QStringList({"auto", "semi-auto", "offline"}) &&
          window.m_mode->currentData() == "offline", "operator can switch back to offline mode");
    const auto imagePath = root.filePath("sample.png");
    const auto modelPath = root.filePath("sample.igs");
    check(image.save(imagePath) && writeFixture(modelPath, "synthetic fixture"), "create isolated source assets");
    const QJsonArray points{QJsonArray{15, 15}, QJsonArray{25, 25}};
    QJsonObject parsed{{"imagePath", imagePath}, {"points", points}, {"path", points}, {"modelFile", modelPath}};
    parsed["parameters"] = QJsonObject{{"quality", QJsonObject{{"refill_shortage_threshold_mg", 10}}}};
    const bool accepted = window.acceptExternalHoleResult(parsed, &error);
    if (!accepted)
        std::fprintf(stderr, "%s | %s\n", qPrintable(error), qPrintable(window.m_feedbackLabel->text()));
    check(accepted, "accept external source and path");
    check(window.refillThresholdMg() == 10, "accept partial model parameters");
    auto *quality = static_cast<QualityPage *>(window.m_pages->widget(MainWindow::Quality));
    check(window.updateQualityInspection(report->taskId(), image, image, {9, 10, 11}) &&
          report->snapshot().value("refillHoleCount").toInt() == 1 &&
          !quality->m_original->image().isNull() && !quality->m_detected->image().isNull(),
          "quality shows both images and counts shortages strictly above the threshold");
    check(!window.updateQualityInspection("previous-task", image, image, {20, 30}) &&
          report->snapshot().value("refillHoleCount").toInt() == 1,
          "quality rejects updates from another task");
    window.handleAction(QStringLiteral("放大"));
    check(window.m_overallFooter->text().contains(QStringLiteral("候选孔位：2")) &&
          window.m_overallFooter->text().contains(QStringLiteral("125%")), "zoom keeps the preview count");
    window.handleAction(QStringLiteral("适应窗口"));
    check(window.m_overallFooter->text().contains(QStringLiteral("100%")), "fit resets preview zoom");
    auto draft = report->snapshot();
    draft["board"] = "B-TEST";
    draft["operator"] = "tester";
    check(report->restore(draft, &error), "set report metadata");

    QJsonObject latest{{"schema", "smartfill-result-v2"}, {"countUnit", "insert"},
        {"task", report->taskId()}, {"board", "B-TEST"}, {"deviceId", "TEST"},
        {"required", 10}, {"filled", 10}, {"tested", 10}, {"passed", 9},
        {"targetGrams", 100}, {"actualGrams", 102.25}, {"refillHoleCount", 2},
        {"start", "2026-11-30T10:00:00+08:00"}, {"end", "2026-11-30T10:10:00+08:00"}};
    check(report->importResults(latest, &error), "import device result with measured mass");
    auto older = latest;
    older["passed"] = 5;
    older["end"] = "2026-11-30T10:05:00+08:00";
    const QDir inbox(root.filePath("results"));
    check(QDir().mkpath(inbox.absolutePath()), "create result inbox");
    const auto taskHash = QCryptographicHash::hash(report->taskId().toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto inboxPath = inbox.filePath(QString::fromLatin1(taskHash) + ".json");
    const auto saveInbox = [&](const QJsonObject &result) {
        return writeFixture(inboxPath, QJsonDocument(result).toJson());
    };
    check(saveInbox(older) && window.autosave() && report->snapshot().value("passed").toInt() == 9,
          "older inbox snapshot cannot replace newer result");
    older["end"] = latest["end"];
    check(saveInbox(older) && window.autosave() && report->snapshot().value("passed").toInt() == 9,
          "ambiguous same-time inbox snapshot cannot replace newer result");
    latest["resultRevision"] = 1;
    check(report->importResults(latest, &error), "establish device revision");
    auto revisionTwo = latest;
    revisionTwo["resultRevision"] = 2;
    revisionTwo["passed"] = 8;
    revisionTwo["finalImages"] = QJsonArray{QStringLiteral("deferred.png")};
    check(saveInbox(revisionTwo) && window.autosave() && report->snapshot().value("passed").toInt() == 9,
          "incoming result waits for missing final photo");
    check(image.save(inbox.filePath("deferred.png")) && window.autosave() &&
          report->snapshot().value("passed").toInt() == 8,
          "same inbox bytes retry after a late attachment arrives");
    check(saveInbox(latest), "leave an older revision in the inbox");
    {
        MainWindow restarted;
        check(restarted.autosave() && restarted.m_reportDialog->snapshot().value("passed").toInt() == 8,
              "older revision remains rejected after restart");
    }
    check(QFile::remove(inboxPath), "remove isolated result fixture");

    report->setFinalImages({imagePath});
    const auto exported = root.filePath("export/project.json");
    check(window.saveProject(exported, true), "export project, model and report image");
    const auto document = QJsonDocument::fromJson(readFixture(exported)).object();
    const QDir package(QFileInfo(exported).absolutePath());
    const auto archivedImage = package.absoluteFilePath(document.value("planning").toObject().value("imagePath").toString());
    const auto archivedPhoto = package.absoluteFilePath(document.value("report").toObject().value("finalImages").toArray().at(0).toString());
    check(QFile::exists(archivedImage) && QFile::exists(archivedPhoto) &&
          QFile::exists(package.filePath("model/sample.igs")), "export contains all referenced assets");
    check(window.loadProject(exported) && report->snapshot().value("passed").toInt() == 8,
          "portable project restores result and image");
    const auto output = root.filePath("operator-export");
    if (desktopDialogs) {
    check(QDir().mkpath(output) && chooseFiles({imagePath, output}, [&]{ window.exportFiles(); }) &&
          readFixture(QDir(output).filePath("sample.png")) == readFixture(imagePath),
          "file export copies selected file through both pickers");
    check(chooseFiles({output}, [&]{ window.exportProject(); }) &&
          QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1,
          "project export publishes a staged directory");
    }
    const auto goodReport = report->snapshot();
    const auto invalid = root.filePath("invalid.json");
    check(writeFixture(invalid, "{invalid") && !window.loadProject(invalid) && report->snapshot() == goodReport,
          "invalid project keeps the open task");

    check(QFile::remove(archivedPhoto) && !window.loadProject(exported) && report->snapshot() == goodReport,
          "missing report photo blocks restore without switching tasks");
    QImage differentPhoto = image.copy();
    differentPhoto.fill(Qt::blue);
    check(differentPhoto.save(archivedPhoto, "PNG") && !window.loadProject(exported) &&
          report->snapshot() == goodReport, "replaced archived photo fails hash verification");
    auto invalidPhotos = document;
    auto invalidReport = invalidPhotos.value("report").toObject();
    invalidReport["finalImages"] = QStringLiteral("not a list");
    invalidPhotos["report"] = invalidReport;
    check(writeFixture(invalid, QJsonDocument(invalidPhotos).toJson()) &&
          !window.loadProject(invalid) && report->snapshot() == goodReport,
          "malformed photo list cannot be silently dropped");

    check(writeFixture(archivedImage, "damaged") && writeFixture(archivedPhoto, "damaged"),
          "damage isolated copies");
    report->setFinalImages({imagePath});
    check(window.saveProject(exported) && window.loadProject(exported) && QImage(archivedPhoto).size() == image.size(),
          "save repairs damaged image copies from valid sources");

    const QString firstTask = report->taskId();
    parsed["imagePath"] = archivedImage;
    parsed["modelFile"] = window.m_modelFile;
    check(window.acceptExternalHoleResult(parsed, &error) && report->taskId() == firstTask,
          "identical parser update keeps the report");
    parsed["modelFile"] = root.filePath("different.igs");
    parsed["path"] = QJsonArray{QJsonArray{25,25}, QJsonArray{15,15}};
    check(window.acceptExternalHoleResult(parsed, &error) && report->taskId() != firstTask &&
          report->snapshot().value("passed").toInt() == -1, "different model or plan starts a clean report");
    check(!report->importResults(revisionTwo, &error), "result from the previous task is rejected");

    check(window.autosave(), "save new active task");
    auto late = revisionTwo;
    late["resultRevision"] = 3;
    late["passed"] = 7;
    const QString archivePath = root.filePath("task-" + QString::fromLatin1(taskHash) + ".json");
    check(saveInbox(late) && window.autosave(), "poll an inactive task result");
    const auto archivedReport = QJsonDocument::fromJson(readFixture(archivePath)).object()["report"].toObject();
    check(archivedReport.value("passed").toInt() == 7 && report->snapshot().value("passed").toInt() == -1 &&
          QFileInfo(root.filePath(archivedReport["finalImages"].toArray().first().toString())).isFile(),
          "late result and photo update only its own archived task");
    check(saveInbox(revisionTwo) && window.autosave() &&
          QJsonDocument::fromJson(readFixture(archivePath)).object()["report"].toObject()["passed"].toInt() == 7,
          "an older late revision cannot roll back history");
    const auto autosave = window.autosavePath();
    const auto previous = readFixture(autosave);
    QThread::msleep(1250);
    check(window.autosave() && readFixture(autosave) == previous,
          "no changes means no timestamp rewrite");
    check(writeFixture(autosave, "damaged") && window.autosave(true) &&
          !QJsonDocument::fromJson(readFixture(autosave)).object().isEmpty(),
          "verified save also repairs a damaged restart pointer");

    report->setFinalImages({root.filePath("missing.png")});
    const auto unsavedTask = report->snapshot();
    window.handleAction(QStringLiteral("新建项目"));
    check(report->snapshot() == unsavedTask, "failed save blocks clearing the current task");
    parsed["modelFile"] = root.filePath("third.igs");
    check(!window.acceptExternalHoleResult(parsed, &error) && report->snapshot() == unsavedTask,
          "failed save blocks model replacement");
    QCloseEvent close;
    QCoreApplication::sendEvent(&window, &close);
    check(!close.isAccepted() && report->snapshot() == unsavedTask, "failed save blocks close");

    const auto saveOperation = [&](const QString &id, const QString &project, const QString &board,
                                   const QString &end, double grams) {
        QJsonObject operation{{"task", id}, {"board", board}, {"start", "2024-01-01T00:00:00Z"},
            {"end", end}, {"actualGrams", grams}};
        const QJsonObject archive{{"schema", "smartfill-project-v1"}, {"projectName", project},
            {"report", operation}};
        return writeFixture(root.filePath("task-" + id + ".json"), QJsonDocument(archive).toJson());
    };
    check(saveOperation("a-1", "A", "B-01", "2024-01-02T00:00:00Z", 10) &&
          saveOperation("a-2", "A", "B-01", "2024-01-03T00:00:00Z", 5) &&
          saveOperation("b-1", "B", "B-01", "2024-01-04T00:00:00Z", -1) &&
          saveOperation("a-3", "A", "B-02", "2024-02-01T00:00:00Z", 1),
          "write isolated report history");
    auto *data = static_cast<DataCenterPage *>(window.m_pages->widget(MainWindow::DataCenter));
    data->m_reportStart->setDateTime(QDateTime::fromString("2024-01-01T00:00:00Z", Qt::ISODate));
    data->m_reportEnd->setDateTime(QDateTime::fromString("2024-01-31T23:59:59Z", Qt::ISODate));
    const auto originalPointer = readFixture(autosave);
    auto stalePointer = QJsonDocument::fromJson(readFixture(root.filePath("task-a-1.json"))).object();
    auto staleReport = stalePointer.value("report").toObject();
    staleReport["board"] = "OLD-BOARD";
    staleReport["actualGrams"] = 999;
    stalePointer["report"] = staleReport;
    check(writeFixture(autosave, QJsonDocument(stalePointer).toJson()), "seed a stale restart pointer");
    data->queryOperationReports();
    const auto *operations = data->m_reportTable->model();
    const auto a1 = operations->match(operations->index(0, 3), Qt::DisplayRole, "a-1", 1, Qt::MatchExactly);
    check(a1.size() == 1 && a1.first().sibling(a1.first().row(), 2).data() == "B-01" &&
          a1.first().sibling(a1.first().row(), 4).data() == "10.00",
          "archive supplies both board and weight despite a stale restart pointer");
    check(writeFixture(autosave, originalPointer), "restore isolated restart pointer");
    check(data->m_reportTable->model()->rowCount() == 3 &&
          data->m_reportTotals->text().contains(QStringLiteral("2 块")) &&
          data->m_reportTotals->text().contains(QStringLiteral("15.00 克")) &&
          data->m_reportTotals->text().contains(QStringLiteral("1 条作业未采集重量")),
          "history filters by time and distinguishes missing weight");
    data->m_projectFilter->setCurrentIndex(data->m_projectFilter->findData(QStringLiteral("A")));
    data->queryOperationReports();
    check(data->m_reportTable->model()->rowCount() == 2 &&
          data->m_reportTotals->text().contains(QStringLiteral("1 块")),
          "project filter deduplicates repeated work on the same board");
    data->m_projectFilter->addItem("archived-project", "archived-project");
    data->m_projectFilter->setCurrentIndex(data->m_projectFilter->count() - 1);
    data->queryOperationReports();
    check(data->m_projectFilter->currentData() == "archived-project" && operations->rowCount() == 0,
          "refresh preserves the selected project when its last archive disappears");
    const QString logPath = root.filePath("trial-events.jsonl");
    const QByteArray row = QJsonDocument(QJsonObject{{"time", "10:20"}, {"mode", "offline"},
        {"level", "INFO"}, {"message", QStringLiteral("移动平台, \"01\"")}}).toJson(QJsonDocument::Compact) + '\n';
    check(writeFixture(logPath, row.repeated(20000)), "prepare 20000 operation records");
    data->reloadRecords();
    const auto csv = root.filePath("records.csv");
    check(data->m_table->model()->rowCount() == 20000, "load all 20000 operation records");
    if (desktopDialogs) check(chooseFiles({csv}, [&]{ data->exportSummary(); }) &&
          readFixture(csv).count("\"\"01\"\"") == 20000, "log view and CSV retain all 20000 quoted records");
    int value = 123;
    QTimer::singleShot(430, [] {
        if (auto *progress = qobject_cast<QProgressDialog *>(QApplication::activeModalWidget()))
            if (auto *button = progress->findChild<QPushButton *>()) button->click();
    });
    check(!readInBackground(&window, QStringLiteral("取消测试"), [](const std::atomic_bool &cancelled) {
        for (int i = 0; i < 200 && !cancelled.load(); ++i) QThread::msleep(10);
        return 42;
    }, &value) && value == 123, "cancel long background read without publishing partial data");
    report->setFinalImages({});
    window.show();
    window.handleAction(QStringLiteral("数据中心"));
    QApplication::processEvents();
    data->m_reportStart->setDateTime(QDateTime(QDate(2020, 1, 1), QTime(0,0)));
    data->m_reportEnd->setDateTime(QDateTime(QDate(2099, 1, 1), QTime(0,0)));
    data->m_projectFilter->setCurrentIndex(0);
    data->queryOperationReports();
    QPushButton *selectedPdf = nullptr;
    for (auto *button : data->findChildren<QPushButton *>())
        if (button->text() == QStringLiteral("导出所选报告 PDF")) selectedPdf = button;
    check(selectedPdf && !selectedPdf->isEnabled(), "selected report requires a selected row");
    const auto *reports = data->m_reportTable->model();
    const auto oldRows = reports->match(reports->index(0, 3), Qt::DisplayRole, firstTask, 1, Qt::MatchExactly);
    check(oldRows.size() == 1, "historical task available in the filtered operation reports");
    data->m_reportTable->selectRow(oldRows.first().row());
    check(selectedPdf->isEnabled(), "selecting a report enables its export");
    const auto activeDraft = report->snapshot();
    const auto savedHistory = readFixture(archivePath);
    const auto historyPdf = root.filePath("selected-history.pdf");
    bool verifiedPreview = false;
    QTimer inspectPreview;
    QObject::connect(&inspectPreview, &QTimer::timeout, [&] {
        auto *preview = dynamic_cast<FillReportDialog *>(QApplication::activeModalWidget());
        if (!preview) return;
        inspectPreview.stop();
        const auto content = preview->data();
        verifiedPreview = preview != report && content.task == firstTask && content.board == "B-TEST" &&
                          content.passed == 7 && content.finalImages.size() == 1 &&
                          QFileInfo(content.finalImages.first()).isFile() && preview->m_board->isReadOnly() &&
                          preview->windowTitle().contains("B-TEST");
        if (desktopDialogs && verifiedPreview) {
            preview->m_operator->setText("history export");
            for (auto *button : preview->findChildren<QPushButton *>()) {
                if (button->text() == QStringLiteral("导出 PDF"))
                    verifiedPreview = chooseFiles({historyPdf}, [button] { button->click(); });
            }
        }
        preview->reject();
    });
    inspectPreview.start(50);
    selectedPdf->click();
    inspectPreview.stop();
    check(verifiedPreview && (!desktopDialogs || readFixture(historyPdf).startsWith("%PDF-")),
          "selected row exports a PDF with the archived board, result and resolved photo");
    check(report->snapshot() == activeDraft && readFixture(archivePath) == savedHistory,
          "exporting history preserves both the active draft and archived report");
    auto replaced = QJsonDocument::fromJson(savedHistory).object();
    auto changedReport = replaced.value("report").toObject();
    changedReport["board"] = "DIFFERENT";
    replaced["report"] = changedReport;
    check(writeFixture(archivePath, QJsonDocument(replaced).toJson()), "replace selection fixture");
    selectedPdf->click();
    check(window.m_feedbackLabel->text().contains(QStringLiteral("记录已变更")) && report->snapshot() == activeDraft,
          "changed archive identity cannot export the wrong board");
    check(writeFixture(archivePath, savedHistory), "restore archived fixture");
    data->queryOperationReports();
    check(!selectedPdf->isEnabled(), "refresh clears a stale export selection");
    QPushButton *taskButton = nullptr;
    for (auto *button : window.findChildren<QPushButton *>())
        if (button->text() == QStringLiteral("任务管理") && button->property("role") == "toolbar") taskButton = button;
    check(taskButton && data->m_dataTabs->count() == 2 &&
          data->m_dataTabs->tabText(0) == QStringLiteral("作业报告") &&
          data->m_dataTabs->tabText(1) == QStringLiteral("操作记录"), "data center has only report and log tabs");
    taskButton->click();
    QApplication::processEvents();
    auto *tasks = static_cast<TaskManagementPage *>(window.m_pages->widget(MainWindow::TaskManagement));
    check(window.m_pages->currentWidget() == tasks && !data->isVisible() &&
          !data->isAncestorOf(tasks) && tasks->m_tasks->model()->rowCount() >= 2,
          "toolbar opens independent task manager with active and archived tasks");
    const auto *model = tasks->m_tasks->model();
    const auto hits = model->match(model->index(0,0), Qt::DisplayRole, firstTask, 1, Qt::MatchExactly);
    check(hits.size() == 1, "find archived task by task ID");
    QPushButton *resume = nullptr;
    for (auto *button : tasks->findChildren<QPushButton *>())
        if (button->text() == QStringLiteral("恢复所选任务")) resume = button;
    check(resume, "find task resume action");
    tasks->m_tasks->selectRow(hits.first().row());
    tasks->m_tasks->clearSelection();
    resume->click();
    check(report->snapshot() == activeDraft && window.m_feedbackLabel->text().contains(QStringLiteral("请先选择")),
          "cleared selection cannot restore the focused task");
    tasks->m_tasks->selectRow(hits.first().row());
    check(writeFixture(archivePath, QJsonDocument(replaced).toJson()), "replace selected task archive");
    resume->click();
    check(report->snapshot() == activeDraft && window.m_feedbackLabel->text().contains(QStringLiteral("记录已变更")),
          "stale selection cannot restore a different board");
    check(writeFixture(archivePath, savedHistory), "restore selected task archive");
    currentPacket["task"] = report->taskId();
    window.updatePlatformFeedback(MainWindow::DeviceHealth::Normal, currentPacket);
    resume->click();
    check(report->taskId() == firstTask && report->snapshot().value("passed").toInt() == 7,
          "task manager restores late result through the operator button");
    check(window.m_targetPosition[0]->text().contains(QStringLiteral("未采集")) &&
          window.m_insertProgressLabel->text() == QStringLiteral("— / —") &&
          window.m_actualPosition[0]->text().contains(QStringLiteral("1.00 mm")),
          "task switch clears the previous target and retains measured position");
    window.handleAction(QStringLiteral("任务管理"));
    for (auto *button : tasks->findChildren<QPushButton *>())
        if (button->text() == QStringLiteral("新建任务")) button->click();
    check(report->taskId() != firstTask && report->snapshot().value("passed").toInt() == -1,
          "new task starts an independent saved report");
    const QByteArray oldDirectory = qgetenv("SMARTFILL_DATA_DIR");
    QTemporaryDir recovery;
    qputenv("SMARTFILL_DATA_DIR", QDir::toNativeSeparators(recovery.path()).toLocal8Bit());
    resolveSmartFillDataDirectory(true);
    {
        const QString pointer = recovery.filePath("current-project.json");
        check(writeFixture(pointer, "unreadable draft"), "seed damaged startup pointer");
        MainWindow recovering;
#ifdef Q_OS_WIN
        HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(pointer.utf16()), GENERIC_READ,
                                  FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(lock != INVALID_HANDLE_VALUE && !recovering.autosave() &&
              readFixture(pointer) == "unreadable draft", "failed backup prevents overwriting original draft");
        CloseHandle(lock);
#endif
        check(recovering.autosave(), "autosave retries once backup is possible");
        const auto copies = QDir(recovery.path()).entryList({"*.recovery-*"}, QDir::Files);
        check(copies.size() == 1 && readFixture(recovery.filePath(copies.first())) == "unreadable draft",
              "recovery copy preserves the exact original bytes");
    }
    {
        const auto pointer = recovery.filePath("current-project.json");
        auto newer = QJsonDocument::fromJson(readFixture(pointer)).object();
        auto updated = newer.value("report").toObject();
        const auto task = updated.value("task").toString();
        updated["operator"] = "latest archived operator";
        newer["report"] = updated;
        const auto key = QCryptographicHash::hash(task.toUtf8(), QCryptographicHash::Sha256).toHex();
        const auto archive = recovery.filePath("task-" + QString::fromLatin1(key) + ".json");
        check(writeFixture(archive, QJsonDocument(newer).toJson()), "simulate interrupted two-file autosave");
        MainWindow restarting;
        check(restarting.m_reportDialog->taskId() == task &&
              restarting.m_reportDialog->snapshot().value("operator") == "latest archived operator" &&
              restarting.autosave() &&
              QJsonDocument::fromJson(readFixture(pointer)).object().value("report").toObject().value("operator") ==
                  "latest archived operator",
              "restart recovers committed archive and repairs the stale pointer");
        updated["filled"] = "broken";
        newer["report"] = updated;
        const auto invalidArchive = QJsonDocument(newer).toJson();
        check(writeFixture(archive, invalidArchive) && restarting.loadProject(pointer) &&
              restarting.m_reportDialog->snapshot().value("operator") == "latest archived operator",
              "valid restart pointer recovers the task when its archive fails validation");
        const auto backups = QDir(recovery.path()).entryList({"task-*.json.recovery-*"}, QDir::Files);
        check(backups.size() == 1 && readFixture(recovery.filePath(backups.first())) == invalidArchive,
              "fallback preserves original invalid archive bytes");
    }
    qputenv("SMARTFILL_DATA_DIR", oldDirectory);
    resolveSmartFillDataDirectory(true);
    return 0;
}
