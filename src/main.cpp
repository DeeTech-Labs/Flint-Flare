#include "FlareApplication.h"
#include "SmokeSteps.h"
#include "localization/Localization.h"
#include "platform_app/BackgroundServices.h"
#include "platform_app/DeviceDiagnostics.h"
#include "platform_app/CompanionService.h"
#include "platform_app/IgniteHub.h"
#include "platform_app/PlatformClient.h"
#include "platform_app/Preview.h"
#include "platform_app/Sensors.h"
#include "platform_app/Studio.h"
#include "platform_app/WatchTimeZone.h"
#include "services/BackgroundAgent.h"
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <cstdio>
int main(int argc, char **argv) {
    QQuickStyle::setStyle("Basic");
    FlareApplication app(argc, argv);
    app.setOrganizationName("DeeTech Labs");
    app.setApplicationName("Flint Flare");
    app.setApplicationVersion(FLINT_FLARE_VERSION);
    QCommandLineParser args;
    args.addHelpOption();
    args.addVersionOption();
    args.addOption({"smoke", "Run the offline simulator/QML verification and exit."});
    args.addOption({"capture", "Save an offline UI screenshot.", "path"});
    args.addOption({"background-package",
        "Use a background-service package for the isolated offline UI test (requires --smoke).",
        "path"});
    args.process(app);
    std::unique_ptr<QTemporaryDir> testPreferences;
    if (args.isSet("smoke")) {
        testPreferences = std::make_unique<QTemporaryDir>();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, testPreferences->path());
    }
    if (!args.isSet("smoke")) {
        QSettings previous("DeeTech Labs", "FlinT Desktop");
        QSettings current;
        if (!current.value("migration/desktopSettings", false).toBool()) {
            for (const auto &key : previous.allKeys()) {
                if (!current.contains(key))
                    current.setValue(key, previous.value(key));
            }
            current.setValue("migration/desktopSettings", true);
            current.sync();
        }
    }
    Localization localization;
    BackgroundAgent backgroundAgent;
    PlatformClient client;
    WatchTimeZone watchTimeZone(&client);
    IgniteHub hub(&client);
    Preview preview(&client);
    CompanionService companion(&client);
    Studio studio;
    app.guardStudio(studio.canvas());
    QObject::connect(&app, &FlareApplication::quitRequested, &backgroundAgent,
        &BackgroundAgent::quitRequested);
    DeviceDiagnostics deviceDiagnostics{&client};
    Sensors sensors(&client);
    BackgroundServices backgroundServices(&client);
    QQmlApplicationEngine engine;
    engine.addImageProvider("ignite", new PreviewProvider(&preview));
    engine.rootContext()->setContextProperty("client", &client);
    engine.rootContext()->setContextProperty("watchTimeZone", &watchTimeZone);
    QObject::connect(
        &localization, &Localization::languageChanged, &watchTimeZone, &WatchTimeZone::changed);
    engine.rootContext()->setContextProperty("localization", &localization);
    engine.rootContext()->setContextProperty("backgroundAgent", &backgroundAgent);
    QObject::connect(
        &localization, &Localization::languageChanged, &engine, &QQmlEngine::retranslate);
    QObject::connect(&localization, &Localization::languageChanged, &backgroundServices,
        &BackgroundServices::changed);
    engine.rootContext()->setContextProperty("hub", &hub);
    engine.rootContext()->setContextProperty("preview", &preview);
    engine.rootContext()->setContextProperty("companion", &companion);
    engine.rootContext()->setContextProperty("studio", &studio);
    engine.rootContext()->setContextProperty("sensors", &sensors);
    engine.rootContext()->setContextProperty("deviceDiagnostics", &deviceDiagnostics);
    engine.rootContext()->setContextProperty("backgroundServices", &backgroundServices);
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{"offline", args.isSet("smoke")}});
    engine.loadFromModule("Flint.Flare", "Main");
    QObject::connect(&backgroundAgent, &BackgroundAgent::showWindow, &engine, [&engine] {
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });
    if (args.isSet("smoke") && args.isSet("background-package")) {
        auto *theme = engine.singletonInstance<QObject *>(qmlTypeId("Flint.Flare", 1, 0, "Theme"));
        theme->setProperty("animations", false);
        theme->setProperty("mode", 2);
        localization.setLanguage("ru");
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        if (!window)
            return 1;
        window->setWidth(1320);
        window->setHeight(1000);
        SmokeSteps steps(window, args.value("capture"));
        steps.observe(&client, &PlatformClient::changed);
        steps.observe(&hub, &IgniteHub::changed);
        steps.observe(&backgroundServices, &BackgroundServices::changed);
        steps.observe(&sensors, &Sensors::changed);
        window->setProperty("section", 2);
        QObject::connect(&client, &PlatformClient::failure, &steps, [&](const QString &message) {
            fprintf(stderr, "Background UI: %s\n", qPrintable(message));
            steps.finish(2);
        });
        struct CaptureState {
            int phase{}, grants{};
        };
        const auto state = std::make_shared<CaptureState>();
        steps.onStep([&, state, window, theme] {
            QVariantMap worker;
            for (const auto &entry : backgroundServices.services()) {
                const auto row = entry.toMap();
                if (row.value("package") == "demo.thermometer-service" &&
                    row.value("component") == "worker")
                    worker = row;
            }
            switch (state->phase) {
            case 0:
                if (!client.connected() || hub.packages().empty())
                    return;
                state->phase = 1;
                hub.install(QUrl::fromLocalFile(args.value("background-package")));
                return;
            case 1: {
                if (hub.busy() || hub.progress() != 1)
                    return;
                // Repeater delegates are visual children, not necessarily QObject children.
                const auto findAction = [](auto &&find, QQuickItem *item) -> QQuickItem * {
                    if (item->objectName() == "manageService-demo.thermometer-service/worker")
                        return item;
                    for (auto *child : item->childItems())
                        if (auto *action = find(find, child))
                            return action;
                    return nullptr;
                };
                auto *action = findAction(findAction, window->contentItem());
                // The catalog can arrive before the asynchronous package card is ready.
                // Its Loader does not emit another hub signal when the action appears.
                if (!action) {
                    steps.afterFrame();
                    return;
                }
                if (!action->isEnabled() || !QMetaObject::invokeMethod(action, "clicked") ||
                    window->property("section").toInt() != 4 || hub.busy()) {
                    fprintf(stderr, "Hub service action did not open Diagnostics\n");
                    steps.finish(6);
                    return;
                }
                state->phase = 7;
                return;
            }
            case 7:
                if (backgroundServices.busy() || worker.empty())
                    return;
                state->phase = 2;
                backgroundServices.grant(
                    "demo.thermometer-service", "app.background.execute", true);
                return;
            case 2:
                if (backgroundServices.busy() || !worker.value("executeGranted").toBool())
                    return;
                state->phase = 3;
                for (const auto &permission : {"sensors.temperature", "sensors.humidity"}) {
                    flint::Writer w;
                    w.text("demo.thermometer-service");
                    w.text(permission);
                    w.text("");
                    w.n(1, 1);
                    client.request(flint::Method::permission_set, std::move(w.data),
                        [&, state](auto error, auto) {
                            if (error != flint::Error::ok) {
                                steps.finish(3);
                                return;
                            }
                            ++state->grants;
                            steps.wake();
                        });
                }
                return;
            case 3:
                if (state->grants != 2 || backgroundServices.busy())
                    return;
                state->phase = 4;
                backgroundServices.control(0, "demo.thermometer-service", "worker");
                return;
            case 4:
                if (backgroundServices.busy() || worker.value("state").toInt() != 2 ||
                    worker.value("callbacks").toULongLong() == 0)
                    return;
                state->phase = 5;
                steps.afterFrame();
                return;
            case 5:
                if (steps.loadingItems()) {
                    steps.afterFrame();
                    return;
                }
                if (!steps.capture())
                    return;
                state->phase = 6;
                window->setWidth(540);
                theme->setProperty("mode", 1);
                localization.setLanguage("en");
                sensors.refresh();
                steps.afterFrame();
                return;
            case 6:
                if (steps.loadingItems()) {
                    steps.afterFrame();
                    return;
                }
                if (!steps.capture(".narrow.png"))
                    return;
                if (!steps.finish(0))
                    return;
                printf("Background service panel: actual running Core service, wide RU and narrow "
                       "EN layouts passed\n");
                return;
            }
        });
        QTimer::singleShot(0, &client, &PlatformClient::startScenarioSimulator);
        return steps.run(20000, 5, [&, state] {
            fprintf(stderr, "Background UI timeout: phase=%d, hub=%s, services=%s\n", state->phase,
                qPrintable(hub.message()), qPrintable(backgroundServices.message()));
        });
    }
    if (args.isSet("smoke")) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        if (!window)
            return 1;
        SmokeSteps steps(window, args.value("capture"));
        steps.observe(&client, &PlatformClient::changed);
        steps.observe(&client, &PlatformClient::timeSyncChanged);
        steps.observe(&hub, &IgniteHub::changed);
        steps.observe(&preview, &Preview::changed);
        steps.observe(&watchTimeZone, &WatchTimeZone::changed);
        steps.observe(&sensors, &Sensors::changed);
        // Keep layout captures deterministic and exercise the reduced-motion path.
        auto *theme = engine.singletonInstance<QObject *>(qmlTypeId("Flint.Flare", 1, 0, "Theme"));
        theme->setProperty("animations", false);
        theme->setProperty("mode", 2);
        localization.setLanguage("ru");
        QObject::connect(&client, &PlatformClient::failure, &steps, [&](const QString &message) {
            fprintf(stderr, "%s\n", qPrintable(message));
            steps.finish(2);
        });
        struct OfflineState {
            QTemporaryDir files;
            int phase = 0;
            int page = 0;
            int zoneStep = 0;
            int profileStep = 0;
            bool checkingHub = false;
            double motionPhase = 0;
        };
        const auto state = std::make_shared<OfflineState>();
        const auto factoryCount = QDir(":/factory").entryList({"*.ignit"}, QDir::Files).size();
        steps.onStep([&, state, theme, factoryCount] {
            if (!client.connected() && state->phase != 10)
                return;
            const QString sampleId = "example.pc-monitor";
            bool installed = false;
            for (const auto &entry : hub.packages()) {
                if (entry.toMap().value("id").toString() == sampleId)
                    installed = true;
            }
            bool consentKnown = false;
            bool consentEnabled = false;
            for (const auto &entry : hub.permissions()) {
                const auto permission = entry.toMap();
                if (permission.value("name") == "companion.pc.metrics") {
                    consentKnown = true;
                    consentEnabled = permission.value("enabled").toBool();
                }
            }
            switch (state->phase) {
            case 0: {
                if (hub.packages().size() != factoryCount || preview.status().isEmpty() ||
                    client.info().value("epoch").toULongLong() < 1700000000ULL ||
                    !client.timeSynced())
                    return;
                auto *sync = window ? window->findChild<QObject *>("syncTimeButton") : nullptr;
                if (!sync || !QMetaObject::invokeMethod(sync, "clicked") ||
                    !client.timeSyncBusy() || sync->property("enabled").toBool()) {
                    fprintf(stderr, "Overview synchronization did not expose its pending state\n");
                    steps.finish(16);
                    return;
                }
                const auto path = state->files.path() + "/sample.ignit";
                if (!QFile::copy(":/samples/sample.ignit", path)) {
                    steps.finish(5);
                    return;
                }
                state->phase = 1;
                hub.install(QUrl::fromLocalFile(path));
                auto *permissions = window->findChild<QObject *>("permissionsAction");
                auto *operation = window->findChild<QObject *>("hubOperationStatus");
                QMetaObject::invokeMethod(permissions, "clicked");
                const auto installMessage = hub.message();
                hub.select(hub.packages().first().toMap().value("id").toString());
                if (!hub.busy() || !operation || !operation->property("visible").toBool() ||
                    installMessage.isEmpty() || hub.message() != installMessage) {
                    fprintf(stderr, "Permissions route hid the active installation\n");
                    steps.finish(17);
                    return;
                }
                window->setProperty("section", 0);
                return;
            }
            case 1:
                if (!installed || hub.busy())
                    return;
                state->phase = 2;
                hub.openComponent(sampleId, "main");
                return;
            case 2:
                if (client.info().value("active") != sampleId)
                    return;
                state->phase = 3;
                hub.select(sampleId);
                return;
            case 3:
                if (!consentKnown)
                    return;
                state->phase = 4;
                hub.grant("companion.pc.metrics", "cpu,ram", true);
                return;
            case 4:
                if (!consentEnabled)
                    return;
                state->phase = -1;
                {
                    flint::Writer sample;
                    sample.n(2500);
                    sample.n(5000);
                    client.request(
                        flint::Method::metrics, sample.data, [&, state](auto error, auto) {
                            if (error != flint::Error::ok) {
                                steps.finish(6);
                                return;
                            }
                            state->phase = 5;
                            steps.wake();
                        });
                }
                return;
            case 5:
                state->phase = 6;
                hub.grant("companion.pc.metrics", "cpu,ram", false);
                return;
            case 6:
                if (!consentKnown || consentEnabled)
                    return;
                state->phase = 7;
                hub.remove(sampleId);
                return;
            case 7:
                if (installed || hub.packages().size() != factoryCount || hub.busy())
                    return;
                state->phase = 8;
                state->page = 1;
                steps.afterFrame();
                return;
            case 8: {
                auto *pages = window->findChild<QQuickItem *>("pageStack");
                const int expectedPage = state->checkingHub ? 2 : (state->page - 1) % 7;
                auto *current =
                    pages ? pages->property("currentItem").value<QQuickItem *>() : nullptr;
                if (!current || pages->property("count").toInt() != 7 ||
                    pages->property("currentIndex").toInt() != expectedPage ||
                    window->width() != (state->page <= 7 ? 1320 : 540) || current->width() <= 0 ||
                    current->height() <= 0) {
                    fprintf(stderr, "Unexpected page layout at step %d\n", state->page);
                    steps.finish(7);
                    return;
                }
                if (qAbs(current->mapToItem(pages, QPointF()).x()) > 1) {
                    steps.afterFrame();
                    return;
                }
                if (expectedPage == 2 && steps.loadingItems()) {
                    steps.afterFrame();
                    return;
                }
                if (!state->checkingHub && (state->page == 1 || state->page == 8)) {
                    auto *card = window->findChild<QQuickItem *>("overviewPreview");
                    auto *caption = card ? card->findChild<QQuickItem *>("previewStatus") : nullptr;
                    auto *back = window->findChild<QObject *>("backButton");
                    auto *connection = window->findChild<QObject *>("connectionButton");
                    if (!card || !caption || !back || !connection ||
                        back->property("accessibleName").toString().isEmpty() ||
                        connection->property("accessibleName").toString().isEmpty() ||
                        caption->mapToItem(card, QPointF(0, caption->height())).y() >
                            card->height()) {
                        fprintf(stderr, "Overview preview or accessible navigation is invalid\n");
                        steps.finish(12);
                        return;
                    }
                    if (!steps.capture(state->page == 1 ? ".overview.png" : ".overview-narrow.png"))
                        return;
                    auto *permissions = window->findChild<QObject *>("permissionsAction");
                    auto *hubAction = window->findChild<QObject *>("hubAction");
                    auto *gallery = window->findChild<QObject *>("igniteHubPage");
                    auto *picker = window->findChild<QObject *>("permissionApplicationPicker");
                    if (!permissions || !hubAction || !gallery || !picker ||
                        !QMetaObject::invokeMethod(permissions, "clicked") ||
                        window->property("section").toInt() != 2 ||
                        gallery->property("currentTab").toInt() != 1) {
                        fprintf(
                            stderr, "Overview permissions action did not open its destination\n");
                        steps.finish(13);
                        return;
                    }
                    picker->setProperty("currentIndex", 0);
                    if (!QMetaObject::invokeMethod(picker, "activated", Q_ARG(int, 0)) ||
                        hub.selected() != hub.packages().first().toMap().value("id").toString()) {
                        fprintf(stderr, "Permission application selection failed\n");
                        steps.finish(14);
                        return;
                    }
                    auto *consent = window->findChild<QObject *>("permissionConsent");
                    if (!consent) {
                        steps.finish(18);
                        return;
                    }
                    consent->setProperty("packageId", hub.selected());
                    QMetaObject::invokeMethod(consent, "open");
                    hub.select(hub.packages()[1].toMap().value("id").toString());
                    const auto requests = client.diagnostics().value("requests");
                    QMetaObject::invokeMethod(consent, "accepted");
                    if (consent->property("visible").toBool() ||
                        client.diagnostics().value("requests") != requests) {
                        fprintf(stderr, "Stale permission consent remained actionable\n");
                        steps.finish(18);
                        return;
                    }
                    QMetaObject::invokeMethod(hubAction, "clicked");
                    if (gallery->property("currentTab").toInt() != 0) {
                        steps.finish(15);
                        return;
                    }
                    // The Hub action starts loading the package cards. Keep its page
                    // active until the card loaders finish before moving to My watch.
                    state->checkingHub = true;
                    steps.afterFrame();
                    return;
                }
                state->checkingHub = false;
                if (!window->findChild<QObject *>("watchDetails") ||
                    window->findChild<QObject *>("watchEmptyState")) {
                    fprintf(stderr, "Connected watch information is missing\n");
                    steps.finish(8);
                    return;
                }
                if (state->page == 2 || state->page == 9) {
                    auto *watchPage = window->findChild<QObject *>("watchPage");
                    if (!watchPage || !window->findChild<QObject *>("watchControls")) {
                        fprintf(stderr, "Watch settings failed to open\n");
                        steps.finish(11);
                        return;
                    }
                    if (watchTimeZone.busy())
                        return;
                    auto *toggle = watchPage->findChild<QObject *>("followComputerZone");
                    auto *field = watchPage->findChild<QObject *>("manualWatchOffset");
                    auto *apply = watchPage->findChild<QObject *>("applyWatchOffset");
                    auto *scroll = watchPage->property("contentItem").value<QQuickItem *>();
                    if (!toggle || !field || !apply || !scroll ||
                        !watchTimeZone.error().isEmpty()) {
                        fprintf(stderr, "Time zone controls unavailable: %s\n",
                            qPrintable(watchTimeZone.error()));
                        steps.finish(21);
                        return;
                    }
                    const bool narrow = state->page == 9;
                    if (sensors.settingsBusy())
                        return;
                    auto *card = watchPage->findChild<QQuickItem *>("powerProfileCard");
                    auto *picker = watchPage->findChild<QQuickItem *>("powerProfilePicker");
                    auto *save = watchPage->findChild<QQuickItem *>("applyPowerProfile");
                    const auto confirmed = sensors.settings().value("power_profile").toString();
                    // Both widths share one Spark simulator session. The narrow pass starts
                    // with the economy profile applied by the wide pass.
                    const auto initial = narrow ? "economy" : "balanced";
                    const auto requested = narrow ? "balanced" : "economy";
                    const auto expected = state->profileStep == 0 ? initial : requested;
                    if (confirmed != expected) {
                        fprintf(stderr, "Simulator power profile %s: expected %s, got '%s'\n",
                            state->profileStep == 0 ? "before apply" : "after apply", expected,
                            qPrintable(confirmed));
                        steps.finish(22);
                        return;
                    }
                    if (!card || !picker || !save || !picker->isVisible() || !save->isVisible()) {
                        fprintf(stderr, "Simulator power profile controls are missing\n");
                        steps.finish(22);
                        return;
                    }
                    const int index = narrow ? 0 : 2;
                    if (state->profileStep == 0) {
                        if (picker->property("count").toInt() != 5 ||
                            !QMetaObject::invokeMethod(picker, "activated", Q_ARG(int, index)) ||
                            !save->isEnabled() || !QMetaObject::invokeMethod(save, "clicked")) {
                            fprintf(stderr, "Could not select power profile\n");
                            steps.finish(22);
                            return;
                        }
                        state->profileStep = 1;
                        steps.afterFrame();
                        return;
                    }
                    if (state->profileStep == 1) {
                        if (picker->property("currentIndex").toInt() != index ||
                            save->isEnabled()) {
                            fprintf(stderr, "Power profile readback failed\n");
                            steps.finish(22);
                            return;
                        }
                        state->profileStep = 2;
                        if (args.isSet("capture")) {
                            scroll->setProperty("contentY",
                                scroll->property("contentY").toDouble() +
                                    card->mapToItem(scroll, QPointF()).y());
                            steps.afterFrame();
                            return;
                        }
                    }
                    if (state->profileStep == 2) {
                        if (!steps.capture(narrow ? ".power-narrow.png" : ".power.png"))
                            return;
                        state->profileStep = 3;
                    }
                    if (state->zoneStep == 0) {
                        if (!narrow) {
                            field->setProperty("text", "+05:45");
                            if (!apply->property("enabled").toBool() ||
                                !QMetaObject::invokeMethod(apply, "clicked")) {
                                steps.finish(21);
                                return;
                            }
                        } else {
                            toggle->setProperty("checked", true);
                            QMetaObject::invokeMethod(toggle, "toggled");
                        }
                        ++state->zoneStep;
                        steps.afterFrame();
                        return;
                    }
                    if (state->zoneStep == 1) {
                        const auto expected = narrow ? watchTimeZone.computerOffset() : "+05:45";
                        if (watchTimeZone.followComputer() != narrow ||
                            watchTimeZone.watchOffset() != expected) {
                            fprintf(stderr, "Incorrect confirmed offset in watch settings\n");
                            steps.finish(21);
                            return;
                        }
                        auto *history = watchPage->findChild<QQuickItem *>("lastWatchSync");
                        auto *warning = watchPage->findChild<QQuickItem *>("watchTimeWarning");
                        if (!history || !history->isVisible() || !warning || warning->isVisible() ||
                            watchTimeZone.lastSync().isEmpty() ||
                            !watchTimeZone.lastSync().endsWith(" UTC" + expected) ||
                            !history->property("text").toString().contains(
                                watchTimeZone.lastSync())) {
                            fprintf(stderr,
                                "Missing or incorrect last synchronization in watch settings\n");
                            steps.finish(21);
                            return;
                        }
                        if (args.isSet("capture")) {
                            scroll->setProperty("contentY",
                                qMax(0.0,
                                    scroll->property("contentHeight").toDouble() -
                                        scroll->height()));
                            ++state->zoneStep;
                            steps.afterFrame();
                            return;
                        }
                    }
                    if (args.isSet("capture")) {
                        if (!steps.capture(narrow ? ".zone-narrow.png" : ".zone.png"))
                            return;
                        scroll->setProperty("contentY", 0);
                    }
                    state->zoneStep = 0;
                    state->profileStep = 0;
                    watchPage->setProperty("settingsExpanded", false);
                    if (!steps.capture(state->page == 2 ? ".watch.png" : ".watch-narrow.png"))
                        return;
                }
                if (state->page == 14) {
                    state->phase = 9;
                    window->setWidth(1320);
                    window->setProperty("section", 1);
                    steps.afterFrame();
                    return;
                }
                if (state->page == 7) {
                    theme->setProperty("mode", 1);
                    localization.setLanguage("en");
                }
                window->setWidth(state->page < 7 ? 1320 : 540);
                window->setProperty("section", state->page % 7);
                if (state->page % 7 == 1)
                    window->findChild<QObject *>("watchPage")
                        ->setProperty("settingsExpanded", true);
                ++state->page;
                steps.afterFrame();
                return;
            }
            case 9: {
                auto *consent = window->findChild<QObject *>("permissionConsent");
                consent->setProperty("packageId", hub.selected());
                QMetaObject::invokeMethod(consent, "open");
                client.disconnectDevice();
                if (consent->property("visible").toBool()) {
                    steps.finish(19);
                    return;
                }
                state->phase = 10;
                steps.afterFrame();
                return;
            }
            case 10: {
                auto *connectButton = window->findChild<QObject *>("watchConnectButton");
                if (!window->findChild<QObject *>("watchEmptyState") ||
                    window->findChild<QObject *>("watchDetails") || !connectButton ||
                    !client.info().isEmpty()) {
                    fprintf(stderr, "Disconnected watch still shows device information\n");
                    steps.finish(9);
                    return;
                }
                if (!steps.capture(
                        state->page == 14 ? ".watch-empty.png" : ".watch-empty-narrow.png"))
                    return;
                if (state->page == 14) {
                    window->setWidth(540);
                    ++state->page;
                    steps.afterFrame();
                    return;
                }
                QMetaObject::invokeMethod(connectButton, "clicked");
                if (window->property("section").toInt() != 6) {
                    fprintf(stderr, "Watch connection action did not open connection page\n");
                    steps.finish(10);
                    return;
                }
                client.startScenarioSimulator();
                theme->setProperty("mode", 2);
                localization.setLanguage("ru");
                window->setWidth(1320);
                window->setProperty("section", 0);
                state->phase = 11;
                steps.afterFrame();
                return;
            }
            case 11:
            case 12: {
                if (!client.timeSynced() || watchTimeZone.busy())
                    return;
                // Reconnecting on Overview also prepares the adjacent watch page.
                if (steps.loadingItems() || !window->findChild<QObject *>("watchDetails")) {
                    steps.afterFrame();
                    return;
                }
                if (!watchTimeZone.followComputer() || watchTimeZone.watchOffset().isEmpty() ||
                    watchTimeZone.watchOffset() != watchTimeZone.computerOffset()) {
                    fprintf(stderr, "Incorrect time zone after reconnect\n");
                    steps.finish(21);
                    return;
                }
                auto *atmosphere = window->findChild<QObject *>("heroAtmosphere");
                auto *clock =
                    atmosphere ? atmosphere->findChild<QObject *>("atmosphereClock") : nullptr;
                if (!clock) {
                    steps.finish(20);
                    return;
                }
                if (state->phase == 11) {
                    state->motionPhase = atmosphere->property("phase").toDouble();
                    state->phase = 12;
                    theme->setProperty("animations", true);
                    window->requestActivate();
                    steps.afterFrame();
                    return;
                }
                const bool running = atmosphere->property("motionRunning").toBool() &&
                    atmosphere->property("gpuAvailable").toBool();
                const bool advanced = atmosphere->property("phase").toDouble() > state->motionPhase;
                if (running && !advanced && clock->property("running").toBool()) {
                    steps.afterFrame();
                    return;
                }
                if (running != clock->property("running").toBool()) {
                    fprintf(stderr, "Hero background clock did not respect its motion state\n");
                    steps.finish(20);
                    return;
                }
                theme->setProperty("animations", false);
                if (clock->property("running").toBool()) {
                    steps.finish(20);
                    return;
                }
                printf("Hero background: GPU=%d, active=%d, advanced=%d; reduced motion paused\n",
                    atmosphere->property("gpuAvailable").toBool(), window->isActive(), advanced);
                if (!steps.capture() || !steps.finish(0))
                    return;
                printf("Offline QML, all seven pages at two widths, watch disconnect/connect "
                       "action, binary handshake, Hub "
                       "install/launch/remove, consent/revocation, time zone modes and shared "
                       "preview: passed\n");
                return;
            }
            default:
                return;
            }
        });
        QTimer::singleShot(0, &client, &PlatformClient::startScenarioSimulator);
        return steps.run(15000, 4, [&, state, factoryCount] {
            fprintf(stderr,
                "Offline smoke test timed out: %s; phase=%d, page=%d, zoneStep=%d, "
                "packages=%lld/%lld, preview=%s, "
                "synced=%d\n",
                qPrintable(client.status()), state->phase, state->page, state->zoneStep,
                static_cast<long long>(hub.packages().size()), static_cast<long long>(factoryCount),
                qPrintable(preview.status()), client.timeSynced());
        });
    }
    return app.exec();
}
