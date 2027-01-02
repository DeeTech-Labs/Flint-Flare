#include "FlareApplication.h"
#include "platform_app/Studio.h"
#include "services/BackgroundAgent.h"
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

int testStudioQuit(int argc, char **argv) {
    FlareApplication app(argc, argv);
    const QByteArray scenario(argv[2]);
    QTemporaryDir dir;
    if (!dir.isValid())
        return 1;
    app.setOrganizationName("Flint Tests");
    app.setApplicationName("Studio Quit");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    const auto path = dir.filePath("project.json");
    QFile hello(QStringLiteral(HELLO_PROJECT));
    if (!hello.open(QIODevice::ReadOnly) || !QFile::copy(hello.fileName(), path))
        return 1;
    const auto source = hello.readAll();
    const auto read = [&] {
        QFile project(path);
        return project.open(QIODevice::ReadOnly) ? project.readAll() : QByteArray{};
    };
    BackgroundAgent tray;
    Studio studio;
    auto *canvas = studio.canvas();
    app.guardStudio(canvas);
    QObject::connect(
        &app, &FlareApplication::quitRequested, &tray, &BackgroundAgent::quitRequested);
    studio.setProject(QUrl::fromLocalFile(path));
    studio.edit();
    if (!QTest::qWaitFor([&] { return !canvas->busy(); }, 10000) || !canvas->active())
        return 1;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("studio", &studio);
    engine.rootContext()->setContextProperty("backgroundAgent", &tray);
    engine.loadData(R"(
        import QtQuick
        import QtQuick.Controls.Basic
        import Flint.Flare
        ApplicationWindow {
            id: window
            width: 640; height: 480; visible: true
            StudioQuitDialog { owner: window }
        })");
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    if (!window || !QTest::qWaitForWindowExposed(window))
        return 1;
    auto *prompt = window->findChild<QObject *>("studioLeave");
    if (!prompt)
        return 1;
    const auto opened = [&] { return prompt->property("opened").toBool(); };
    const auto click = [&](const char *name) {
        auto *button = prompt->findChild<QQuickItem *>(name);
        return button && button->isVisible() && button->isEnabled() &&
            QMetaObject::invokeMethod(button, "clicked");
    };
    const auto quit = [&] {
        QEvent event(QEvent::Quit);
        QCoreApplication::sendEvent(&app, &event);
        return event.isAccepted();
    };
    bool readyToExit = false;
    QTimer::singleShot(18000, &app, [] { QCoreApplication::exit(2); });
    QTimer::singleShot(0, &app, [&] {
        if (scenario == "clean") {
            readyToExit = true;
            quit();
            return;
        }
        canvas->stageCoordinate(true, "91");
        if (scenario == "inflight") {
            // A normal save (Ctrl+S) was already in progress at the first Quit.
            canvas->save();
            readyToExit = canvas->busy() && !quit() && !quit() && !opened();
            return;
        }
        if (!canvas->dirty() || quit() || quit() || !QTest::qWaitFor(opened) ||
            !click("studioCancelChoice") ||
            !QTest::qWaitFor([&] { return !prompt->property("visible").toBool(); }))
            return QCoreApplication::exit(3);
        QTimer::singleShot(0, &app, [&] {
            if (!canvas->active() || !canvas->dirty() || read() != source)
                return QCoreApplication::exit(4);
            if (scenario == "discard") {
                window->hide();
                emit tray.quitRequested();
                if (!window->isVisible() || !QTest::qWaitFor(opened))
                    return QCoreApplication::exit(5);
                readyToExit = click("studioDiscardChoice");
                return;
            }
            // The file changed outside Studio. A failed save must keep the dialog
            // and the draft, even if a second Quit arrives during compilation.
            QFile external(path);
            if (!external.open(QIODevice::Append) || external.write(" ") != 1)
                return QCoreApplication::exit(6);
            external.close();
            if (window->close() || !QTest::qWaitFor(opened) || !click("studioSaveChoice") ||
                !canvas->busy() || quit() ||
                !QTest::qWaitFor([&] { return !canvas->busy(); }, 10000) || !opened() ||
                !canvas->dirty() || canvas->error().isEmpty() || read() != source + " ")
                return QCoreApplication::exit(7);
            if (!click("studioCancelChoice") ||
                !QTest::qWaitFor([&] { return !prompt->property("visible").toBool(); }) ||
                !external.resize(source.size()) || quit() || !QTest::qWaitFor(opened) ||
                !click("studioSaveChoice") || !canvas->busy() || quit())
                return QCoreApplication::exit(8);
            readyToExit = true;
        });
    });
    const int result = app.exec();
    auto expected = source;
    if (scenario == "save" || scenario == "inflight")
        expected.replace("\"x\": 140", "\"x\": 91");
    if (result || !readyToExit || canvas->busy() || canvas->dirty() || read() != expected) {
        qCritical() << scenario << "unexpected exit" << result << canvas->error();
        return 1;
    }
    return 0;
}
