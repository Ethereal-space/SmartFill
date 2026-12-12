#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QJsonObject>
#include <QDirIterator>
#include <memory>
#include <QVector>

class BoardCanvas;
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

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    void showPage(int index);
    // 启动阶段的非致命问题（如单实例通道不可用）写入界面日志。
    void addStartupWarning(const QString &text);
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

signals:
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
    void startTask();
    void pauseTask();
    void stopTask();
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
    void applyStyle();
    void refreshWorkInfo();
    void clearInsertProgress();
    void clearTaskFeedback();
    void displayPlatformFeedback(DeviceHealth health, const QJsonObject &feedback);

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
    QLabel *m_completedInsertsLabel = nullptr;
    QLabel *m_currentInsertLabel = nullptr;
    QString m_modelFile;
    QString m_projectName;
    QLabel *m_overallFooter;
    QPlainTextEdit *m_logView;
    QStackedWidget *m_pages;
    QTimer *m_feedbackTimer;
    QTimer *m_platformWatchdog;
    bool m_platformTimedOut = false;
    FillReportDialog *m_reportDialog = nullptr;
    QSystemTrayIcon *m_trayIcon = nullptr;
    bool m_trayNoticeShown = false;
    void setupTray();
    void restoreFromTray();
};

#endif // MAINWINDOW_H
