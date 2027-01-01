#include "BluezTestBus.h"
#include "localization/Localization.h"
#include "platform_app/BackgroundServices.h"
#include "platform_app/CompanionService.h"
#include "platform_app/IgniteHub.h"
#include "platform_app/PlatformClient.h"
#include "platform_app/Preview.h"
#include "platform_app/Sensors.h"
#include "platform_app/Studio.h"
#include "services/BackgroundAgent.h"
#include <QApplication>
#include <QDir>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <fcntl.h>
#include <unistd.h>

struct PlatformClientTestAccess {
    static void setEnumerator(PlatformClient &client, std::function<QVariantList()> enumerate) {
        client.listPorts_ = std::move(enumerate);
    }
};

namespace {
// Hold the first port list until the connection page accepts a scan click.
// Never enumerate physical devices, even with the normal (online) UI enabled.
struct Ports {
    std::atomic_int calls{};
    QSemaphore ready;
    std::atomic_bool replaced{};
    std::atomic_bool missing{};
    std::atomic_bool delay{};
};

// Use the production QML module, real controllers and hit testing.
class Window {
    Localization localization;
    BackgroundAgent backgroundAgent;

public:
    PlatformClient client;

private:
    IgniteHub hub{&client};
    Preview preview{&client};
    CompanionService companion{&client};
    Studio studio;
    Sensors sensors{&client};
    BackgroundServices backgroundServices{&client};
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    const bool animated;
    QTimer pulse;
    QElapsedTimer gap;
    qint64 longestGap = 0;
    QQuickItem *find(QQuickItem *item, const QString &name) const {
        if (item->objectName() == name && item->isVisible())
            return item;
        for (auto *child : item->childItems())
            if (auto *found = find(child, name))
                return found;
        return nullptr;
    }

public:
    Window(bool animations, const QString &port, const std::shared_ptr<Ports> &ports)
        : animated(animations) {
        auto *gui = QThread::currentThread();
        PlatformClientTestAccess::setEnumerator(client, [ports, port, gui] {
            if (QThread::currentThread() == gui)
                return QVariantList{};
            if ((++ports->calls == 1 || ports->delay.exchange(false)) &&
                !ports->ready.tryAcquire(1, 10000))
                return QVariantList{};
            if (ports->missing)
                return QVariantList{};
            return QVariantList{QVariantMap{{"path", port}, {"label", "Flare PTY"},
                {"serial", ports->replaced ? "B" : "A"}, {"vendor", 42}, {"product", 10}}};
        });
        client.setAutoSyncTime(false);
        localization.setLanguage("en");
        engine.addImageProvider("ignite", new PreviewProvider(&preview));
        auto *context = engine.rootContext();
        context->setContextProperty("client", &client);
        context->setContextProperty("localization", &localization);
        context->setContextProperty("backgroundAgent", &backgroundAgent);
        context->setContextProperty("hub", &hub);
        context->setContextProperty("preview", &preview);
        context->setContextProperty("companion", &companion);
        context->setContextProperty("studio", &studio);
        context->setContextProperty("sensors", &sensors);
        context->setContextProperty("backgroundServices", &backgroundServices);
        QSettings().setValue("appearance/animations", animated);
        QElapsedTimer startup;
        startup.start();
        engine.loadFromModule("Flint.Flare", "Main");
        const auto loaded = startup.elapsed();
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        CHECK(window && QTest::qWaitForWindowExposed(window));
        auto *theme = engine.singletonInstance<QObject *>(qmlTypeId("Flint.Flare", 1, 0, "Theme"));
        CHECK(theme && theme->property("animations").toBool() == animated);
        qInfo() << "Startup (ms) QML" << loaded << "exposed" << startup.elapsed() << "animations"
                << animated;
        CHECK(ports->calls == 0);
        QObject::connect(&pulse, &QTimer::timeout, &pulse,
            [this] { longestGap = std::max(longestGap, gap.restart()); });
        gap.start();
        pulse.start(16);
        // No warm-up or synthetic frame before the first real click.
        navigate("connectionButton", 6);
        until([&] { return ports->calls == 1; });
        CHECK(client.ports().isEmpty());
    }
    void checkPulse() {
        qInfo() << "Longest GUI timer gap (ms)" << longestGap;
        CHECK(longestGap > 0 && longestGap < 1500);
    }
    void navigate(const QString &button, int section) {
        auto *pages = item("pageStack");
        CHECK(pages);
        auto *view = pages->property("contentItem").value<QQuickItem *>();
        CHECK(view && view->property("highlightMoveDuration").isValid());
        CHECK((view->property("highlightMoveDuration").toInt() > 0) == animated);
        const auto from = view->property("contentX").toReal();
        const auto to = view->property("originX").toReal() + section * pages->width();
        QElapsedTimer elapsed;
        elapsed.start();
        int movingFrames = 0;
        qint64 firstFrame = -1, settled = -1;
        QObject context;
        QObject::connect(window, &QQuickWindow::frameSwapped, &context, [&] {
            const auto position = view->property("contentX").toReal();
            if (firstFrame < 0)
                firstFrame = elapsed.elapsed();
            if (qAbs(position - to) < 0.01)
                settled = elapsed.elapsed();
            else if (qAbs(position - from) > 0.01)
                ++movingFrames;
        });
        click(button);
        CHECK(window->property("section").toInt() == section);
        // currentIndex changes before the controls reach their hit targets.
        // Check a presented frame at the destination, including in reduced motion.
        until([&] { return settled >= 0; }, 1500);
        qInfo() << "Navigation" << section << "first frame (ms)" << firstFrame << "settled (ms)"
                << settled << "moving frames" << movingFrames;
        CHECK(settled < 1500);
        CHECK(animated ? movingFrames > 0 : movingFrames == 0);
    }
    void selectUsb() {
        auto *picker = item("usbPortPicker");
        until([&] { return picker && picker->isEnabled(); });
        if (picker->property("currentIndex").toInt() < 0) {
            picker->forceActiveFocus();
            QTest::keyClick(window, Qt::Key_Down);
        }
        CHECK(picker->property("currentIndex").toInt() == 0 && item("connectUsb")->isEnabled());
    }
    void resize(int width, int height) {
        window->resize(width, height);
        responsive();
        auto *pages = item("pageStack");
        CHECK(pages && pages->property("currentIndex").toInt() == 6);
        auto *page = pages->property("currentItem").value<QQuickItem *>();
        CHECK(page && qAbs(page->mapToItem(pages, QPointF()).x()) < 1);
    }
    QQuickItem *item(const QString &name) const {
        return find(window->contentItem(), name);
    }
    void click(const QString &name) {
        auto *button = item(name);
        if (!button || !button->isEnabled())
            qWarning() << "Unavailable button" << name;
        CHECK(button && button->isEnabled());
        const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
        CHECK(window->geometry().size().isValid() && window->contentItem()->contains(point));
        QSignalSpy clicked(button, SIGNAL(clicked()));
        QElapsedTimer elapsed;
        elapsed.start();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        const auto duration = elapsed.elapsed();
        qInfo() << "UI click" << name << duration << "ms, deliveries" << clicked.count();
        CHECK(clicked.count() == 1);
        CHECK(duration < 1500);
    }
    void responsive() {
        // Leave BlueZ's reply withheld while measuring the GUI timer and a
        // real frame. Never enter a nested event loop from a production slot.
        int ticks = 0, frames = 0;
        QObject context;
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, &context, [&] {
            ++ticks;
            window->update();
        });
        QObject::connect(window, &QQuickWindow::frameSwapped, &context, [&] { ++frames; });
        timer.start(16);
        QElapsedTimer elapsed;
        elapsed.start();
        until([&] { return ticks >= 4 && frames >= 1; }, 1500);
        if (elapsed.elapsed() > 500)
            qInfo() << "Delayed UI sample" << elapsed.elapsed() << "ms, frames" << frames;
        CHECK(window->isVisible());
    }
};

