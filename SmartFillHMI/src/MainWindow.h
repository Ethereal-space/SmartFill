#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QJsonObject>
#include <QDirIterator>
#include <memory>
#include <QVector>
#include <QImage>
#include <QUrl>
#include <QPointer>
#include "CamPlan.h"
class TcpDataClient;
class FillSimulationClient;
class QDialog;

class BoardCanvas;
class QCheckBox;
class QNetworkAccessManager;
class QNetworkReply;
class FillReportDialog;
class QSystemTrayIcon;
class QCloseEvent;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTimer;
class QWidget;

// Association state between the current project and the external model parser.
struct ModelParseState
{
    QString status = QStringLiteral("none");
    QString requestedAt;
    QString completedAt;
    int pointCount = 0;
    QString message;
    bool pending() const { return status == QStringLiteral("requested"); }
    QString text() const;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    void showPage(int index);
    void addStartupWarning(const QString &text);
    bool importCamPlanningFile(const QString &path, QString *error=nullptr);
    // Call on the GUI thread with imagePath, points and path in image pixels.
    bool acceptExternalHoleResult(const QJsonObject &result, QString *error = nullptr);
    double refillThresholdMg() const;
    // One measured shortage in milligrams per inspected hole.
    bool updateQualityInspection(const QString &taskId, const QImage &original,
                                 const QImage &detected, const QVector<double> &shortagesMg);
    enum class DeviceHealth { Disconnected, Normal, Fault };
    // Apply a device snapshot on the GUI thread. Positions are XYZ in millimeters.
    // Job progress uses completedInserts, totalInserts and currentInsertId.
    // Optional task identifies the progress owner. operationMode is offline, auto or semi-auto.
    // Optional positive feedbackIntervalMs sets the expected period until explicit disconnect.
    void updatePlatformFeedback(DeviceHealth health, const QJsonObject &feedback);

    // Camera adapters post frames and errors to the GUI thread for the active session.
    void updateCameraFrame(quint64 session, const QImage &frame);
    void cameraFailed(quint64 session, const QString &reason);
signals:
    void platformCameraRequested(bool open, quint64 session);
    // The real adapter validates calibration and device interlocks before motion.
    void taskCommandRequested(const QString &task, const QString &command);
    // Connect the external model parser's UI adapter to this entry point.
    void modelParsingRequested();
    // Operator selection only. The adapter confirms the actual mode via updatePlatformFeedback.
    void operationModeRequested(const QString &mode);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void receiveArchivedResult(const QString &inbox, const QString &activeName);
    std::unique_ptr<QDirIterator> m_inboxIterator;
    bool m_recoveryPending = false;
    void handleAction(const QString &action);
    void chooseCamPlanningFile();
    void showCamCoordinates();
    void setupTcpIntegration();
    void showTcpIntegration();
    void refreshTcpState();
    bool startCamTask();
    CamPlan m_camPlan;
    TcpDataClient *m_tcpClient=nullptr;
    FillSimulationClient *m_simClient=nullptr;
    QDialog *m_tcpDialog=nullptr;
    QLabel *m_tcpSummary=nullptr;
    bool m_simMode=true,m_tcpEngaged=false;
    int m_tcpInterval=1000;
    double m_tcpSpeed=50,m_tcpAccel=100;
    quint16 m_fillOpening=500;
    void openCamera();
    void closeCamera();
    void captureFrame();
    void recognizeCapture();
    void syncCameraButtons();
    void resetCamera();
    void requestNetworkFrame(quint64 session);
    void startRouteEdit(bool modify);
    void routeClick(QPointF pixel, Qt::MouseButton button);
    void updateRouteDraft();
    void finishRouteEdit(bool save);
    bool taskInProgress() const;
    bool canSwitchTask();
    void syncTaskButtons();
    void sendTaskCommand(const QString &command);
    void startTask();
    void pauseTask();
    void stopTask();
    bool applyHoleResult(const QJsonObject &result, QString *error, bool restartTask);
    enum Page { Dashboard, Planning, Parameters, Quality, DataCenter, Projects, StatusMonitor, TaskManagement };
    void refreshHolePreview();
    void refreshPreviewFooter();
    QWidget *createHeader();
    QWidget *createQuickToolbar();
    QWidget *createDashboardPage();
    QWidget *createCameraPreview();
    QWidget *createVisionColumn();
    QWidget *createWorkInfoColumn();
    QWidget *createStatusMonitorPage();
    QWidget *createLogPanel();
    QPushButton *createButton(const QString &text, const QString &role = QString());
    void addLog(const QString &message, const QString &level = QStringLiteral("INFO"));
    void showFeedback(const QString &message, bool warning = false);
    void setFeedback(const QString &text, bool warning);
    void exportReport();
    void exportSelectedReport(const QString &path, const QString &task, const QString &board);
    bool saveProject(const QString &path, bool exporting = false, bool verifyAssets = false);
    bool loadProject(const QString &path, const QString &selectedTask = {}, const QString &selectedBoard = {});
    bool applySavedProject(const QJsonObject &project, const QString &path, QString &error, bool &cancelled);
    void exportProject();
    void exportFiles();
    QString autosavePath() const;
    bool m_restoring=false;
    QJsonObject m_lastSaved;
    QByteArray m_lastSavedPayloadHash;
    QByteArray m_lastResultDigest;
    QByteArray m_lastRejectedDigest;
    bool autosave(bool verifyAssets = false);
    void resetTaskContext();
    void resetProjectAssociation();
    void applyStyle();
    void refreshWorkInfo();
    void refreshAssociation();
    void renameProject(const QString &name);
    void chooseModelFile();
    void requestModelParsing();
    void importModelParseResultFile();
    bool importModelParseResult(const QString &path, QString *error);
    void pollModelParseResult();
    QString effectiveProjectName() const;
    QJsonObject parseStateDocument() const;
    void clearInsertProgress();
    void clearTaskFeedback(bool preserveActiveTask = false);
    void displayPlatformFeedback(DeviceHealth health, const QJsonObject &feedback);

