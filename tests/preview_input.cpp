#include "localization/Localization.h"
#include "platform_app/BackgroundServices.h"
#include "platform_app/DeviceDiagnostics.h"
#include "platform_app/IgniteHub.h"
#include "platform_app/PlatformClient.h"
#include "platform_app/Preview.h"
#include "platform_app/Studio.h"
#include "platform_app/WatchTimeZone.h"
#include <algorithm>
#include <flint/icons.h>
#include <vector>

#include <QAccessible>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlIncubator>
#include <QQuickItem>
#include <QQuickView>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTime>
#include <QTimer>
#include <QWheelEvent>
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
    static bool idle(const PlatformClient &client) {
        return !client.pending_ && client.queue_.empty();
    }
    static void markRemote(PlatformClient &client) {
        client.connected_ = true;
    }
    static bool reboot(PlatformClient &client, bool safeMode, bool withSensors = true) {
        auto platform = client.core_->platform();
        auto storage = std::move(client.simulation_);
        client.disconnectDevice();
        client.simulation_ = std::move(storage);
        const auto root = client.simulation_->path();
        platform.safe_mode = safeMode;
        if (!withSensors)
            platform.sensors = nullptr;
        platform.power_on = true;
        client.core_ = std::make_unique<flint::Core>(
            (root + "/packages").toStdString(), (root + "/factory").toStdString(), platform);
        if (client.core_->begin() != flint::Error::ok)
            return false;
        client.session_ = {true, false, 1};
        client.handshake();
        return true;
    }
    static bool switchSimulator(PlatformClient &client) {
        // Use the live transport handoff path, without opening a USB or radio transport.
        if (!client.beginTransportHandoff())
            return false;
        client.core_.reset();
        client.startSimulatorNow(true);
        return true;
    }
    static bool helloWithout(PlatformClient &client, uint64_t missing) {
        if (!client.core_ || !client.pending_ ||
            client.pending_->frame.method != flint::Method::hello)
            return false;
        // Negotiate with Core, changing only the advertised mask in its hello reply.
        auto response = client.core_->process(client.pending_->frame, client.session_);
        if (!response || response->payload.size() < 8)
            return false;
        flint::Writer caps;
        caps.n(client.core_->platform().capabilities & ~missing, 8);
        std::copy(caps.data.begin(), caps.data.end(), response->payload.end() - 8);
        const auto wire = flint::encodeFrame(*response);
        client.receive(QByteArray(reinterpret_cast<const char *>(wire.data()), wire.size()));
        return client.connected() &&
            client.capabilities() == (client.core_->platform().capabilities & ~missing);
    }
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
    static bool missingImage(const Preview &preview) {
        return preview.failedRevision_.has_value();
    }
    static void draw(Preview &preview, const FlintRender::Scene &scene) {
        preview.paint(scene, 1500000, false);
    }
    static void publishAt(Preview &preview, qint64 ns) {
        preview.recordFrame({false, 123000, 321000, ns, 7, 33600, {}});
    }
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
static int worldClock() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    IgniteHub hub(&client);
    Preview preview(&client);
    const auto url = QUrl::fromLocalFile(QStringLiteral(FLINT_WORLD_CLOCK_PACKAGE));
    const auto ready = [&] {
        return client.packageBudgetKnown() && !hub.busy() && !hub.packages().isEmpty();
    };
    Localization localization;
    CHECK(QCoreApplication::installTranslator(&localization));
    for (const auto missing :
        {flint::CapTouchBounds, flint::CapInteractiveUi, flint::CapPreferenceEvents}) {
        client.startScenarioSimulator();
        CHECK(PlatformClientTestAccess::helloWithout(client, missing));
        CHECK(waitFor(ready));
        const auto requests = client.diagnostics().value("requests");
        for (const auto &language : {QStringLiteral("ru"), QStringLiteral("en")}) {
            localization.setLanguage(language);
            hub.install(missing == flint::CapPreferenceEvents
                    ? QUrl::fromLocalFile(QStringLiteral(FLINT_DEVICE_INFO_PACKAGE))
                    : url);
            CHECK(!hub.busy() && hub.progress() == 0);
            CHECK(client.diagnostics().value("requests") == requests);
            if (missing == flint::CapPreferenceEvents)
                CHECK(hub.message().contains(language == "ru" ? "смене языка" : "live language") &&
                    hub.message().contains(
                        language == "ru" ? "обновите прошивку" : "Update the watch firmware"));
            else if (missing == flint::CapTouchBounds)
                CHECK(hub.message().contains(
                    language == "ru" ? "обновите прошивку" : "Update the watch firmware"));
            else
                CHECK(hub.message() == platformError(flint::Error::not_supported));
        }
    }
    QCoreApplication::removeTranslator(&localization);
    client.startScenarioSimulator();
    CHECK(waitFor(ready));
    CHECK(client.capabilities() & flint::CapTouchBounds);
    CHECK(hub.message().isEmpty());
    preview.setActive(true);
    hub.install(url);
    CHECK(waitFor([&] {
        for (const auto &package : hub.packages())
            if (package.toMap().value("id") == "flint.world-clock")
                return !hub.busy() && hub.progress() == 1;
        return false;
    }));
    hub.openComponent("flint.world-clock", "main");
    auto *core = client.simulator();
    CHECK(waitFor([&] {
        return !hub.busy() && core->runtime().manifest().id == "flint.world-clock" &&
            contains(client, "Time not set") && contains(client, "--:--") &&
            matchesRenderer(client, preview.image());
    }));
    const auto generation = core->runtime().generation();
    const auto showsLocalTime = [&](int minutes) {
        const auto local = QTime(0, 0).addSecs(int(core->now() % 86400) + minutes * 60);
        return core->runtime().generation() == generation && contains(client, "World Clock") &&
            contains(client, local.toString("HH:mm").toStdString()) &&
            matchesRenderer(client, preview.image());
    };
    client.syncTime();
    CHECK(waitFor([&] { return client.timeSynced() && showsLocalTime(180); }));
    flint::Writer setting;
    setting.text("utc_offset");
    setting.text("345");
    bool confirmed = false;
    client.request(flint::Method::settings_set, setting.data,
        [&](auto error, auto data) { confirmed = error == flint::Error::ok && data.empty(); });
    CHECK(waitFor([&] { return confirmed && showsLocalTime(345); }));
    const auto tap = [&](int x, int y) {
        return preview.sendTouch("down", x, y) && preview.sendTouch("up", x, y) &&
            client.advanceSimulation(50);
    };
    CHECK(tap(60, 100) && contains(client, "UTC+00:00"));
    CHECK(tap(100, 130) && contains(client, "UTC+01:00"));
    CHECK(tap(200, 190));
    CHECK(waitFor([&] { return contains(client, "UTC+01:00") && showsLocalTime(345); }));

    // Let the storage write interval expire so it cannot mask an accidental removal.
    CHECK(client.advanceSimulation(1000));
    CHECK(tap(60, 100) && contains(client, "Remove"));
    // Leave Remove by one pixel and return before the simulator processes the contact.
    CHECK(preview.sendTouch("down", 50, 193));
    CHECK(preview.sendTouch("move", 136, 193));
    CHECK(preview.sendTouch("move", 50, 193));
    CHECK(preview.sendTouch("up", 50, 193));
    CHECK(client.advanceSimulation(50));
    CHECK(contains(client, "Remove") && contains(client, "UTC+01:00"));
    CHECK(tap(30, 27));
    CHECK(waitFor([&] { return contains(client, "UTC+01:00") && showsLocalTime(345); }));

    CHECK(tap(60, 100) && contains(client, "Remove"));
    CHECK(tap(50, 193));
    CHECK(waitFor([&] {
        return !contains(client, "UTC+01:00") && contains(client, "+ Add") && showsLocalTime(345);
    }));
    return 0;
}
static int settingsNavigation() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    IgniteHub hub(&client);
    Preview preview(&client);
    client.startScenarioSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    preview.setActive(true);
    hub.openComponent("system.settings", "main");
    auto *core = client.simulator();
    CHECK(waitFor([&] {
        return !hub.busy() && core->runtime().manifest().id == "system.settings" &&
            core->runtime().manifest().version == 12 && core->runtime().component().id == "main";
    }));
    auto generation = core->runtime().generation();
    const auto frame = [&](std::string_view label) {
        return waitFor([&] {
            return core->runtime().generation() == generation && contains(client, label) &&
                matchesRenderer(client, preview.image());
        });
    };
    const auto tap = [&](int x, int y) {
        return preview.sendTouch("down", x, y) && preview.sendTouch("up", x, y) &&
            client.advanceSimulation(50) && client.advanceSimulation(50);
    };
    const auto back = [&] {
        return preview.sendTouch("down", 40, 110) && preview.sendTouch("move", 165, 110) &&
            preview.sendTouch("up", 165, 110) && client.advanceSimulation(50);
    };
    CHECK(frame("Display") && contains(client, "Date & time") && contains(client, "Power") &&
        contains(client, "Bluetooth") && contains(client, "Language"));
    CHECK(tap(140, 165) && frame("Unavailable"));
    CHECK(tap(140, 75) && frame("+03:00") && contains(client, "Last sync"));
    // Even a small excursion into the adjacent UTC control cancels the tap.
    CHECK(preview.sendTouch("down", 201, 31) && preview.sendTouch("move", 207, 31) &&
        preview.sendTouch("move", 201, 31) && preview.sendTouch("up", 201, 31));
    CHECK(client.advanceSimulation(50) && client.advanceSimulation(50) && frame("+03:00"));
    CHECK(tap(180, 31) && frame("+02:45"));
    CHECK(tap(234, 31) && frame("+03:00"));
    CHECK(tap(140, 129) && frame("Set manually") && contains(client, "31.12.2026"));
    CHECK(tap(140, 73) && frame("12 h"));
    CHECK(tap(140, 111) && frame("12/31/2026"));
    CHECK(tap(140, 149) && frame("Week starts Sunday"));
    CHECK(back() && frame("Display"));
    CHECK(tap(140, 30) && frame("Brightness"));
    CHECK(tap(100, 40) && frame("Current 100%") && client.virtualBrightness() == 100);
    CHECK(preview.sendTouch("down", 50, 190) && client.advanceSimulation(1100));
    CHECK(client.virtualBrightness() == 100 && !contains(client, "95%"));
    CHECK(preview.sendTouch("up", 50, 190) && client.advanceSimulation(50));
    CHECK(
        client.advanceSimulation(1000) && frame("Current 95%") && client.virtualBrightness() == 95);
    CHECK(tap(230, 190) && client.advanceSimulation(1000) && frame("Current 100%") &&
        client.virtualBrightness() == 100);
    CHECK(tap(50, 190) && client.advanceSimulation(1000) && frame("Current 95%"));
    // Read the saved level separately from the current level and the profile ceiling.
    const auto level = [&](std::string_view label, std::string_view percent) {
        FlintRender::Scene scene;
        if (!frame(label) || core->scene(scene) != flint::Error::ok || scene.count != 13)
            return false;
        const auto &op = scene.ops[8];
        return op.kind == FlintRender::Text &&
            std::string_view(reinterpret_cast<const char *>(scene.data + op.offset), op.length) ==
            percent;
    };
    CHECK(tap(140, 95) && client.advanceSimulation(1000) && frame("Automatic") &&
        level("Without sensor data", "50%"));
    CHECK(tap(50, 190) && level("Without sensor data", "45%") && contains(client, "Automatic"));
    CHECK(client.virtualBrightness() > 45);
    CHECK(client.setVirtualSensorAvailable(2, false) && client.advanceSimulation(1500) &&
        frame("Fallback") && level("Without sensor data", "45%"));
    // The virtual driver slews by at most five points per second in automatic mode.
    for (int step = 0; step < 11 && client.virtualBrightness() != 45; ++step)
        CHECK(client.advanceSimulation(1000));
    CHECK(client.virtualBrightness() == 45 && frame("Current 45%"));
    CHECK(client.setVirtualSensorAvailable(2, true) && client.advanceSimulation(1500) &&
        frame("Automatic") && level("Without sensor data", "45%") &&
        client.virtualBrightness() > 45);
    CHECK(tap(140, 95) && client.advanceSimulation(1000) && level("Manual brightness", "95%") &&
        contains(client, "Off") && client.virtualBrightness() == 95);
    CHECK(back() && frame("Screen timeout"));
    CHECK(back() && frame("Power"));
    CHECK(tap(140, 120) && frame("Economy") && contains(client, "Watch only"));
    CHECK(tap(140, 120) && client.virtualBrightness() == 40);
    CHECK(back() && frame("Display"));
    CHECK(tap(140, 30) && frame("Paused by profile") && contains(client, "Seconds") &&
        contains(client, "Screen timeout"));
    CHECK(tap(100, 40) && frame("Current 40%") && contains(client, "Profile max 40%") &&
        contains(client, "95%") && client.virtualBrightness() == 40);
    CHECK(tap(50, 190) && level("Manual brightness", "90%") && client.virtualBrightness() == 40);
    CHECK(tap(230, 190) && level("Manual brightness", "95%") && client.virtualBrightness() == 40);
    CHECK(back() && frame("Paused by profile"));
    CHECK(back() && frame("Language"));
    // The local language action relaunches Settings with the selected factory locale.
    CHECK(tap(140, 210) && core->runtime().generation() != generation);
    CHECK(core->runtime().manifest().id == "system.settings" &&
        core->runtime().component().id == "main");
    generation = core->runtime().generation();
    CHECK(frame("Дата и время") && contains(client, "Язык"));
    CHECK(tap(140, 75) && frame("12 ч") && contains(client, "12/31/2026") &&
        contains(client, "Неделя с воскресенья"));
    CHECK(tap(140, 187) && frame("Черновик"));
    CHECK(back() && frame("Задать вручную"));
    CHECK(back() && frame("Питание"));
    CHECK(back() && waitFor([&] {
        return core->runtime().manifest().id == "system.clock" &&
            matchesRenderer(client, preview.image());
    }));
    hub.openComponent("system.settings", "main");
    CHECK(waitFor([&] { return !hub.busy() && contains(client, "Экран"); }));
    generation = core->runtime().generation();
    CHECK(tap(140, 30) && frame("Яркость"));
    CHECK(tap(100, 40) && frame("Сейчас 40%") && level("Ручная яркость", "95%"));
    CHECK(tap(140, 95) && frame("Вкл") && level("Если нет показаний", "45%"));
    CHECK(tap(230, 190) && level("Если нет показаний", "50%") && client.virtualBrightness() == 40);

    // Boot the same store without an ALS. Auto may be disabled but cannot be enabled again.
    CHECK(PlatformClientTestAccess::reboot(client, false, false));
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    core = client.simulator();
    hub.openComponent("system.settings", "main");
    CHECK(waitFor([&] { return !hub.busy() && contains(client, "Экран"); }));
    generation = core->runtime().generation();
    CHECK(tap(140, 30) && frame("Яркость"));
    CHECK(tap(100, 40) && frame("Резерв · до 40%") && contains(client, "Вкл") &&
        level("Если нет показаний", "50%") && client.virtualBrightness() == 40);
    CHECK(tap(230, 190) && level("Если нет показаний", "55%") && frame("Сейчас 40%"));
    CHECK(tap(140, 95) && frame("Нет") && level("Ручная яркость", "95%") &&
        client.virtualBrightness() == 40);
    CHECK(tap(140, 95) && frame("Нет") && contains(client, "Профиль до 40%"));
    CHECK(back() && frame("Тайм-аут экрана"));
    return 0;
}

