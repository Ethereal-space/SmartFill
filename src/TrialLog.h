#ifndef TRIALLOG_H
#define TRIALLOG_H
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QStringList>
#include <QtGlobal>

// Trial records are local JSON lines, not a production database or measurements.
//
// 数据目录解析：默认目录为 AppLocalDataLocation。若该目录不可写
// （受限令牌、杀毒软件拦截、组策略、目录被占用等），依次尝试漫游应用目录、
// 临时目录与程序目录，避免因单个目录的权限问题导致程序完全无法启动。

inline QString &smartFillDataDirOverride()
{
    static QString dir;
    return dir;
}

inline QString smartFillPreferredDataDirectory()
{
    if (qEnvironmentVariableIsSet("SMARTFILL_DATA_DIR")) {
        const QString env = QDir::fromNativeSeparators(qEnvironmentVariable("SMARTFILL_DATA_DIR"));
        if (!env.trimmed().isEmpty()) return env;
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

inline bool smartFillDirectoryWritable(const QString &dir)
{
    if (dir.trimmed().isEmpty()) return false;
    if (!QDir().mkpath(dir)) return false;
    QFile probe(dir + QStringLiteral("/.smartfill-write-probe-")
                + QString::number(QCoreApplication::applicationPid()));
    if (!probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const bool ok = probe.write("ok", 2) == 2;
    probe.close();
    probe.remove();
    return ok;
}

inline QStringList smartFillDataDirectoryCandidates()
{
    QStringList candidates;
    candidates << smartFillDataDirOverride()
               << smartFillPreferredDataDirectory()
               << QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
               << QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                      + QStringLiteral("/SmartFill/data")
               << QCoreApplication::applicationDirPath() + QStringLiteral("/SmartFill-data");
    candidates.removeAll(QString());
    candidates.removeDuplicates();
    return candidates;
}

// 解析结果在进程内缓存；传入 true 可强制重新探测。
inline QString resolveSmartFillDataDirectory(bool refresh = false)
{
    static QString chosen;
    if (!chosen.isEmpty() && !refresh) return chosen;
    const QStringList candidates = smartFillDataDirectoryCandidates();
    for (const QString &candidate : candidates) {
        if (smartFillDirectoryWritable(candidate)) { chosen = candidate; return chosen; }
    }
    chosen = candidates.isEmpty() ? QStringLiteral(".") : candidates.first();
    return chosen;
}

// 数据目录全部不可写时，由用户在对话框中选择一个可用目录。
inline void overrideSmartFillDataDirectory(const QString &dir)
{
    const QString normalised = QDir::fromNativeSeparators(dir).trimmed();
    if (normalised.isEmpty()) return;
    smartFillDataDirOverride() = normalised;
    resolveSmartFillDataDirectory(true);
}

inline QString trialLogPath()
{
    return resolveSmartFillDataDirectory() + QStringLiteral("/trial-events.jsonl");
}

inline QString displayOperationMessage(QString message)
{
    return message.replace(QStringLiteral("机器人"), QStringLiteral("移动平台"));
}

inline bool appendTrialLog(const QString &level, const QString &message, const QString &mode = QStringLiteral("离线"))
{
    const QString path = trialLogPath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return false;
    const QJsonObject record {
        {QStringLiteral("time"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs)},
        {QStringLiteral("mode"), mode},
        {QStringLiteral("level"), level}, {QStringLiteral("message"), message}
    };
    const QByteArray line = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
    return file.write(line) == line.size() && file.flush();
}
#endif
