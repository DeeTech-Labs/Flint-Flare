#include "BluezGattSession.h"
#ifdef FLINT_BLUEZ_DBUS
#include "BluezBus.h"
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <utility>

namespace {
using Interfaces = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Interfaces>;
constexpr auto manager = "org.freedesktop.DBus.ObjectManager";
constexpr auto properties = "org.freedesktop.DBus.Properties";
constexpr auto device = "org.bluez.Device1";
constexpr auto service = "org.bluez.GattService1";
constexpr auto characteristic = "org.bluez.GattCharacteristic1";
constexpr auto descriptor = "org.bluez.GattDescriptor1";

// Follow BlueZ's object references, not just UUIDs or string prefixes. Reject
// ambiguous matches rather than sending commands to an arbitrary characteristic.
QString findAttribute(const Objects &objects, const QString &interface, const QString &parentKey,
    const QString &parent, const QString &uuid, const QString &requiredFlag = {}) {
    QString found;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const auto fields = it.value().value(interface);
        if (fields.value("UUID").toString().compare(uuid, Qt::CaseInsensitive) != 0 ||
            fields.value(parentKey).value<QDBusObjectPath>().path() != parent ||
            !it.key().path().startsWith(parent + '/'))
            continue;
        if (!found.isEmpty() ||
            (!requiredFlag.isEmpty() &&
                !fields.value("Flags").toStringList().contains(requiredFlag)))
            return {};
        found = it.key().path();
    }
    return found;
}
} // namespace

BluezGattSession::BluezGattSession(std::shared_ptr<BluezBus> bus, const QString &owner,
    const QString &adapter, const QBluetoothAddress &address, bool ownsLink, QObject *parent)
    : QObject(parent), m_bus(std::move(bus)), m_owner(owner), m_adapter(adapter),
      m_device(adapter + "/dev_" + address.toString().replace(':', '_')), m_address(address),
      m_ownsLink(ownsLink) {}

BluezGattSession::~BluezGattSession() {
    stop();
}

void BluezGattSession::start() {
    if (m_phase != Phase::Idle)
        return;
    m_phase = Phase::Checking;
    qDBusRegisterMetaType<Interfaces>();
    qDBusRegisterMetaType<Objects>();
    auto &bus = m_bus->connection;
    auto *watch =
        new QDBusServiceWatcher("org.bluez", bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watch, &QDBusServiceWatcher::serviceOwnerChanged, this,
        [this](const QString &, const QString &, const QString &owner) {
            if (owner != m_owner) {
                m_ownsLink = false;
                fail(Failure::Disconnected);
            }
        });
    if (!bus.connect(m_owner, m_device, properties, "PropertiesChanged", this,
            SLOT(changed(QDBusMessage))) ||
        !bus.connect(m_owner, "/", manager, "InterfacesRemoved", this, SLOT(removed(QDBusMessage))))
        return fail();
    readDevice();
}

void BluezGattSession::request(const QDBusMessage &call, Next next, int timeout) {
    auto *watcher = new QDBusPendingCallWatcher(m_bus->connection.asyncCall(call, timeout), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, next] {
        watcher->deleteLater();
        if (m_phase == Phase::Stopped)
            return;
        const auto reply = watcher->reply();
        if (reply.type() != QDBusMessage::ReplyMessage) {
            // A rejected Connect (including InProgress) gives us no ownership.
            // NoReply is ambiguous, so cancel our outstanding Connect on timeout.
            if (m_phase == Phase::Connecting &&
                reply.errorName() != "org.freedesktop.DBus.Error.NoReply")
                m_ownsLink = false;
            return fail();
        }
        (this->*next)(reply);
    });
}

void BluezGattSession::readDevice() {
    m_updates.clear();
    auto query = QDBusMessage::createMethodCall(m_owner, m_device, properties, "GetAll");
    query << QStringLiteral("org.bluez.Device1");
    request(query, &BluezGattSession::checked);
}

