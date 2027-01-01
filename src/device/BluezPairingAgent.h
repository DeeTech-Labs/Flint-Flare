#pragma once
#ifdef FLINT_BLUEZ_DBUS
#include <QBluetoothAddress>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QTimer>
#include <memory>

struct BluezBus;

// A single-use agent. The registration and Pair must use the same D-Bus sender.
class BluezPairingAgent final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.Agent1")
public:
    BluezPairingAgent(const QString &owner, const QString &adapter,
        const QBluetoothAddress &address, QObject *parent = nullptr);
    ~BluezPairingAgent() override;
    void start();
    void stop();
    QString confirmation() const {
        return m_confirmation;
    }
    void confirm(bool accepted);

signals:
    void confirmationChanged();
    void paired(const std::shared_ptr<BluezBus> &bus, bool ownsLink);
    void failed();

public slots:
    Q_SCRIPTABLE void Release();
    Q_SCRIPTABLE void Cancel();
    Q_SCRIPTABLE QString RequestPinCode(const QDBusObjectPath &) {
        reject();
        return {};
    }
    Q_SCRIPTABLE uint RequestPasskey(const QDBusObjectPath &) {
        reject();
        return 0;
    }
    Q_SCRIPTABLE void RequestConfirmation(const QDBusObjectPath &device, uint passkey);
    Q_SCRIPTABLE void DisplayPinCode(const QDBusObjectPath &, const QString &) {
        reject();
    }
    Q_SCRIPTABLE void DisplayPasskey(const QDBusObjectPath &, uint, ushort) {
        reject();
    }
    Q_SCRIPTABLE void RequestAuthorization(const QDBusObjectPath &) {
        reject();
    }
    Q_SCRIPTABLE void AuthorizeService(const QDBusObjectPath &device, const QString &uuid);

private:
    enum class Phase {
        Idle,
        Opening,
        Checking,
        Registering,
        Pairing,
        Verifying,
        Released,
        Stopped
    };
    using Next = void (BluezPairingAgent::*)(const QDBusMessage &);
    void request(const QDBusMessage &message, Next next, int timeout = 3000);
    void ownerResolved(const QDBusMessage &reply);
    void readDevice();
    void checked(const QDBusMessage &reply);
    void registered(const QDBusMessage &reply);
    void pairFinished(const QDBusMessage &reply);
    void fail();
    bool fromBluez() const;
    void reject();
    bool answer(bool accepted);

    const QString m_owner, m_adapter, m_device, m_path;
    const QBluetoothAddress m_address;
    Phase m_phase = Phase::Idle;
    std::shared_ptr<BluezBus> m_bus;
    QObject *const m_requests = new QObject(this);
    QTimer m_timer;
    QString m_confirmation;
    QDBusMessage m_pending;
    bool m_accepted = false;
    bool m_openedLink = false;
};
#endif
