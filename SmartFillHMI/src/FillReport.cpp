#include <QPageSize>
#include <QFontMetricsF>
#include "FillReport.h"
#include "TrialLog.h"
#include <QCheckBox>
#include <QApplication>
#include <QClipboard>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QJsonDocument>
#include <QJsonArray>
#include <QImageReader>
#include <QDesktopServices>
#include <QUrl>
#include <QCryptographicHash>
#include <QSpinBox>
#include <QUuid>
#include <cmath>

QString FillReportData::validate() const {
    if (required < -1 || filled < -1 || tested < -1 || passed < -1)
        return QStringLiteral("埋件数不能为负数");
    if (refillHoleCount < -1 || refillHoleCount > 10000000)
        return QStringLiteral("待补填孔数格式无效");
    if ((required >= 0 && filled > required) || (filled >= 0 && tested > filled)
        || (required >= 0 && tested > required) || (tested >= 0 && passed > tested))
        return QStringLiteral("请核对埋件数：合格 ≤ 已检验 ≤ 已填 ≤ 应填");
    if (passed >= 0 && tested < 0) return QStringLiteral("提供检验合格数时，请同时提供已检验埋件数");
    if (start.isValid() != end.isValid() || (start.isValid() && end < start))
        return QStringLiteral("结束时间不能早于开始时间");
    if (!std::isfinite(targetGrams) || !std::isfinite(actualGrams)
        || (targetGrams < 0 && targetGrams != -1) || (actualGrams < 0 && actualGrams != -1))
        return QStringLiteral("用胶量无效");
    return QString();
}
QString FillReportData::rate() const {
    return validate().isEmpty() && tested > 0 && passed >= 0 ? QString::number(100.0 * passed / tested, 'f', 1) + "%" : QStringLiteral("未计算");
}
QString FillReportData::conclusion() const {
    return tested >= 0 && passed >= 0 && passed < tested ? QStringLiteral("存在未合格埋件") : QStringLiteral("待确认");
}
static QString countText(int n) { return n < 0 ? QStringLiteral("未采集") : QString::number(n) + QStringLiteral(" 件"); }
static QString refillText(int n) { return n < 0 ? QStringLiteral("未采集") : QString::number(n) + QStringLiteral(" 孔"); }
static QString massText(double n) { return n < 0 ? QStringLiteral("未采集") : QString::number(n, 'f', 1) + QStringLiteral(" 克"); }
static QString infoText(const QString &s) { return s.trimmed().isEmpty() ? QStringLiteral("未填写") : s.trimmed(); }

