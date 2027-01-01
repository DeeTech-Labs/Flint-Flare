#include "WatchTimeZone.h"

#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <ctime>

namespace {
QDateTime localNow() {
#ifdef Q_OS_UNIX
    // localtime_r may reuse the previous system zone until the process refreshes it.
    tzset();
#endif
    return QDateTime::currentDateTime();
}

constexpr auto FollowKey = "connection/followComputerTimeZone";

bool supported(int minutes) {
    return minutes >= -720 && minutes <= 840;
}

QString formatOffset(std::optional<int> minutes) {
    if (!minutes)
        return {};
    const auto magnitude = qAbs(*minutes);
    return QStringLiteral("%1%2:%3")
        .arg(QLatin1Char(*minutes < 0 ? '-' : '+'))
        .arg(magnitude / 60, 2, 10, QLatin1Char('0'))
        .arg(magnitude % 60, 2, 10, QLatin1Char('0'));
}

std::optional<int> parseManual(const QString &text) {
    static const QRegularExpression pattern(
        QStringLiteral(R"(\A([+−-])([0-9]{1,2}):([0-5][0-9])\z)"));
    const auto match = pattern.match(text);
    if (!match.hasMatch())
        return {};
    const int sign = match.captured(1) == "+" ? 1 : -1;
    const int minutes = sign * (match.captured(2).toInt() * 60 + match.captured(3).toInt());
    return supported(minutes) ? std::optional{minutes} : std::nullopt;
}

std::optional<int> decodeOffset(const flint::Bytes &data) {
    flint::Reader reader{data};
    const auto count = reader.n(2);
    if (count > 128)
        return {};
    std::optional<int> offset;
    for (unsigned i = 0; i < count && reader.valid; ++i) {
        const auto key = reader.text(64), value = reader.text(192);
        if (key != "utc_offset")
            continue;
        static const QRegularExpression number(QStringLiteral(R"(\A[+-]?[0-9]+\z)"));
        const auto text = QString::fromStdString(value);
        bool ok = false;
        const auto minutes = text.toInt(&ok);
        if (offset || !number.match(text).hasMatch() || !ok || !supported(minutes))
            return {};
        offset = minutes;
    }
    return reader.done() ? offset : std::nullopt;
}
} // namespace

WatchTimeZone::WatchTimeZone(PlatformClient *client, std::function<QDateTime()> localTime)
    : client_(client), localTime_(localTime ? std::move(localTime) : localNow),
      follow_(QSettings().value(FollowKey, false).toBool()) {
    timer_.setInterval(30000);
    connect(&timer_, &QTimer::timeout, this, &WatchTimeZone::checkComputer);
    connect(client_, &PlatformClient::ready, this, [this] {
        timer_.start();
        refresh();
    });
    connect(client_, &PlatformClient::timeSyncChanged, this, [this] {
        if (client_->timeSynced())
            checkComputer();
    });
    connect(client_, &PlatformClient::disconnected, this, [this] {
        timer_.stop();
        busy_ = false;
        confirmed_.reset();
        computer_.reset();
        failure_ = flint::Error::ok;
        emit changed();
    });
}

QString WatchTimeZone::computerOffset() const {
    return formatOffset(computer_);
}
QString WatchTimeZone::watchOffset() const {
    return formatOffset(confirmed_);
}
QString WatchTimeZone::error() const {
    if (failure_ != flint::Error::ok)
        return tr("Could not confirm the watch offset. %1").arg(platformError(failure_));
    if (follow_ && client_->connected() && !computer_ && !busy_)
        return tr("This computer’s offset cannot be represented on the watch.");
    return {};
}
QString WatchTimeZone::normalizedOffset(const QString &text) const {
    return formatOffset(parseManual(text));
}
std::optional<int> WatchTimeZone::sample() const {
    // Re-query local time so a zone change or a DST transition takes effect without restarting.
    const auto now = localTime_();
    const auto seconds = now.offsetFromUtc();
    if (!now.isValid() || seconds % 60 != 0 || !supported(seconds / 60))
        return {};
    return seconds / 60;
}
void WatchTimeZone::checkComputer() {
    if (!client_->connected() || busy_)
        return;
    const auto current = sample();
    if (current == computer_)
        return;
    computer_ = current;
    if (follow_ && current)
        refresh();
    else
        emit changed();
}
void WatchTimeZone::setFollowComputer(bool enabled) {
    if (busy_ || !client_->connected() || follow_ == enabled)
        return;
    follow_ = enabled;
    QSettings().setValue(FollowKey, enabled);
    refresh();
}
void WatchTimeZone::refresh() {
    if (busy_ || !client_->connected())
        return;
    computer_ = sample();
    busy_ = true;
    failure_ = flint::Error::ok;
    if (follow_)
        client_->setOffsetStatus(PlatformClient::OffsetStatus::Checking);
    read();
    if (busy_)
        emit changed();
}
void WatchTimeZone::applyManual(const QString &text) {
    const auto minutes = parseManual(text);
    if (busy_ || !client_->connected() || follow_ || !confirmed_ || !minutes ||
        minutes == confirmed_)
        return;
    busy_ = true;
    failure_ = flint::Error::ok;
    write(*minutes);
    if (busy_)
        emit changed();
}
void WatchTimeZone::write(int minutes) {
    flint::Writer wire;
    wire.text("utc_offset");
    wire.text(std::to_string(minutes));
    client_->request(flint::Method::settings_set, std::move(wire.data),
        [guard = QPointer<WatchTimeZone>(this), minutes](auto result, auto data) {
            if (!guard)
                return;
            guard->failure_ = result == flint::Error::ok && !data.empty()
                ? flint::Error::invalid_argument
                : result;
            // An acknowledgement alone cannot establish the offset currently in effect.
            guard->read(minutes);
        });
}
void WatchTimeZone::read(std::optional<int> written) {
    client_->request(flint::Method::settings_get, {},
        [guard = QPointer<WatchTimeZone>(this), written](auto result, auto data) {
            if (!guard)
                return;
            auto &self = *guard;
            self.confirmed_ = result == flint::Error::ok ? decodeOffset(data) : std::nullopt;
            if (self.failure_ != flint::Error::ok)
                return self.finish(self.failure_);
            if (!self.confirmed_)
                return self.finish(
                    result == flint::Error::ok ? flint::Error::invalid_argument : result);
            if (written && self.confirmed_ != written)
                return self.finish(flint::Error::conflict);
            if (self.follow_) {
                // Recheck after readback too. A DST transition can overtake the write.
                self.computer_ = self.sample();
                if (self.computer_ && self.computer_ != self.confirmed_)
                    return self.write(*self.computer_);
            }
            self.finish(flint::Error::ok);
        });
}
void WatchTimeZone::finish(flint::Error error) {
    failure_ = error;
    busy_ = false;
    const bool ready =
        !follow_ || (error == flint::Error::ok && computer_ && confirmed_ == computer_);
    const QPointer<WatchTimeZone> guard(this);
    client_->setOffsetStatus(
        ready ? PlatformClient::OffsetStatus::Ready : PlatformClient::OffsetStatus::Failed);
    if (guard)
        emit changed();
}
