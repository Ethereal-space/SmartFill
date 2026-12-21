#include "WorkflowPages.h"
#include "BackgroundRead.h"
#include "BoardCanvas.h"
#include "TrialLog.h"

#include <QComboBox>
#include <QCryptographicHash>
#include <QColor>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHash>
#include <QInputDialog>
#include <QHideEvent>
#include <QRandomGenerator>
#include <QSettings>
#include <QtNetwork/qpassworddigestor.h>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QTableView>
#include <QAbstractTableModel>
#include <QTabWidget>
#include <QTextStream>
#include <QVBoxLayout>

#include <cmath>
#include <algorithm>
#include <QBuffer>

namespace {

class RecordModel : public QAbstractTableModel
{
public:
    RecordModel(QStringList columns, QObject *parent)
        : QAbstractTableModel(parent), headers(columns) {}
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : rows.size(); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : headers.size(); }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || role != Qt::DisplayRole) return {};
        return rows.at(index.row()).at(index.column());
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole) return headers.value(section);
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    void replace(QVector<QStringList> values) {
        beginResetModel();
        rows.swap(values);
        endResetModel();
    }
    const QStringList headers;
    QVector<QStringList> rows;
};

QTableView *recordTable(const QStringList &columns)
{
    auto *view = new QTableView;
    view->setModel(new RecordModel(columns, view));
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    view->verticalHeader()->hide();
    return view;
}

QPushButton *pageButton(const QString &text, const QString &role = QString())
{
    QPushButton *button = new QPushButton(text);
    button->setProperty("role", role);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(role == QStringLiteral("primary") ? 38 : 32);
    return button;
}

QDoubleSpinBox *numberBox(double minimum, double maximum,
                          double value, int decimals,
                          const QString &suffix)
{
    QDoubleSpinBox *box = new QDoubleSpinBox;
    box->setRange(minimum, maximum);
    box->setDecimals(decimals);
    box->setValue(value);
    box->setSuffix(suffix);
    box->setMinimumWidth(150);
    return box;
}

QLabel *pageTitle(const QString &title, const QString &description)
{
    QLabel *label = new QLabel(
        QStringLiteral("<b style='font-size:16px;color:#1c4f90'>%1</b>"
                       "<br><span style='color:#62686c'>%2</span>")
            .arg(title, description));
    label->setTextFormat(Qt::RichText);
    return label;
}

} // namespace

PathPlanningPage::PathPlanningPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent),
      m_feedback(feedback),
      m_canvas(nullptr),
      m_summary(nullptr)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(pageTitle(
        QStringLiteral("蜂窝孔与路径预览"),
        QStringLiteral("查看外部传入或项目中保存的蜂窝孔点位与像素路径。")));

    QHBoxLayout *tools = new QHBoxLayout;
    QPushButton *zoomOut = pageButton(QStringLiteral("缩小"));
    QPushButton *zoomIn = pageButton(QStringLiteral("放大"));
    QPushButton *fit = pageButton(QStringLiteral("适应窗口"));
    tools->addStretch();
    tools->addWidget(zoomOut);
    tools->addWidget(zoomIn);
    tools->addWidget(fit);
    root->addLayout(tools);

    QHBoxLayout *content = new QHBoxLayout;
    m_canvas = new BoardCanvas;
    m_canvas->setPlaceholderText(QStringLiteral("等待外部孔位数据或打开已有项目"));
    content->addWidget(m_canvas, 5);

    QGroupBox *summaryGroup = new QGroupBox(QStringLiteral("规划摘要"));
    QVBoxLayout *summaryLayout = new QVBoxLayout(summaryGroup);
    m_summary = new QLabel;
    m_summary->setAlignment(Qt::AlignTop);
    m_summary->setMinimumWidth(240);
    m_summary->setWordWrap(true);
    summaryLayout->addWidget(m_summary);
    summaryLayout->addStretch();
    content->addWidget(summaryGroup, 1);
    root->addLayout(content, 1);
    refreshSummary();

    connect(zoomIn, &QPushButton::clicked, this, [this]() { zoom(1.25); });
    connect(zoomOut, &QPushButton::clicked, this, [this]() { zoom(0.8); });
    connect(fit, &QPushButton::clicked, this, [this]() {
        if (m_canvas->resetPartitionZoom()) {
            m_feedback(QStringLiteral("路径视图已适应窗口"), false);
        }
    });
}

void PathPlanningPage::clearPreview()
{
    ++m_previewRequest;
    m_asset.clear();
    for (const auto key : {"primaryPath","inserts","holeIds"}) m_plan.remove(key);
    m_plan["imagePath"] = QString();
    m_plan["points"] = QJsonArray();
    m_plan["path"] = QJsonArray();
    m_canvas->resetBoard();
    refreshSummary();
}
RecognitionResult PathPlanningPage::previewResult() const
{
    RecognitionResult result;
    result.points = m_canvas->points();
    result.path = m_canvas->pathPoints();
    return result;
}
bool PathPlanningPage::validSettings(const QJsonObject &o){
 for(const auto &key:{"threshold","minArea","maxArea"}){
  const auto v=o.value(key);double n=v.toDouble(-1);if(!v.isDouble()||!std::isfinite(n)||std::floor(n)!=n)return false;
 }
 const double t=o.value("threshold").toDouble(),lo=o.value("minArea").toDouble(),hi=o.value("maxArea").toDouble();
 return t>=0&&t<=255&&lo>=1&&hi>=lo&&hi<=1000000;
}
bool PathPlanningPage::restore(const QJsonObject &o, QString *error,
    const std::function<bool(const QImage &, const RecognitionResult &)> &beforeApply, bool *cancelled){
 if (cancelled) *cancelled = false;
 const int t=o.value("threshold").toInt(-1),lo=o.value("minArea").toInt(-1),hi=o.value("maxArea").toInt(-1);
 if(!validSettings(o)){*error=QStringLiteral("图像参数无效");return false;}
 const QString imagePath = o.value("imagePath").toString();
 struct Preview { QImage image; QByteArray png; QString error; };
 Preview preview;
 const auto request = ++m_previewRequest;
 if (!imagePath.isEmpty()) {
     const auto read = [imagePath](const std::atomic_bool &cancelled) {
         Preview loaded;
         const auto file = QFileInfo(imagePath);
         const auto key = file.completeBaseName().toLatin1();
         if (file.suffix() == QStringLiteral("img") && key.size() == 64 &&
             QByteArray::fromHex(key).toHex() == key) {
             QFile source(imagePath);
             QCryptographicHash hash(QCryptographicHash::Sha256);
             if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source) || hash.result().toHex() != key) {
                 loaded.error = QStringLiteral("规划原图缺失或内容与归档不一致：") + file.fileName();
                 return loaded;
             }
         }
         loaded.image = BoardCanvas::readImage(imagePath, &loaded.error);
         if (!loaded.image.isNull() && !cancelled.load()) {
             QBuffer buffer(&loaded.png);
             if (!buffer.open(QIODevice::WriteOnly) || !loaded.image.save(&buffer, "PNG"))
                 loaded.error = QStringLiteral("图像备份编码失败");
         }
         return loaded;
     };
     if (!readInBackground(this, QStringLiteral("正在读取并准备项目图像…"), read, &preview) ||
         request != m_previewRequest) {
         if (cancelled) *cancelled = true;
         *error = QStringLiteral("图像读取已取消");
         return false;
     }
     if (!preview.error.isEmpty()) { *error = preview.error; return false; }
 }
 const QImage &image = preview.image;
 RecognitionResult result;
 auto decode=[&](const QJsonValue &v,QVector<QPointF> &out){
  if(!v.isArray()||v.toArray().size()>2000)return false;
  for(const auto &entry:v.toArray()){auto a=entry.toArray();if(a.size()!=2||!a[0].isDouble()||!a[1].isDouble())return false;
   double x=a[0].toDouble(),y=a[1].toDouble();if(!std::isfinite(x)||!std::isfinite(y)||x<0||y<0||x>=image.width()||y>=image.height())return false;out.append(QPointF(x,y));}return true;};
 if(!decode(o.value("points"),result.points)||!decode(o.value("path"),result.path)||result.points.size()!=result.path.size()){
  *error=QStringLiteral("规划结果格式无效");return false;}
 auto sortedPoints=result.points,sortedPath=result.path;
 auto less=[](const QPointF&a,const QPointF&b){return a.x()<b.x()||(a.x()==b.x()&&a.y()<b.y());};
 std::sort(sortedPoints.begin(),sortedPoints.end(),less);std::sort(sortedPath.begin(),sortedPath.end(),less);
 if(sortedPoints!=sortedPath){*error=QStringLiteral("路径与目标不一致");return false;}
 QVector<QPointF> primary;
 const auto ids = o.value("holeIds").toArray();
 const auto inserts = o.value("inserts").toArray();
 bool valid = !o.contains("primaryPath") || decode(o["primaryPath"], primary);
 valid = valid && (!o.contains("holeIds") ||
     (o["holeIds"].isArray() && (ids.isEmpty() || ids.size()==result.points.size())));
 valid = valid && (!o.contains("inserts") || (o["inserts"].isArray() && inserts.size()<=2000));
 QSet<QString> usedIds;
 auto validId = [&usedIds](const QJsonValue &value) {
     const auto id = value.toString().trimmed();
     if (id.isEmpty() || id.size()>80 || usedIds.contains(id)) return false;
     usedIds.insert(id);
     return true;
 };
 for (const auto &id : ids) valid = valid && validId(id);
 usedIds.clear();
 for (const auto &entry : inserts) {
     const auto insert = entry.toObject();
     QVector<QPointF> pixel;
     valid = valid && validId(insert["id"]) && decode(QJsonArray{insert["point"]}, pixel);
 }
 if (!valid) {
     *error = QStringLiteral("路径图层或编号无效");
     return false;
 }
 if (beforeApply && !beforeApply(image, result)) return false;
 m_plan = QJsonObject{{"imagePath", imagePath}, {"threshold", t}, {"minArea", lo}, {"maxArea", hi},
                      {"points", o.value("points")}, {"path", o.value("path")}};
 for (const auto key : {"primaryPath","inserts","holeIds"})
     if (o.contains(key)) m_plan[key] = o.value(key);
 m_asset = preview.png;
 m_canvas->setImageData(image);
 m_canvas->applyRecognition(result);
 refreshSummary();
 return true;
}

