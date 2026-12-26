#include "platform_app/CompanionService.h"
#include "platform_app/IgniteHub.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>
#ifdef Q_OS_LINUX
#include <cstdlib>
#include <fcntl.h>
#endif

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%d: %s\n", __LINE__, #x);                                             \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)
struct PlatformClientTestAccess {
    static void receive(PlatformClient &client, const flint::Frame &frame) {
        const auto bytes = flint::encodeFrame(frame);
        client.receive(QByteArray(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
    }
    static void radioCapability(PlatformClient &client) {
        client.capabilities_ |= flint::CapBlePolicy;
        client.refreshBlePolicy();
    }
    static void reply(PlatformClient &client, flint::Error error, flint::Bytes data = {}) {
        const auto frame = client.pending_->frame;
        flint::Writer result;
        result.n(uint16_t(error), 2);
        result.data.insert(result.data.end(), data.begin(), data.end());
        receive(client, {frame.method, frame.id, true, result.data});
    }
    static void closing(PlatformClient &client, std::function<void()> done) {
        client.disconnectDevice();
        client.closing_ = true;
        client.closeId_ = 200;
        client.afterClose_ = std::move(done);
        client.closeTimeout_.start();
    }
    static void usb(PlatformClient &client, const flint::Frame &frame) {
        const auto bytes = flint::encodeFrame(frame);
        client.receive(
            QByteArray(reinterpret_cast<const char *>(bytes.data()), bytes.size()), true);
    }
    static void expireRequest(PlatformClient &client) {
        QMetaObject::invokeMethod(&client.timeout_, "timeout", Qt::DirectConnection);
    }
    static bool waiting(const PlatformClient &client) {
        return !client.queue_.empty() || (client.pending_ && client.timeout_.isActive()) ||
            (client.installPending_ && client.installTimeout_.isActive());
    }
    static bool installWaiting(const PlatformClient &client) {
        return client.installPending_ && client.installTimeout_.isActive();
    }
};
static bool waitFor(const std::function<bool()> &predicate, int milliseconds = 3000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < milliseconds) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return predicate();
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setOrganizationName("Flint Tests");
    app.setApplicationName("Companion");
    QTemporaryDir preferences;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());

#ifdef Q_OS_LINUX
    // A pseudo-terminal exercises the real USB handoff without a watch or a BLE scan.
    {
        const int master = posix_openpt(O_RDWR | O_NOCTTY);
        CHECK(master >= 0);
        QFile peer;
        CHECK(peer.open(master, QIODevice::ReadWrite, QFileDevice::AutoCloseHandle));
        CHECK(grantpt(master) == 0 && unlockpt(master) == 0);
        const auto port = QString::fromLocal8Bit(ptsname(master));
        CHECK(!port.isEmpty());
        PlatformClient client;
        client.setAutoSyncTime(false);
        client.connectUsb(port);
        CHECK(client.localTrustChannel());
        flint::Writer hello;
        hello.n(flint::ProtocolVersion, 2);
        hello.n(flint::ContractRevision);
        hello.text("test-usb");
        hello.text(flint::DeviceProfile);
        hello.n(flint::CapPackages | flint::CapDeclarative, 8);
        PlatformClientTestAccess::reply(client, flint::Error::ok, hello.data);
        CHECK(client.connected());
        client.syncTime();
        CHECK(client.timeSyncBusy());

        bool handoff = false, syncStillPending = false;
        QString failure;
        QObject::connect(&client, &PlatformClient::disconnected, &client, [&] {
            if (client.localTrustChannel()) {
                handoff = true;
                syncStillPending = client.timeSyncBusy();
            }
        });
        QObject::connect(&client, &PlatformClient::failure, &client,
            [&](const QString &error) { failure = error; });
        client.connectBle("not-in-scan");
        CHECK(handoff);
        CHECK(!syncStillPending);
        CHECK(!client.connected() && !client.connecting());
        CHECK(!failure.isEmpty());
        CHECK(client.status() == failure);
    }
#endif