// Route the actual wire frames to Core. The only simulated hardware here is
// the USB pseudo-terminal, the pairing prompt and the private BlueZ service.
class Watch {
    QTemporaryDir storage;
    QElapsedTimer clock;
    std::unique_ptr<flint::Core> core;
    flint::Session usb{true, false, 1}, ble{true, false, 2};
    flint::FrameParser usbParser, bleParser;
    QFile port;
    bool pairingOpen = false;

public:
    std::string code = "123";
    int confirmations = 0;
    int rejections = 0;
    bool holdReject = false;
    flint::Bytes delayed;
    int hello = 0;
    int info = 0;
    Watch() {
        CHECK(storage.isValid());
        clock.start();
        const auto root = storage.path();
        CHECK(QDir().mkpath(root + "/packages") && QDir().mkpath(root + "/factory"));
        for (const auto &file : QDir(":/factory").entryList({"*.ignit"}, QDir::Files))
            CHECK(QFile::copy(":/factory/" + file, root + "/factory/" + file));
        flint::Platform platform;
        platform.build_id = "flare-ui-test";
        platform.capabilities |= flint::CapBle | flint::CapUsb;
        platform.monotonic = [this] { return uint64_t(clock.elapsed()); };
        platform.pairing = [this](std::string_view action) -> flint::Bytes {
            if (action == "open")
                pairingOpen = true;
            else if (action == "confirm=000123" && pairingOpen && code == "123") {
                pairingOpen = false;
                ++confirmations;
            } else if (action == "reject" && pairingOpen) {
                pairingOpen = false;
                ++rejections;
            } else if (action != "status")
                return {};
            const auto result = pairingOpen ? "open=1 code=" + code : std::string("open=0");
            return {result.begin(), result.end()};
        };
        core = std::make_unique<flint::Core>(
            (root + "/packages").toStdString(), (root + "/factory").toStdString(), platform);
        const auto status = core->begin();
        if (status != flint::Error::ok)
            qWarning() << "Core startup" << platformError(status);
        CHECK(status == flint::Error::ok);
    }

