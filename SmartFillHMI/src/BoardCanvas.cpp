#include "BoardCanvas.h"
#include <QPainter>
#include <QWheelEvent>
#include <QDialog>
#include <QVBoxLayout>
#include <QFontMetricsF>
#include <cmath>
#include <QMouseEvent>
#include <QJsonObject>
#include <QImageReader>
#include <QLineF>
#include <QBitArray>
#include <algorithm>
BoardCanvas::BoardCanvas(QWidget *parent):QWidget(parent) {setMinimumSize(420,240);}
void BoardCanvas::resetBoard() {m_camPlan=CamPlan();m_camRoutesVisible=true;m_pan={};m_panning=false;resetCamProgress();m_image=QImage();m_points.clear();m_path.clear();m_zoom=1;m_error.clear();m_primary.clear();m_inserts={};m_holeIds={};endDraft();}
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
bool BoardCanvas::zoomPartition(qreal factor) {if(m_image.isNull()&&!hasCamPlan())return false;m_zoom=qBound(0.5,m_zoom*factor,4.0);update();return true;}
bool BoardCanvas::resetPartitionZoom(){m_zoom=1;m_pan={};update();return !m_image.isNull()||hasCamPlan();}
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
    if(hasCamPlan() && event->button()==Qt::LeftButton){m_panning=true;m_lastMouse=event->localPos();setCursor(Qt::ClosedHandCursor);event->accept();return;}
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
    if(hasCamPlan()){paintCamPlan(painter);return;}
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