namespace {
QJsonArray coordinates(const QVector<QPointF> &points)
{
    QJsonArray result;
    for (const auto &p : points) result.append(QJsonArray{p.x(), p.y()});
    return result;
}
}

void PathPlanningPage::setCapture(const QImage &image, const RecognitionResult &result, const QByteArray &png)
{
    clearPreview();
    m_asset = png;
    // Only the asset digest is used by saveProject to create the portable file.
    m_plan["imagePath"] = QString::fromLatin1(QCryptographicHash::hash(png, QCryptographicHash::Sha256).toHex()) + ".png";
    m_plan["points"] = coordinates(result.points);
    m_plan["path"] = coordinates(result.path);
    m_canvas->setImageData(image);
    m_canvas->applyRecognition(result);
    refreshSummary();
}

void PathPlanningPage::setRoute(bool primary, const QVector<QPointF> &route)
{
    m_plan[primary ? "primaryPath" : "path"] = coordinates(route);
    if (!primary) {
        auto result = previewResult();
        result.path = route;
        m_canvas->applyRecognition(result);
        refreshSummary();
    }
}

void PathPlanningPage::refreshSummary()
{
    if (!m_canvas->hasPath()) {
        m_summary->setText(QStringLiteral("暂无孔位；未经标定，禁止作为设备运动坐标"));
        return;
    }
    m_summary->setText(QStringLiteral("候选目标：%1\n路径长度：%2 px\n坐标原点：图像左上角\n未标定：不计算毫米与作业时间\n路径未做避障，需人工核对")
                           .arg(m_canvas->points().size()).arg(m_canvas->pathLength(), 0, 'f', 2));
}

void PathPlanningPage::zoom(qreal factor)
{
    if (m_canvas->zoomPartition(factor)) {
        m_feedback(QStringLiteral("路径视图缩放：%1%")
                       .arg(m_canvas->partitionZoomPercent()), false);
    }
}