static int frameMetrics() {
    PlatformClient client;
    Preview preview(&client);
    CHECK(preview.frameMetrics().isEmpty());
    PreviewTestAccess::publishAt(preview, 1000000000);
    CHECK(!preview.frameMetrics().contains("changedPercent"));
    CHECK(!preview.frameMetrics().contains("framesPerSecond"));
    PreviewTestAccess::publishAt(preview, 1250000000);
    const auto pair = preview.frameMetrics();
    CHECK(pair.value("framesPerSecond").toDouble() == 4);
    CHECK(pair.value("changedPercent").toDouble() == 50);
    CHECK(pair.value("sceneMs").toDouble() == 0.123);
    CHECK(pair.value("rasterMs").toDouble() == 0.321);
    CHECK(pair.value("commands").toInt() == 7);
    PreviewTestAccess::publishAt(preview, 1250000000);
    CHECK(!preview.frameMetrics().contains("framesPerSecond"));
    preview.setActive(false);
    CHECK(preview.frameMetrics().isEmpty());
    preview.setActive(true);

    FlintRender::Scene scene;
    FlintRender::rect(scene, 0, 0, 280, 240, 0);
    PreviewTestAccess::draw(preview, scene);
    CHECK(!preview.frameMetrics().contains("changedPercent"));
    PreviewTestAccess::draw(preview, scene);
    CHECK(preview.frameMetrics().value("changedPercent") == 0.0);
    FlintRender::rect(scene, 279, 239, 1, 1, 0xffff);
    PreviewTestAccess::draw(preview, scene);
    CHECK(preview.frameMetrics().value("commands").toInt() == 2);
    CHECK(preview.frameMetrics().value("changedPercent").toDouble() == 100.0 / (280 * 240));
    FlintRender::rect(scene, 0, 0, 280, 240, 0xf800);
    PreviewTestAccess::draw(preview, scene);
    CHECK(preview.frameMetrics().value("changedPercent").toDouble() == 100);

    client.setAutoSyncTime(false);
    client.startSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown(); }));
    preview.refresh();
    CHECK(preview.frameMetrics().contains("changedPercent"));
    CHECK(PlatformClientTestAccess::switchSimulator(client));
    CHECK(preview.frameMetrics().isEmpty());
    CHECK(waitFor([&] { return client.packageBudgetKnown(); }));
    CHECK(preview.frameMetrics().contains("sceneMs"));
    CHECK(!preview.frameMetrics().value("decoded").toBool());
    client.disconnectDevice();
    CHECK(preview.frameMetrics().isEmpty());
    return 0;
}

