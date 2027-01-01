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

void deviceDiscovery(Bluez &bluez) {
    BluezDiscoverySession session;
    QList<QBluetoothDeviceInfo> devices;
    QObject::connect(&session, &BluezDiscoverySession::discovered, &session,
        [&](const auto &info) { devices.append(info); });
    session.start();
    const auto start = bluez.start();
    bluez.reply(start);
    until([&] { return !devices.isEmpty(); });
    CHECK(BleTransport::isCandidate(devices.first()));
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

void numericComparison(Bluez &bluez) {
    BluezPairingAgent session(bluez.bus.baseService(), adapter, address);
    int done = 0, errors = 0;
    QObject::connect(&session, &BluezPairingAgent::paired, &session, [&] { ++done; });
    QObject::connect(&session, &BluezPairingAgent::failed, &session, [&] { ++errors; });
    session.start();
    const auto agent = registration(bluez);
    heartbeat();
    CHECK(bluez.pending.isEmpty());
    const auto request = pair(bluez, agent);
    const auto other =
        QVariant::fromValue(QDBusObjectPath("/org/bluez/hci2/dev_01_23_45_67_89_AB"));
    const auto foreign = QDBusConnection::systemBus();
    CHECK(foreign.baseService() != bluez.bus.baseService());
    checkAnswer(ask(foreign, agent, "RequestConfirmation", {peerPath, 123456u}), false);
    checkAnswer(ask(foreign, agent, "Cancel"), false);
    checkAnswer(ask(foreign, agent, "Release"), false);
    checkAnswer(ask(bluez.bus, agent, "RequestConfirmation", {other, 123456u}), false);
    checkAnswer(ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 1000000u}), false);
    checkAnswer(ask(bluez.bus, agent, "RequestAuthorization", {peerPath}), false);
    checkAnswer(ask(bluez.bus, agent, "AuthorizeService", {peerPath, uuid}), false);
    CHECK(session.confirmation().isEmpty());
    const auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 42u});
    until([&] { return session.confirmation() == "000042"; });
    checkAnswer(ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 0u}), false);
    heartbeat();
    CHECK(session.confirmation() == "000042" && !challenge.isFinished() && !done && !errors);
    session.confirm(true);
    checkAnswer(challenge, true);
    CHECK(session.confirmation().isEmpty());
    checkAnswer(ask(bluez.bus, agent, "AuthorizeService", {peerPath, uuid}), true);
    checkAnswer(ask(bluez.bus, agent, "AuthorizeService", {other, uuid}), false);
    checkAnswer(ask(bluez.bus, agent, "AuthorizeService", {peerPath, "unrelated"}), false);
    bluez.reply(request);
    deviceState(bluez, true);
    unregistered(bluez, agent);
    CHECK(done == 1 && errors == 0 && bluez.pending.isEmpty());
}

void pairingCancellation(Bluez &bluez) {
    BleTransport transport;
    int errors = 0;
    QObject::connect(&transport, &BleTransport::error, &transport, [&] { ++errors; });
    transport.scan();
    const auto scan = bluez.start();
    bluez.reply(scan);
    until([&] { return transport.devices().size() == 1; });
    transport.open(address.toString());
    CHECK(transport.active() && !transport.scanning());
    bluez.reply(bluez.stop(scan));
    const auto first = registration(bluez);
    bool dropped = false;
    QDBusServiceWatcher watcher(
        first.service(), bluez.bus, QDBusServiceWatcher::WatchForUnregistration);
    QObject::connect(
        &watcher, &QDBusServiceWatcher::serviceUnregistered, &watcher, [&] { dropped = true; });
    transport.close();
    CHECK(!transport.active());
    transport.open(address.toString());
    const auto second = registration(bluez);
    until([&] { return dropped; });
    CHECK(first.service() != second.service());
    bluez.reply(first);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && !errors && transport.active());
    const auto oldPair = pair(bluez, second);
    auto challenge = ask(bluez.bus, second, "RequestConfirmation", {peerPath, 111111u});
    until([&] { return transport.pairingCode() == "111111"; });
    transport.close();
    transport.confirmPairing(true);
    CHECK(!transport.active() && transport.pairingCode().isEmpty());
    checkAnswer(challenge, false);
    unregistered(bluez, second);

    transport.open(address.toString());
    const auto third = registration(bluez);
    const auto fresh = pair(bluez, third);
    challenge = ask(bluez.bus, third, "RequestConfirmation", {peerPath, 222222u});
    until([&] { return transport.pairingCode() == "222222"; });
    bluez.reply(oldPair);
    heartbeat();
    CHECK(transport.pairingCode() == "222222" && transport.active() && errors == 0);
    transport.confirmPairing(false);
    CHECK(transport.pairingCode().isEmpty() && !transport.active() && errors == 1);
    checkAnswer(challenge, false);
    unregistered(bluez, third);
    bluez.reply(fresh);
    heartbeat();
    CHECK(!transport.active() && errors == 1 && bluez.pending.isEmpty());
}