ParameterPage::ParameterPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent),
      m_feedback(feedback),
      m_calculatedParticleCount(0),
      m_calculatedSpreadTime(0.0),
      m_calculatedMotionTime(0.0),
      m_calculatedRequiredOpening(0.0),
      m_currentHoleFillable(false)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(pageTitle(
        QStringLiteral("作业参数设置与数据验证"),
        QStringLiteral("模型提供的参数自动带入，缺失项可手动填写。")));
    auto *importModel = pageButton(QStringLiteral("导入模型参数"));
    auto *access = new QHBoxLayout;
    m_adminButton = pageButton(QStringLiteral("解锁关键参数"));
    access->addWidget(importModel);
    access->addWidget(m_adminButton);
    access->addStretch();
    root->addLayout(access);
    connect(m_adminButton, &QPushButton::clicked, this, [this] {
        if (m_adminUnlocked) lockParameters();
        else unlockParameters();
    });
    connect(importModel, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择模型参数文件"),
                                                          {}, QStringLiteral("模型参数 (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) {
            m_feedback(QStringLiteral("模型参数文件无法读取或超过 1 MB"), true);
            return;
        }
        const auto parsed = QJsonDocument::fromJson(file.readAll());
        QJsonObject merged;
        QString error;
        const auto source = parsed.object();
        const auto parameters = source.contains("parameters") ? source.value("parameters") : QJsonValue(source);
        if (!parsed.isObject() || !parameters.isObject() ||
            !modelParameterDocument(parameters.toObject(), &merged, &error) ||
            merged.isEmpty() ||
            !allowParameterChanges(merged, &error) || !applyDocument(merged, &error)) {
            m_feedback(error.isEmpty() ? QStringLiteral("文件中没有可导入的模型参数") : error, true);
            return;
        }
        m_feedback(QStringLiteral("模型参数已导入，可补填其余参数"), false);
    });

    QTabWidget *parameterTabs = new QTabWidget;
    QWidget *jobTab = new QWidget;
    QHBoxLayout *content = new QHBoxLayout(jobTab);
    QGroupBox *platformGroup = new QGroupBox(QStringLiteral("多轴移动平台参数"));
    QFormLayout *platformForm = new QFormLayout(platformGroup);
    m_travelX = numberBox(1, 10000, 3000, 1, QStringLiteral(" mm"));
    m_travelY = numberBox(1, 10000, 1500, 1, QStringLiteral(" mm"));
    m_travelZ = numberBox(1, 3000, 300, 1, QStringLiteral(" mm"));
    m_maxSpeed = numberBox(1, 1000, 120, 1, QStringLiteral(" mm/s"));
    m_acceleration = numberBox(1, 5000, 450, 1, QStringLiteral(" mm/s²"));
    m_pulseEquivalent = numberBox(0.0001, 10, 0.01, 4,
                                  QStringLiteral(" mm/pulse"));
    m_airPressure = numberBox(0, 100, 0, 3, QStringLiteral(" MPa"));
    m_airSolenoidFrequency = numberBox(0, 100000, 0, 2, QStringLiteral(" Hz"));
    for (auto *field : {m_airPressure, m_airSolenoidFrequency})
        field->setSpecialValueText(QStringLiteral("未设置"));
    m_airPressure->setSingleStep(0.01);
    m_airSolenoidFrequency->setSingleStep(1);
    platformForm->addRow(QStringLiteral("X轴有效行程"), m_travelX);
    platformForm->addRow(QStringLiteral("Y轴有效行程"), m_travelY);
    platformForm->addRow(QStringLiteral("Z轴有效行程"), m_travelZ);
    platformForm->addRow(QStringLiteral("最大运行速度"), m_maxSpeed);
    platformForm->addRow(QStringLiteral("加速度"), m_acceleration);
    platformForm->addRow(QStringLiteral("脉冲当量"), m_pulseEquivalent);
    platformForm->addRow(QStringLiteral("气压"), m_airPressure);
    platformForm->addRow(QStringLiteral("气流电磁阀频率"), m_airSolenoidFrequency);
    content->addWidget(platformGroup);

    QGroupBox *glueGroup = new QGroupBox(QStringLiteral("胶粒存储与撒播参数"));
    QFormLayout *glueForm = new QFormLayout(glueGroup);
    m_storageCapacity = numberBox(0.1, 100, 8.0, 2, QStringLiteral(" kg"));
    m_particleMass = numberBox(0.01, 1000, 35.0, 2, QStringLiteral(" mg"));
    m_targetMass = numberBox(0.1, 10000, 120.0, 2, QStringLiteral(" g"));
    m_spreadRate = numberBox(0.1, 5000, 180.0, 1, QStringLiteral(" g/min"));
    m_pathLength = numberBox(1, 1000000, 12500, 1, QStringLiteral(" mm"));
    glueForm->addRow(QStringLiteral("料仓容量"), m_storageCapacity);
    glueForm->addRow(QStringLiteral("单粒平均质量"), m_particleMass);
    glueForm->addRow(QStringLiteral("目标撒播质量"), m_targetMass);
    glueForm->addRow(QStringLiteral("标定撒播速率"), m_spreadRate);
    glueForm->addRow(QStringLiteral("规划路径长度"), m_pathLength);
    content->addWidget(glueGroup);

    QGroupBox *resultGroup = new QGroupBox(QStringLiteral("计算结果"));
    QFormLayout *resultForm = new QFormLayout(resultGroup);
    m_particleCount = new QLabel(QStringLiteral("--"));
    m_spreadTime = new QLabel(QStringLiteral("--"));
    m_motionTime = new QLabel(QStringLiteral("--"));
    resultForm->addRow(QStringLiteral("需要胶粒数量"), m_particleCount);
    resultForm->addRow(QStringLiteral("预计撒播时间"), m_spreadTime);
    resultForm->addRow(QStringLiteral("预计平台运动时间"), m_motionTime);
    resultForm->addRow(QStringLiteral("控制器通信"), new QLabel(QStringLiteral("未接入")));
    content->addWidget(resultGroup);
    parameterTabs->addTab(jobTab, QStringLiteral("平台与作业参数"));

    QWidget *honeycombTab = new QWidget;
    QVBoxLayout *honeycombRoot = new QVBoxLayout(honeycombTab);
    QHBoxLayout *specificationRow = new QHBoxLayout;

    QGroupBox *honeycombGroup = new QGroupBox(QStringLiteral("蜂窝名义规格"));
    QFormLayout *honeycombForm = new QFormLayout(honeycombGroup);
    m_honeycombModel = new QLineEdit(QStringLiteral("F-2YH 0.03×5 HB5443-90"));
    m_honeycombModel->setMinimumWidth(210);
    m_foilThickness = numberBox(0.001, 2.0, 0.03, 3, QStringLiteral(" mm"));
    m_cellSide = numberBox(0.1, 100.0, 5.0, 2, QStringLiteral(" mm"));
    m_cellDepth = numberBox(0.1, 500.0, 25.0, 2, QStringLiteral(" mm"));
    m_cellTolerance = numberBox(0.0, 10.0, 0.20, 2, QStringLiteral(" mm"));
    m_cellDirection = new QComboBox;
    m_cellDirection->addItems({QStringLiteral("L方向"), QStringLiteral("W方向"),
                               QStringLiteral("未确认")});
    honeycombForm->addRow(QStringLiteral("蜂窝型号/标准"), m_honeycombModel);
    honeycombForm->addRow(QStringLiteral("箔材厚度"), m_foilThickness);
    honeycombForm->addRow(QStringLiteral("名义孔格边长"), m_cellSide);
    honeycombForm->addRow(QStringLiteral("蜂窝深度/高度"), m_cellDepth);
    honeycombForm->addRow(QStringLiteral("孔格尺寸允许偏差"), m_cellTolerance);
    honeycombForm->addRow(QStringLiteral("孔格方向"), m_cellDirection);
    specificationRow->addWidget(honeycombGroup, 3);

    QGroupBox *particleGroup = new QGroupBox(QStringLiteral("胶粒与投放约束"));
    QFormLayout *particleForm = new QFormLayout(particleGroup);
    m_particleDiameter = numberBox(0.1, 50.0, 2.0, 2, QStringLiteral(" mm"));
    m_safeClearance = numberBox(0.0, 10.0, 0.30, 2, QStringLiteral(" mm"));
    m_positionError = numberBox(0.0, 10.0, 0.15, 2, QStringLiteral(" mm"));
    m_measuredOpening = numberBox(-0.01, 100.0, -0.01, 2, QStringLiteral(" mm"));
    m_measuredOpening->setSpecialValueText(QStringLiteral("未采集"));
    particleForm->addRow(QStringLiteral("胶粒形状"), new QLabel(QStringLiteral("圆胶粒")));
    particleForm->addRow(QStringLiteral("圆胶粒直径"), m_particleDiameter);
    particleForm->addRow(QStringLiteral("孔壁安全间隙"), m_safeClearance);
    particleForm->addRow(QStringLiteral("视觉+定位误差"), m_positionError);
    particleForm->addRow(QStringLiteral("视觉实测有效宽度"), m_measuredOpening);
    m_requiredOpening = new QLabel(QStringLiteral("--"));
    m_fitResult = new QLabel(QStringLiteral("等待计算"));
    m_fitResult->setWordWrap(true);
    particleForm->addRow(QStringLiteral("最小填充开口"), m_requiredOpening);
    particleForm->addRow(QStringLiteral("可填充性"), m_fitResult);
    m_refillThreshold = numberBox(-0.01, 1000000, -0.01, 2, QStringLiteral(" mg/孔"));
    m_refillThreshold->setSpecialValueText(QStringLiteral("未设置"));
    m_refillThreshold->setSingleStep(0.01);
    particleForm->addRow(QStringLiteral("补填条件：单孔缺胶量大于"), m_refillThreshold);
    specificationRow->addWidget(particleGroup, 3);
    honeycombRoot->addLayout(specificationRow);

    honeycombRoot->addStretch();
    parameterTabs->addTab(honeycombTab, QStringLiteral("蜂窝与胶粒规格"));
    root->addWidget(parameterTabs, 1);

    for (auto *field : {m_measuredOpening, m_particleDiameter,
                        m_safeClearance, m_positionError}) {
        connect(field, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &ParameterPage::assessCurrentHole);
    }
    for (auto *field : {m_targetMass, m_particleMass, m_spreadRate, m_pathLength, m_maxSpeed}) {
        connect(field, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, [this](double) { calculate(false); });
    }
    calculate(false);
    lockParameters();
}

void ParameterPage::setAdminUnlocked(bool unlocked)
{
    m_adminUnlocked = unlocked;
    for (auto *field : {m_travelX, m_travelY, m_travelZ, m_maxSpeed, m_acceleration,
                        m_pulseEquivalent, m_airPressure, m_airSolenoidFrequency, m_safeClearance})
        field->setEnabled(unlocked);
    m_adminButton->setText(unlocked ? QStringLiteral("锁定关键参数") : QStringLiteral("解锁关键参数"));
}

void ParameterPage::lockParameters() { setAdminUnlocked(false); }

void ParameterPage::hideEvent(QHideEvent *event)
{
    lockParameters();
    QWidget::hideEvent(event);
}

