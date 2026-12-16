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

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (argc != 2)
        return 1;
    QTemporaryDir directory;
    if (!directory.isValid())
        return 1;
    Studio studio;
    const auto output = directory.filePath("icons.ignit");
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&studio, &Studio::changed, &loop, [&] {
        if (!studio.busy())
            loop.quit();
    });
    studio.build(QUrl::fromLocalFile(QString::fromUtf8(argv[1])), QUrl::fromLocalFile(output));
    if (studio.busy()) {
        timeout.start(15000);
        loop.exec();
    }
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
    // A failed rebuild must never offer a pre-existing package as the new result.
    const auto originalPath = qgetenv("PATH");
    const auto emptyPath = directory.filePath("no-python");
    if (!QDir().mkpath(emptyPath) || !qputenv("PATH", QFile::encodeName(emptyPath)))
        return 1;
    studio.build(QUrl::fromLocalFile(QString::fromUtf8(argv[1])), QUrl::fromLocalFile(output));
    qputenv("PATH", originalPath);
    if (studio.busy() || !studio.output().isEmpty() || !QFileInfo::exists(output)) {
        std::cerr << "Studio offered an old package after a failed rebuild: "
                  << studio.message().toStdString() << '\n';
        return 1;
    }
    // Nonzero compiler exit also invalidates the offered result and leaves the old file intact.
    QFile invalid(directory.filePath("invalid.json"));
    if (!invalid.open(QIODevice::WriteOnly) || invalid.write("{}") != 2)
        return 1;
    invalid.close();
    studio.build(QUrl::fromLocalFile(invalid.fileName()), QUrl::fromLocalFile(output));
    if (studio.busy()) {
        timeout.start(15000);
        loop.exec();
    }
    if (studio.busy() || !studio.output().isEmpty() || studio.message().isEmpty() ||
        !QFileInfo::exists(output))
        return 1;
    std::cout << "Bundled Studio compiler built and validated real icon resources\n";
}