void pairingOutcomes(Bluez &bluez) {
    int done = 0, errors = 0;
    auto start = [&](BluezPairingAgent &session) {
        QObject::connect(&session, &BluezPairingAgent::failed, &session, [&] { ++errors; });
        QObject::connect(&session, &BluezPairingAgent::paired, &session, [&] { ++done; });
        session.start();
    };
    const auto owner = bluez.bus.baseService();
    BluezPairingAgent existing(owner, adapter, address);
    start(existing);
    deviceState(bluez, true);
    until([&] { return done == 1; });
    CHECK(bluez.pending.isEmpty());

    BluezPairingAgent invalid(owner, adapter, address);
    start(invalid);
    deviceState(bluez, true, {{"Address", "00:11:22:33:44:55"}});
    until([&] { return errors == 1; });
    BluezPairingAgent denied(owner, adapter, address);
    start(denied);
    bluez.reject(registration(bluez));
    until([&] { return errors == 2; });
    BluezPairingAgent noCode(owner, adapter, address);
    start(noCode);
    auto agent = registration(bluez);
    bluez.reply(pair(bluez, agent));
    unregistered(bluez, agent);
    CHECK(errors == 3 && done == 1);

    BluezPairingAgent cancelled(owner, adapter, address);
    start(cancelled);
    agent = registration(bluez);
    const auto old = pair(bluez, agent);
    auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 1u});
    until([&] { return cancelled.confirmation() == "000001"; });
    checkAnswer(ask(bluez.bus, agent, "Cancel"), true);
    checkAnswer(challenge, false);
    unregistered(bluez, agent);
    bluez.reply(old);
    CHECK(errors == 4 && cancelled.confirmation().isEmpty());

    BluezPairingAgent notPaired(owner, adapter, address);
    start(notPaired);
    agent = registration(bluez);
    const auto call = pair(bluez, agent);
    challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 0u});
    until([&] { return notPaired.confirmation() == "000000"; });
    notPaired.confirm(true);
    checkAnswer(challenge, true);
    bluez.reply(call);
    deviceState(bluez, false);
    unregistered(bluez, agent);
    CHECK(errors == 5 && done == 1);

    BluezPairingAgent timedOut(owner, adapter, address);
    start(timedOut);
    const auto delayed = registration(bluez);
    until([&] { return errors == 6; }, 6000);
    bluez.reply(delayed);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && done == 1 && errors == 6);

    BluezPairingAgent verifying(owner, adapter, address);
    start(verifying);
    agent = registration(bluez);
    const auto pairing = pair(bluez, agent);
    challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 654321u});
    until([&] { return verifying.confirmation() == "654321"; });
    verifying.confirm(true);
    checkAnswer(challenge, true);
    bluez.reply(pairing);
    const auto verification = bluez.take("GetAll");
    verifying.stop();
    unregistered(bluez, agent);
    auto properties = bluez.properties;
    properties["Paired"] = true;
    CHECK(bluez.bus.send(verification.createReply(QVariant::fromValue(properties))));
    heartbeat();
    CHECK(done == 1 && errors == 6);

    BluezPairingAgent ownerLost(owner, adapter, address);
    start(ownerLost);
    agent = registration(bluez);
    const auto stale = pair(bluez, agent);
    CHECK(bluez.bus.unregisterService("org.bluez"));
    unregistered(bluez, agent);
    CHECK(bluez.bus.registerService("org.bluez"));
    bluez.reply(stale);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && done == 1 && errors == 7);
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

