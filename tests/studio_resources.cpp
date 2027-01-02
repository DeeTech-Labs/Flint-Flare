#include "platform_app/Studio.h"
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <flint/resources.h>
#include <flint/storage.h>
#include <iostream>

static QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (argc != 2)
        return 1;
    QTemporaryDir directory;
    if (!directory.isValid())
        return 1;
    Studio studio;
    // Only exercise an overlapping output on a disposable copy of the working project.
    const QFileInfo example(QString::fromUtf8(argv[1]));
    const auto source = directory.filePath(example.fileName());
    if (!QFile::copy(example.filePath(), source))
        return 1;
    for (const auto &image : example.dir().entryList({"*.png"}, QDir::Files)) {
        if (!QFile::copy(example.dir().filePath(image), directory.filePath(image)))
            return 1;
    }
    const auto project = readFile(source);
    const auto output = directory.filePath("icons.ignit");
    // Closing Flare while the compiler runs must not deliver changes from a dying Studio.
    bool changedDuringShutdown = false;
    {
        Studio closing;
        closing.build(QUrl::fromLocalFile(source),
            QUrl::fromLocalFile(directory.filePath("interrupted.ignit")));
        if (!closing.busy())
            return 1;
        QObject::connect(
            &closing, &Studio::changed, &application, [&] { changedDuringShutdown = true; });
    }
    if (changedDuringShutdown) {
        std::cerr << "Studio notified listeners while shutting down the compiler\n";
        return 1;
    }
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&studio, &Studio::changed, &loop, [&] {
        if (!studio.busy())
            loop.quit();
    });
    const auto waitForBuild = [&] {
        if (studio.busy()) {
            timeout.start(15000);
            loop.exec();
            timeout.stop();
        }
    };
    const auto build = [&](const QString &input, const QString &destination) {
        studio.build(QUrl::fromLocalFile(input), QUrl::fromLocalFile(destination));
        waitForBuild();
    };
    studio.setProject(QUrl::fromLocalFile(source));
    auto *canvas = studio.canvas();
    QObject::connect(canvas, &StudioCanvas::changed, &loop, [&] {
        if (!canvas->busy())
            loop.quit();
    });
    studio.edit();
    if (canvas->busy()) {
        timeout.start(15000);
        loop.exec();
        timeout.stop();
    }
    if (canvas->busy() || canvas->active() || !canvas->error().contains("No editable screen") ||
        readFile(source) != project)
        return 1;
    build(source, output);
    if (studio.busy() || !QFileInfo::exists(output)) {
        std::cerr << studio.message().toStdString() << '\n';
        return 1;
    }
    flint::File file;
    flint::Package package;
    flint::Manifest manifest;
    if (!file.open(output.toStdString()) || package.open(file.source()) != flint::Error::ok ||
        flint::loadManifest(package, manifest) != flint::Error::ok || !manifest.icons.main)
        return 1;
    flint::ResourceManager resources;
    resources.bind(&package);
    flint::Package::View icon;
    if (package.view(manifest.icons.main, icon) != flint::Error::ok ||
        resources.decoder().open(flint::imageSource(icon)) != flint::Error::ok ||
        resources.decoder().validate() != flint::Error::ok)
        return 1;
    if (studio.output() != QUrl::fromLocalFile(output))
        return 1;
    file.close();
    const auto previousPackage = readFile(output);
    if (project.isEmpty() || previousPackage.isEmpty())
        return 1;
    build(source, source);
    if (readFile(source) != project || studio.busy() || !studio.output().isEmpty() ||
        !studio.message().contains("output must not overwrite the source project")) {
        std::cerr << "Studio did not protect the source project: " << studio.message().toStdString()
                  << '\n';
        return 1;
    }
    // A real rebuild into a separate existing package is still allowed.
    build(source, output);
    if (studio.busy() || studio.output() != QUrl::fromLocalFile(output) ||
        readFile(output) != previousPackage)
        return 1;
    // A failed rebuild must never offer a pre-existing package as the new result.
    const auto originalPath = qgetenv("PATH");
    const auto emptyPath = directory.filePath("no-python");
    if (!QDir().mkpath(emptyPath) || !qputenv("PATH", QFile::encodeName(emptyPath)))
        return 1;
    studio.build(QUrl::fromLocalFile(source), QUrl::fromLocalFile(output));
    qputenv("PATH", originalPath);
    if (studio.busy() || !studio.output().isEmpty() || readFile(output) != previousPackage) {
        std::cerr << "Studio offered an old package after a failed rebuild: "
                  << studio.message().toStdString() << '\n';
        return 1;
    }
    // Nonzero compiler exit also invalidates the offered result and leaves the old file intact.
    QFile invalid(directory.filePath("invalid.json"));
    if (!invalid.open(QIODevice::WriteOnly) || invalid.write("{}") != 2)
        return 1;
    invalid.close();
    build(invalid.fileName(), output);
    if (studio.busy() || !studio.output().isEmpty() || studio.message().isEmpty() ||
        readFile(output) != previousPackage)
        return 1;
    // Switching projects invalidates both completed and in-flight results.
    const auto selected = QUrl::fromLocalFile(source);
    const auto other = QUrl::fromLocalFile(invalid.fileName());
    build(source, output);
    studio.setProject(selected);
    if (studio.busy() || studio.output() != QUrl::fromLocalFile(output))
        return 1;
    studio.setProject(other);
    if (studio.project() != other || !studio.output().isEmpty() || !studio.message().isEmpty())
        return 1;
    studio.build(selected, QUrl::fromLocalFile(output));
    if (!studio.busy() || studio.project() != selected)
        return 1;
    studio.setProject(other);
    waitForBuild();
    if (studio.busy() || studio.project() != other || !studio.output().isEmpty() ||
        !studio.message().isEmpty() || readFile(output) != previousPackage)
        return 1;
    std::cout << "Bundled Studio compiler built and validated real icon resources\n";
}
