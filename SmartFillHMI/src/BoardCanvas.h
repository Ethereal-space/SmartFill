#ifndef BOARDCANVAS_H
#define BOARDCANVAS_H
#include <QWidget>
#include <QImage>
#include <QVector>
#include <QPointF>
#include <QJsonArray>
#include <QTransform>
#include <QSet>
#include "CamPlan.h"
class QPainter;
class QWheelEvent;
#include <atomic>
#include <memory>
struct RecognitionControl {std::atomic<bool> cancel{false};std::atomic<int> progress{0};};
struct RecognitionResult {QVector<QPointF> points,path;QString error;};
class BoardCanvas : public QWidget {
 Q_OBJECT
public:
 explicit BoardCanvas(QWidget *parent=nullptr);
 bool showExtractedRegion(const QString &path);
 static QImage readImage(const QString &path, QString *error);
 QVector<QPointF> pathPoints() const {return m_path;}
 QImage image() const {return m_image;}
 void setImageData(const QImage &image){resetBoard();m_image=image;update();}
 void applyRecognition(const RecognitionResult &result);
 static RecognitionResult analyze(const QImage &,int,int,int,std::shared_ptr<RecognitionControl>);
 bool recognize(int threshold=100,int minArea=12,int maxArea=5000);
 bool planPartitionPaths();
 int selectedPartitionHoleCount() const {return m_points.size();}
 double pathLength() const;
 bool hasPath() const {return !m_path.isEmpty();}
 QString error() const {return m_error;}
 QVector<QPointF> points() const {return m_points;}
 bool zoomPartition(qreal factor);
 bool resetPartitionZoom();
 int partitionZoomPercent() const {return qRound(m_zoom*100);}
 void resetBoard();
 void setCamPlan(const CamPlan &plan);
 QJsonObject camDocument() const {return m_camPlan.document;}
 bool hasCamPlan() const {return !m_camPlan.isEmpty();}
 void toggleCamRoutes(){m_camRoutesVisible=!m_camRoutesVisible;update();}
 void resetCamProgress();
 void updateCamNozzle(const QJsonArray &xyz,bool record);
 void clearCamNozzle();
 void markCamFilled(const QString &id);
 int camFilledCount() const {return m_filled.size();}
 bool camNozzleVisible() const {return m_haveNozzle;}
 int camTraceCount() const {return m_trace.size();}
 void setPlaceholderText(const QString &text) {m_placeholder=text;update();}
 enum Layer { Primary, Secondary, InsertNumbers, HoleNumbers };
 void setLayerVisible(Layer layer, bool visible);
 void setAnnotations(const QJsonArray &primary, const QJsonArray &inserts, const QJsonArray &holeIds);
 void setDraft(const QVector<QPointF> &route, int selected);
 void endDraft();
 void setFrame(const QImage &frame) { m_image = frame; update(); }
 double displayScale() const;
signals:
 void imageClicked(QPointF pixel, Qt::MouseButton button);
 void camAnimationChanged();
protected:
 void mousePressEvent(QMouseEvent *event) override;
 void paintEvent(QPaintEvent *) override;
 void wheelEvent(QWheelEvent *) override;
 void mouseMoveEvent(QMouseEvent *) override;
 void mouseReleaseEvent(QMouseEvent *) override;
 void mouseDoubleClickEvent(QMouseEvent *) override;
private:
 QTransform imageTransform() const;
 void paintCamPlan(QPainter &p);
 CamPlan m_camPlan;
 bool m_camRoutesVisible=true,m_panning=false,m_haveNozzle=false;
 QPointF m_pan,m_lastMouse;
 CamPoint m_nozzle;
 QVector<CamPoint> m_trace;
 QSet<QString> m_filled;
 QVector<QPointF> m_primary, m_draft;
 QJsonArray m_inserts, m_holeIds;
 bool m_layers[4] = {true, true, false, false};
 bool m_editing = false;
 int m_selected = -1;
 QImage m_image;
 QVector<QPointF> m_points, m_path;
 qreal m_zoom=1;
 QString m_placeholder=QStringLiteral("请导入图像"),m_error;
};
#endif