bool ParameterPage::unlockParameters()
{
    QSettings credentials;
    const auto key = QStringLiteral("access/credential");
    const bool setup = !credentials.contains(key);
    QByteArray salt, expected;
    if (!setup) {
        const auto record = QJsonDocument::fromJson(credentials.value(key).toByteArray()).object();
        salt = QByteArray::fromHex(record["salt"].toString().toLatin1());
        expected = QByteArray::fromHex(record["digest"].toString().toLatin1());
        if (salt.size()!=16 || expected.size()!=32) {
            m_feedback(QStringLiteral("管理员凭据无法读取"), true);
            return false;
        }
    }
    bool ok = false;
    auto ask = [&](const QString &label) {
        return QInputDialog::getText(this, QStringLiteral("关键参数权限"), label, QLineEdit::Password, {}, &ok);
    };
    const auto password = ask(setup ? QStringLiteral("首次使用，请由管理员设置密码（至少 8 位）")
                                    : QStringLiteral("请输入管理员密码"));
    if (!ok) return false;
    if (setup) {
        if (password.size()<8) {
            m_feedback(QStringLiteral("管理员密码至少需要 8 位"), true);
            return false;
        }
        const auto confirmed = ask(QStringLiteral("再次输入新密码"));
        if (!ok) return false;
        if (confirmed!=password) {
            m_feedback(QStringLiteral("两次密码不一致"), true);
            return false;
        }
        for (int i=0; i<4; ++i) {
            const quint32 random = QRandomGenerator::system()->generate();
            salt.append(reinterpret_cast<const char *>(&random), sizeof(random));
        }
    }
    const auto digest = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password.toUtf8(), salt, 120000, 32);
    if (setup) {
        const QJsonObject record{{"salt",QString::fromLatin1(salt.toHex())},{"digest",QString::fromLatin1(digest.toHex())}};
        credentials.setValue(key, QJsonDocument(record).toJson(QJsonDocument::Compact));
        credentials.sync();
        if (credentials.status()!=QSettings::NoError) {
            m_feedback(QStringLiteral("管理员密码保存失败"), true);
            return false;
        }
    } else if (digest!=expected) {
        m_feedback(QStringLiteral("管理员密码错误"), true);
        return false;
    }
    setAdminUnlocked(true);
    return true;
}

bool ParameterPage::allowParameterChanges(const QJsonObject &doc, QString *error) const
{
    if (m_adminUnlocked) return true;
    const auto current = buildDocument();
    const auto incoming = doc.value("platform").toObject();
    const auto oldPlatform = current.value("platform").toObject();
    const auto fit = doc.value("vision_hole_fit").toObject();
    const auto clearance = QStringLiteral("safe_clearance_mm");
    bool changed = fit.contains(clearance) && fit.value(clearance)!=current.value("vision_hole_fit").toObject().value(clearance);
    for (auto it=oldPlatform.begin(); it!=oldPlatform.end(); ++it) {
        if (incoming.contains(it.key())) changed = changed || incoming.value(it.key())!=it.value();
        else if (it.key()=="air_pressure_mpa" || it.key()=="air_solenoid_frequency_hz")
            changed = changed || (incoming.contains("travel_x_mm") && it.value().toDouble()>0);
    }
    if (changed && error) *error = QStringLiteral("请先解锁关键参数");
    return !changed;
}

void ParameterPage::assessCurrentHole()
{
    m_calculatedRequiredOpening = m_particleDiameter->value()
        + 2.0 * (m_safeClearance->value() + m_positionError->value());
    m_currentHoleFillable =
        m_measuredOpening->value() + 1e-9 >= m_calculatedRequiredOpening;

    m_requiredOpening->setText(
        QStringLiteral("%1 mm").arg(m_calculatedRequiredOpening, 0, 'f', 2));
    if (m_measuredOpening->value() < 0) {
        m_fitResult->setText(QStringLiteral("待测量"));
        m_fitResult->setStyleSheet({});
    } else if (m_currentHoleFillable) {
        m_fitResult->setText(QStringLiteral("可填充"));
        m_fitResult->setStyleSheet(QStringLiteral(
            "color:#18734a;font-weight:600;background:#e7f4ec;padding:6px;"));
    } else {
        m_fitResult->setText(QStringLiteral("不可填充"));
        m_fitResult->setStyleSheet(QStringLiteral(
            "color:#b12f2f;font-weight:600;background:#faeaea;padding:6px;"));
    }
}

void ParameterPage::calculate(bool notify)
{
    assessCurrentHole();
    m_calculatedParticleCount = static_cast<int>(std::ceil(
        m_targetMass->value() * 1000.0 / m_particleMass->value()));
    m_calculatedSpreadTime =
        m_targetMass->value() / m_spreadRate->value() * 60.0;
    m_calculatedMotionTime =
        m_pathLength->value() / m_maxSpeed->value();
    m_particleCount->setText(QStringLiteral("%1 粒").arg(m_calculatedParticleCount));
    m_spreadTime->setText(
        QStringLiteral("%1 s").arg(m_calculatedSpreadTime, 0, 'f', 2));
    m_motionTime->setText(
        QStringLiteral("%1 s").arg(m_calculatedMotionTime, 0, 'f', 2));
    if (notify) {
        m_feedback(QStringLiteral("参数计算完成：%1粒胶粒，撒播%2秒")
                       .arg(m_calculatedParticleCount)
                       .arg(m_calculatedSpreadTime, 0, 'f', 2), false);
    }
}

QJsonObject ParameterPage::buildDocument() const
{
    QJsonObject platform;
    platform.insert(QStringLiteral("travel_x_mm"), m_travelX->value());
    platform.insert(QStringLiteral("travel_y_mm"), m_travelY->value());
    platform.insert(QStringLiteral("travel_z_mm"), m_travelZ->value());
    platform.insert(QStringLiteral("max_speed_mm_s"), m_maxSpeed->value());
    platform.insert(QStringLiteral("acceleration_mm_s2"), m_acceleration->value());
    platform.insert(QStringLiteral("pulse_equivalent_mm"),
                    m_pulseEquivalent->value());
    platform.insert(QStringLiteral("air_pressure_mpa"),
                    m_airPressure->value() > 0 ? QJsonValue(m_airPressure->value()) : QJsonValue());
    platform.insert(QStringLiteral("air_solenoid_frequency_hz"),
                    m_airSolenoidFrequency->value() > 0 ? QJsonValue(m_airSolenoidFrequency->value()) : QJsonValue());

    QJsonObject glue;
    glue.insert(QStringLiteral("storage_capacity_kg"), m_storageCapacity->value());
    glue.insert(QStringLiteral("particle_mass_mg"), m_particleMass->value());
    glue.insert(QStringLiteral("target_mass_g"), m_targetMass->value());
    glue.insert(QStringLiteral("spread_rate_g_min"), m_spreadRate->value());
    glue.insert(QStringLiteral("path_length_mm"), m_pathLength->value());
    glue.insert(QStringLiteral("particle_diameter_mm"), m_particleDiameter->value());
    glue.insert(QStringLiteral("particle_shape"), QStringLiteral("round"));

    QJsonObject honeycomb;
    honeycomb.insert(QStringLiteral("model_standard"), m_honeycombModel->text());
    honeycomb.insert(QStringLiteral("foil_thickness_mm"), m_foilThickness->value());
    honeycomb.insert(QStringLiteral("nominal_cell_side_mm"), m_cellSide->value());
    honeycomb.insert(QStringLiteral("cell_depth_mm"), m_cellDepth->value());
    honeycomb.insert(QStringLiteral("cell_tolerance_mm"), m_cellTolerance->value());
    honeycomb.insert(QStringLiteral("cell_direction"), m_cellDirection->currentText());

    QJsonObject visionFit;
    visionFit.insert(QStringLiteral("measured_effective_opening_mm"),
                     m_measuredOpening->value() < 0 ? QJsonValue() : QJsonValue(m_measuredOpening->value()));
    visionFit.insert(QStringLiteral("safe_clearance_mm"), m_safeClearance->value());
    visionFit.insert(QStringLiteral("position_error_mm"), m_positionError->value());
    visionFit.insert(QStringLiteral("required_opening_mm"),
                     m_calculatedRequiredOpening);
    visionFit.insert(QStringLiteral("fillable"), m_measuredOpening->value() < 0 ? QJsonValue() : QJsonValue(m_currentHoleFillable));
    visionFit.insert(QStringLiteral("center_method"),
                     QStringLiteral("maximum_inscribed_circle"));
    visionFit.insert(QStringLiteral("recognized_holes"), m_recognizedHoles);

    QJsonObject calculated;
    calculated.insert(QStringLiteral("particle_count"), m_calculatedParticleCount);
    calculated.insert(QStringLiteral("spread_time_s"), m_calculatedSpreadTime);
    calculated.insert(QStringLiteral("motion_time_s"), m_calculatedMotionTime);

    QJsonObject document;
    document.insert(QStringLiteral("system"),
                    QStringLiteral("蜂窝结构自动填胶控制与质量检测系统"));
    document.insert(QStringLiteral("schema_version"), QStringLiteral("1.2"));
    document.insert(QStringLiteral("platform"), platform);
    document.insert(QStringLiteral("glue_spreading"), glue);
    document.insert(QStringLiteral("honeycomb_specification"), honeycomb);
    document.insert(QStringLiteral("vision_hole_fit"), visionFit);
    document.insert(QStringLiteral("quality"), QJsonObject{
        {"refill_shortage_threshold_mg", refillThresholdMg() < 0
            ? QJsonValue() : QJsonValue(refillThresholdMg())}});
    document.insert(QStringLiteral("calculated"), calculated);
    return document;
}

