#include "localization/Localization.h"
#include "platform_app/Studio.h"
#include <QFile>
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

int main(int argc, char **argv) {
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
    CHECK(write(source));
    studio.edit();
    CHECK(wait() && model->active());
    qInfo() << "Studio document passed";
    return 0;
}
