#include "device/BleTransport.h"
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusServiceWatcher>
#include <QDBusVirtualObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QUuid>
#include <stdexcept>

namespace {
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition))                                                                          \
            throw std::runtime_error(                                                              \
                QString("line %1: %2").arg(__LINE__).arg(#condition).toStdString());               \
    } while (false)

using Interfaces = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Interfaces>;
const QString adapter = "/org/bluez/hci1";
const QString peer = adapter + "/dev_01_23_45_67_89_AB";
const QString device = "org.bluez.Device1";
const QString manager = "org.freedesktop.DBus.ObjectManager";
const QString adapterInterface = "org.bluez.Adapter1";
const QString uuid = "e7f10001-7a1e-4b5c-9d2f-46544c494e54";

template <typename Predicate> void until(Predicate done, int timeout = 2500) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!done()) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
        CHECK(elapsed.elapsed() < timeout);
    }
}

void heartbeat() {
    bool fired = false;
    QTimer::singleShot(40, [&] { fired = true; });
    until([&] { return fired; });
}

// Deliberately withhold replies until the test chooses an order. The service and
// every client have distinct bus connections, even though they share one event loop.
class Bluez final : public QDBusVirtualObject {
public:
    QDBusConnection bus = QDBusConnection::sessionBus();
    QList<QDBusMessage> pending;
    QVariantMap properties{{"Adapter", QVariant::fromValue(QDBusObjectPath(adapter))},
        {"Alias", "FlinT Spark"}, {"Address", "01:23:45:67:89:AB"}};
    Objects objects{
        {QDBusObjectPath(adapter),
            {{adapterInterface,
                {{"Address", "10:20:30:40:50:60"}, {"Powered", true}, {"Discovering", true}}}}},
        {QDBusObjectPath(peer), {{device, properties}}}};

    Bluez() {
        qDBusRegisterMetaType<Interfaces>();
        qDBusRegisterMetaType<Objects>();
        CHECK(bus.isConnected());
        CHECK(bus.registerVirtualObject("/", this, QDBusConnection::SubPath));
        CHECK(bus.registerService("org.bluez"));
    }
    QString introspect(const QString &) const override {
        return {};
    }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &) override {
        message.setDelayedReply(true);
        pending.append(message);
        return true;
    }
    QDBusMessage take(const QString &member) {
        until([this] { return !pending.isEmpty(); });
        const auto result = pending.takeFirst();
        if (result.member() != member)
            qWarning() << "Expected" << member << "got" << result.member();
        CHECK(result.member() == member);
        return result;
    }
    void reply(const QDBusMessage &call) {
        CHECK(bus.send(call.member() == "GetManagedObjects"
                ? call.createReply(QVariant::fromValue(objects))
                : call.createReply()));
    }
    void reject(const QDBusMessage &call) {
        CHECK(bus.send(call.createErrorReply("org.bluez.Error.InProgress", "Busy")));
    }
    QDBusMessage filter() {
        const auto list = take("GetManagedObjects");
        CHECK(list.path() == "/" && list.interface() == manager);
        reply(list);
        const auto filter = take("SetDiscoveryFilter");
        CHECK(filter.path() == adapter && filter.service() == list.service());
        CHECK(qdbus_cast<QVariantMap>(filter.arguments().value(0)).value("Transport") == "le");
        return filter;
    }
    QDBusMessage start() {
        const auto request = filter();
        reply(request);
        const auto result = take("StartDiscovery");
        CHECK(result.service() == request.service() && result.path() == adapter);
        CHECK(result.interface() == adapterInterface);
        return result;
    }
    QDBusMessage stop(const QDBusMessage &started) {
        const auto result = take("StopDiscovery");
        CHECK(result.service() == started.service() && result.path() == started.path());
        return result;
    }
    void changed(const QString &path, const QString &interface, const QVariantMap &updates) {
        auto signal = QDBusMessage::createSignal(
            path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
        signal << interface << updates << QStringList{};
        CHECK(bus.send(signal));
    }
};

