#include "BleTransport.h"
#include <QLowEnergyDescriptor>
#include <utility>

namespace {
const QBluetoothUuid serviceUuid(QStringLiteral("e7f10001-7a1e-4b5c-9d2f-46544c494e54"));
#ifndef FLINT_BLUEZ_DBUS
const QBluetoothUuid rxUuid(QStringLiteral("e7f10002-7a1e-4b5c-9d2f-46544c494e54"));
const QBluetoothUuid txUuid(QStringLiteral("e7f10003-7a1e-4b5c-9d2f-46544c494e54"));
#endif
QString key(const QBluetoothDeviceInfo& device) {
    return device.deviceUuid().isNull() ? device.address().toString() : device.deviceUuid().toString();
}
}
BleTransport::BleTransport(QObject* parent) : QObject(parent) {
#ifdef FLINT_BLUEZ_DBUS
    connect(&m_bluezDiscovery, &BluezDiscoverySession::discovered, this, &BleTransport::rememberDevice);
    connect(&m_bluezDiscovery, &BluezDiscoverySession::finished, this, &BleTransport::devicesChanged);
    connect(&m_bluezDiscovery, &BluezDiscoverySession::failed, this, [this] {
        emit devicesChanged();
        emit scanError(tr("Bluetooth scan failed. Check that Bluetooth is on and try again."));
    });
#endif

    // An application reply can arrive before the final characteristicWritten signal.
    // The request timeout no longer protects the transport once the reply is delivered.
    m_writeAck.setSingleShot(true);
    m_writeAck.setInterval(30000);
    connect(&m_writeAck, &QTimer::timeout, this, [this] {
#ifdef FLINT_BLUEZ_DBUS
        if (m_gatt) close();
#endif
        emit error(tr("Bluetooth write acknowledgement timed out."));
    });
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(30000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
#ifdef FLINT_BLUEZ_DBUS
        if (m_pairingAgent || m_gatt) {
            const auto generation = m_generation;
            close();
            if (m_generation != generation + 1) return;
        }
#endif
        emit error(tr("Bluetooth connection timed out."));
    });
}
bool BleTransport::active() const {
#ifdef FLINT_BLUEZ_DBUS
    return m_pairingAgent || m_gatt;
#else
    return m_controller != nullptr;
#endif
}

QString BleTransport::pairingCode() const {
#ifdef FLINT_BLUEZ_DBUS
    if (m_pairingAgent) return m_pairingAgent->confirmation();
#endif
    return {};
}

void BleTransport::confirmPairing(bool accepted) {
#ifdef FLINT_BLUEZ_DBUS
    if (m_pairingAgent) m_pairingAgent->confirm(accepted);
#else
    Q_UNUSED(accepted);
#endif
}

bool BleTransport::scanning() const {
#ifdef FLINT_BLUEZ_DBUS
    return m_bluezDiscovery.scanning();
#else
    return m_discovery && m_discovery->isActive();
#endif
}

void BleTransport::rememberDevice(const QBluetoothDeviceInfo &info) {
    if (!isCandidate(info)) return;
    for (auto& device : m_devices) {
        if (key(device) == key(info)) { device = info; emit devicesChanged(); return; }
    }
    m_devices.append(info);
    emit devicesChanged();
}

#ifndef FLINT_BLUEZ_DBUS
void BleTransport::ensureDiscovery() {
    if (m_discovery) return;
    m_discovery = new QBluetoothDeviceDiscoveryAgent(this);
    m_discovery->setLowEnergyDiscoveryTimeout(12000);
    connect(m_discovery, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered, this, &BleTransport::rememberDevice);
    connect(m_discovery, &QBluetoothDeviceDiscoveryAgent::deviceUpdated, this,
            [this](const QBluetoothDeviceInfo& info, QBluetoothDeviceInfo::Fields) { rememberDevice(info); });
    connect(m_discovery, &QBluetoothDeviceDiscoveryAgent::finished, this, [this] {
        for (const auto& device : m_discovery->discoveredDevices()) rememberDevice(device);
        emit devicesChanged();
    });
    connect(m_discovery, &QBluetoothDeviceDiscoveryAgent::canceled, this, &BleTransport::devicesChanged);
    connect(m_discovery, &QBluetoothDeviceDiscoveryAgent::errorOccurred, this,
            [this] { emit devicesChanged(); emit scanError(m_discovery->errorString()); });
}
#endif

