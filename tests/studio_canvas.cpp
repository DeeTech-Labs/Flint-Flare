#include "localization/Localization.h"
#include "platform_app/Studio.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            qCritical() << __LINE__ << #x << model->error();                                       \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)

static QQuickItem *findItem(QQuickItem *root, const QString &name) {
    if (root->objectName() == name && root->isVisible())
        return root;
    for (auto *child : root->childItems())
        if (auto *found = findItem(child, name))
            return found;
    return nullptr;
}

int testStudioQuit(int argc, char **argv);

static int unicodeCanvas(const QString &project, const QString &initial) {
    StudioCanvas canvas;
    auto *model = &canvas;
    // The artifact directory itself must contain characters outside Windows CP1252.
    QTemporaryDir tools(QDir::tempPath() + QStringLiteral("/\u0427\u0430\u0441\u044b XXXXXX"));
    CHECK(tools.isValid());
    for (const auto *name : {"compile_ignite.py", "build_package.py", "flim.py"})
        CHECK(QFile::copy(QStringLiteral(":/sdk/") + name, tools.filePath(name)));
    QFile bridge(":/tools/studio_draft.py");
    CHECK(bridge.open(QFile::ReadOnly));
    const auto source = bridge.readAll();
    QFile script(tools.filePath("studio_draft.py"));
    const auto prepare = [&](const QByteArray &suffix) {
        const auto bytes = source + suffix;
        if (!script.open(QFile::WriteOnly) || script.write(bytes) != bytes.size())
            return false;
        script.close();
        return true;
    };
    const auto wait = [&] { return QTest::qWaitFor([&] { return !model->busy(); }, 10000); };
    CHECK(prepare({}));
    model->open(project, QStringLiteral(STUDIO_PYTHON), script.fileName());
    CHECK(wait() && model->active() && model->image() == initial);
    const auto artifact = tools.filePath("canvas.ignit");
    CHECK(QFileInfo(artifact).size() > 0);
    QFile file(project);
    CHECK(file.open(QFile::ReadOnly));
    const auto original = file.readAll();
    file.close();
    model->moveLayer(143, 136);
    // A successful compiler exit cannot authorize saving a missing or corrupt artifact.
    const auto failedSave = [&](const QByteArray &suffix, const QString &diagnostic) {
        if (!prepare(suffix))
            return false;
        model->save();
        return wait() && model->active() && model->dirty() && model->error().contains(diagnostic) &&
            file.open(QFile::ReadOnly) && file.readAll() == original;
    };
    CHECK(failedSave("\nPath(__file__).with_name('canvas.ignit').unlink()\n",
        "Could not read the temporary Ignite package"));
    file.close();
    CHECK(failedSave("\nPath(__file__).with_name('canvas.ignit').write_bytes(b'broken')\n",
        "The temporary Ignite package is invalid"));
    file.close();
    CHECK(prepare({}));
    model->save();
    CHECK(wait() && !model->dirty() && model->error().isEmpty());
    CHECK(file.open(QFile::ReadOnly) && file.readAll().contains("\"x\": 143"));
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && QByteArrayView(argv[1]) == "--quit")
        return testStudioQuit(argc, argv);
    QGuiApplication app(argc, argv);
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    app.setOrganizationName("Flint Tests");
    app.setApplicationName("Studio");
    Studio studio;
    auto *model = studio.canvas();
    CHECK(dir.isValid());
    QFile hello(QStringLiteral(HELLO_PROJECT));
    CHECK(hello.open(QIODevice::ReadOnly));
    const auto source = hello.readAll();
    const auto path = dir.filePath("hello world.json");
    const auto write = [&](const QByteArray &data) {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    };
    const auto read = [&] {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    const auto wait = [&] { return QTest::qWaitFor([&] { return !model->busy(); }, 10000); };
    studio.setProject(QUrl::fromLocalFile(path));
    CHECK(write(source));
    studio.edit();
    CHECK(wait() && model->active() && model->screens() == QStringList{"main"});
    CHECK(model->layers().size() == 2 && model->selected() == 1);
    const auto initial = model->image();
    CHECK(initial.startsWith("data:image/png;base64,"));
    const auto copy = dir.filePath("draft.json");
    CHECK(QFile::copy(path, copy) && unicodeCanvas(copy, initial) == 0);
    model->select(0, 0);
    model->moveLayer(2, 3);
    CHECK(!model->dirty());
    model->select(0, 1);
    model->moveLayer(641, 3);
    CHECK(!model->dirty());
    model->moveLayer(141, 138);
    CHECK(model->dirty() && model->image() != initial && read() == source);
    model->undo();
    CHECK(!model->dirty() && model->image() == initial);
    model->redo();
    model->save();
    CHECK(wait() && !model->dirty());
    auto expected = source;
    expected.replace("\"x\": 140", "\"x\": 141").replace("\"y\": 130", "\"y\": 138");
    CHECK(read() == expected);
    model->undo();
    CHECK(write(source + " "));
    model->save();
    CHECK(wait() && model->dirty() && !model->error().isEmpty() && read() == source + " ");
    model->close();
    auto duplicate = source;
    duplicate.replace("\"x\": 140", "\"x\": 140, \"\\u0078\": 123");
    CHECK(write(duplicate));
    studio.edit();
    CHECK(wait() && !model->active() && !model->error().isEmpty() && read() == duplicate);
    auto missing = source;
    missing.replace("\"x\": 140,", "").replace("\"y\": 130,", "").replace("\n", "\r\n");
    CHECK(write(missing));
    studio.edit();
    CHECK(wait() && model->active());
    model->moveLayer(100, 120);
    model->save();
    CHECK(wait() && !model->dirty() && read().contains("\"x\": 100"));
    model->undo();
    model->save();
    CHECK(wait() && read() == missing);
    model->close();
    auto themed = source;
    themed.replace("#FFFFFF", "theme.text");
    CHECK(write(themed));
    studio.edit();
    CHECK(wait() && !model->active() && model->error().contains("No editable screen") &&
        read() == themed);
    auto twoPages = source;
    const auto start = source.indexOf('{', source.indexOf("components"));
    auto second = source.mid(start, source.lastIndexOf('}') - start).trimmed();
    second.truncate(second.lastIndexOf('}') + 1);
    second.replace("main", "second");
    twoPages.insert(twoPages.lastIndexOf(']'), "," + second);
    CHECK(write(twoPages));
    studio.edit();
    CHECK(wait() && model->screens().size() == 2);
    Localization localization;
    localization.setLanguage("en");
    QQuickView view;
    view.engine()->rootContext()->setContextProperty("studio", &studio);
    view.engine()->rootContext()->setContextProperty(
        "client", QVariantMap{{"packageBudgetKnown", false}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(1200, 870);
    view.setSource(QUrl("qrc:/qt/qml/Flint/Flare/FaceStudioEditor.qml"));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    auto *root = view.rootObject();
    auto *panel = root->findChild<QQuickItem *>("studioPanel");
    CHECK(panel && QTest::qWaitFor([&] { return panel->width() == 560; }));
    const auto pos = [&](int x, int y) {
        return panel->mapToScene(QPointF(x, y) * panel->width() / 280).toPoint();
    };
    const auto drag = [&](bool cancel) {
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, pos(140, 124));
        QTest::mouseMove(&view, pos(148, 128));
        if (cancel)
            QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, pos(148, 128));
    };
    model->select(0, 0);
    drag(true);
    CHECK(!model->dirty() && model->selected() == 1);
    const auto x = [&] { return model->layers().at(1).toMap().value("x").toInt(); };
    // With empty history the model emits no change signal. Neither shortcut
    // may allow a pending drag to commit when the pointer is released.
    for (const auto modifiers : {Qt::KeyboardModifiers(Qt::ControlModifier),
             Qt::ControlModifier | Qt::ShiftModifier}) {
        CHECK(!model->canUndo() && !model->canRedo());
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, pos(140, 124));
        QTest::mouseMove(&view, pos(148, 128));
        QTest::keyClick(&view, Qt::Key_Z, modifiers);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, pos(148, 128));
        CHECK(!model->dirty() && x() == 140);
    }
    drag(false);
    CHECK(model->dirty() && x() == 148);
    QTest::keyClick(&view, Qt::Key_Right, Qt::ShiftModifier);
    CHECK(x() == 156);
    QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier);
    CHECK(x() == 148);
    QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(x() == 156);
    QTest::keyClick(&view, Qt::Key_S, Qt::ControlModifier);
    CHECK(wait() && !model->dirty() && read().contains("\"x\": 156"));
    for (const auto &locale : {QStringLiteral("en"), QStringLiteral("ru")}) {
        localization.setLanguage(locale);
        view.engine()->retranslate();
        for (int width : {540, 1320}) {
            view.resize(width, 950);
            CHECK(QTest::qWaitFor([&] {
                return root->width() == width && panel->width() == (width == 540 ? 280 : 560);
            }));
            CHECK(root->boundingRect().contains(panel->mapRectToScene(panel->boundingRect())));
            if (const auto frames = qEnvironmentVariable("FLINT_STUDIO_FRAMES"); !frames.isEmpty())
                CHECK(
                    view.grabWindow().save(frames + QString("/%1-%2.png").arg(locale).arg(width)));
        }
    }
    const auto click = [&](const char *name) {
        auto *item = findItem(view.contentItem(), name);
        if (!item || !item->isVisible() || !item->isEnabled())
            return false;
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
            item->mapToScene(item->boundingRect().center()).toPoint());
        return true;
    };
    CHECK(click("studioZoomOut"));
    CHECK(QTest::qWaitFor([&] { return panel->width() == 280; }));
    CHECK(click("studioZoomIn"));
    CHECK(QTest::qWaitFor([&] { return panel->width() == 560; }));
    auto *axis = findItem(view.contentItem(), "studio-x");
    CHECK(axis);
    const auto enterX = [&](Qt::Key last) {
        axis->forceActiveFocus();
        QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&view, Qt::Key_9);
        QTest::keyClick(&view, last);
    };
    enterX(Qt::Key_0);
    QTest::keyClick(&view, Qt::Key_S, Qt::ControlModifier);
    const bool savedInput = wait() && !model->dirty() && read().contains("\"x\": 90");
    panel->forceActiveFocus();
    model->moveLayer(101, 134);
    model->select(1, 1);
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, pos(140, 124));
    QTest::mouseMove(&view, pos(148, 128));
    QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier);
    CHECK(model->screen() == 0);
    const int undone = x();
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, pos(148, 128));
    CHECK(savedInput && x() == undone && undone == 90 && model->canRedo());
    CHECK(findItem(view.contentItem(), "studioFocusRing"));
    model->select(1, 1);
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, pos(140, 124));
    QTest::mouseMove(&view, pos(148, 128));
    QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, pos(148, 128));
    CHECK(model->screen() == 0 && x() == 101);
    model->undo();
    enterX(Qt::Key_1);
    CHECK(root->setProperty("pageActive", false));
    CHECK(x() == 91);
    CHECK(root->setProperty("pageActive", true));
    enterX(Qt::Key_2);
    model->select(1, 1);
    CHECK(x() == 140);
    model->select(0, 1);
    CHECK(x() == 92);
    enterX(Qt::Key_9);
    QTest::keyClick(&view, Qt::Key_9);
    CHECK(model->invalidInput());
    QTest::keyClick(&view, Qt::Key_S, Qt::ControlModifier);
    CHECK(!model->busy() && model->dirty() && read().contains("\"x\": 90"));
    panel->forceActiveFocus();
    CHECK(!model->invalidInput() && x() == 92 && axis->property("text").toString() == "92");
    model->save();
    CHECK(model->busy());
    model->stageCoordinate(true, "34");
    model->select(1, 1);
    model->save();
    CHECK(wait() && !model->dirty() && model->screen() == 0 && x() == 92);
    enterX(Qt::Key_3);
    CHECK(click("studioEdit"));
    auto *dialog = root->findChild<QObject *>("studioLeave");
    CHECK(dialog && QTest::qWaitFor([&] { return dialog->property("opened").toBool(); }));
    CHECK(click("studioCancelChoice"));
    CHECK(QTest::qWaitFor([&] { return !dialog->property("visible").toBool(); }));
    CHECK(model->dirty() && model->active());
    CHECK(click("studioEdit"));
    CHECK(QTest::qWaitFor([&] { return dialog->property("opened").toBool(); }));
    CHECK(click("studioSaveChoice"));
    CHECK(wait() && !model->active() && read().contains("\"x\": 93"));
    CHECK(QTest::qWaitFor([&] { return !dialog->property("visible").toBool(); }));
    CHECK(click("studioEdit") && wait() && model->active());
    model->moveLayer(77, 80);
    CHECK(click("studioEdit"));
    CHECK(QTest::qWaitFor([&] { return dialog->property("opened").toBool(); }));
    CHECK(click("studioDiscardChoice"));
    CHECK(!model->active() && read().contains("\"x\": 93"));
    qInfo() << "Studio document and canvas passed";
    return 0;
}