bool writeFillReport(const QString &path, const FillReportData &d, QString *error) {
    QString localError;
    if (!error) error = &localError;
    *error = d.validate();
    if (!error->isEmpty()) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) { *error = file.errorString(); return false; }
    bool painted = false;
    {
        QPdfWriter pdf(&file);
        pdf.setPageSize(QPageSize(QSizeF(297, 167.0625), QPageSize::Millimeter));
        pdf.setPageMargins(QMarginsF(0,0,0,0));
        pdf.setResolution(144);
        pdf.setTitle(QStringLiteral("填胶作业报告"));
        pdf.setCreator(QStringLiteral("SmartFillHMI"));
        QPainter p;
        if (!p.begin(&pdf)) { *error = QStringLiteral("无法创建 PDF 页面"); return false; }
        p.scale(pdf.width()/1280.0, pdf.height()/720.0);
        auto text = [&](const QString &s, QRectF rect, int size, bool bold = false, QColor color = QColor("#222222")) {
            QFont font(QStringLiteral("Microsoft YaHei")); font.setPixelSize(size); font.setBold(bold);
            p.setFont(font); p.setPen(color);
            // Fit long identifiers without allowing them to cross into adjacent fields.
            while (QFontMetricsF(p.font()).horizontalAdvance(s) > rect.width() && font.pixelSize() > 13) {
                font.setPixelSize(font.pixelSize()-1); p.setFont(font);
            }
            p.drawText(rect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                       QFontMetricsF(p.font()).elidedText(s, Qt::ElideRight, rect.width()));
        };
        text(QStringLiteral("填胶作业报告"), {60,32,1160,65},42,true);
        const QStringList first = {QStringLiteral("板件编号：")+infoText(d.board), QStringLiteral("任务编号：")+infoText(d.task), QStringLiteral("操作人：")+infoText(d.operatorName)};
        const QStringList second = {QStringLiteral("作业日期：")+(d.start.isValid()?d.start.toString("yyyy-MM-dd"):QStringLiteral("未采集")), QStringLiteral("开始：")+(d.start.isValid()?d.start.toString("MM-dd HH:mm:ss"):QStringLiteral("未采集")), QStringLiteral("结束：")+(d.end.isValid()?d.end.toString("MM-dd HH:mm:ss"):QStringLiteral("未采集"))};
        for(int i=0;i<3;++i) { text(first[i],{60.0+i*390,113,375,42},25); text(second[i],{60.0+i*390,160,375,42},25); }
        const QString duration = d.start.isValid() && d.end.isValid() ? QString::number(d.start.secsTo(d.end)/60.0,'f',1)+QStringLiteral(" 分钟") : QStringLiteral("未采集");
        const QList<QStringList> rows = {
            {QStringLiteral("应填埋件数"),countText(d.required),QStringLiteral("已填埋件数"),countText(d.filled)},
            {QStringLiteral("已检验埋件数"),countText(d.tested),QStringLiteral("未检验埋件数"),countText(d.required>=0 && d.tested>=0?d.required-d.tested:-1)},
            {QStringLiteral("合格率"),d.rate(),QStringLiteral("未合格埋件数"),countText(d.tested>=0 && d.passed>=0?d.tested-d.passed:-1)},
            {QStringLiteral("作业用时"),duration,QStringLiteral("末态图片数"),QStringLiteral("%1 张").arg(d.finalImages.size())},
            {QStringLiteral("目标用胶量"),massText(d.targetGrams),QStringLiteral("检验合格数"),countText(d.passed)}};
        for(int r=0;r<rows.size();++r) for(int c=0;c<4;++c) {
            QRectF box(60+c*290,228+r*52,290,52);
            p.fillRect(box,c%2?Qt::white:QColor("#F2F2F2"));p.setPen(QColor("#CCCCCC"));p.drawRect(box);
            text(rows[r][c],box.adjusted(10,0,-10,0),27,c%2);
        }
        text(QStringLiteral("待补填孔数：")+refillText(d.refillHoleCount),{60,492,1160,45},25,true);
        text(QStringLiteral("本次结果：")+d.conclusion(),{60,545,780,62},38,true);
        text(QStringLiteral("确认人：")+infoText(d.confirmer),{850,555,370,48},26);
        text(QStringLiteral("数据来源：%1。合格率按已检验埋件数计算。").arg(d.source),{60,628,1160,32},20,false,QColor("#666666"));
        text(QStringLiteral("导出时间：")+QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"),{60,663,1160,28},18,false,QColor("#666666"));
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        for (int i = 0; i < d.finalImages.size(); ++i) {
            const int slot = i % 4;
            if (slot == 0) {
                if (!pdf.newPage()) { *error = QStringLiteral("无法创建图片页"); return false; }
                text(QStringLiteral("填胶末态图片"), {60,30,1160,64}, 36, true);
                text(QStringLiteral("板件编号：%1   任务编号：%2").arg(infoText(d.board), infoText(d.task)),
                     {60,94,1160,32}, 20);
            }
            QImageReader reader(d.finalImages.at(i));
            reader.setAutoTransform(true);
            const QSize original = reader.size();
            if (original.isValid() && (original.width() > 1400 || original.height() > 1000))
                reader.setScaledSize(original.scaled(1400, 1000, Qt::KeepAspectRatio));
            const QImage image = reader.read();
            if (image.isNull()) {
                *error = QStringLiteral("末态图片无法读取：%1").arg(d.finalImages.at(i));
                return false;
            }
            const QRectF box(60 + (slot / 2) * 590, 140 + (slot % 2) * 266, 570, 230);
            const QSizeF size = QSizeF(image.size()).scaled(box.size(), Qt::KeepAspectRatio);
            p.drawImage(QRectF(box.center() - QPointF(size.width()/2, size.height()/2), size), image);
            text(QStringLiteral("图片 %1").arg(i+1), {box.left(),box.bottom(),box.width(),28}, 18);
        }
        painted = p.end();
    }
    if (!painted || file.error()!=QFileDevice::NoError) { *error=QStringLiteral("PDF 写入失败"); return false; }
    if (!file.commit()) { *error=file.errorString(); return false; }
    return true;
}

