#include "MainWindow.h"
#include "TcpDataClient.h"
#include "FillSimulationClient.h"
#include "BackgroundRead.h"
#include "BoardCanvas.h"
#include "WorkflowPages.h"
#include "TrialLog.h"
#include "FillReport.h"
#include "ModelParseExchange.h"

#include <QApplication>
#include <QBuffer>
#include <QImageReader>
#include <QComboBox>
#include <QFormLayout>
#include <QCheckBox>
#include <QJsonArray>
#include <cmath>
#include <limits>
#include <QJsonDocument>
#include <QDir>
#include <QCryptographicHash>
#include <QMessageBox>
#include <QMetaMethod>
#include <QCloseEvent>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QButtonGroup>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QTextStream>
#include <QTimer>
#include <QTemporaryDir>
#include <QUuid>
#include <QVBoxLayout>

namespace {

constexpr qint64 maxProjectBytes = 4 * 1024 * 1024;
constexpr int defaultFeedbackPeriodMs = 1000;
constexpr int missedFeedbackPeriods = 3;

QByteArray sha256(QIODevice &device)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&device) ? hash.result() : QByteArray();
}

bool fileMatches(const QString &path, const QByteArray &expectedHash)
{
    if (expectedHash.isEmpty()) return false;
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && sha256(file) == expectedHash;
}

QString taskArchivePath(const QDir &directory, const QString &task)
{
    const auto hash = QCryptographicHash::hash(task.toUtf8(), QCryptographicHash::Sha256).toHex();
    return directory.filePath(QStringLiteral("task-") + QString::fromLatin1(hash) + QStringLiteral(".json"));
}

QByteArray archivedPhotoHash(const QString &name)
{
    if (name.size() != 74 || !name.startsWith(QStringLiteral("final-")) ||
        !name.endsWith(QStringLiteral(".img"))) return {};
    const auto encoded = name.mid(6, 64).toLatin1();
    const auto hash = QByteArray::fromHex(encoded);
    return hash.toHex() == encoded ? hash : QByteArray();
}

bool writeAtomically(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool ensureProjectAsset(const QDir &projectDir, const QString &relativePath,
                        QIODevice &source, const QByteArray &expectedHash)
{
    if (expectedHash.isEmpty()) return false;
    const QString path = projectDir.filePath(relativePath);
    if (fileMatches(path, expectedHash)) return true;
    if (!source.seek(0) || !projectDir.mkpath(QStringLiteral("project-images"))) return false;
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)) return false;
    QCryptographicHash verified(QCryptographicHash::Sha256);
    while (!source.atEnd()) {
        const auto chunk = source.read(128 * 1024);
        if (chunk.isEmpty() || output.write(chunk) != chunk.size()) return false;
        verified.addData(chunk);
    }
    return verified.result() == expectedHash && output.commit();
}

bool archiveReportImages(const QDir &directory, const QJsonObject &report,
                         QJsonArray *images, QString *error)
{
    for (const auto &entry : report.value("finalImages").toArray()) {
        const QString path = directory.absoluteFilePath(entry.toString());
        QFile source(path);
        const QString name = QFileInfo(path).fileName();
        if (!QImageReader(path).canRead() || !source.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("末态图片无法读取：") + name;
            return false;
        }
        const QByteArray hash = sha256(source);
        const QByteArray expected = archivedPhotoHash(name);
        if (!expected.isEmpty() && expected != hash) {
            *error = QStringLiteral("末态图片备份已损坏：") + name;
            return false;
        }
        const QString relative = QStringLiteral("project-images/final-") +
                                 QString::fromLatin1(hash.toHex()) + QStringLiteral(".img");
        if (!ensureProjectAsset(directory, relative, source, hash)) {
            *error = QStringLiteral("末态图片备份失败：") + name;
            return false;
        }
        images->append(relative);
    }
    return true;
}

QJsonObject readProjectDocument(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxProjectBytes) {
        *error = QStringLiteral("项目无法读取或文件过大");
        return {};
    }
    QJsonParseError parse;
    const auto project = QJsonDocument::fromJson(file.readAll(), &parse).object();
    if (parse.error != QJsonParseError::NoError || project.value("schema") != QStringLiteral("smartfill-project-v1")) {
        *error = QStringLiteral("不是有效项目文件");
        return {};
    }
    return project;
}

bool resolveReportImages(QJsonObject *report, const QDir &directory, QString *error)
{
    const auto refs = report->value("finalImages");
    if (refs.isUndefined()) return true;
    if (!refs.isArray()) {
        *error = QStringLiteral("末态图片列表格式无效");
        return false;
    }
    QJsonArray images;
    for (const auto &entry : refs.toArray()) {
        if (!entry.isString() || entry.toString().trimmed().isEmpty()) {
            *error = QStringLiteral("末态图片路径格式无效");
            return false;
        }
        const auto photo = directory.absoluteFilePath(entry.toString());
        const auto name = QFileInfo(photo).fileName();
        const auto expectedHash = archivedPhotoHash(name);
        if (!QImageReader(photo).canRead() || (!expectedHash.isEmpty() && !fileMatches(photo, expectedHash))) {
            *error = QStringLiteral("末态图片缺失或已损坏：") + name;
            return false;
        }
        images.append(photo);
    }
    report->insert("finalImages", images);
    return true;
}

QLabel *makeCaption(const QString &text)
{
    QLabel *label = new QLabel(text);
    label->setProperty("caption", true);
    return label;
}

QLabel *makeValue(const QString &text)
{
    QLabel *label = new QLabel(text);
    label->setProperty("value", true);
    return label;
}

}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      m_overallCanvas(nullptr),
      m_clockLabel(nullptr),
      m_feedbackLabel(nullptr),
      m_overallFooter(nullptr),
      m_logView(nullptr),
      m_pages(nullptr),
      m_feedbackTimer(new QTimer(this)),
      m_platformWatchdog(new QTimer(this))
{
    setWindowTitle(QStringLiteral("蜂窝结构自动填胶控制与质量检测系统 — 试用版 %1")
                       .arg(QCoreApplication::applicationVersion()));
    resize(1560, 960);
    setMinimumSize(1280, 780);

    QWidget *central = new QWidget;
    central->setObjectName(QStringLiteral("appRoot"));
    QVBoxLayout *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(12, 10, 12, 10);
    rootLayout->setSpacing(8);

    rootLayout->addWidget(createHeader());
    rootLayout->addWidget(createQuickToolbar());
    m_feedbackTimer->setSingleShot(true);
    m_feedbackTimer->setInterval(2600);
    connect(m_feedbackTimer, &QTimer::timeout, this, [this] {
        setFeedback(QStringLiteral("系统等待操作"), false);
    });

    m_pages = new QStackedWidget;
    m_pages->addWidget(createDashboardPage());
    const PageFeedback pageFeedback = [this](const QString &message, bool warning) {
        showFeedback(message, warning);
        addLog(message, warning ? QStringLiteral("WARN")
                                : QStringLiteral("INFO"));
    };
    auto *planningPage = new PathPlanningPage(pageFeedback);
    m_pages->addWidget(planningPage);
    m_pages->addWidget(new ParameterPage(pageFeedback));
    m_pages->addWidget(new QualityPage(pageFeedback));
    auto *dataPage = new DataCenterPage(pageFeedback);
    dataPage->reportRequested = [this]() { exportReport(); };
    dataPage->selectedReportRequested = [this](const QString &path, const QString &task, const QString &board) {
        exportSelectedReport(path, task, board);
    };
    m_pages->addWidget(dataPage);
    auto *taskPage = new TaskManagementPage(pageFeedback);
    taskPage->newTaskRequested = [this] {
        if (!canSwitchTask() || !autosave(true)) return;
        resetTaskContext();
        refreshWorkInfo();
        if (autosave()) showFeedback(QStringLiteral("已新建任务，可在报告中填写板件编号"));
    };
    taskPage->resumeRequested = [this](const QString &path, const QString &task, const QString &board) {
        if (autosave(true) && loadProject(path, task, board)) showPage(Dashboard);
    };
    auto *projectPage = new ProjectManagementPage(pageFeedback);
    projectPage->newRequested = [this]() { handleAction(QStringLiteral("新建项目")); };
    projectPage->openRequested = [this]() { handleAction(QStringLiteral("打开项目")); };
    projectPage->saveRequested = [this]() { handleAction(QStringLiteral("保存项目")); };
    projectPage->projectExportRequested = [this]() { exportProject(); };
    projectPage->fileExportRequested = [this]() { exportFiles(); };
    projectPage->projectNameChanged = [this](const QString &name) { renameProject(name); };
    projectPage->chooseModelRequested = [this]() { chooseModelFile(); };
    projectPage->parseRequested = [this]() { requestModelParsing(); };
    projectPage->importResultRequested = [this]() { importModelParseResultFile(); };
    projectPage->taskPageRequested = [this]() {
        if (autosave()) showPage(TaskManagement);
    };
    projectPage->dashboardRequested = [this]() { showPage(Dashboard); };
    m_pages->addWidget(projectPage);
    m_pages->addWidget(createStatusMonitorPage());
    m_pages->addWidget(taskPage);
    m_platformWatchdog->setSingleShot(true);
    m_platformWatchdog->setTimerType(Qt::PreciseTimer);
    connect(m_platformWatchdog, &QTimer::timeout, this, [this] {
        m_platformTimedOut = true;
        displayPlatformFeedback(DeviceHealth::Disconnected, {});
        showFeedback(QStringLiteral("移动平台通信超时"), true);
        addLog(QStringLiteral("移动平台通信超时，最后反馈：") + m_lastPlatformFeedbackLabel->text(),
               QStringLiteral("WARN"));
    });
    updatePlatformFeedback(DeviceHealth::Disconnected, QJsonObject());
    rootLayout->addWidget(m_pages, 1);

    setCentralWidget(central);
    applyStyle();
    m_reportDialog = new FillReportDialog(this);
    m_reportDialog->reportExported = [this](const QString &path) {
        addLog(QStringLiteral("填胶 PDF 报告已导出：") + path);
    };
    m_reportDialog->newReportRequested = [this] {
        if (!canSwitchTask() || !autosave(true)) return;
        resetTaskContext();
        refreshWorkInfo();
    };
    m_parseTimer = new QTimer(this);
    m_parseTimer->setInterval(2000);
    connect(m_parseTimer, &QTimer::timeout, this, &MainWindow::pollModelParseResult);
    m_parseTimer->start();
    setupTcpIntegration();
    setupTray();
    m_recoveryPending = QFile::exists(autosavePath()) && !loadProject(autosavePath());
    if (!ModelParseExchange::isSafeProjectId(m_projectId))
        m_projectId = QUuid::createUuid().toString(QUuid::Id128);
    refreshWorkInfo();
    auto *saveTimer=new QTimer(this);saveTimer->setInterval(2000);
    connect(saveTimer, &QTimer::timeout, this, [this] { autosave(); });
    saveTimer->start();
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        closeCamera();
        autosave();
    });

    addLog(QStringLiteral("系统初始化完成，等待操作。"));
    const QString dataDir = QFileInfo(trialLogPath()).absolutePath();
    if (QDir::cleanPath(dataDir) != QDir::cleanPath(smartFillPreferredDataDirectory()))
        addStartupWarning(QStringLiteral("默认数据目录不可写，本次使用：%1").arg(dataDir));
}

