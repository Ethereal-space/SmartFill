#ifndef MODELPARSEEXCHANGE_H
#define MODELPARSEEXCHANGE_H

#include <QJsonObject>
#include <QString>

// File-based association between a SmartFill project and the external
// "蜂窝板材点胶CAM系统" model parser.
//
// The HMI writes <data>/model-exchange/requests/<projectId>.json before the
// parser starts. The parser answers with
// <data>/model-exchange/results/<projectId>.json. The HMI polls the result
// file, validates its association with the current project and task, and then
// applies the hole points through MainWindow::acceptExternalHoleResult().
// The file contract is documented in MODEL_INTERFACE.md.
namespace ModelParseExchange {

// Token used as the file name stem. QUuid::Id128 produces 32 hex characters;
// shorter identifiers are accepted for hand-written test files.
bool isSafeProjectId(const QString &projectId);

QString exchangeRoot();
QString requestsDirectory();
QString resultsDirectory();
QString requestPath(const QString &projectId);
QString resultPath(const QString &projectId);

struct Request {
    QString projectId;
    QString projectName;
    QString task;
    QString board;
    QString modelFile;
    QString imagePath;
    QJsonObject parameters;
    QString requestedAt;

    QJsonObject document() const;
};

struct Result {
    QJsonObject document;
    QString projectId;
    QString task;
    QString board;
    QString producedAt;
};

// Writes the request atomically. The directory is created on demand.
bool writeRequest(const Request &request, QString *error);

// Reads and validates the envelope of a result file. Point and path bounds are
// checked against the parsed image later, by PathPlanningPage::restore().
bool readResult(const QString &path, Result *result, QString *error);

// Moves a consumed result into results/processed or results/rejected so that
// the same file cannot be imported twice. Returns false only when the file
// exists but cannot be moved.
bool archiveResult(const QString &path, bool accepted, QString *error);

} // namespace ModelParseExchange

#endif // MODELPARSEEXCHANGE_H
