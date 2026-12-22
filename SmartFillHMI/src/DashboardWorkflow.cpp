#include "MainWindow.h"
#include "TcpDataClient.h"
#include "FillSimulationClient.h"
#include "BackgroundRead.h"
#include "BoardCanvas.h"
#include "FillReport.h"
#include "WorkflowPages.h"

#include <utility>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineF>
#include <QMessageBox>
#include <QMetaMethod>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>

namespace {
constexpr qint64 maxFrameBytes = 32*1024*1024;
constexpr qint64 maxFramePixels = 25000000;

QPointF pixel(const QJsonValue &value)
{
    const auto xy = value.toArray();
    return QPointF(xy.at(0).toDouble(), xy.at(1).toDouble());
}

int nearest(const QVector<QPointF> &points, QPointF position, double tolerance)
{
    int best = -1;
    for (int i = 0; i < points.size(); ++i) {
        const auto distance = QLineF(position,points[i]).length();
        if (distance <= tolerance) {
            best = i;
            tolerance = distance;
        }
    }
    return best;
}

QImage decodeFrame(const QByteArray &bytes)
{
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto size = reader.size();
    const auto format = reader.format();
    if (!size.isValid() || qint64(size.width())*size.height()>maxFramePixels ||
        (format!="jpeg" && format!="png")) return {};
    reader.setAutoTransform(true);
    return reader.read();
}
}

void MainWindow::syncCameraButtons()
{
    m_openCamera->setEnabled(!m_cameraOpen && !m_recognizing);
    m_takePhoto->setEnabled(m_cameraOpen && !m_frame.isNull() && !m_recognizing);
    m_closeCamera->setEnabled(m_cameraOpen);
    m_recognize->setEnabled(!m_cameraOpen && m_capturePending && !m_recognizing);
}

void MainWindow::openCamera()
{
    if (m_cameraOpen || m_recognizing) return;
    const bool adapter = isSignalConnected(QMetaMethod::fromSignal(&MainWindow::platformCameraRequested));
    if (!adapter) {
        auto address = qEnvironmentVariable("SMARTFILL_CAMERA_URL");
        if (address.isEmpty()) {
            QSettings settings;
            bool ok = false;
            address = QInputDialog::getText(this, QStringLiteral("打开移动平台相机"),
                QStringLiteral("平台相机单帧图像地址（HTTP / HTTPS）"), QLineEdit::Normal,
                settings.value("camera/snapshotUrl").toString(), &ok);
            if (!ok) return;
        }
        m_cameraUrl = QUrl(address.trimmed(), QUrl::StrictMode);
        if (!m_cameraUrl.isValid() || m_cameraUrl.host().isEmpty() ||
            (m_cameraUrl.scheme()!="http" && m_cameraUrl.scheme()!="https")) {
            showFeedback(QStringLiteral("请输入有效的移动平台相机地址"), true);
            return;
        }
    }
    ++m_cameraSession;
    m_cameraOpen = true;
    m_frozen = false;
    m_frame = {};
    m_cameraCanvas->setImageData({});
    m_cameraCanvas->setPlaceholderText(QStringLiteral("等待移动平台相机首帧"));
    syncCameraButtons();
    if (adapter) emit platformCameraRequested(true,m_cameraSession);
    else requestNetworkFrame(m_cameraSession);
}