void MainWindow::showPage(int index)
{
    if (m_pages && index >= 0 && index < m_pages->count()) {
        m_pages->setCurrentIndex(index == Planning ? Dashboard : index);
    }
}

void MainWindow::addStartupWarning(const QString &text)
{
    if (!text.isEmpty()) addLog(text, QStringLiteral("WARN"));
}

void MainWindow::setupTray()
{
    const QIcon icon = style()->standardIcon(QStyle::SP_ComputerIcon);
    setWindowIcon(icon);
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    m_trayIcon = new QSystemTrayIcon(icon, this);
    m_trayIcon->setToolTip(QStringLiteral("SmartFill 填胶系统 · ") + m_deviceIndicator->accessibleName());
    QMenu *menu = new QMenu(this);
    QAction *showAction = menu->addAction(QStringLiteral("显示主界面"));
    connect(showAction, &QAction::triggered, this, &MainWindow::restoreFromTray);
    menu->addSeparator();
    QAction *exitAction = menu->addAction(QStringLiteral("退出程序"));
    connect(exitAction, &QAction::triggered, this, [this]() {
        if (!canSwitchTask()) {
            restoreFromTray();
            return;
        }
        if (!autosave(true)) {
            restoreFromTray();
            return;
        }
        m_trayIcon->hide();
        QApplication::quit();
    });
    m_trayIcon->setContextMenu(menu);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick) restoreFromTray();
    });
    m_trayIcon->show();
}

void MainWindow::restoreFromTray()
{
    show();
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_trayIcon && m_trayIcon->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
        event->ignore();
        hide();
        if (!m_trayNoticeShown) {
            m_trayNoticeShown = true;
            m_trayIcon->showMessage(QStringLiteral("填胶系统仍在运行"),
                QStringLiteral("双击托盘图标恢复窗口，右键选择“退出程序”可关闭应用。"),
                QSystemTrayIcon::Information, 4000);
        }
        return;
    }
    if (!canSwitchTask() || !autosave(true)) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

QWidget *MainWindow::createDashboardPage()
{
    QWidget *page = new QWidget;
    QVBoxLayout *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(8);

    QHBoxLayout *workLayout = new QHBoxLayout;
    workLayout->setSpacing(9);
    workLayout->addWidget(createCameraPreview(), 27);
    workLayout->addWidget(createVisionColumn(), 53);
    workLayout->addWidget(createWorkInfoColumn(), 20);
    pageLayout->addLayout(workLayout, 1);
    pageLayout->addWidget(createLogPanel());

    auto *workflow = new QGroupBox(QStringLiteral("移动平台自动作业流程"));
    auto *actions = new QHBoxLayout(workflow);
    actions->setContentsMargins(8, 10, 8, 8);
    m_chooseTask = createButton(QStringLiteral("选择任务"));
    actions->addWidget(m_chooseTask);
    actions->addWidget(createButton(QStringLiteral("启动执行任务"), QStringLiteral("primary")));
    m_pauseButton = createButton(QStringLiteral("暂停任务"));
    actions->addWidget(m_pauseButton);
    actions->addWidget(createButton(QStringLiteral("停止任务")));
    actions->addWidget(createButton(QStringLiteral("补填")));
    actions->addWidget(createButton(QStringLiteral("清扫")));
    actions->addStretch();
    pageLayout->addWidget(workflow);
    return page;
}

QWidget *MainWindow::createHeader()
{
    QWidget *header = new QWidget;
    header->setObjectName(QStringLiteral("header"));
    header->setFixedHeight(62);
    QHBoxLayout *layout = new QHBoxLayout(header);
    layout->setContentsMargins(18, 6, 18, 6);

    QVBoxLayout *titleLayout = new QVBoxLayout;
    titleLayout->setSpacing(0);
    QLabel *title = new QLabel(QStringLiteral("蜂窝结构自动填胶控制与质量检测系统"));
    title->setObjectName(QStringLiteral("mainTitle"));
    m_platformSubtitle = new QLabel;
    m_platformSubtitle->setObjectName(QStringLiteral("subtitle"));
    titleLayout->addWidget(title);
    titleLayout->addWidget(m_platformSubtitle);
    layout->addLayout(titleLayout);
    layout->addStretch();

    m_feedbackLabel = new QLabel(QStringLiteral("系统准备就绪"));
    m_feedbackLabel->setObjectName(QStringLiteral("feedback"));
    m_feedbackLabel->setAlignment(Qt::AlignCenter);
    m_feedbackLabel->setMinimumWidth(300);
    layout->addWidget(m_feedbackLabel);

    m_projectBadge = new QLabel(QStringLiteral("项目：未命名项目 · 任务：未生成"));
    m_projectBadge->setObjectName(QStringLiteral("projectBadge"));
    m_projectBadge->setToolTip(QStringLiteral("当前项目、任务与模型解析的关联状态"));
    layout->addWidget(m_projectBadge);

    m_clockLabel = new QLabel;
    m_clockLabel->setObjectName(QStringLiteral("clock"));
    m_clockLabel->setMinimumWidth(145);
    m_clockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(m_clockLabel);

    QTimer *clockTimer = new QTimer(this);
    connect(clockTimer, &QTimer::timeout, this, [this]() {
        m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd  HH:mm:ss")));
    });
    clockTimer->start(1000);
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd  HH:mm:ss")));
    return header;
}

QWidget *MainWindow::createQuickToolbar()
{
    QWidget *toolbar = new QWidget;
    toolbar->setObjectName(QStringLiteral("quickToolbar"));
    toolbar->setFixedHeight(48);
    QHBoxLayout *layout = new QHBoxLayout(toolbar);
    layout->setContentsMargins(8, 5, 8, 5);
    layout->setSpacing(6);

    const QStringList actions = {
        QStringLiteral("主监控"),
        QStringLiteral("模型解析"),
        QStringLiteral("参数设置"),
        QStringLiteral("质量检测"),
        QStringLiteral("数据中心"), QStringLiteral("项目管理"),
        QStringLiteral("任务管理"), QStringLiteral("状态监控")
    };
    for (const QString &action : actions) {
        layout->addWidget(createButton(action, QStringLiteral("toolbar")));
    }
    layout->addStretch();

    m_deviceIndicator = new QLabel;
    m_deviceIndicator->setFixedSize(18, 18);
    layout->addWidget(m_deviceIndicator, 0, Qt::AlignVCenter);
    m_mode = new QComboBox;
    m_mode->setAccessibleName(QStringLiteral("操作模式"));
    m_mode->setToolTip(QStringLiteral("选择作业模式，设备实际模式可在“状态监控”查看"));
    m_mode->addItem(QStringLiteral("离线模式"), QStringLiteral("offline"));
    m_mode->addItem(QStringLiteral("自动模式"), QStringLiteral("auto"));
    m_mode->addItem(QStringLiteral("半自动模式"), QStringLiteral("semi-auto"));
    connect(m_mode, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        m_modeChosenByOperator = true;
        const QString mode = m_mode->itemData(index).toString();
        const auto message = QStringLiteral("已选择%1 · 设备反馈：%2")
            .arg(m_mode->itemText(index), m_deviceModeLabel->text());
        showFeedback(message);
        addLog(message);
        emit operationModeRequested(mode);
    });
    layout->addWidget(m_mode);
    return toolbar;
}

QWidget *MainWindow::createCameraPreview()
{
    auto *group = new QGroupBox(QStringLiteral("相机窗口：填胶前蜂窝孔画面"));
    auto *layout = new QVBoxLayout(group);
    layout->setContentsMargins(8, 10, 8, 8);
    auto *controls = new QGridLayout;
    auto button = [&](const QString &text, int row, int col) {
        auto *control = new QPushButton(text);
        control->setProperty("role", QStringLiteral("mini"));
        controls->addWidget(control, row, col);
        return control;
    };
    m_openCamera = button(QStringLiteral("打开相机"), 0, 0);
    m_takePhoto = button(QStringLiteral("拍照"), 0, 1);
    m_closeCamera = button(QStringLiteral("关闭相机"), 0, 2);
    m_recognize = button(QStringLiteral("识别蜂窝"), 1, 0);
    auto *smaller = button(QStringLiteral("缩小"), 1, 1);
    auto *larger = button(QStringLiteral("放大"), 1, 2);
    layout->addLayout(controls);
    m_cameraCanvas = new BoardCanvas;
    m_cameraCanvas->setMinimumSize(210, 180);
    m_cameraCanvas->setPlaceholderText(QStringLiteral("等待移动平台相机画面"));
    layout->addWidget(m_cameraCanvas, 1);
    connect(m_openCamera, &QPushButton::clicked, this, &MainWindow::openCamera);
    connect(m_closeCamera, &QPushButton::clicked, this, &MainWindow::closeCamera);
    connect(m_takePhoto, &QPushButton::clicked, this, &MainWindow::captureFrame);
    connect(m_recognize, &QPushButton::clicked, this, &MainWindow::recognizeCapture);
    connect(smaller, &QPushButton::clicked, this, [this] { m_cameraCanvas->zoomPartition(0.8); });
    connect(larger, &QPushButton::clicked, this, [this] { m_cameraCanvas->zoomPartition(1.25); });
    syncCameraButtons();
    return group;
}

