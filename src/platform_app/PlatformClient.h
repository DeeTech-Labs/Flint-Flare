#pragma once
#include "device/BleTransport.h"
#include <QDeadlineTimer>
#include <QObject>
#include <QSerialPort>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>
#include <deque>
#include <functional>
#include <flint/core.h>
#include <flint/sensor_simulation.h>
#include <memory>
#include <optional>
class PlatformClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool blePolicySupported READ blePolicySupported NOTIFY changed)
    Q_PROPERTY(bool blePolicyKnown READ blePolicyKnown NOTIFY changed)
    Q_PROPERTY(bool blePolicyBusy READ blePolicyBusy NOTIFY changed)
    Q_PROPERTY(bool bleEnabled READ bleEnabled NOTIFY changed)
    Q_PROPERTY(bool autoSyncTime READ autoSyncTime WRITE setAutoSyncTime NOTIFY changed)
    Q_PROPERTY(bool timeSyncBusy READ timeSyncBusy NOTIFY timeSyncChanged)
    Q_PROPERTY(bool timeSynced READ timeSynced NOTIFY timeSyncChanged)
    Q_PROPERTY(QString timeSyncError READ timeSyncError NOTIFY timeSyncChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool safeMode READ safeMode NOTIFY changed)
    Q_PROPERTY(QString transport READ transport NOTIFY changed)
    Q_PROPERTY(bool simulated READ simulated NOTIFY changed)
    Q_PROPERTY(int virtualBrightness READ virtualBrightness NOTIFY changed)
    Q_PROPERTY(bool virtualMuted READ virtualMuted NOTIFY changed)
    Q_PROPERTY(bool virtualLowEnergy READ virtualLowEnergy WRITE setVirtualLowEnergy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool packageBudgetKnown READ packageBudgetKnown NOTIFY changed)
    Q_PROPERTY(QVariantMap info READ info NOTIFY changed)
    Q_PROPERTY(QVariantList ports READ ports NOTIFY portsChanged)
    Q_PROPERTY(bool refreshingPorts READ refreshingPorts NOTIFY refreshingPortsChanged)
    Q_PROPERTY(bool bleScanning READ bleScanning NOTIFY changed)
    Q_PROPERTY(bool bleActive READ bleActive NOTIFY changed)
    Q_PROPERTY(bool canConfirmPairing READ canConfirmPairing NOTIFY changed)
    Q_PROPERTY(bool pairingConfirming READ pairingConfirming NOTIFY changed)
    Q_PROPERTY(QVariantList bleDevices READ bleDevices NOTIFY changed)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY changed)
    Q_PROPERTY(QString watchPairingCode READ watchPairingCode NOTIFY changed)
    Q_PROPERTY(bool localTrustChannel READ localTrustChannel NOTIFY changed)