    // A synchronous listener can close the session before hello or while accepting its reply.
    for (const bool afterHello : {false, true}) {
        PlatformClient client;
        client.setAutoSyncTime(false);
        bool closed = false;
        int ready = 0, failures = 0;
        QObject::connect(&client, &PlatformClient::ready, &client, [&] { ++ready; });
        QObject::connect(&client, &PlatformClient::failure, &client, [&] { ++failures; });
        QObject::connect(&client, &PlatformClient::changed, &client, [&] {
            if (!closed && client.simulated() && client.connected() == afterHello) {
                closed = true;
                client.disconnectDevice();
            }
        });
        client.startSimulator();
        CHECK(waitFor([&] { return closed; }));
        CHECK(!client.connected() && !client.simulated());
        CHECK(ready == 0);
        CHECK(failures == 0);
    }
    // Retrying from the disconnect notification must not carry the old timeout into the retry.
    {
        PlatformClient client;
        client.setAutoSyncTime(false);
        client.startSimulator();
        CHECK(PlatformClientTestAccess::waiting(client));
        QString retryStatus;
        int staleDisconnects = 0, failures = 0;
        QObject::connect(&client, &PlatformClient::disconnected, &client, [&] {
            if (client.simulated())
                ++staleDisconnects;
        });
        QObject::connect(&client, &PlatformClient::failure, &client, [&] { ++failures; });
        QObject::connect(
            &client, &PlatformClient::changed, &client,
            [&] {
                if (!client.simulated()) {
                    client.startSimulator();
                    retryStatus = client.status();
                }
            },
            Qt::SingleShotConnection);
        PlatformClientTestAccess::expireRequest(client);
        CHECK(!retryStatus.isEmpty() && client.status() == retryStatus);
        CHECK(staleDisconnects == 0 && failures == 0);
        CHECK(waitFor([&] { return client.connected() && !client.info().isEmpty(); }));
    }
    // Synchronization is acknowledged, deduplicated, and scoped to the connection.
    {
        PlatformClient syncClient;
        syncClient.setAutoSyncTime(false);
        syncClient.syncTime(); // Disconnected actions cannot start an operation.
        CHECK(!syncClient.timeSyncBusy() && !syncClient.timeSynced());
        syncClient.startSimulator();
        CHECK(waitFor([&] { return syncClient.connected() && !syncClient.info().isEmpty(); }));
        syncClient.syncTime();
        CHECK(syncClient.timeSyncBusy() && !syncClient.timeSynced());
        const auto requests = syncClient.diagnostics().value("requests");
        syncClient.syncTime();
        CHECK(syncClient.diagnostics().value("requests") == requests);
        PlatformClientTestAccess::reply(syncClient, flint::Error::permission_denied);
        CHECK(!syncClient.timeSyncBusy() && !syncClient.timeSynced());
        CHECK(!syncClient.timeSyncError().isEmpty());
        syncClient.syncTime();
        CHECK(syncClient.timeSyncBusy() && syncClient.timeSyncError().isEmpty());
        CHECK(waitFor([&] { return syncClient.timeSynced(); }));
        CHECK(!syncClient.timeSyncBusy() && syncClient.timeSyncError().isEmpty());
        CHECK(waitFor([&] { return !PlatformClientTestAccess::waiting(syncClient); }));
        syncClient.syncTime();
        syncClient.disconnectDevice();
        CHECK(!syncClient.timeSyncBusy() && !syncClient.timeSynced());
        syncClient.startSimulator();
        CHECK(waitFor([&] { return syncClient.connected() && !syncClient.info().isEmpty(); }));
        CHECK(!syncClient.timeSynced()); // An old simulator reply cannot confirm a new session.
        syncClient.syncTime();
        QString timeoutError;
        QObject::connect(
            &syncClient, &PlatformClient::failure, &syncClient,
            [&](const QString &error) { timeoutError = error; }, Qt::SingleShotConnection);
        PlatformClientTestAccess::expireRequest(syncClient);
        CHECK(!timeoutError.isEmpty() && syncClient.status() == timeoutError);
        CHECK(!syncClient.connected() && !syncClient.timeSyncBusy() && !syncClient.timeSynced());
        CHECK(syncClient.timeSyncError().isEmpty());
        // A synchronous QML/signal listener can close the session on either notification.
        syncClient.startSimulator();
        CHECK(waitFor([&] { return syncClient.connected() && !syncClient.info().isEmpty(); }));
        auto closeOnPending =
            QObject::connect(&syncClient, &PlatformClient::timeSyncChanged, &syncClient, [&] {
                if (syncClient.timeSyncBusy())
                    syncClient.disconnectDevice();
            });
        syncClient.syncTime();
        CHECK(!syncClient.connected() && syncClient.timeSyncError().isEmpty());
        CHECK(!syncClient.timeSyncBusy() && !syncClient.timeSynced());
        QObject::disconnect(closeOnPending);
        syncClient.startSimulator();
        CHECK(waitFor([&] { return syncClient.connected() && !syncClient.info().isEmpty(); }));
        int unexpectedFailures = 0;
        auto failure = QObject::connect(&syncClient, &PlatformClient::failure, &syncClient,
            [&](const QString &) { ++unexpectedFailures; });
        auto closeOnSuccess =
            QObject::connect(&syncClient, &PlatformClient::timeSyncChanged, &syncClient, [&] {
                if (syncClient.timeSynced())
                    syncClient.disconnectDevice();
            });
        syncClient.syncTime();
        CHECK(waitFor([&] { return !syncClient.connected(); }));
        CHECK(unexpectedFailures == 0 && syncClient.timeSyncError().isEmpty());
        QObject::disconnect(closeOnSuccess);
        QObject::disconnect(failure);
        syncClient.setAutoSyncTime(true);
        syncClient.startSimulator();
        CHECK(waitFor([&] { return syncClient.connected() && syncClient.timeSynced(); }));
        syncClient.disconnectDevice();
        CHECK(!syncClient.timeSynced());
    }
    {
        PlatformClient permissionClient;
        permissionClient.setAutoSyncTime(false);
        IgniteHub hub(&permissionClient);
        permissionClient.startSimulator();
        CHECK(waitFor([&] {
            return hub.packages().size() >= 2 &&
                !PlatformClientTestAccess::waiting(permissionClient);
        }));
        const auto first = hub.packages()[0].toMap().value("id").toString();
        const auto second = hub.packages()[1].toMap().value("id").toString();
        hub.select(first);
        hub.select(second);
        hub.select(first);
        flint::Writer stale;
        stale.n(1, 2);
        stale.text("stale.permission");
        stale.text("");
        stale.n(1, 1);
        stale.n(1, 1);
        PlatformClientTestAccess::reply(permissionClient, flint::Error::ok, stale.data);
        CHECK(hub.selected() == first && hub.permissions().isEmpty());
        CHECK(waitFor([&] { return !PlatformClientTestAccess::waiting(permissionClient); }));
        for (const auto &permission : hub.permissions())
            CHECK(permission.toMap().value("name") != "stale.permission");
        const auto operationMessage = hub.message();
        hub.select(first);
        PlatformClientTestAccess::reply(permissionClient, flint::Error::permission_denied);
        CHECK(!hub.permissionsMessage().isEmpty() && hub.message() == operationMessage);
        hub.select(second);
        CHECK(hub.permissionsMessage().isEmpty());
        CHECK(waitFor([&] { return !PlatformClientTestAccess::waiting(permissionClient); }));
        hub.grant("test.permission", "", true);
        hub.select(first);
        PlatformClientTestAccess::reply(permissionClient, flint::Error::permission_denied);
        CHECK(hub.permissionsMessage().isEmpty()); // Result belongs to the previous selection.
        CHECK(waitFor([&] { return !PlatformClientTestAccess::waiting(permissionClient); }));
        // A package removed by a refreshed catalog cannot remain the permission target.
        hub.select("missing.application");
        hub.refresh();
        CHECK(waitFor([&] { return hub.selected().isEmpty(); }));
        CHECK(hub.permissions().isEmpty());
        permissionClient.disconnectDevice();
    }
    // A package action must not finish a transfer on behalf of install_commit.
    {
        PlatformClient packageClient;
        packageClient.setAutoSyncTime(false);
        IgniteHub hub(&packageClient);
        packageClient.startSimulator();
        const auto idle = [&] {
            return !hub.busy() && !PlatformClientTestAccess::waiting(packageClient);
        };
        CHECK(waitFor([&] { return !hub.packages().isEmpty() && idle(); }));
        const auto factoryCount = hub.packages().size();
        const auto package = QUrl::fromLocalFile(QString::fromUtf8(FLINT_MONITOR_PACKAGE));
        const auto requests = [&] { return packageClient.diagnostics().value("requests"); };
        hub.install(package);
        CHECK(hub.busy() && hub.installing());
        const auto duringInstall = requests();
        hub.launch("system.clock", "main");
        hub.setRole(1, "system.clock", "main");
        hub.rollback("example.pc-monitor");
        hub.remove("example.pc-monitor");
        const auto afterActions = requests();
        CHECK(waitFor(idle));
        CHECK(hub.progress() == 1 && hub.packages().size() == factoryCount + 1);
        CHECK(afterActions == duringInstall);

        // Conversely, installation cannot start until a pending action replies.
        hub.launch("example.pc-monitor", "main");
        CHECK(hub.busy() && !hub.installing());
        const auto duringLaunch = requests();
        hub.install(package);
        CHECK(requests() == duringLaunch);
        CHECK(waitFor(idle));
        CHECK(packageClient.info().value("active") == "example.pc-monitor");
        hub.remove("missing.application");
        CHECK(hub.busy());
        PlatformClientTestAccess::reply(packageClient, flint::Error::permission_denied);
        CHECK(!hub.busy() && hub.message() == platformError(flint::Error::permission_denied));
        hub.remove("example.pc-monitor");
        CHECK(hub.busy());
        packageClient.disconnectDevice();
        CHECK(!hub.busy() && !hub.installing() && hub.message().isEmpty());
    }
    // A write failure can still revoke a grant in RAM; the Hub must show the confirmed state.
    {
        PlatformClient permissionClient;
        permissionClient.setAutoSyncTime(false);
        IgniteHub hub(&permissionClient);
        permissionClient.startSimulator();
        const auto idle = [&] { return !PlatformClientTestAccess::waiting(permissionClient); };
        CHECK(waitFor([&] { return !hub.packages().isEmpty() && idle(); }));

        auto &packages = permissionClient.simulator()->packages();
        const auto staging = QString::fromStdString(packages.staging());
        CHECK(QFile::copy(QStringLiteral(FLINT_MONITOR_PACKAGE), staging));
        std::string installed;
        CHECK(packages.commit(staging.toStdString(), installed) == flint::Error::ok);
        hub.refresh();
        CHECK(waitFor(idle));
        hub.select(QString::fromStdString(installed));
        const auto metricsAccess = [&] {
            for (const auto &entry : hub.permissions()) {
                const auto row = entry.toMap();
                if (row.value("name") == "companion.pc.metrics" && row.value("scope") == "cpu,ram")
                    return row.value("enabled");
            }
            return QVariant{};
        };
        CHECK(waitFor([&] { return metricsAccess().isValid(); }));
        hub.grant("companion.pc.metrics", "cpu,ram", true);
        CHECK(waitFor([&] { return idle() && metricsAccess().toBool(); }));

        // Block atomic persistence in this simulator only, without deleting its saved grant.
        const auto block = QString::fromStdString(packages.root()) + "/grants.bin.tmp";
        CHECK(QDir().mkpath(block));
        hub.grant("companion.pc.metrics", "cpu,ram", false);
        CHECK(waitFor([&] {
            return idle() && hub.permissionsMessage() == platformError(flint::Error::io_error);
        }));
        CHECK(metricsAccess().isValid() && !metricsAccess().toBool());

        // A failed readback leaves access unknown and never conceals the revocation error.
        hub.grant("companion.pc.metrics", "cpu,ram", false);
        CHECK(PlatformClientTestAccess::waiting(permissionClient));
        PlatformClientTestAccess::reply(permissionClient, flint::Error::io_error);
        CHECK(PlatformClientTestAccess::waiting(permissionClient));
        PlatformClientTestAccess::reply(permissionClient, flint::Error::source_unavailable);
        CHECK(hub.permissions().isEmpty());
        CHECK(hub.permissionsMessage() == platformError(flint::Error::io_error));
    }
    PlatformClient client;
    CompanionService companion(&client);
    client.setAutoSyncTime(false);
    client.startSimulator();
    CHECK(waitFor([&] { return client.connected() && !client.info().isEmpty(); }));
    CHECK(!companion.metricsAllowed());
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == 0);
    companion.setMetricsAllowed(true);
    CHECK(waitFor([&] {
        return companion.status().contains("consumer") || companion.status().contains("Linux");
    }));
    CHECK(companion.diagnostics().value("permission_requests").toULongLong() == 0);
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == 0);
    bool replied = false;
    client.request(
        flint::Method::info, {}, [&](auto error, auto) { replied = error == flint::Error::ok; });
    CHECK(PlatformClientTestAccess::waiting(client));
    flint::Writer snapshot;
    snapshot.n(flint::CompanionDemandVersion, 2);
    snapshot.n(1, 1);
    snapshot.n(333, 8);
    snapshot.n(0, 1);
    snapshot.n(1, 8);
    snapshot.n(flint::CompanionSampleIntervalMs);
    snapshot.n(flint::CompanionTtlMs);
    PlatformClientTestAccess::receive(
        client, {flint::Method::companion_state, 0, false, snapshot.data});
    CHECK(!replied && PlatformClientTestAccess::waiting(client));
    CHECK(waitFor([&] { return replied; }));
    const auto staging = QString::fromStdString(client.simulator()->packages().staging());
    CHECK(QFile::copy(QStringLiteral(FLINT_MONITOR_PACKAGE), staging));
    std::string monitor;
    CHECK(
        client.simulator()->packages().commit(staging.toStdString(), monitor) == flint::Error::ok);
    CHECK(client.simulator()->launch(monitor, "main") == flint::Error::ok);
    flint::Writer permission;
    permission.text(monitor);
    permission.text("companion.pc.metrics");
    permission.text("cpu,ram");
    permission.n(1, 1);
    bool granted = false;
    client.request(flint::Method::permission_set, permission.data,
        [&](auto error, auto) { granted = error == flint::Error::ok; });
    CHECK(waitFor([&] { return granted; }));