    void pumpUsb() {
        uint8_t data[8192];
        const auto count = ::read(port.handle(), data, sizeof(data));
        if (count <= 0)
            return;
        usbParser.feed({data, size_t(count)}, [this](flint::Frame frame) {
            const int previous = rejections;
            auto response = core->process(frame, usb);
            CHECK(response.has_value());
            const auto bytes = flint::encodeFrame(*response);
            if (holdReject && rejections != previous)
                delayed = bytes;
            else
                CHECK(::write(port.handle(), bytes.data(), bytes.size()) == ssize_t(bytes.size()));
        });
    }

    QString createPort() {
        const int master = posix_openpt(O_RDWR | O_NONBLOCK | O_NOCTTY);
        CHECK(master >= 0);
        CHECK(port.open(master, QIODevice::ReadWrite, QFileDevice::AutoCloseHandle));
        CHECK(grantpt(master) == 0 && unlockpt(master) == 0 && ptsname(master));
        return QString::fromLocal8Bit(ptsname(master));
    }
    void openUsb(Window &ui) {
        ui.selectUsb();
        ui.click("connectUsb");
        until([&] {
            pumpUsb();
            return ui.client.connected() && ui.client.packageBudgetKnown();
        });
        CHECK(ui.client.transport() == "USB" && ui.client.localTrustChannel());
        if (!delayed.empty()) {
            CHECK(
                ::write(port.handle(), delayed.data(), delayed.size()) == ssize_t(delayed.size()));
            delayed.clear();
            ui.responsive();
            CHECK(ui.client.connected());
        }
        ui.click("openPairingButton");
        until([&] {
            pumpUsb();
            return !ui.client.watchPairingCode().isEmpty();
        });
    }

    void exchange(Bluez &bluez, Window &ui, const QString &sender) {
        const int previous = hello;
        bleParser.reset();
        ble = {true, false, ble.id + 1};
        until(
            [&] {
                if (!bluez.pending.isEmpty()) {
                    const auto write = gattCall(bluez, "WriteValue", rxPath.path(), sender);
                    const auto chunk = write.arguments().first().toByteArray();
                    CHECK(!chunk.isEmpty() && chunk.size() <= 20);
                    CHECK(qdbus_cast<QVariantMap>(write.arguments().last()).value("type") ==
                        "request");
                    bleParser.feed(
                        {reinterpret_cast<const uint8_t *>(chunk.data()), size_t(chunk.size())},
                        [&](flint::Frame frame) {
                            if (frame.method == flint::Method::hello)
                                ++hello;
                            if (frame.method == flint::Method::info)
                                ++info;
                            auto response = core->process(frame, ble);
                            CHECK(response.has_value());
                            const auto bytes = flint::encodeFrame(*response);
                            const QByteArray wire(
                                reinterpret_cast<const char *>(bytes.data()), bytes.size());
                            for (qsizetype pos = 0; pos < wire.size(); pos += 20)
                                bluez.changed(
                                    txPath.path(), gattChar, {{"Value", wire.mid(pos, 20)}});
                        });
                    // Let the indication arrive before the final fragment acknowledgement.
                    bluez.reply(write);
                }
                return ui.client.connected() && ui.client.packageBudgetKnown();
            },
            6000);
        CHECK(hello == previous + 1 && info >= hello && ui.client.transport() == "BLE");
        CHECK(ui.client.info().value("build") == "flare-ui-test");
    }
};