double ParameterPage::refillThresholdMg() const
{
    const double value = m_refillThreshold->value();
    return value < 0 ? -1 : value;
}

bool ParameterPage::modelParameterDocument(const QJsonObject &source, QJsonObject *document,
                                           QString *error)
{
    QJsonObject merged = buildDocument();
    bool found = false;
    for (const auto &section : {"platform", "glue_spreading", "honeycomb_specification",
                               "vision_hole_fit", "quality"}) {
        const auto input = source.value(section);
        if (input.isUndefined() || input.isNull()) continue;
        if (!input.isObject()) {
            if (error) *error = QStringLiteral("模型参数段格式无效：") + section;
            return false;
        }
        auto values = merged.value(section).toObject();
        const auto supplied = input.toObject();
        for (auto it = supplied.constBegin(); it != supplied.constEnd(); ++it) {
            const auto &key = it.key();
            if (!values.contains(key) || it.value().isNull() ||
                key == "center_method" || key == "fillable" ||
                key == "required_opening_mm" || key == "recognized_holes" ||
                key == "particle_shape") continue;
            values.insert(key, it.value());
            found = true;
        }
        merged.insert(section, values);
    }
    if (found && !applyDocument(merged, error, true)) return false;
    *document = found ? merged : QJsonObject();
    return true;
}

bool ParameterPage::applyDocument(const QJsonObject &document, QString *error, bool validateOnly)
{
    if (!document.contains(QStringLiteral("platform"))
        || !document.contains(QStringLiteral("glue_spreading"))) {
        if (error) {
            *error = QStringLiteral("缺少 platform 或 glue_spreading 数据段");
        }
        return false;
    }
    const QList<QPair<QString, QDoubleSpinBox *> > requiredPlatform = {
        {"travel_x_mm", m_travelX}, {"travel_y_mm", m_travelY}, {"travel_z_mm", m_travelZ},
        {"max_speed_mm_s", m_maxSpeed}, {"acceleration_mm_s2", m_acceleration},
        {"pulse_equivalent_mm", m_pulseEquivalent}};
    const QList<QPair<QString, QDoubleSpinBox *> > requiredGlue = {
        {"storage_capacity_kg", m_storageCapacity}, {"particle_mass_mg", m_particleMass},
        {"target_mass_g", m_targetMass}, {"spread_rate_g_min", m_spreadRate},
        {"path_length_mm", m_pathLength}};
    auto valid = [error](const QJsonObject &obj, const QList<QPair<QString, QDoubleSpinBox *> > &fields) {
        for (const auto &field : fields) {
            const QJsonValue value = obj.value(field.first);
            if (!value.isDouble() || !std::isfinite(value.toDouble())
                || value.toDouble() < field.second->minimum()
                || value.toDouble() > field.second->maximum()) {
                if (error) *error = QStringLiteral("参数缺失、类型错误或超出范围：") + field.first;
                return false;
            }
        }
        return true;
    };
    const QJsonObject platform = document.value(QStringLiteral("platform")).toObject();
    const QJsonObject glue = document.value(QStringLiteral("glue_spreading")).toObject();
    if (!valid(platform, requiredPlatform) || !valid(glue, requiredGlue)) return false;
    const QList<QPair<QString, QDoubleSpinBox *>> optionalAir = {
        {"air_pressure_mpa", m_airPressure}, {"air_solenoid_frequency_hz", m_airSolenoidFrequency}};
    for (const auto &field : optionalAir) {
        const auto value = platform.value(field.first);
        if (!value.isUndefined() && !value.isNull() && !valid(platform, {field})) return false;
    }
    if (glue.contains(QStringLiteral("particle_diameter_mm"))
        && !valid(glue, {{"particle_diameter_mm", m_particleDiameter}})) return false;
    const auto honeycomb = document.value("honeycomb_specification").toObject();
    const auto visionFit = document.value("vision_hole_fit").toObject();
    if (!honeycomb.isEmpty() &&
        (!valid(honeycomb, {{"foil_thickness_mm", m_foilThickness}, {"nominal_cell_side_mm", m_cellSide},
                           {"cell_depth_mm", m_cellDepth}, {"cell_tolerance_mm", m_cellTolerance}}) ||
         !honeycomb.value("model_standard").isString() ||
         m_cellDirection->findText(honeycomb.value("cell_direction").toString()) < 0)) {
        if (error && error->isEmpty()) *error = QStringLiteral("蜂窝规格格式无效");
        return false;
    }
    const auto opening = visionFit.value("measured_effective_opening_mm");
    if (!opening.isNull() && !opening.isUndefined() &&
        (!opening.isDouble() || opening.toDouble() < 0 || opening.toDouble() > m_measuredOpening->maximum())) {
        if (error) *error = QStringLiteral("实测开口宽度无效");
        return false;
    }
    if (!visionFit.isEmpty() && !valid(visionFit, {{"safe_clearance_mm", m_safeClearance},
        {"position_error_mm", m_positionError}})) return false;
    const auto threshold = document.value("quality").toObject().value("refill_shortage_threshold_mg");
    if (!threshold.isUndefined() && !threshold.isNull() &&
        (!threshold.isDouble() || !std::isfinite(threshold.toDouble()) ||
         threshold.toDouble() < 0 || threshold.toDouble() > m_refillThreshold->maximum())) {
        if (error) *error = QStringLiteral("补填阈值必须是非负数，单位为毫克每孔");
        return false;
    }
    if (validateOnly) return true;
    m_refillThreshold->setValue(threshold.toDouble(m_refillThreshold->minimum()));
    m_travelX->setValue(platform.value(QStringLiteral("travel_x_mm")).toDouble());
    m_travelY->setValue(platform.value(QStringLiteral("travel_y_mm")).toDouble());
    m_travelZ->setValue(platform.value(QStringLiteral("travel_z_mm")).toDouble());
    m_maxSpeed->setValue(platform.value(QStringLiteral("max_speed_mm_s")).toDouble());
    m_acceleration->setValue(
        platform.value(QStringLiteral("acceleration_mm_s2")).toDouble());
    m_pulseEquivalent->setValue(
        platform.value(QStringLiteral("pulse_equivalent_mm")).toDouble());
    for (const auto &field : optionalAir)
        field.second->setValue(platform.value(field.first).toDouble(0));
    m_storageCapacity->setValue(
        glue.value(QStringLiteral("storage_capacity_kg")).toDouble());
    m_particleMass->setValue(
        glue.value(QStringLiteral("particle_mass_mg")).toDouble());
    m_targetMass->setValue(glue.value(QStringLiteral("target_mass_g")).toDouble());
    m_spreadRate->setValue(
        glue.value(QStringLiteral("spread_rate_g_min")).toDouble());
    m_pathLength->setValue(glue.value(QStringLiteral("path_length_mm")).toDouble());
    m_particleDiameter->setValue(glue.value(QStringLiteral("particle_diameter_mm")).toDouble(2.0));

    if (!honeycomb.isEmpty()) {
        m_honeycombModel->setText(
            honeycomb.value(QStringLiteral("model_standard")).toString());
        m_foilThickness->setValue(
            honeycomb.value(QStringLiteral("foil_thickness_mm")).toDouble());
        m_cellSide->setValue(
            honeycomb.value(QStringLiteral("nominal_cell_side_mm")).toDouble());
        m_cellDepth->setValue(
            honeycomb.value(QStringLiteral("cell_depth_mm")).toDouble());
        m_cellTolerance->setValue(
            honeycomb.value(QStringLiteral("cell_tolerance_mm")).toDouble());
        const int direction = m_cellDirection->findText(
            honeycomb.value(QStringLiteral("cell_direction")).toString());
        if (direction >= 0) m_cellDirection->setCurrentIndex(direction);
    }

    m_measuredOpening->setValue(opening.toDouble(m_measuredOpening->minimum()));
    if (!visionFit.isEmpty()) {
        m_safeClearance->setValue(
            visionFit.value(QStringLiteral("safe_clearance_mm")).toDouble());
        m_positionError->setValue(
            visionFit.value(QStringLiteral("position_error_mm")).toDouble());
    }
    m_recognizedHoles = visionFit.value(QStringLiteral("recognized_holes")).toArray();
    calculate();
    return true;
}

