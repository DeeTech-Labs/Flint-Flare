#include "BluezDiscoverySession.h"
#ifdef FLINT_BLUEZ_DBUS
#include <QBluetoothAddress>
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>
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

// connectToBus includes the initial bus handshake. Keep even that off the GUI thread.
// Dropping the private connection also releases the caller if BlueZ never replies.
struct Buses {
    QDBusConnection peer = QDBusConnection::systemBus();
    QString name = "flare-discovery-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QDBusConnection scan = QDBusConnection::connectToBus(QDBusConnection::SystemBus, name);
    ~Buses() {
        QDBusConnection::disconnectFromBus(name);
    }
};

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
    std::shared_ptr<Buses> buses;
    QString owner, adapter;
    QMap<QString, QVariantMap> devices;
    enum class Phase { Preparing, Starting, Active, Stopping };
    Phase phase = Phase::Preparing;
    QTimer deadline;

    template <typename Callback> void request(const QDBusMessage &message, Callback callback) {
        auto *watcher =
            new QDBusPendingCallWatcher(buses->scan.asyncCall(message, callTimeout), this);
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
        if (!buses->scan.isConnected())
            return fail(buses->scan.lastError().name());
        auto *service = new QDBusServiceWatcher(
            "org.bluez", buses->scan, QDBusServiceWatcher::WatchForOwnerChange, this);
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
                auto &bus = buses->scan;
                if (!bus.connect(owner, "/", managerInterface, "InterfacesAdded", this,
                        SLOT(added(QDBusMessage))) ||
                    !bus.connect(owner, "/", managerInterface, "InterfacesRemoved", this,
                        SLOT(removed(QDBusMessage))) ||
                    !bus.connect(owner, {}, propertiesInterface, "PropertiesChanged", this,
                        SLOT(changed(QDBusMessage))))
                    return fail("Cannot subscribe to BlueZ");
                for (auto it = objects.cbegin(); it != objects.cend(); ++it)
                    remember(it.key().path(), it.value().value(deviceInterface));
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
        session->m_peerBus = buses->peer;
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
        // Do not retain arbitrary advertising payloads for the lifetime of a scan.
        QVariantMap fields;
        for (const auto key : {"Name", "Alias", "UUIDs", "Class", "Appearance", "Address"})
            if (properties.contains(key))
                fields.insert(key, properties.value(key));
        devices.insert(path, fields);
        if (phase == Phase::Active)
            publish(properties);
    }

private slots:
    void added(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (session && args.size() == 2)
            remember(args[0].value<QDBusObjectPath>().path(),
                qdbus_cast<Interfaces>(args[1]).value(deviceInterface));
    }

    void removed(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (!session || args.size() != 2)
            return;
        const auto path = args[0].value<QDBusObjectPath>().path();
        if (path == adapter && args[1].toStringList().contains(adapterInterface))
            return fail("Adapter removed");
        if (args[1].toStringList().contains(deviceInterface))
            devices.remove(path);
    }

    void changed(const QDBusMessage &message) {
        const auto args = message.arguments();
        if (!session || args.size() != 3)
            return;
        const auto changes = qdbus_cast<QVariantMap>(args[1]);
        if (message.path() == adapter && args[0].toString() == adapterInterface &&
            (!changes.value("Powered", true).toBool() ||
                (phase == Phase::Active && !changes.value("Discovering", true).toBool())))
            return fail("Adapter stopped discovery");
        auto it = devices.find(message.path());
        if (it == devices.end() || args[0].toString() != deviceInterface)
            return;
        bool modified = false;
        for (const auto key : {"Name", "Alias", "UUIDs", "Class", "Appearance", "Address"}) {
            if (args[2].toStringList().contains(key))
                modified |= it->remove(key) != 0;
            if (changes.contains(key) && it->value(key) != changes.value(key)) {
                it->insert(key, changes.value(key));
                modified = true;
            }
        }
        if (modified && phase == Phase::Active)
            publish(*it);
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
            auto *watcher = new QFutureWatcher<std::shared_ptr<Buses>>(this);
            connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
                buses = watcher->result();
                watcher->deleteLater();
                resolveOwner();
            });
            auto promise = std::make_shared<QPromise<std::shared_ptr<Buses>>>();
            watcher->setFuture(promise->future());
            QThreadPool::globalInstance()->start([promise] {
                promise->start();
                promise->addResult(std::make_shared<Buses>());
                promise->finish();
            });
        });
    }

    void retire() {
        session = nullptr;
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
    m_peerBus.reset();
    m_scan = new BluezScan(this);
}

void BluezDiscoverySession::stop() {
    if (auto *scan = std::exchange(m_scan, nullptr))
        scan->retire();
}

void BluezDiscoverySession::disconnectPeer(const QBluetoothAddress &address) {
    if (!m_peerBus || address.isNull())
        return;
    auto path = m_adapterPath + "/dev_" + address.toString().replace(':', '_');
    if (!m_peerBus->send(method(m_owner, path, deviceInterface, "Disconnect")))
        qWarning() << "Cannot queue BlueZ disconnect";
}

#include "BluezDiscoverySession.moc"
#endif
