#pragma once
#ifdef FLINT_BLUEZ_DBUS
#include <QBluetoothAddress>
#include <QDBusMessage>
#include <QObject>
#include <QVariantMap>
#include <memory>

struct BluezBus;

// One GATT session per verified peer. All calls use the private sender that
// verified the pairing, including notification subscription and cleanup.
class BluezGattSession final : public QObject {
    Q_OBJECT
public:
    enum class Failure { Disconnected, MissingService, Incompatible, Exchange };
    BluezGattSession(std::shared_ptr<BluezBus> bus, const QString &owner, const QString &adapter,
        const QBluetoothAddress &address, bool ownsLink, QObject *parent);
    ~BluezGattSession() override;
    void start();
    void write(const QByteArray &bytes);
    void stop();

signals:
    void ready();
    void received(const QByteArray &bytes);
    void written();
    void failed(Failure reason);

private slots:
    void changed(const QDBusMessage &message);
    void removed(const QDBusMessage &message);

private:
    enum class Phase {
        Idle,
        Checking,
        Connecting,
        Refreshing,
        Resolving,
        Discovering,
        Subscribing,
        Ready,
        Stopped
    };
    using Next = void (BluezGattSession::*)(const QDBusMessage &);
    void request(const QDBusMessage &message, Next next, int timeout = 3000);
    void readDevice();
    bool matches(const QVariantMap &properties) const;
    void checked(const QDBusMessage &reply);
    void connected(const QDBusMessage &reply);
    void discover();
    void discovered(const QDBusMessage &reply);
    void subscribed(const QDBusMessage &reply);
    void acknowledged(const QDBusMessage &reply);
    void fail(Failure reason = Failure::Exchange);

    std::shared_ptr<BluezBus> m_bus;
    const QString m_owner, m_adapter, m_device;
    const QBluetoothAddress m_address;
    QString m_service, m_rx, m_tx, m_cccd;
    Phase m_phase = Phase::Idle;
    QVariantMap m_updates;
    bool m_ownsLink;
};
#endif