void MainWindow::requestNetworkFrame(quint64 session)
{
    if (!m_cameraOpen || m_cameraSession!=session) return;
    if (!m_cameraNetwork) m_cameraNetwork = new QNetworkAccessManager(this);
    QNetworkRequest request(m_cameraUrl);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    auto *reply = m_cameraNetwork->get(request);
    m_frameReply = reply;
    reply->setReadBufferSize(maxFrameBytes+1);
    connect(reply,&QIODevice::readyRead,reply,[reply] {
        if (reply->bytesAvailable()>maxFrameBytes) reply->abort();
    });
    QTimer::singleShot(5000,reply,[reply] { if (!reply->isFinished()) reply->abort(); });
    connect(reply,&QNetworkReply::finished,this,[this,session,reply] {
        reply->deleteLater();
        if (!m_cameraOpen || m_cameraSession!=session) return;
        if (reply->error()!=QNetworkReply::NoError || reply->bytesAvailable()>maxFrameBytes) {
            cameraFailed(session, QStringLiteral("无法读取平台相机，请检查地址和连接"));
            return;
        }
        const auto bytes = reply->readAll();
        auto *watcher = new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,session,watcher] {
            const auto image = watcher->result();
            watcher->deleteLater();
            if (!m_cameraOpen || m_cameraSession!=session) return;
            if (image.isNull()) {
                cameraFailed(session, QStringLiteral("相机没有返回有效的 JPEG 或 PNG 单帧图像"));
                return;
            }
            if (m_frame.isNull() && qEnvironmentVariableIsEmpty("SMARTFILL_CAMERA_URL") &&
                m_cameraUrl.userInfo().isEmpty() && !m_cameraUrl.hasQuery())
                QSettings().setValue("camera/snapshotUrl",m_cameraUrl.toString());
            updateCameraFrame(session,image);
            QTimer::singleShot(100,this,[this,session] { requestNetworkFrame(session); });
        });
        watcher->setFuture(QtConcurrent::run([bytes] { return decodeFrame(bytes); }));
    });
}

void MainWindow::updateCameraFrame(quint64 session, const QImage &frame)
{
    if (!m_cameraOpen || m_cameraSession!=session || frame.isNull() ||
        qint64(frame.width())*frame.height()>maxFramePixels) return;
    m_frame = frame;
    if (!m_frozen) m_cameraCanvas->setFrame(frame);
    syncCameraButtons();
}

void MainWindow::cameraFailed(quint64 session, const QString &reason)
{
    if (!m_cameraOpen || m_cameraSession!=session) return;
    closeCamera();
    showFeedback(reason,true);
    addLog(reason,QStringLiteral("WARN"));
}

void MainWindow::closeCamera()
{
    if (!m_cameraOpen) return;
    const auto session = m_cameraSession;
    m_cameraOpen = false;
    ++m_cameraSession;
    if (m_frameReply && !m_frameReply->isFinished()) m_frameReply->abort();
    emit platformCameraRequested(false,session);
    m_frame = {};
    const auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    m_cameraCanvas->setImageData(m_capture.isNull() ? planning->previewImage() : m_capture);
    m_cameraCanvas->setPlaceholderText(QStringLiteral("等待移动平台相机画面"));
    syncCameraButtons();
}

void MainWindow::resetCamera()
{
    closeCamera();
    ++m_captureRevision;
    m_capture = {};
    m_capturePending = false;
    m_overallCanvas->setPlaceholderText(QStringLiteral("等待抓拍识别或打开已有项目"));
    syncCameraButtons();
}

void MainWindow::captureFrame()
{
    if (!m_cameraOpen || m_frame.isNull() || m_recognizing) return;
    if (taskInProgress()) {
        showFeedback(QStringLiteral("请在当前作业结束后抓拍新的规划图像"),true);
        return;
    }
    ++m_captureRevision;
    m_capture = m_frame.copy();
    m_frozen = true;
    m_capturePending = true;
    finishRouteEdit(false);
    m_cameraCanvas->setImageData(m_capture);
    if(m_camPlan.isEmpty())m_overallCanvas->resetBoard();
    m_overallCanvas->setPlaceholderText(QStringLiteral("等待识别本次抓拍"));
    refreshPreviewFooter();
    showFeedback(QStringLiteral("已抓拍，关闭相机后可识别蜂窝"));
}

