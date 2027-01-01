#pragma once
#ifdef FLINT_BLUEZ_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QUuid>
#include <memory>

// One sender per operation. BlueZ releases this client's pending discovery or
// bonding request when its connection closes, even if a method never replies.
struct BluezBus {
    QString name = "flare-bluez-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QDBusConnection connection = QDBusConnection::connectToBus(QDBusConnection::SystemBus, name);
    QDBusConnection peer = QDBusConnection::systemBus();

    ~BluezBus() {
        QDBusConnection::disconnectFromBus(name);
    }

    // The initial bus handshake is synchronous even when every method is asynchronous.
    template <typename Callback> static void open(QObject *context, Callback ready) {
        using Result = std::shared_ptr<BluezBus>;
        auto *watcher = new QFutureWatcher<Result>(context);
        QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, ready] {
            watcher->deleteLater();
            ready(watcher->result());
        });
        auto promise = std::make_shared<QPromise<Result>>();
        watcher->setFuture(promise->future());
        QThreadPool::globalInstance()->start([promise] {
            promise->start();
            promise->addResult(std::make_shared<BluezBus>());
            promise->finish();
        });
    }
};
#endif