void openGatt(Bluez &bluez, BleTransport &transport, bool connected = false) {
    if (transport.devices().isEmpty()) {
        transport.scan();
        const auto scan = bluez.start();
        bluez.reply(scan);
        until([&] { return transport.devices().size() == 1; });
        transport.open(address.toString());
        bluez.reply(bluez.stop(scan));
    } else {
        transport.open(address.toString());
    }
    CHECK(transport.active() && !transport.ready() && !transport.canWrite());
    deviceState(bluez, true, {{"Connected", connected}});
    deviceState(bluez, true, {{"Connected", connected}, {"ServicesResolved", connected}});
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

QDBusMessage fragment(Bluez &bluez, const QString &sender, const QByteArray &data) {
    const auto write = gattCall(bluez, "WriteValue", rxPath.path(), sender);
    CHECK(write.arguments().size() == 2 && write.arguments().first().toByteArray() == data);
    const auto options = qdbus_cast<QVariantMap>(write.arguments().last());
    CHECK(options.size() == 1 && options.value("type") == "request");
    return write;
}

void gattExchange(Bluez &bluez) {
    BleTransport transport;
    int ready = 0, writable = 0, errors = 0;
    QList<QByteArray> values;
    QObject::connect(&transport, &BleTransport::readyChanged, &transport, [&] { ++ready; });
    QObject::connect(&transport, &BleTransport::writable, &transport, [&] { ++writable; });
    QObject::connect(&transport, &BleTransport::error, &transport, [&] { ++errors; });
    QObject::connect(&transport, &BleTransport::received, &transport,
        [&](const auto &bytes) { values.append(bytes); });

    openGatt(bluez, transport);
    const auto connect = gattCall(bluez, "Connect", peer);
    const auto sender = connect.service();
    heartbeat();
    CHECK(!transport.ready() && !transport.write("premature") && bluez.pending.isEmpty());
    bluez.reply(connect);
    deviceState(bluez, true, {{"Connected", true}, {"ServicesResolved", false}});
    heartbeat();
    CHECK(bluez.pending.isEmpty());
    bluez.changed(peer, device, {{"ServicesResolved", true}});
    const auto start = subscribe(bluez, sender);
    bluez.changed(txPath.path(), gattChar, {{"Value", QByteArray("before subscription")}});
    heartbeat();
    CHECK(!ready && values.isEmpty() && !transport.canWrite());
    bluez.reply(start);
    until([&] { return transport.ready(); });
    CHECK(ready == 1 && transport.canWrite() && !transport.write(QByteArray(4117, 'x')));
    const QByteArray frame = QByteArray(20, 'x') + QByteArray(20, '\0') + "last";
    CHECK(transport.write(frame));
    const auto first = fragment(bluez, sender, frame.left(20));
    CHECK(!transport.write("overlap") && !transport.canWrite());
    heartbeat();
    CHECK(bluez.pending.isEmpty());
    bluez.reply(first);
    bluez.reply(fragment(bluez, sender, frame.mid(20, 20)));
    const auto last = fragment(bluez, sender, "last");
    bluez.changed(rxPath.path(), gattChar, {{"Value", QByteArray("wrong path")}});
    bluez.changed(txPath.path(), device, {{"Value", QByteArray("wrong interface")}});
    auto spoof = QDBusMessage::createSignal(
        txPath.path(), "org.freedesktop.DBus.Properties", "PropertiesChanged");
    spoof << gattChar << QVariantMap{{"Value", QByteArray("wrong sender")}} << QStringList{};
    CHECK(QDBusConnection::systemBus().send(spoof));
    const QByteArray response = QByteArray::fromHex("0011ff00");
    bluez.changed(txPath.path(), gattChar, {{"Value", response}});
    until([&] { return !values.isEmpty(); });
    CHECK(values == QList<QByteArray>{response} && !writable && !transport.canWrite());
    bluez.reply(last);
    until([&] { return writable == 1; });
    CHECK(transport.canWrite());
    transport.close();
    transport.close();
    const auto stop = gattCall(bluez, "StopNotify", txPath.path(), sender);
    const auto disconnect = gattCall(bluez, "Disconnect", peer, sender);
    heartbeat();
    CHECK(!transport.active() && !transport.ready() && !transport.canWrite() && !errors);
    bluez.reply(disconnect);
    bluez.reply(stop);
    CHECK(bluez.pending.isEmpty());
}

void gattCancellation(Bluez &bluez) {
    BleTransport transport;
    int ready = 0, writable = 0, errors = 0;
    QObject::connect(&transport, &BleTransport::readyChanged, &transport, [&] { ++ready; });
    QObject::connect(&transport, &BleTransport::writable, &transport, [&] { ++writable; });
    QObject::connect(&transport, &BleTransport::error, &transport, [&] { ++errors; });
    openGatt(bluez, transport);
    const auto oldConnect = gattCall(bluez, "Connect", peer);
    transport.close();
    auto disconnect = gattCall(bluez, "Disconnect", peer, oldConnect.service());

    openGatt(bluez, transport);
    const auto fresh = gattCall(bluez, "Connect", peer);
    CHECK(fresh.service() != oldConnect.service());
    bluez.changed(peer, device, {{"Connected", true}, {"ServicesResolved", true}});
    bluez.reply(fresh);
    deviceState(bluez, true, {{"Connected", true}, {"ServicesResolved", true}});
    const auto oldList = gattCall(bluez, "GetManagedObjects", "/", fresh.service());
    bluez.reply(oldConnect);
    bluez.reject(disconnect);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && !errors && !ready);
    transport.close();
    bluez.reply(gattCall(bluez, "Disconnect", peer, fresh.service()));

    // This connection was already open. Only our notification client may be released.
    openGatt(bluez, transport, true);
    const auto lateStart = subscribe(bluez);
    CHECK(bluez.bus.send(oldList.createReply(QVariant::fromValue(attributes(bluez)))));
    transport.close();
    const auto lateStop = gattCall(bluez, "StopNotify", txPath.path(), lateStart.service());
    openGatt(bluez, transport, true);
    auto start = subscribe(bluez);
    bluez.reply(lateStart);
    bluez.reject(lateStop);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && !errors && !ready && !transport.ready());
    bluez.reply(start);
    until([&] { return ready == 1; });
    CHECK(transport.write(QByteArray(21, 'a')));
    const auto staleWrite = fragment(bluez, start.service(), QByteArray(20, 'a'));
    transport.close();
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), start.service()));

    openGatt(bluez, transport, true);
    start = subscribe(bluez);
    bluez.reply(start);
    until([&] { return ready == 2; });
    CHECK(transport.write("new"));
    const auto current = fragment(bluez, start.service(), "new");
    bluez.reply(staleWrite);
    heartbeat();
    CHECK(!writable && !errors && !transport.canWrite() && bluez.pending.isEmpty());
    bluez.reply(current);
    until([&] { return writable == 1; });
    bluez.changed(peer, device, {{"Connected", false}});
    until([&] { return errors == 1; });
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), start.service()));
    heartbeat();
    CHECK(!transport.active() && !transport.ready() && bluez.pending.isEmpty());
}

