#if defined(_WIN32) && (!defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600)
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include "ModelParser.h"
#include "TrialLog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QStringList>

#ifdef Q_OS_WIN
#include <QSet>
#include <qt_windows.h>
#include <tlhelp32.h>

namespace {
// The CAM distribution can use a bootstrap process and a separate GUI process.
QSet<DWORD> parserProcesses(const QFileInfo &program)
{
    QSet<DWORD> matches;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return matches;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    const QString expected = program.canonicalFilePath();
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (program.fileName().compare(QString::fromWCharArray(entry.szExeFile),
                                           Qt::CaseInsensitive) != 0) continue;
            const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                               entry.th32ProcessID);
            if (!process) continue;
            wchar_t path[32768];
            DWORD length = sizeof(path) / sizeof(path[0]);
            if (QueryFullProcessImageNameW(process, 0, path, &length)) {
                const QFileInfo actual(QString::fromWCharArray(path, int(length)));
                if (expected.compare(actual.canonicalFilePath(), Qt::CaseInsensitive) == 0)
                    matches.insert(entry.th32ProcessID);
            }
            CloseHandle(process);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return matches;
}

BOOL CALLBACK activateParserWindow(HWND window, LPARAM context)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const auto *processes = reinterpret_cast<const QSet<DWORD> *>(context);
    if (!processes->contains(pid) || !IsWindowVisible(window) ||
        GetAncestor(window, GA_ROOTOWNER) != window) return TRUE;
    if (IsIconic(window)) ShowWindowAsync(window, SW_RESTORE);
    HWND popup = GetLastActivePopup(window);
    SetForegroundWindow(IsWindowVisible(popup) ? popup : window);
    return FALSE;
}
}
#endif

QString openModelParser()
{
    // 模型解析程序随包部署在 modules/model-parser 下。Windows 部署包在 bin/，
    // Linux 构建输出在 bin-linux/，因此同时到同级的 bin/ 目录里找。
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QString parserFolder = QStringLiteral("modules/model-parser");
    const QString parserFile = QStringLiteral("蜂窝板材点胶CAM系统_V3.0.exe");
    QStringList candidates;
    const QString configured = qEnvironmentVariable("SMARTFILL_MODEL_PARSER").trimmed();
    if (!configured.isEmpty()) candidates.append(configured);
    candidates.append(QDir::cleanPath(appDir.filePath(parserFolder + QLatin1Char('/') + parserFile)));
    candidates.append(QDir::cleanPath(
        appDir.filePath(QStringLiteral("../bin/") + parserFolder + QLatin1Char('/') + parserFile)));

    QFileInfo program;
    for (const auto &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile()) {
            program = info;
            break;
        }
    }
    if (!program.isFile())
        return QStringLiteral("找不到模型解析程序，已查找：%1")
            .arg(QDir::toNativeSeparators(candidates.join(QStringLiteral("；"))));

    // 该程序是 Windows 构建（试用版 ZIP 中的 PyInstaller 单文件封装），
    // Linux 下需要借助 wine 之类的兼容层才能运行。
    QString launcher = program.absoluteFilePath();
    QStringList arguments;
    QString wineRoot; // 便携 wine 目录（含 prefix/ 与 run/），用于补齐环境变量
#ifdef Q_OS_WIN
    const auto running = parserProcesses(program);
    if (!running.isEmpty()) {
        EnumWindows(activateParserWindow, reinterpret_cast<LPARAM>(&running));
        return {}; // A starting instance may not have a window yet.
    }