QWidget *MainWindow::createVisionColumn()
{
    QWidget *column = new QWidget;
    QVBoxLayout *layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    QGroupBox *overallGroup = new QGroupBox(QStringLiteral("相机窗口：孔位标注与规划路径"));
    QVBoxLayout *overallLayout = new QVBoxLayout(overallGroup);
    overallLayout->setContentsMargins(8, 10, 8, 8);
    overallLayout->setSpacing(5);

    QHBoxLayout *overallTools = new QHBoxLayout;
    auto *camImport=new QPushButton(QStringLiteral("选择任务"));
    camImport->setObjectName("chooseCamPlanning");
    connect(camImport,&QPushButton::clicked,this,&MainWindow::chooseCamPlanningFile);
    overallTools->addWidget(camImport);
    const QStringList tools = {
        QStringLiteral("查看坐标"),QStringLiteral("显示轨迹"),QStringLiteral("缩小"),
        QStringLiteral("放大"), QStringLiteral("适应窗口")
    };
    for (const QString &tool : tools) {
        overallTools->addWidget(createButton(tool, QStringLiteral("mini")));
    }
    overallTools->addStretch();
    overallLayout->addLayout(overallTools);

    m_overallCanvas = new BoardCanvas;
    m_overallCanvas->setPlaceholderText(QStringLiteral("等待抓拍识别或打开已有项目"));
    m_overallCanvas->setMinimumSize(340,180);
    m_overallCanvas->setToolTip(QStringLiteral("右击图像位置可填写埋件编号"));
    m_pixelLayerControls=new QWidget;
    auto *layers = new QHBoxLayout(m_pixelLayerControls);
    layers->setContentsMargins(0,0,0,0);
    const QStringList names{QStringLiteral("一级路径"), QStringLiteral("二级路径"),
                            QStringLiteral("埋件编号"), QStringLiteral("蜂窝孔编号")};
    for (int i=0; i<names.size(); ++i) {
        auto *toggle = new QCheckBox(names[i]);
        m_layers[i] = toggle;
        toggle->setChecked(i<2);
        layers->addWidget(toggle);
        connect(toggle, &QCheckBox::toggled, this, [this,i](bool visible) {
            m_overallCanvas->setLayerVisible(static_cast<BoardCanvas::Layer>(i),visible);
        });
    }
    overallLayout->addWidget(m_pixelLayerControls);
    m_routeActions = new QWidget;
    auto *routeTools = new QHBoxLayout(m_routeActions);
    routeTools->setContentsMargins(0,0,0,0);
    m_routeLevel = new QComboBox;
    m_routeLevel->addItems(names.mid(0,2));
    m_routeLevel->setCurrentIndex(1);
    routeTools->addWidget(m_routeLevel);
    auto *plan = new QPushButton(QStringLiteral("手动规划"));
    auto *modify = new QPushButton(QStringLiteral("修改路径"));
    routeTools->addWidget(plan);
    routeTools->addWidget(modify);
    routeTools->addStretch();
    overallLayout->addWidget(m_routeActions);
    connect(plan,&QPushButton::clicked,this,[this] { startRouteEdit(false); });
    connect(modify,&QPushButton::clicked,this,[this] { startRouteEdit(true); });
    m_editActions = new QWidget;
    auto *edits = new QHBoxLayout(m_editActions);
    edits->setContentsMargins(0,0,0,0);
    auto *undo = new QPushButton(QStringLiteral("撤回末点"));
    auto *save = new QPushButton(QStringLiteral("保存路径"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    for (auto *edit : {undo,save,cancel}) edits->addWidget(edit);
    edits->addStretch();
    overallLayout->addWidget(m_editActions);
    m_editActions->hide();
    connect(undo,&QPushButton::clicked,this,[this] {
        if (!m_draftRoute.isEmpty()) m_draftRoute.removeLast();
        m_swapIndex = -1;
        updateRouteDraft();
    });
    connect(save,&QPushButton::clicked,this,[this] { finishRouteEdit(true); });
    connect(cancel,&QPushButton::clicked,this,[this] { finishRouteEdit(false); });
    connect(m_overallCanvas, &BoardCanvas::imageClicked, this, &MainWindow::routeClick);
    overallLayout->addWidget(m_overallCanvas, 1);

    m_overallFooter = new QLabel;
    m_overallFooter->setObjectName(QStringLiteral("viewFooter"));
    m_overallFooter->setWordWrap(true);
    refreshPreviewFooter();
    overallLayout->addWidget(m_overallFooter);
    layout->addWidget(overallGroup, 1);

    return column;
}

QWidget *MainWindow::createWorkInfoColumn()
{
    auto *column = new QWidget;
    auto *layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto *positions = new QGroupBox(QStringLiteral("移动平台位置"));
    auto *positionLayout = new QGridLayout(positions);
    positionLayout->addWidget(makeCaption(QStringLiteral("实际位置")), 0, 0);
    positionLayout->addWidget(makeCaption(QStringLiteral("目标位置")), 0, 1);
    const QStringList axes = {QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    for (int axis = 0; axis < axes.size(); ++axis) {
        const QString placeholder = axes.at(axis) + QStringLiteral("：未采集");
        m_actualPosition[axis] = makeValue(placeholder);
        m_targetPosition[axis] = makeValue(placeholder);
        positionLayout->addWidget(m_actualPosition[axis], axis + 1, 0);
        positionLayout->addWidget(m_targetPosition[axis], axis + 1, 1);
    }
    positionLayout->setColumnStretch(0, 1);
    positionLayout->setColumnStretch(1, 1);
    layout->addWidget(positions);

    auto *info = new QGroupBox(QStringLiteral("作业信息"));
    auto *infoLayout = new QFormLayout(info);
    m_modelFileLabel = makeValue(QStringLiteral("未提供"));
    m_boardIdLabel = makeValue(QStringLiteral("未填写"));
    m_projectNameLabel = makeValue(QStringLiteral("未命名"));
    m_taskIdLabel = makeValue(QStringLiteral("未生成"));
    m_parseLabel = makeValue(QStringLiteral("未解析"));
    for (auto *label : {m_modelFileLabel, m_boardIdLabel, m_projectNameLabel, m_taskIdLabel,
                        m_parseLabel}) {
        label->setWordWrap(true);
        label->setMinimumWidth(0);
    }
    infoLayout->addRow(makeCaption(QStringLiteral("当前项目名称：")), m_projectNameLabel);
    infoLayout->addRow(makeCaption(QStringLiteral("关联任务：")), m_taskIdLabel);
    infoLayout->addRow(makeCaption(QStringLiteral("蜂窝板编号：")), m_boardIdLabel);
    infoLayout->addRow(makeCaption(QStringLiteral("模型文件：")), m_modelFileLabel);
    infoLayout->addRow(makeCaption(QStringLiteral("模型解析：")), m_parseLabel);
    auto *tcpButton=createButton(QStringLiteral("TCP测试连接"));
    tcpButton->setObjectName("tcpConnectionButton");
    m_tcpSummary=makeValue(QStringLiteral("TCP未连接"));m_tcpSummary->setWordWrap(true);
    infoLayout->addRow(tcpButton);infoLayout->addRow(m_tcpSummary);
    layout->addWidget(info);

    auto *statistics = new QGroupBox(QStringLiteral("当前任务统计"));
    auto *statisticsLayout = new QFormLayout(statistics);
    m_completedInsertsLabel = makeValue(QStringLiteral("未采集"));
    m_currentInsertLabel = makeValue(QStringLiteral("未采集"));
    statisticsLayout->addRow(makeCaption(QStringLiteral("已完成埋件数")), m_completedInsertsLabel);
    statisticsLayout->addRow(makeCaption(QStringLiteral("当前埋件号")), m_currentInsertLabel);
    layout->addWidget(statistics);

    layout->addStretch();
    return column;
}

QWidget *MainWindow::createStatusMonitorPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *device = new QGroupBox(QStringLiteral("设备连接与运行状态"));
    auto *form = new QFormLayout(device);
    m_deviceConnectionLabel = makeValue(QStringLiteral("未连接"));
    m_deviceModeLabel = makeValue(QStringLiteral("未连接"));
    m_lastPlatformFeedbackLabel = makeValue(QStringLiteral("未收到反馈"));
    m_insertProgressLabel = makeValue(QStringLiteral("— / —"));
    m_insertProgressLabel->setToolTip(QStringLiteral("已完成埋件数 / 埋件总数"));
    form->addRow(makeCaption(QStringLiteral("连接状态：")), m_deviceConnectionLabel);
    form->addRow(makeCaption(QStringLiteral("设备实际模式：")), m_deviceModeLabel);
    form->addRow(makeCaption(QStringLiteral("最近反馈时间：")), m_lastPlatformFeedbackLabel);
    form->addRow(makeCaption(QStringLiteral("当前埋件：")), m_insertProgressLabel);
    layout->addWidget(device);
    layout->addStretch();
    return page;
}

void MainWindow::updatePlatformFeedback(DeviceHealth health, const QJsonObject &feedback)
{
    const bool wasTimedOut = m_platformTimedOut;
    m_platformTimedOut = false;
    if (health == DeviceHealth::Disconnected) {
        m_platformWatchdog->stop();
        m_platformWatchdog->setInterval(defaultFeedbackPeriodMs * missedFeedbackPeriods);
    } else {
        const int period = feedback.value("feedbackIntervalMs").toInt();
        if (period > 0 && period <= std::numeric_limits<int>::max() / missedFeedbackPeriods)
            m_platformWatchdog->setInterval(period * missedFeedbackPeriods);
        m_platformWatchdog->start();
        m_lastPlatformFeedbackLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    }
    displayPlatformFeedback(health, feedback);
    if (wasTimedOut && health != DeviceHealth::Disconnected) {
        const bool fault = health == DeviceHealth::Fault;
        const auto message = fault ? QStringLiteral("通信已恢复，移动平台报告故障")
                                   : QStringLiteral("移动平台通信已恢复");
        showFeedback(message, fault);
        addLog(message, fault ? QStringLiteral("WARN") : QStringLiteral("INFO"));
    }
}

void MainWindow::displayPlatformFeedback(DeviceHealth health, const QJsonObject &feedback)
{
    m_health = health;
    if (health != DeviceHealth::Normal) {
        m_taskState = taskInProgress() ? QStringLiteral("unknown") : QString();
        m_pendingCommand.clear();
        if (m_commandTimer) m_commandTimer->stop();
        syncTaskButtons();
    }
    const QString mode = feedback.value("operationMode").toString();
    const int modeIndex = m_mode->findData(mode);
    const bool connected = health != DeviceHealth::Disconnected;
    const QString actualMode = !connected
        ? (m_platformTimedOut ? QStringLiteral("通信超时") : QStringLiteral("未连接"))
        : (modeIndex >= 0 ? m_mode->itemText(modeIndex) : QStringLiteral("模式未反馈"));
    m_deviceModeLabel->setText(actualMode);
    if (!m_modeChosenByOperator && (!connected || modeIndex >= 0))
        m_mode->setCurrentIndex(connected ? modeIndex : 0);
    QString state = m_platformTimedOut ? QStringLiteral("通信超时") : QStringLiteral("设备未连接");
    QString connection = m_platformTimedOut ? state : QStringLiteral("未连接");
    QString color = QStringLiteral("#ffca28");
    if (health == DeviceHealth::Normal) {
        state = QStringLiteral("运行正常");
        connection = QStringLiteral("已连接");
        color = QStringLiteral("#00c853");
    } else if (health == DeviceHealth::Fault) {
        state = QStringLiteral("设备故障");
        connection = QStringLiteral("已连接（故障）");
        color = QStringLiteral("#f44336");
    }
    if (m_deviceIndicator->accessibleName() != state) {
        m_deviceIndicator->setStyleSheet(QStringLiteral(
            "background-color: %1; border: 1px solid #424242; border-radius: 9px;").arg(color));
        m_deviceIndicator->setToolTip(state);
        m_deviceIndicator->setAccessibleName(state);
        m_deviceConnectionLabel->setText(connection);
        m_platformSubtitle->setText(QStringLiteral("移动平台 · ") + state);
        if (m_trayIcon) m_trayIcon->setToolTip(QStringLiteral("SmartFill 填胶系统 · ") + state);
    }

    const auto actual = feedback.value("actualPositionMm").toArray();
    const auto positionText = [health](const QJsonArray &xyz, int axis) {
        const QString prefix = QStringLiteral("XYZ").mid(axis, 1) + QStringLiteral("：");
        const auto coordinate = axis < xyz.size() ? xyz.at(axis) : QJsonValue();
        return prefix + (health != DeviceHealth::Disconnected && coordinate.isDouble()
            ? QString::number(coordinate.toDouble(), 'f', 2) + QStringLiteral(" mm")
            : QStringLiteral("未采集"));
    };
    for (int axis = 0; axis < 3; ++axis)
        m_actualPosition[axis]->setText(positionText(actual, axis));
    if (health == DeviceHealth::Disconnected) {
        clearTaskFeedback(true);
        return;
    }
    // Physical position belongs to the platform. Targets and counts belong to one task.
    if (feedback.contains("task") && (!m_reportDialog || feedback.value("task").toString() != m_reportDialog->taskId()))
        return;
    if (health == DeviceHealth::Normal && m_reportDialog &&
        feedback.value("task").toString() == m_reportDialog->taskId()) {
        const auto state = feedback.value("taskState").toString();
        if (state=="idle" || state=="running" || state=="paused" || state=="completed" || state=="stopped") {
            m_taskState = state;
            const bool acknowledged = feedback.value("ackCommand").toString()==m_pendingCommand ||
                (m_pendingCommand=="pause" && state=="paused") ||
                ((m_pendingCommand=="start" || m_pendingCommand=="resume") && state=="running") ||
                (m_pendingCommand=="stop" && (state=="idle" || state=="stopped"));
            if (acknowledged) m_pendingCommand.clear();
            syncTaskButtons();
        }
    }
    const auto target = feedback.value("targetPositionMm").toArray();
    for (int axis = 0; axis < 3; ++axis)
        m_targetPosition[axis]->setText(positionText(target, axis));
    const int completed = feedback.value("completedInserts").toInt(-1);
    const int total = feedback.value("totalInserts").toInt(-1);
    if (total >= 0 && completed > total) {
        clearInsertProgress();
        return;
    }
    const auto countText = [](int count) {
        return count < 0 ? QStringLiteral("—") : QString::number(count);
    };
    m_insertProgressLabel->setText(QStringLiteral("%1 / %2").arg(countText(completed), countText(total)));
    const QString current = feedback.value("currentInsertId").toString().trimmed();
    m_completedInsertsLabel->setText(completed >= 0 ? QString::number(completed) : QStringLiteral("未采集"));
    m_currentInsertLabel->setText(current.isEmpty() ? QStringLiteral("未采集") : current);
}

void MainWindow::clearInsertProgress()
{
    m_insertProgressLabel->setText(QStringLiteral("— / —"));
    m_completedInsertsLabel->setText(QStringLiteral("未采集"));
    m_currentInsertLabel->setText(QStringLiteral("未采集"));
}

void MainWindow::clearTaskFeedback(bool preserveActiveTask)
{
    m_taskState = preserveActiveTask && taskInProgress() ? QStringLiteral("unknown") : QString();
    m_pendingCommand.clear();
    if (m_commandTimer) m_commandTimer->stop();
    syncTaskButtons();
    clearInsertProgress();
    for (int axis = 0; axis < 3; ++axis)
        m_targetPosition[axis]->setText(QStringLiteral("XYZ").mid(axis, 1) + QStringLiteral("：未采集"));
}

void MainWindow::refreshWorkInfo()
{
    const QString board = m_reportDialog->boardId().trimmed();
    m_chooseTask->setToolTip(m_reportDialog->taskId());
    m_chooseTask->setText(QStringLiteral("选择任务 · ") + (board.isEmpty() ? m_reportDialog->taskId().right(8) : board.left(14)));
    const QString task = m_reportDialog->taskId().trimmed();
    m_boardIdLabel->setText(board.isEmpty() ? QStringLiteral("未填写") : board);
    m_projectNameLabel->setText(m_projectName.isEmpty() ? QStringLiteral("未命名") : m_projectName);
    if (m_taskIdLabel) m_taskIdLabel->setText(task.isEmpty() ? QStringLiteral("未生成") : task);
    m_modelFileLabel->setText(m_modelFile.isEmpty() ? QStringLiteral("未提供") : QFileInfo(m_modelFile).fileName());
    m_modelFileLabel->setToolTip(m_modelFile);
    if (m_parseLabel) {
        m_parseLabel->setText(m_parseState.text());
        m_parseLabel->setToolTip(m_parseState.message);
    }
    refreshAssociation();
    if (m_projectBadge) {
        const QString summary = QStringLiteral("项目：%1 · 任务：%2")
            .arg(effectiveProjectName(), task.isEmpty() ? QStringLiteral("未生成") : task);
        m_projectBadge->setText(m_projectBadge->fontMetrics().elidedText(summary, Qt::ElideMiddle, 360));
        m_projectBadge->setToolTip(summary + QLatin1Char('\n') + m_parseState.text());
    }
}

void MainWindow::refreshAssociation()
{
    if (!m_pages || !m_reportDialog || m_pages->count() <= int(Projects)) return;
    auto *projectPage = static_cast<ProjectManagementPage *>(m_pages->widget(Projects));
    projectPage->setAssociation(
        m_projectName.trimmed(),
        m_projectId.isEmpty() ? QStringLiteral("—") : m_projectId,
        m_reportDialog->taskId().trimmed(),
        m_reportDialog->boardId().trimmed(),
        m_modelFile, m_parseState.text());
}

QString MainWindow::effectiveProjectName() const
{
    return m_projectName.trimmed().isEmpty() ? QStringLiteral("未命名项目")
                                             : m_projectName.trimmed();
}

QString ModelParseState::text() const
{
    const auto readable = [](const QString &value) {
        const auto parsed = QDateTime::fromString(value, Qt::ISODate);
        return parsed.isValid() ? parsed.toLocalTime().toString(QStringLiteral("MM-dd HH:mm:ss"))
                                : value;
    };
    if (status == QStringLiteral("requested")) {
        return requestedAt.isEmpty()
            ? QStringLiteral("已发送解析请求，等待回传")
            : QStringLiteral("已发送解析请求（%1），等待回传").arg(readable(requestedAt));
    }
    if (status == QStringLiteral("imported")) {
        const auto summary=message==QStringLiteral("已导入 CAM V3.0 语义规划")?QStringLiteral("CAM %1 个选中埋件%2"):QStringLiteral("已回传 %1 个孔位%2");
        return summary.arg(pointCount)
            .arg(completedAt.isEmpty() ? QString()
                                       : QStringLiteral("（%1）").arg(readable(completedAt)));
    }
    if (status == QStringLiteral("failed"))
        return message.isEmpty() ? QStringLiteral("解析失败")
                                 : QStringLiteral("解析失败：") + message;
    return QStringLiteral("未解析");
}

QJsonObject MainWindow::parseStateDocument() const
{
    return {{"status", m_parseState.status},
            {"requestedAt", m_parseState.requestedAt},
            {"completedAt", m_parseState.completedAt},
            {"pointCount", m_parseState.pointCount},
            {"message", m_parseState.message}};
}

void MainWindow::resetProjectAssociation()
{
    // A new project starts with its own identity so the project page and the
    // request file agree before the next autosave.
    m_projectId = QUuid::createUuid().toString(QUuid::Id128);
    m_parseState = ModelParseState();
    m_pendingResultSignature.clear();
}

void MainWindow::renameProject(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed == m_projectName) return;
    m_projectName = trimmed;
    refreshWorkInfo();
    autosave();
    showFeedback(trimmed.isEmpty() ? QStringLiteral("项目名称已清空")
                                   : QStringLiteral("项目名称已更新：") + trimmed);
    addLog(QStringLiteral("项目名称：") + (trimmed.isEmpty() ? QStringLiteral("未命名") : trimmed));
}

void MainWindow::chooseModelFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择模型文件"), QFileInfo(m_modelFile).absolutePath(),
        QStringLiteral("模型与图纸 (*.json *.dxf *.dwg *.step *.stp *.igs *.iges *.png *.jpg *.jpeg *.bmp);;所有文件 (*)"));
    if (path.isEmpty()) return;
    if (!QFileInfo(path).isFile()) {
        showFeedback(QStringLiteral("模型文件无法读取"), true);
        return;
    }
    m_modelFile = path;
    refreshWorkInfo();
    showFeedback(QStringLiteral("已关联模型文件：") + QFileInfo(path).fileName());
    addLog(QStringLiteral("项目关联模型文件：") + QDir::toNativeSeparators(path));
    autosave();
}