public:
    using Callback = std::function<void(flint::Error, flint::Bytes)>;
    explicit PlatformClient(QObject *parent = nullptr);
    bool safeMode() const {
        return connected_ && safeModeGeneration_ == generation_;
    }
    bool blePolicySupported() const {
        return connected_ && (capabilities_ & flint::CapBlePolicy);
    }
    bool blePolicyKnown() const {
        return blePolicyKnown_;
    }
    bool blePolicyBusy() const {
        return blePolicyBusy_;
    }
    bool bleEnabled() const {
        return bleEnabled_;
    }
    Q_INVOKABLE void setBleEnabled(bool enabled);
    enum class OffsetStatus { Ready, Checking, Failed };
    void setOffsetStatus(OffsetStatus status);
    bool autoSyncTime() const;
    void setAutoSyncTime(bool enabled);
    bool timeSyncBusy() const {
        return preparingTimeSync() || timeSyncState_ == TimeSyncState::Queued ||
            timeSyncState_ == TimeSyncState::AwaitingUtc ||
            timeSyncState_ == TimeSyncState::Confirming;
    }
    bool timeSynced() const {
        return timeSyncState_ == TimeSyncState::Succeeded;
    }
    QString timeSyncError() const;
    bool connecting() const {
        return !closing_ && !connected_ && (serial_.isOpen() || (ble_ && ble_->active()));
    }
    bool connected() const {
        return connected_;
    }
    uint64_t capabilities() const {
        return capabilities_;
    }
    bool simulated() const {
        return bool(core_);
    }
    QString transport() const {
        return core_ ? "SIMULATOR" : ble_ && ble_->ready() ? "BLE" : serial_.isOpen() ? "USB" : "";
    }
    QString status() const {
        return status_;
    }
    QVariantMap info() const {
        return info_;
    }
    bool packageBudgetKnown() const {
        return connected_ && info_.contains("internal") && info_.contains("external");
    }
    std::optional<flint::MemoryBudget> packageBudget() const;
    QVariantList ports() const { return ports_; }
    bool refreshingPorts() const { return listingPorts_; }
    Q_INVOKABLE void refreshPorts();
    Q_INVOKABLE void connectSelectedUsb(const QVariantMap &selected);
    bool bleScanning() const { return ble_ && ble_->scanning(); }
    bool bleActive() const { return ble_ && ble_->active(); }
    bool pairingConfirming() const { return pairingConfirming_; }
    bool canConfirmPairing() const {
        return !pairingConfirming_ && localTrustChannel() && !watchPairingCode_.isEmpty() &&
            watchPairingCode_ == pairingCode();
    }
    QVariantList bleDevices() const;
    QString pairingCode() const;
    QString watchPairingCode() const {
        return watchPairingCode_;
    }
    bool localTrustChannel() const {
        return !closing_ && serial_.isOpen();
    }
    void request(flint::Method method, flint::Bytes payload, Callback callback);
    void discardCompanionSamples();
    Q_INVOKABLE QVariantMap diagnostics() const;
    flint::Core *simulator() {
        return core_.get();
    }
    flint::Error simulatorInput(flint::InputEvent event);
    Q_INVOKABLE void startSimulator();
    void startScenarioSimulator();
    int virtualBrightness() const {
        return core_ ? int(virtualBrightness_) : -1;
    }
    bool virtualMuted() const {
        return core_ && virtualMuted_;
    }
    bool virtualLowEnergy() const {
        return core_ && virtualLowEnergy_;
    }
    void setVirtualLowEnergy(bool enabled);
    Q_INVOKABLE bool setVirtualSensorAvailable(int source, bool available);
    Q_INVOKABLE bool resetVirtualSensor(int source);
    Q_INVOKABLE bool setVirtualSensorState(int source, int state);
    Q_INVOKABLE bool setVirtualSensorValue(
        int source, int channel, double x, double y = 0, double z = 0);
    Q_INVOKABLE bool advanceSimulation(int milliseconds);
    void connectUsb(const QString &port);
    Q_INVOKABLE void scanBle();
    Q_INVOKABLE void cancelBleScan();
    Q_INVOKABLE void connectBle(const QString &address);
    Q_INVOKABLE void confirmPairing(bool accepted);
    Q_INVOKABLE void disconnectDevice();
    Q_INVOKABLE void refreshInfo();
    void readInfo(std::function<void(flint::Error)> callback);
    Q_INVOKABLE void syncTime();
    Q_INVOKABLE void recover();
    Q_INVOKABLE void pairing(const QString &action);
signals:
    void changed();
    void portsChanged();
    void refreshingPortsChanged();
    void timeSyncChanged();
    void utcAccepted();
    void utcUnconfirmed();
    void ready();
    void infoReady();
    void disconnected();
    void failure(const QString &message);
    void simulationSceneChanged();
    void simulationSettingsInput();
    void simulationCatalogChanged();
    void companionState(qulonglong generation, int state, int intervalMs);

