#include <QtWidgets>
#include "BoardCanvas.h"
#include "WorkflowPages.h"
#include <cstdio>
int main(int argc,char **argv){
 QApplication app(argc,argv);BoardCanvas c;
 auto check=[](bool ok,const char *msg){printf("%s %s\n",ok?"PASS":"FAIL",msg);if(!ok)exit(1);};
 auto image=[](const QString &path,int count,int offset){QImage im(400,300,QImage::Format_RGB32);im.fill(Qt::white);QPainter p(&im);p.setPen(Qt::NoPen);p.setBrush(Qt::black);for(int i=0;i<count;++i)p.drawEllipse(QPointF(50+i*80,80+offset),10,10);p.end();im.save(path);};
 image("three.png",3,0);image("four.png",4,25);image("blank.png",0,0);
 check(!c.planPartitionPaths(),"no input no path");
 check(c.showExtractedRegion("three.png") && c.recognize(),"read and recognize actual pixels");
 check(c.points().size()==3,"three targets");
 check(c.planPartitionPaths() && qAbs(c.pathLength()-160)<1,"pixel path length");
 check(c.showExtractedRegion("four.png") && !c.hasPath() && c.points().isEmpty(),"new input clears old results");
 check(c.recognize() && c.points().size()==4,"different input different count");
 check(qAbs(c.points()[0].y()-105)<1,"centers follow image translation");
 check(c.showExtractedRegion("blank.png") && !c.recognize() && !c.planPartitionPaths(),"blank input has no fabricated output");
 check(!c.showExtractedRegion("missing.png") && c.points().isEmpty(),"failed load clears output");
 check(c.showExtractedRegion("four.png") && !c.recognize(100,500,100),"invalid detection settings rejected");
 c.showExtractedRegion("four.png");c.recognize();c.planPartitionPaths();c.resize(800,600);c.show();app.processEvents();c.grab().save("detected.png");
 const auto encode = [](const QVector<QPointF> &points) {
     QJsonArray values;
     for (const auto &point : points) values.append(QJsonArray{point.x(), point.y()});
     return values;
 };
 PathPlanningPage page([](const QString &, bool) {});
 auto preview = page.snapshot();
 preview["threshold"] = 123;
 preview["imagePath"] = "four.png";
 preview["points"] = encode(c.points());
 preview["path"] = encode(c.pathPoints());
 QString error;
 check(page.restore(preview, &error) && page.previewResult().path.size() == 4,
       "page previews a supplied recognition result");
 const auto savedPreview = page.snapshot();
 preview["imagePath"] = "missing.png";
 check(!page.restore(preview, &error) && page.previewResult().path.size() == 4 && page.snapshot() == savedPreview,
       "failed load keeps the current preview");
 page.clearPreview();
 check(page.previewImage().isNull() && page.previewResult().path.isEmpty(),
       "clearing a preview removes both image and path");
 check(page.snapshot().value("points").toArray().isEmpty() && page.snapshot().value("path").toArray().isEmpty() &&
       page.snapshot().value("threshold").toInt() == 123 && savedPreview.value("path").toArray().size() == 4,
       "clearing the page preserves settings and leaves earlier snapshots intact");
 QImage large(3840, 2160, QImage::Format_RGB32);
 large.fill(Qt::darkGray);
 check(large.save("4k-camera.bmp"), "create 4K camera fixture");
 auto largePreview = page.snapshot();
 largePreview["imagePath"] = "4k-camera.bmp";
 int ticks = 0;
 QTimer heartbeat;
 QObject::connect(&heartbeat, &QTimer::timeout, [&] { ++ticks; });
 heartbeat.start(1);
 check(page.restore(largePreview, &error) && page.previewImage().size() == large.size() &&
       !page.imageAsset().isEmpty() && ticks > 0, "4K decode and backup keep the UI event loop responsive");
 return 0;
}