QualityPage::QualityPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(pageTitle(
        QStringLiteral("质量检测与闭环处理"),
        QStringLiteral("对照原始图像和检测结果。")));

    auto *views = new QHBoxLayout;
    m_original = new BoardCanvas;
    m_detected = new BoardCanvas;
    m_original->setPlaceholderText(QStringLiteral("等待原始图像"));
    m_detected->setPlaceholderText(QStringLiteral("等待检测图像"));
    auto addView = [views](const QString &title, BoardCanvas *canvas) {
        auto *group = new QGroupBox(title);
        auto *layout = new QVBoxLayout(group);
        layout->addWidget(canvas, 1);
        views->addWidget(group, 1);
    };
    addView(QStringLiteral("原始图像"), m_original);
    addView(QStringLiteral("检测图像"), m_detected);
    root->addLayout(views, 1);

    QHBoxLayout *actions = new QHBoxLayout;
    const QStringList names = {
        QStringLiteral("开始质量检测"), QStringLiteral("生成补填任务"),
        QStringLiteral("确认检测结果")
    };
    for (const QString &name : names) {
        QPushButton *button = pageButton(
            name, name == QStringLiteral("开始质量检测")
                      ? QStringLiteral("primary") : QString());
        connect(button, &QPushButton::clicked, this, [feedback, name]() {
            feedback(name + QStringLiteral("：未接入检测设备，未执行"), true);
        });
        actions->addWidget(button);
    }
    root->addLayout(actions);
}

void QualityPage::setImages(const QImage &original, const QImage &detected)
{
    m_original->setImageData(original);
    m_detected->setImageData(detected);
}

DataCenterPage::DataCenterPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent), m_feedback(feedback)
{
    auto *root = new QVBoxLayout(this);
    root->addWidget(pageTitle(
        QStringLiteral("数据中心与追溯"),
        QStringLiteral("按项目和时间段查看作业报告，也可查看操作记录。")));
    m_dataTabs = new QTabWidget;
    auto *reportPage = new QWidget;
    auto *reports = new QVBoxLayout(reportPage);
    auto *filters = new QHBoxLayout;
    m_projectFilter = new QComboBox;
    m_projectFilter->setAccessibleName(QStringLiteral("项目"));
    m_projectFilter->setMinimumContentsLength(10);
    m_projectFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_projectFilter->addItem(QStringLiteral("所有项目"));
    const auto now = QDateTime::currentDateTime();
    m_reportStart = new QDateTimeEdit(QDateTime(now.date().addDays(-29), QTime(0, 0)));
    m_reportEnd = new QDateTimeEdit(QDateTime(now.date(), QTime(23, 59, 59)));
    m_reportStart->setAccessibleName(QStringLiteral("开始时间"));
    m_reportEnd->setAccessibleName(QStringLiteral("结束时间"));
    for (auto *date : {m_reportStart, m_reportEnd}) {
        date->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        date->setCalendarPopup(true);
        date->setMinimumWidth(date->fontMetrics().horizontalAdvance(QStringLiteral("2000-00-00 00:00:00")) + 44);
    }
    auto *queryButton = pageButton(QStringLiteral("查询"), QStringLiteral("primary"));
    auto *pdfButton = pageButton(QStringLiteral("当前任务报告"));
    auto *selectedPdf = pageButton(QStringLiteral("导出所选报告 PDF"));
    selectedPdf->setEnabled(false);
    filters->addWidget(new QLabel(QStringLiteral("项目")));
    filters->addWidget(m_projectFilter, 1);
    filters->addWidget(new QLabel(QStringLiteral("开始")));
    filters->addWidget(m_reportStart);
    filters->addWidget(new QLabel(QStringLiteral("结束")));
    filters->addWidget(m_reportEnd);
    filters->addWidget(queryButton);
    filters->addWidget(pdfButton);
    filters->addWidget(selectedPdf);
    reports->addLayout(filters);
    m_reportTotals = new QLabel;
    m_reportTotals->setWordWrap(true);
    reports->addWidget(m_reportTotals);
    m_reportTable = recordTable({QStringLiteral("结束时间"), QStringLiteral("项目"),
        QStringLiteral("蜂窝板编号"), QStringLiteral("任务编号"), QStringLiteral("实测用胶量（克）")});
    reports->addWidget(m_reportTable, 1);
    m_dataTabs->addTab(reportPage, QStringLiteral("作业报告"));
    connect(queryButton, &QPushButton::clicked, this, &DataCenterPage::queryOperationReports);
    connect(pdfButton, &QPushButton::clicked, this, [this]() { if (reportRequested) reportRequested(); });
    auto *selection = m_reportTable->selectionModel();
    connect(selection, &QItemSelectionModel::selectionChanged, this, [selectedPdf, selection] {
        selectedPdf->setEnabled(selection->hasSelection());
    });
    connect(m_reportTable->model(), &QAbstractItemModel::modelReset, this, [selectedPdf] {
        selectedPdf->setEnabled(false);
    });
    connect(selectedPdf, &QPushButton::clicked, this, [this, selection] {
        const auto selected = selection->selectedRows();
        if (selected.size() != 1 || !selectedReportRequested) return;
        const auto *model = static_cast<RecordModel *>(m_reportTable->model());
        const QStringList row = model->rows.at(selected.first().row());
        selectedReportRequested(row.last(), row.at(3), row.at(2));
    });

    auto *logPage = new QWidget;
    auto *logs = new QVBoxLayout(logPage);
    m_table = recordTable({QStringLiteral("时间"), QStringLiteral("模式"),
        QStringLiteral("级别"), QStringLiteral("操作记录")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);
    logs->addWidget(m_table, 1);

    QHBoxLayout *actions = new QHBoxLayout;
    QPushButton *exportButton = pageButton(
        QStringLiteral("导出操作记录CSV"), QStringLiteral("primary"));
    QPushButton *refreshButton = pageButton(QStringLiteral("刷新记录"));
    actions->addStretch();
    actions->addWidget(exportButton);
    actions->addWidget(refreshButton);
    logs->addLayout(actions);
    m_dataTabs->addTab(logPage, QStringLiteral("操作记录"));
    root->addWidget(m_dataTabs, 1);
    connect(exportButton, &QPushButton::clicked,
            this, [this]() { exportSummary(); });
    connect(refreshButton, &QPushButton::clicked, this, &DataCenterPage::reloadRecords);
    connect(m_dataTabs, &QTabWidget::currentChanged, this, [this] { if (isVisible()) refreshTab(); });
}

TaskManagementPage::TaskManagementPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent)
{
    auto *taskLayout = new QVBoxLayout(this);
    taskLayout->addWidget(pageTitle(QStringLiteral("任务管理"),
        QStringLiteral("任务按所属项目和模型解析状态关联显示；选择一条记录可恢复该任务。")));
    m_tasks = recordTable({QStringLiteral("任务编号"), QStringLiteral("项目"),
                           QStringLiteral("板件编号"), QStringLiteral("模型解析"),
                           QStringLiteral("结果来源")});
    taskLayout->addWidget(m_tasks, 1);
    auto *taskActions = new QHBoxLayout;
    auto *create = pageButton(QStringLiteral("新建任务"));
    auto *resume = pageButton(QStringLiteral("恢复所选任务"));
    auto *refresh = pageButton(QStringLiteral("刷新任务"));
    taskActions->addStretch();
    for (auto *button : {create, resume, refresh}) taskActions->addWidget(button);
    taskLayout->addLayout(taskActions);
    connect(create, &QPushButton::clicked, this, [this] {
        if (newTaskRequested) newTaskRequested();
        refreshTasks();
    });
    connect(resume, &QPushButton::clicked, this, [this, feedback] {
        const auto selected = m_tasks->selectionModel()->selectedRows();
        if (selected.size() != 1) { feedback(QStringLiteral("请先选择要恢复的任务"), true); return; }
        const auto *model = static_cast<RecordModel *>(m_tasks->model());
        const auto row = model->rows.at(selected.first().row());
        if (resumeRequested) resumeRequested(row.last(), row.at(0), row.at(2));
    });
    connect(refresh, &QPushButton::clicked, this, &TaskManagementPage::refreshTasks);
}