bool BluezGattSession::matches(const QVariantMap &fields) const {
    const auto paired = fields.value("Paired");
    return paired.metaType().id() == QMetaType::Bool && paired.toBool() &&
        fields.value("Connected").metaType().id() == QMetaType::Bool &&
        !fields.value("Blocked").toBool() &&
        fields.value("Adapter").value<QDBusObjectPath>().path() == m_adapter &&
        QBluetoothAddress(fields.value("Address").toString()) == m_address;
}

void BluezGattSession::checked(const QDBusMessage &message) {
    QDBusPendingReply<QVariantMap> reply(message);
    if (reply.isError())
        return fail(Failure::Disconnected);
    // A delayed GetAll can contain a snapshot taken before a live change.
    auto fields = reply.value();
    fields.insert(m_updates);
    if (!matches(fields))
        return fail(Failure::Disconnected);
    if (!fields.value("Connected").toBool()) {
        if (m_phase != Phase::Checking)
            return fail(Failure::Disconnected);
        m_phase = Phase::Connecting;
        m_ownsLink = true;
        request(QDBusMessage::createMethodCall(m_owner, m_device, device, "Connect"),
            &BluezGattSession::connected, 30000);
        return;
    }
    m_phase = Phase::Resolving;
    if (fields.value("ServicesResolved").toBool())
        discover();
}

void BluezGattSession::connected(const QDBusMessage &reply) {
    if (!reply.arguments().isEmpty())
        return fail();
    // ServicesResolved can arrive on either side of the Connect reply.
    m_phase = Phase::Refreshing;
    readDevice();
}

void BluezGattSession::discover() {
    m_phase = Phase::Discovering;
    request(QDBusMessage::createMethodCall(m_owner, "/", manager, "GetManagedObjects"),
        &BluezGattSession::discovered);
}

void BluezGattSession::discovered(const QDBusMessage &message) {
    QDBusPendingReply<Objects> reply(message);
    if (reply.isError())
        return fail();
    const auto objects = reply.value();
    const auto fields = objects.value(QDBusObjectPath(m_device)).value(device);
    if (!matches(fields) || !fields.value("Connected").toBool() ||
        !fields.value("ServicesResolved").toBool())
        return fail(Failure::Disconnected);
    m_service =
        findAttribute(objects, service, "Device", m_device, "e7f10001-7a1e-4b5c-9d2f-46544c494e54");
    if (m_service.isEmpty())
        return fail(Failure::MissingService);
    m_rx = findAttribute(objects, characteristic, "Service", m_service,
        "e7f10002-7a1e-4b5c-9d2f-46544c494e54", "write");
    m_tx = findAttribute(objects, characteristic, "Service", m_service,
        "e7f10003-7a1e-4b5c-9d2f-46544c494e54", "indicate");
    if (m_rx.isEmpty() || m_tx.isEmpty())
        return fail(Failure::Incompatible);
    m_cccd = findAttribute(
        objects, descriptor, "Characteristic", m_tx, "00002902-0000-1000-8000-00805f9b34fb");
    if (m_cccd.isEmpty())
        return fail(Failure::Incompatible);
    if (!m_bus->connection.connect(
            m_owner, m_tx, properties, "PropertiesChanged", this, SLOT(changed(QDBusMessage))))
        return fail();
    // BlueZ manages the CCCD for each StartNotify client, including indications.
    m_phase = Phase::Subscribing;
    request(QDBusMessage::createMethodCall(m_owner, m_tx, characteristic, "StartNotify"),
        &BluezGattSession::subscribed);
}

void BluezGattSession::subscribed(const QDBusMessage &reply) {
    if (!reply.arguments().isEmpty())
        return fail();
    m_phase = Phase::Ready;
    emit ready();
}

void BluezGattSession::write(const QByteArray &bytes) {
    if (m_phase != Phase::Ready)
        return;
    auto requestWrite = QDBusMessage::createMethodCall(m_owner, m_rx, characteristic, "WriteValue");
    requestWrite << bytes << QVariantMap{{"type", "request"}};
    // BleTransport owns the 30 s acknowledgement deadline and limits writes to one in flight.
    request(requestWrite, &BluezGattSession::acknowledged, 31000);
}

