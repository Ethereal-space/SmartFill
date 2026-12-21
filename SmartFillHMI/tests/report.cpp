#include "FillReport.h"
#include <QApplication>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
int main(int argc,char **argv){
 QApplication app(argc,argv); int failed=0;
 auto check=[&](bool v,const char *name){std::cout<<(v?"PASS ":"FAIL ")<<name<<std::endl;if(!v)++failed;};
 FillReportData d;QString error;
 check(d.validate().isEmpty() && d.rate()==QStringLiteral("未计算"),"missing not zero");
 check(writeFillReport("missing.pdf",d,&error),"missing export");
 d.board=QStringLiteral("测试板件");d.task="TEST-20261102";d.operatorName=QStringLiteral("测试人员");
 d.required=1000;d.filled=1000;d.tested=1000;d.passed=990;d.targetGrams=1000;d.actualGrams=1010;
 d.refillHoleCount=12;
 d.start=QDateTime::fromString("2026-11-02T10:00:00",Qt::ISODate);d.end=d.start.addSecs(900);
 check(d.validate().isEmpty() && d.rate()=="99.0%","actual calculations");
 check(writeFillReport("test-result.pdf",d,&error),"Chinese PDF export");
 QTemporaryDir photos;
 const QColor colors[] = {Qt::red, Qt::green, Qt::blue, Qt::cyan, Qt::magenta};
 for (int i=0; i<5; ++i) {
  QImage photo(800, 450, QImage::Format_RGB32);
  photo.fill(colors[i]);
  const QString path=photos.filePath(QString::number(i)+".png");
  check(photo.save(path),"prepare test image");
  d.finalImages.append(path);
 }
 check(writeFillReport("with-final-images.pdf",d,&error),"five-image PDF export");
 d.finalImages.clear();
 d.passed=1001;check(!d.validate().isEmpty(),"reject counts");
 QFile f("test-result.pdf");f.open(QIODevice::ReadOnly);auto before=f.readAll();f.close();
 check(!writeFillReport("test-result.pdf",d,&error),"invalid export blocked");
 f.open(QIODevice::ReadOnly);check(f.readAll()==before,"existing file preserved");f.close();
 d.passed=990;d.end=d.start.addSecs(-1);check(!d.validate().isEmpty(),"reject reversed times");
 d.end=d.start;check(!writeFillReport("missing-dir/result.pdf",d,&error),"write error");
 d.required=d.filled=d.tested=d.passed=0;check(d.rate()==QStringLiteral("未计算"),"no division by zero");
 d.required=d.filled=d.tested=d.passed=100;check(d.conclusion()==QStringLiteral("待确认"),"no invented acceptance");
 d.actualGrams=-0.5;check(!d.validate().isEmpty(),"reject negative fractional mass");
 d.actualGrams=-1;check(d.validate().isEmpty(),"allow missing mass");
 d.passed=101;check(d.rate()==QStringLiteral("未计算"),"invalid counts cannot produce rate");
 check(!writeFillReport("invalid.pdf",d,nullptr),"nullable error output");
 FillReportDialog dialog;
 auto oldDraft=dialog.snapshot();oldDraft.remove("countUnit");
 oldDraft["required"]=12;
 check(dialog.restore(oldDraft,&error) && dialog.snapshot().value("required").toInt()==-1
       && dialog.snapshot().value("legacyHoleCounts").toObject().value("required").toInt()==12,
       "retain legacy hole counts without using them as insert counts");
 auto result=dialog.snapshot();
 result["schema"]="smartfill-result-v2";result["board"]="test-board";result["deviceId"]="test-device";
 result["required"]=10;result["filled"]=9;result["tested"]=8;result["passed"]=7;
 result["refillHoleCount"]=0;
 result["finalImages"]=QJsonArray{QStringLiteral("0.png")};
 auto draft=dialog.snapshot();draft["board"]="test-board";
 check(dialog.restore(draft,&error) && dialog.importResults(result,&error,photos.path())
       && dialog.snapshot().value("passed").toInt()==7
       && dialog.snapshot().value("refillHoleCount").toInt(-1)==0
       && dialog.snapshot().value("finalImages").toArray().at(0).toString()==photos.filePath("0.png"),
       "import insert counts and relative final image");
 result["refillHoleCount"]=1.5;
 check(!dialog.importResults(result,&error,photos.path())
       && dialog.snapshot().value("refillHoleCount").toInt(-1)==0,
       "reject fractional refill hole count without replacing previous result");
 dialog.show();QTimer::singleShot(500,[&](){dialog.grab().save("dialog.png");app.quit();});app.exec();
 return failed?1:0;
}
