#include "localization/Localization.h"
#include "platform_app/WatchTimeZone.h"

#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>
#include <ctime>

struct PlatformClientTestAccess {
    static PlatformClient::Callback pendingCallback(const PlatformClient &client) {
        return client.pending_->callback;
    }
    static bool idle(const PlatformClient &client) {
        return !client.pending_ && client.queue_.empty();
    }
    static bool pending(const PlatformClient &client, flint::Method method) {
        return client.pending_ && client.pending_->frame.method == method;
    }
    static bool reply(PlatformClient &client, flint::Method method, flint::Error error,
        const flint::Bytes &payload = {}) {
        if (!pending(client, method))
            return false;
        flint::Writer w;
        w.n(uint16_t(error), 2);
        w.raw(payload);
        const auto frame = flint::encodeFrame({method, client.pending_->frame.id, true, w.data});
        client.receive(QByteArray(reinterpret_cast<const char *>(frame.data()), frame.size()));
        return true;
    }
    // Advance one real Core request at a time to inspect the queue between replies.
    static bool step(PlatformClient &client, flint::Method method) {
        if (!pending(client, method))
            return false;
        const auto result = client.core_->process(client.pending_->frame, client.session_);
        if (!result)
            return false;
        const auto frame = flint::encodeFrame(*result);
        client.receive(QByteArray(reinterpret_cast<const char *>(frame.data()), frame.size()));
        client.sendNext();
        return true;
    }
    static bool hasTimeSet(const PlatformClient &client) {
        for (const auto &entry : client.queue_)
            if (entry.frame.method == flint::Method::time_set)
                return true;
        return pending(client, flint::Method::time_set);
    }
    static void pollStatus(PlatformClient &client) {
        client.pollTimeStatus(client.generation_, client.timeSyncOperation_);
    }
    static void expireDeadline(PlatformClient &client) {
        client.timeSyncDeadline_.setRemainingTime(0);
    }
    static void expireSync(PlatformClient &client) {
        client.expireTimeSync();
    }
    static uint64_t sentEpoch(const PlatformClient &client) {
        flint::Reader reader{client.pending_->frame.payload};
        return reader.n(8);
    }
};