void MainWindow::recognizeCapture()
{
    if (m_cameraOpen || m_recognizing || !m_capturePending || taskInProgress() || m_restoring) return;
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    const auto settings = planning->snapshot();
    const auto image = m_capture;
    const auto revision = m_captureRevision;
    m_recognizing = true;
    syncCameraButtons();
    auto control = std::make_shared<RecognitionControl>();
    struct Output { RecognitionResult result; QByteArray png; };
    auto *watcher = new QFutureWatcher<Output>(this);
    auto *progress = new QProgressDialog(QStringLiteral("正在识别蜂窝孔…"),QStringLiteral("取消"),0,100,this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(300);
    progress->setAutoClose(false);
    auto *timer = new QTimer(progress);
    connect(timer,&QTimer::timeout,progress,[progress,control] {
        if (!control->cancel) progress->setValue(qMin(99,control->progress.load()));
    });
    timer->start(80);
    connect(progress,&QProgressDialog::canceled,this,[control] { control->cancel = true; });
    connect(this,&QObject::destroyed,watcher,[control] { control->cancel = true; });
    connect(watcher,&QFutureWatcher<Output>::finished,this,[=] {
        timer->stop();
        progress->hide();
        progress->deleteLater();
        const auto out = watcher->result();
        watcher->deleteLater();
        m_recognizing = false;
        if (!control->cancel && revision==m_captureRevision) {
            if (out.result.error.isEmpty() && !taskInProgress()) {
                m_camPlan=CamPlan();
                planning->setCapture(image,out.result,out.png);
                m_capturePending = false;
                refreshHolePreview();
                if (autosave()) showFeedback(QStringLiteral("已识别 %1 个候选蜂窝孔").arg(out.result.points.size()));
            } else {
                showFeedback(out.result.error.isEmpty() ? QStringLiteral("任务进行中，识别结果未应用") : out.result.error,true);
            }
        }
        syncCameraButtons();
    });
    watcher->setFuture(QtConcurrent::run([=] {
        Output out;
        out.result = BoardCanvas::analyze(image,settings.value("threshold").toInt(),settings.value("minArea").toInt(),
                                         settings.value("maxArea").toInt(),control);
        if (out.result.error.isEmpty() && !control->cancel) {
            QBuffer buffer(&out.png);
            if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer,"PNG"))
                out.result.error = QStringLiteral("抓拍图像编码失败");
        }
        return out;
    }));
}

void MainWindow::startRouteEdit(bool modify)
{
    if (m_capturePending || m_overallCanvas->image().isNull() || taskInProgress() || m_restoring) {
        showFeedback(QStringLiteral("请在任务停止且有识别图像时编辑路径"),true);
        return;
    }
    const bool primary = m_routeLevel->currentIndex()==0;
    const auto plan = static_cast<PathPlanningPage *>(m_pages->widget(Planning))->snapshot();
    m_draftRoute.clear();
    if (modify) {
        for (const auto &entry : plan.value(primary ? "primaryPath" : "path").toArray())
            m_draftRoute.append(pixel(entry));
        if (m_draftRoute.isEmpty()) {
            showFeedback(QStringLiteral("当前路径为空，请先手动规划"),true);
            return;
        }
    }
    m_swapIndex = -1;
    m_modifyRoute = modify;
    m_editRoute = true;
    m_layers[primary ? BoardCanvas::Primary : BoardCanvas::Secondary]->setChecked(true);
    m_routeActions->hide();
    m_editActions->show();
    updateRouteDraft();
}

void MainWindow::routeClick(QPointF position, Qt::MouseButton button)
{
    if (m_recognizing || m_capturePending || m_restoring || taskInProgress()) return;
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    const auto snapshot = planning->snapshot();
    auto inserts = snapshot.value("inserts").toArray();
    QVector<QPointF> anchors;
    for (const auto &entry : inserts) anchors.append(pixel(entry.toObject().value("point")));
    const double tolerance = 12/m_overallCanvas->displayScale();
    const int insert = nearest(anchors,position,tolerance);
    if (button==Qt::RightButton && !m_editRoute) {
        const auto previous = insert<0 ? QString() : inserts.at(insert).toObject().value("id").toString();
        const auto revision = m_captureRevision;
        bool ok = false;
        const auto id = QInputDialog::getText(this,QStringLiteral("埋件编号"),QStringLiteral("请输入编号，留空可移除"),
                                              QLineEdit::Normal,previous,&ok).trimmed();
        if (!ok || id==previous || revision!=m_captureRevision || planning->snapshot()!=snapshot || taskInProgress()) return;
        if (id.size()>80 || (insert<0 && inserts.size()>=2000)) {
            showFeedback(QStringLiteral("埋件编号或数量超限"),true);
            return;
        }
        for (const auto &entry : inserts) {
            if (entry.toObject().value("id").toString()==id) {
                showFeedback(QStringLiteral("此埋件编号已使用"),true);
                return;
            }
        }
        if (insert>=0) {
            position=anchors[insert];
            inserts.removeAt(insert);
        }
        if (!id.isEmpty()) inserts.append(QJsonObject{{"id",id},{"point",QJsonArray{position.x(),position.y()}}});
        planning->setInserts(inserts);
        m_layers[BoardCanvas::InsertNumbers]->setChecked(true);
        refreshHolePreview();
        autosave();
        return;
    }
    if (!m_editRoute || button!=Qt::LeftButton) return;
    const bool primary = m_routeLevel->currentIndex()==0;
    if (m_modifyRoute) {
        const int node = nearest(m_draftRoute,position,tolerance);
        if (node>=0) {
            if (m_swapIndex<0) m_swapIndex=node;
            else {
                std::swap(m_draftRoute[m_swapIndex], m_draftRoute[node]);
                m_swapIndex=-1;
            }
            updateRouteDraft();
        }
        return;
    }
    const auto holes = m_overallCanvas->points();
    const int hole = nearest(holes,position,tolerance);
    if (!primary && hole<0) return;
    if (primary && insert>=0) position=anchors[insert];
    else if (hole>=0) position=holes[hole];
    if (m_draftRoute.contains(position) || m_draftRoute.size()>=2000) return;
    m_draftRoute.append(position);
    updateRouteDraft();
}