void selectWatch(Window &ui, Bluez &bluez) {
    ui.click("scanBleButton");
    CHECK(ui.client.bleScanning());
    const auto scan = bluez.start();
    bluez.reply(scan);
    until([&] { return ui.item("connectBleButton")->isEnabled(); });
    CHECK(ui.item("bleSelector")->property("currentValue").toString() == address.toString());
    ui.click("connectBleButton");
    bluez.reply(bluez.stop(scan));
    CHECK(ui.client.connecting() && !ui.client.bleScanning());
    CHECK(!ui.item("connectBleButton")->isEnabled() && ui.item("disconnectButton")->isEnabled());
}

void scanTimeout(Window &ui, Bluez &bluez, Ports &ports) {
    QSignalSpy errors(&ui.client, &PlatformClient::failure);
    QSignalSpy lists(&ui.client, &PlatformClient::portsChanged);
    ui.click("scanBleButton");
    CHECK(ui.client.bleScanning());
    ui.client.refreshPorts();
    ui.responsive();
    CHECK(ports.calls == 1 && !ui.item("connectUsb")->isEnabled());
    ports.ready.release();
    const auto stale = bluez.take("GetManagedObjects");
    until([&] { return ui.item("usbPortPicker")->isEnabled(); });
    CHECK(!ui.item("connectUsb")->isEnabled());
    CHECK(ports.calls == 1 && ui.client.ports().size() == 1);
    // Exercise the actual method deadline. Navigation and frames must keep
    // working without a BlueZ response, including away from the connection page.
    QElapsedTimer elapsed;
    elapsed.start();
    ui.navigate("backButton", 0);
    ui.responsive();
    ui.navigate("connectionButton", 6);
    ui.responsive();
    CHECK(ui.client.bleScanning());
    while (ui.client.bleScanning()) {
        ui.responsive();
        CHECK(elapsed.elapsed() < 6500);
    }
    CHECK(errors.count() == 1 && ui.item("scanBleButton")->isEnabled());
    // Re-entering the page refreshes the ports without resetting an unchanged list.
    CHECK(ports.calls >= 2 && lists.count() == 1);
    bluez.reply(stale);
    ui.responsive();
    CHECK(bluez.pending.isEmpty() && ui.client.bleDevices().isEmpty());
}

