#include "WatchTimeZone.h"

#include <QMap>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QTimeZone>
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

struct TimeSettings {
    std::optional<int> offset;
    QString lastSync, source;
};

TimeSettings decodeSettings(const flint::Bytes &data) {
    flint::Reader reader{data};
    const auto count = reader.n(2);
    if (count > 128)
        return {};
    TimeSettings settings;
    QMap<QString, QString> fields;
    for (unsigned i = 0; i < count && reader.valid; ++i) {
        const auto key = QString::fromStdString(reader.text(64));
        const auto text = QString::fromStdString(reader.text(192));
        // A duplicated field is ambiguous. Keep other independent fields usable.
        fields.insert(key, fields.contains(key) ? QString{} : text);
    }
    if (!reader.done())
        return {};

    const auto source = fields.value("time_source");
    if (source == "rtc" || source == "companion" || source == "checkpoint" ||
        source == "manual" || source == "unset")
        settings.source = source;
    static const QRegularExpression number(QStringLiteral(R"(\A[+-]?[0-9]+\z)"));
    const auto offset = fields.value("utc_offset");
    bool ok = false;
    const auto minutes = offset.toInt(&ok);
    if (!number.match(offset).hasMatch() || !ok || !supported(minutes))
        return settings;
    settings.offset = minutes;

    // An unavailable history must not veto a valid offset or automatic synchronization.
    const auto hours = fields.value("hour_format");
    const auto date = fields.value("date_format");
    const auto epoch = fields.value("last_sync_utc");
    const auto seconds = epoch.toLongLong();
    if (settings.source.isEmpty() || seconds < 1700000000 || seconds > 4102444800LL ||
        QString::number(seconds) != epoch || (hours != "12" && hours != "24") ||
        (date != "dmy" && date != "mdy" && date != "ymd"))
        return settings;

    const auto local =
        QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::fromSecondsAheadOfUtc(minutes * 60));
    const QString pattern = date == "ymd" ? "yyyy-MM-dd"
        : date == "mdy"                   ? "MM/dd/yyyy"
                                          : "dd.MM.yyyy";
    settings.lastSync = local.toString(pattern + (hours == "12" ? " hh:mm:ss AP" : " HH:mm:ss")) +
        " UTC" + formatOffset(settings.offset);
    return settings;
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
    connect(client_, &PlatformClient::simulationSettingsInput, this, &WatchTimeZone::refreshHistory);
    connect(client_, &PlatformClient::utcUnconfirmed, this, &WatchTimeZone::refreshHistory);
    connect(client_, &PlatformClient::utcAccepted, this, [this] {
        // Acceptance replaces an approximate checkpoint even if the RTC later fails.
        ++historyRequest_;
        timeSource_ = "companion";
        emit changed();
    });
    connect(client_, &PlatformClient::timeSyncChanged, this, [this] {
        if (!client_->timeSynced())
            return;
        // A completed sync confirms the operation, but the watch may already have
        // switched to manual time. Wait for a fresh source, even during an offset check.
        refreshHistory();
        checkComputer();
    });
    connect(client_, &PlatformClient::disconnected, this, [this] {
        timer_.stop();
        ++session_;
        historyDeferred_ = false;
        lastSync_.clear();
        timeSource_.clear();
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
void WatchTimeZone::refreshHistory() {
    if (!client_->connected())
        return;
    timeSource_.clear();
    if (busy_) {
        historyDeferred_ = true;
        ++historyRequest_;
    } else {
        read({}, true);
    }
    emit changed();
}
void WatchTimeZone::refresh() {
    if (busy_ || !client_->connected())
        return;
    computer_ = sample();
    timeSource_.clear();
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
        [guard = QPointer<WatchTimeZone>(this), minutes, session = session_](
            auto result, auto data) {
            if (!guard || session != guard->session_)
                return;
            guard->failure_ = result == flint::Error::ok && !data.empty()
                ? flint::Error::invalid_argument
                : result;
            // An acknowledgement alone cannot establish the offset currently in effect.
            guard->read(minutes);
        });
}
void WatchTimeZone::read(std::optional<int> written, bool afterSync) {
    const auto request = ++historyRequest_;
    client_->request(flint::Method::settings_get, {},
        [guard = QPointer<WatchTimeZone>(this), written, afterSync, request, session = session_](
            auto result, auto data) {
            if (!guard || session != guard->session_)
                return;
            auto &self = *guard;
            // An offset operation owns its own readback, including any error from the write.
            if (afterSync && (self.busy_ || request != self.historyRequest_))
                return;
            const auto settings =
                result == flint::Error::ok ? decodeSettings(data) : TimeSettings{};
            if (request == self.historyRequest_) {
                self.lastSync_ = settings.lastSync;
                self.timeSource_ = settings.source;
            }
            if (afterSync) {
                // The user may have changed the offset on the watch since opening this page.
                if (settings.offset)
                    self.confirmed_ = settings.offset;
                emit self.changed();
                return;
            }
            self.confirmed_ = settings.offset;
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
    if (!guard)
        return;
    if (historyDeferred_) {
        historyDeferred_ = false;
        refreshHistory();
    } else {
        emit changed();
    }
}