void MainWindow::requestModelParsing()
{
    if (m_restoring) {
        showFeedback(QStringLiteral("项目正在恢复，请稍后重新发起模型解析"), true);
        return;
    }
    const bool connected = isSignalConnected(
        QMetaMethod::fromSignal(&MainWindow::modelParsingRequested));
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    const auto plan = planning->snapshot();
    const QString imagePath = plan.value("imagePath").toString();
    if (m_modelFile.trimmed().isEmpty() && imagePath.isEmpty()) {
        // Keep the previous behaviour of opening the parser even when there is
        // nothing to associate yet; only the automatic return path is skipped.
        if (!connected) {
            showFeedback(QStringLiteral("请先在“项目管理”选择模型文件，再发起模型解析"), true);
            showPage(Projects);
            return;
        }
        addLog(QStringLiteral("当前项目未关联模型文件，仅打开模型解析程序，结果需手动导入"),
               QStringLiteral("WARN"));
        showFeedback(QStringLiteral("当前项目未关联模型文件，仅打开解析程序；结果可手动导入"), true);
        emit modelParsingRequested();
        return;
    }
    if (!ModelParseExchange::isSafeProjectId(m_projectId))
        m_projectId = QUuid::createUuid().toString(QUuid::Id128);

    ModelParseExchange::Request request;
    request.projectId = m_projectId;
    request.projectName = effectiveProjectName();
    request.task = m_reportDialog->taskId();
    request.board = m_reportDialog->boardId().trimmed();
    request.modelFile = m_modelFile.trimmed().isEmpty()
        ? QString() : QFileInfo(m_modelFile).absoluteFilePath();
    request.imagePath = imagePath.isEmpty() ? QString() : QFileInfo(imagePath).absoluteFilePath();
    request.parameters = static_cast<ParameterPage *>(m_pages->widget(Parameters))->buildDocument();
    request.requestedAt = QDateTime::currentDateTime().toString(Qt::ISODate);

    // A leftover result from an earlier request must never be mistaken for the
    // answer to this one.
    QString error;
    const QString resultPath = ModelParseExchange::resultPath(m_projectId);
    if (QFileInfo::exists(resultPath) &&
        !ModelParseExchange::archiveResult(resultPath, false, &error)) {
        showFeedback(QStringLiteral("旧解析结果无法归档：") + error, true);
        return;
    }
    error.clear();
    if (!ModelParseExchange::writeRequest(request, &error)) {
        showFeedback(QStringLiteral("模型解析请求写入失败：") + error, true);
        return;
    }

    m_pendingResultSignature.clear();
    m_parseState = ModelParseState();
    m_parseState.status = QStringLiteral("requested");
    m_parseState.requestedAt = request.requestedAt;
    addLog(QStringLiteral("已关联项目“%1”、任务 %2，解析请求：%3；结果目录：%4")
               .arg(effectiveProjectName(), request.task,
                    QDir::toNativeSeparators(ModelParseExchange::requestPath(m_projectId)),
                    QDir::toNativeSeparators(ModelParseExchange::resultsDirectory())));
    refreshWorkInfo();
    const bool saved = autosave();
    if (connected) {
        showFeedback(saved ? QStringLiteral("已向模型解析程序发送项目关联信息，等待结果回传")
                           : QStringLiteral("已启动模型解析，但项目未能保存，重启后关联可能丢失"),
                     !saved);
        emit modelParsingRequested();
    } else {
        showFeedback(saved ? QStringLiteral("解析请求已保存；外部模型解析程序未接入，可手动导入结果")
                           : QStringLiteral("解析请求已写入，但项目未能保存；可手动导入结果"),
                     true);
    }
}