void cancelAndReconnect(Window &ui, Bluez &bluez, Watch &watch, Ports &ports) {
    ui.click("scanBleButton");
    const auto first = bluez.start();
    // The cancel button must remain in the viewport during a live resize.
    ui.resize(1024, 768);
    ui.click("scanBleButton");
    CHECK(!ui.client.bleScanning());
    ui.resize(1320, 880);
    ui.click("scanBleButton");
    const auto scan = bluez.start();
    bluez.reply(first);
    bluez.reply(bluez.stop(first));
    CHECK(ui.client.bleScanning() && ui.client.bleDevices().isEmpty());
    bluez.reply(scan);
    until([&] { return ui.item("connectBleButton")->isEnabled(); });
    ui.click("connectBleButton");
    bluez.reply(bluez.stop(scan));
    const auto registrationCall = registration(bluez);
    ui.responsive();
    ui.click("disconnectButton");
    CHECK(!ui.client.connecting() && !ui.client.connected());
    ui.click("connectBleButton");
    deviceState(bluez, true);
    deviceState(bluez, true, {{"Connected", false}});
    const auto staleConnect = gattCall(bluez, "Connect", peer);
    bluez.reply(registrationCall);
    ui.responsive();
    ui.click("disconnectButton");
    const auto staleDisconnect = gattCall(bluez, "Disconnect", peer, staleConnect.service());

    ui.click("connectBleButton");
    deviceState(bluez, true);
    deviceState(bluez, true, {{"Connected", false}});
    auto fresh = gattCall(bluez, "Connect", peer);
    bluez.reply(staleConnect);
    bluez.reject(staleDisconnect);
    ui.responsive();
    CHECK(!ui.client.connected() && ui.client.connecting() && bluez.pending.isEmpty());
    bluez.reply(fresh);
    deviceState(bluez, true, {{"Connected", true}, {"ServicesResolved", false}});
    ui.responsive();
    bluez.changed(peer, device, {{"ServicesResolved", true}});
    const auto start = subscribe(bluez, fresh.service());
    ui.responsive();
    CHECK(!ui.client.connected() && ui.client.connecting());
    bluez.reply(start);
    until([&] { return !bluez.pending.isEmpty(); });
    ui.responsive();
    CHECK(ui.client.connecting());
    const auto oldWrite = gattCall(bluez, "WriteValue", rxPath.path(), fresh.service());
    ui.click("disconnectButton");
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), fresh.service()));
    bluez.reply(gattCall(bluez, "Disconnect", peer, fresh.service()));
    ui.click("connectBleButton");
    deviceState(bluez, true);
    deviceState(bluez, true, {{"Connected", false}});
    fresh = gattCall(bluez, "Connect", peer);
    bluez.reply(fresh);
    deviceState(bluez, true, {{"Connected", true}, {"ServicesResolved", true}});
    bluez.reply(subscribe(bluez, fresh.service()));
    until([&] { return !bluez.pending.isEmpty(); });
    bluez.reply(oldWrite);
    ui.responsive();
    CHECK(bluez.pending.size() == 1 && ui.client.connecting() && !ui.client.connected());
    watch.exchange(bluez, ui, fresh.service());
    ui.responsive();
    CHECK(ui.client.connected() && !ui.client.connecting());
    // Keep the live BLE session if the selected port was replaced or removed.
    ui.selectUsb();
    ports.replaced = true;
    ui.click("connectUsb");
    until([&] { return !ui.client.refreshingPorts(); });
    CHECK(ui.client.connected() && ui.client.transport() == "BLE");
    CHECK(ui.item("usbPortPicker")->property("currentIndex").toInt() == -1);
    ui.selectUsb();
    ports.missing = true;
    ui.click("connectUsb");
    until([&] { return !ui.client.refreshingPorts(); });
    CHECK(ui.client.connected() && ui.client.ports().isEmpty());
    ports.missing = false;
    ui.click("refreshUsbPorts");
    ui.selectUsb();
    // A late validation result must not undo an intervening disconnect.
    ports.delay = true;
    ui.click("connectUsb");
    until([&] { return !ports.delay; });
    ui.responsive();
    CHECK(ui.client.connected() && ui.client.refreshingPorts());
    // A catalog write can still be in flight when the user disconnects.
    ui.click("disconnectButton");
    ports.ready.release();
    until([&] { return !ui.client.refreshingPorts(); });
    CHECK(!ui.client.connected() && !ui.client.connecting() && !ui.client.localTrustChannel());
    until([&] { return !bluez.pending.isEmpty(); });
    if (bluez.pending.first().member() == "WriteValue")
        bluez.reply(gattCall(bluez, "WriteValue", rxPath.path(), fresh.service()));
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), fresh.service()));
    bluez.reply(gattCall(bluez, "Disconnect", peer, fresh.service()));
}

void rejectMismatch(Window &ui, Bluez &bluez, Watch &watch, bool delayed) {
    watch.code = "456";
    watch.holdReject = delayed;
    const int previous = watch.rejections;
    watch.openUsb(ui);
    selectWatch(ui, bluez);
    deviceState(bluez, false, {{"Connected", false}});
    const auto agent = bluez.take("RegisterAgent");
    const auto pending = pair(bluez, agent);
    const auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 123u});
    until([&] {
        watch.pumpUsb();
        return ui.item("rejectPairingButton") && ui.client.watchPairingCode() == "000456";
    });
    ui.responsive();
    CHECK(!ui.item("acceptPairingButton")->isEnabled());
    ui.click("rejectPairingButton");
    checkAnswer(challenge, false);
    unregistered(bluez, agent);
    bluez.reply(pending);
    CHECK(ui.client.localTrustChannel() && !ui.client.bleActive());
    until([&] {
        watch.pumpUsb();
        return watch.rejections == previous + 1;
    });
    if (delayed) {
        CHECK(!watch.delayed.empty());
        ui.click("disconnectButton");
    }
    until([&] {
        watch.pumpUsb();
        return ui.client.transport().isEmpty();
    });
    CHECK(!watch.confirmations && !ui.client.connecting() && ui.client.pairingCode().isEmpty());
    watch.code = "123";
}

