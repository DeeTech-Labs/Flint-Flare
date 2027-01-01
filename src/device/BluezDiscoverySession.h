#pragma once
#ifdef FLINT_BLUEZ_DBUS
#include <QBluetoothDeviceInfo>
#include <QObject>

class BluezScan;

// A separate D-Bus caller owns each scan. Retired callers cannot release a newer scan.
class BluezDiscoverySession : public QObject {
    Q_OBJECT
public:
    ~BluezDiscoverySession() override;
    void start();
    void stop();
    bool scanning() const {
        return m_scan != nullptr;
    }
    QString owner() const {
        return m_owner;
    }
    QString adapterPath() const {
        return m_adapterPath;
    }

signals:
    void discovered(const QBluetoothDeviceInfo &device);
    void finished();
    void failed();

private:
    friend class BluezScan;
    BluezScan *m_scan = nullptr;
    QString m_owner, m_adapterPath;
};
#endif
