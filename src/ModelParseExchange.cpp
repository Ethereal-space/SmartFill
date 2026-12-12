#include "ModelParseExchange.h"

#include "TrialLog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>

namespace {

constexpr int maxResultBytes = 1024 * 1024;
constexpr int maxPoints = 2000;
constexpr int maxTextLength = 100;

QString dataDirectory()
{
    return QFileInfo(trialLogPath()).absolutePath();
}

bool validOptionalText(const QJsonObject &object, const QString &key, int maximum,
                       QString *value, QString *error)
{
    const auto entry = object.value(key);
    if (entry.isUndefined()) {
        value->clear();
        return true;
    }
    if (!entry.isString() || entry.toString().size() > maximum) {
        *error = QStringLiteral("字段 %1 必须是长度不超过 %2 的字符串").arg(key).arg(maximum);
        return false;
    }
    *value = entry.toString();
    return true;
}

bool validPoints(const QJsonObject &object, const QString &key, QString *error)
{
    const auto entry = object.value(key);
    if (!entry.isArray()) {
        *error = QStringLiteral("结果缺少 %1 数组").arg(key);
        return false;
    }
    if (entry.toArray().size() > maxPoints) {
        *error = QStringLiteral("%1 超过 %2 个点").arg(key).arg(maxPoints);
        return false;
    }
    return true;
}

} // namespace

bool ModelParseExchange::isSafeProjectId(const QString &projectId)
{
    if (projectId.isEmpty() || projectId.size() > 64) return false;
    for (const QChar character : projectId) {
        if (!character.isLetterOrNumber() && character != QLatin1Char('-') &&
            character != QLatin1Char('_'))
            return false;
    }
    return true;
}

QString ModelParseExchange::exchangeRoot()
{
    return QDir(dataDirectory()).filePath(QStringLiteral("model-exchange"));
}

QString ModelParseExchange::requestsDirectory()
{
    return QDir(exchangeRoot()).filePath(QStringLiteral("requests"));
}

QString ModelParseExchange::resultsDirectory()
{
    return QDir(exchangeRoot()).filePath(QStringLiteral("results"));
}

QString ModelParseExchange::requestPath(const QString &projectId)
{
    return QDir(requestsDirectory()).filePath(projectId + QStringLiteral(".json"));
}

QString ModelParseExchange::resultPath(const QString &projectId)
{
    return QDir(resultsDirectory()).filePath(projectId + QStringLiteral(".json"));
}

QJsonObject ModelParseExchange::Request::document() const
{
    QJsonObject connection{{QStringLiteral("projectId"), projectId},
                           {QStringLiteral("projectName"), projectName},
                           {QStringLiteral("task"), task},
                           {QStringLiteral("board"), board},
                           {QStringLiteral("modelFile"), modelFile},
                           {QStringLiteral("imagePath"), imagePath},
                           {QStringLiteral("requestedAt"), requestedAt},
                           {QStringLiteral("resultPath"), resultPath(projectId)}};
    QJsonObject root{{QStringLiteral("schema"), QStringLiteral("smartfill-model-request-v1")},
                     {QStringLiteral("association"), connection},
                     {QStringLiteral("parameters"), parameters}};
    // Keep the frequently read association fields at the top level as well, so
    // the parser does not have to understand the nested layout.
    for (auto it = connection.constBegin(); it != connection.constEnd(); ++it)
        root.insert(it.key(), it.value());
    return root;
}

bool ModelParseExchange::writeRequest(const Request &request, QString *error)
{
    if (!isSafeProjectId(request.projectId)) {
        *error = QStringLiteral("项目编号无效，无法建立解析关联");
        return false;
    }
    if (!QDir().mkpath(requestsDirectory())) {
        *error = QStringLiteral("无法创建解析请求目录：") +
                 QDir::toNativeSeparators(requestsDirectory());
        return false;
    }
    QSaveFile file(requestPath(request.projectId));
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(request.document()).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

bool ModelParseExchange::readResult(const QString &path, Result *result, QString *error)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        *error = QStringLiteral("结果文件不存在：") + info.fileName();
        return false;
    }
    if (info.size() <= 0 || info.size() > maxResultBytes) {
        *error = QStringLiteral("结果文件大小无效：") + info.fileName();
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.read(maxResultBytes + 1), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        *error = QStringLiteral("结果不是有效的 JSON 对象");
        return false;
    }
    const auto object = document.object();
    const auto schema = object.value(QStringLiteral("schema"));
    if (!schema.isUndefined() &&
        schema.toString() != QStringLiteral("smartfill-model-result-v1")) {
        *error = QStringLiteral("结果 schema 不受支持");
        return false;
    }
    const auto imagePath = object.value(QStringLiteral("imagePath"));
    if (!imagePath.isString() || imagePath.toString().trimmed().isEmpty() ||
        !QFileInfo(imagePath.toString()).isAbsolute()) {
        *error = QStringLiteral("结果必须提供原图绝对路径 imagePath");
        return false;
    }
    if (!validPoints(object, QStringLiteral("points"), error) ||
        !validPoints(object, QStringLiteral("path"), error))
        return false;
    if (object.value(QStringLiteral("points")).toArray().size() !=
        object.value(QStringLiteral("path")).toArray().size()) {
        *error = QStringLiteral("points 与 path 数量不一致");
        return false;
    }

    Result parsed;
    parsed.document = object;
    if (!validOptionalText(object, QStringLiteral("projectId"), 64, &parsed.projectId, error) ||
        !validOptionalText(object, QStringLiteral("task"), maxTextLength, &parsed.task, error) ||
        !validOptionalText(object, QStringLiteral("board"), maxTextLength, &parsed.board, error) ||
        !validOptionalText(object, QStringLiteral("producedAt"), 64, &parsed.producedAt, error))
        return false;
    if (!parsed.projectId.isEmpty() && !isSafeProjectId(parsed.projectId)) {
        *error = QStringLiteral("结果中的项目编号无效");
        return false;
    }
    *result = parsed;
    return true;
}

bool ModelParseExchange::archiveResult(const QString &path, bool accepted, QString *error)
{
    if (!QFileInfo(path).isFile()) return true;
    const QDir directory(resultsDirectory());
    const QString targetDirectory = accepted ? QStringLiteral("processed")
                                             : QStringLiteral("rejected");
    if (!QDir().mkpath(directory.filePath(targetDirectory))) {
        *error = QStringLiteral("无法创建结果归档目录");
        return false;
    }
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString base = QFileInfo(path).completeBaseName() + QLatin1Char('-') + stamp;
    for (int suffix = 0; suffix < 20; ++suffix) {
        const QString name = suffix == 0 ? base + QStringLiteral(".json")
                                         : base + QLatin1Char('-') + QString::number(suffix) +
                                               QStringLiteral(".json");
        const QString target = directory.filePath(targetDirectory + QLatin1Char('/') + name);
        if (QFile::exists(target)) continue;
        if (QFile::rename(path, target)) return true;
        *error = QStringLiteral("结果文件无法移动到归档目录");
        return false;
    }
    *error = QStringLiteral("结果归档文件重名过多");
    return false;
}