#ifdef Q_OS_LINUX
    CHECK(waitFor(
        [&] { return companion.diagnostics().value("metric_samples").toULongLong() > 0; }, 6000));
#else
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == 0);
#endif
    companion.setMetricsAllowed(false);
    const auto stoppedSamples = companion.diagnostics().value("sample_attempts").toULongLong();
    CHECK(waitFor([&] { return !PlatformClientTestAccess::waiting(client); }));
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == stoppedSamples);
    // The simulator must deliver an install reply from a later Core tick.
    QFile package(QStringLiteral(FLINT_MONITOR_PACKAGE));
    CHECK(package.open(QIODevice::ReadOnly));
    const auto bytes = package.readAll();
    package.close();
    CHECK(QFile::copy(QStringLiteral(FLINT_MONITOR_PACKAGE), staging));
    const auto metadata = std::to_string(bytes.size()) + ":" +
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    CHECK(flint::writeAtomic(staging.toStdString() + ".meta",
        {reinterpret_cast<const uint8_t *>(metadata.data()), metadata.size()}));
    bool committed = false;
    bool concurrentInfo = false, installSawInfo = false, independentTimeout = false;
    flint::Error commitError = flint::Error::ok;
    client.request(flint::Method::install_commit, {}, [&](auto error, auto) {
        committed = true;
        installSawInfo = concurrentInfo;
        commitError = error;
    });
    client.request(flint::Method::info, {}, [&](auto error, auto) {
        concurrentInfo = error == flint::Error::ok;
        independentTimeout = PlatformClientTestAccess::installWaiting(client);
    });
    PlatformClientTestAccess::receive(
        client, {flint::Method::companion_state, 0, false, snapshot.data});
    CHECK(!committed && PlatformClientTestAccess::waiting(client));
    CHECK(waitFor([&] { return committed && concurrentInfo; }));
    CHECK(installSawInfo && independentTimeout);
    CHECK(commitError ==
        flint::Error::incompatible_contract); // Existing version, not a second activation.
    {
        auto temporary = std::make_unique<CompanionService>(&client);
        temporary->setMetricsAllowed(true);
        temporary.reset(); // Queued callbacks must also respect QObject lifetime.
        QCoreApplication::processEvents();
    }
    // Late simulator callbacks must never complete requests from a new connection.
    bool late = false;
    client.request(flint::Method::info, {}, [&](auto, auto) { late = true; });
    client.disconnectDevice();
    QCoreApplication::processEvents();
    CHECK(!late && !companion.metricsAllowed());
    // Diagnostics count the service lifetime, including legitimate Linux samples above.
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == stoppedSamples);
    client.startSimulator();
    CHECK(waitFor([&] { return client.connected(); }));
    CHECK(!late && !companion.metricsAllowed());
    bool quietIntervalElapsed = false;
    QTimer::singleShot(
        flint::CompanionSampleIntervalMs + 50, &app, [&] { quietIntervalElapsed = true; });
    CHECK(waitFor([&] { return quietIntervalElapsed; }, flint::CompanionSampleIntervalMs + 1000));
    CHECK(companion.diagnostics().value("sample_attempts").toULongLong() == stoppedSamples);
    // Only negotiated policy is exposed. Settings are loaded once and reflect confirmed replies.
    CHECK(!client.blePolicySupported());
    PlatformClientTestAccess::radioCapability(client);
    CHECK(waitFor([&] { return client.blePolicyKnown(); }));
    CHECK(client.bleEnabled());
    client.setBleEnabled(false);
    CHECK(client.blePolicyBusy() && client.bleEnabled());
    PlatformClientTestAccess::reply(client, flint::Error::ok);
    CHECK(!client.blePolicyBusy() && !client.bleEnabled());
    QCoreApplication::processEvents();
    client.setBleEnabled(true);
    CHECK(client.blePolicyBusy());
    PlatformClientTestAccess::reply(client, flint::Error::resource_exhausted);
    CHECK(!client.blePolicyBusy() && !client.bleEnabled());
    QCoreApplication::processEvents();
    // Switching devices on the busy notification must not send the old write to the new one.
    QVariant requestsAfterSwitch;
    auto switchOnWrite = QObject::connect(&client, &PlatformClient::changed, &client, [&] {
        if (client.blePolicyBusy()) {
            client.startSimulator();
            requestsAfterSwitch = client.diagnostics().value("requests");
        }
    });
    client.setBleEnabled(true);
    QObject::disconnect(switchOnWrite);
    CHECK(requestsAfterSwitch.isValid());
    CHECK(client.diagnostics().value("requests") == requestsAfterSwitch);
    CHECK(
        waitFor([&] { return client.connected() && !PlatformClientTestAccess::waiting(client); }));
    CHECK(!client.blePolicyKnown() && !client.blePolicyBusy());
    bool closed = false;
    PlatformClientTestAccess::closing(client, [&] { closed = true; });
    PlatformClientTestAccess::usb(client, {flint::Method::info, 200, true, {0, 0}});
    PlatformClientTestAccess::usb(client, {flint::Method::session_close, 199, true, {0, 0}});
    CHECK(!closed);
    PlatformClientTestAccess::usb(client, {flint::Method::session_close, 200, true, {0, 0}});
    CHECK(closed && client.diagnostics().value("session_close_confirmed").toULongLong() == 1);
    closed = false;
    PlatformClientTestAccess::closing(client, [&] { closed = true; });
    CHECK(waitFor([&] { return closed; }));
    CHECK(client.diagnostics().value("session_close_timeouts").toULongLong() == 1);
