#include "BoardCanvas.h"
#include <QPainter>
#include <QPainterPath>
#include <QImageReader>
#include <QLineF>
#include <QBitArray>
#include <algorithm>
BoardCanvas::BoardCanvas(QWidget *parent):QWidget(parent) {setMinimumSize(420,240);}
void BoardCanvas::resetBoard() {m_image=QImage();m_points.clear();m_path.clear();m_zoom=1;m_error.clear();update();}
bool BoardCanvas::showExtractedRegion(const QString &path) {
 resetBoard();
 m_image = readImage(path, &m_error);
 update();
 return !m_image.isNull();
}

QImage BoardCanvas::readImage(const QString &path, QString *error)
{
 QImageReader reader(path);
 reader.setAutoTransform(true);
 const QSize size = reader.size();
 if (size.isValid() && qint64(size.width()) * size.height() > 25000000) {
     *error = QStringLiteral("图像超过2500万像素，请先裁剪或缩小");
     return {};
 }
 auto image = reader.read().convertToFormat(QImage::Format_RGB32);
 if (image.isNull()) *error = QStringLiteral("图像读取失败：") + reader.errorString();
 return image;
}
// Threshold connected components; candidates are compact dark objects, not semantic hole classifications.
// All centers are measured in original image pixels, with top-left origin.
namespace { struct Engine {
 QImage m_image; QVector<QPointF> m_points,m_path; QString m_error;
 std::shared_ptr<RecognitionControl> control;
bool recognize(int threshold,int minArea,int maxArea) {
 m_points.clear();m_path.clear();m_error.clear();
 if(m_image.isNull()) {m_error=QStringLiteral("请先导入图像");return false;}
 if(threshold<0 || threshold>255 || minArea<1 || maxArea<minArea) {m_error=QStringLiteral("识别参数范围错误");return false;}
 const int w=m_image.width(),h=m_image.height();QBitArray seen(w*h);
 auto dark=[this,w,threshold](int index) {return qGray(reinterpret_cast<const QRgb*>(m_image.constScanLine(index/w))[index%w])<=threshold;};
 QVector<int> queue;
 for(int seed=0;seed<w*h;++seed) {
 if(seed%4096==0){if(control->cancel.load()){m_error=QStringLiteral("已取消");return false;}control->progress.store(int(80.0*seed/(w*h)));}
  if(seen.testBit(seed)) continue;
  seen.setBit(seed);
  if(!dark(seed))continue;
  queue.clear();queue.append(seed);int minX=w,minY=h,maxX=0,maxY=0;double sx=0,sy=0;
  for(int head=0;head<queue.size();++head) {
   if(head%4096==0 && control->cancel.load()){m_error=QStringLiteral("已取消");return false;}
   const int index=queue[head],x=index%w,y=index/w;sx+=x;sy+=y;
   minX=qMin(minX,x);maxX=qMax(maxX,x);minY=qMin(minY,y);maxY=qMax(maxY,y);
   for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
    int nx=x+dx,ny=y+dy;if(nx<0||nx>=w||ny<0||ny>=h)continue;
    int next=ny*w+nx;if(seen.testBit(next))continue;seen.setBit(next);if(dark(next))queue.append(next);
   }
  }
  int area=queue.size(),bw=maxX-minX+1,bh=maxY-minY+1;
  double aspect=double(bw)/bh,fill=double(area)/(bw*bh);
  if(area>=minArea && area<=maxArea && aspect>=0.5 && aspect<=2 && fill>=0.3
     && minX>0 && minY>0 && maxX<w-1 && maxY<h-1) m_points.append(QPointF(sx/area,sy/area));
  if(m_points.size()>2000) {m_points.clear();m_error=QStringLiteral("候选目标过多，请裁剪图像或调整阈值与面积");return false;}
 }
 if(m_points.isEmpty()){m_error=QStringLiteral("未识别到候选目标，请调整阈值、面积或图像对比度");return false;}
 return true;
}
bool planPartitionPaths() {
 m_path.clear();
 if(m_points.isEmpty()){m_error=QStringLiteral("请先识别图像中的候选目标");return false;}
 QVector<QPointF> remaining=m_points;
 while(!remaining.isEmpty()) {
 if(control->cancel.load()){m_error=QStringLiteral("已取消");return false;}control->progress.store(80+20*m_path.size()/m_points.size());
  int best=0;
  for(int i=1;i<remaining.size();++i) {
   if(m_path.isEmpty()? (remaining[i].y()<remaining[best].y() || (remaining[i].y()==remaining[best].y() && remaining[i].x()<remaining[best].x()))
       :QLineF(m_path.last(),remaining[i]).length()<QLineF(m_path.last(),remaining[best]).length()) best=i;
  }
  m_path.append(remaining.takeAt(best));
 }
 return true;
}
}; }
RecognitionResult BoardCanvas::analyze(const QImage &image,int threshold,int minArea,int maxArea,std::shared_ptr<RecognitionControl> control) {
 if (qint64(image.width()) * image.height() > 25000000)
     return {{}, {}, QStringLiteral("图像超过2500万像素")};
 if (!control) control = std::make_shared<RecognitionControl>();
 Engine e;e.m_image=image.convertToFormat(QImage::Format_RGB32);e.control=control;
 RecognitionResult r;
 if(e.recognize(threshold,minArea,maxArea) && e.planPartitionPaths()){r.points=e.m_points;r.path=e.m_path;control->progress=100;}
 r.error=e.m_error;return r;
}
void BoardCanvas::applyRecognition(const RecognitionResult &r){m_points=r.points;m_path=r.path;m_error=r.error;update();}
bool BoardCanvas::recognize(int t,int lo,int hi){auto r=analyze(m_image,t,lo,hi,std::make_shared<RecognitionControl>());applyRecognition(r);return r.error.isEmpty();}
bool BoardCanvas::planPartitionPaths(){return hasPath();}
double BoardCanvas::pathLength() const {double n=0;for(int i=1;i<m_path.size();++i)n+=QLineF(m_path[i-1],m_path[i]).length();return n;}
bool BoardCanvas::zoomPartition(qreal factor) {if(m_image.isNull())return false;m_zoom=qBound(0.5,m_zoom*factor,4.0);update();return true;}
bool BoardCanvas::resetPartitionZoom(){m_zoom=1;update();return !m_image.isNull();}
void BoardCanvas::paintEvent(QPaintEvent *) {
 QPainter p(this);p.fillRect(rect(),QColor("#f7f7f5"));p.setRenderHint(QPainter::Antialiasing);
 if(m_image.isNull()){p.setPen(Qt::gray);p.drawText(rect(),Qt::AlignCenter,m_placeholder);return;}
 const double scale=qMin(double(width()-20)/m_image.width(),double(height()-20)/m_image.height())*m_zoom;
 p.translate((width()-m_image.width()*scale)/2,(height()-m_image.height()*scale)/2);p.scale(scale,scale);p.drawImage(QPoint(0,0),m_image);
 if(hasPath()) {
  QPainterPath route;route.moveTo(m_path.first());for(int i=1;i<m_path.size();++i)route.lineTo(m_path[i]);
  p.setPen(QPen(QColor("#f07b22"),2/scale));p.drawPath(route);
 }
 const auto &points=hasPath()?m_path:m_points;
 for(int i=0;i<points.size();++i){p.setPen(QPen(Qt::white,1/scale));p.setBrush(hasPath()?(i==0?Qt::green:(i==points.size()-1?Qt::red:Qt::blue)):Qt::cyan);p.drawEllipse(points[i],4/scale,4/scale);}
}