FillReportDialog::FillReportDialog(QWidget *parent, View view):QDialog(parent), m_view(view) {
    const bool archived = view == View::Archived;
    setWindowTitle(archived ? QStringLiteral("所选任务填胶报告") : QStringLiteral("当前任务填胶报告"));
    resize(790,610);
    QGridLayout *g=new QGridLayout(this);
    auto *note=new QLabel(archived ? QStringLiteral("核对板件和任务编号后导出。人员信息可在本次 PDF 中补填。")
                                   : QStringLiteral("填写板件和人员信息，导入本任务设备结果后生成报告。缺少结果时保留未采集。"));
    note->setWordWrap(true); g->addWidget(note,0,0,1,4);
    // Match the project/result validator so accepted identifiers are never truncated.
    auto edit=[&](const QString &label,int row,int col) { auto *e=new QLineEdit; e->setMaxLength(100);g->addWidget(new QLabel(label),row,col);g->addWidget(e,row,col+1);return e; };
    m_board=edit(QStringLiteral("板件编号"),1,0);m_task=edit(QStringLiteral("任务编号"),1,2);m_task->setReadOnly(true);
    QFont boardFont = m_board->font();
    boardFont.setBold(true);
    m_board->setFont(boardFont);
    m_operator=edit(QStringLiteral("操作人"),2,0);m_confirmer=edit(QStringLiteral("确认人"),2,2);
    auto count=[&](const QString &label,int row,int col) { auto *e=new QSpinBox;e->setRange(-1,10000000);e->setSpecialValueText(QStringLiteral("未采集"));g->addWidget(new QLabel(label),row,col);g->addWidget(e,row,col+1);return e; };
    m_required=count(QStringLiteral("应填埋件数"),3,0);m_filled=count(QStringLiteral("已填埋件数"),3,2);
    m_tested=count(QStringLiteral("已检验埋件数"),4,0);
    m_passed=count(QStringLiteral("检验合格数"),5,2);
    auto mass=[&](const QString &label,int col) { auto *e=new QDoubleSpinBox;e->setRange(-1,10000000);e->setDecimals(1);e->setSpecialValueText(QStringLiteral("未采集"));e->setSuffix(QStringLiteral(" 克"));g->addWidget(new QLabel(label),5,col);g->addWidget(e,5,col+1);return e; };
    m_target=mass(QStringLiteral("目标用胶量"),0);
    m_actual=new QDoubleSpinBox(this);
    m_actual->setRange(-1,10000000);
    m_actual->hide();
    m_hasTimes=new QCheckBox(QStringLiteral("填写实际作业起止时间"));g->addWidget(m_hasTimes,6,0,1,4);
    m_start=new QDateTimeEdit;m_end=new QDateTimeEdit;
    for(auto *e:{m_start,m_end}){e->setDisplayFormat("yyyy-MM-dd HH:mm:ss");e->setCalendarPopup(true);}
    g->addWidget(new QLabel(QStringLiteral("开始时间")),7,0);g->addWidget(m_start,7,1);
    g->addWidget(new QLabel(QStringLiteral("结束时间")),7,2);g->addWidget(m_end,7,3);
    m_summary=new QLabel;m_summary->setWordWrap(true);g->addWidget(m_summary,8,0,1,4);
    auto *clear=new QPushButton(QStringLiteral("新建报告"));auto *save=new QPushButton(QStringLiteral("导出 PDF"));auto *close=new QPushButton(QStringLiteral("关闭"));
    g->addWidget(clear,9,0);g->addWidget(close,9,2);g->addWidget(save,9,3);
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    connect(clear, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("新建报告"),
                                  QStringLiteral("保存当前任务并新建报告？")) != QMessageBox::Yes) return;
        if (newReportRequested) newReportRequested();
        else resetTask();
    });
    for(auto *e:{m_required,m_filled,m_tested,m_passed})connect(e,QOverload<int>::of(&QSpinBox::valueChanged),this,[this]{updateSummary();});
    connect(m_hasTimes,&QCheckBox::toggled,this,[this](bool on){m_start->setEnabled(on);m_end->setEnabled(on);updateSummary();});
    for (auto *e : {m_start, m_end}) connect(e, &QDateTimeEdit::dateTimeChanged, this, [this] { updateSummary(); });
    for (auto *e : {m_target, m_actual}) connect(e, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this] { updateSummary(); });
    connect(save,&QPushButton::clicked,this,[this]{
        const auto d=data();QString error=d.validate();
        if(d.board.trimmed().isEmpty() || d.operatorName.trimmed().isEmpty())error=QStringLiteral("请填写板件编号和操作人");
        if(!error.isEmpty()){QMessageBox::warning(this,QStringLiteral("请核对数据"),error);return;}
        QFileDialog chooser(this,QStringLiteral("保存填胶报告 · 板件 %1 · 任务 %2").arg(d.board, d.task));
        chooser.setAcceptMode(QFileDialog::AcceptSave);
        chooser.setNameFilter(QStringLiteral("PDF 文件 (*.pdf)"));
        chooser.setDefaultSuffix(QStringLiteral("pdf"));
        QSettings settings;
        const QString lastDirectory = settings.value(QStringLiteral("report/exportDirectory")).toString();
        if (QDir(lastDirectory).exists() && !lastDirectory.isEmpty()) chooser.setDirectory(lastDirectory);
        chooser.selectFile(QStringLiteral("填胶报告_")+d.task+".pdf");
        if(chooser.exec()!=QDialog::Accepted || chooser.selectedFiles().isEmpty())return;
        const QString path=chooser.selectedFiles().first();
        if(!writeFillReport(path,d,&error)){QMessageBox::warning(this,QStringLiteral("导出失败"),error);return;}
        settings.setValue(QStringLiteral("report/exportDirectory"), QFileInfo(path).absolutePath());
        if (reportExported) reportExported(path);
        else appendTrialLog(QStringLiteral("INFO"),QStringLiteral("填胶 PDF 报告已导出：")+path);
        QMessageBox::information(this,QStringLiteral("导出成功"),QStringLiteral("报告已保存：\n")+path);
    });
    auto *importButton=new QPushButton(QStringLiteral("导入设备结果"));g->addWidget(importButton,10,0,1,2);
    auto *inboxButton=new QPushButton(QStringLiteral("结果接收目录"));g->addWidget(inboxButton,10,2,1,2);
    auto *chooseImages=new QPushButton(QStringLiteral("选择末态图片"));
    auto *clearImages=new QPushButton(QStringLiteral("清除图片"));
    m_imageSummary=new QLabel;
    g->addWidget(m_imageSummary,11,0,1,2);
    g->addWidget(chooseImages,11,2);
    g->addWidget(clearImages,11,3);
    connect(chooseImages,&QPushButton::clicked,this,[this]{
        const auto files=QFileDialog::getOpenFileNames(this,QStringLiteral("选择本次填胶末态图片"),QString(),
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp)"));
        if (files.isEmpty()) return;
        setFinalImages(files);
    });
    connect(clearImages,&QPushButton::clicked,this,[this]{setFinalImages({});});
    connect(inboxButton,&QPushButton::clicked,this,[this]{
      const QString dir=QFileInfo(trialLogPath()).absolutePath()+"/results";QDir().mkpath(dir);
      const QString filename=QString::fromLatin1(QCryptographicHash::hash(taskId().toUtf8(),QCryptographicHash::Sha256).toHex())+".json";
      QApplication::clipboard()->setText(filename);QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
      QMessageBox::information(this,QStringLiteral("自动接收结果"),QStringLiteral("本任务结果文件名已复制：\n")+filename+QStringLiteral("\n设备程序将文件完整写入此目录后，系统每2秒自动读取。"));
    });
    connect(importButton,&QPushButton::clicked,this,[this]{
      QString path=QFileDialog::getOpenFileName(this,QStringLiteral("导入本任务结果"),QString(),QStringLiteral("结果 JSON (*.json)"));if(path.isEmpty())return;
      QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>1024*1024){QMessageBox::warning(this,QStringLiteral("导入失败"),QStringLiteral("文件无法读取或超过1MB"));return;}
      QJsonParseError parse;auto doc=QJsonDocument::fromJson(f.readAll(),&parse);QString error;
      if(parse.error!=QJsonParseError::NoError||!doc.isObject()||!importResults(doc.object(),&error,QFileInfo(path).absolutePath())){QMessageBox::warning(this,QStringLiteral("导入失败"),error.isEmpty()?QStringLiteral("JSON 格式错误"):error);return;}
      updateSummary();
    });
    for(auto *e:{m_required,m_filled,m_tested,m_passed})e->setEnabled(false);
    for(auto *e:{m_target,m_actual})e->setEnabled(false);
    m_hasTimes->hide();m_start->setReadOnly(true);m_end->setReadOnly(true);
    if (archived) {
        for (auto *button : {clear, importButton, inboxButton, chooseImages, clearImages}) button->hide();
    }
    resetTask();
}
void FillReportDialog::resetTask(){
    m_finalImages.clear();
    m_refillHoleCount=-1;
    m_resultRevision=-1;
    m_resultFingerprint.clear();
    m_legacyHoleCounts={};
    m_source=QStringLiteral("未接入设备结果");
    m_board->setReadOnly(m_view == View::Archived);
    m_board->clear();m_operator->clear();m_confirmer->clear();
    m_task->setText(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")+"-"+QUuid::createUuid().toString(QUuid::Id128).left(6));
    for(auto *e:{m_required,m_filled,m_tested,m_passed})e->setValue(-1);
    m_target->setValue(-1);m_actual->setValue(-1);m_hasTimes->setChecked(false);
    m_start->setDateTime(QDateTime::currentDateTime());m_end->setDateTime(QDateTime::currentDateTime());
    m_start->setEnabled(false);m_end->setEnabled(false);updateSummary();
}
FillReportData FillReportDialog::data()const{
    FillReportData d;d.source=m_source;d.board=m_board->text();d.task=m_task->text();d.operatorName=m_operator->text();d.confirmer=m_confirmer->text();
    d.required=m_required->value();d.filled=m_filled->value();d.tested=m_tested->value();d.passed=m_passed->value();
    d.refillHoleCount=m_refillHoleCount;
    d.targetGrams=m_target->value();d.actualGrams=m_actual->value();d.finalImages=m_finalImages;
    if(m_hasTimes->isChecked()){d.start=m_start->dateTime();d.end=m_end->dateTime();}return d;
}
void FillReportDialog::updateSummary(){const auto d=data();m_summary->setText(d.validate().isEmpty()?QStringLiteral("合格率：%1    本次结果：%2    待补填孔数：%3").arg(d.rate(),d.conclusion(),refillText(d.refillHoleCount)):d.validate());
 m_imageSummary->setText(QStringLiteral("末态图片：%1 张").arg(m_finalImages.size()));
}

void FillReportDialog::setFinalImages(const QStringList &images)
{
    m_finalImages = images;
    updateSummary();
}

bool FillReportDialog::setRefillHoleCount(int count)
{
    if (count < -1 || count > 10000000) return false;
    m_refillHoleCount = count;
    updateSummary();
    return true;
}

QString FillReportDialog::taskId() const{return m_task->text();}
QString FillReportDialog::boardId() const{return m_board->text();}
QJsonObject FillReportDialog::snapshot() const {
 auto d=data();return {{"task",d.task},{"board",d.board},{"operator",d.operatorName},{"confirmer",d.confirmer},
 {"required",d.required},{"filled",d.filled},{"tested",d.tested},{"passed",d.passed},{"targetGrams",d.targetGrams},{"actualGrams",d.actualGrams},
 {"start",d.start.toString(Qt::ISODate)},{"end",d.end.toString(Qt::ISODate)},{"source",d.source},
 {"countUnit","insert"},{"refillHoleCount",d.refillHoleCount},
 {"resultRevision",m_resultRevision},{"resultFingerprint",m_resultFingerprint},
 {"finalImages",QJsonArray::fromStringList(d.finalImages)},{"legacyHoleCounts",m_legacyHoleCounts}};
}
bool FillReportDialog::restore(const QJsonObject &o,QString *error){
 FillReportData d;
 for(const auto &key:{"required","filled","tested","passed"}){
  auto v=o.value(key);double n=v.toDouble(-2);if(!v.isDouble()||n < -1||n>10000000||std::floor(n)!=n){*error=QStringLiteral("计数格式无效");return false;}
 }
 if (o.contains("refillHoleCount")) {
  const auto value = o.value("refillHoleCount");
  const int count = value.toInt(-2);
  if (count < -1 || count > 10000000) {*error=QStringLiteral("待补填孔数格式无效");return false;}
  d.refillHoleCount=count;
 }
 for(const auto &key:{"targetGrams","actualGrams"}){
  auto v=o.value(key);if(!v.isDouble()||v.toDouble()>10000000){*error=QStringLiteral("重量格式无效");return false;}
 }
 for(const auto &key:{"task","board","operator","confirmer","source","start","end"})if(!o.value(key).isString()||o.value(key).toString().size()>100){*error=QStringLiteral("任务信息格式无效");return false;}
 d.task=o.value("task").toString();if(d.task.isEmpty()){*error=QStringLiteral("缺少任务编号");return false;}
 const int revision=o.value("resultRevision").isUndefined() ? -1 : o.value("resultRevision").toInt(-2);
 if (revision < -1) {*error=QStringLiteral("结果版本号格式无效");return false;}
 d.required=o.value("required").toInt();d.filled=o.value("filled").toInt();d.tested=o.value("tested").toInt();d.passed=o.value("passed").toInt();
 const bool insertCounts=o.value("countUnit").toString()=="insert";
 QJsonObject legacy=o.value("legacyHoleCounts").toObject();
 if (!insertCounts && (d.required>=0 || d.filled>=0 || d.tested>=0 || d.passed>=0)) {
     legacy={{"required",d.required},{"filled",d.filled},{"tested",d.tested},{"passed",d.passed}};
     d.required=d.filled=d.tested=d.passed=-1;
 }
 const auto images = o.value("finalImages");
 if (!images.isUndefined() && !images.isArray()) {
     *error=QStringLiteral("末态图片列表格式无效");return false;
 }
 for (const auto &image : images.toArray()) {
     if (!image.isString() || image.toString().trimmed().isEmpty()) {
         *error=QStringLiteral("末态图片路径格式无效");return false;
     }
     d.finalImages.append(image.toString());
 }
 d.targetGrams=o.value("targetGrams").toDouble();d.actualGrams=o.value("actualGrams").toDouble();
 d.start=QDateTime::fromString(o.value("start").toString(),Qt::ISODate);d.end=QDateTime::fromString(o.value("end").toString(),Qt::ISODate);
 if((!o.value("start").toString().isEmpty()&&!d.start.isValid())||(!o.value("end").toString().isEmpty()&&!d.end.isValid())){*error=QStringLiteral("时间格式无效");return false;}
 *error=d.validate();if(!error->isEmpty())return false;
 m_finalImages=d.finalImages;
 m_refillHoleCount=d.refillHoleCount;
 m_resultRevision=revision;
 m_resultFingerprint=o.value("resultFingerprint").toString();
 m_legacyHoleCounts=legacy;
 m_task->setText(d.task);m_board->setText(o.value("board").toString());m_operator->setText(o.value("operator").toString());m_confirmer->setText(o.value("confirmer").toString());
 m_required->setValue(d.required);m_filled->setValue(d.filled);m_tested->setValue(d.tested);m_passed->setValue(d.passed);
 m_target->setValue(d.targetGrams);m_actual->setValue(d.actualGrams);m_source=o.value("source").toString();m_board->setReadOnly(m_view == View::Archived || m_source.startsWith(QStringLiteral("设备结果文件")));
 m_hasTimes->setChecked(d.start.isValid());if(d.start.isValid()){m_start->setDateTime(d.start);m_end->setDateTime(d.end);}updateSummary();return true;
}
bool FillReportDialog::importResults(const QJsonObject &o, QString *error,
                                    const QString &imageDirectory, ImportMode mode){
 if(o.value("schema").toString()!="smartfill-result-v2" || o.value("countUnit").toString()!="insert"){
 *error=QStringLiteral("请使用按埋件计数的 smartfill-result-v2 结果文件");return false;}
 if(o.value("task").toString()!=taskId() || m_board->text().trimmed().isEmpty() || o.value("board").toString()!=m_board->text()){
 *error=QStringLiteral("结果格式、任务编号或板件编号不匹配，请先填写本任务板件编号");return false;}
 if(o.value("deviceId").toString().trimmed().isEmpty()){*error=QStringLiteral("缺少设备编号");return false;}
 const int revision=o.contains("resultRevision") ? o.value("resultRevision").toInt(-2) : -1;
 if (revision < -1) {*error=QStringLiteral("结果版本号必须为非负整数，或用 -1 表示未提供");return false;}
 const QString fingerprint=QString::fromLatin1(QCryptographicHash::hash(
     QJsonDocument(o).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
 if (fingerprint==m_resultFingerprint) {error->clear();return true;}
 if (m_source.startsWith(QStringLiteral("设备结果文件"))) {
  if (m_resultRevision >= 0) {
   if (revision <= m_resultRevision) {
    *error=QStringLiteral("结果版本未更新，已保留当前结果");return false;
   }
  } else {
   const auto currentEnd=data().end;
   const auto incomingEnd=QDateTime::fromString(o.value("end").toString(),Qt::ISODate);
   if (currentEnd.isValid() && (!incomingEnd.isValid() || incomingEnd < currentEnd)) {
    *error=QStringLiteral("结果时间早于当前记录或缺失，已保留当前结果");return false;
   }
   if (mode==ImportMode::Inbox && revision<0 &&
       ((!currentEnd.isValid() && !incomingEnd.isValid()) || incomingEnd==currentEnd)) {
    *error=QStringLiteral("无法确定结果先后，请提供结果版本号或手动确认导入");return false;
   }
  }
 }
 QJsonObject merged=snapshot();
 for(const auto &key:{"required","filled","tested","passed","targetGrams","start","end"}){if(!o.contains(key)){*error=QStringLiteral("结果缺少字段：")+key;return false;}merged[key]=o.value(key);}
 merged["actualGrams"]=o.contains("actualGrams") ? o.value("actualGrams") : QJsonValue(-1);
 if (o.contains("refillHoleCount")) merged["refillHoleCount"]=o.value("refillHoleCount");
 if (o.contains("finalImages")) {
  if (!o.value("finalImages").isArray()) {*error=QStringLiteral("末态图片列表格式无效");return false;}
  QJsonArray images;
  for (const auto &entry : o.value("finalImages").toArray()) {
   QString path=entry.toString();
   if (path.trimmed().isEmpty()) {*error=QStringLiteral("末态图片路径格式无效");return false;}
   if (QFileInfo(path).isRelative()) {
    if (imageDirectory.isEmpty()) {*error=QStringLiteral("末态图片需要绝对路径");return false;}
    path=QDir(imageDirectory).absoluteFilePath(path);
   }
   if (!QImageReader(path).canRead()) {*error=QStringLiteral("末态图片无法读取：")+path;return false;}
   images.append(path);
  }
  merged["finalImages"]=images;
 }
 merged["source"]=QStringLiteral("设备结果文件 / ")+o.value("deviceId").toString();
 merged["resultRevision"]=revision;
 merged["resultFingerprint"]=fingerprint;
 return restore(merged,error);
}
