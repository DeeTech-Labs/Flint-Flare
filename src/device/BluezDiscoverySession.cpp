#include "BluezDiscoverySession.h"
#ifdef FLINT_BLUEZ_DBUS
#include "BluezBus.h"
#include <QBluetoothAddress>
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QTimer>
#include <memory>
#include <utility>

namespace {
using Interfaces = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Interfaces>;
constexpr int callTimeout = 3000;
constexpr auto adapterInterface = "org.bluez.Adapter1";
constexpr auto deviceInterface = "org.bluez.Device1";
constexpr auto managerInterface = "org.freedesktop.DBus.ObjectManager";
constexpr auto propertiesInterface = "org.freedesktop.DBus.Properties";
constexpr auto deviceKeys = {"Name", "Alias", "UUIDs", "Class", "Appearance", "Address"};

QVariantMap deviceFields(const QVariantMap &properties) {
    QVariantMap fields;
    for (const auto key : deviceKeys)
        if (properties.contains(key))
            fields.insert(key, properties.value(key));
    return fields;
}

QDBusMessage method(
    const QString &owner, const QString &path, const QString &interface, const QString &member) {
    auto message = QDBusMessage::createMethodCall(owner, path, interface, member);
    message.setAutoStartService(false);
    return message;
}
} // namespace

class BluezScan final : public QObject {
    Q_OBJECT
    BluezDiscoverySession *session;
    std::shared_ptr<BluezBus> buses;
    QString owner, adapter;
    QMap<QString, QVariantMap> devices;
    struct Update {
        enum Kind { Added, Removed, Changed, AdapterRemoved, AdapterStopped } kind;
        QString path;
        QVariantMap fields;
        QStringList invalidated;
    };
    QList<Update> pending;
    enum class Phase { Preparing, Starting, Active, Stopping };
    Phase phase = Phase::Preparing;
    QTimer deadline;

