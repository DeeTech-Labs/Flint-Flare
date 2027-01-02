#pragma once
#include "PlatformClient.h"
#include <QDateTime>
#include <functional>
#include <optional>

class WatchTimeZone : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool followComputer READ followComputer WRITE setFollowComputer NOTIFY changed)
    Q_PROPERTY(QString computerOffset READ computerOffset NOTIFY changed)
    Q_PROPERTY(QString watchOffset READ watchOffset NOTIFY changed)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY changed)
    Q_PROPERTY(QString timeSource READ timeSource NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit WatchTimeZone(PlatformClient *client, std::function<QDateTime()> localTime = {});
    bool followComputer() const {
        return follow_;
    }
    void setFollowComputer(bool enabled);
    QString computerOffset() const;
    QString watchOffset() const;
    QString lastSync() const {
        return lastSync_;
    }
    QString timeSource() const {
        return timeSource_;
    }
    bool busy() const {
        return busy_;
    }
    QString error() const;
    Q_INVOKABLE QString normalizedOffset(const QString &text) const;
    Q_INVOKABLE void applyManual(const QString &text);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void refreshHistory();

signals:
    void changed();

private:
    friend class TimeZoneTests;
    PlatformClient *client_;
    std::function<QDateTime()> localTime_;
    QTimer timer_;
    QString lastSync_, timeSource_;
    uint64_t session_{}, historyRequest_{};
    bool follow_{}, busy_{}, historyDeferred_{};
    std::optional<int> computer_, confirmed_;
    flint::Error failure_{flint::Error::ok};
    std::optional<int> sample() const;
    void checkComputer();
    void read(std::optional<int> written = {}, bool afterSync = false);
    void write(int minutes);
    void finish(flint::Error error);
};
