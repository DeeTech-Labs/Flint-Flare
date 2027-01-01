#pragma once
#include "device/BleTransport.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVirtualObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QUuid>
#include <source_location>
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

template <typename Predicate>
void until(Predicate done, int timeout = 2500,
    const std::source_location location = std::source_location::current()) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!done()) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
        if (elapsed.elapsed() >= timeout)
            throw std::runtime_error(QString("Timed out at %1:%2")
                    .arg(location.file_name())
                    .arg(location.line())
                    .toStdString());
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

const QBluetoothAddress address("01:23:45:67:89:AB");
const QVariant peerPath = QVariant::fromValue(QDBusObjectPath(peer));

void deviceState(Bluez &bluez, bool paired, QVariantMap overrides = {}) {
    const auto query = bluez.take("GetAll");
    CHECK(query.interface() == "org.freedesktop.DBus.Properties" && query.path() == peer);
    CHECK(query.arguments() == QVariantList{device});
    auto properties = bluez.properties;
    properties["Paired"] = paired;
    properties.insert(overrides);
    CHECK(bluez.bus.send(query.createReply(QVariant::fromValue(properties))));
}

QDBusMessage registration(Bluez &bluez) {
    deviceState(bluez, false);
    const auto call = bluez.take("RegisterAgent");
    CHECK(call.interface() == "org.bluez.AgentManager1" && call.path() == "/org/bluez");
    CHECK(call.arguments().size() == 2 && call.arguments().last() == "DisplayYesNo");
    CHECK(!call.arguments().first().value<QDBusObjectPath>().path().isEmpty());
    return call;
}

QDBusMessage pair(Bluez &bluez, const QDBusMessage &agent) {
    bluez.reply(agent);
    const auto call = bluez.take("Pair");
    CHECK(call.service() == agent.service() && call.path() == peer && call.interface() == device);
    return call;
}

void unregistered(Bluez &bluez, const QDBusMessage &agent) {
    const auto call = bluez.take("UnregisterAgent");
    CHECK(
        call.service() == agent.service() && call.arguments().first() == agent.arguments().first());
    bluez.reply(call);
}

QDBusPendingReply<> ask(const QDBusConnection &sender, const QDBusMessage &agent,
    const QString &method, const QVariantList &args = {}) {
    auto message = QDBusMessage::createMethodCall(agent.service(),
        agent.arguments().first().value<QDBusObjectPath>().path(), "org.bluez.Agent1", method);
    message.setArguments(args);
    return sender.asyncCall(message, 5000);
}

void checkAnswer(QDBusPendingReply<> result, bool success) {
    until([&] { return result.isFinished(); });
    if (success)
        CHECK(!result.isError());
    else
        CHECK(result.error().name() == "org.bluez.Error.Rejected");
}

const QString gattService = "org.bluez.GattService1";
const QString gattChar = "org.bluez.GattCharacteristic1";
const QString gattDesc = "org.bluez.GattDescriptor1";
const QDBusObjectPath servicePath(peer + "/service0001");
const QDBusObjectPath rxPath(servicePath.path() + "/char0002");
const QDBusObjectPath txPath(servicePath.path() + "/char0004");
const QDBusObjectPath cccdPath(txPath.path() + "/desc0006");

Objects attributes(const Bluez &bluez) {
    auto objects = bluez.objects;
    auto &state = objects[QDBusObjectPath(peer)][device];
    state["Paired"] = true;
    state["Connected"] = true;
    state["ServicesResolved"] = true;
    objects[servicePath][gattService] = {{"UUID", uuid}, {"Device", peerPath}, {"Primary", true}};
    objects[rxPath][gattChar] = {{"UUID", "e7f10002-7a1e-4b5c-9d2f-46544c494e54"},
        {"Service", QVariant::fromValue(servicePath)}, {"Flags", QStringList{"write"}}};
    objects[txPath][gattChar] = {{"UUID", "e7f10003-7a1e-4b5c-9d2f-46544c494e54"},
        {"Service", QVariant::fromValue(servicePath)}, {"Flags", QStringList{"indicate"}}};
    objects[cccdPath][gattDesc] = {{"UUID", "00002902-0000-1000-8000-00805f9b34fb"},
        {"Characteristic", QVariant::fromValue(txPath)}};
    return objects;
}

QDBusMessage gattCall(
    Bluez &bluez, const QString &member, const QString &path, const QString &sender = {}) {
    const auto call = bluez.take(member);
    CHECK(call.path() == path && (sender.isEmpty() || call.service() == sender));
    CHECK(call.interface() == (path == peer ? device : path == "/" ? manager : gattChar));
    return call;
}

QDBusMessage subscribe(Bluez &bluez, const QString &sender = {}) {
    const auto list = gattCall(bluez, "GetManagedObjects", "/", sender);
    CHECK(bluez.bus.send(list.createReply(QVariant::fromValue(attributes(bluez)))));
    return gattCall(bluez, "StartNotify", txPath.path(), list.service());
}

QByteArray isolatedBusAddress() {
    const auto address =
        "unix:abstract=flare-test-" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    // Never fall back to the host's Bluetooth service, even when run outside CTest.
    if (!qputenv("DBUS_SYSTEM_BUS_ADDRESS", address) ||
        !qputenv("DBUS_SESSION_BUS_ADDRESS", address))
        return {};
    return address;
}

bool startDaemon(QProcess &daemon, const char *program, const QByteArray &address) {
    daemon.start(QString::fromLocal8Bit(program),
        {"--session", "--nofork", "--print-address=1",
            "--address=" + QString::fromLatin1(address)});
    return daemon.waitForReadyRead(3000) && daemon.readLine().startsWith(address);
}
} // namespace