class TimeZoneTests : public QObject {
    Q_OBJECT
    using Access = PlatformClientTestAccess;
    QTemporaryDir preferences_;
    static flint::Bytes settings(std::string_view offset) {
        flint::Writer w;
        w.n(1, 2);
        w.text("utc_offset");
        w.text(offset);
        return w.data;
    }
    static flint::Bytes history(std::string_view epoch, std::string_view source = "rtc",
        std::string_view offset = "345", std::string_view hours = "24",
        std::string_view date = "dmy", bool duplicate = false) {
        flint::Writer w;
        w.n(duplicate ? 6 : 5, 2);
        w.text("utc_offset");
        w.text(offset);
        w.text("hour_format");
        w.text(hours);
        w.text("date_format");
        w.text(date);
        w.text("time_source");
        w.text(source);
        w.text("last_sync_utc");
        w.text(epoch);
        if (duplicate) {
            w.text("last_sync_utc");
            w.text("1700000000");
        }
        return w.data;
    }
    static flint::Bytes status(int state) {
        flint::Writer w;
        w.n(1800000000, 8);
        w.n(state, 1);
        w.n(state == 3 ? uint16_t(flint::Error::io_error) : 0, 2);
        return w.data;
    }
    static quint64 requests(const PlatformClient &client) {
        return client.diagnostics().value("requests").toULongLong();
    }

private slots:
    void initTestCase() {
        QVERIFY(preferences_.isValid());
        QCoreApplication::setOrganizationName("Flint Tests");
        QCoreApplication::setApplicationName("Time zone");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences_.path());
    }
    void init() {
        QSettings().clear();
    }
    void historyFormatsAndInvalidFields() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        const auto update = [&](const flint::Bytes &payload) {
            zone.refresh();
            return Access::reply(client, settings_get, flint::Error::ok, payload);
        };
        QVERIFY(update(history("1700000000", "checkpoint")));
        QCOMPARE(zone.timeSource(), "checkpoint");
        QCOMPARE(zone.lastSync(), "15.11.2023 03:58:20 UTC+05:45");
        QVERIFY(update(history("1700000000", "rtc", "-210", "12", "mdy")));
        QCOMPARE(zone.lastSync(), "11/14/2023 06:43:20 PM UTC-03:30");
        QVERIFY(update(history("4102444800", "companion", "0", "12", "ymd")));
        QCOMPARE(zone.lastSync(), "2100-01-01 12:00:00 AM UTC+00:00");
        zone.refreshHistory();
        QVERIFY(zone.timeSource().isEmpty());
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1700000000", "manual")));
        QCOMPARE(zone.timeSource(), "manual");
        QCOMPARE(zone.lastSync(), "15.11.2023 03:58:20 UTC+05:45");
        QVERIFY(update(history("0", "manual")));
        QCOMPARE(zone.timeSource(), "manual");
        QVERIFY(zone.lastSync().isEmpty());
        QVERIFY(update(history("0", "unset")));
        QCOMPARE(zone.timeSource(), "unset");
        QVERIFY(zone.lastSync().isEmpty());
        for (const auto bad : {"", "-1", "1699999999", "4102444801", "1700000000 ", "+1700000000",
                 "1700000000x", "999999999999999999999"}) {
            QVERIFY(update(history(bad, "checkpoint")));
            QVERIFY(zone.lastSync().isEmpty());
            QCOMPARE(zone.timeSource(), "checkpoint");
            QCOMPARE(zone.watchOffset(), "+05:45");
            QVERIFY(zone.error().isEmpty());
        }
        for (const auto &bad :
            {history("1700000000", "bad"), history("1700000000", "rtc", "345", "99"),
                history("1700000000", "rtc", "345", "24", "other"),
                history("1700000000", "rtc", "345", "24", "ymd", true), settings("345")}) {
            QVERIFY(update(bad));
            QVERIFY(zone.lastSync().isEmpty());
            QCOMPARE(zone.watchOffset(), "+05:45");
        }
        QVERIFY(update(history("1700000000", "rtc", "999")));
        QVERIFY(zone.lastSync().isEmpty() && !zone.error().isEmpty());
    }
    void returnDuringOffsetRead() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && Access::idle(client));
        zone.refresh();
        zone.refreshHistory();
        QVERIFY(Access::reply(client, settings_get, flint::Error::ok,
            history("1700000000", "companion")));
        QVERIFY(zone.timeSource().isEmpty());
        QTRY_VERIFY(Access::pending(client, settings_get));
        QVERIFY(Access::reply(client, settings_get, flint::Error::ok,
            history("1700000000", "manual")));
        QCOMPARE(zone.timeSource(), "manual");
        QCOMPARE(zone.lastSync(), "15.11.2023 03:58:20 UTC+05:45");
        zone.refreshHistory();
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error, {}));
        QVERIFY(zone.lastSync().isEmpty() && zone.timeSource().isEmpty());
    }
    void historyConfirmationAndSession() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::reply(client, settings_get, flint::Error::ok, history("1700000000")));
        const auto previous = zone.lastSync();
        QVERIFY(!previous.isEmpty());
        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(1)));
        QVERIFY(client.timeSyncBusy());
        QCOMPARE(zone.lastSync(), previous);
        Access::pollStatus(client);
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(2)));
        QVERIFY(client.timeSynced());
        QVERIFY(zone.timeSource().isEmpty());
        QCOMPARE(zone.lastSync(), previous);
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1800000000", "companion")));
        QTRY_VERIFY(Access::idle(client));
        QVERIFY(!zone.lastSync().isEmpty() && zone.lastSync() != previous);
        QCOMPARE(zone.timeSource(), "companion");
        const auto confirmed = zone.lastSync();
        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(3)));
        QVERIFY(!client.timeSynced());
        QCOMPARE(zone.lastSync(), confirmed);
        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(2)));
        QVERIFY(Access::pending(client, settings_get));
        const auto oldSession = Access::pendingCallback(client);
        client.disconnectDevice();
        QVERIFY(zone.lastSync().isEmpty() && zone.timeSource().isEmpty());
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && !zone.watchOffset().isEmpty());
        const auto newSource = zone.timeSource();
        oldSession(flint::Error::ok, history("1800000000", "checkpoint"));
        QCOMPARE(zone.timeSource(), newSource);
        QVERIFY(zone.lastSync().isEmpty());
    }
    void sourceAfterConfirmedSync() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && Access::idle(client));
        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        QCOMPARE(zone.timeSource(), "companion");
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(2)));
        QVERIFY(client.timeSynced() && zone.timeSource().isEmpty());
        // A manual edit after time_status keeps the confirmed sync record.
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1800000000", "manual")));
        QCOMPARE(zone.timeSource(), "manual");
        const auto previous = zone.lastSync();
        QVERIFY(!previous.isEmpty());
        QTRY_VERIFY(Access::idle(client));

        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        zone.refresh();
        QVERIFY(zone.busy());
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(2)));
        QVERIFY(client.timeSynced() && zone.busy() && zone.timeSource().isEmpty());
        QCOMPARE(zone.lastSync(), previous);
        // Finish the offset check before reading the source. Its error must survive.
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QVERIFY(!zone.busy() && !zone.error().isEmpty());
        QCOMPARE(zone.lastSync(), previous);
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QVERIFY(client.timeSynced() && client.timeSyncError().isEmpty());
        QVERIFY(zone.timeSource().isEmpty() && zone.lastSync().isEmpty());
        QVERIFY(!zone.error().isEmpty());
    }
    void uncertainTimeSet_data() {
        QTest::addColumn<bool>("timerFirst");
        QTest::addColumn<bool>("malformed");
        QTest::newRow("timer before reply") << true << false;
        QTest::newRow("late reply before timer") << false << false;
        QTest::newRow("malformed acknowledgement") << false << true;
    }
    void uncertainTimeSet() {
        using enum flint::Method;
        QFETCH(bool, timerFirst);
        QFETCH(bool, malformed);
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(
            Access::reply(client, settings_get, flint::Error::ok, history("1700000000", "manual")));
        QCOMPARE(zone.timeSource(), "manual");
        client.syncTime();
        QVERIFY(Access::pending(client, time_set));
        if (malformed) {
            QVERIFY(Access::reply(client, time_set, flint::Error::ok, {0}));
        } else {
            Access::expireDeadline(client);
            if (timerFirst) {
                Access::expireSync(client);
                QVERIFY(zone.timeSource().isEmpty());
            }
            // The watch can accept the request even when the PC no longer awaits a reply.
            QVERIFY(Access::step(client, time_set));
        }
        QVERIFY(!client.timeSynced() && !client.timeSyncBusy());
        const auto error = client.timeSyncError();
        QCOMPARE(error,
            malformed ? QStringLiteral("Invalid time status response")
                      : QStringLiteral("Time synchronization confirmation timed out"));
        QVERIFY(zone.timeSource().isEmpty());
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1800000000", "companion")));
        QCOMPARE(zone.timeSource(), "companion");
        QVERIFY(!client.timeSynced());
        QCOMPARE(client.timeSyncError(), error);
        QVERIFY(Access::idle(client));
    }
    void queuedTimeSetDoesNotInvalidateSource() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(
            Access::reply(client, settings_get, flint::Error::ok, history("1700000000", "manual")));
        client.request(info, {}, [](auto, auto) {});
        client.syncTime();
        QVERIFY(Access::hasTimeSet(client) && Access::pending(client, info));
        Access::expireSync(client);
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::idle(client));
        QCOMPARE(zone.timeSource(), "manual");
    }
    void checkpointAfterRtcFailure() {
        using enum flint::Method;
        Localization localization;
        localization.setLanguage("en");
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1700000000", "checkpoint")));
        const auto previous = zone.lastSync();
        QVERIFY(!previous.isEmpty());
        client.syncTime();
        QVERIFY(Access::reply(client, time_set, flint::Error::io_error));
        QCOMPARE(zone.timeSource(), "checkpoint");
        QCOMPARE(zone.lastSync(), previous);
        client.syncTime();
        QVERIFY(Access::reply(client, time_set, flint::Error::ok));
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(1)));
        QCOMPARE(zone.timeSource(), "companion");
        QCOMPARE(zone.lastSync(), previous);
        Access::pollStatus(client);
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(3)));
        QVERIFY(!client.timeSynced());
        QCOMPARE(client.timeSyncError(),
            QStringLiteral("Time updated. RTC write unconfirmed (%1)")
                .arg(platformError(flint::Error::io_error)));
        localization.setLanguage("ru");
        QCOMPARE(client.timeSyncError(),
            QStringLiteral("Время обновлено. Запись в RTC не подтверждена (Ошибка хранения)"));
        QCOMPARE(zone.timeSource(), "companion");
        QCOMPARE(zone.lastSync(), previous);
    }
    void syncAfterOffsetChangedOnWatch() {
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+03:00");
        QVERIFY(!zone.followComputer());
        flint::Writer wire;
        wire.text("utc_offset");
        wire.text("240");
        client.request(flint::Method::settings_set, wire.data,
            [](flint::Error result, auto) { QCOMPARE(result, flint::Error::ok); });
        QVERIFY(Access::step(client, flint::Method::settings_set));
        QCOMPARE(zone.watchOffset(), "+03:00");
        client.syncTime();
        QTRY_VERIFY(client.timeSynced() && Access::idle(client));
        QVERIFY(zone.lastSync().endsWith(" UTC+04:00"));
        QCOMPARE(zone.watchOffset(), "+04:00");
        zone.applyManual("+03:00");
        QVERIFY(zone.busy());
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+03:00");
        QVERIFY(zone.lastSync().endsWith(" UTC+03:00"));
    }
    void historyReadOvertakenByOffsetChange() {
        using enum flint::Method;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && !zone.watchOffset().isEmpty());
        client.syncTime();
        QVERIFY(Access::step(client, time_set));
        QVERIFY(Access::reply(client, time_status, flint::Error::ok, status(2)));
        QVERIFY(Access::pending(client, settings_get));
        const auto oldHistory = Access::pendingCallback(client);
        zone.applyManual("+05:45");
        QVERIFY(Access::reply(
            client, settings_get, flint::Error::ok, history("1800000000", "companion", "240")));
        QCOMPARE(zone.watchOffset(), "+03:00");
        QVERIFY(zone.busy() && zone.error().isEmpty() && zone.lastSync().isEmpty());
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+05:45");
        zone.refresh();
        QVERIFY(Access::reply(client, settings_get, flint::Error::ok, history("1800000000")));
        const auto confirmed = zone.lastSync();
        QVERIFY(!confirmed.isEmpty());
        oldHistory(flint::Error::ok, history("1700000000", "checkpoint"));
        QCOMPARE(zone.lastSync(), confirmed);
        QCOMPARE(zone.timeSource(), "rtc");
        QVERIFY(zone.error().isEmpty());
    }
    void offsets_data() {
        QTest::addColumn<int>("minutes");
        QTest::addColumn<QString>("formatted");
        QTest::newRow("UTC") << 0 << QString("+00:00");
        QTest::newRow("Nepal") << 345 << QString("+05:45");
        QTest::newRow("Newfoundland") << -210 << QString("-03:30");
        QTest::newRow("negative minutes") << -30 << QString("-00:30");
        QTest::newRow("minimum") << -720 << QString("-12:00");
        QTest::newRow("maximum") << 840 << QString("+14:00");
    }
    void offsets() {
        QFETCH(int, minutes);
        QFETCH(QString, formatted);
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client,
            [minutes] { return QDateTime::currentDateTimeUtc().toOffsetFromUtc(minutes * 60); });
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        QCOMPARE(zone.computerOffset(), formatted);
        QVERIFY(!zone.followComputer());
        QCOMPARE(zone.normalizedOffset(formatted), formatted);
        zone.applyManual(formatted);
        QVERIFY(zone.busy());
        QTRY_VERIFY(!zone.busy());
        QCOMPARE(zone.watchOffset(), formatted);
        QVERIFY(zone.error().isEmpty());
        const auto before = requests(client);
        zone.setFollowComputer(true);
        QTRY_VERIFY(!zone.busy());
        QCOMPARE(requests(client), before + 1); // No settings_set for an equal offset.
        const auto utc = QDateTime::currentSecsSinceEpoch();
        client.syncTime();
        QVERIFY(Access::pending(client, flint::Method::time_set));
        const auto sent = Access::sentEpoch(client);
        QVERIFY(sent >= uint64_t(utc) && sent <= uint64_t(QDateTime::currentSecsSinceEpoch()));
        QTRY_VERIFY(client.timeSynced());
        QCOMPARE(zone.watchOffset(), formatted);
    }
    void automaticSyncOrder() {
        using enum flint::Method;
        QSettings().setValue("connection/followComputerTimeZone", true);
        PlatformClient client;
        auto local = QDateTime::currentDateTimeUtc().toOffsetFromUtc(3600);
        WatchTimeZone zone(&client, [&] { return local; });
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(client.timeSyncBusy() && !Access::hasTimeSet(client));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::step(client, settings_get));
        QCOMPARE(zone.watchOffset(), QString("+03:00"));
        QVERIFY(!Access::hasTimeSet(client));
        client.syncTime(); // The UI cannot bypass the pending automatic sync.
        QVERIFY(Access::step(client, settings_set));
        QVERIFY(!Access::hasTimeSet(client));
        QVERIFY(Access::step(client, settings_get));
        QCOMPARE(zone.watchOffset(), QString("+01:00"));
        QVERIFY(Access::pending(client, time_set));
        QCOMPARE(client.simulator()->now(), uint64_t(0));
        QVERIFY(!client.timeSynced());
        QTRY_VERIFY(client.timeSynced());

        // Reconnect to a fresh simulator, then change zones while the write is in flight.
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::step(client, settings_get));
        local = local.toOffsetFromUtc(20700);
        QVERIFY(Access::step(client, settings_set));
        QVERIFY(Access::step(client, settings_get));
        QVERIFY(!Access::hasTimeSet(client));
        QVERIFY(Access::step(client, settings_set));
        QVERIFY(Access::step(client, settings_get));
        QCOMPARE(zone.watchOffset(), QString("+05:45"));
        QVERIFY(Access::pending(client, time_set));
        QTRY_VERIFY(client.timeSynced());
    }
    void automaticSyncFailure_data() {
        QTest::addColumn<QString>("failure");
        for (const auto *reason :
            {"read", "denied", "mismatch", "timeout", "disconnect", "unsupported"})
            QTest::newRow(reason) << QString::fromLatin1(reason);
    }
    void automaticSyncFailure() {
        using enum flint::Method;
        QFETCH(QString, failure);
        QSettings().setValue("connection/followComputerTimeZone", true);
        PlatformClient client;
        auto local = failure == "unsupported" ? QDateTime{} : QDateTime::currentDateTimeUtc();
        WatchTimeZone zone(&client, [&] { return local; });
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(!Access::hasTimeSet(client));
        if (failure == "read") {
            QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        } else {
            QVERIFY(Access::step(client, settings_get));
            if (failure == "disconnect") {
                client.disconnectDevice();
                QVERIFY(!client.timeSyncBusy() && !client.timeSynced() && !zone.busy());
                QVERIFY(!Access::hasTimeSet(client));
                QVERIFY(client.timeSyncError().isEmpty());
            } else if (failure == "denied") {
                QVERIFY(Access::reply(client, settings_set, flint::Error::permission_denied));
                QVERIFY(!Access::hasTimeSet(client));
                QVERIFY(Access::step(client, settings_get));
            } else if (failure == "mismatch") {
                QVERIFY(Access::reply(client, settings_set, flint::Error::ok));
                QVERIFY(Access::step(client, settings_get));
            } else if (failure == "timeout") {
                QVERIFY(Access::step(client, settings_set));
                Access::expireDeadline(client);
                QVERIFY(Access::step(client, settings_get));
            }
        }
        if (client.connected()) {
            QVERIFY(!client.timeSyncBusy() && !client.timeSynced() && !zone.busy());
            QVERIFY(!client.timeSyncError().isEmpty());
            QVERIFY(!Access::hasTimeSet(client));
            QCOMPARE(client.simulator()->now(), uint64_t(0));
            if (failure != "timeout")
                QVERIFY(!zone.error().isEmpty());
        }
        local = QDateTime::currentDateTimeUtc().toOffsetFromUtc(10800);
        client.startSimulator();
        QTRY_VERIFY(client.timeSynced());
        QCOMPARE(zone.watchOffset(), QString("+03:00"));
        QVERIFY(client.timeSyncError().isEmpty() && zone.error().isEmpty());
    }
    void manualSyncDuringOffsetCheck() {
        using enum flint::Method;
        QSettings().setValue("connection/followComputerTimeZone", true);
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::pending(client, settings_get) && zone.busy());
        const auto before = requests(client);
        client.syncTime();
        client.syncTime();
        QVERIFY(client.timeSyncBusy() && !Access::hasTimeSet(client));
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QVERIFY(!zone.busy() && !zone.error().isEmpty());
        QVERIFY(Access::pending(client, time_set));
        client.syncTime();
        QCOMPARE(requests(client), before + 1);
        QVERIFY(!client.timeSynced());
        QVERIFY(Access::step(client, time_set));
        QVERIFY(!Access::hasTimeSet(client));
        QTRY_VERIFY(client.timeSynced());
        QVERIFY(client.timeSyncError().isEmpty() && !zone.error().isEmpty());
    }
    void manualSyncDeadlineAndReconnect() {
        using enum flint::Method;
        QSettings().setValue("connection/followComputerTimeZone", true);
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        client.syncTime();
        Access::expireDeadline(client);
        client.syncTime(); // A duplicate cannot restart the deadline.
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QVERIFY(!Access::hasTimeSet(client) && !client.timeSyncBusy());
        QVERIFY(!client.timeSynced() && !client.timeSyncError().isEmpty());

        zone.refresh();
        client.syncTime();
        QVERIFY(client.timeSyncBusy() && !Access::hasTimeSet(client));
        client.disconnectDevice();
        QVERIFY(!client.timeSyncBusy() && client.timeSyncError().isEmpty());
        QVERIFY(!Access::hasTimeSet(client));

        // A new automatic request cannot inherit the cancelled manual override.
        client.setAutoSyncTime(true);
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(Access::step(client, info));
        QVERIFY(client.timeSyncBusy());
        client.syncTime(); // A duplicate cannot turn automatic sync into manual sync.
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QVERIFY(!Access::hasTimeSet(client) && !client.timeSyncBusy());
        QVERIFY(!client.timeSynced() && !client.timeSyncError().isEmpty());
        client.syncTime();
        QVERIFY(Access::pending(client, time_set));
        QTRY_VERIFY(client.timeSynced());
    }
    void manualOffsetDoesNotBlockAutomaticSync() {
        using enum flint::Method;
        PlatformClient client;
        WatchTimeZone zone(&client, [] { return QDateTime::currentDateTimeUtc(); });
        client.startSimulator();
        QVERIFY(Access::step(client, hello));
        QVERIFY(!zone.followComputer() && Access::hasTimeSet(client));
        QVERIFY(Access::step(client, info));
        QVERIFY(Access::reply(client, settings_get, flint::Error::io_error));
        QTRY_VERIFY(client.timeSynced());
        QVERIFY(!zone.error().isEmpty());
    }
    void manualAndReconnect() {
        PlatformClient client;
        client.setAutoSyncTime(false);
        auto local = QDateTime::currentDateTimeUtc().toOffsetFromUtc(20700);
        WatchTimeZone zone(&client, [&] { return local; });
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        const auto original = zone.watchOffset();
        zone.setFollowComputer(true);
        QTRY_VERIFY(!zone.busy());
        QCOMPARE(zone.watchOffset(), QString("+05:45"));
        client.disconnectDevice();
        QVERIFY(!zone.busy() && zone.watchOffset().isEmpty());
        local = local.toOffsetFromUtc(-12600);
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "-03:30");
        QVERIFY(!client.timeSynced());
        zone.setFollowComputer(false);
        QTRY_VERIFY(!zone.busy());
        zone.applyManual("+08:45");
        QTRY_VERIFY(!zone.busy());
        local = local.toUTC();
        const auto before = requests(client);
        zone.checkComputer();
        QCOMPARE(zone.computerOffset(), QString("+00:00"));
        QCOMPARE(requests(client), before);
        QCOMPARE(zone.watchOffset(), QString("+08:45"));
        client.syncTime();
        QTRY_VERIFY(client.timeSynced());
        QCOMPARE(zone.watchOffset(), QString("+08:45"));
        client.startSimulator(); // A fresh watch owns its own offset, even on the same PC.
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == original);
        QVERIFY(!zone.followComputer());
    }
    void daylightSaving() {
        const QTimeZone zoneId("America/New_York");
        QVERIFY(zoneId.isValid());
        auto utc = QDateTime(QDate(2026, 3, 8), QTime(6, 59), QTimeZone::UTC);
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client, [&] { return utc.toTimeZone(zoneId); });
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        zone.setFollowComputer(true);
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "-05:00");
        const auto before = requests(client);
        zone.checkComputer();
        QCOMPARE(requests(client), before);
        utc = utc.addSecs(60);
        zone.checkComputer();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "-04:00");
        utc = QDateTime(QDate(2026, 11, 1), QTime(6, 0), QTimeZone::UTC);
        zone.checkComputer();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "-05:00");
        WatchTimeZone restored(&client);
        QVERIFY(restored.followComputer());
    }