void BoardCanvas::setCamPlan(const CamPlan &plan){
    resetBoard();m_camPlan=plan;update();
}
void BoardCanvas::resetCamProgress(){
    m_trace.clear();m_filled.clear();m_haveNozzle=false;update();emit camAnimationChanged();
}
void BoardCanvas::clearCamNozzle(){
    m_haveNozzle=false;update();emit camAnimationChanged();
}
void BoardCanvas::markCamFilled(const QString &id){
    if(!hasCamPlan())return;
    m_filled.insert(id);update();emit camAnimationChanged();
}
void BoardCanvas::updateCamNozzle(const QJsonArray &xyz,bool record){
    if(!hasCamPlan() || xyz.size()!=3)return;
    for(const auto &v:xyz)if(!v.isDouble()||!std::isfinite(v.toDouble()))return;
    m_nozzle={xyz[0].toDouble(),xyz[1].toDouble(),xyz[2].toDouble()};m_haveNozzle=true;
    const auto dist=[](const CamPoint &a,const CamPoint &b){const double x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;return std::sqrt(x*x+y*y+z*z);};
    if(record && (m_trace.isEmpty() || dist(m_trace.last(),m_nozzle)>0.0005)){
        // Merge collinear feedback samples while preserving corners and reversals.
        if(m_trace.size()>1){
            const auto a=m_trace[m_trace.size()-2],b=m_trace.last();
            const double ab=dist(a,b),bc=dist(b,m_nozzle),ac=dist(a,m_nozzle);
            if(ab+bc-ac<0.00005 && ac>ab) m_trace.last()=m_nozzle;
            else m_trace.append(m_nozzle);
        }else m_trace.append(m_nozzle);
    }
    update();emit camAnimationChanged();
}
void BoardCanvas::paintCamPlan(QPainter &p) {
 p.fillRect(rect(),QColor("#10172a"));
 auto bounds=m_camPlan.displayBounds();
 // Include the first actual position so the approach from outside the board is visible.
 if(!m_trace.isEmpty()) {
  const auto start=m_camPlan.project(m_trace.first());
  bounds=bounds.united(QRectF(start-QPointF(1,1),QSizeF(2,2)));
 }
 if(m_haveNozzle) {
  const auto q=m_camPlan.project(m_nozzle);
  bounds=bounds.united(QRectF(q-QPointF(1,1),QSizeF(2,2)));
 }
 const double scale=qMin(qMax(1,width()-86)/bounds.width(),qMax(1,height()-82)/bounds.height())*m_zoom;
 const auto center=bounds.center();
 auto map=[&](const CamPoint &v){const auto q=m_camPlan.project(v);return QPointF(width()/2.0+(q.x()-center.x())*scale+m_pan.x(),height()/2.0-(q.y()-center.y())*scale+m_pan.y());};
 auto anchor=[&](const CamZone &z){if(m_camPlan.scanMode=="PLAN_B")for(const auto &i:z.inserts)if(i.selected)return map(i.center);return map(z.entry);};
 auto badgePosition=[&](const CamZone &z){
  const QPointF original=anchor(z);
  const auto available=[&](const QPointF &position){
   for(const auto &i:z.inserts)if(QLineF(position,map(i.center)).length()<13)return false;
   return true;
  };
  if(available(original))return original;
  for(const QPointF &offset:{QPointF(0,-18),QPointF(18,0),QPointF(-18,0),QPointF(0,18),QPointF(0,-30),QPointF(30,0)})
   if(available(original+offset))return original+offset;
  return original+QPointF(0,-30);
 };
 const auto bc=map(m_camPlan.boardCenter), size=m_camPlan.project(m_camPlan.boardSize)*scale;
 const QRectF board(bc.x()-size.x()/2,bc.y()-size.y()/2,size.x(),size.y());
 p.setPen(QPen(QColor("#65a5ff"),1.5));p.setBrush(QColor("#172653"));p.drawRect(board);
 for(const auto &m:m_camPlan.markers){
  p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(m.small?"#ff3f65":"#26c9ff"),1.5));
  p.drawEllipse(map(m.center),m.radius*scale,m.radius*scale);
 }
 QVector<QPointF> entries;
 for(const auto &z:m_camPlan.zones){
  bool active=false;for(const auto &i:z.inserts)if(i.selected)active=true;
  if(!active)continue;
  entries.append(anchor(z));
  if(z.type.contains("VIRTUAL") && z.diameter>0){p.setPen(QPen(QColor("#ffb800"),1.5,Qt::DashLine));p.setBrush(Qt::NoBrush);p.drawEllipse(map(z.entry),z.diameter*scale/2,z.diameter*scale/2);}
 }
 if(m_camRoutesVisible){
  p.setPen(QPen(QColor("#13d25a"),2));
  for(int i=1;i<entries.size();++i){
   const QLineF edge(entries[i-1],entries[i]);p.drawLine(edge);
   if(edge.length()>24){const auto mid=edge.pointAt(.54);const auto unit=(edge.p2()-edge.p1())/edge.length();const QPointF side(-unit.y(),unit.x());p.drawLine(mid,mid-unit*8+side*4);p.drawLine(mid,mid-unit*8-side*4);}
  }
 }
 if(m_trace.size()>1){
  QPolygonF walked;
  for(const auto &point:m_trace) walked << map(point);
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(QColor("#21e5ff"),2.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
  p.drawPolyline(walked);
 }
 QFont label=p.font();label.setPointSize(8);p.setFont(label);
 QVector<QRectF> occupied;
 struct Caption {QPointF position;QString text;bool selected;};
 QVector<Caption> captions;
 for(const auto &z:m_camPlan.zones){
  bool active=false;for(const auto &i:z.inserts){if(i.selected)active=true;occupied.append(QRectF(map(i.center)-QPointF(5,5),QSizeF(10,10)));}
  if(active)occupied.append(QRectF(badgePosition(z)-QPointF(14,14),QSizeF(28,28)));
 }
 for(const auto &z:m_camPlan.zones){
  QVector<const CamInsert*> selected;for(const auto &i:z.inserts)if(i.selected)selected.append(&i);
  if(m_camRoutesVisible){p.setPen(QPen(QColor("#b1bcd8"),1,Qt::DotLine));for(int i=1;i<selected.size();++i)p.drawLine(map(selected[i-1]->center),map(selected[i]->center));}
  for(const auto &i:z.inserts){
   const auto q=map(i.center);p.setPen(QPen(QColor("#e6eaff"),.8));
   p.setBrush(!i.selected?QColor("#64748b"):(m_filled.contains(i.id)?QColor("#31e576"):QColor("#ff5252")));p.drawEllipse(q,4,4);
   captions.append({q,i.id,i.selected});
  }
  if(selected.isEmpty())continue;
  const auto q=badgePosition(z);
  if(q!=anchor(z)){p.setPen(QPen(QColor("#6da88a"),1,Qt::DotLine));p.drawLine(anchor(z),q);}
  p.setPen(QPen(Qt::white,1.2));p.setBrush(QColor("#10a54c"));p.drawEllipse(q,10,10);
  QFont f=label;f.setPointSize(9);f.setBold(true);p.setFont(f);p.setPen(Qt::white);p.drawText(QRectF(q-QPointF(13,13),QSizeF(26,26)),Qt::AlignCenter,QString::number(z.id));p.setFont(label);
 }
 // Place labels in free screen space rather than piling them on nearby markers.
 const QFontMetricsF metrics(label);
 for(const auto &caption:captions){
  const double w=metrics.horizontalAdvance(caption.text)+4,h=metrics.height()+2;
  QRectF chosen;bool found=false;
  for(double gap:{6.0,16.0,30.0,48.0,70.0}){
   const QVector<QPointF> offsets{{gap,-h-gap},{-w-gap,-h-gap},{gap,gap},{-w-gap,gap},{gap,-h/2},{-w-gap,-h/2},{-w/2,-h-gap},{-w/2,gap}};
   for(const auto &offset:offsets){
    const QRectF candidate(caption.position+offset,QSizeF(w,h));
    if(!QRectF(4,27,width()-8,height()-53).contains(candidate))continue;
    bool conflict=false;for(const auto &other:occupied)if(candidate.intersects(other)){conflict=true;break;}
    if(!conflict){chosen=candidate;found=true;break;}
   }
   if(found)break;
  }
  if(!found)chosen=QRectF(caption.position+QPointF(6,-h-6),QSizeF(w,h));
  occupied.append(chosen.adjusted(-2,-1,2,1));
  if(QLineF(caption.position,chosen.center()).length()>22){p.setPen(QPen(QColor("#7084aa"),.7));p.drawLine(caption.position,chosen.center());}
  p.fillRect(chosen,QColor("#172653"));p.setPen(caption.selected?QColor("#ffe436"):QColor("#97a6bf"));p.drawText(chosen,Qt::AlignCenter,caption.text);
 }
 // Repaint selected points on top of badges where geometry overlaps.
 for(const auto &z:m_camPlan.zones) for(const auto &i:z.inserts) if(i.selected){
  p.setPen(QPen(QColor("#f0f4ff"),0.9));
  p.setBrush(QColor(m_filled.contains(i.id)?"#31e576":"#ff5252"));
  const QPointF q=map(i.center);p.drawEllipse(q,3.8,3.8);
 }
 if(m_haveNozzle){
  const QPointF q=map(m_nozzle);
  p.setBrush(QColor(255,190,35,55));p.setPen(QPen(QColor("#ffcf44"),2));
  p.drawEllipse(q,12,12);p.drawLine(q-QPointF(16,0),q+QPointF(16,0));
  p.drawLine(q-QPointF(0,16),q+QPointF(0,16));
  p.setBrush(QColor("#ffcf44"));p.setPen(Qt::NoPen);p.drawEllipse(q,3,3);
 }
 p.fillRect(QRect(0,0,width(),25),QColor("#10172a"));p.setPen(QColor("#c9d6ee"));
 p.drawText(QRect(8,0,width()-16,25),Qt::AlignLeft|Qt::AlignVCenter,QStringLiteral("%1 平面 · 模型坐标 mm · 滚轮缩放 / 拖动 / 双击放大查看").arg(m_camPlan.plane));
 p.fillRect(QRect(0,height()-24,width(),24),QColor("#10172a"));
 p.drawText(QRect(8,height()-24,width()-16,24),Qt::AlignLeft|Qt::AlignVCenter,QStringLiteral("青线：已走路径  黄准星：喷嘴  红点：待填  绿点：已填"));
}

