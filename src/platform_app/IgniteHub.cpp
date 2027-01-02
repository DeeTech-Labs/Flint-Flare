#include "IgniteHub.h"
#include <flint/icons.h>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryFile>
#include <algorithm>
#include <utility>
IgniteHub::IgniteHub(PlatformClient *client) : client_(client) {
    connect(client, &PlatformClient::ready, this, &IgniteHub::refresh);
    connect(client, &PlatformClient::simulationCatalogChanged, this, &IgniteHub::catalogChanged);
    connect(client, &PlatformClient::disconnected, this, [this] {
        operation_ = Operation::Idle;
        catalogChangedWhileBusy_ = false;
        ++catalogRequest_;
        message_.clear();
        install_.clear();
        offset_ = 0;
        progress_ = 0;
        packages_.clear();
        unsavedRevocations_.clear();
        selected_.clear();
        resetPermissions();
        emit changed();
    });
}
QString IgniteHub::permissionLabel(const QString &name) const {
    if (name == QLatin1String("app.background.execute"))
        return tr("Background execution");
    if (name == QLatin1String("app.background.autostart"))
        return tr("Start automatically");
    if (name == QLatin1String("sensors.motion"))
        return tr("Motion sensor");
    if (name == QLatin1String("sensors.ambient_light"))
        return tr("Ambient light");
    if (name == QLatin1String("sensors.temperature"))
        return tr("Temperature");
    if (name == QLatin1String("sensors.pressure"))
        return tr("Atmospheric pressure");
    if (name == QLatin1String("sensors.humidity"))
        return tr("Humidity");
    if (name == QLatin1String("system.power.status"))
        return tr("Battery and power status");
    if (name == QLatin1String("audio.play"))
        return tr("Audio playback");
    if (name == QLatin1String("ui.brightness"))
        return tr("Display brightness");
    return name;
}
void IgniteHub::result(flint::Error e) {
    operation_ = Operation::Idle;
    install_.clear();
    offset_ = 0;
    message_ = platformError(e);
    emit changed();
    if (e == flint::Error::ok || catalogChangedWhileBusy_)
        catalogChanged();
}
void IgniteHub::catalogChanged() {
    if (busy()) {
        catalogChangedWhileBusy_ = true;
        return;
    }
    catalogChangedWhileBusy_ = false;
    refresh();
    client_->refreshInfo();
    emit packagesChanged();
}
void IgniteHub::refresh() {
    if (!client_->connected() || busy())
        return;
    incoming_.clear();
    page(0, ++catalogRequest_);
}
void IgniteHub::page(uint32_t offset, uint64_t generation) {
    flint::Writer w;
    w.n(offset);
    client_->request(
        flint::Method::packages, w.data, [this, offset, generation](auto error, auto bytes) {
            if (generation != catalogRequest_)
                return;
            if (error != flint::Error::ok) {
                message_ = platformError(error);
                emit changed();
                return;
            }
            flint::Reader r{bytes};
            auto total = r.n(), count = r.n(2);
            if (total > 100000 || count > 128) {
                message_ = "Некорректный реестр";
                emit changed();
                return;
            }
            for (unsigned i = 0; i < count; ++i) {
                QVariantMap p;
                flint::Installed installed;
                installed.manifest.id = r.text(64);
                p["id"] = QString::fromStdString(installed.manifest.id);
                p["name"] = QString::fromStdString(r.text(96));
                p["publisher"] = QString::fromStdString(r.text(64));
                p["version"] = qulonglong(r.n());
                installed.factory = bool(r.n(1));
                p["factory"] = installed.factory;
                auto componentCount = r.n(2);
                if (componentCount > 32) {
                    message_ = "Некорректный компонент";
                    emit changed();
                    return;
                }
                QVariantList components;
                for (unsigned j = 0; j < componentCount; ++j) {
                    QVariantMap c;
                    flint::ComponentInfo component;
                    component.id = r.text(64);
                    component.type = flint::Component(r.n(2));
                    component.role = flint::Role(r.n(1));
                    c["id"] = QString::fromStdString(component.id);
                    c["type"] = int(component.type);
                    c["service"] = component.type == flint::Component::service;
                    const auto &id = installed.manifest.id;
                    c["safeModeAllowed"] = installed.factory &&
                        ((component.id == "main" &&
                             (id == "system.settings" || id == "system.clock")) ||
                            (id == "system.locale" && component.id == "en") ||
                            (id == "system.locale-ru" && component.id == "ru"));
                    c["role"] = int(component.role);
                    c["canSetClock"] = component.type == flint::Component::watchface &&
                        component.role == flint::Role::clock;
                    // Keep every component in the catalog. Internal factory screens need
                    // Core context, but the launcher itself can also open directly in Hub.
                    c["canOpen"] = !installed.factory ||
                        (id == "system.launcher"
                                ? component.id == "main" && component.role == flint::Role::launcher
                                : component.type != flint::Component::app ||
                                    flint::launcherApp(installed, component));
                    components.append(c);
                }
                p["components"] = components;
                incoming_.append(p);
            }
            if (!r.done() || (!count && offset < total)) {
                message_ = "Некорректный реестр";
                emit changed();
                return;
            }
            if (offset + count < total) {
                page(offset + count, generation);
                return;
            }
            packages_ = incoming_;
            if (!std::any_of(packages_.cbegin(), packages_.cend(), [this](const auto &entry) {
                    return entry.toMap().value("id").toString() == selected_;
                })) {
                selected_.clear();
                resetPermissions();
            }
            emit changed();
            if (!selected_.isEmpty())
                permissionsRefresh();
        });
}
QString IgniteHub::permissionsMessage() const {
    if (!unsavedRevocations_.contains(selected_))
        return permissionsMessage_;
    const auto warning = tr("Could not save the revocation. Access may return after a restart.");
    return permissionsMessage_.isEmpty() ? warning : warning + '\n' + permissionsMessage_;
}
void IgniteHub::resetPermissions() {
    ++permissionSelection_;
    ++permissionRead_;
    pendingGrants_ = 0;
    grantErrors_.clear();
    permissions_.clear();
    permissionsMessage_.clear();
}
void IgniteHub::select(const QString &id) {
    selected_ = id;
    resetPermissions();
    emit changed();
    permissionsRefresh();
}
void IgniteHub::permissionsRefresh() {
    if (!client_->connected() || selected_.isEmpty() || pendingGrants_)
        return;
    auto selected = selected_;
    const auto generation = ++permissionRead_;
    flint::Writer w;
    w.text(selected.toStdString());
    client_->request(flint::Method::permissions_get, w.data,
        [this, selected, generation](auto error, auto bytes) {
            if (generation != permissionRead_ || selected != selected_)
                return;
            const auto readFailed = [this](flint::Error readError) {
                permissions_.clear();
                if (grantErrors_.isEmpty())
                    permissionsMessage_ = platformError(readError);
                emit changed();
            };
            if (error != flint::Error::ok) {
                readFailed(error);
                return;
            }
            flint::Reader r{bytes};
            const auto count = r.n(2);
            if (count > 64) {
                readFailed(flint::Error::invalid_argument);
                return;
            }
            QVariantList result;
            for (unsigned i = 0; i < count; ++i) {
                QVariantMap p;
                p["name"] = QString::fromStdString(r.text(80));
                p["scope"] = QString::fromStdString(r.text(192));
                p["access"] = int(r.n(1));
                p["enabled"] = bool(r.n(1));
                result.append(p);
            }
            if (!r.done()) {
                readFailed(flint::Error::invalid_argument);
                return;
            }
            permissions_ = std::move(result);
            emit changed();
        });
}
void IgniteHub::grant(const QString &name, const QString &scope, bool enabled) {
    if (!client_->connected() || selected_.isEmpty())
        return;
    // Writes belong to the selection. A new read must never invalidate a write result.
    const auto selection = permissionSelection_;
    ++permissionRead_;
    if (pendingGrants_++ == 0) {
        grantErrors_.clear();
        permissionsMessage_.clear();
    }
    flint::Writer w;
    w.text(selected_.toStdString());
    w.text(name.toStdString());
    w.text(scope.toStdString());
    w.n(enabled, 1);
    client_->request(flint::Method::permission_set, w.data,
        [this, selection, enabled, package = selected_](auto e, auto) {
            // Core persists the entire grants table on a successful permission_set.
            // Rejection before persistence says nothing about an earlier failed revocation.
            const bool unsaved = !enabled && e == flint::Error::io_error;
            if (unsaved)
                unsavedRevocations_.insert(package);
            else if (e == flint::Error::ok)
                unsavedRevocations_.clear();
            if (selection != permissionSelection_)
                return;
            if (e != flint::Error::ok) {
                // A failed durable revoke still changes the active grant.
                permissions_.clear();
                const auto error = platformError(e);
                if (!unsaved && !grantErrors_.contains(error))
                    grantErrors_.append(error);
            }
            --pendingGrants_;
            permissionsMessage_ = grantErrors_.join('\n');
            if (!pendingGrants_) {
                if (grantErrors_.isEmpty() && !unsavedRevocations_.contains(selected_))
                    permissionsMessage_ = platformError(flint::Error::ok);
                permissionsRefresh();
            }
            emit changed();
        });
}
void IgniteHub::install(const QUrl &url) {
    if (busy() || !client_->connected())
        return;
    progress_ = 0;
    const auto budget = client_->packageBudget();
    if (!budget) {
        message_ = tr("Refresh device information before installing a package.");
        emit changed();
        return;
    }
    QFile file(url.toLocalFile());
    if (!url.isLocalFile() || !file.open(QIODevice::ReadOnly) || file.size() < 64 ||
        file.size() > flint::MaxPackageBytes) {
        message_ = "Выберите бинарный Ignite до 1 МиБ";
        emit changed();
        return;
    }
    // Validate exactly the bytes we will send, even if Studio rebuilds the file.
    auto bytes = file.read(flint::MaxPackageBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() != file.size() ||
        bytes.size() > flint::MaxPackageBytes) {
        message_ = platformError(flint::Error::io_error);
        emit changed();
        return;
    }
    const flint::Source source{&bytes, uint32_t(bytes.size()),
        [](void *context, uint32_t offset, std::span<uint8_t> output) {
            const auto &data = *static_cast<const QByteArray *>(context);
            if (offset > data.size() || output.size() > size_t(data.size() - offset))
                return false;
            std::copy_n(data.constData() + offset, output.size(), output.begin());
            return true;
        }};
    flint::Package package;
    flint::Manifest manifest;
    const auto capabilities = client_->capabilities();
    auto error = package.open(source);
    if (error == flint::Error::ok)
        error = flint::validateApplication(package, manifest, *budget, capabilities);
    if (error != flint::Error::ok) {
        const auto missing = manifest.capabilities & ~capabilities;
        if (error == flint::Error::not_supported && (missing & flint::CapUtf8Cursor))
            message_ = tr("This firmware lacks the UTF-8 character reader required by this "
                          "package. Update the watch firmware before installing.");
        else if (error == flint::Error::not_supported && (missing & flint::CapPreferenceEvents))
            message_ = tr("This package needs live language and power mode updates. Update the "
                          "watch firmware before installing.");
        else if (error == flint::Error::not_supported && (missing & flint::CapTouchBounds))
            message_ = tr("This package requires touch tracking across button edges. Update the "
                          "watch firmware before installing.");
        else
            message_ = platformError(error);
        emit changed();
        return;
    }
    install_ = std::move(bytes);
    operation_ = Operation::Install;
    message_ = "Передача пакета…";
    emit changed();
    flint::Writer w;
    w.n(install_.size());
    w.text(QCryptographicHash::hash(install_, QCryptographicHash::Sha256).toHex().toStdString());
    client_->request(flint::Method::install_begin, w.data, [this](auto e, auto bytes) {
        if (e != flint::Error::ok) {
            result(e);
            return;
        }
        flint::Reader r{bytes};
        offset_ = r.n();
        if (!r.done() || offset_ > uint32_t(install_.size())) {
            result(flint::Error::invalid_argument);
            return;
        }
        chunk();
    });
}
void IgniteHub::chunk() {
    if (!installing())
        return;
    if (offset_ == uint32_t(install_.size())) {
        progress_ = 0.95;
        message_ = tr("Verifying and activating package…");
        emit changed();
        client_->request(flint::Method::install_commit, {}, [this](auto e, auto) {
            progress_ = e == flint::Error::ok ? 1 : progress_;
            result(e);
        });
        return;
    }
    flint::Writer w;
    w.n(offset_);
    auto size = std::min<uint32_t>(1024, install_.size() - offset_);
    w.raw({reinterpret_cast<const uint8_t *>(install_.constData() + offset_), size});
    client_->request(flint::Method::install_chunk, w.data, [this, size](auto e, auto bytes) {
        if (e != flint::Error::ok) {
            result(e);
            return;
        }
        flint::Reader r{bytes};
        auto offset = r.n();
        if (!r.done() || offset != offset_ + size) {
            result(flint::Error::invalid_argument);
            return;
        }
        offset_ = offset;
        progress_ = 0.95 * double(offset_) / install_.size();
        emit changed();
        chunk();
    });
}
void IgniteHub::packageAction(flint::Method method, flint::Bytes payload) {
    if (busy() || !client_->connected())
        return;
    operation_ = Operation::PackageAction;
    progress_ = 0;
    message_ = tr("Waiting for device confirmation…");
    client_->request(method, std::move(payload), [this](auto e, auto) { result(e); });
    if (busy())
        emit changed();
}
QVariantMap IgniteHub::componentInfo(const QString &id, const QString &component) const {
    for (const auto &entry : packages_) {
        const auto package = entry.toMap();
        if (package.value("id") != id)
            continue;
        for (const auto &item : package.value("components").toList()) {
            const auto row = item.toMap();
            if (row.value("id") == component)
                return row;
        }
    }
    return {};
}
void IgniteHub::openComponent(const QString &id, const QString &component) {
    if (busy() || !client_->connected())
        return;
    const auto row = componentInfo(id, component);
    if (!row.value("canOpen").toBool())
        return;
    if (row.value("service").toBool()) {
        emit manageServicesRequested();
        return;
    }
    flint::Writer w;
    w.text(id.toStdString());
    w.text(component.toStdString());
    packageAction(flint::Method::launch, std::move(w.data));
}
void IgniteHub::remove(const QString &id) {
    flint::Writer w;
    w.text(id.toStdString());
    packageAction(flint::Method::remove, std::move(w.data));
}
void IgniteHub::rollback(const QString &id) {
    flint::Writer w;
    w.text(id.toStdString());
    packageAction(flint::Method::rollback, std::move(w.data));
}
void IgniteHub::setRole(int role, const QString &id, const QString &component) {
    if (role == int(flint::Role::clock) &&
        !componentInfo(id, component).value("canSetClock").toBool())
        return;
    flint::Writer w;
    w.n(role, 1);
    w.text((id + "/" + component).toStdString());
    packageAction(flint::Method::role_set, std::move(w.data));
}