ProjectManagementPage::ProjectManagementPage(const PageFeedback &feedback, QWidget *parent)
    : QWidget(parent), m_feedback(feedback)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(pageTitle(
        QStringLiteral("项目管理"),
        QStringLiteral("统一管理当前填胶项目的创建、保存与恢复，并显示项目与任务、模型文件、模型解析之间的关联。项目文件会保存图像、识别参数、蜂窝孔点位、路径和报告草稿。")));

    QGroupBox *projectGroup = new QGroupBox(QStringLiteral("项目操作"));
    QVBoxLayout *projectLayout = new QVBoxLayout(projectGroup);
    QLabel *hint = new QLabel(QStringLiteral("项目导出会将项目文件和关联图片放入同一文件夹。文件导出可单独选择需要复制的文件。"));
    hint->setWordWrap(true);
    projectLayout->addWidget(hint);

    QHBoxLayout *actions = new QHBoxLayout;
    QPushButton *newButton = pageButton(QStringLiteral("新建项目"));
    QPushButton *openButton = pageButton(QStringLiteral("打开项目"));
    QPushButton *saveButton = pageButton(QStringLiteral("保存项目"), QStringLiteral("primary"));
    QPushButton *exportProject = pageButton(QStringLiteral("项目导出"));
    QPushButton *exportFiles = pageButton(QStringLiteral("文件导出"));
    actions->addWidget(newButton);
    actions->addWidget(openButton);
    actions->addWidget(saveButton);
    actions->addWidget(exportProject);
    actions->addWidget(exportFiles);
    actions->addStretch();
    projectLayout->addLayout(actions);
    root->addWidget(projectGroup);

    QGroupBox *associationGroup = new QGroupBox(QStringLiteral("项目关联"));
    QFormLayout *association = new QFormLayout(associationGroup);
    m_nameEdit = new QLineEdit;
    m_nameEdit->setMaxLength(100);
    m_nameEdit->setPlaceholderText(QStringLiteral("未命名项目，可在此填写"));
    m_nameEdit->setToolTip(QStringLiteral("项目名称会随项目保存，并显示在任务管理和主界面"));
    m_projectIdValue = new QLabel;
    m_taskValue = new QLabel;
    m_boardValue = new QLabel;
    m_modelValue = new QLabel;
    m_parseValue = new QLabel;
    for (auto *label : {m_projectIdValue, m_taskValue, m_boardValue, m_modelValue, m_parseValue}) {
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    association->addRow(QStringLiteral("项目名称："), m_nameEdit);
    association->addRow(QStringLiteral("项目编号："), m_projectIdValue);
    association->addRow(QStringLiteral("关联任务："), m_taskValue);
    association->addRow(QStringLiteral("板件编号："), m_boardValue);
    association->addRow(QStringLiteral("模型文件："), m_modelValue);
    association->addRow(QStringLiteral("模型解析："), m_parseValue);

    QHBoxLayout *links = new QHBoxLayout;
    QPushButton *chooseModel = pageButton(QStringLiteral("选择模型文件"));
    QPushButton *parse = pageButton(QStringLiteral("发起模型解析"));
    QPushButton *importResult = pageButton(QStringLiteral("导入解析结果"));
    QPushButton *tasks = pageButton(QStringLiteral("查看任务"));
    QPushButton *dashboard = pageButton(QStringLiteral("返回主监控"));
    for (auto *button : {chooseModel, parse, importResult, tasks, dashboard})
        links->addWidget(button);
    links->addStretch();
    association->addRow(links);
    root->addWidget(associationGroup);
    root->addStretch();

    connect(newButton, &QPushButton::clicked, this, [this]() {
        if (newRequested) newRequested();
    });
    connect(openButton, &QPushButton::clicked, this, [this]() {
        if (openRequested) openRequested();
    });
    connect(saveButton, &QPushButton::clicked, this, [this]() {
        if (saveRequested) saveRequested();
    });
    connect(exportProject, &QPushButton::clicked, this, [this]() {
        if (projectExportRequested) projectExportRequested();
    });
    connect(exportFiles, &QPushButton::clicked, this, [this]() {
        if (fileExportRequested) fileExportRequested();
    });
    connect(chooseModel, &QPushButton::clicked, this, [this]() {
        if (chooseModelRequested) chooseModelRequested();
    });
    connect(parse, &QPushButton::clicked, this, [this]() {
        if (parseRequested) parseRequested();
    });
    connect(importResult, &QPushButton::clicked, this, [this]() {
        if (importResultRequested) importResultRequested();
    });
    connect(tasks, &QPushButton::clicked, this, [this]() {
        if (taskPageRequested) taskPageRequested();
    });
    connect(dashboard, &QPushButton::clicked, this, [this]() {
        if (dashboardRequested) dashboardRequested();
    });
    connect(m_nameEdit, &QLineEdit::editingFinished, this, [this]() {
        if (projectNameChanged) projectNameChanged(m_nameEdit->text().trimmed());
    });

    setAssociation(QString(), QString(), QString(), QString(), QString(),
                   QStringLiteral("未解析"));
}

void ProjectManagementPage::setAssociation(const QString &project, const QString &projectId,
                                           const QString &task, const QString &board,
                                           const QString &modelFile, const QString &parse)
{
    if (!m_nameEdit->hasFocus() && m_nameEdit->text() != project)
        m_nameEdit->setText(project);
    m_projectIdValue->setText(projectId.isEmpty() ? QStringLiteral("—") : projectId);
    m_projectIdValue->setToolTip(projectId);
    m_taskValue->setText(task.isEmpty() ? QStringLiteral("未生成") : task);
    m_boardValue->setText(board.isEmpty() ? QStringLiteral("未填写") : board);
    m_modelValue->setText(modelFile.isEmpty() ? QStringLiteral("未选择")
                                              : QFileInfo(modelFile).fileName());
    m_modelValue->setToolTip(modelFile);
    m_parseValue->setText(parse.isEmpty() ? QStringLiteral("未解析") : parse);
}

void DataCenterPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // The initial Windows show event is still constructing the native window.
    // Wait for it to finish before a cancellable read can enter an event loop.
    QTimer::singleShot(0, this, [this] { if (isVisible()) refreshTab(); });
}

void DataCenterPage::refreshTab()
{
    if (m_dataTabs->currentIndex() == 1) reloadRecords();
    else queryOperationReports();
}

void TaskManagementPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this] { if (isVisible()) refreshTasks(); });
}

void DataCenterPage::showReports()
{
    m_dataTabs->setCurrentIndex(0);
}

void DataCenterPage::showOperationRecords()
{
    m_dataTabs->setCurrentIndex(1);
}

