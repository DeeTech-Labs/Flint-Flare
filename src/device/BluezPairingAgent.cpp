#include "BluezPairingAgent.h"
#ifdef FLINT_BLUEZ_DBUS
#include "BluezBus.h"
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QPointer>
#include <utility>

namespace {
constexpr auto manager = "org.bluez.AgentManager1";
constexpr auto deviceInterface = "org.bluez.Device1";
constexpr auto rejected = "org.bluez.Error.Rejected";
} // namespace

BluezPairingAgent::BluezPairingAgent(
    const QString &owner, const QString &adapter, const QBluetoothAddress &address, QObject *parent)
    : QObject(parent), m_owner(owner), m_adapter(adapter),
      m_device(adapter + "/dev_" + address.toString().replace(':', '_')),
      m_path("/org/deetech/flint/agent_" + QUuid::createUuid().toString(QUuid::Id128)),
      m_address(address) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &BluezPairingAgent::fail);
}

BluezPairingAgent::~BluezPairingAgent() {
    stop();
}

void BluezPairingAgent::start() {
    if (m_phase != Phase::Idle)
        return;
    m_phase = Phase::Opening;
    m_timer.start(3000);
    BluezBus::open(m_requests, [this](std::shared_ptr<BluezBus> bus) {
        if (m_phase != Phase::Opening)
            return;
        m_timer.stop();
        if (!bus->connection.isConnected() || !m_owner.startsWith(':') || m_adapter.isEmpty() ||
            m_address.isNull())
            return fail();
        m_bus = std::move(bus);
        auto *service = new QDBusServiceWatcher(
            "org.bluez", m_bus->connection, QDBusServiceWatcher::WatchForOwnerChange, m_requests);
        connect(service, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                if (owner != m_owner)
                    fail();
            });
        auto lookup = QDBusMessage::createMethodCall("org.freedesktop.DBus",
            "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
        lookup << QStringLiteral("org.bluez");
        request(lookup, &BluezPairingAgent::ownerResolved);
    });
}

void BluezPairingAgent::request(const QDBusMessage &message, Next next, int timeout) {
    auto *watcher =
        new QDBusPendingCallWatcher(m_bus->connection.asyncCall(message, timeout), m_requests);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, next] {
        watcher->deleteLater();
        if (m_phase == Phase::Stopped)
            return;
        const auto reply = watcher->reply();
        if (reply.type() != QDBusMessage::ReplyMessage)
            return fail();
        (this->*next)(reply);
    });
}

void BluezPairingAgent::ownerResolved(const QDBusMessage &message) {
    QDBusPendingReply<QString> reply(message);
    if (reply.isError() || reply.value() != m_owner)
        return fail();
    m_phase = Phase::Checking;
    readDevice();
}

void BluezPairingAgent::readDevice() {
    auto query = QDBusMessage::createMethodCall(
        m_owner, m_device, "org.freedesktop.DBus.Properties", "GetAll");
    query << QStringLiteral("org.bluez.Device1");
    request(query, &BluezPairingAgent::checked);
}

void BluezPairingAgent::checked(const QDBusMessage &message) {
    QDBusPendingReply<QVariantMap> reply(message);
    if (reply.isError())
        return fail();
    const auto properties = reply.value();
    const auto pairedState = properties.value("Paired");
    if (pairedState.metaType().id() != QMetaType::Bool ||
        properties.value("Adapter").value<QDBusObjectPath>().path() != m_adapter ||
        QBluetoothAddress(properties.value("Address").toString()) != m_address ||
        properties.value("Blocked").toBool())
        return fail();
    if (pairedState.toBool()) {
        // Keep the verified private sender alive for GATT after revoking the agent.
        const auto bus = m_bus;
        stop();
        emit paired(bus, m_openedLink);
        return;
    }
    if (m_phase != Phase::Checking ||
        !m_bus->connection.registerObject(m_path, this, QDBusConnection::ExportScriptableSlots))
        return fail();
    // Pair can connect the device as a side effect. Do not claim an existing link.
    m_openedLink = !properties.value("Connected", true).toBool();
    m_phase = Phase::Registering;
    auto registration =
        QDBusMessage::createMethodCall(m_owner, "/org/bluez", manager, "RegisterAgent");
    registration << QVariant::fromValue(QDBusObjectPath(m_path)) << QStringLiteral("DisplayYesNo");
    request(registration, &BluezPairingAgent::registered);
}

