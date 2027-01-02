#pragma once
#include "PlatformClient.h"
#include <QSet>
#include <QUrl>
class IgniteHub : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList packages READ packages NOTIFY changed)
    Q_PROPERTY(QVariantList permissions READ permissions NOTIFY changed)
    Q_PROPERTY(QString selected READ selected NOTIFY changed)
    Q_PROPERTY(QString permissionsMessage READ permissionsMessage NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool installing READ installing NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    explicit IgniteHub(PlatformClient *client);
    QVariantList packages() const {
        return packages_;
    }
    QVariantList permissions() const {
        return permissions_;
    }
    QString selected() const {
        return selected_;
    }
    QString permissionsMessage() const;
    bool busy() const {
        return operation_ != Operation::Idle;
    }
    bool installing() const {
        return operation_ == Operation::Install;
    }
    double progress() const {
        return progress_;
    }
    QString message() const {
        return message_;
    }
    Q_INVOKABLE QString permissionLabel(const QString &name) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void select(const QString &id);
    Q_INVOKABLE void install(const QUrl &path);
    Q_INVOKABLE void openComponent(const QString &id, const QString &component);
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void rollback(const QString &id);
    Q_INVOKABLE void setRole(int role, const QString &id, const QString &component);
    Q_INVOKABLE void grant(const QString &name, const QString &scope, bool enabled);
signals:
    void changed();
    void packagesChanged();
    void manageServicesRequested();

private:
    QVariantMap componentInfo(const QString &id, const QString &component) const;
    PlatformClient *client_;
    QVariantList packages_, permissions_, incoming_;
    QString selected_, message_, permissionsMessage_;
    enum class Operation { Idle, Install, PackageAction };
    Operation operation_{Operation::Idle};
    bool catalogChangedWhileBusy_{};
    double progress_{};
    QByteArray install_;
    uint32_t offset_{};
    uint64_t catalogRequest_{};
    uint64_t permissionSelection_{}, permissionRead_{};
    unsigned pendingGrants_{};
    QStringList grantErrors_;
    QSet<QString> unsavedRevocations_;
    void page(uint32_t offset, uint64_t generation);
    void chunk();
    void packageAction(flint::Method method, flint::Bytes payload);
    void result(flint::Error error);
    void catalogChanged();
    void resetPermissions();
    void permissionsRefresh();
};