    template <typename Callback> void request(const QDBusMessage &message, Callback callback) {
        auto *watcher =
            new QDBusPendingCallWatcher(buses->connection.asyncCall(message, callTimeout), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, callback] {
            watcher->deleteLater();
            callback(watcher->reply());
        });
    }

    void fail(const QString &reason) {
        if (!session)
            return;
        qWarning() << "BlueZ discovery:" << reason;
        auto *target = session;
        target->stop();
        emit target->failed();
    }

    void resolveOwner() {
        if (!session)
            return;
        deadline.stop();
        if (!buses->connection.isConnected())
            return fail(buses->connection.lastError().name());
        auto *service = new QDBusServiceWatcher(
            "org.bluez", buses->connection, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(service, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &current) {
                if (!owner.isEmpty() && current != owner)
                    fail("BlueZ owner changed");
            });
        // Qt does not expose a sender on method returns. Pin the daemon's unique
        // name before any operation, including the eventual StopDiscovery.
        auto lookup = method("org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "GetNameOwner");
        lookup << QStringLiteral("org.bluez");
        request(lookup, [this](const QDBusMessage &message) {
            if (!session)
                return;
            QDBusPendingReply<QString> reply(message);
            if (reply.isError())
                return fail(reply.error().name());
            owner = reply.value();
            if (!owner.startsWith(':'))
                return fail("No BlueZ owner");
            enumerate();
        });
    }

    void enumerate() {
        // Subscribe on the same connection before requesting the initial snapshot.
        auto &bus = buses->connection;
        if (!bus.connect(
                owner, "/", managerInterface, "InterfacesAdded", this, SLOT(added(QDBusMessage))) ||
            !bus.connect(owner, "/", managerInterface, "InterfacesRemoved", this,
                SLOT(removed(QDBusMessage))) ||
            !bus.connect(owner, {}, propertiesInterface, "PropertiesChanged", this,
                SLOT(changed(QDBusMessage))))
            return fail("Cannot subscribe to BlueZ");
        request(method(owner, "/", managerInterface, "GetManagedObjects"),
            [this](const QDBusMessage &message) {
                if (!session)
                    return;
                QDBusPendingReply<Objects> reply(message);
                if (reply.isError())
                    return fail(reply.error().name());
                const auto objects = reply.value();
                // Match Qt's default adapter (first Adapter1 in the ordered object map).
                for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
                    const auto properties = it.value().value(adapterInterface);
                    if (properties.isEmpty())
                        continue;
                    if (!properties.value("Powered").toBool() ||
                        QBluetoothAddress(properties.value("Address").toString()).isNull())
                        return fail("Adapter unavailable");
                    adapter = it.key().path();
                    break;
                }
                if (adapter.isEmpty())
                    return fail("No adapter");
                for (auto it = objects.cbegin(); it != objects.cend(); ++it)
                    remember(it.key().path(), it.value().value(deviceInterface));
                // Apply deltas in arrival order before publishing any device. In particular,
                // a removal must invalidate the snapshot and any later property-only updates.
                for (const auto &event : std::exchange(pending, {})) {
                    apply(event);
                    if (!session)
                        return;
                }
                auto filter = method(owner, adapter, adapterInterface, "SetDiscoveryFilter");
                filter << QVariantMap{{"Transport", "le"}};
                request(filter, [this](const QDBusMessage &reply) {
                    if (!session)
                        return;
                    if (reply.type() != QDBusMessage::ReplyMessage)
                        return fail(reply.errorName());
                    phase = Phase::Starting;
                    request(method(owner, adapter, adapterInterface, "StartDiscovery"),
                        [this](const QDBusMessage &result) { started(result); });
                });
            });
    }

    void started(const QDBusMessage &reply) {
        if (reply.type() != QDBusMessage::ReplyMessage) {
            phase = Phase::Preparing;
            if (!session)
                return deleteLater();
            return fail(reply.errorName());
        }
        phase = Phase::Active;
        if (!session)
            return release();
        session->m_adapterPath = adapter;
        session->m_owner = owner;
        deadline.start(12000);
        const auto snapshot = devices;
        for (const auto &device : snapshot) {
            if (!session)
                break;
            publish(device);
        }
    }

    void release() {
        phase = Phase::Stopping;
        request(method(owner, adapter, adapterInterface, "StopDiscovery"),
            [this](const QDBusMessage &reply) {
                if (reply.type() != QDBusMessage::ReplyMessage)
                    qWarning() << "BlueZ discovery stop:" << reply.errorName();
                deleteLater();
            });
    }

    void publish(const QVariantMap &properties) {
        const QBluetoothAddress address(properties.value("Address").toString());
        if (address.isNull())
            return;
        const auto name = properties.value("Alias", properties.value("Name")).toString();
        const auto deviceClass = properties.value("Class").toUInt();
        QBluetoothDeviceInfo info(address, name, deviceClass);
        QList<QBluetoothUuid> services;
        const auto uuids = properties.value("UUIDs").toStringList();
        for (const auto &uuid : uuids)
            services.append(QBluetoothUuid(uuid));
        info.setServiceUuids(services);
        if (!deviceClass || properties.contains("Appearance") ||
            services.contains(QBluetoothUuid(QBluetoothUuid::ServiceClassUuid::GenericAccess)))
            info.setCoreConfigurations(QBluetoothDeviceInfo::LowEnergyCoreConfiguration);
        emit session->discovered(info);
    }

    void remember(const QString &path, const QVariantMap &properties) {
        if (properties.value("Adapter").value<QDBusObjectPath>().path() != adapter)
            return;
        devices.insert(path, deviceFields(properties));
        if (phase == Phase::Active)
            publish(properties);
    }

    void apply(const Update &event) {
        if (event.kind == Update::AdapterRemoved || event.kind == Update::AdapterStopped) {
            if (event.path == adapter)
                fail(event.kind == Update::AdapterRemoved ? "Adapter removed"
                                                          : "Adapter stopped discovery");
            return;
        }
        if (event.kind == Update::Added)
            return remember(event.path, event.fields);
        if (event.kind == Update::Removed) {
            devices.remove(event.path);
            return;
        }
        auto it = devices.find(event.path);
        if (it == devices.end())
            return;
        bool modified = false;
        for (const auto &key : event.invalidated)
            modified |= it->remove(key) != 0;
        for (auto field = event.fields.cbegin(); field != event.fields.cend(); ++field) {
            if (it->value(field.key()) != field.value()) {
                it->insert(field.key(), field.value());
                modified = true;
            }
        }
        if (modified && phase == Phase::Active)
            publish(*it);
    }

    void update(Update event) {
        if (!session)
            return;
        if (adapter.isEmpty())
            pending.append(std::move(event));
        else
            apply(event);
    }

