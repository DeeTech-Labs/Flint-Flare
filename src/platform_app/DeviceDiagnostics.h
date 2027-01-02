#pragma once
#include "PlatformClient.h"

class DeviceDiagnostics final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY changed)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)
public:
    explicit DeviceDiagnostics(PlatformClient *client);
    bool busy() const {
        return busy_;
    }
    bool failed() const {
        return error_ != flint::Error::ok;
    }
    QVariantMap snapshot() const {
        return snapshot_;
    }
    Q_INVOKABLE QString errorText() const;
    Q_INVOKABLE void refresh();

signals:
    void changed();

private:
    PlatformClient *client_;
    QVariantMap snapshot_;
    bool busy_{};
    flint::Error error_{flint::Error::ok};
};
