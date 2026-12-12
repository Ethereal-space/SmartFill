#ifndef WORKFLOWPAGES_H
#define WORKFLOWPAGES_H

#include <QJsonObject>
#include <QJsonArray>
#include <QWidget>
#include "BoardCanvas.h"

#include <functional>

class BoardCanvas;
class QComboBox;
class QDateTimeEdit;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QHideEvent;
class QTableView;
class QTabWidget;

typedef std::function<void(const QString &, bool)> PageFeedback;

class PathPlanningPage : public QWidget
{
public:
    QImage previewImage() const { return m_canvas->image(); }
    RecognitionResult previewResult() const;
    QJsonObject snapshot() const { return m_plan; }
    static bool validSettings(const QJsonObject &);
    const QByteArray &imageAsset() const { return m_asset; }
    // Called after validation and before replacing the current preview.
    bool restore(const QJsonObject &, QString *,
                 const std::function<bool(const QImage &, const RecognitionResult &)> &beforeApply = {},
                 bool *cancelled = nullptr);
    void clearPreview();
    void setCapture(const QImage &image, const RecognitionResult &result, const QByteArray &png);
    void setRoute(bool primary, const QVector<QPointF> &route);
    void setInserts(const QJsonArray &inserts) { m_plan["inserts"] = inserts; }
    explicit PathPlanningPage(const PageFeedback &feedback,
                              QWidget *parent = nullptr);

private:
    QByteArray m_asset;
    unsigned m_previewRequest = 0;
    void refreshSummary();
    void zoom(qreal factor);

    PageFeedback m_feedback;
    BoardCanvas *m_canvas;
    QLabel *m_summary;
    QJsonObject m_plan{{"imagePath", QString()}, {"threshold", 100}, {"minArea", 12}, {"maxArea", 5000},
                       {"points", QJsonArray()}, {"path", QJsonArray()}};
};

class ParameterPage : public QWidget
{
public:
    explicit ParameterPage(const PageFeedback &feedback,
                           QWidget *parent = nullptr);

public:
    QJsonObject buildDocument() const;
    bool applyDocument(const QJsonObject &document, QString *error, bool validateOnly = false);
    bool modelParameterDocument(const QJsonObject &source, QJsonObject *document, QString *error);
    bool allowParameterChanges(const QJsonObject &document, QString *error) const;
    bool unlockParameters();
    void lockParameters();
    void hideEvent(QHideEvent *event) override;
    double refillThresholdMg() const;
    void calculate(bool notify = true);
    void assessCurrentHole();

    PageFeedback m_feedback;
    void setAdminUnlocked(bool unlocked);
    QPushButton *m_adminButton;
    bool m_adminUnlocked = false;
    QDoubleSpinBox *m_travelX;
    QDoubleSpinBox *m_travelY;
    QDoubleSpinBox *m_travelZ;
    QDoubleSpinBox *m_maxSpeed;
    QDoubleSpinBox *m_acceleration;
    QDoubleSpinBox *m_pulseEquivalent;
    QDoubleSpinBox *m_airPressure;
    QDoubleSpinBox *m_airSolenoidFrequency;
    QDoubleSpinBox *m_storageCapacity;
    QDoubleSpinBox *m_particleMass;
    QDoubleSpinBox *m_targetMass;
    QDoubleSpinBox *m_spreadRate;
    QDoubleSpinBox *m_pathLength;
    QLineEdit *m_honeycombModel;
    QDoubleSpinBox *m_foilThickness;
    QDoubleSpinBox *m_cellSide;
    QDoubleSpinBox *m_cellDepth;
    QDoubleSpinBox *m_cellTolerance;
    QComboBox *m_cellDirection;
    QDoubleSpinBox *m_particleDiameter;
    QDoubleSpinBox *m_safeClearance;
    QDoubleSpinBox *m_positionError;
    QDoubleSpinBox *m_measuredOpening;
    QDoubleSpinBox *m_refillThreshold;
    QLabel *m_particleCount;
    QLabel *m_spreadTime;
    QLabel *m_motionTime;
    QLabel *m_requiredOpening;
    QLabel *m_fitResult;
    QJsonArray m_recognizedHoles;
    int m_calculatedParticleCount;
    double m_calculatedSpreadTime;
    double m_calculatedMotionTime;
    double m_calculatedRequiredOpening;
    bool m_currentHoleFillable;
};

class QualityPage : public QWidget
{
public:
    explicit QualityPage(const PageFeedback &feedback,
                         QWidget *parent = nullptr);
    void setImages(const QImage &original, const QImage &detected);

private:
    BoardCanvas *m_original;
    BoardCanvas *m_detected;
};

class DataCenterPage : public QWidget
{
public:
    std::function<void()> reportRequested;
    std::function<void(const QString &path, const QString &task, const QString &board)> selectedReportRequested;
    explicit DataCenterPage(const PageFeedback &feedback,
                            QWidget *parent = nullptr);
    void showOperationRecords();
    void showReports();

private:
    void exportSummary();
    void reloadRecords();
    void queryOperationReports();
    void refreshTab();
    void showEvent(QShowEvent *event) override;

    PageFeedback m_feedback;
    QTabWidget *m_dataTabs;
    QComboBox *m_projectFilter;
    QDateTimeEdit *m_reportStart;
    QDateTimeEdit *m_reportEnd;
    QLabel *m_reportTotals;
    QTableView *m_reportTable;
    QTableView *m_table;
};

class TaskManagementPage : public QWidget
{
public:
    explicit TaskManagementPage(const PageFeedback &feedback, QWidget *parent = nullptr);
    std::function<void(const QString &path, const QString &task, const QString &board)> resumeRequested;
    std::function<void()> newTaskRequested;
    void chooseTask(QWidget *owner, const QString &current);

private:
    void refreshTasks();
    void showEvent(QShowEvent *event) override;
    QTableView *m_tasks;
};

class ProjectManagementPage : public QWidget
{
public:
    std::function<void()> newRequested;
    std::function<void()> openRequested;
    std::function<void()> saveRequested;
    std::function<void()> projectExportRequested;
    std::function<void()> fileExportRequested;
    std::function<void()> chooseModelRequested;
    std::function<void()> parseRequested;
    std::function<void()> importResultRequested;
    std::function<void()> taskPageRequested;
    std::function<void()> dashboardRequested;
    std::function<void(const QString &)> projectNameChanged;
    explicit ProjectManagementPage(const PageFeedback &feedback,
                                   QWidget *parent = nullptr);
    // Mirrors the current project, task, model file and parser state.
    void setAssociation(const QString &project, const QString &projectId,
                        const QString &task, const QString &board,
                        const QString &modelFile, const QString &parse);

private:
    PageFeedback m_feedback;
    QLineEdit *m_nameEdit = nullptr;
    QLabel *m_projectIdValue = nullptr;
    QLabel *m_taskValue = nullptr;
    QLabel *m_boardValue = nullptr;
    QLabel *m_modelValue = nullptr;
    QLabel *m_parseValue = nullptr;
};

#endif // WORKFLOWPAGES_H