    bool m_cameraOpen = false, m_recognizing = false, m_frozen = false, m_capturePending = false;
    quint64 m_cameraSession = 0, m_captureRevision = 0;
    QImage m_frame, m_capture;
    QUrl m_cameraUrl;
    QNetworkAccessManager *m_cameraNetwork = nullptr;
    QPointer<QNetworkReply> m_frameReply;
    QPushButton *m_openCamera, *m_closeCamera, *m_takePhoto, *m_recognize;
    QComboBox *m_routeLevel;
    QWidget *m_routeActions, *m_editActions;
    QWidget *m_pixelLayerControls=nullptr;
    bool m_editRoute = false, m_modifyRoute = false;
    int m_swapIndex = -1;
    QVector<QPointF> m_draftRoute;
    QCheckBox *m_layers[4] = {};
    DeviceHealth m_health = DeviceHealth::Disconnected;
    QString m_taskState, m_pendingCommand;
    QTimer *m_commandTimer = nullptr;
    QPushButton *m_pauseButton, *m_chooseTask;
    BoardCanvas *m_cameraCanvas = nullptr;
    BoardCanvas *m_overallCanvas;
    QLabel *m_clockLabel;
    QLabel *m_feedbackLabel;
    QLabel *m_platformSubtitle = nullptr;
    QLabel *m_deviceIndicator = nullptr;
    QComboBox *m_mode = nullptr;
    bool m_modeChosenByOperator = false;
    QLabel *m_deviceModeLabel = nullptr;
    QLabel *m_deviceConnectionLabel = nullptr;
    QLabel *m_lastPlatformFeedbackLabel = nullptr;
    QLabel *m_insertProgressLabel = nullptr;
    QLabel *m_actualPosition[3] = {};
    QLabel *m_targetPosition[3] = {};
    QLabel *m_modelFileLabel = nullptr;
    QLabel *m_boardIdLabel = nullptr;
    QLabel *m_projectNameLabel = nullptr;
    QLabel *m_taskIdLabel = nullptr;
    QLabel *m_parseLabel = nullptr;
    QLabel *m_projectBadge = nullptr;
    QLabel *m_completedInsertsLabel = nullptr;
    QLabel *m_currentInsertLabel = nullptr;
    QString m_modelFile;
    QString m_projectName;
    QString m_projectId;
    ModelParseState m_parseState;
    QString m_pendingResultSignature;
    bool m_parseImporting = false;
    QLabel *m_overallFooter;
    QPlainTextEdit *m_logView;
    QStackedWidget *m_pages;
    QTimer *m_feedbackTimer;
    QTimer *m_parseTimer = nullptr;
    QTimer *m_platformWatchdog;
    bool m_platformTimedOut = false;
    FillReportDialog *m_reportDialog = nullptr;
    QSystemTrayIcon *m_trayIcon = nullptr;
    bool m_trayNoticeShown = false;
    void setupTray();
    void restoreFromTray();
};

#endif // MAINWINDOW_H