void BluezGattSession::acknowledged(const QDBusMessage &reply) {
    if (!reply.arguments().isEmpty())
        return fail();
    emit written();
}

void BluezGattSession::changed(const QDBusMessage &message) {
    const auto args = message.arguments();
    if (m_phase == Phase::Stopped || message.service() != m_owner || args.size() != 3)
        return;
    const auto fields = qdbus_cast<QVariantMap>(args[1]);
    const auto invalid = args[2].toStringList();
    if (message.path() == m_device && args[0] == device) {
        if ((fields.contains("Address") &&
                QBluetoothAddress(fields.value("Address").toString()) != m_address) ||
            (fields.contains("Adapter") &&
                fields.value("Adapter").value<QDBusObjectPath>().path() != m_adapter) ||
            invalid.contains("Address") || invalid.contains("Adapter")) {
            m_ownsLink = false;
            return fail(Failure::Disconnected);
        }
        if (m_phase == Phase::Checking || m_phase == Phase::Refreshing) {
            for (const auto key : {"Connected", "ServicesResolved"})
                if (fields.contains(key))
                    m_updates.insert(key, fields.value(key));
        }
        if (!fields.value("Connected", true).toBool() || !fields.value("Paired", true).toBool() ||
            fields.value("Blocked").toBool() || invalid.contains("Paired") ||
            invalid.contains("Connected")) {
            if (!fields.value("Connected", true).toBool())
                m_ownsLink = false;
            return fail(Failure::Disconnected);
        }
        if (m_phase == Phase::Resolving && fields.value("ServicesResolved").toBool())
            discover();
        else if (m_phase >= Phase::Discovering &&
            (!fields.value("ServicesResolved", true).toBool() ||
                invalid.contains("ServicesResolved")))
            fail(Failure::Disconnected);
    } else if (message.path() == m_tx && args[0] == characteristic && m_phase == Phase::Ready) {
        if (!fields.value("Notifying", true).toBool() || invalid.contains("Notifying"))
            return fail();
        const auto value = fields.value("Value");
        if (value.metaType().id() == QMetaType::QByteArray)
            emit received(value.toByteArray());
    }
}

void BluezGattSession::removed(const QDBusMessage &message) {
    const auto args = message.arguments();
    if (m_phase == Phase::Stopped || message.service() != m_owner || args.size() != 2)
        return;
    const auto path = args[0].value<QDBusObjectPath>().path();
    const auto interfaces = args[1].toStringList();
    if ((path == m_adapter && interfaces.contains("org.bluez.Adapter1")) ||
        (path == m_device && interfaces.contains(device))) {
        m_ownsLink = false;
        return fail(Failure::Disconnected);
    }
    if ((path == m_service && interfaces.contains(service)) ||
        ((path == m_rx || path == m_tx) && interfaces.contains(characteristic)) ||
        (path == m_cccd && interfaces.contains(descriptor)))
        fail(Failure::Incompatible);
}

void BluezGattSession::fail(Failure reason) {
    if (m_phase == Phase::Stopped)
        return;
    stop();
    emit failed(reason);
}

void BluezGattSession::stop() {
    const auto phase = std::exchange(m_phase, Phase::Stopped);
    if (phase == Phase::Stopped)
        return;
    auto &bus = m_bus->connection;
    if (phase == Phase::Subscribing || phase == Phase::Ready)
        bus.send(QDBusMessage::createMethodCall(m_owner, m_tx, characteristic, "StopNotify"));
    // Disconnect is device-wide. Leave pre-existing links alone and send cancellation
    // immediately, never from a late Connect callback after a new attempt has begun.
    if (m_ownsLink)
        bus.send(QDBusMessage::createMethodCall(m_owner, m_device, device, "Disconnect"));
    m_bus.reset();
}
#endif