void MainWindow::updateRouteDraft()
{
    m_overallCanvas->setDraft(m_draftRoute,m_swapIndex);
    const auto hint = m_modifyRoute ?
        (m_swapIndex<0 ? QStringLiteral("依次点选两个节点交换顺序") : QStringLiteral("点选要交换的第二个节点")) :
        (m_routeLevel->currentIndex()==0 ? QStringLiteral("依次点选一级路径经过的位置")
                                         : QStringLiteral("按作业顺序点选全部蜂窝孔"));
    m_overallFooter->setText(QStringLiteral("%1  ·  %2 个节点").arg(hint).arg(m_draftRoute.size()));
}

void MainWindow::finishRouteEdit(bool save)
{
    if (save && m_editRoute) {
        const bool primary = m_routeLevel->currentIndex()==0;
        if (taskInProgress()) {
            showFeedback(QStringLiteral("请在任务停止后保存路径"),true);
            return;
        }
        if ((primary && m_draftRoute.size()<2) || (!primary && m_draftRoute.size()!=m_overallCanvas->points().size())) {
            showFeedback(primary ? QStringLiteral("一级路径至少需要两个节点")
                                 : QStringLiteral("请为每个蜂窝孔指定一次顺序"),true);
            return;
        }
        auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
        planning->setRoute(primary,m_draftRoute);
        refreshHolePreview();
        if (autosave()) showFeedback(QStringLiteral("已保存当前任务的路径"));
        return;
    }
    m_editRoute = false;
    m_swapIndex = -1;
    m_draftRoute.clear();
    m_overallCanvas->endDraft();
    m_editActions->hide();
    m_routeActions->show();
    refreshPreviewFooter();
}

void MainWindow::startTask()
{
    if(!m_camPlan.isEmpty() || (m_tcpClient && m_tcpClient->connected()) || (m_simClient && m_simClient->connected())){startCamTask();return;}
    const auto task = m_reportDialog->taskId();
    QMessageBox confirm(QMessageBox::Question,QStringLiteral("启动任务"),
                        QStringLiteral("是否完成蜂窝板固定夹紧"),QMessageBox::NoButton,this);
    auto *yes = confirm.addButton(QStringLiteral("已夹紧，启动任务"),QMessageBox::AcceptRole);
    auto *cancel = confirm.addButton(QStringLiteral("取消"),QMessageBox::RejectRole);
    confirm.setDefaultButton(cancel);
    confirm.setEscapeButton(cancel);
    confirm.exec();
    if (confirm.clickedButton()==yes && task==m_reportDialog->taskId()) sendTaskCommand("start");
}

bool MainWindow::taskInProgress() const
{
    return (m_tcpClient && m_tcpClient->active()) || (m_simClient && m_simClient->active()) || m_taskState=="running" || m_taskState=="paused" || m_taskState=="unknown" ||
           !m_pendingCommand.isEmpty();
}