void gattAfterPairing(Bluez &bluez) {
    BleTransport transport;
    int errors = 0;
    QObject::connect(&transport, &BleTransport::error, &transport, [&] { ++errors; });
    transport.scan();
    const auto scan = bluez.start();
    bluez.reply(scan);
    until([&] { return transport.devices().size() == 1; });
    transport.open(address.toString());
    bluez.reply(bluez.stop(scan));
    deviceState(bluez, false, {{"Connected", false}});
    const auto agent = bluez.take("RegisterAgent");
    const auto pairing = pair(bluez, agent);
    const auto challenge = ask(bluez.bus, agent, "RequestConfirmation", {peerPath, 123u});
    until([&] { return transport.pairingCode() == "000123"; });
    transport.confirmPairing(true);
    checkAnswer(challenge, true);
    bluez.reply(pairing);
    deviceState(bluez, true, {{"Connected", true}});
    unregistered(bluez, agent);

    // The signal overtakes a delayed snapshot. A second signal must not duplicate discovery.
    auto query = bluez.take("GetAll");
    CHECK(query.service() == agent.service() && query.path() == peer);
    bluez.changed(peer, device, {{"ServicesResolved", true}});
    heartbeat();
    auto state = bluez.properties;
    state["Connected"] = true;
    state["Paired"] = true;
    state["ServicesResolved"] = false;
    CHECK(bluez.bus.send(query.createReply(QVariant::fromValue(state))));
    const auto list = gattCall(bluez, "GetManagedObjects", "/", agent.service());
    bluez.changed(peer, device, {{"ServicesResolved", true}});
    CHECK(bluez.bus.send(list.createReply(QVariant::fromValue(attributes(bluez)))));
    bluez.reply(gattCall(bluez, "StartNotify", txPath.path(), agent.service()));
    until([&] { return transport.ready(); });
    auto removed = QDBusMessage::createSignal("/", manager, "InterfacesRemoved");
    removed << QVariant::fromValue(txPath) << QStringList{gattChar};
    CHECK(bluez.bus.send(removed));
    until([&] { return errors == 1; });
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), agent.service()));
    bluez.reply(gattCall(bluez, "Disconnect", peer, agent.service()));
    CHECK(!transport.active() && !transport.ready() && bluez.pending.isEmpty());
}