static int gestures() {
    PlatformClient client;
    Preview preview(&client);
    client.setAutoSyncTime(false);
    client.startSimulator();
    CHECK(waitFor([&] { return client.connected() && client.packageBudgetKnown(); }));
    auto *core = client.simulator();
    const auto active = [&] { return core->runtime().manifest().id; };
    CHECK(active() == "system.clock");
    QQuickView view;
    view.engine()->rootContext()->setContextProperty("preview", &preview);
    view.engine()->addImageProvider("ignite", new PreviewProvider(&preview));
    view.setInitialProperties({{"session", QVariant::fromValue(&client)}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(620, 488);
    view.setSource(QUrl("qrc:/tests/preview_gestures.qml"));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    auto *area = view.rootObject()->findChild<QQuickItem *>("previewTouch");
    CHECK(area && area->width() > 280 && area->height() > 240);
    auto point = [&](int x, int y) {
        // Inject the center of each logical pixel. QTest rounds to a window
        // point, then Preview truncates to the Spark pixel that contains it.
        const QPointF center((x + 0.5) * area->width() / 280, (y + 0.5) * area->height() / 240);
        return area->mapToScene(center).toPoint();
    };
    const auto down = [&](int x, int y) {
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, point(x, y));
    };
    const auto up = [&](int x, int y) {
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, point(x, y));
    };
    const auto move = [&](int x, int y) { QTest::mouseMove(&view, point(x, y)); };
    const auto tap = [&](int x, int y) { down(x, y); up(x, y); };

    down(0, 0); // Outside the rounded screen.
    CHECK(client.advanceSimulation(650));
    up(0, 0);
    CHECK(!contains(client, "Watch faces"));
    down(140, 120);
    CHECK(client.advanceSimulation(610) && contains(client, "Watch faces"));
    up(140, 120);
    tap(31, 28);
    CHECK(!contains(client, "Watch faces"));

    down(142, 10);
    move(145, 36);
    up(150, 90);
    CHECK(client.advanceSimulation(50) && contains(client, "Balanced") &&
        contains(client, "Use Economy"));
    const int initialBrightness = client.virtualBrightness();
    CHECK(initialBrightness > 40);
    tap(140, 78);
    CHECK(client.advanceSimulation(50) && contains(client, "Turn economy off") &&
        contains(client, "max 40%") && client.virtualBrightness() == 40);
    CHECK(waitFor([&] { return matchesRenderer(client, preview.image()); }));
    tap(140, 78);
    CHECK(client.advanceSimulation(50) && contains(client, "Balanced") &&
        contains(client, "Use Economy") && !contains(client, "max 40%"));
    // Core lowers a new cap immediately but rate-limits upward changes to once a second.
    CHECK(client.advanceSimulation(1000) && client.virtualBrightness() == initialBrightness);
    // Swipe outside the brightness slider. Lock must consume touches until release.
    down(220, 190);
    move(80, 190);
    up(80, 190);
    CHECK(client.advanceSimulation(50) && contains(client, "Flashlight"));
    CHECK(waitFor([&] { return matchesRenderer(client, preview.image()); }));
    tap(70, 135);
    CHECK(client.advanceSimulation(50));
    CHECK(waitFor([&] {
        return preview.image().pixel(140, 120) == qRgb(255, 255, 255) &&
            matchesRenderer(client, preview.image());
    }));
    // Exactly 152 Spark rows cover the full flashlight range. A rounded
    // edge landing one row early leaves the simulated driver at 6%.
    const auto nativeRow = [&](int y) {
        return int(area->mapFromScene(point(140, y)).y() / (area->height() / 240));
    };
    CHECK(nativeRow(48) == 48 && nativeRow(200) == 200);
    down(140, 48);
    move(140, 200);
    CHECK(client.advanceSimulation(50) && client.virtualBrightness() == 5);
    CHECK(waitFor(
        [&] { return contains(client, "Max 100%") && matchesRenderer(client, preview.image()); }));
    up(140, 200);
    CHECK(client.advanceSimulation(50) && !contains(client, "Max 100%") &&
        client.virtualBrightness() == 5);
    tap(140, 120);
    CHECK(client.advanceSimulation(50) && contains(client, "Flashlight"));
    CHECK(client.advanceSimulation(1000) && client.virtualBrightness() == initialBrightness);
    tap(200, 135);
    CHECK(client.advanceSimulation(50) && contains(client, "Touch locked"));
    tap(140, 180);
    CHECK(client.advanceSimulation(50) && contains(client, "Touch locked"));
    down(140, 180);
    CHECK(client.advanceSimulation(2000) && contains(client, "Release"));
    CHECK(waitFor([&] { return matchesRenderer(client, preview.image()); }));
    up(140, 180);
    CHECK(client.advanceSimulation(50) && contains(client, "Flashlight"));
    down(80, 190);
    move(220, 190);
    up(220, 190);
    CHECK(client.advanceSimulation(50) && contains(client, "Use Economy"));
    down(140, 180);
    move(140, 90);
    up(140, 90);
    CHECK(client.advanceSimulation(50) && !contains(client, "Use Economy") &&
        active() == "system.clock");

    down(200, 120);
    move(70, 120);
    preview.setInputFocus(false);
    up(70, 120);
    CHECK(client.advanceSimulation(1100) && active() == "system.clock");
    down(200, 120);
    move(70, 120);
    move(-10, 120); // A drag outside the screen cancels, even if the pointer returns.
    up(70, 120);
    CHECK(client.advanceSimulation(1100) && active() == "system.clock");
    down(200, 120);
    move(70, 120);
    up(70, 120);
    CHECK(client.advanceSimulation(1100) && active() == "system.launcher");
    CHECK(waitFor([&] { return matchesRenderer(client, preview.image()); }));
    FlintRender::Scene scene;
    CHECK(core->scene(scene) == flint::Error::ok);
    // Factory order varies by filesystem. The Settings gear has a transparent centre.
    int visibleIcons = 0;
    const auto frame = preview.image();
    for (int i = 0; i < scene.count; ++i) {
        const auto &icon = scene.ops[i];
        if (icon.kind != FlintRender::CatalogIcon)
            continue;
        const QRect bounds(icon.x, icon.y, icon.w, icon.h);
        CHECK(bounds.size() == QSize(48, 48) && frame.rect().contains(bounds));
        const auto pixels = frame.copy(bounds);
        QImage blank(pixels.size(), pixels.format());
        blank.fill(pixels.pixel(0, 0));
        CHECK(pixels != blank);
        ++visibleIcons;
    }
    CHECK(visibleIcons == 4);

    // The first launcher row must be selected by its coordinates, once only.
    const auto generation = core->runtime().generation();
    down(110, 35);
    move(130, 35);
    move(110, 35);
    up(110, 35);
    CHECK(client.advanceSimulation(50) && core->runtime().generation() == generation);
    tap(110, 35);
    CHECK(waitFor([&] { return active() != "system.launcher"; }));
    CHECK(core->runtime().generation() != generation);
    CHECK(view.rootObject()->property("currentIndex").toInt() == 0);
    CHECK(core->launch("system.clock", "main") == flint::Error::ok);
    preview.refresh();
    view.resize(300, 410);
    CHECK(waitFor([&] {
        return area->width() > 0 && area->width() < 280 && area->height() > 0 &&
            view.geometry().size() == QSize(300, 410) &&
            QRect(QPoint(), view.size()).contains(point(200, 110)) &&
            QRect(QPoint(), view.size()).contains(point(60, 110));
    }));
    auto *touch = QTest::createTouchDevice();
    QTest::touchEvent(&view, touch).press(0, point(200, 110), &view);
    QTest::touchEvent(&view, touch).move(0, point(60, 110), &view);
    QTest::touchEvent(&view, touch).release(0, point(60, 110), &view);
    CHECK(client.advanceSimulation(1100) && active() == "system.launcher");
    CHECK(view.rootObject()->property("currentIndex").toInt() == 0);
    const auto pos = point(140, 100);
    QWheelEvent wheel(pos, view.mapToGlobal(pos), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
        Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&view, &wheel);
    CHECK(wheel.isAccepted() && client.advanceSimulation(50));
    CHECK(core->scene(scene) == flint::Error::ok);
    CHECK(std::any_of(scene.ops, scene.ops + scene.count, [](const auto &op) {
        return op.kind == FlintRender::Rounded && op.x == 16 && op.y == 66;
    }));
    CHECK(preview.sendTouch("down", 90, 35));
    CHECK(core->launch("system.clock", "main") == flint::Error::ok);
    CHECK(!preview.sendTouch("up", 90, 35));
    CHECK(client.advanceSimulation(700) && active() == "system.clock");

    // A button-only app receives one press, never a synthetic second click.
    const auto staging = QString::fromStdString(core->packages().staging());
    CHECK(QFile::copy(QStringLiteral(FLINT_COUNTER_PACKAGE), staging));
    std::string id;
    CHECK(core->packages().commit(staging.toStdString(), id) == flint::Error::ok);
    CHECK(core->launch(id, "main") == flint::Error::ok);
    preview.refresh();
    tap(140, 120);
    CHECK(client.advanceSimulation(50) && contains(client, "Count: 1"));
    QTest::keyClick(&view, Qt::Key_Space);
    CHECK(client.advanceSimulation(50) && contains(client, "Count: 2"));
    QTest::touchEvent(&view, touch).press(0, point(140, 120), &view);
    QTest::touchEvent(&view, touch).release(0, point(140, 120), &view);
    CHECK(client.advanceSimulation(50) && contains(client, "Count: 3"));
    down(140, 230);
    move(140, 90);
    up(140, 90);
    CHECK(client.advanceSimulation(50) && active() == "system.clock");
    // A freshly installed package can be anywhere in the catalog. Find its
    // selected row after asking the real launcher to scroll into view.
    IgniteHub hub(&client);
    const auto listed = [&] {
        for (const auto &entry : hub.packages())
            if (entry.toMap().value("id").toString() == QString::fromStdString(id))
                return true;
        return false;
    };
    hub.refresh();
    CHECK(waitFor(listed));
    CHECK(core->launch("system.launcher", "main") == flint::Error::ok);
    CHECK(client.advanceSimulation(500));
    int slot = 0;
    core->packages().visit([&](const flint::Installed &app) {
        for (const auto &component : app.manifest.components) {
            if (app.manifest.id == id && component.id == "main")
                return false;
            if (flint::launcherApp(app, component))
                ++slot;
        }
        return true;
    });
    CHECK(preview.sendInput("rotate", slot) && client.advanceSimulation(50));
    CHECK(core->scene(scene) == flint::Error::ok);
    const auto row = std::find_if(scene.ops, scene.ops + scene.count,
        [](const auto &op) { return op.kind == FlintRender::Rounded && op.w == 246; });
    CHECK(row != scene.ops + scene.count);
    const int rowY = row->y + 24;
    const auto card = [&] {
        return preview.sendTouch("down", 105, rowY) && client.advanceSimulation(625) &&
            preview.sendTouch("up", 105, rowY) && client.advanceSimulation(20) &&
            contains(client, "Remove package");
    };
    const auto shown = [&] {
        return waitFor([&] { return !core->frameAcknowledgementPending(); }) &&
            client.advanceSimulation(5);
    };
    const auto button = [&](int y) {
        return preview.sendTouch("down", 115, y) && preview.sendTouch("up", 115, y) &&
            client.advanceSimulation(20);
    };
    CHECK(card() && core->frameAcknowledgementPending());
    CHECK(button(205) && !contains(client, "Remove package?"));
    CHECK(shown() && contains(client, "Remove package"));
    CHECK(button(205) && contains(client, "Remove package?"));
    const int stale = preview.revision();
    preview.refresh();
    preview.trackFrame(area, stale, false);
    CHECK(contains(client, "Remove package?") && core->frameAcknowledgementPending());
    CHECK(button(151) && contains(client, "Remove package?"));
    CHECK(shown() && button(205) && !contains(client, "Remove package?"));
    CHECK(shown() && button(205) && contains(client, "Remove package?"));
    // A load error for this revision closes the dialog even if a swap is queued.
    preview.trackFrame(area, preview.revision(), false);
    CHECK(client.advanceSimulation(50) && !contains(client, "Remove package?"));
    CHECK(waitFor([&] { return !PreviewTestAccess::missingImage(preview); }));
    flint::Installed found;
    CHECK(core->packages().locate(id, found) == flint::Error::ok);
    CHECK(card() && shown() && button(205) && shown() && contains(client, "Remove package?"));
    // Even after a successful swap, losing the current image must disarm removal.
    preview.trackFrame(area, preview.revision(), false);
    CHECK(!button(151) && !preview.sendInput("rotate", 1));
    CHECK(client.advanceSimulation(50) && !contains(client, "Remove package?"));
    CHECK(waitFor([&] { return !PreviewTestAccess::missingImage(preview); }));
    CHECK(core->packages().locate(id, found) == flint::Error::ok);
    // Clip only the top of the image through an ancestor. Both buttons stay in the
    // window at their original coordinates, but the package ID is outside the viewport.
    auto *viewport = view.rootObject()->findChild<QQuickItem *>("previewViewport");
    CHECK(viewport && viewport->clip());
    const auto clipAndSwap = [&](int top) {
        bool swapped = false;
        QObject guard;
        QObject::connect(
            &view, &QQuickWindow::afterAnimating, &guard,
            [&] {
                QObject::connect(
                    &view, &QQuickWindow::frameSwapped, &guard,
                    [&] {
                        // Drain the presentation callback queued for this same swap.
                        QMetaObject::invokeMethod(
                            &guard, [&] { swapped = true; }, Qt::QueuedConnection);
                    },
                    Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
            },
            Qt::SingleShotConnection);
        viewport->setY(top);
        view.update();
        return waitFor([&] { return swapped; });
    };
    CHECK(card() && shown());
    const int cut = viewport->parentItem()->mapFromScene(point(115, 128)).toPoint().y();
    CHECK(button(205) && contains(client, "Remove package?"));
    // Clip synchronously before Qt processes the new image, then force a second swap
    // so deferred image-status notifications also run under the clip.
    CHECK(clipAndSwap(cut));
    CHECK(clipAndSwap(cut + 2));
    const auto inViewport = [&](int y) {
        return viewport->contains(viewport->mapFromScene(point(115, y)));
    };
    CHECK(!inViewport(120) && inViewport(151) && inViewport(205));
    CHECK(core->frameAcknowledgementPending());
    CHECK(button(151) && contains(client, "Remove package?"));
    CHECK(core->packages().locate(id, found) == flint::Error::ok);
    CHECK(core->frameAcknowledgementPending());
    const auto confirmation = preview.revision();
    CHECK(clipAndSwap(0) && shown() && preview.revision() == confirmation);
    // Scrolling after a successful swap must not leave a live Remove button
    // while the ID is hidden. Exercise real QML input, not direct injection.
    CHECK(clipAndSwap(cut));
    tap(115, 151);
    CHECK(client.advanceSimulation(50) && contains(client, "Remove package?"));
    CHECK(core->packages().locate(id, found) == flint::Error::ok);
    CHECK(clipAndSwap(0));
    tap(115, 151);
    CHECK(client.advanceSimulation(50) && contains(client, "Package removed"));
    CHECK(core->packages().locate(id, found) == flint::Error::source_unavailable);
    CHECK(shown() && button(201) && active() == "system.launcher");
    CHECK(waitFor([&] { return !listed() && !hub.busy(); }));

    // Exercise the modal through the same QML frame and input path as the launcher.
    WatchTimeZone zone(&client);
    // Keep the draft away from a minute boundary regardless of the host clock.
    constexpr uint64_t epoch = 1700000000 + 2 * 86400;
    flint::Writer utc;
    utc.n(epoch, 8);
    bool accepted = false;
    client.request(flint::Method::time_set, utc.data,
        [&](auto error, auto data) { accepted = error == flint::Error::ok && data.empty(); });
    CHECK(waitFor([&] { return accepted; }));
    zone.refreshHistory();
    CHECK(waitFor([&] { return zone.lastSync() == "17.11.2023 01:13:20 UTC+03:00"; }));
    const auto history = zone.lastSync();
    hub.openComponent("system.settings", "main");
    CHECK(waitFor([&] { return !hub.busy() && contains(client, "Date & time"); }));
    const auto owner = core->runtime().generation();
    const auto select = [&](int x, int y, std::string_view text) {
        tap(x, y);
        return client.advanceSimulation(50) && client.advanceSimulation(50) &&
            active() == "system.settings" && core->runtime().generation() == owner &&
            contains(client, text) && matchesRenderer(client, preview.image());
    };
    CHECK(select(120, 75, "Set manually"));
    CHECK(select(140, 187, "Minute"));
    CHECK(select(195, 200, "Set date and time?"));
    CHECK(core->frameAcknowledgementPending());
    CHECK(select(80, 200, "Set manually"));
    CHECK(!core->frameAcknowledgementPending());
    CHECK(select(140, 187, "Minute"));
    CHECK(select(46, 30, "Day"));
    CHECK(select(50, 140, "Day"));
    CHECK(select(195, 200, "Set date and time?") && core->frameAcknowledgementPending());
    CHECK(contains(client, "16.11.2023") && contains(client, "01:13:00   UTC+03:00"));
    const int question = preview.revision();
    preview.refresh();
    preview.trackFrame(area, question, true);
    // Queue both samples before Qt can swap. QTest mouse delivery pumps the event loop.
    CHECK(button(140) && contains(client, "Set date and time?"));
    CHECK(core->frameAcknowledgementPending());
    CHECK(clipAndSwap(cut) && core->frameAcknowledgementPending());
    CHECK(select(120, 140, "Set date and time?") && core->frameAcknowledgementPending());
    CHECK(zone.timeSource() == "companion" && zone.lastSync() == history && core->now() >= epoch);
    CHECK(clipAndSwap(0) && shown());
    CHECK(select(120, 140, "Set manually"));
    CHECK(core->now() / 60 == epoch / 60 - 1440);
    CHECK(waitFor([&] { return zone.timeSource() == "manual" && zone.lastSync() == history; }));
    client.syncTime();
    CHECK(waitFor([&] {
        return client.timeSynced() && zone.timeSource() == "companion" &&
            PlatformClientTestAccess::idle(client);
    }));
    preview.setActive(false);
    CHECK(!preview.sendTouch("down", 140, 120));
    return 0;
}

static QQuickItem *visibleItem(QQuickItem *item, const QString &name) {
    if (item->objectName() == name && item->isVisible())
        return item;
    for (auto *child : item->childItems())
        if (auto *found = visibleItem(child, name))
            return found;
    return nullptr;
}
static int deviceSnapshot() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    DeviceDiagnostics diagnostics(&client);
    Localization localization;
    localization.setLanguage("en");
    QQuickView view;
    view.engine()->rootContext()->setContextProperty("localization", &localization);
    view.setInitialProperties({{"session", QVariant::fromValue(&client)},
        {"diagnostics", QVariant::fromValue(&diagnostics)}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(360, 820);
    view.setSource(QUrl("qrc:/qt/qml/Flint/Flare/DeviceSnapshotCard.qml"));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    auto *card = view.rootObject();
    const auto find = [&](const QString &name) { return visibleItem(card, name); };
    const auto label = [&](const QString &name) {
        auto *item = find(name);
        return item ? item->property("text").toString() : QString{};
    };
    CHECK(label("snapshotStatus") == "Connect a watch to read its counters.");
    auto *button = find("snapshotRefresh");
    CHECK(button && !button->isEnabled());
    const auto requests = [&] { return client.diagnostics().value("requests").toULongLong(); };
    diagnostics.refresh();
    CHECK(requests() == 0);
    client.startSimulator();
    CHECK(waitFor([&] {
        return client.packageBudgetKnown() && PlatformClientTestAccess::idle(client) &&
            button->isEnabled();
    }));
    CHECK(!diagnostics.busy() && diagnostics.snapshot().isEmpty());
    const auto before = requests();
    // The simulator can finish during QTest's mouse event dispatch.
    bool sawBusy = false;
    const auto observer = QObject::connect(&diagnostics, &DeviceDiagnostics::changed, &view, [&] {
        if (diagnostics.busy()) {
            sawBusy =
                !button->isEnabled() && label("snapshotStatus") == "Simulator · Reading snapshot…";
            diagnostics.refresh();
        }
    });
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
        button->mapToScene(button->boundingRect().center()).toPoint());
    QObject::disconnect(observer);
    CHECK(sawBusy);
    CHECK(requests() == before + 1);
    CHECK(waitFor([&] { return !diagnostics.busy(); }));
    CHECK(!diagnostics.failed() && diagnostics.snapshot().size() == 1);
    CHECK(!find("counter-usb_rx_bytes"));
    CHECK(label("snapshotStatus") == "Simulator · No hardware counters reported.");

    using Rows = std::vector<std::pair<std::string, std::string>>;
    const auto encode = [](const Rows &rows) {
        flint::Writer writer;
        writer.n(rows.size(), 2);
        for (const auto &[key, value] : rows) {
            writer.text(key);
            writer.text(value);
        }
        return writer.data;
    };
    const auto respond = [&](const flint::Bytes &data, flint::Error error = flint::Error::ok) {
        diagnostics.refresh();
        return diagnostics.busy() && diagnostics.snapshot().isEmpty() &&
            PlatformClientTestAccess::reply(client, flint::Method::diagnostics, error, data) &&
            !diagnostics.busy();
    };
    // The device can fit only the truncation marker. A later, shorter counter
    // can also survive even when earlier fields were omitted.
    CHECK(respond(encode({{"diagnostics_truncated", "1"}})));
    CHECK(!diagnostics.failed() && diagnostics.snapshot().size() == 1);
    CHECK(find("partialSnapshot") && !find("counter-internal_free_bytes"));
    CHECK(label("snapshotStatus") == "Simulator · Read again to update.");
    CHECK(respond(encode({{"other", std::string(192, '1')}, {"usb_disconnects", "0"},
        {"diagnostics_truncated", "1"}})));
    CHECK(!diagnostics.failed() && diagnostics.snapshot().size() == 2);
    CHECK(waitFor([&] { return label("counter-usb_disconnects") == "0"; }));
    CHECK(label("counter-psram_free_bytes") == "Missing from partial snapshot");
    CHECK(find("partialSnapshot"));
    Rows rows{{"internal_free_bytes", "0"}, {"internal_minimum_bytes", "0"},
        {"internal_largest_bytes", "0"}, {"psram_free_bytes", "4194304"},
        {"psram_largest_bytes", "2097152"}, {"psram_minimum_bytes", "65536"},
        {"usb_rx_bytes", "18446744073709551615"}, {"usb_tx_bytes", "1024"}, {"usb_tx_errors", "0"},
        {"ble_state", "off"}, {"diagnostics_truncated", "0"}};
    CHECK(respond(encode(rows)));
    CHECK(!diagnostics.failed() && diagnostics.snapshot().size() == 10);
    CHECK(!find("partialSnapshot"));
    localization.setLanguage("en");
    view.engine()->retranslate();
    CHECK(waitFor([&] { return label("counter-usb_disconnects") == "Not reported"; }));
    rows.back().second = "1";
    CHECK(respond(encode(rows)));
    CHECK(find("partialSnapshot"));
    const auto accessible = [&](const QString &field) {
        auto *item = find("counter-" + field);
        auto *interface = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return interface ? interface->text(QAccessible::Name) : QString{};
    };
    const auto published = requests();
    for (const auto &language : {QStringLiteral("ru"), QStringLiteral("en")}) {
        localization.setLanguage(language);
        view.engine()->retranslate();
        for (int width : {360, 880}) {
            view.resize(width, width == 360 ? 860 : 520);
            CHECK(waitFor([&] {
                auto *last = find("counter-usb_disconnects");
                return card->width() == width && last && last->width() > 0 &&
                    card->boundingRect().contains(last->mapRectToScene(last->boundingRect())) &&
                    find("counter-internal_free_bytes") &&
                    label("counter-usb_disconnects") ==
                    (language == "ru" ? "Нет в частичном снимке" : "Missing from partial snapshot");
            }));
            const bool ru = language == "ru";
            CHECK(accessible("internal_free_bytes") ==
                (ru ? "ОЗУ на чипе (байты), Свободно, 0" : "On-chip RAM (bytes), Free, 0"));
            CHECK(accessible("psram_free_bytes") ==
                (ru ? "PSRAM (байты), Свободно, 4194304" : "PSRAM (bytes), Free, 4194304"));
            CHECK(accessible("usb_rx_bytes") ==
                (ru ? "USB, Принято (байты), 18446744073709551615"
                    : "USB, Received (bytes), 18446744073709551615"));
            CHECK(accessible("usb_tx_errors") ==
                (ru ? "USB, Ошибки передачи, 0" : "USB, Transmission errors, 0"));
            CHECK(label("snapshotStatus").startsWith(ru ? "Симулятор · " : "Simulator · "));
            CHECK(label("counter-internal_free_bytes") == "0");
            CHECK(label("counter-usb_rx_bytes") == "18446744073709551615");
            for (const auto &field : {"usb_disconnects", "usb_rx_bytes", "psram_largest_bytes"}) {
                auto *item = find(QString("counter-") + field);
                CHECK(item);
                CHECK(waitFor([&] {
                    return item->width() > 1 &&
                        card->boundingRect().contains(item->mapRectToScene(item->boundingRect())) &&
                        item->property("contentWidth").toReal() <= item->width() + 1;
                }));
            }
        }
    }
    CHECK(requests() == published);
    CHECK(respond({}, flint::Error::permission_denied));
    CHECK(diagnostics.failed() && diagnostics.snapshot().isEmpty());
    CHECK(!find("counter-usb_rx_bytes") && !find("partialSnapshot"));
    CHECK(label("snapshotStatus") ==
        "Simulator · Snapshot failed. " + platformError(flint::Error::permission_denied));
    localization.setLanguage("ru");
    view.engine()->retranslate();
    CHECK(label("snapshotStatus") ==
        "Симулятор · Ошибка получения снимка. " + platformError(flint::Error::permission_denied));
    const auto rejected = [&](const flint::Bytes &bytes) {
        return respond(bytes) && diagnostics.failed() && diagnostics.snapshot().isEmpty();
    };
    for (const auto &invalid : {"", "-1", "+2", " 1", "10x", "18446744073709551616"}) {
        rows.front().second = invalid;
        CHECK(rejected(encode(rows)));
    }
    const std::pair<std::string, std::string> marker{"diagnostics_truncated", "0"};
    CHECK(rejected(encode({{"internal_free_bytes", "1"}})));
    CHECK(rejected(encode({{"diagnostics_truncated", "2"}})));
    CHECK(rejected(encode({marker, {"x", "0"}})));
    CHECK(rejected(encode({{"x", "0"}, {"x", "1"}, marker})));
    CHECK(rejected(encode({{std::string(81, 'x'), "0"}, marker})));
    CHECK(rejected(encode({{"x", std::string(193, '1')}, marker})));
    CHECK(rejected({129, 0}));
    auto data = encode({marker});
    data.push_back(0);
    CHECK(rejected(data));
    data.resize(data.size() - 2);
    CHECK(rejected(data));
    Rows full;
    for (int i = 0; i < 126; ++i)
        full.emplace_back(std::to_string(i), "x");
    full.emplace_back(std::string(80, 'x'), std::string(192, '1'));
    full.push_back(marker);
    CHECK(respond(encode(full)) && !diagnostics.failed());
    diagnostics.refresh();
    CHECK(diagnostics.busy());
    CHECK(PlatformClientTestAccess::switchSimulator(client));
    CHECK(!diagnostics.busy() && !diagnostics.failed() && diagnostics.snapshot().isEmpty());
    CHECK(waitFor(
        [&] { return client.packageBudgetKnown() && PlatformClientTestAccess::idle(client); }));
    CHECK(diagnostics.snapshot().isEmpty());
    CHECK(respond(encode({{"usb_tx_bytes", "23"}, marker})));
    CHECK(diagnostics.snapshot().value("usb_tx_bytes").toString() == "23");
    client.disconnectDevice();
    CHECK(diagnostics.snapshot().isEmpty());
    CHECK(label("snapshotStatus") == "Подключите часы для чтения счётчиков.");
    PlatformClientTestAccess::markRemote(client);
    emit client.changed();
    CHECK(label("snapshotStatus").startsWith("Часы · "));
    client.disconnectDevice();
    return 0;
}

static int metricsPanel() {
    PlatformClient client;
    Preview preview(&client);
    Localization localization;
    QQuickView view;
    view.engine()->rootContext()->setContextProperty("preview", &preview);
    view.engine()->rootContext()->setContextProperty("localization", &localization);
    view.engine()->addImageProvider("ignite", new PreviewProvider(&preview));
    view.setInitialProperties({{"session", QVariant::fromValue(&client)}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(340, 700);
    view.setSource(QUrl("qrc:/qt/qml/Flint/Flare/WatchPreview.qml"));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    auto *card = view.rootObject();
    const auto find = [&](const QString &name) { return visibleItem(card, name); };
    auto *toggle = find("toggleMetrics");
    CHECK(toggle && !find("previewMetrics"));
    const auto click = [&] {
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
            toggle->mapToScene(toggle->boundingRect().center()).toPoint());
    };
    click();
    CHECK(waitFor([&] { return find("metricsState"); }));
    CHECK(!find("metricsScene") && !find("metricsRate"));
    client.setAutoSyncTime(false);
    client.startSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown(); }));
    preview.setActive(false);
    CHECK(find("metricsState") && !find("metricsScene"));
    preview.setActive(true);
    CHECK(find("metricsState") && find("metricsScene") && !find("metricsChange"));
    preview.refresh();
    CHECK(find("metricsChange") && find("metricsRate") && !find("metricsState"));
    const auto last = preview.frameMetrics();
    const int published = preview.revision();
    PreviewProvider provider(&preview);
    QTemporaryDir output;
    CHECK(output.isValid());
    CHECK(provider.requestImage({}, nullptr, {}) == preview.image());
    CHECK(preview.capture(QUrl::fromLocalFile(output.filePath("frame.png"))));
    CHECK(preview.frameMetrics() == last && preview.revision() == published);
    CHECK(client.info().value("profile").toString() == "flint_spark");
    const auto cornersReady = [&] {
        const auto *area = find("previewTouch");
        if (!area || area->width() <= 0 || area->height() <= 0)
            return false;
        const auto shot = view.grabWindow();
        const auto tone = card->property("tone").value<QColor>().rgb();
        const auto frame = preview.image();
        // The 43 px arc intersects each diagonal at 12.6 px. Sample both
        // sides away from antialiasing, in native screen coordinates.
        for (const int x : {0, 280}) {
            for (const int y : {0, 240}) {
                for (const int d : {7, 19}) {
                    const QPoint native(x ? x - d : d, y ? y - d : d);
                    const auto point = area->mapToScene(
                        {native.x() * area->width() / 280, native.y() * area->height() / 240});
                    const auto pixel = QPointF(point.x() * shot.width() / view.width(),
                        point.y() * shot.height() / view.height()).toPoint();
                    const auto expected = d == 7 ? tone : frame.pixel(native);
                    if (!shot.valid(pixel) || shot.pixel(pixel) != expected)
                        return false;
                }
            }
        }
        return true;
    };
    for (const auto &language : {QStringLiteral("ru"), QStringLiteral("en")}) {
        localization.setLanguage(language);
        view.engine()->retranslate();
        for (const int width : {340, 880}) {
            view.resize(width, 700);
            CHECK(waitFor([&] {
                auto *panel = find("previewMetrics");
                return panel && card->width() == width && panel->width() == width - 32;
            }));
            // Layout can settle before the four Canvas delegates paint.
            CHECK(waitFor(cornersReady));
            CHECK(find("metricsSource") && find("metricsScene") && find("metricsRate"));
            CHECK(find("metricsSource")->property("text").toString() ==
                (language == "ru" ? "Предпросмотр на этом ПК" : "Preview on this computer"));
            CHECK(find("metricsScene")->property("text").toString() ==
                (language == "ru" ? "Сборка сцены симулятора" : "Simulator scene"));
            CHECK(find("metricsRate")
                    ->property("text")
                    .toString()
                    .endsWith(language == "ru" ? "кадр/с" : "frames/s"));
            for (const auto *item : find("previewMetrics")->childItems()) {
                if (!item->isVisible())
                    continue;
                const auto bounds = item->mapRectToScene(item->boundingRect());
                CHECK(card->boundingRect().contains(bounds));
                CHECK(item->property("contentWidth").toReal() <= item->width() + 1);
            }
        }
    }
    preview.setActive(false);
    const int revision = preview.revision();
    click();
    CHECK(!find("previewMetrics"));
    click();
    CHECK(find("metricsState"));
    CHECK(card->setProperty("compact", true));
    CHECK(!find("toggleMetrics") && !find("previewMetrics"));
    CHECK(preview.revision() == revision && preview.frameMetrics().isEmpty());
    client.disconnectDevice();
    return 0;
}

