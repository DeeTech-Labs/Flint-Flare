#include "platform_app/PlatformClient.h"
#include "platform_app/Preview.h"
#include <vector>

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#ifdef Q_OS_LINUX
#include <cstdlib>
#include <fcntl.h>
#endif
#include <span>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%d: %s\n", __LINE__, #x);                                             \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)
struct PlatformClientTestAccess {
    static bool reply(PlatformClient &client, flint::Method method, flint::Error error,
        const flint::Bytes &payload = {}) {
        if (!client.pending_ || client.pending_->frame.method != method)
            return false;
        flint::Writer reply;
        reply.n(uint16_t(error), 2);
        reply.raw(payload);
        const auto frame =
            flint::encodeFrame({method, client.pending_->frame.id, true, reply.data});
        client.receive(
            QByteArray(reinterpret_cast<const char *>(frame.data()), frame.size()), true);
        return true;
    }
};
struct PreviewTestAccess {
    static void refreshRemote(Preview &preview) {
        preview.refreshRemote();
    }
};
static bool waitFor(const std::function<bool()> &predicate, int milliseconds = 3000) {
    QEventLoop loop;
    QTimer poll, timeout;
    bool ready = predicate();
    if (ready)
        return true;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((ready = predicate()))
            loop.quit();
    });
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start();
    timeout.start(milliseconds);
    loop.exec();
    return ready;
}
static bool contains(PlatformClient &client, std::string_view expected) {
    auto *core = client.simulator();
    if (!core)
        return false;
    FlintRender::Scene scene;
    if (core->scene(scene) != flint::Error::ok)
        return false;
    return std::string_view(reinterpret_cast<const char *>(scene.data), scene.used)
               .find(expected) != std::string_view::npos;
}
static bool matchesRenderer(PlatformClient &client, const QImage &actual) {
    auto *core = client.simulator();
    FlintRender::Scene scene;
    if (!core || core->scene(scene) != flint::Error::ok || actual.size() != QSize(280, 240) ||
        actual.format() != QImage::Format_RGB32)
        return false;
    QImage expected(actual.size(), QImage::Format_RGB32);
    std::vector<uint16_t> pixels(size_t(expected.width()) * expected.height());
    FlintRender::Canvas canvas(pixels.data(), expected.width(), expected.height());
    core->paint(scene, canvas);
    for (int y = 0; y < expected.height(); ++y)
        for (int x = 0; x < expected.width(); ++x) {
            const auto c = canvas.get(x, y);
            expected.setPixel(x, y,
                qRgb(((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31));
        }
    return actual == expected;
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("Flint Tests");
    app.setApplicationName("Preview Input");
    QTemporaryDir preferences;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    PlatformClient client;
    Preview preview(&client);
    client.startSimulator();
    CHECK(waitFor([&] { return client.connected() && !client.info().isEmpty(); }));
    CHECK(client.capabilities() & flint::CapAppApi);
    CHECK(!preview.sendInput("press", 1)); // Factory declarative clock.
    const auto staging = QString::fromStdString(client.simulator()->packages().staging());
    CHECK(QFile::copy(QStringLiteral(FLINT_COUNTER_PACKAGE), staging));
    std::string id;
    CHECK(client.simulator()->packages().commit(staging.toStdString(), id) == flint::Error::ok);
    auto launch = [&] {
        flint::Writer writer;
        writer.text(id);
        writer.text("main");
        bool done = false;
        flint::Error result = flint::Error::invalid_state;
        client.request(flint::Method::launch, writer.data, [&](auto error, auto) {
            result = error;
            done = true;
        });
        return waitFor([&] { return done; }) && result == flint::Error::ok;
    };
    CHECK(launch());
    CHECK(waitFor([&] { return contains(client, "Count: 0"); }));
    preview.refresh();
    CHECK(matchesRenderer(client, preview.image()));
    const auto oldGeneration = client.simulator()->runtime().generation();
    const auto oldRevision = preview.revision();
    CHECK(preview.sendInput("press", 1));
    CHECK(preview.sendInput("release", 0));
    CHECK(
        waitFor([&] { return contains(client, "Count: 1") && preview.revision() > oldRevision; }));
    CHECK(contains(client, "Saved"));
    CHECK(preview.sendInput("press", 1));
    CHECK(preview.sendInput("release", 0));
    CHECK(waitFor([&] { return contains(client, "Count: 2") && contains(client, "Saving..."); }));
    CHECK(waitFor(
        [&] { return contains(client, "Saved"); })); // Real Qt deadline, not direct Lua.update.
    CHECK(client.simulator()->runtime().nextWake() == UINT64_MAX);
    CHECK(launch());
    CHECK(contains(client, "Count: 2"));
    CHECK(client.simulatorInput({flint::InputKind::press, 1, oldGeneration}) ==
        flint::Error::stale_handle);
    CHECK(!preview.sendInput("hold", 1)); // No press belongs to the new run.
    CHECK(!preview.sendInput("system", 1));
    preview.setActive(false);
    CHECK(!preview.sendInput("press", 1));
    preview.setActive(true);
    CHECK(preview.sendInput("press", 1));
    CHECK(waitFor([&] { return contains(client, "Count: 3"); }));
    CHECK(client.simulator()->lastLogicError() == flint::Error::ok);
    client.disconnectDevice();
    CHECK(!preview.sendInput("press", 1));
    CHECK(client.simulatorInput({flint::InputKind::press, 1, 1}) == flint::Error::not_supported);
    const auto reportApp = [](PlatformClient &remote, std::string_view app,
                               std::string_view component, uint32_t internal = 65536,
                               uint32_t external = 16384, uint64_t generation = 1) {
        flint::Writer info;
        info.text(flint::DeviceProfile);
        info.text("test-watch");
        info.n(internal);
        info.n(external);
        info.n(64 * 1024, 8);
        info.text(app);
        info.text(component);
        info.n(1700000000, 8);
        info.n(generation, 8);
        return PlatformClientTestAccess::reply(
            remote, flint::Method::info, flint::Error::ok, info.data);
    };
    QFile package(QStringLiteral(FLINT_BUDGET_PACKAGE));
    CHECK(package.open(QIODevice::ReadOnly));
    const auto file = package.readAll();
    CHECK(!file.isEmpty());
    const auto bytes = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(file.constData()), size_t(file.size()));
    flint::Writer chunk;
    chunk.n(bytes.size());
    chunk.raw(bytes);

    FlintRender::Scene scene;
    CHECK(scene.add({.kind = FlintRender::Rect,
        .w = int16_t(scene.width),
        .h = int16_t(scene.height),
        .color = FlintRender::rgb(255, 0, 0)}));
    flint::Bytes frame(FlintRender::MaxEncoded);
    frame.resize(FlintRender::encode(scene, frame.data(), frame.size()));
    CHECK(!frame.empty());
    // Exercise remote resource validation over the simulator queue on all platforms.
    {
        PlatformClient remote;
        Preview remotePreview(&remote);
        remotePreview.setActive(false);
        remote.setAutoSyncTime(false);
        remote.startSimulator();
        CHECK(waitFor([&] { return remote.packageBudgetKnown(); }));
        const auto initialRevision = remotePreview.revision();
        PreviewTestAccess::refreshRemote(remotePreview);
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(PlatformClientTestAccess::reply(
            remote, flint::Method::package_read, flint::Error::ok, chunk.data));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(remotePreview.revision() == initialRevision);
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(remotePreview.revision() == initialRevision + 1);

        // A watch-side relaunch between scene and info must discard this frame.
        PreviewTestAccess::refreshRemote(remotePreview);
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(reportApp(remote, "test.memory-budget", "main", 65536, 16384, 2));
        CHECK(remotePreview.revision() == initialRevision + 1);
        CHECK(remotePreview.status() ==
            Preview::tr("The active screen changed. Waiting for the next frame."));

        // A changed active package on the next poll takes precedence over the previous cache.
        PreviewTestAccess::refreshRemote(remotePreview);
        CHECK(reportApp(remote, "", ""));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(reportApp(remote, "", ""));
        CHECK(remotePreview.revision() == initialRevision + 2);

        // Even a valid frame cannot be painted after a failed identity check.
        PreviewTestAccess::refreshRemote(remotePreview);
        CHECK(reportApp(remote, "", ""));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(PlatformClientTestAccess::reply(remote, flint::Method::info, flint::Error::io_error));
        CHECK(remotePreview.revision() == initialRevision + 2);

        // The same generation must be revalidated if either reported limit changes.
        for (const auto limits : {std::pair{65535, 32768}, std::pair{65536, 0}}) {
            PreviewTestAccess::refreshRemote(remotePreview);
            CHECK(reportApp(remote, "test.memory-budget", "main", limits.first, limits.second));
            CHECK(PlatformClientTestAccess::reply(
                remote, flint::Method::package_read, flint::Error::ok, chunk.data));
            CHECK(remotePreview.status() == platformError(flint::Error::resource_exhausted));
            CHECK(remotePreview.revision() == initialRevision + 2);
        }
    }
#ifdef Q_OS_LINUX
    // Exercise the remote path through a real serial connection to a pseudo-terminal.
    if (!app.arguments().contains("--simulator-only")) {
        const int master = posix_openpt(O_RDWR | O_NOCTTY);
        CHECK(master >= 0);
        QFile peer;
        CHECK(peer.open(master, QIODevice::ReadWrite, QFileDevice::AutoCloseHandle));
        CHECK(grantpt(master) == 0 && unlockpt(master) == 0);
        const auto port = QString::fromLocal8Bit(ptsname(master));
        CHECK(!port.isEmpty());

        PlatformClient remote;
        Preview remotePreview(&remote);
        remote.setAutoSyncTime(false);
        remote.connectUsb(port);
        CHECK(remote.localTrustChannel());
        const auto initialRevision = remotePreview.revision();
        const auto capabilities =
            flint::CapDeclarative | flint::CapPackages | flint::CapLua | flint::CapAppApi;
        flint::Writer hello;
        hello.n(flint::ProtocolVersion, 2);
        hello.n(flint::ContractRevision);
        hello.text("test-watch");
        hello.text(flint::DeviceProfile);
        hello.n(capabilities, 8);
        CHECK(PlatformClientTestAccess::reply(
            remote, flint::Method::hello, flint::Error::ok, hello.data));

        // A successful hello can still be followed by a temporary info failure.
        CHECK(PlatformClientTestAccess::reply(remote, flint::Method::info, flint::Error::io_error));
        CHECK(remote.connected() && remote.info().isEmpty());
        const auto requests = remote.diagnostics().value("requests");
        remotePreview.refresh();
        CHECK(remote.diagnostics().value("requests") == requests);
        CHECK(remotePreview.revision() == initialRevision);

        remote.refreshInfo();
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(remote.connected() && remote.info().value("active") == "test.memory-budget");

        // First valid info starts polling immediately without a manual Preview refresh.
        CHECK(PlatformClientTestAccess::reply(
            remote, flint::Method::package_read, flint::Error::io_error));
        CHECK(remotePreview.status() == platformError(flint::Error::io_error));
        CHECK(remotePreview.revision() == initialRevision);

        remotePreview.refresh();
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(PlatformClientTestAccess::reply(
            remote, flint::Method::package_read, flint::Error::ok, chunk.data));

        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(remotePreview.revision() == initialRevision + 1);
        CHECK(remotePreview.image().pixel(4, 4) == qRgb(255, 0, 0));

        // Only a successful transfer can make the next refresh reuse the cached package.
        remotePreview.refresh();
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(reportApp(remote, "test.memory-budget", "main"));
        CHECK(remotePreview.revision() == initialRevision + 2);

        // The system scene is still available when the watch has no active package.
        remotePreview.refresh();
        CHECK(reportApp(remote, "", ""));
        CHECK(
            PlatformClientTestAccess::reply(remote, flint::Method::scene, flint::Error::ok, frame));
        CHECK(reportApp(remote, "", ""));
        CHECK(remotePreview.revision() == initialRevision + 3);
    }
#endif
    puts("Qt preview input, generation, private state, scheduled save and disconnect: passed");
}