bool BleTransport::isCandidate(const QBluetoothDeviceInfo& info) {
    const auto services = info.serviceUuids();
    // BlueZ may deliver the scan-response name before its service UUID list.
    // Named candidates still pass service/characteristic validation on connection.
    const bool namedCandidate = services.isEmpty() && info.name() == QStringLiteral("FlinT Spark");
    return (info.coreConfigurations() & QBluetoothDeviceInfo::LowEnergyCoreConfiguration)
        && (services.contains(serviceUuid) || namedCandidate);
}
QVariantList BleTransport::devices() const {
    QVariantList result;
    for (const auto& device : m_devices)
        result.append(QVariantMap{{"path", key(device)}, {"label", device.name() + " · " + key(device)}});
    return result;
}
void BleTransport::scan() {
    if (active() || scanning()) return;
    m_devices.clear();
#ifdef FLINT_BLUEZ_DBUS
    m_bluezDiscovery.start();
#else
    ensureDiscovery();
    m_discovery->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
#endif
    emit devicesChanged();
}
void BleTransport::cancelScan() {
    if (!scanning()) return;
#ifdef FLINT_BLUEZ_DBUS
    m_bluezDiscovery.stop();
    emit devicesChanged();
#else
    m_discovery->stop();
#endif
}

void BleTransport::open(const QString& id) {
    // Closing a pending code dialog can synchronously trigger another request.
    const auto nextGeneration = m_generation + 1;
    close();
    if (m_generation != nextGeneration) return;
    for (const auto& device : m_devices) {
        if (key(device) != id) continue;
        m_timeout.start();
#ifdef FLINT_BLUEZ_DBUS
        const auto generation = m_generation;
        auto *agent = new BluezPairingAgent(m_bluezDiscovery.owner(),
            m_bluezDiscovery.adapterPath(), device.address(), this);
        m_pairingAgent = agent;
        connect(agent, &BluezPairingAgent::confirmationChanged, this, &BleTransport::pairingCodeChanged);
        connect(agent, &BluezPairingAgent::paired, this,
            [this, agent, generation, device](const std::shared_ptr<BluezBus> &bus, bool ownsLink) {
            if (generation != m_generation || agent != m_pairingAgent) return;
            m_pairingAgent = nullptr;
            agent->deleteLater();
            connectGatt(device, bus, ownsLink);
        });
        connect(agent, &BluezPairingAgent::failed, this, [this, agent, generation] {
            if (generation != m_generation || agent != m_pairingAgent) return;
            m_pairingAgent = nullptr;
            agent->deleteLater();
            m_timeout.stop();
            emit error(tr("Bluetooth pairing failed. Try again and verify the codes over USB."));
        });
        agent->start();
#else
        connectGatt(device);
#endif
        return;
    }
    emit error(tr("Scan again and select a FlinT Bluetooth device."));
}

#ifdef FLINT_BLUEZ_DBUS
void BleTransport::connectGatt(const QBluetoothDeviceInfo &device,
    const std::shared_ptr<BluezBus> &bus, bool ownsLink) {
    const auto generation = m_generation;
    auto *gatt = new BluezGattSession(bus, m_bluezDiscovery.owner(),
        m_bluezDiscovery.adapterPath(), device.address(), ownsLink, this);
    m_gatt = gatt;
    connect(gatt, &BluezGattSession::ready, this, [this, generation] {
        if (generation != m_generation) return;
        m_timeout.stop();
        m_ready = true;
        emit readyChanged();
    });
    connect(gatt, &BluezGattSession::received, this, &BleTransport::received);
    connect(gatt, &BluezGattSession::written, this, &BleTransport::acknowledgeWrite);
    connect(gatt, &BluezGattSession::failed, this,
        [this, generation](BluezGattSession::Failure reason) {
            if (generation != m_generation) return;
            close();
            using Failure = BluezGattSession::Failure;
            switch (reason) {
            case Failure::Disconnected: emit error(tr("Bluetooth device disconnected.")); break;
            case Failure::MissingService: emit error(tr("FlinT Bluetooth service is missing.")); break;
            case Failure::Incompatible: emit error(tr("Incompatible FlinT Bluetooth characteristics.")); break;
            case Failure::Exchange: emit error(tr("Bluetooth service exchange failed.")); break;
            }
        });
    gatt->start();
}
#else
void BleTransport::connectGatt(const QBluetoothDeviceInfo &device) {
    const auto generation = m_generation;
    m_controller = QLowEnergyController::createCentral(device, this);
#ifdef Q_OS_LINUX
    // FlinT firmware advertises its public ESP32 identity (privacy disabled).
    // Without CAP_NET_ADMIN, Qt cannot infer this and defaults to RandomAddress.
    m_controller->setRemoteAddressType(QLowEnergyController::PublicAddress);
#endif
    connect(m_controller, &QLowEnergyController::connected, this, [this,generation] { if (generation == m_generation && m_controller) m_controller->discoverServices(); });
    connect(m_controller, &QLowEnergyController::discoveryFinished, this, [this,generation] { if (generation == m_generation && m_controller) discoverService(); });
    connect(m_controller, &QLowEnergyController::disconnected, this, [this,generation] { if (generation == m_generation) emit error(tr("Bluetooth device disconnected.")); });
    connect(m_controller, &QLowEnergyController::errorOccurred, this, [this,generation] { if (generation == m_generation && m_controller) emit error(m_controller->errorString()); });
    m_controller->connectToDevice();
}