void gattFailures(Bluez &bluez) {
    BleTransport transport;
    QStringList errors;
    QObject::connect(&transport, &BleTransport::error, &transport,
        [&](const auto &error) { errors.append(error); });
    openGatt(bluez, transport);
    bluez.reject(gattCall(bluez, "Connect", peer));
    until([&] { return errors.size() == 1; });
    CHECK(!transport.active() && bluez.pending.isEmpty());
    for (int i = 0; i < 5; ++i) {
        openGatt(bluez, transport, true);
        const auto list = gattCall(bluez, "GetManagedObjects", "/");
        auto objects = attributes(bluez);
        if (i == 0)
            objects.remove(servicePath);
        if (i == 1)
            objects[rxPath][gattChar]["Flags"] = QStringList{"write-without-response"};
        if (i == 2)
            objects[txPath][gattChar]["Flags"] = QStringList{"notify"};
        if (i == 3)
            objects.remove(cccdPath);
        if (i == 4)
            objects[txPath][gattChar]["Service"] = peerPath;
        CHECK(bluez.bus.send(list.createReply(QVariant::fromValue(objects))));
        until([&] { return errors.size() == i + 2; });
        CHECK(!transport.active() && !transport.ready() && bluez.pending.isEmpty());
    }
    openGatt(bluez, transport, true);
    const auto start = subscribe(bluez);
    until([&] { return errors.size() == 7; }, 6000);
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), start.service()));
    bluez.reply(start);
    heartbeat();
    CHECK(bluez.pending.isEmpty() && !transport.active() && !transport.ready());
    openGatt(bluez, transport, true);
    const auto finalStart = subscribe(bluez);
    bluez.reply(finalStart);
    until([&] { return transport.ready(); });
    CHECK(transport.write("fail"));
    bluez.reject(fragment(bluez, finalStart.service(), "fail"));
    until([&] { return errors.size() == 8; });
    bluez.reply(gattCall(bluez, "StopNotify", txPath.path(), finalStart.service()));
    CHECK(!transport.active() && !transport.canWrite() && bluez.pending.isEmpty());
}
} // namespace

int main(int argc, char **argv) {
    const bool pairing = argc == 3 && QByteArray(argv[2]) == "pairing";
    const bool gatt = argc == 3 && QByteArray(argv[2]) == "gatt";
    if (!pairing && !gatt && argc != 2)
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
        if (gatt) {
            gattExchange(bluez);
            gattCancellation(bluez);
            gattAfterPairing(bluez);
            gattFailures(bluez);
        } else if (pairing) {
            numericComparison(bluez);
            pairingCancellation(bluez);
            pairingOutcomes(bluez);
        } else {
            cancellation(bluez);
            errorsAndLifetime(bluez);
            deviceDiscovery(bluez);
            ownershipAndDeadline(bluez);
        }
    } catch (const std::exception &error) {
        qCritical() << error.what();
        result = 1;
    }
    daemon.terminate();
    daemon.waitForFinished(3000);
    return result;
}
