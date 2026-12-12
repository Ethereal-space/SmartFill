#pragma once

#include <QEventLoop>
#include <QFutureWatcher>
#include <QProgressDialog>
#include <QTimer>
#include <QtConcurrentRun>
#include <atomic>
#include <memory>

// Workers capture input by value and never touch widgets. A cancelled read may
// finish its current disk operation, but its result is discarded.
template<class Result, class Reader>
bool readInBackground(QWidget *owner, const QString &label, Reader read, Result *result)
{
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    QEventLoop loop;
    QFutureWatcher<Result> watcher;
    QObject::connect(&watcher, &QFutureWatcher<Result>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([read, cancelled] { return read(*cancelled); }));
    // Make long reads cancellable without flashing a dialog for local small files.
    QTimer::singleShot(300, &loop, &QEventLoop::quit);
    if (!watcher.isFinished()) loop.exec(QEventLoop::ExcludeUserInputEvents);
    if (!watcher.isFinished()) {
        QProgressDialog progress(label, QStringLiteral("取消"), 0, 0, owner);
        progress.setWindowModality(Qt::ApplicationModal);
        QObject::connect(&progress, &QProgressDialog::canceled, &progress, [cancelled] {
            cancelled->store(true);
        });
        QObject::connect(&watcher, &QFutureWatcher<Result>::finished, &progress, &QDialog::accept);
        if (progress.exec() != QDialog::Accepted) cancelled->store(true);
    }
    if (!watcher.isFinished() || cancelled->load()) {
        cancelled->store(true);
        return false;
    }
    *result = watcher.result();
    return true;
}