void BoardCanvas::wheelEvent(QWheelEvent *event) {
 if(!hasCamPlan()){QWidget::wheelEvent(event);return;}
 zoomPartition(event->angleDelta().y()>0?1.15:1/1.15);event->accept();
}
void BoardCanvas::mouseMoveEvent(QMouseEvent *event) {
 if(m_panning){const QPointF position=event->pos();m_pan+=position-m_lastMouse;m_lastMouse=position;update();event->accept();return;}
 QWidget::mouseMoveEvent(event);
}
void BoardCanvas::mouseReleaseEvent(QMouseEvent *event) {
 if(m_panning&&event->button()==Qt::LeftButton){m_panning=false;unsetCursor();event->accept();return;}
 QWidget::mouseReleaseEvent(event);
}
void BoardCanvas::mouseDoubleClickEvent(QMouseEvent *event) {
 if(!hasCamPlan() || event->button()!=Qt::LeftButton){QWidget::mouseDoubleClickEvent(event);return;}
 m_panning=false;unsetCursor();
 // One detail window is enough; double-clicking inside it must not nest dialogs.
 if(window()->objectName()==QStringLiteral("camPlanDetailDialog")){resetPartitionZoom();return;}
 QDialog dialog(this);dialog.setObjectName(QStringLiteral("camPlanDetailDialog"));
 dialog.setWindowTitle(QStringLiteral("规划路径 — 滚轮缩放、左键拖动，双击恢复全图"));
 dialog.resize(1000,820);
 auto *layout=new QVBoxLayout(&dialog);layout->setContentsMargins(4,4,4,4);
 auto *canvas=new BoardCanvas(&dialog);canvas->setCamPlan(m_camPlan);
 canvas->m_camRoutesVisible=m_camRoutesVisible;layout->addWidget(canvas);
 const auto updateDetail=[this,canvas]{
  canvas->m_trace=m_trace;canvas->m_filled=m_filled;
  canvas->m_nozzle=m_nozzle;canvas->m_haveNozzle=m_haveNozzle;canvas->update();
 };
 connect(this,&BoardCanvas::camAnimationChanged,canvas,updateDetail);
 updateDetail();
 dialog.exec();event->accept();
}