void cancellation(Bluez &bluez) {
    BleTransport transport;
    int errors = 0;
    QObject::connect(&transport, &BleTransport::scanError, &transport, [&] { ++errors; });
    transport.scan();
    transport.scan();
    const auto list = bluez.take("GetManagedObjects");
    heartbeat();
    transport.close();
    CHECK(!transport.scanning());
    transport.scan();
    const auto filter = bluez.filter();
    bluez.reply(list);
    heartbeat();
    CHECK(bluez.pending.isEmpty());
    transport.close();
    bluez.reply(filter);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && errors == 0);

    transport.scan();
    const auto old = bluez.start();
    transport.close();
    transport.close();
    transport.scan();
    const auto fresh = bluez.start();
    CHECK(old.service() != fresh.service());
    bluez.reply(fresh);
    until([&] { return transport.devices().size() == 1; });
    bluez.reply(old);
    const auto lateStop = bluez.stop(old);
    CHECK(transport.scanning() && transport.devices().size() == 1);
    transport.close();
    const auto stop = bluez.stop(fresh);
    transport.scan();
    const auto third = bluez.start();
    bluez.reply(third);
    bluez.reply(lateStop);
    bluez.reject(stop);
    until([&] { return transport.devices().size() == 1; });
    CHECK(transport.scanning() && errors == 0);
    transport.close();
    bluez.reply(bluez.stop(third));
    heartbeat();
    CHECK(bluez.pending.isEmpty());
}

void errorsAndLifetime(Bluez &bluez) {
    BluezDiscoverySession session;
    int failures = 0;
    QObject::connect(&session, &BluezDiscoverySession::failed, &session, [&] { ++failures; });
    session.start();
    bluez.reject(bluez.filter());
    until([&] { return failures == 1; });
    CHECK(!session.scanning());
    session.start();
    bluez.reject(bluez.start());
    until([&] { return failures == 2; });
    session.stop();
    heartbeat();
    CHECK(bluez.pending.isEmpty()); // The foreign Discovering=true session remains untouched.

    QDBusMessage pending;
    {
        BluezDiscoverySession retiring;
        retiring.start();
        pending = bluez.start();
    }
    bluez.reply(pending);
    bluez.reply(bluez.stop(pending));

    session.start();
    const auto timeout = bluez.start();
    bool dropped = false;
    QDBusServiceWatcher watcher(
        timeout.service(), bluez.bus, QDBusServiceWatcher::WatchForUnregistration);
    QObject::connect(
        &watcher, &QDBusServiceWatcher::serviceUnregistered, &watcher, [&] { dropped = true; });
    until([&] { return failures == 3 && dropped; }, 6000);
    bluez.reply(timeout);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && !session.scanning());
}

void devicesAndDisconnect(Bluez &bluez) {
    BluezDiscoverySession session;
    QList<QBluetoothDeviceInfo> devices;
    QObject::connect(&session, &BluezDiscoverySession::discovered, &session,
        [&](const auto &info) { devices.append(info); });
    session.start();
    const auto start = bluez.start();
    bluez.reply(start);
    until([&] { return !devices.isEmpty(); });
    CHECK(BleTransport::isCandidate(devices.first()));
    const auto address = devices.first().address();
    auto foreign = bluez.properties;
    foreign["Adapter"] = QVariant::fromValue(QDBusObjectPath("/org/bluez/hci2"));
    auto ignored = QDBusMessage::createSignal("/", manager, "InterfacesAdded");
    ignored << QVariant::fromValue(QDBusObjectPath("/org/bluez/hci2/dev_01_23_45_67_89_AB"))
            << QVariant::fromValue(Interfaces{{device, foreign}});
    CHECK(bluez.bus.send(ignored));
    bluez.changed(peer, device, {{"Alias", "Renamed"}, {"UUIDs", QStringList{uuid}}});
    until([&] { return devices.size() == 2; });
    CHECK(devices.last().name() == "Renamed" && BleTransport::isCandidate(devices.last()));
    auto removed = QDBusMessage::createSignal("/", manager, "InterfacesRemoved");
    removed << QVariant::fromValue(QDBusObjectPath(peer)) << QStringList{device};
    CHECK(bluez.bus.send(removed));
    bluez.changed(peer, device, {{"Alias", "Stale"}});
    auto added = QDBusMessage::createSignal("/", manager, "InterfacesAdded");
    added << QVariant::fromValue(QDBusObjectPath(peer))
          << QVariant::fromValue(Interfaces{{device, bluez.properties}});
    CHECK(bluez.bus.send(added));
    until([&] { return devices.size() >= 3; });
    CHECK(devices.size() == 3 && devices.last().name() == "FlinT Spark");
    bluez.changed(adapter, adapterInterface, {{"Powered", false}});
    const auto stop = bluez.stop(start);
    CHECK(!session.scanning());
    session.disconnectPeer({});
    session.disconnectPeer(address);
    const auto disconnect = bluez.take("Disconnect");
    CHECK(disconnect.path() == peer && disconnect.interface() == device);
    heartbeat();
    bluez.reply(disconnect);
    bluez.reply(stop);
    heartbeat();
    CHECK(bluez.pending.isEmpty());
}

