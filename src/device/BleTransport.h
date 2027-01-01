#pragma once
#include <cstdint>
#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothAddress>
#include "BluezDiscoverySession.h"
#include "BluezPairingAgent.h"
#include "BluezGattSession.h"
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QTimer>
#include <QVariantList>

// GATT lifecycle lives here; DeviceSession owns the shared command protocol.
class BleTransport : public QObject {
    Q_OBJECT
public:
    explicit BleTransport(QObject* parent = nullptr);
    ~BleTransport() override { close(); }
    static bool isCandidate(const QBluetoothDeviceInfo& info);
    QVariantList devices() const;
    bool scanning() const;
    bool active() const;
    bool ready() const { return m_ready; }
    QString pairingCode() const;
    void confirmPairing(bool accepted);
    void scan();
    void cancelScan();
    void open(const QString& id);
    void close();
    bool write(const QByteArray& frame);
    bool canWrite() const { return m_ready && !m_writeAck.isActive() && m_outgoing.isEmpty(); }
signals:
    void pairingCodeChanged();
    void devicesChanged();
    void readyChanged();
    void writable();
    void received(const QByteArray& bytes);
    void scanError(const QString& message);
    void error(const QString& message);
private:
    void rememberDevice(const QBluetoothDeviceInfo &info);
#ifdef FLINT_BLUEZ_DBUS
    void connectGatt(const QBluetoothDeviceInfo &device, const std::shared_ptr<BluezBus> &bus, bool ownsLink);
#else
    void ensureDiscovery();
    void connectGatt(const QBluetoothDeviceInfo &device);
    void discoverService();
    void subscribe();
#endif
    void writeNext();
    uint64_t m_generation = 0;
    QByteArray m_outgoing;
    friend struct BleTransportTestAccess;
    void acknowledgeWrite();
    QTimer m_writeAck;
#ifdef FLINT_BLUEZ_DBUS
    BluezGattSession *m_gatt = nullptr;
    BluezPairingAgent *m_pairingAgent = nullptr;
    BluezDiscoverySession m_bluezDiscovery;
#else
    QBluetoothDeviceDiscoveryAgent* m_discovery = nullptr;
    QLowEnergyController* m_controller = nullptr;
    QLowEnergyService* m_service = nullptr;
    QLowEnergyCharacteristic m_rx;
    QLowEnergyCharacteristic m_tx;
#endif
    QList<QBluetoothDeviceInfo> m_devices;
    QTimer m_timeout;
    bool m_ready = false;
};