private:
    OffsetStatus offsetStatus_{OffsetStatus::Ready};
    enum class TimeSyncState {
        Idle,
        PreparingManual,
        PreparingAutomatic,
        Queued,
        AwaitingUtc,
        Confirming,
        Succeeded,
        TimedOut,
        OffsetUnconfirmed,
        InvalidReply,
        Rejected,
        RtcUnconfirmed
    };
    TimeSyncState timeSyncState_{TimeSyncState::Idle};
    flint::Error timeSyncReason_{flint::Error::ok};
    uint64_t timeSyncOperation_{};
    QTimer timeSyncTimeout_;
    QDeadlineTimer timeSyncDeadline_;
    void beginTimeSync(bool automatic);
    bool preparingTimeSync() const {
        return timeSyncState_ == TimeSyncState::PreparingManual ||
            timeSyncState_ == TimeSyncState::PreparingAutomatic;
    }
    void dispatchTimeSync();
    bool currentTimeSync(uint64_t operation);
    void expireTimeSync();
    void pollTimeStatus(uint64_t generation, uint64_t operation);
    void completeTimeSync(TimeSyncState result, flint::Error reason = flint::Error::ok);
    void resetTimeSync();
    friend struct PlatformClientTestAccess;
    struct Pending {
        flint::Frame frame;
        Callback callback;
        uint64_t queuedAt{};
        uint64_t sentAt{};
        std::optional<uint64_t> timeSync;
    };
    void enqueue(flint::Method method, flint::Bytes payload, Callback callback,
        std::optional<uint64_t> timeSync);
    void refreshBlePolicy();
    bool bleEnabled_{}, blePolicyKnown_{}, blePolicyBusy_{};
    void startPortRefresh(const QVariantMap &selected);
    static QVariantList enumeratePorts();
    std::function<QVariantList()> listPorts_ = enumeratePorts;
    QVariantList ports_;
    bool listingPorts_{};
    QSerialPort serial_;
    std::unique_ptr<BleTransport> ble_;
    QTimer timeout_;
    QTimer pairingPoll_;
    QTimer simulationTick_;
    QTimer closeTimeout_;
    QTimer installTimeout_;
    std::function<void()> afterClose_;
    bool closing_{};
    bool finishingDisconnect_{};
    uint32_t closeId_{};
    uint64_t closeConfirmed_{}, closeTimeouts_{};
    QString watchPairingCode_;
    bool pairingConfirming_{};
    flint::FrameParser parser_;
    flint::FrameParser usbParser_;
    std::deque<Pending> queue_;
    std::unique_ptr<Pending> pending_;
    std::unique_ptr<Pending> installPending_;
    uint32_t nextId_{};
    uint64_t generation_{};
    uint64_t capabilities_{};
    std::optional<uint64_t> safeModeGeneration_;
    uint64_t requests_{}, requestErrors_{}, queueRejected_{}, queuePeak_{}, rxBytes_{}, txBytes_{},
        timeouts_{}, maxQueueMs_{}, maxRequestMs_{};
    std::unique_ptr<flint::sensors::Simulation> sensorSimulation_;
    std::array<std::array<flint::sensors::Vector3, 6>, 4> virtualValues_{};
    uint64_t simulationOffset_{};
    bool settingsInputPending_{};
    unsigned virtualBrightness_{};
    bool virtualMuted_{}, virtualLowEnergy_{};
    std::unique_ptr<flint::Core> core_;
    uint64_t simulationNow() const;
    std::unique_ptr<QTemporaryDir> simulation_;
    flint::Session session_{true, false, 1};
    bool connected_{};
    QString status_{"Отключено"};
    QVariantMap info_;
    void sendNext();
    void receive(const QByteArray &bytes, bool usb = false);
    void handshake();
    void fail(const QString &message);
    void ensureBle();
    void scheduleSimulation();
    void tickSimulation();
    void drainSimulationEvents();
    void resetConnection(std::function<void()> afterClose = {});
    void finishDisconnect(std::optional<QString> error = std::nullopt);
    void startSimulatorNow(bool scenario);
    void openUsb(const QString &port);
    bool beginTransportHandoff();
    void openBle(const QString &address);
};
QString platformError(flint::Error error);