void ownershipAndDeadline(Bluez &bluez) {
    BluezDiscoverySession session;
    int failures = 0, finished = 0, devices = 0;
    QObject::connect(&session, &BluezDiscoverySession::failed, &session, [&] { ++failures; });
    QObject::connect(&session, &BluezDiscoverySession::finished, &session, [&] { ++finished; });
    QObject::connect(&session, &BluezDiscoverySession::discovered, &session, [&] { ++devices; });

    // Cancelling before the next event loop turn should need no D-Bus calls.
    for (int i = 0; i < 20; ++i) {
        session.start();
        session.stop();
    }
    heartbeat();
    CHECK(bluez.pending.isEmpty());
    session.start();
    auto list = bluez.take("GetManagedObjects");
    CHECK(bluez.bus.send(list.createReply(QVariant::fromValue(Objects{}))));
    until([&] { return failures == 1; });
    CHECK(!session.scanning());
    session.start();
    auto start = bluez.start();
    bluez.reply(start);
    until([&] { return devices == 1; });
    CHECK(bluez.bus.unregisterService("org.bluez"));
    const auto stop = bluez.stop(start);
    CHECK(failures == 2 && finished == 0 && !session.scanning());
    CHECK(bluez.bus.registerService("org.bluez"));
    bool dropped = false;
    QDBusServiceWatcher watcher(
        stop.service(), bluez.bus, QDBusServiceWatcher::WatchForUnregistration);
    QObject::connect(
        &watcher, &QDBusServiceWatcher::serviceUnregistered, &watcher, [&] { dropped = true; });

    // Withhold the previous Stop reply while the next scan runs to its normal deadline.
    session.start();
    start = bluez.start();
    bluez.reply(start);
    until([&] { return devices == 2; });
    until([&] { return dropped; }, 6000);
    CHECK(session.scanning() && finished == 0);
    bluez.reply(stop);
    until([&] { return finished == 1; }, 14000);
    CHECK(!session.scanning() && failures == 2);
    bluez.reply(bluez.stop(start));
    heartbeat();
    CHECK(bluez.pending.isEmpty());
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const auto address =
        "unix:abstract=flare-test-" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    // Never fall back to the host's Bluetooth service, even when run outside CTest.
    if (!qputenv("DBUS_SYSTEM_BUS_ADDRESS", address) ||
        !qputenv("DBUS_SESSION_BUS_ADDRESS", address))
        return 2;
    QCoreApplication app(argc, argv);
    QProcess daemon;
    daemon.start(QString::fromLocal8Bit(argv[1]),
        {"--session", "--nofork", "--print-address=1",
            "--address=" + QString::fromLatin1(address)});
    if (!daemon.waitForReadyRead(3000) || !daemon.readLine().startsWith(address))
        return 2;
    int result = 0;
    try {
        Bluez bluez;
        cancellation(bluez);
        errorsAndLifetime(bluez);
        devicesAndDisconnect(bluez);
        ownershipAndDeadline(bluez);
    } catch (const std::exception &error) {
        qCritical() << error.what();
        result = 1;
    }
    daemon.terminate();
    daemon.waitForFinished(3000);
    return result;
}
