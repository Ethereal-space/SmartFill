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
#ifndef Q_OS_WIN
    return QStringLiteral("当前CAM V3.0解析程序为Windows版，请在Windows生成语义规划JSON，再用上位机“选择任务”导入。");
#else
    const QFileInfo program(QDir(QCoreApplication::applicationDirPath()).filePath(
        QStringLiteral("modules/model-parser/蜂窝板材点胶CAM系统_V3.0.exe")));
    if (!program.isFile())
        return QStringLiteral("找不到模型解析程序：%1").arg(QDir::toNativeSeparators(program.filePath()));
#ifdef Q_OS_WIN
    const auto running = parserProcesses(program);
    if (!running.isEmpty()) {
        EnumWindows(activateParserWindow, reinterpret_cast<LPARAM>(&running));
        return {}; // A starting instance may not have a window yet.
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
    parser.setProcessEnvironment(environment);
    parser.setProgram(program.absoluteFilePath());
    parser.setWorkingDirectory(program.absolutePath());
    if (!parser.startDetached())
        return QStringLiteral("模型解析程序启动失败：%1").arg(parser.errorString());
    return {};
#endif
}
