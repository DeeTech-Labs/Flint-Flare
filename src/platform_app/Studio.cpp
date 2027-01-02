#include "Studio.h"
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
static QString pythonPath() {
#ifdef Q_OS_WIN
    // Windows commonly provides a python3 App Execution Alias even when the
    // installed interpreter is python.exe. Prefer the installed command.
    QString python = QStandardPaths::findExecutable("python");
    if (python.isEmpty())
        python = QStandardPaths::findExecutable("python3");
#else
    QString python = QStandardPaths::findExecutable("python3");
    if (python.isEmpty())
        python = QStandardPaths::findExecutable("python");
#endif
    return python;
}
Studio::Studio(QObject *parent) : QObject(parent) {
    if (tools_.isValid())
        QFile::copy(":/tools/studio_draft.py", tools_.filePath("studio_draft.py"));
    if (tools_.isValid())
        for (auto name : {"compile_ignite.py", "build_package.py", "flim.py"})
            QFile::copy(QString(":/sdk/") + name, tools_.path() + "/" + name);
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const auto diagnostic = QString::fromUtf8(process_.readAllStandardError()).trimmed();
        if (pendingOutput_.isEmpty()) {
            emit changed(); // The previous project finished. Only busy has changed.
            return;
        }
        if (status == QProcess::NormalExit && code == 0) {
            output_ = pendingOutput_;
            message_ = "Ignite собран";
        } else if (!diagnostic.isEmpty()) {
            message_ = diagnostic.right(4096);
        } else if (status == QProcess::CrashExit) {
            message_ = process_.errorString();
        } else {
            message_ = tr("Ignite build failed.");
        }
        pendingOutput_.clear();
        emit changed();
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (!pendingOutput_.isEmpty())
            message_ = process_.errorString();
        if (error == QProcess::FailedToStart)
            pendingOutput_.clear();
        emit changed();
    });
}
Studio::~Studio() {
    // Stopping the compiler can emit errorOccurred and finished synchronously.
    process_.disconnect(this);
    if (busy()) {
        process_.kill();
        process_.waitForFinished();
    }
}
void Studio::setProject(const QUrl &project) {
    if (project_ == project || canvas_.active() || canvas_.busy())
        return;
    canvas_.close();
    project_ = project;
    output_.clear();
    pendingOutput_.clear();
    message_.clear();
    emit changed();
}
void Studio::build(const QUrl &source, const QUrl &output) {
    if (busy() || canvas_.active() || canvas_.busy())
        return;
    canvas_.close();
    project_ = source;
    output_.clear();
    if (!source.isLocalFile() || !output.isLocalFile() ||
        !QFileInfo::exists(source.toLocalFile())) {
        message_ = "Выберите JSON-проект и выходной .ignit";
        emit changed();
        return;
    }
    const auto python = pythonPath();
    if (python.isEmpty()) {
        message_ = tr("Python 3 is required to build Ignite packages.");
        emit changed();
        return;
    }
    pendingOutput_ = output;
    message_ = "Компиляция…";
    process_.start(
        python, {tools_.path() + "/compile_ignite.py", source.toLocalFile(), output.toLocalFile()});
    emit changed();
}
void Studio::edit() {
    if (busy() || canvas_.busy() || canvas_.active() || !project_.isLocalFile())
        return;
    output_.clear();
    message_.clear();
    if (tools_.isValid())
        canvas_.open(project_.toLocalFile(), pythonPath(), tools_.filePath("studio_draft.py"));
    else
        message_ = tr("Cannot prepare the compiler.");
    emit changed();
}