#ifdef Q_OS_LINUX
    // A missing Bluetooth bus must not close an otherwise functioning watch session.
    {
        const auto unavailableBus = QByteArray("unix:path=") +
            QFile::encodeName(preferences.filePath("no-bluetooth-bus"));
        CHECK(qputenv("DBUS_SYSTEM_BUS_ADDRESS", unavailableBus));
        QString scanError;
        int disconnected = 0;
        PlatformClient active;
        active.setAutoSyncTime(false);
        active.startSimulator();
        CHECK(waitFor([&] { return active.connected(); }));
        QObject::connect(&active, &PlatformClient::failure, &active,
            [&](const QString &error) { scanError = error; });
        QObject::connect(
            &active, &PlatformClient::disconnected, &active, [&] { ++disconnected; });
        active.scanBle();
        CHECK(waitFor([&] { return !scanError.isEmpty(); }));
        CHECK(disconnected == 0 && active.connected() && active.simulated());
        CHECK(active.bleDevices().isEmpty());

        bool answered = false;
        active.request(flint::Method::info, {},
            [&](auto error, auto) { answered = error == flint::Error::ok; });
        CHECK(waitFor([&] { return answered; }));
    }
#endif
    puts("Companion demand, unsolicited events, pending requests and stale callbacks: passed");
}
