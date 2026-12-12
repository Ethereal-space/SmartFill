#include "BoardCanvas.h"
#include <QPainter>
#include <QMouseEvent>
#include <QJsonObject>
#include <QImageReader>
#include <QLineF>
#include <QBitArray>
#include <algorithm>
BoardCanvas::BoardCanvas(QWidget *parent):QWidget(parent) {setMinimumSize(420,240);}
void BoardCanvas::resetBoard() {m_image=QImage();m_points.clear();m_path.clear();m_zoom=1;m_error.clear();m_primary.clear();m_inserts={};m_holeIds={};endDraft();}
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
double BoardCanvas::displayScale() const
{
    if (m_image.isNull()) return 1;
    return m_zoom * qMin(double(qMax(1, width()-20))/m_image.width(),
                        double(qMax(1, height()-20))/m_image.height());
}

QTransform BoardCanvas::imageTransform() const
{
    const double scale = displayScale();
    return QTransform(scale, 0, 0, scale, (width()-m_image.width()*scale)/2,
                                          (height()-m_image.height()*scale)/2);
}

void BoardCanvas::mousePressEvent(QMouseEvent *event)
{
    if (m_image.isNull()) return;
    const auto pixel = imageTransform().inverted().map(event->localPos());
    if (pixel.x()>=0 && pixel.y()>=0 && pixel.x()<m_image.width() && pixel.y()<m_image.height())
        emit imageClicked(pixel, event->button());
}

void BoardCanvas::setLayerVisible(Layer layer, bool visible)
{
    m_layers[layer] = visible;
    update();
}

void BoardCanvas::setAnnotations(const QJsonArray &primary, const QJsonArray &inserts, const QJsonArray &holeIds)
{
    m_primary.clear();
    for (const auto &entry : primary) {
        const auto xy = entry.toArray();
        m_primary.append(QPointF(xy.at(0).toDouble(), xy.at(1).toDouble()));
    }
    m_inserts = inserts;
    m_holeIds = holeIds;
    update();
}

void BoardCanvas::setDraft(const QVector<QPointF> &route, int selected)
{
    m_editing = true;
    m_draft = route;
    m_selected = selected;
    update();
}

void BoardCanvas::endDraft()
{
    m_editing = false;
    m_draft.clear();
    m_selected = -1;
    update();
}

void BoardCanvas::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#f7f7f5"));
    painter.setRenderHint(QPainter::Antialiasing);
    if (m_image.isNull()) {
        painter.setPen(Qt::gray);
        painter.drawText(rect(), Qt::AlignCenter, m_placeholder);
        return;
    }
    const auto transform = imageTransform();
    painter.setTransform(transform);
    painter.drawImage(QPoint(), m_image);
    painter.resetTransform();
    auto route = [&](const QVector<QPointF> &points, const QColor &color, Qt::PenStyle style) {
        if (points.isEmpty()) return;
        QPolygonF line;
        for (const auto &point : points) line << transform.map(point);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(color, 2, style));
        painter.drawPolyline(line);
        painter.drawEllipse(line.first(), 4, 4);
    };
    if (m_layers[Secondary]) route(m_path, QColor("#dd751b"), Qt::SolidLine);
    if (m_layers[Primary]) route(m_primary, QColor("#1754a2"), Qt::DashLine);
    auto label = [&](QPointF pos, const QString &text, const QColor &color) {
        const auto box = painter.fontMetrics().boundingRect(text).adjusted(-2,-1,2,1);
        const QRectF area(pos, box.size());
        painter.fillRect(area, QColor(255,255,255,225));
        painter.setPen(color);
        painter.drawText(area, Qt::AlignCenter, text);
    };
    for (int i = 0; i < m_points.size(); ++i) {
        const auto pos = transform.map(m_points[i]);
        painter.setPen(Qt::white);
        painter.setBrush(QColor("#247188"));
        painter.drawEllipse(pos, 3, 3);
        if (m_layers[HoleNumbers]) {
            const auto id = m_holeIds.isEmpty() ? QString::number(i+1) : m_holeIds.at(i).toString();
            label(pos+QPointF(4,2), id, Qt::black);
        }
    }
    if (m_layers[InsertNumbers]) {
        for (const auto &entry : m_inserts) {
            const auto item = entry.toObject();
            const auto xy = item["point"].toArray();
            label(transform.map(QPointF(xy.at(0).toDouble(), xy.at(1).toDouble()))-QPointF(0,20),
                  item["id"].toString(), QColor("#114889"));
        }
    }
    if (!m_editing) return;
    route(m_draft, QColor("#008254"), Qt::SolidLine);
    for (int i = 0; i < m_draft.size(); ++i) {
        const auto pos = transform.map(m_draft[i]);
        painter.setPen(QPen(i == m_selected ? Qt::red : Qt::darkGreen, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(pos, 6, 6);
        label(pos+QPointF(4,-18), QString::number(i+1), Qt::darkGreen);
    }
}