#ifdef Q_OS_UNIX
    void systemZoneChange() {
        const auto original = qgetenv("TZ");
        const auto restore = qScopeGuard([&] {
            if (original.isNull())
                qunsetenv("TZ");
            else
                qputenv("TZ", original);
            tzset();
        });
        QVERIFY(qputenv("TZ", "UTC0"));
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        zone.setFollowComputer(true);
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+00:00");
        QVERIFY(qputenv("TZ", "Asia/Kathmandu"));
        zone.checkComputer();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+05:45");
    }
#endif
    void changeDuringWrite() {
        auto local = QDateTime::currentDateTimeUtc();
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client, [&] { return local; });
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        zone.setFollowComputer(true);
        QVERIFY(
            Access::reply(client, flint::Method::settings_get, flint::Error::ok, settings("180")));
        QVERIFY(Access::pending(client, flint::Method::settings_set));
        local = local.toOffsetFromUtc(-12600);
        zone.checkComputer();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "-03:30");
        QVERIFY(zone.error().isEmpty());
        QVERIFY(zone.timer_.isActive());
        client.disconnectDevice();
        QVERIFY(!zone.timer_.isActive());
    }
    void unsupportedAndDenied() {
        QDateTime local;
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client, [&] { return local; });
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        const auto original = zone.watchOffset();
        zone.setFollowComputer(true);
        QTRY_VERIFY(!zone.busy());
        QVERIFY(!zone.error().isEmpty() && zone.computerOffset().isEmpty());
        QCOMPARE(zone.watchOffset(), original);
        const auto before = requests(client);
        local = QDateTime::currentDateTimeUtc().toOffsetFromUtc(30);
        zone.checkComputer();
        QVERIFY(zone.computerOffset().isEmpty());
        local = local.toOffsetFromUtc(15 * 3600);
        zone.checkComputer();
        QVERIFY(zone.computerOffset().isEmpty());
        QCOMPARE(requests(client), before);
        local = local.toUTC();
        zone.checkComputer();
        QVERIFY(
            Access::reply(client, flint::Method::settings_get, flint::Error::ok, settings("180")));
        QVERIFY(Access::reply(client, flint::Method::settings_set, flint::Error::io_error));
        QTRY_VERIFY(!zone.busy());
        QCOMPARE(zone.watchOffset(), original);
        QVERIFY(zone.error().contains(platformError(flint::Error::io_error)));
        client.syncTime();
        QTRY_VERIFY(client.timeSynced());
        QVERIFY(!zone.error().isEmpty());
        zone.refresh();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == "+00:00");
        QVERIFY(zone.error().isEmpty());
    }
    void rejectInvalidInputAndReplies() {
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        const auto before = requests(client);
        QCOMPARE(zone.normalizedOffset("−3:30"), QString("-03:30"));
        QCOMPARE(zone.normalizedOffset("-00:00"), QString("+00:00"));
        zone.applyManual(zone.watchOffset());
        for (const auto *text : {"", "1:00", "+14:01", "-12:01", "+03:60", "+00:0", "+03:00x",
                 " -03:00", "+03:00\n", "+100:00", "-99:00"}) {
            QVERIFY(zone.normalizedOffset(text).isEmpty());
            zone.applyManual(text);
        }
        QCOMPARE(requests(client), before);
        for (const auto *bad : {"841", "-721", "1x", "0 ", "", "9999999999999"}) {
            zone.refresh();
            QVERIFY(Access::reply(
                client, flint::Method::settings_get, flint::Error::ok, settings(bad)));
            QVERIFY(!zone.busy() && zone.watchOffset().isEmpty() && !zone.error().isEmpty());
        }
        zone.setFollowComputer(true);
        QVERIFY(Access::reply(client, flint::Method::settings_get, flint::Error::ok, {0, 0}));
        QVERIFY(!zone.busy() && !zone.error().isEmpty());
        QVERIFY(!Access::pending(client, flint::Method::settings_set));
    }
    void confirmWrites() {
        PlatformClient client;
        client.setAutoSyncTime(false);
        WatchTimeZone zone(&client);
        client.startSimulator();
        QTRY_VERIFY(!zone.watchOffset().isEmpty() && !zone.busy());
        const auto original = zone.watchOffset();
        zone.applyManual("+05:45");
        QVERIFY(
            Access::reply(client, flint::Method::settings_set, flint::Error::permission_denied));
        QTRY_VERIFY(!zone.busy());
        QCOMPARE(zone.watchOffset(), original);
        QVERIFY(zone.error().contains(platformError(flint::Error::permission_denied)));
        zone.applyManual("-03:30");
        QVERIFY(Access::reply(client, flint::Method::settings_set, flint::Error::ok));
        QVERIFY(zone.busy());
        QVERIFY(
            Access::reply(client, flint::Method::settings_get, flint::Error::ok, settings("0")));
        QCOMPARE(zone.watchOffset(), QString("+00:00"));
        QVERIFY(zone.error().contains(platformError(flint::Error::conflict)));
        zone.applyManual("+05:45");
        client.disconnectDevice();
        QVERIFY(!zone.busy() && zone.watchOffset().isEmpty());
        client.startSimulator();
        QTRY_VERIFY(!zone.busy() && zone.watchOffset() == original);
    }
};
QTEST_GUILESS_MAIN(TimeZoneTests)
#include "timezone.moc"