void BluezPairingAgent::registered(const QDBusMessage &reply) {
    if (!reply.arguments().isEmpty())
        return fail();
    m_phase = Phase::Pairing;
    request(QDBusMessage::createMethodCall(m_owner, m_device, deviceInterface, "Pair"),
        &BluezPairingAgent::pairFinished, 30000);
}

void BluezPairingAgent::pairFinished(const QDBusMessage &reply) {
    // A successful method return alone is not proof of numeric comparison.
    if (!m_accepted || !reply.arguments().isEmpty())
        return fail();
    m_phase = Phase::Verifying;
    readDevice();
}

void BluezPairingAgent::stop() {
    const auto phase = std::exchange(m_phase, Phase::Stopped);
    m_timer.stop();
    if (phase == Phase::Stopped)
        return;
    m_requests->deleteLater();
    if (!m_bus)
        return;
    const bool pending = !m_confirmation.isEmpty();
    if (pending)
        answer(false);
    if (phase == Phase::Registering || phase == Phase::Pairing || phase == Phase::Verifying ||
        phase == Phase::Released) {
        m_bus->connection.unregisterObject(m_path);
        if (phase == Phase::Pairing || phase == Phase::Verifying) {
            auto remove =
                QDBusMessage::createMethodCall(m_owner, "/org/bluez", manager, "UnregisterAgent");
            remove << QVariant::fromValue(QDBusObjectPath(m_path));
            m_bus->connection.send(remove);
        }
    }
    // Drop our sender instead of cancelling another caller's device-wide Pair.
    // This also revokes a registration that BlueZ has not acknowledged yet.
    m_bus.reset();
    if (pending)
        emit confirmationChanged();
}

void BluezPairingAgent::fail() {
    if (m_phase == Phase::Stopped)
        return;
    QPointer<BluezPairingAgent> guard(this);
    stop();
    if (guard)
        emit failed();
}

bool BluezPairingAgent::fromBluez() const {
    return calledFromDBus() && message().service() == m_owner && message().path() == m_path &&
        m_phase != Phase::Stopped;
}

void BluezPairingAgent::Release() {
    if (!fromBluez())
        return reject();
    // BlueZ has already removed this agent.
    m_phase = Phase::Released;
    fail();
}

void BluezPairingAgent::Cancel() {
    if (!fromBluez())
        return reject();
    fail();
}

void BluezPairingAgent::RequestConfirmation(const QDBusObjectPath &device, uint passkey) {
    if (!fromBluez() || m_phase != Phase::Pairing || m_device != device.path() || m_accepted ||
        !m_confirmation.isEmpty() || passkey > 999999)
        return reject();
    setDelayedReply(true);
    m_pending = message();
    m_confirmation = QString("%1").arg(passkey, 6, 10, QLatin1Char('0'));
    m_timer.start(25000);
    emit confirmationChanged();
}

bool BluezPairingAgent::answer(bool accepted) {
    m_timer.stop();
    const auto pending = std::exchange(m_pending, QDBusMessage());
    m_confirmation.clear();
    return m_bus->connection.send(accepted
            ? pending.createReply()
            : pending.createErrorReply(rejected, "Pairing was declined or timed out"));
}

void BluezPairingAgent::confirm(bool accepted) {
    if (m_confirmation.isEmpty())
        return;
    if (!accepted)
        return fail();
    m_accepted = answer(true);
    QPointer<BluezPairingAgent> guard(this);
    emit confirmationChanged();
    if (guard && !m_accepted)
        fail();
}

void BluezPairingAgent::reject() {
    if (calledFromDBus())
        sendErrorReply(rejected, "Pairing requires numeric comparison for the selected device");
}

void BluezPairingAgent::AuthorizeService(const QDBusObjectPath &device, const QString &uuid) {
    const bool allowed = uuid == "e7f10001-7a1e-4b5c-9d2f-46544c494e54" ||
        uuid == "00001800-0000-1000-8000-00805f9b34fb" ||
        uuid == "00001801-0000-1000-8000-00805f9b34fb";
    if (!fromBluez() || !m_accepted || m_device != device.path() || !allowed)
        reject();
}
#endif
