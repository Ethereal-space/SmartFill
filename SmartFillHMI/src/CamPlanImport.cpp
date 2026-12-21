#include "MainWindow.h"
#include "TcpDataClient.h"
#include "BoardCanvas.h"
#include "WorkflowPages.h"
#include <QDialog>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QHeaderView>
#include <QVBoxLayout>
#include <QStackedWidget>
#include <QCryptographicHash>

bool MainWindow::importCamPlanningFile(const QString &path, QString *error)
{
    if (!canSwitchTask()) {
        if (error) *error = QStringLiteral("请先停止坐标发送，再切换规划");
        return false;
    }
    CamPlan candidate; QString message;
    if (!CamPlan::readFile(path, &candidate, &message)) {
        if (error) *error = message;
        return false;
    }
    // Persist the outgoing task before committing any state from the new document.
    if (!autosave(true)) {
        if (error) *error = QStringLiteral("当前任务无法保存，未切换规划；请检查数据目录和参数");
        return false;
    }
    resetTaskContext();
    static_cast<PathPlanningPage *>(m_pages->widget(Planning))->clearPreview();
    m_camPlan = candidate;
    m_parseState=ModelParseState();
    m_parseState.status=QStringLiteral("imported");
    m_parseState.completedAt=QDateTime::currentDateTime().toString(Qt::ISODate);
    m_parseState.pointCount=candidate.selectedCount();
    m_parseState.message=QStringLiteral("已导入 CAM V3.0 语义规划");
    m_pendingResultSignature.clear();
    m_modelFile = QFileInfo(candidate.sourceModel).fileName(); // Descriptive name, not a local IGS path.
    refreshWorkInfo();
    refreshHolePreview();
    showPage(Dashboard);
    message = QStringLiteral("已导入 %1 个区域、%2 个选中埋件；保留模型 XYZ，未下发运动指令")
        .arg(candidate.zones.size()).arg(candidate.selectedCount());
    addLog(QStringLiteral("选择任务：%1；方案 %2；按区域数组和区内访问顺序读取。")
        .arg(candidate.sourcePath, candidate.scanMode));
    if (!autosave()) message += QStringLiteral("；新规划尚未成功保存，请手动保存项目");
    showFeedback(message);
    if (error) error->clear();
    return true;
}

void MainWindow::chooseCamPlanningFile()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择任务：CAM V3.0 规划 JSON"),
        m_camPlan.sourcePath, QStringLiteral("路径规划 JSON (*.json)"));
    if (path.isEmpty()) return;
    QString error;
    if (!importCamPlanningFile(path, &error)) {
        showFeedback(QStringLiteral("规划未导入：") + error, true);
        addLog(QStringLiteral("规划文件被拒绝：%1；%2").arg(path,error), QStringLiteral("WARN"));
    }
}

void MainWindow::showCamCoordinates()
{
    if (m_camPlan.isEmpty()) { showFeedback(QStringLiteral("请先点击“选择任务”，导入 CAM V3.0 规划 JSON"),true); return; }
    QDialog dialog(this); dialog.setWindowTitle(QStringLiteral("访问坐标表 — 模型坐标，非运动卡目标")); dialog.resize(1080,650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral("模型：%1　平面：%2　单位：mm\n保留选中埋件的原始三维中心，区域按文件顺序，区内按访问序号。几何中心 Z 与工作高度不同；标定和工具偏移尚未应用。")
        .arg(m_camPlan.sourceModel,m_camPlan.plane)); hint->setWordWrap(true); layout->addWidget(hint);
    const auto rows = m_camPlan.orderedCoordinates();
    auto *table = new QTableWidget(rows.size(),8,&dialog);
    table->setHorizontalHeaderLabels({QStringLiteral("访问序号"),QStringLiteral("区域"),QStringLiteral("埋件编号"),
        QStringLiteral("区内顺序"),QStringLiteral("模型X / mm"),QStringLiteral("模型Y / mm"),QStringLiteral("模型Z / mm"),QStringLiteral("源工作高度 / mm")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSortingEnabled(false); table->verticalHeader()->setVisible(false); table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (int r=0;r<rows.size();++r) {
        const auto row=rows[r].toObject();
        const QStringList values{QString::number(row.value("sequence").toInt()),row.value("zoneName").toString(),row.value("insertId").toString(),
            QString::number(row.value("visitOrder").toInt()),QString::number(row.value("x").toDouble(),'g',15),
            QString::number(row.value("y").toDouble(),'g',15),QString::number(row.value("z").toDouble(),'g',15),
            m_camPlan.hasWorkHeight?QString::number(m_camPlan.workHeight,'g',15):QStringLiteral("未提供")};
        for(int c=0;c<values.size();++c) table->setItem(r,c,new QTableWidgetItem(values[c]));
    }
    layout->addWidget(table,1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close,&dialog);
    auto *save = buttons->addButton(QStringLiteral("导出坐标 JSON"),QDialogButtonBox::ActionRole);
    connect(save,&QPushButton::clicked,&dialog,[this,&dialog,rows] {
        const auto path=QFileDialog::getSaveFileName(&dialog,QStringLiteral("导出模型坐标（尚未标定）"),QStringLiteral("模型访问坐标.json"),QStringLiteral("JSON (*.json)"));
        if(path.isEmpty())return;
        const auto digest=QCryptographicHash::hash(QJsonDocument(m_camPlan.document).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
        const QJsonObject output{{"schema","smartfill-model-coordinates-v1"},{"coordinateFrame","model"},{"unit","mm"},
            {"machineTargetReady",false},{"sourceModel",m_camPlan.sourceModel},{"plane",m_camPlan.plane},{"scanPlanMode",m_camPlan.scanMode},
            {"sourceDocumentSha256",QString::fromLatin1(digest)},{"orderPolicy","work_zones array, then visit_order_in_zone"},{"coordinates",rows}};
        const auto bytes=QJsonDocument(output).toJson();QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit()) showFeedback(QStringLiteral("坐标文件导出失败"),true);
        else {showFeedback(QStringLiteral("已导出原始模型坐标，尚未转换为运动目标"));addLog(QStringLiteral("导出模型坐标：")+path);}
    });
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(buttons); dialog.exec();
}