namespace {
struct Operation {
    QString task;
    QString project;
    QString board;
    QDateTime end;
    double grams;
    QString source;
    QString parse;
    QString filePath;
};

bool readOperationHistory(QWidget *owner, QList<Operation> *records)
{
    const QDir directory(QFileInfo(trialLogPath()).absolutePath());
    const auto read = [directory](const std::atomic_bool &cancelled) {
        QHash<QString, Operation> byTask;
        QStringList files = directory.entryList({QStringLiteral("task-*.json")}, QDir::Files);
        if (directory.exists(QStringLiteral("current-project.json")))
            files.append(QStringLiteral("current-project.json"));
        for (const auto &name : files) {
            if (cancelled.load()) break;
            QFile file(directory.filePath(name));
            if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) continue;
            const auto project = QJsonDocument::fromJson(file.readAll()).object();
            if (project.value("schema").toString() != "smartfill-project-v1") continue;
            const auto report = project.value("report").toObject();
            const auto task = report.value("task").toString().trimmed();
            if (task.isEmpty()) continue;
            // The restart pointer may lag behind the per-task archive after an interrupted save.
            if (name == QStringLiteral("current-project.json") && byTask.contains(task)) continue;
            const auto projectName = project.value("projectName").toString().trimmed();
            const auto board = report.value("board").toString().trimmed();
            const auto start = QDateTime::fromString(report.value("start").toString(), Qt::ISODate);
            const auto end = QDateTime::fromString(report.value("end").toString(), Qt::ISODate);
            auto grams = report.value("actualGrams").toDouble(-1);
            if (!std::isfinite(grams) || grams < 0) grams = -1;
            const auto finished = start.isValid() && end >= start && !board.isEmpty() ? end : QDateTime();
            QString parseText = QStringLiteral("未解析");
            const auto parse = project.value("parse").toObject();
            const auto parseStatus = parse.value("status").toString();
            if (parseStatus == QStringLiteral("imported"))
                parseText = QStringLiteral("已回传 %1 孔").arg(parse.value("pointCount").toInt(0));
            else if (parseStatus == QStringLiteral("requested"))
                parseText = QStringLiteral("已请求，等待回传");
            else if (parseStatus == QStringLiteral("failed"))
                parseText = QStringLiteral("解析失败");
            byTask.insert(task, {task, projectName, board, finished, grams,
                report.value("source").toString(), parseText, file.fileName()});
        }
        auto sorted = byTask.values();
        std::sort(sorted.begin(), sorted.end(), [](const Operation &a, const Operation &b) {
            return a.end == b.end ? a.task > b.task : a.end > b.end;
        });
        return sorted;
    };
    return readInBackground(owner, QStringLiteral("正在读取任务记录…"), read, records);
}
} // namespace

void TaskManagementPage::chooseTask(QWidget *owner, const QString &current)
{
    QList<Operation> records;
    if (!readOperationHistory(owner, &records) || records.isEmpty()) return;
    QStringList options;
    int selected = 0;
    for (const auto &record : records) {
        if (record.task==current) selected = options.size();
        QStringList parts{record.project,record.board,record.task};
        parts.removeAll(QString());
        options << parts.join(QStringLiteral("  /  "));
    }
    bool ok = false;
    const auto choice = QInputDialog::getItem(owner, QStringLiteral("选择任务"),
        QStringLiteral("项目 / 蜂窝板编号 / 任务"), options, selected, false, &ok);
    const int index = options.indexOf(choice);
    if (ok && index>=0 && records[index].task!=current && resumeRequested) {
        const auto &record = records[index];
        resumeRequested(record.filePath, record.task, record.board);
    }
}

void TaskManagementPage::refreshTasks()
{
    QList<Operation> records;
    if (!readOperationHistory(this, &records)) return;
    QVector<QStringList> tasks;
    for (const auto &record : records)
        tasks.append(QStringList{record.task, record.project, record.board, record.parse,
                                 record.source, record.filePath});
    static_cast<RecordModel *>(m_tasks->model())->replace(std::move(tasks));
}

void DataCenterPage::queryOperationReports()
{
    QList<Operation> records;
    if (!readOperationHistory(this, &records)) return;
    const bool hadSelection = m_projectFilter->currentIndex() > 0;
    const QString previous = m_projectFilter->currentData().toString();
    m_projectFilter->clear();
    m_projectFilter->addItem(QStringLiteral("所有项目"));
    QSet<QString> projects;
    for (const auto &record : records) projects.insert(record.project);
    if (hadSelection) projects.insert(previous);
    auto projectNames = projects.values();
    projectNames.sort(Qt::CaseInsensitive);
    for (const auto &name : projectNames) {
        m_projectFilter->addItem(name.isEmpty() ? QStringLiteral("未命名项目") : name, name);
        if (hadSelection && name == previous)
            m_projectFilter->setCurrentIndex(m_projectFilter->count() - 1);
    }

    auto *model = static_cast<RecordModel *>(m_reportTable->model());
    QVector<QStringList> rows;
    const auto from = m_reportStart->dateTime();
    const auto to = m_reportEnd->dateTime();
    if (from > to) {
        model->replace({});
        m_reportTotals->setText(QStringLiteral("开始时间不能晚于结束时间。"));
        return;
    }
    const bool filterProject = m_projectFilter->currentIndex() > 0;
    const QString selected = m_projectFilter->currentData().toString();
    QHash<QString, QSet<QString>> boardsByProject;
    double totalGrams = 0;
    int withWeight = 0;
    int withoutWeight = 0;
    const auto presentWeight = [](double grams) { return QString::number(grams, 'f', 2); };
    for (const auto &record : records) {
        if (!record.end.isValid() || (filterProject && record.project != selected) || record.end < from ||
            record.end.toSecsSinceEpoch() > to.toSecsSinceEpoch()) continue;
        boardsByProject[record.project].insert(record.board);
        if (record.grams >= 0) {
            ++withWeight;
            totalGrams += record.grams;
        } else {
            ++withoutWeight;
        }
        const QStringList values = {
            record.end.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
            record.project.isEmpty() ? QStringLiteral("未命名项目") : record.project,
            record.board, record.task,
            record.grams >= 0 ? presentWeight(record.grams) : QStringLiteral("未采集"),
            record.filePath};
        rows.append(values);
    }
    model->replace(std::move(rows));
    int boardCount = 0;
    for (const auto &boards : boardsByProject) boardCount += boards.size();
    QString summary = QStringLiteral("作业板数：%1 块    实测用胶量：%2")
        .arg(boardCount).arg(withWeight > 0 ? presentWeight(totalGrams) + QStringLiteral(" 克")
                                           : QStringLiteral("未采集"));
    if (withoutWeight > 0)
        summary += QStringLiteral("    %1 条作业未采集重量").arg(withoutWeight);
    m_reportTotals->setText(summary);
}

void DataCenterPage::reloadRecords()
{
    struct Log { QVector<QStringList> rows; QString error; };
    const QString path = trialLogPath();
    const auto read = [path](const std::atomic_bool &cancelled) {
        Log result;
        QFile file(path);
        if (!file.exists()) return result;
        if (!file.open(QIODevice::ReadOnly)) { result.error = file.errorString(); return result; }
        while (!file.atEnd() && !cancelled.load()) {
            const auto doc = QJsonDocument::fromJson(file.readLine());
            if (!doc.isObject()) continue;
            const auto record = doc.object();
            result.rows.append(QStringList{record.value("time").toString(), record.value("mode").toString(),
                record.value("level").toString(), displayOperationMessage(record.value("message").toString())});
        }
        return result;
    };
    Log result;
    if (!readInBackground(this, QStringLiteral("正在读取操作记录…"), read, &result)) return;
    if (!result.error.isEmpty()) { m_feedback(result.error, true); return; }
    static_cast<RecordModel *>(m_table->model())->replace(std::move(result.rows));
}

void DataCenterPage::exportSummary()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出操作记录"), QStringLiteral("操作记录.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        m_feedback(QStringLiteral("操作记录导出失败"), true);
        return;
    }
    QTextStream stream(&file);
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
    stream.setCodec("UTF-8");
#endif
    stream << QString::fromUtf8("\xEF\xBB\xBF");
    for (int column = 0; column < m_table->model()->columnCount(); ++column) {
        if (column) stream << ',';
        stream << m_table->model()->headerData(column, Qt::Horizontal).toString();
    }
    stream << '\n';
    for (int row = 0; row < m_table->model()->rowCount(); ++row) {
        for (int column = 0; column < m_table->model()->columnCount(); ++column) {
            if (column) stream << ',';
            QString value = m_table->model()->index(row, column).data().toString();
            value.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            stream << QLatin1Char('"') << value << QLatin1Char('"');
        }
        stream << '\n';
    }
    stream.flush();
    if (stream.status() != QTextStream::Ok || !file.commit()) {
        m_feedback(QStringLiteral("操作记录导出失败"), true);
        return;
    }
    m_feedback(QStringLiteral("操作记录已导出：%1").arg(path), false);
}