private slots:
    void added(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (!session || args.size() != 2)
            return;
        const auto properties = qdbus_cast<Interfaces>(args[1]).value(deviceInterface);
        if (properties.isEmpty())
            return;
        // Discard advertising payloads even while the snapshot is outstanding.
        auto fields = deviceFields(properties);
        fields.insert("Adapter", properties.value("Adapter"));
        update({Update::Added, args[0].value<QDBusObjectPath>().path(), std::move(fields), {}});
    }

    void removed(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (!session || args.size() != 2)
            return;
        const auto path = args[0].value<QDBusObjectPath>().path();
        const auto interfaces = args[1].toStringList();
        if (interfaces.contains(adapterInterface))
            update({Update::AdapterRemoved, path, {}, {}});
        if (interfaces.contains(deviceInterface))
            update({Update::Removed, path, {}, {}});
    }

    void changed(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (!session || args.size() != 3)
            return;
        const auto interface = args[0].toString();
        const auto changes = qdbus_cast<QVariantMap>(args[1]);
        if (interface == adapterInterface &&
            (!changes.value("Powered", true).toBool() ||
                (phase == Phase::Active && !changes.value("Discovering", true).toBool())))
            return update({Update::AdapterStopped, message.path(), {}, {}});
        if (interface != deviceInterface)
            return;
        auto fields = deviceFields(changes);
        const auto invalidated = args[2].toStringList();
        if (!fields.isEmpty() || !invalidated.isEmpty())
            update({Update::Changed, message.path(), std::move(fields), invalidated});
    }

public:
    explicit BluezScan(BluezDiscoverySession *target) : QObject(target), session(target) {
        qDBusRegisterMetaType<Interfaces>();
        qDBusRegisterMetaType<Objects>();
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] {
            if (!session)
                return;
            if (phase != Phase::Active)
                return fail("Bus connection timeout");
            auto *target = session;
            target->stop();
            emit target->finished();
        });
        // Collapse start/stop bursts before opening any bus connections.
        QTimer::singleShot(0, this, [this] {
            if (!session)
                return;
            deadline.start(callTimeout);
            BluezBus::open(this, [this](std::shared_ptr<BluezBus> result) {
                buses = std::move(result);
                resolveOwner();
            });
        });
    }

    void retire() {
        session = nullptr;
        pending.clear();
        deadline.stop();
        // A pending Start must outlive its UI owner to balance a late successful reply.
        setParent(QCoreApplication::instance());
        if (phase == Phase::Active)
            release();
        else if (phase != Phase::Starting)
            deleteLater();
    }
};

BluezDiscoverySession::~BluezDiscoverySession() {
    stop();
}

void BluezDiscoverySession::start() {
    if (m_scan)
        return;
    m_adapterPath.clear();
    m_owner.clear();
    m_scan = new BluezScan(this);
}

void BluezDiscoverySession::stop() {
    if (auto *scan = std::exchange(m_scan, nullptr))
        scan->retire();
}

#include "BluezDiscoverySession.moc"
#endif
