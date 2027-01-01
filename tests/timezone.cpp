#include "platform_app/WatchTimeZone.h"

#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>
#include <ctime>

struct PlatformClientTestAccess {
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