#else
    if (program.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0) {
        launcher = qEnvironmentVariable("SMARTFILL_WINE").trimmed();
        const QString configuredRoot = qEnvironmentVariable("SMARTFILL_WINE_ROOT").trimmed();
        const QStringList loaders{
            QStringLiteral("opt/wine-stable/bin/wine64"),
            QStringLiteral("bin/wine64"),
            QStringLiteral("opt/wine-stable/bin/wine"),
            QStringLiteral("bin/wine")
        };
        const auto findPortable = [&](const QString &root) {
            for (const auto &loader : loaders) {
                const QString path = QDir(root).absoluteFilePath(loader);
                if (QFileInfo(path).isFile() && QFileInfo(path).isExecutable()) {
                    launcher = path;
                    wineRoot = QDir(root).absolutePath();
                    return true;
                }
            }
            return false;
        };
        if (!launcher.isEmpty()) {
            // An explicit executable or command name takes precedence.
            const QString resolved = QStandardPaths::findExecutable(launcher);
            if (resolved.isEmpty())
                return QStringLiteral("SMARTFILL_WINE 指定的 Wine 启动器不可执行：%1").arg(launcher);
            launcher = resolved;
        } else if (!configuredRoot.isEmpty()) {
            if (!findPortable(configuredRoot))
                return QStringLiteral("SMARTFILL_WINE_ROOT 目录中找不到可执行的 Wine：%1").arg(configuredRoot);
        } else {
            // Retain the working reference version's system-Wine priority.
            launcher = QStandardPaths::findExecutable(QStringLiteral("wine"));
            if (launcher.isEmpty()) launcher = QStandardPaths::findExecutable(QStringLiteral("wine64"));
        }

        if (launcher.isEmpty()) {
            // Search the same locations as the verified older project, including its
            // original installation directory on the user's Kylin computer.
            const QStringList bases{
                appDir.absolutePath(),
                QDir::cleanPath(appDir.filePath(QStringLiteral(".."))),
                QDir::cleanPath(appDir.filePath(QStringLiteral("../.."))),
                QStringLiteral("/data/usershare/fengwo/SmartFillHMI/bin-linux"),
                QStringLiteral("/data/usershare/fengwo/SmartFillHMI"),
                QStringLiteral("/data/usershare/fengwo")
            };
            const QStringList names{QStringLiteral("wine-local"), QStringLiteral("wine")};
            QStringList searched;
            for (const auto &base : bases) {
                for (const auto &name : names) {
                    const QString root = QDir::cleanPath(QDir(base).filePath(name));
                    if (searched.contains(root)) continue;
                    searched.append(root);
                    if (findPortable(root)) break;
                }
                if (!launcher.isEmpty()) break;
            }
            if (launcher.isEmpty())
                return QStringLiteral(
                    "找不到可启动模型解析程序的 Wine。\n已查找：%1\n\n"
                    "请沿用原麒麟模型解析适配版所使用的 Wine 环境。"
                    "可在项目目录或上级目录放置 wine-local/，"
                    "也可设置 SMARTFILL_WINE（启动器路径）或 SMARTFILL_WINE_ROOT（便携 Wine 根目录）。")
                    .arg(QDir::toNativeSeparators(searched.join(QStringLiteral("；"))));
        }

        // When an explicitly selected launcher belongs to a portable Wine bundle,
        // recover its prefix as well (the CAM executable may require the ICU DLLs
        // that were installed into that prefix by the reference setup).
        if (wineRoot.isEmpty()) {
            QDir parent(QFileInfo(launcher).absolutePath());
            for (int depth = 0; depth < 4; ++depth) {
                if (QFileInfo(parent.filePath(QStringLiteral("prefix"))).isDir()) {
                    wineRoot = parent.absolutePath();
                    break;
                }
                if (!parent.cdUp()) break;
            }
        }
        arguments << QDir::toNativeSeparators(program.absoluteFilePath());
    }
#endif

    QProcess parser;
    const QString temp = QDir(resolveSmartFillDataDirectory()).absoluteFilePath(
        QStringLiteral("model-parser-temp"));
    if (!smartFillDirectoryWritable(temp))
        return QStringLiteral("模型解析临时目录不可写：%1").arg(QDir::toNativeSeparators(temp));
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("TEMP"), QDir::toNativeSeparators(temp));
    environment.insert(QStringLiteral("TMP"), QDir::toNativeSeparators(temp));
    if (!wineRoot.isEmpty()) {
        // 便携 wine 自带 prefix（内含模型解析程序缺的 ICU 运行库），
        // wineserver 还要在可写的运行时目录里建 socket。
        if (environment.value(QStringLiteral("WINEPREFIX")).isEmpty())
            environment.insert(QStringLiteral("WINEPREFIX"),
                               QDir(wineRoot).filePath(QStringLiteral("prefix")));
        const QString runtime = environment.value(QStringLiteral("XDG_RUNTIME_DIR"));
        const QFileInfo runtimeInfo(runtime);
        if (runtime.isEmpty() || !runtimeInfo.isDir() || !runtimeInfo.isWritable()) {
            const QString fallback = QDir(wineRoot).filePath(QStringLiteral("run"));
            if (smartFillDirectoryWritable(fallback))
                environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), fallback);
        }
    }
    parser.setProcessEnvironment(environment);
    parser.setProgram(launcher);
    parser.setArguments(arguments);
    parser.setWorkingDirectory(program.absolutePath());
    if (!parser.startDetached())
        return QStringLiteral("模型解析程序启动失败：%1\n启动器：%2")
            .arg(parser.errorString(), QDir::toNativeSeparators(launcher));
    return {};
}