bool MainWindow::canSwitchTask()
{
    if (!taskInProgress() && !m_recognizing && !m_editRoute && !m_restoring && !m_parseImporting)
        return true;
    showFeedback(QStringLiteral("请先结束当前作业，或等待数据处理和编辑完成"),true);
    return false;
}

void MainWindow::syncTaskButtons()
{
    if(m_simClient && (m_simClient->connected() || m_simClient->active())){
        m_pauseButton->setText(m_simClient->state()=="paused"?QStringLiteral("恢复任务"):QStringLiteral("暂停任务"));
        m_pauseButton->setEnabled(m_simClient->active() && m_simClient->state()!="stopping");return;
    }
    if(m_tcpClient && (m_tcpClient->connected() || m_tcpClient->active())){
        m_pauseButton->setText(m_tcpClient->state()=="paused"?QStringLiteral("恢复发送"):QStringLiteral("暂停发送"));
        m_pauseButton->setEnabled(m_tcpClient->active());return;
    }
    m_pauseButton->setText(m_taskState=="paused" ? QStringLiteral("恢复任务") : QStringLiteral("暂停任务"));
    m_pauseButton->setEnabled(m_health==DeviceHealth::Normal && m_pendingCommand.isEmpty() &&
                              (m_taskState=="paused" || m_taskState=="running"));
}

void MainWindow::pauseTask()
{
    if(m_simClient && m_simClient->active()){if(m_simClient->state()=="paused")m_simClient->resume();else m_simClient->pause();return;}
    if(m_tcpClient && m_tcpClient->active()){if(m_tcpClient->state()=="paused")m_tcpClient->resume();else m_tcpClient->pause();return;}
    sendTaskCommand(m_taskState=="paused" ? "resume" : "pause");
}

void MainWindow::stopTask()
{
    if(m_simClient && m_simClient->connected()){m_simClient->stop();return;}
    if(m_tcpClient && m_tcpClient->connected()){m_tcpClient->stop();return;}
    sendTaskCommand("stop");
}

void MainWindow::sendTaskCommand(const QString &command)
{
    if((m_simClient && m_simClient->connected()) || (m_tcpClient && m_tcpClient->connected())){
        showFeedback(QStringLiteral("TCP联调模式仅支持规划任务的启动、暂停和停止"),true);return;
    }
    if (m_health!=DeviceHealth::Normal ||
        !isSignalConnected(QMetaMethod::fromSignal(&MainWindow::taskCommandRequested))) {
        const auto message = QStringLiteral("移动平台控制接口未就绪，指令未发送");
        showFeedback(message,true);
        addLog(message,QStringLiteral("WARN"));
        return;
    }
    if (command!="stop") {
        const bool idle = m_taskState=="idle" || m_taskState=="stopped" || m_taskState=="completed";
        const bool allowed = command=="pause" ? m_taskState=="running" :
                             command=="resume" ? m_taskState=="paused" : idle;
        if (!allowed || !m_pendingCommand.isEmpty() || m_editRoute || m_recognizing || m_capturePending || m_restoring) {
            showFeedback(QStringLiteral("请确认当前任务状态并完成图像或路径操作"),true);
            return;
        }
    } else if (m_pendingCommand=="stop") {
        return;
    }
    if (!m_commandTimer) {
        m_commandTimer = new QTimer(this);
        m_commandTimer->setSingleShot(true);
        connect(m_commandTimer,&QTimer::timeout,this,[this] {
            if (m_pendingCommand.isEmpty()) return;
            m_pendingCommand.clear();
            m_taskState = QStringLiteral("unknown");
            syncTaskButtons();
            showFeedback(QStringLiteral("设备尚未确认指令，请核对移动平台状态"),true);
        });
    }
    m_pendingCommand = command;
    m_commandTimer->start(5000);
    syncTaskButtons();
    showFeedback(QStringLiteral("指令已提交，等待移动平台反馈"));
    addLog(QStringLiteral("提交任务指令 %1 · %2").arg(command,m_reportDialog->taskId()));
    emit taskCommandRequested(m_reportDialog->taskId(),command);
}