bool MainWindow::importModelParseResult(const QString &path, QString *error)
{
    QString message;
    const auto fail = [error](const QString &text) {
        if (error) *error = text;
        return false;
    };
    ModelParseExchange::Result result;
    if (!ModelParseExchange::readResult(path, &result, &message))
        return fail(message);
    if (!m_projectId.isEmpty() && !result.projectId.isEmpty() &&
        result.projectId != m_projectId)
        return fail(QStringLiteral("解析结果属于其他项目"));
    const QString task = m_reportDialog->taskId().trimmed();
    if (!result.task.isEmpty() && result.task != task)
        return fail(QStringLiteral("解析结果的任务编号与当前任务不一致"));
    const QString board = m_reportDialog->boardId().trimmed();
    if (!board.isEmpty() && !result.board.isEmpty() && result.board != board)
        return fail(QStringLiteral("解析结果的板件编号与当前任务不一致"));
    if (m_parseImporting &&
        (result.document.value("schema") != QStringLiteral("smartfill-model-result-v1") ||
         result.projectId != m_projectId || result.task != task ||
         (!board.isEmpty() && result.board != board)))
        return fail(QStringLiteral("自动回传必须提供匹配的项目、任务及板件编号"));
    // A parser may echo the model file relative to its own result file.
    QJsonObject holes = result.document;
    const QString suppliedModel = holes.value("modelFile").toString().trimmed();
    if (!suppliedModel.isEmpty() && QFileInfo(suppliedModel).isRelative()) {
        const QString resolved = QFileInfo(path).absoluteDir().absoluteFilePath(suppliedModel);
        if (QFileInfo(resolved).isFile()) holes["modelFile"] = resolved;
    }
    if (!applyHoleResult(holes, &message, false))
        return fail(message);

    const QString requestedAt =
        m_parseState.status == QStringLiteral("requested") ? m_parseState.requestedAt : QString();
    m_parseState = ModelParseState();
    m_parseState.status = QStringLiteral("imported");
    m_parseState.requestedAt = requestedAt;
    m_parseState.completedAt = result.producedAt.isEmpty()
        ? QDateTime::currentDateTime().toString(Qt::ISODate)
        : result.producedAt;
    m_parseState.pointCount = result.document.value("points").toArray().size();
    return true;
}

void MainWindow::importModelParseResultFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入模型解析结果"), ModelParseExchange::resultsDirectory(),
        QStringLiteral("模型解析结果 (*.json);;所有文件 (*)"));
    if (path.isEmpty()) return;
    QString error;
    if (!importModelParseResult(path, &error)) {
        showFeedback(QStringLiteral("模型解析结果未导入：") + error, true);
        addLog(QStringLiteral("模型解析结果未导入：") + error, QStringLiteral("WARN"));
        return;
    }
    refreshWorkInfo();
    const bool saved = autosave();
    const auto message = QStringLiteral("已导入模型解析结果：%1 个孔位")
                             .arg(m_parseState.pointCount);
    showFeedback(saved ? message : message + QStringLiteral("（项目未保存）"), !saved);
    addLog(message);
}

void MainWindow::pollModelParseResult()
{
    if (m_restoring || m_parseImporting || m_recognizing || m_capturePending || m_editRoute ||
        taskInProgress() || !m_parseState.pending() || m_projectId.isEmpty())
        return;
    const QString path = ModelParseExchange::resultPath(m_projectId);
    const QFileInfo info(path);
    if (!info.isFile()) return;
    // Wait for one more period with an unchanged size and timestamp so that a
    // half-written file is not rejected as invalid JSON.
    const QString signature = QString::number(info.size()) + QLatin1Char(':') +
                              QString::number(info.lastModified().toMSecsSinceEpoch());
    if (signature != m_pendingResultSignature) {
        m_pendingResultSignature = signature;
        return;
    }
    // Importing reads the image through a nested event loop; guard against a
    // second timer tick entering the same import.
    QScopedValueRollback<bool> importing(m_parseImporting, true);
    QString error;
    const ModelParseState requestedState = m_parseState;
    if (importModelParseResult(path, &error)) {
        // Persist the imported task before removing the result file, otherwise
        // a crash in between would leave a pending request with no result.
        refreshWorkInfo();
        const bool saved = autosave();
        if (saved) {
            QString archiveError;
            ModelParseExchange::archiveResult(path, true, &archiveError);
        } else {
            m_parseState = requestedState;
            refreshWorkInfo();
            addLog(QStringLiteral("模型解析结果已导入，但项目未能保存；结果文件保留以便重启后重试"),
                   QStringLiteral("WARN"));
        }
        const auto message = QStringLiteral("已接收模型解析结果：%1 个孔位")
                                 .arg(m_parseState.pointCount);
        showFeedback(saved ? message : message + QStringLiteral("（项目未保存）"), !saved);
        addLog(message);
        return;
    }

    m_pendingResultSignature.clear();
    m_parseState.status = QStringLiteral("failed");
    m_parseState.message = error;
    refreshWorkInfo();
    const bool saved = autosave();
    if (saved) {
        QString archiveError;
        ModelParseExchange::archiveResult(path, false, &archiveError);
    }
    showFeedback(QStringLiteral("模型解析结果未接收：") + error, true);
    addLog(QStringLiteral("模型解析结果未接收：") + error, QStringLiteral("WARN"));
}

QWidget *MainWindow::createLogPanel()
{
    QGroupBox *group = new QGroupBox(QStringLiteral("实时反馈 / 操作日志"));
    group->setMinimumHeight(112);
    group->setMaximumHeight(142);
    QVBoxLayout *layout = new QVBoxLayout(group);
    layout->setContentsMargins(8, 10, 8, 7);
    layout->setSpacing(4);

    QHBoxLayout *topRow = new QHBoxLayout;
    QLabel *hint = new QLabel(QStringLiteral("所有操作均在此处反馈，报警和异常会同步改变顶部状态。"));
    hint->setObjectName(QStringLiteral("logHint"));
    topRow->addWidget(hint);
    topRow->addStretch();
    topRow->addWidget(createButton(QStringLiteral("清空日志"), QStringLiteral("mini")));
    topRow->addWidget(createButton(QStringLiteral("导出日志"), QStringLiteral("mini")));
    layout->addLayout(topRow);

    m_logView = new QPlainTextEdit;
    m_logView->setReadOnly(true);
    m_logView->setMaximumBlockCount(500);
    layout->addWidget(m_logView);
    return group;
}

QPushButton *MainWindow::createButton(const QString &text, const QString &role)
{
    QPushButton *button = new QPushButton(text);
    button->setCursor(Qt::PointingHandCursor);
    button->setProperty("role", role);
    button->setMinimumHeight(role == QStringLiteral("mini") ? 26 : 32);
    connect(button, &QPushButton::clicked, this, [this, text]() {
        handleAction(text);
    });
    return button;
}

void MainWindow::handleAction(const QString &action)
{
    if(action==QStringLiteral("查看坐标")){showCamCoordinates();return;}
    if(action==QStringLiteral("显示轨迹")){m_overallCanvas->toggleCamRoutes();return;}
    if(action==QStringLiteral("TCP测试连接")){showTcpIntegration();return;}
    if(action==QStringLiteral("保存项目")){
      const QString path=QFileDialog::getSaveFileName(this,QStringLiteral("保存项目"),QStringLiteral("填胶项目.json"),QStringLiteral("项目 (*.json)"));
      if(!path.isEmpty())saveProject(path);
      return;
    }
    if (action == QStringLiteral("打开项目")) {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开项目"), {},
                                                          QStringLiteral("项目 (*.json)"));
        if (!path.isEmpty() && autosave(true)) loadProject(path);
        return;
    }
    if (action == QStringLiteral("模型解析")) {
        requestModelParsing();
        return;
    }
    static const QStringList pageNames = {
        QStringLiteral("主监控"),
        QString(), QStringLiteral("参数设置"),
        QStringLiteral("质量检测"), QStringLiteral("数据中心"), QStringLiteral("项目管理"),
        QStringLiteral("状态监控"), QStringLiteral("任务管理")
    };
    const int pageIndex = pageNames.indexOf(action);
    if (pageIndex >= 0 && pageIndex != Planning && m_pages) {
        if (pageIndex == DataCenter) {
            if (!autosave()) return;
            static_cast<DataCenterPage *>(m_pages->widget(DataCenter))->showReports();
        }
        const bool saved = pageIndex != TaskManagement || autosave();
        showPage(pageIndex);
        if (saved) showFeedback(QStringLiteral("已进入“%1”页面").arg(action));
        return;
    }
    if (action == QStringLiteral("启动执行任务")) {
        startTask();
        return;
    }
    if (action == QStringLiteral("暂停任务")) {
        pauseTask();
        return;
    }
    if (action == QStringLiteral("停止任务")) {
        stopTask();
        return;
    }
    if (action == QStringLiteral("导出日志")) {
        static_cast<DataCenterPage *>(m_pages->widget(DataCenter))->showOperationRecords();
        showPage(DataCenter);
        showFeedback(QStringLiteral("请在数据中心点击“导出操作记录CSV”"));
        return;
    }
    if (action == QStringLiteral("放大")
        || action == QStringLiteral("缩小")
        || action == QStringLiteral("适应窗口")) {
        bool changed = false;
        if (action == QStringLiteral("放大")) {
            changed = m_overallCanvas->zoomPartition(1.25);
        } else if (action == QStringLiteral("缩小")) {
            changed = m_overallCanvas->zoomPartition(0.8);
        } else {
            changed = m_overallCanvas->resetPartitionZoom();
        }

        if (changed) {
            refreshPreviewFooter();
            showFeedback(QStringLiteral("孔位预览缩放：%1%")
                         .arg(m_overallCanvas->partitionZoomPercent()));
        } else {
            showFeedback(QStringLiteral("暂无可预览的蜂窝孔图像"), true);
        }
        return;
    }
    if (action == QStringLiteral("选择任务")) {
        if (canSwitchTask() && autosave(true))
            static_cast<TaskManagementPage *>(m_pages->widget(TaskManagement))->chooseTask(this,m_reportDialog->taskId());
        return;
    }
    if (action == QStringLiteral("补填") || action == QStringLiteral("清扫")) {
        sendTaskCommand(action == QStringLiteral("补填") ? "refill" : "clean");
        return;
    }
    if (action == QStringLiteral("新建项目")) {
        if (!canSwitchTask() || !autosave(true)) return;
        resetTaskContext();
        resetProjectAssociation();
        m_camPlan=CamPlan();
        static_cast<PathPlanningPage *>(m_pages->widget(Planning))->clearPreview();
        m_modelFile.clear();
        m_projectName.clear();
        refreshWorkInfo();
        showFeedback(QStringLiteral("已清空当前项目，等待模型解析或孔位数据"));
        addLog(QStringLiteral("新建空白项目，未指定板件编号与模型文件。"));
        refreshHolePreview();
        return;
    }
    if (action == QStringLiteral("清空日志")) {
        m_logView->clear();
        showFeedback(QStringLiteral("界面日志已清空"));
        return;
    }

    showFeedback(action + QStringLiteral("：尚未实现设备接口"), true);
    addLog(action + QStringLiteral("未下发实际指令。"), QStringLiteral("WARN"));
}