void newPairing(Window &ui, Bluez &bluez, Watch &watch) {
    watch.openUsb(ui);
    ui.click("scanBleButton");
    const auto scan = bluez.start();
    ui.click("scanBleButton");
    bluez.reply(scan);
    bluez.reply(bluez.stop(scan));
    CHECK(ui.client.connected() && ui.client.localTrustChannel());
    selectWatch(ui, bluez);
    deviceState(bluez, false, {{"Connected", false}});
    const auto agent = bluez.take("RegisterAgent");
    const auto request = pair(bluez, agent);
    watch.code = "456";
    const auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 123u});
    until([&] {
        watch.pumpUsb();
        return ui.item("hostPairingCode") && ui.client.watchPairingCode() == "000456";
    });
    ui.responsive();
    CHECK(ui.item("hostPairingCode")->property("text").toString() == "000123");
    CHECK(!ui.item("acceptPairingButton")->isEnabled() && !challenge.isFinished());
    ui.client.confirmPairing(true);
    CHECK(!ui.client.pairingConfirming() && !watch.confirmations);
    watch.code = "123";
    until(
        [&] {
            watch.pumpUsb();
            return ui.item("acceptPairingButton")->isEnabled();
        },
        4000);
    CHECK(ui.item("usbPairingCode")->property("text").toString().contains("000123"));
    ui.click("acceptPairingButton");
    ui.responsive();
    CHECK(ui.client.pairingConfirming() && !challenge.isFinished() && !watch.confirmations);
    until([&] {
        watch.pumpUsb();
        return challenge.isFinished();
    });
    checkAnswer(challenge, true);
    CHECK(watch.confirmations == 1 && ui.client.pairingCode().isEmpty());
    bluez.reply(request);
    deviceState(bluez, true, {{"Connected", true}});
    unregistered(bluez, agent);
    deviceState(bluez, true, {{"Connected", true}, {"ServicesResolved", true}});
    bluez.reply(subscribe(bluez, agent.service()));
    watch.exchange(bluez, ui, agent.service());
    bluez.changed(peer, device, {{"Connected", false}});
    until([&] { return !ui.client.connected(); });
    CHECK(!ui.client.connecting() && ui.client.info().isEmpty());
    until([&] { return !bluez.pending.isEmpty(); });
    if (bluez.pending.first().member() == "WriteValue")
        bluez.reject(gattCall(bluez, "WriteValue", rxPath.path(), agent.service()));
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), agent.service()));
    ui.responsive();
    CHECK(ui.item("connectBleButton")->isEnabled());
}

void rejectWithoutUsb(Window &ui, Bluez &bluez) {
    CHECK(!ui.client.localTrustChannel());
    ui.click("connectBleButton");
    const auto agent = registration(bluez);
    const auto pending = pair(bluez, agent);
    const auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 321u});
    until([&] { return ui.item("rejectPairingButton"); });
    ui.responsive();
    CHECK(!ui.item("acceptPairingButton")->isEnabled());
    ui.click("rejectPairingButton");
    checkAnswer(challenge, false);
    unregistered(bluez, agent);
    bluez.reply(pending);
    ui.responsive();
    CHECK(ui.client.pairingCode().isEmpty() && !ui.client.bleActive() && !ui.client.connected());
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2 && !(argc == 3 && QByteArray(argv[2]) == "animated"))
        return 2;
    QTemporaryDir home;
    const auto bus = isolatedBusAddress();
    if (!home.isValid() || bus.isEmpty())
        return 2;
    for (const auto *key :
        {"HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
        if (!qputenv(key, home.path().toUtf8()))
            return 2;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QML_DISABLE_DISK_CACHE", "1");
    QQuickStyle::setStyle("Basic");
    QApplication app(argc, argv);
    app.setOrganizationName("Flare Tests");
    app.setApplicationName("BlueZ UI");
    QProcess daemon;
    if (!startDaemon(daemon, argv[1], bus))
        return 2;
    int result = 0;
    try {
        Bluez bluez;
        Watch watch;
        auto ports = std::make_shared<Ports>();
        Window ui(argc == 3, watch.createPort(), ports);
        scanTimeout(ui, bluez, *ports);
        cancelAndReconnect(ui, bluez, watch, *ports);
        ui.resize(1024, 768);
        rejectMismatch(ui, bluez, watch, false);
        rejectMismatch(ui, bluez, watch, true);
        newPairing(ui, bluez, watch);
        rejectWithoutUsb(ui, bluez);
        ui.checkPulse();
        CHECK(bluez.pending.isEmpty());
    } catch (const std::exception &error) {
        qCritical() << error.what();
        result = 1;
    }
    daemon.terminate();
    daemon.waitForFinished(3000);
    return result;
}
