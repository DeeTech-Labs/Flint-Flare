#pragma once

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QQmlIncubator>
#include <QQuickWindow>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <utility>

// The simulator can emit multiple signals synchronously from one reply. Check the resulting
// state once on the GUI event loop. UI changes additionally require a rendered frame.
class SmokeSteps final : public QObject {
public:
    SmokeSteps(QQuickWindow *window, QString capturePath)
        : window_(window), capturePath_(std::move(capturePath)) {
        next_.setSingleShot(true);
    }

    template <class Sender, class Signal> void observe(Sender *sender, Signal signal) {
        connect(sender, signal, this, &SmokeSteps::wake);
    }

    void onStep(std::function<void()> check) {
        connect(&next_, &QTimer::timeout, this, [this, check = std::move(check)] {
            if (deadline_.hasExpired())
                finish(timeoutCode_);
            else
                check();
        });
    }

    void wake() {
        if (!finished_ && !waitingForFrame_ && !next_.isActive())
            next_.start(0);
    }

    bool loadingItems() const {
        return window_->incubationController()->incubatingObjectCount() != 0;
    }

    void afterFrame() {
        if (finished_ || waitingForFrame_)
            return;
        next_.stop();
        waitingForFrame_ = true;
        connect(
            window_, &QQuickWindow::afterRendering, this,
            [this] {
                waitingForFrame_ = false;
                wake();
            },
            Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        window_->update();
    }

    bool capture(const QString &suffix = {}) {
        if (capturePath_.isEmpty())
            return true;
        const auto path = capturePath_ + suffix;
        // PNG stays lossless. Favor faster encoding while the smoke deadline is running.
        const int quality = path.endsWith(".png", Qt::CaseInsensitive) ? 80 : -1;
        if (window_->grabWindow().save(path, nullptr, quality))
            return true;
        fprintf(stderr, "Could not save smoke capture: %s\n", qPrintable(path));
        finish(3);
        return false;
    }

    int run(int timeoutMs, int timeoutCode, std::function<void()> report) {
        timeoutCode_ = timeoutCode;
        report_ = std::move(report);
        deadline_.setRemainingTime(timeoutMs, Qt::PreciseTimer);
        QTimer::singleShot(timeoutMs, Qt::PreciseTimer, this, [this] { finish(timeoutCode_); });
        return QCoreApplication::exec();
    }

    bool finish(int code) {
        if (finished_)
            return false;
        finished_ = true;
        next_.stop();
        // A long render or PNG write can delay the watchdog event. Never report a late pass.
        if (code == timeoutCode_ || (!code && deadline_.hasExpired())) {
            report_();
            code = timeoutCode_;
        }
        QCoreApplication::exit(code);
        return code == 0;
    }

private:
    QQuickWindow *window_;
    QString capturePath_;
    QTimer next_;
    QDeadlineTimer deadline_;
    std::function<void()> report_;
    int timeoutCode_{};
    bool waitingForFrame_{}, finished_{};
};
