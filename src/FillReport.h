#ifndef FILLREPORT_H
#define FILLREPORT_H
#include <QDateTime>
#include <QDialog>
#include <QJsonObject>
#include <QStringList>
#include <functional>
class QLineEdit;
class QSpinBox;
class QDoubleSpinBox;
class QDateTimeEdit;
class QCheckBox;
class QLabel;
struct FillReportData {
    QString board, task, operatorName, confirmer;
    QString source = QStringLiteral("未接入设备结果");
    QDateTime start, end;
    int required = -1, filled = -1, tested = -1, passed = -1;
    int refillHoleCount = -1;
    double targetGrams = -1, actualGrams = -1;
    QStringList finalImages;
    QString validate() const;
    QString rate() const;
    QString conclusion() const;
};
bool writeFillReport(const QString &path, const FillReportData &data, QString *error);
class FillReportDialog : public QDialog {
public:
    enum class ImportMode { Manual, Inbox };
    enum class View { Current, Archived };
    explicit FillReportDialog(QWidget *parent = nullptr, View view = View::Current);
    std::function<void()> newReportRequested;
    std::function<void(const QString &)> reportExported;
    void resetTask();
    void setFinalImages(const QStringList &images);
    bool setRefillHoleCount(int count);
    QJsonObject snapshot() const;
    bool restore(const QJsonObject &,QString *error);
    bool importResults(const QJsonObject &, QString *error,
                       const QString &imageDirectory = QString(), ImportMode mode = ImportMode::Manual);
    QString taskId() const;
    QString boardId() const;
private:
    const View m_view;
    QString m_source=QStringLiteral("未接入设备结果");
    QJsonObject m_legacyHoleCounts;
    int m_resultRevision = -1;
    QString m_resultFingerprint;
private:
    FillReportData data() const;
    void updateSummary();
    QLineEdit *m_board, *m_task, *m_operator, *m_confirmer;
    QSpinBox *m_required, *m_filled, *m_tested, *m_passed;
    QDoubleSpinBox *m_target, *m_actual;
    QDateTimeEdit *m_start, *m_end;
    QCheckBox *m_hasTimes;
    QLabel *m_summary;
    QLabel *m_imageSummary;
    QStringList m_finalImages;
    int m_refillHoleCount = -1;
};
#endif