static int notes() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    IgniteHub hub(&client);
    Preview preview(&client);
    Localization localization;
    CHECK(QCoreApplication::installTranslator(&localization));
    const auto url = QUrl::fromLocalFile(QStringLiteral(FLINT_NOTES_PACKAGE));
    const auto id = QStringLiteral("flint.notes");
    const auto ready = [&] {
        return client.packageBudgetKnown() && !hub.busy() && !hub.packages().isEmpty() &&
            PlatformClientTestAccess::idle(client);
    };
    const auto installed = [&] {
        for (const auto &entry : hub.packages())
            if (entry.toMap().value("id") == id)
                return true;
        return false;
    };
    for (const auto missing : {flint::CapInteractiveUi, flint::CapTouchBounds,
             flint::CapUtf8Cursor | flint::CapTouchBounds, flint::CapUtf8Cursor}) {
        client.startScenarioSimulator();
        CHECK(PlatformClientTestAccess::helloWithout(client, missing));
        CHECK(waitFor(ready));
        const auto requests = client.diagnostics().value("requests");
        for (const auto &language : {QStringLiteral("ru"), QStringLiteral("en")}) {
            localization.setLanguage(language);
            hub.install(url);
            CHECK(!hub.busy() && hub.progress() == 0 && !installed());
            CHECK(PlatformClientTestAccess::idle(client));
            CHECK(client.diagnostics().value("requests") == requests);
            const bool ru = language == "ru";
            if (missing == flint::CapInteractiveUi) {
                CHECK(hub.message() == platformError(flint::Error::not_supported));
                continue;
            }
            CHECK(hub.message().contains(ru ? "обновите прошивку" : "Update the watch firmware"));
            if (missing & flint::CapUtf8Cursor) {
                CHECK(hub.message().contains("UTF-8"));
                CHECK(hub.message().contains(ru ? "не поддерживает" : "firmware lacks"));
            } else {
                CHECK(hub.message().contains(ru ? "границы кнопки" : "button edges"));
            }
        }
    }
    for (const auto &language : {QStringLiteral("en"), QStringLiteral("ru")}) {
        localization.setLanguage(language);
        client.startScenarioSimulator();
        CHECK(waitFor(ready));
        CHECK((client.capabilities() & flint::CapUtf8Cursor) && hub.message().isEmpty());
        CHECK(!installed());
        const bool ru = language == "ru";
        if (ru) {
            hub.setRole(int(flint::Role::locale), "system.locale-ru", "ru");
            CHECK(waitFor(ready));
        }
        preview.setActive(true);
        hub.install(url);
        CHECK(waitFor([&] { return ready() && installed() && hub.progress() == 1; }));
        hub.openComponent(id, "main");
        CHECK(waitFor([&] {
            const auto &manifest = client.simulator()->runtime().manifest();
            return !hub.busy() && manifest.id == "flint.notes" &&
                manifest.capabilities == 334019 && contains(client, ru ? "Заметки" : "Notes") &&
                contains(client, ru ? "+ Добавить" : "+ New note") &&
                matchesRenderer(client, preview.image());
        }));
        preview.setActive(false);
    }
    QCoreApplication::removeTranslator(&localization);
    return 0;
}
static int deviceInfo() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    WatchTimeZone zone(&client);
    IgniteHub hub(&client);
    Preview preview(&client);
    const auto id = QStringLiteral("flint.device-info");
    const auto installed = [&] {
        for (const auto &entry : hub.packages())
            if (entry.toMap().value("id") == id)
                return true;
        return false;
    };
    client.startScenarioSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    CHECK(!client.safeMode() && (client.capabilities() & flint::CapPreferenceEvents));
    // A truncated response must not announce a safe boot, even when its first field says so.
    flint::Writer truncated;
    truncated.n(2, 2);
    truncated.text("safe_mode");
    truncated.text("1");
    client.request(flint::Method::settings_get, {}, [](auto, auto) {});
    CHECK(PlatformClientTestAccess::reply(
        client, flint::Method::settings_get, flint::Error::ok, truncated.data));
    CHECK(!client.safeMode());
    preview.setActive(true);
    hub.install(QUrl::fromLocalFile(QStringLiteral(FLINT_DEVICE_INFO_PACKAGE)));
    CHECK(waitFor([&] { return !hub.busy() && installed() && hub.progress() == 1; }));
    hub.openComponent(id, "main");
    CHECK(waitFor([&] {
        return !hub.busy() && contains(client, "Simulator") && contains(client, "Balanced") &&
            contains(client, "FlinT Spark") && matchesRenderer(client, preview.image());
    }));
    const auto generation = client.simulator()->runtime().generation();
    const auto live = [&](std::string_view power) {
        return client.simulator()->runtime().generation() == generation &&
            contains(client, power) && matchesRenderer(client, preview.image());
    };
    flint::Writer profile;
    profile.text("power_profile");
    profile.text("economy");
    bool confirmed = false;
    client.request(flint::Method::settings_set, profile.data,
        [&](auto error, auto data) { confirmed = error == flint::Error::ok && data.empty(); });
    CHECK(waitFor([&] { return confirmed && live("Economy"); }));
    hub.setRole(int(flint::Role::locale), "system.locale-ru", "ru");
    CHECK(waitFor(
        [&] { return !hub.busy() && live("Экономичный") && contains(client, "Симулятор"); }));

    CHECK(PlatformClientTestAccess::reboot(client, true));
    CHECK(waitFor([&] {
        return client.safeMode() && installed() && contains(client, "Безопасный режим") &&
            matchesRenderer(client, preview.image());
    }));
    Studio studio;
    Localization localization;
    CHECK(QCoreApplication::installTranslator(&localization));
    QQuickView gallery;
    auto *context = gallery.engine()->rootContext();
    context->setContextProperty("client", &client);
    context->setContextProperty("hub", &hub);
    context->setContextProperty("studio", &studio);
    context->setContextProperty("localization", &localization);
    gallery.setResizeMode(QQuickView::SizeRootObjectToView);
    gallery.resize(520, 720);
    gallery.setSource(QUrl("qrc:/qt/qml/Flint/Flare/FaceGalleryPage.qml"));
    CHECK(gallery.status() == QQuickView::Ready);
    gallery.show();
    CHECK(QTest::qWaitForWindowExposed(&gallery));
    const auto cardsReady = [&] {
        for (const auto &entry : hub.packages())
            if (!visibleItem(
                    gallery.rootObject(), "packageCard-" + entry.toMap().value("id").toString()))
                return false;
        return gallery.incubationController()->incubatingObjectCount() == 0;
    };
    CHECK(waitFor(cardsReady));
    const auto enabled = [&](const QString &component, bool expected) {
        auto *button = visibleItem(gallery.rootObject(), "openComponent-" + component);
        return button && button->isEnabled() == expected;
    };
    CHECK(enabled(id + "/main", false) && enabled("system.launcher/main", false) &&
        enabled("system.settings/main", true));
    for (const auto &language : {QStringLiteral("ru"), QStringLiteral("en")}) {
        localization.setLanguage(language);
        gallery.engine()->retranslate();
        gallery.resize(language == "ru" ? 520 : 1024, 720);
        CHECK(waitFor([&] {
            auto *help = visibleItem(gallery.rootObject(), "safeModeHelp");
            return cardsReady() && help && gallery.rootObject()->width() == gallery.width() &&
                help->width() > gallery.width() - 150 &&
                help->property("text").toString().contains(
                    language == "ru" ? "перезагрузите" : "Restart") &&
                help->property("contentWidth").toReal() <= help->width() + 1 &&
                help->property("contentHeight").toReal() <= help->height() + 1;
        }));
    }
    auto *remove = visibleItem(gallery.rootObject(), "removePackage-" + id);
    auto *dialog = gallery.rootObject()->findChild<QObject *>("confirmPackageRemoval");
    CHECK(remove && remove->isEnabled() && QMetaObject::invokeMethod(remove, "clicked"));
    CHECK(dialog && dialog->property("visible").toBool() && dialog->property("packageId") == id);
    CHECK(QMetaObject::invokeMethod(dialog, "accept"));
    CHECK(waitFor([&] { return !hub.busy() && !installed() && !hub.packages().isEmpty(); }));
    CHECK(client.safeMode() && hub.message() == platformError(flint::Error::ok));
    CHECK(waitFor(cardsReady));
    CHECK(PlatformClientTestAccess::reboot(client, false));
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    CHECK(waitFor(cardsReady));
    CHECK(
        !client.safeMode() && !installed() && !visibleItem(gallery.rootObject(), "safeModeNotice"));
    gallery.close();
    gallery.setSource(QUrl());
    QCoreApplication::removeTranslator(&localization);
    return 0;
}
static int safeServices() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    WatchTimeZone zone(&client);
    IgniteHub hub(&client);
    BackgroundServices services(&client);
    Localization localization;
    client.startScenarioSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    const auto id = QStringLiteral("demo.thermometer-service");
    hub.install(QUrl::fromLocalFile(QStringLiteral(FLINT_THERMOMETER_PACKAGE)));
    CHECK(waitFor([&] { return !hub.busy() && hub.progress() == 1; }));
    CHECK(PlatformClientTestAccess::reboot(client, true));
    CHECK(waitFor([&] { return client.safeMode() && !hub.packages().isEmpty(); }));
    QQuickView panel;
    auto *context = panel.engine()->rootContext();
    context->setContextProperty("client", &client);
    context->setContextProperty("hub", &hub);
    context->setContextProperty("backgroundServices", &services);
    context->setContextProperty("localization", &localization);
    panel.setInitialProperties({{"panelActive", true}});
    panel.setSource(QUrl("qrc:/qt/qml/Flint/Flare/BackgroundServicesPanel.qml"));
    CHECK(panel.status() == QQuickView::Ready);
    panel.show();
    CHECK(QTest::qWaitForWindowExposed(&panel));
    const auto enabled = [&](const QString &action, bool expected) {
        auto *control = visibleItem(panel.rootObject(), "service" + action + "-" + id);
        return control && control->isEnabled() == expected;
    };
    CHECK(waitFor([&] { return !services.busy() && enabled("Execution", true); }));
    const auto grant = [&](const QString &permission, const QString &key) {
        services.grant(id, permission, true);
        return waitFor([&] {
            return !services.busy() && services.services().size() == 1 &&
                services.services().first().toMap().value(key).toBool();
        });
    };
    CHECK(grant("app.background.execute", "executeGranted"));
    CHECK(grant("app.background.autostart", "autostartGranted"));
    CHECK(enabled("AutostartPermission", true));
    for (const auto *action : {"Start", "Stop", "Pause", "Execution", "Autostart"})
        CHECK(enabled(action, false));
    const auto requests = client.diagnostics().value("requests");
    for (int action = 0; action <= 6; ++action)
        services.control(action, id, "worker");
    CHECK(client.diagnostics().value("requests") == requests);
    panel.rootObject()->setProperty("panelActive", false);
    CHECK(PlatformClientTestAccess::switchSimulator(client));
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    CHECK(client.connected() && !client.safeMode());
    return 0;
}
static int clockRoles() {
    PlatformClient client;
    client.setAutoSyncTime(false);
    IgniteHub hub(&client);
    client.startSimulator();
    CHECK(waitFor([&] { return client.packageBudgetKnown() && !hub.packages().isEmpty(); }));
    // Match the complete Spark factory, including metadata for non-launchable screens.
    QSet<QString> expectedPackages = {"system.alarms", "system.boot", "system.calendar",
        "system.clock", "system.launcher", "system.locale", "system.locale-ru", "system.operations",
        "system.services", "system.settings", "system.status", "system.theme", "system.timer",
        "system.watchfaces"};
    QSet<QString> internal = {"system.boot/main", "system.operations/main", "system.status/main",
        "system.status/pairing", "system.status/quick", "system.status/alarm",
        "system.status/tools", "system.status/brightness", "system.status/light",
        "system.status/lock", "system.status/manual_time", "system.calendar/day",
        "system.calendar/edit", "system.calendar/keys",
        "system.launcher/details", "system.launcher/removable", "system.launcher/remove-confirm",
        "system.launcher/remove-result"};
    const auto before = client.diagnostics().value("requests");
    for (const auto &entry : hub.packages()) {
        const auto package = entry.toMap();
        const auto packageId = package.value("id").toString();
        CHECK(package.value("factory").toBool() && expectedPackages.remove(packageId));
        if (packageId == "system.status")
            CHECK(package.value("version").toInt() == 11);
        if (packageId == "system.calendar")
            CHECK(package.value("version").toInt() == 4);
        const auto rows = package.value("components").toList();
        CHECK(!rows.isEmpty());
        for (const auto &item : rows) {
            const auto row = item.toMap();
            const auto component = row.value("id").toString();
            const bool hidden = internal.remove(packageId + "/" + component);
            CHECK(row.value("canOpen").toBool() == !hidden);
            if (hidden)
                hub.openComponent(packageId, component);
        }
    }
    CHECK(expectedPackages.isEmpty() && internal.isEmpty());
    CHECK(!hub.busy() && client.diagnostics().value("requests") == before);
    const auto id = QStringLiteral("test.clock-roles");
    hub.install(QUrl::fromLocalFile(QStringLiteral(FLINT_CLOCK_PACKAGE)));
    QVariantList components;
    CHECK(waitFor([&] {
        for (const auto &entry : hub.packages()) {
            const auto package = entry.toMap();
            if (package.value("id") == id)
                components = package.value("components").toList();
        }
        return !hub.busy() && components.size() == 3;
    }));
    for (const auto &entry : components) {
        const auto row = entry.toMap();
        CHECK(row.value("canOpen").toBool());
        CHECK(row.value("canSetClock").toBool() == (row.value("id") == "clock"));
    }
    Studio studio;
    Localization localization;
    QQuickView gallery;
    auto *context = gallery.engine()->rootContext();
    context->setContextProperty("client", &client);
    context->setContextProperty("hub", &hub);
    context->setContextProperty("studio", &studio);
    context->setContextProperty("localization", &localization);
    gallery.setResizeMode(QQuickView::SizeRootObjectToView);
    gallery.resize(1024, 768);
    gallery.setSource(QUrl("qrc:/qt/qml/Flint/Flare/FaceGalleryPage.qml"));
    CHECK(gallery.status() == QQuickView::Ready);
    gallery.show();
    CHECK(QTest::qWaitForWindowExposed(&gallery));
    const auto button = [&](const QString &name) {
        return visibleItem(gallery.rootObject(), "setClock-" + id + "/" + name);
    };
    // The gallery loads the whole package card asynchronously.
    CHECK(waitFor([&] { return button("clock") && button("clock")->isEnabled(); }));
    CHECK(!button("app") && !button("preview"));
    const auto open = [&](const QString &target) {
        return visibleItem(gallery.rootObject(), "openComponent-" + target);
    };
    CHECK(waitFor([&] {
        return open("system.calendar/main") && open("system.launcher/main") &&
            open("system.alarms/main") && open("system.timer/main") &&
            visibleItem(gallery.rootObject(), "packageCard-system.status");
    }));
    CHECK(!open("system.calendar/day") && !open("system.calendar/edit") &&
        !open("system.calendar/keys") && !open("system.status/pairing") &&
        !open("system.status/tools") && !open("system.status/brightness") &&
        !open("system.status/light") && !open("system.status/lock") &&
        !open("system.status/manual_time"));
    const auto requests = client.diagnostics().value("requests");
    for (const auto &name : {"app", "preview", "missing"})
        hub.setRole(1, id, name);
    CHECK(!hub.busy() && client.diagnostics().value("requests") == requests);
    const auto &runtime = client.simulator()->runtime();
    hub.openComponent(id, "preview");
    CHECK(waitFor([&] {
        return !hub.busy() && runtime.manifest().id == id.toStdString() &&
            runtime.component().id == "preview";
    }));
    CHECK(waitFor([&] { return button("clock") && button("clock")->isEnabled(); }));
    auto *clock = button("clock");
    CHECK(clock && QMetaObject::invokeMethod(clock, "clicked"));
    // A successful role update refreshes the catalog and schedules new cards.
    CHECK(waitFor([&] {
        return !hub.busy() && runtime.component().id == "clock" &&
            gallery.incubationController()->incubatingObjectCount() == 0;
    }));
    return 0;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("Flint Tests");
    app.setApplicationName("Preview Input");
    QTemporaryDir preferences;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    const auto arguments = app.arguments();
    const int option = arguments.indexOf("--suite");
    const bool all = option < 0;
    const QString suite = arguments.value(option + 1);
    if (all || suite == "diagnostics")
        CHECK(deviceSnapshot() == 0);
    if (all || suite == "metrics") {
        CHECK(frameMetrics() == 0);
        CHECK(metricsPanel() == 0);
    }
    if (all || suite == "navigation") {
        CHECK(gestures() == 0);
        CHECK(settingsNavigation() == 0);
    }
    if (all || suite == "world_clock")
        CHECK(worldClock() == 0);
    if (all || suite == "device_info")
        CHECK(deviceInfo() == 0);
    if (all || suite == "notes")
        CHECK(notes() == 0);
    if (all || suite == "hub") {
        CHECK(safeServices() == 0);
        CHECK(clockRoles() == 0);
    }
    if (!all && suite != "application_api") {
        CHECK(suite == "diagnostics" || suite == "metrics" || suite == "navigation" ||
            suite == "world_clock" || suite == "device_info" || suite == "notes" || suite == "hub");
        return 0;
    }
    {
        PlatformClient remote;
        Preview preview(&remote);
        PlatformClientTestAccess::markRemote(remote);
        CHECK(!preview.sendTouch("down", 140, 120));
        CHECK(!preview.sendTouch("move", 40, 120));
        CHECK(!preview.sendTouch("up", 40, 120));
        CHECK(remote.diagnostics().value("requests").toULongLong() == 0);
    }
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
    CHECK(!preview.sendTouch("down", 100, 100));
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
    // Drive the actual decode path via the isolated simulator request queue.
    {
        PlatformClient remote;
        Preview preview(&remote);
        remote.setAutoSyncTime(false);
        remote.startSimulator();
        CHECK(waitFor([&] { return remote.packageBudgetKnown(); }));
        const auto receive = [&](const flint::Bytes &data) {
            PreviewTestAccess::refreshRemote(preview);
            return reportApp(remote, "", "") &&
                PlatformClientTestAccess::reply(
                    remote, flint::Method::scene, flint::Error::ok, data);
        };
        CHECK(receive(frame));
        CHECK(reportApp(remote, "", ""));
        CHECK(preview.frameMetrics().value("decoded").toBool());
        CHECK(!preview.frameMetrics().contains("changedPercent"));
        CHECK(receive(frame));
        CHECK(reportApp(remote, "", ""));
        CHECK(preview.frameMetrics().value("changedPercent") == 0.0);
        CHECK(receive({0}));
        CHECK(reportApp(remote, "", ""));
        CHECK(preview.frameMetrics().isEmpty());
        CHECK(receive(frame));
        preview.setActive(false);
        preview.setActive(true);
        CHECK(reportApp(remote, "", ""));
        CHECK(preview.frameMetrics().isEmpty());
        CHECK(receive(frame));
        CHECK(reportApp(remote, "", ""));
        CHECK(!preview.frameMetrics().contains("changedPercent"));
        CHECK(receive(frame));
        CHECK(PlatformClientTestAccess::reply(remote, flint::Method::info, flint::Error::io_error));
        CHECK(preview.frameMetrics().isEmpty());
    }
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