bool MainWindow::acceptExternalHoleResult(const QJsonObject &result, QString *error)
{
    return applyHoleResult(result, error, true);
}

// restartTask is false when a model parse result updates the holes of the
// project's current task. The task keeps its number and report draft instead of
// being replaced by a fresh one.
bool MainWindow::applyHoleResult(const QJsonObject &result, QString *error, bool restartTask)
{
    if (m_restoring || m_recognizing || m_capturePending || m_editRoute || taskInProgress()) {
        if (error) *error = QStringLiteral("当前任务正在处理，请稍后传入孔位数据");
        return false;
    }
    QString message;
    if (!QFileInfo(result.value("imagePath").toString()).isAbsolute()) {
        message = QStringLiteral("孔位数据必须提供原图的绝对路径");
    } else {
        auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
        auto *parameters = static_cast<ParameterPage *>(m_pages->widget(Parameters));
        QJsonObject modelParameters;
        if (result.contains("parameters") &&
            (!result.value("parameters").isObject() ||
             !parameters->modelParameterDocument(result.value("parameters").toObject(), &modelParameters, &message))) {
            if (error) *error = message.isEmpty() ? QStringLiteral("模型参数格式无效") : message;
            return false;
        }
        QJsonObject input = planning->snapshot();
        for (const auto &key : {"imagePath", "points", "path"})
            input.insert(key, result.value(key));
        for (const auto key : {"primaryPath","inserts","holeIds"}) {
            if (result.contains(key)) input[key] = result.value(key);
            else input.remove(key);
        }
        if (!modelParameters.isEmpty() && !parameters->allowParameterChanges(modelParameters,&message)) {
            if (error) *error = message;
            return false;
        }
        const QString suppliedModel = result.value("modelFile").toString().trimmed();
        bool newTask = false;
        auto saveIfChanged = [&](const QImage &image, const RecognitionResult &preview) {
            const auto previous = planning->previewResult();
            newTask = (!suppliedModel.isEmpty() && suppliedModel != m_modelFile) ||
                      preview.points != previous.points || preview.path != previous.path ||
                      image != planning->previewImage();
            if (!newTask || autosave(true)) return true;
            message = QStringLiteral("当前任务未能保存，已保留原任务及预览");
            return false;
        };
        if (planning->restore(input, &message, saveIfChanged)) {
            m_camPlan=CamPlan();
            if (newTask && restartTask) resetTaskContext();
            if (!modelParameters.isEmpty())
                parameters->applyDocument(modelParameters, &message);
            if (!suppliedModel.isEmpty() || (newTask && restartTask)) m_modelFile = suppliedModel;
            refreshHolePreview();
            refreshWorkInfo();
            if (error) error->clear();
            return true;
        }
    }
    if (error) *error = message;
    return false;
}

void MainWindow::resetTaskContext()
{
    if(m_tcpClient)m_tcpClient->resetTaskView();
    if(m_simClient)m_simClient->resetTask();
    if(m_overallCanvas)m_overallCanvas->resetCamProgress();
    resetCamera();
    refreshHolePreview();
    m_reportDialog->resetTask();
    m_lastResultDigest.clear();
    m_lastRejectedDigest.clear();
    clearTaskFeedback();
    static_cast<QualityPage *>(m_pages->widget(Quality))->setImages({}, {});
}

double MainWindow::refillThresholdMg() const
{
    return static_cast<ParameterPage *>(m_pages->widget(Parameters))->refillThresholdMg();
}

bool MainWindow::updateQualityInspection(const QString &taskId, const QImage &original,
                                         const QImage &detected, const QVector<double> &shortagesMg)
{
    if (taskId != m_reportDialog->taskId() || original.isNull() || detected.isNull()) return false;
    const double threshold = refillThresholdMg();
    int count = 0;
    for (double shortage : shortagesMg) {
        if (!std::isfinite(shortage) || shortage < 0) return false;
        if (shortage > threshold) ++count;
    }
    if (!m_reportDialog->setRefillHoleCount(threshold < 0 || shortagesMg.isEmpty() ? -1 : count)) return false;
    static_cast<QualityPage *>(m_pages->widget(Quality))->setImages(original, detected);
    return true;
}

void MainWindow::refreshHolePreview()
{
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    const QImage image = planning->previewImage();
    const auto result = planning->previewResult();
    if(!m_camPlan.isEmpty()){
        if(!m_overallCanvas->hasCamPlan() || m_overallCanvas->camDocument()!=m_camPlan.document)
            m_overallCanvas->setCamPlan(m_camPlan);
        finishRouteEdit(false);
        m_routeActions->hide();m_pixelLayerControls->hide();
        refreshPreviewFooter();
        return;
    }
    m_routeActions->show();m_pixelLayerControls->show();
    if(m_overallCanvas->hasCamPlan())m_overallCanvas->resetBoard();
    if (!m_cameraOpen && m_capture.isNull()) m_cameraCanvas->setImageData(image);
    if (m_overallCanvas->image()!=image) m_overallCanvas->setImageData(image);
    m_overallCanvas->applyRecognition(result);
    const auto plan = planning->snapshot();
    m_overallCanvas->setAnnotations(plan.value("primaryPath").toArray(), plan.value("inserts").toArray(),
                                    plan.value("holeIds").toArray());
    finishRouteEdit(false);
}

void MainWindow::refreshPreviewFooter()
{
    if(m_overallCanvas->hasCamPlan()){
        m_overallFooter->setText(QStringLiteral("%1 个区域 · %2/%3 选中埋件 · %4 平面 · 已填 %5/%2 · 模型坐标 mm\n%6")
            .arg(m_camPlan.zones.size()).arg(m_camPlan.selectedCount()).arg(m_camPlan.insertCount())
            .arg(m_camPlan.plane).arg(m_overallCanvas->camFilledCount()).arg(QFileInfo(m_camPlan.sourcePath).fileName()));
        return;
    }
    m_overallFooter->setText(m_overallCanvas->image().isNull()
        ? QStringLiteral("蜂窝孔状态：等待数据  |  缩放：100%")
        : QStringLiteral("候选孔位：%1  |  缩放：%2%")
              .arg(m_overallCanvas->points().size())
              .arg(m_overallCanvas->partitionZoomPercent()));
}

void MainWindow::exportReport()
{
    m_reportDialog->exec();
}

void MainWindow::exportSelectedReport(const QString &path, const QString &task, const QString &board)
{
    struct SavedReport { QJsonObject report; QString error; };
    const auto read = [path, task, board](const std::atomic_bool &) {
        SavedReport saved;
        const auto project = readProjectDocument(path, &saved.error);
        if (project.isEmpty()) return saved;
        saved.report = project.value("report").toObject();
        if (saved.report.value("task").toString().trimmed() != task ||
            saved.report.value("board").toString().trimmed() != board) {
            saved.error = QStringLiteral("记录已变更，请重新查询并选择任务");
            return saved;
        }
        resolveReportImages(&saved.report, QFileInfo(path).absoluteDir(), &saved.error);
        return saved;
    };
    SavedReport saved;
    if (!readInBackground(this, QStringLiteral("正在读取所选任务报告…"), read, &saved)) return;
    FillReportDialog preview(this, FillReportDialog::View::Archived);
    preview.reportExported = m_reportDialog->reportExported;
    if (!saved.error.isEmpty() || !preview.restore(saved.report, &saved.error)) {
        showFeedback(QStringLiteral("无法导出所选任务：") + saved.error, true);
        return;
    }
    preview.setWindowTitle(QStringLiteral("所选任务报告 · 板件 %1 · 任务 %2").arg(board, task));
    preview.exec();
}
void MainWindow::addLog(const QString &message, const QString &level)
{
    if (!m_logView) {
        return;
    }
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    const QString mode = m_deviceModeLabel->text();
    m_logView->appendPlainText(
        QStringLiteral("%1  [%2/%3]  %4").arg(stamp, mode, level, displayOperationMessage(message)));
    if (!appendTrialLog(level, message, mode))
        m_logView->appendPlainText(QStringLiteral("[错误] 本地记录保存失败，请检查存储权限和空间。"));
    QScrollBar *bar = m_logView->verticalScrollBar();
    if (bar) {
        bar->setValue(bar->maximum());
    }
}

void MainWindow::showFeedback(const QString &message, bool warning)
{
    setFeedback((warning ? QStringLiteral("⚠ ") : QStringLiteral("✓ ")) + message, warning);
    m_feedbackTimer->start();
}

void MainWindow::setFeedback(const QString &text, bool warning)
{
    m_feedbackLabel->setText(text);
    if (m_feedbackLabel->property("warning").toBool() == warning) return;
    m_feedbackLabel->setProperty("warning", warning);
    m_feedbackLabel->style()->unpolish(m_feedbackLabel);
    m_feedbackLabel->style()->polish(m_feedbackLabel);
}