void BleTransport::discoverService() {
    const auto generation = m_generation;
    m_service = m_controller->createServiceObject(serviceUuid, this);
    if (!m_service) { emit error(tr("FlinT Bluetooth service is missing.")); return; }
    connect(m_service, &QLowEnergyService::stateChanged, this, [this,generation](QLowEnergyService::ServiceState state) {
        if (generation != m_generation) return;
        if (state == QLowEnergyService::RemoteServiceDiscovered) subscribe();
    });
    connect(m_service, &QLowEnergyService::errorOccurred, this, [this,generation] { if (generation == m_generation) emit error(tr("Bluetooth service exchange failed.")); });
    connect(m_service, &QLowEnergyService::characteristicChanged, this,
            [this,generation](const QLowEnergyCharacteristic& characteristic, const QByteArray& bytes) {
        if (generation != m_generation) return;
        if (characteristic == m_tx) emit received(bytes);
    });
    connect(m_service, &QLowEnergyService::descriptorWritten, this,
            [this,generation](const QLowEnergyDescriptor& descriptor, const QByteArray& value) {
        if (generation != m_generation) return;
        if (descriptor == m_tx.clientCharacteristicConfiguration() && value == QByteArray::fromHex("0200")) {
            m_ready = true;
            m_timeout.stop();
            emit readyChanged();
        }
    });
    connect(m_service, &QLowEnergyService::characteristicWritten, this,
            [this,generation](const QLowEnergyCharacteristic& characteristic, const QByteArray&) {
        if (generation != m_generation) return;
        if (characteristic == m_rx) acknowledgeWrite();
    });
    m_service->discoverDetails();
}
void BleTransport::subscribe() {
    m_rx = m_service->characteristic(rxUuid);
    m_tx = m_service->characteristic(txUuid);
    const auto descriptor = m_tx.clientCharacteristicConfiguration();
    if (!m_rx.isValid() || !(m_rx.properties() & QLowEnergyCharacteristic::Write)
        || !m_tx.isValid() || !(m_tx.properties() & QLowEnergyCharacteristic::Indicate)
        || !descriptor.isValid()) {
        emit error(tr("Incompatible FlinT Bluetooth characteristics.")); return;
    }
    m_service->writeDescriptor(descriptor, QByteArray::fromHex("0200"));
}
#endif
bool BleTransport::write(const QByteArray& frame) {
    if (!canWrite() || frame.size() > 4116) return false;
    m_outgoing = frame;
    writeNext();
    return true;
}
void BleTransport::acknowledgeWrite() {
    if (!m_writeAck.isActive()) return;
    m_writeAck.stop();
    if (m_outgoing.isEmpty()) emit writable();
    else writeNext();
}
void BleTransport::writeNext() {
    if (m_writeAck.isActive() || m_outgoing.isEmpty() || !m_ready) return;
    const auto chunk = m_outgoing.left(20);
    m_outgoing.remove(0, chunk.size());
    m_writeAck.start();
#ifdef FLINT_BLUEZ_DBUS
    m_gatt->write(chunk);
#else
    m_service->writeCharacteristic(m_rx, chunk, QLowEnergyService::WriteWithResponse);
#endif
}
void BleTransport::close() {
    ++m_generation;
    m_outgoing.clear();
    m_writeAck.stop();
    m_timeout.stop();
#ifdef FLINT_BLUEZ_DBUS
    m_bluezDiscovery.stop();
#else
    if (m_discovery) m_discovery->stop();
#endif
    m_ready = false;

#ifdef FLINT_BLUEZ_DBUS
    if (auto *gatt = std::exchange(m_gatt, nullptr)) {
        gatt->disconnect(this);
        gatt->stop();
        gatt->deleteLater();
    }
    if (auto *agent = std::exchange(m_pairingAgent, nullptr)) {
        const bool pending = !agent->confirmation().isEmpty();
        agent->disconnect(this);
        agent->deleteLater();
        agent->stop();
        if (pending) emit pairingCodeChanged();
    }
#else
    if (m_service) { m_service->disconnect(this); m_service->deleteLater(); m_service = nullptr; }
    if (m_controller) {
        auto* controller = m_controller;
        m_controller = nullptr;
        controller->disconnect(this);
        connect(controller,&QLowEnergyController::disconnected,controller,&QObject::deleteLater);
        controller->disconnectFromDevice();
        if (controller->state() == QLowEnergyController::UnconnectedState) controller->deleteLater();
        else QTimer::singleShot(3000,controller,&QObject::deleteLater);
    }
    m_rx = {}; m_tx = {};
#endif
}