void MainWindow::applyStyle()
{
    qApp->setStyleSheet(QStringLiteral(R"(
        QWidget {
            color: #24272b;
            background: #dfded9;
            font-family: "Microsoft YaHei";
            font-size: 9.5pt;
        }
        QWidget#appRoot {
            background: #cfcec8;
        }
        QWidget#header {
            background: #e7e6e1;
            border: 1px solid #989b9c;
        }
        QLabel#mainTitle {
            color: #1c4f90;
            font-size: 14pt;
            font-weight: 700;
        }
        QLabel#subtitle, QLabel#clock, QLabel#logHint, QLabel#viewFooter {
            color: #5d6268;
        }
        QLabel#preflightHint {
            color: #41484d;
            background: #eeeeea;
            border: 1px solid #a5a8a8;
            padding: 7px;
        }
        QLabel#projectBadge, QLabel#demoMode {
            color: #243e60;
            background: #e9e9e5;
            border: 1px solid #999d9f;
            padding: 5px 9px;
        }
        QLabel#feedback {
            color: #176838;
            background: #e5eee7;
            border: 1px solid #7f9f88;
            padding: 5px 10px;
            font-weight: 700;
        }
        QLabel#feedback[warning="true"] {
            color: #a0222e;
            background: #f4e3e3;
            border-color: #bb777d;
        }
        QWidget#quickToolbar {
            background: #d8d8d4;
            border: 1px solid #9a9d9e;
        }
        QGroupBox {
            background: #e8e7e2;
            border: 1px solid #989c9f;
            margin-top: 10px;
            padding-top: 5px;
            font-weight: 700;
            color: #254f83;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 4px;
            background: #dfded9;
        }
        QLabel[caption="true"] {
            color: #464b50;
        }
        QLabel[value="true"] {
            color: #164f9c;
            font-family: Consolas;
            font-weight: 700;
        }
        QLabel#connectionState {
            font-weight: 700;
        }
        QLabel#systemState {
            font-family: Consolas;
        }
        QLabel#lampCaption {
            color: #3e4449;
            font-size: 9pt;
        }
        QPushButton {
            color: #22262a;
            background: #e7e7e4;
            border: 1px solid #8d9295;
            padding: 5px 8px;
        }
        QPushButton:hover {
            background: #d7e6f2;
            border-color: #4d7ba2;
        }
        QPushButton:pressed {
            background: #bed4e5;
            padding-top: 6px;
        }
        QPushButton[role="primary"] {
            color: #173b5d;
            background: #cbddea;
            border: 1px solid #557b9b;
            font-weight: 700;
        }
        QPushButton[role="danger"] {
            color: #b2212e;
            background: #eee9e6;
            border: 2px solid #b64952;
        }
        QPushButton[role="danger"]:hover {
            background: #f4dfe0;
        }
        QPushButton[role="warning"] {
            color: #6d5010;
            background: #eee6ce;
            border-color: #a68a48;
        }
        QPushButton[role="toolbar"] {
            background: #e3e3df;
            padding: 5px 11px;
        }
        QPushButton[role="mini"] {
            font-size: 8.5pt;
            padding: 3px 6px;
        }
        QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
            color: #202428;
            background: #ffffff;
            border: 1px solid #858a8d;
            min-height: 24px;
            padding: 2px 5px;
            selection-background-color: #7eabd0;
        }
        QPushButton:disabled, QDoubleSpinBox:disabled {
            color: #72777a;
            background: #e3e3df;
            border-color: #b5b8b8;
        }
        QProgressBar {
            color: #202428;
            background: #f4f4f1;
            border: 1px solid #888d90;
            text-align: center;
            min-height: 18px;
        }
        QProgressBar::chunk {
            background: #3a83b8;
        }
        QPlainTextEdit {
            color: #202428;
            background: #f7f7f4;
            border: 1px solid #8d9295;
            font-family: Consolas, "Microsoft YaHei";
            font-size: 9pt;
        }
        QScrollBar:vertical {
            background: #dadad6;
            width: 11px;
        }
        QScrollBar::handle:vertical {
            background: #a5a8aa;
            min-height: 22px;
        }
        QToolTip {
            color: #202428;
            background: #fffde8;
            border: 1px solid #777b7d;
        }
    )"));
}




QString MainWindow::autosavePath() const {return QFileInfo(trialLogPath()).absolutePath()+QStringLiteral("/current-project.json");}
bool MainWindow::autosave(bool verifyAssets)
{
    if (m_restoring || !m_reportDialog) return true;
    const QDir projectDir(QFileInfo(autosavePath()).absolutePath());
    const QString inbox = projectDir.filePath(QStringLiteral("results"));
    QDir().mkpath(inbox);
    const QString resultName = QString::fromLatin1(QCryptographicHash::hash(
        m_reportDialog->taskId().toUtf8(), QCryptographicHash::Sha256).toHex()) + QStringLiteral(".json");
    QFile incoming(QDir(inbox).filePath(resultName));
    constexpr qint64 maxResultBytes = 1024 * 1024;
    if (incoming.size() <= maxResultBytes && incoming.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = incoming.read(maxResultBytes + 1);
        const QByteArray digest = QCryptographicHash::hash(
            m_reportDialog->boardId().toUtf8() + bytes,
            QCryptographicHash::Sha256);
        if (digest != m_lastResultDigest) {
            const auto result = QJsonDocument::fromJson(bytes);
            QString error;
            if (bytes.size() <= maxResultBytes && result.isObject() &&
                m_reportDialog->importResults(result.object(), &error, inbox,
                                              FillReportDialog::ImportMode::Inbox)) {
                m_lastResultDigest = digest;
                m_lastRejectedDigest.clear();
                showFeedback(QStringLiteral("已自动接收本任务设备结果，报告已更新"));
            } else if (m_lastRejectedDigest != digest) {
                m_lastRejectedDigest = digest;
                showFeedback(QStringLiteral("结果未接收：") +
                    (error.isEmpty() ? QStringLiteral("JSON 不完整、格式无效或文件过大") : error), true);
            }
        }
    }
    if (!saveProject(autosavePath(), false, verifyAssets)) return false;
    refreshWorkInfo();
    receiveArchivedResult(inbox, resultName);
    return true;
}

void MainWindow::receiveArchivedResult(const QString &inbox, const QString &activeName)
{
    // Advance incrementally so a backlog cannot monopolize a single timer tick.
    if (!m_inboxIterator || !m_inboxIterator->hasNext())
        m_inboxIterator.reset(new QDirIterator(inbox, {QStringLiteral("*.json")}, QDir::Files));
    const QDir directory(QFileInfo(autosavePath()).absolutePath());
    while (m_inboxIterator->hasNext()) {
        QFile incoming(m_inboxIterator->next());
        const QString name = m_inboxIterator->fileName();
        if (name == activeName) continue;
        if (name.size() != 69 || !incoming.open(QIODevice::ReadOnly) || incoming.size() > 1024 * 1024) return;
        const auto result = QJsonDocument::fromJson(incoming.read(1024 * 1024 + 1)).object();
        const auto task = result.value("task").toString();
        const auto key = QCryptographicHash::hash(task.toUtf8(), QCryptographicHash::Sha256).toHex();
        if (task.isEmpty() || name != QString::fromLatin1(key) + QStringLiteral(".json")) return;
        QFile history(directory.filePath(QStringLiteral("task-") + name));
        if (!history.open(QIODevice::ReadOnly) || history.size() > maxProjectBytes) return;
        auto project = QJsonDocument::fromJson(history.readAll()).object();
        history.close();
        const auto previous = project.value("report").toObject();
        if (project.value("schema") != QStringLiteral("smartfill-project-v1") ||
            previous.value("task") != task) return;
        const auto fingerprint = QCryptographicHash::hash(QJsonDocument(result).toJson(QJsonDocument::Compact),
                                                          QCryptographicHash::Sha256).toHex();
        if (previous.value("resultFingerprint").toString() == QString::fromLatin1(fingerprint)) return;
        FillReportDialog archived;
        QString error;
        if (!archived.restore(previous, &error) ||
            !archived.importResults(result, &error, inbox, FillReportDialog::ImportMode::Inbox)) return;
        auto report = archived.snapshot();
        if (result.contains("finalImages")) {
            QJsonArray images;
            if (!archiveReportImages(directory, report, &images, &error)) {
                showFeedback(error, true);
                return;
            }
            report["finalImages"] = images;
        }
        project["report"] = report;
        const auto payload = QJsonDocument(project).toJson();
        if (payload.size() > maxProjectBytes || !writeAtomically(history.fileName(), payload)) {
            showFeedback(QStringLiteral("历史任务结果保存失败，将重新接收"), true);
            return;
        }
        addLog(QStringLiteral("已补收历史任务的设备结果：") + task);
        return;
    }
}

void MainWindow::exportProject()
{
    const auto directory = QFileDialog::getExistingDirectory(this, QStringLiteral("选择项目导出目录"));
    if (directory.isEmpty()) return;
    QDir destination(directory);
    const QString name = QStringLiteral("填胶项目_%1").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz"));
    QTemporaryDir staging(destination.filePath(QStringLiteral(".smartfill-XXXXXX")));
    if (!staging.isValid()) {
        showFeedback(QStringLiteral("无法在目标目录创建项目"), true);
        return;
    }
    if (!saveProject(QDir(staging.path()).filePath(QStringLiteral("项目.json")), true)) return;
    if (!destination.rename(QFileInfo(staging.path()).fileName(), name)) {
        showFeedback(QStringLiteral("无法完成项目导出，请检查目标目录"), true);
        return;
    }
    staging.setAutoRemove(false);
    QMessageBox::information(this, QStringLiteral("项目导出完成"), destination.filePath(name));
}

void MainWindow::exportFiles()
{
    const auto files = QFileDialog::getOpenFileNames(this, QStringLiteral("选择需要导出的文件"));
    if (files.isEmpty()) return;
    const auto directory = QFileDialog::getExistingDirectory(this, QStringLiteral("选择文件导出目录"));
    if (directory.isEmpty()) return;
    const QDir destination(directory);
    QStringList failed;
    for (const auto &source : files) {
        const QString name = QFileInfo(source).fileName();
        if (!QFile::copy(source, destination.filePath(name))) failed.append(name);
    }
    if (failed.isEmpty()) {
        showFeedback(QStringLiteral("已导出 %1 个文件").arg(files.size()));
    } else {
        QMessageBox::warning(this, QStringLiteral("文件导出结果"),
            QStringLiteral("已导出 %1 个文件。以下文件因同名或读写失败未导出：\n%2")
                .arg(files.size() - failed.size()).arg(failed.join(QLatin1Char('\n'))));
    }
}

bool MainWindow::saveProject(const QString &path, bool exporting, bool verifyAssets)
{
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    auto plan = planning->snapshot();
    if (!PathPlanningPage::validSettings(plan)) {
        showFeedback(QStringLiteral("保存失败：识别参数无效，请检查最小和最大面积"), true);
        return false;
    }

    const bool automatic = path == autosavePath();
    if (automatic && m_recoveryPending) {
        const QString backup = path + QStringLiteral(".recovery-") + QUuid::createUuid().toString(QUuid::Id128);
        if (QFileInfo::exists(path) && !QFile::rename(path, backup)) {
            showFeedback(QStringLiteral("原草稿无法备份，已暂停覆盖。请检查目录权限。"), true);
            return false;
        }
        m_recoveryPending = false;
    }
    const QDir projectDir(QFileInfo(path).absolutePath());
    QString projectName = m_projectName.trimmed();
    if (projectName.isEmpty() && !automatic && !exporting)
        projectName = QFileInfo(path).completeBaseName();
    if (!ModelParseExchange::isSafeProjectId(m_projectId))
        m_projectId = QUuid::createUuid().toString(QUuid::Id128);
    auto report = m_reportDialog->snapshot();
    auto parameters = static_cast<ParameterPage *>(m_pages->widget(Parameters))->buildDocument();
    QJsonObject document{{"schema", "smartfill-project-v1"}, {"projectId", m_projectId},
                         {"parse", parseStateDocument()},
                         {"projectName", projectName},
                         {"modelFile", m_modelFile}, {"report", report},
                         {"parameters", parameters}, {"planning", plan}};
    if(!m_camPlan.isEmpty())document["camPlanning"]=QJsonObject{{"document",m_camPlan.document},{"sourceName",QFileInfo(m_camPlan.sourcePath).fileName()}};
    QString historyPath;
    bool unchanged = false;
    if (automatic) {
        historyPath = taskArchivePath(projectDir, m_reportDialog->taskId());
        unchanged = document == m_lastSaved &&
                    QFileInfo(path).isFile() && QFileInfo(historyPath).isFile();
        if (unchanged && !verifyAssets) return true;
        if (unchanged) {
            unchanged = fileMatches(path, m_lastSavedPayloadHash) &&
                        fileMatches(historyPath, m_lastSavedPayloadHash);
        }
    }

    if (!QDir().mkpath(projectDir.absolutePath())) {
        showFeedback(QStringLiteral("无法创建项目目录"), true);
        return false;
    }
    const QFileInfo model(m_modelFile);
    if (exporting && model.isAbsolute()) {
        if (!model.isFile()) {
            showFeedback(QStringLiteral("项目模型文件缺失：") + model.fileName(), true);
            return false;
        }
        const auto relative = QStringLiteral("model/") + model.fileName();
        if (!projectDir.mkpath(QStringLiteral("model")) ||
            !QFile::copy(model.absoluteFilePath(), projectDir.filePath(relative))) {
            showFeedback(QStringLiteral("项目模型文件复制失败"), true);
            return false;
        }
        document["modelFile"] = relative;
    }

    if (!plan.value("imagePath").toString().isEmpty()) {
        const QByteArray &bytes = planning->imageAsset();
        const QByteArray hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        const QString relative = QStringLiteral("project-images/") + QString::fromLatin1(hash.toHex()) + QStringLiteral(".img");
        QBuffer source;
        source.setData(bytes);
        if (bytes.isEmpty() || !source.open(QIODevice::ReadOnly) ||
            !ensureProjectAsset(projectDir, relative, source, hash)) {
            showFeedback(QStringLiteral("项目图像备份失败，请检查图像和存储目录"), true);
            return false;
        }
        plan["imagePath"] = relative;
    }

    QJsonArray imageRefs;
    QString imageError;
    if (!archiveReportImages(projectDir, report, &imageRefs, &imageError)) {
        showFeedback(imageError, true);
        return false;
    }
    if (unchanged) return true;

    report["finalImages"] = imageRefs;
    parameters["saved_at"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    document["report"] = report;
    document["parameters"] = parameters;
    document["planning"] = plan;
    const QByteArray payload = QJsonDocument(document).toJson();
    if (payload.size() > maxProjectBytes) {
        showFeedback(QStringLiteral("项目数据超过 4 MB，无法保存"), true);
        return false;
    }
    if (automatic && !writeAtomically(historyPath, payload)) {
        showFeedback(QStringLiteral("任务历史保存失败，请检查目录权限和磁盘空间"), true);
        return false;
    }
    if (!writeAtomically(path, payload)) {
        showFeedback(QStringLiteral("项目保存失败，请检查目录权限和磁盘空间"), true);
        return false;
    }

    if (automatic) {
        if (!imageRefs.isEmpty()) {
            QStringList savedImages;
            for (const auto &image : imageRefs)
                savedImages.append(projectDir.absoluteFilePath(image.toString()));
            m_reportDialog->setFinalImages(savedImages);
        }
        parameters.remove("saved_at");
        document["parameters"] = parameters;
        document["report"] = m_reportDialog->snapshot();
        document["planning"] = planning->snapshot();
        m_lastSaved = document;
        m_lastSavedPayloadHash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    } else if (!exporting) {
        m_projectName = projectName;
        refreshWorkInfo();
        showFeedback(QStringLiteral("项目已保存（请连同 project-images 文件夹保留）"));
    }
    return true;
}

bool MainWindow::loadProject(const QString &path, const QString &selectedTask, const QString &selectedBoard)
{
    if (m_restoring || !canSwitchTask()) return false;
    QScopedValueRollback<bool> restoring(m_restoring, true);
    QString error;
    const auto project = readProjectDocument(path, &error);
    if (project.isEmpty()) {
        showFeedback(error, true);
        return false;
    }

    auto failed = [this](const QString &error) {
        showFeedback(QStringLiteral("恢复失败，当前任务保持不变：") + error, true);
        return false;
    };
    const auto identity = project.value("report").toObject();
    const auto task = identity.value("task").toString();
    if (!selectedTask.isEmpty() &&
        (task.trimmed() != selectedTask || identity.value("board").toString().trimmed() != selectedBoard))
        return failed(QStringLiteral("任务记录已变更，请刷新后重新选择"));
    bool cancelled = false;
    if (path == autosavePath() && selectedTask.isEmpty() && !task.isEmpty()) {
        // The archive commits first. An interruption can leave the restart file one save behind.
        const auto archivePath = taskArchivePath(QFileInfo(path).absoluteDir(), task);
        const auto archive = readProjectDocument(archivePath, &error);
        if (archive != project && QFileInfo::exists(archivePath)) {
            if (archive.value("report").toObject().value("task").toString() == task) {
                if (applySavedProject(archive, path, error, cancelled)) return true;
                if (cancelled) return failed(error);
            } else if (!archive.isEmpty()) {
                error = QStringLiteral("归档任务编号不匹配");
            }
            const auto backup = archivePath + ".recovery-" + QUuid::createUuid().toString(QUuid::Id128);
            if (!QFile::copy(archivePath, backup)) return failed(QStringLiteral("无法备份异常任务归档"));
            addLog(QStringLiteral("任务归档校验失败，已备份并尝试恢复草稿：") + error, QStringLiteral("WARN"));
        }
    }
    error.clear();
    if (applySavedProject(project, path, error, cancelled)) return true;
    return failed(error);
}

bool MainWindow::applySavedProject(const QJsonObject &project, const QString &path, QString &error, bool &cancelled)
{
    CamPlan restoredCam;
    if(project.contains("camPlanning")){
        const auto cam=project.value("camPlanning").toObject();
        if(!CamPlan::parse(cam.value("document").toObject(),&restoredCam,&error))return false;
        restoredCam.sourcePath=cam.value("sourceName").toString();
    }
    const QFileInfo projectFile(path);
    const QDir projectDir(projectFile.absolutePath());
    auto plan = project.value("planning").toObject();
    const auto imagePath = plan.value("imagePath").toString();
    if (!imagePath.isEmpty()) plan["imagePath"] = projectDir.absoluteFilePath(imagePath);

    auto report = project.value("report").toObject();
    if (!resolveReportImages(&report, projectDir, &error)) return false;

    // Validate all input before switching to the loaded task.
    FillReportDialog reportCheck;
    auto *parameters = static_cast<ParameterPage *>(m_pages->widget(Parameters));
    auto *planning = static_cast<PathPlanningPage *>(m_pages->widget(Planning));
    const auto parameterData = project.value("parameters").toObject();
    if (!reportCheck.restore(report, &error) || !parameters->applyDocument(parameterData, &error, true))
        return false;
    const auto archiveDir = QFileInfo(autosavePath()).absoluteDir();
    const auto archivePath = taskArchivePath(archiveDir, report.value("task").toString());
    const bool fromArchive = projectFile.absoluteFilePath()==autosavePath() ||
                             projectFile.absoluteFilePath()==archivePath;
    if (!fromArchive && !parameters->allowParameterChanges(parameterData,&error)) {
        if (!parameters->unlockParameters()) return false;
        parameters->lockParameters();
        error.clear();
    }
    if (!planning->restore(plan, &error, {}, &cancelled)) return false;

    if(m_tcpClient)m_tcpClient->resetTaskView();
    if(m_simClient)m_simClient->resetTask();
    m_overallCanvas->resetCamProgress();
    m_camPlan=restoredCam;
    resetCamera();
    parameters->applyDocument(parameterData, &error);
    m_reportDialog->restore(report, &error);
    static_cast<QualityPage *>(m_pages->widget(Quality))->setImages({}, {});
    m_modelFile = project.value("modelFile").toString();
    if (!m_modelFile.isEmpty() && QFileInfo(m_modelFile).isRelative()
        && QFileInfo(projectDir.absoluteFilePath(m_modelFile)).isFile()) {
        m_modelFile = projectDir.absoluteFilePath(m_modelFile);
    }
    m_projectName = project.value("projectName").toString();
    if (m_projectName.isEmpty() && path != autosavePath()) m_projectName = projectFile.completeBaseName();
    m_projectId = project.value("projectId").toString();
    const bool hadProjectId = ModelParseExchange::isSafeProjectId(m_projectId);
    if (!hadProjectId) m_projectId = QUuid::createUuid().toString(QUuid::Id128);
    m_parseState = ModelParseState();
    const auto parse = project.value("parse").toObject();
    const auto parseStatus = parse.value("status").toString();
    if (parseStatus == QStringLiteral("requested") || parseStatus == QStringLiteral("imported") ||
        parseStatus == QStringLiteral("failed")) {
        m_parseState.status = parseStatus;
        m_parseState.requestedAt = parse.value("requestedAt").toString();
        m_parseState.completedAt = parse.value("completedAt").toString();
        m_parseState.pointCount = parse.value("pointCount").toInt(0);
        m_parseState.message = parse.value("message").toString();
    }
    // A pending request cannot be resumed without its exchange file name.
    if (m_parseState.pending() && !hadProjectId) m_parseState = ModelParseState();
    m_pendingResultSignature.clear();
    clearTaskFeedback();
    refreshWorkInfo();
    refreshHolePreview();
    m_lastSaved = {};
    m_lastSavedPayloadHash.clear();
    m_lastResultDigest.clear();
    m_lastRejectedDigest.clear();
    showFeedback(QStringLiteral("已恢复任务、参数和报告；设备不会自动运行"));
    return true;
}
