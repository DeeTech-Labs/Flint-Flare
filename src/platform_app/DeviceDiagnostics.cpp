#include "DeviceDiagnostics.h"
#include <QPointer>
#include <algorithm>
#include <charconv>
#include <set>

namespace {
std::optional<QVariantMap> decodeSnapshot(const flint::Bytes &data) {
    static constexpr std::string_view counters[] = {"internal_free_bytes", "internal_largest_bytes",
        "internal_minimum_bytes", "psram_free_bytes", "psram_largest_bytes", "psram_minimum_bytes",
        "usb_rx_bytes", "usb_tx_bytes", "usb_tx_errors", "usb_disconnects"};
    flint::Reader reader{data};
    const auto count = reader.n(2);
    if (!count || count > 128 || data.size() > flint::MaxPayload - 2)
        return std::nullopt;

    QVariantMap result;
    std::set<std::string> seen;
    for (size_t i = 0; i < count; ++i) {
        const auto key = reader.text(80);
        const auto value = reader.text(192);
        if (!reader.valid || key.empty() || !seen.insert(key).second)
            return std::nullopt;
        if (key == "diagnostics_truncated") {
            if (i + 1 != count || (value != "0" && value != "1"))
                return std::nullopt;
            result.insert("truncated", value == "1");
        } else if (std::ranges::find(counters, key) != std::end(counters)) {
            uint64_t number{};
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, number);
            if (parsed.ec != std::errc{} || parsed.ptr != end)
                return std::nullopt;
            // QML numbers cannot represent every uint64 counter exactly.
            result.insert(QString::fromStdString(key), QString::number(qulonglong(number)));
        }
    }
    if (!reader.done() || !result.contains("truncated"))
        return std::nullopt;
    return result;
}
} // namespace

DeviceDiagnostics::DeviceDiagnostics(PlatformClient *client) : client_(client) {
    connect(client, &PlatformClient::disconnected, this, [this] {
        busy_ = false;
        snapshot_.clear();
        error_ = flint::Error::ok;
        emit changed();
    });
}

QString DeviceDiagnostics::errorText() const {
    return failed() ? platformError(error_) : QString{};
}

void DeviceDiagnostics::refresh() {
    if (busy_ || !client_->connected())
        return;
    busy_ = true;
    snapshot_.clear();
    error_ = flint::Error::ok;
    // PlatformClient discards replies from a previous transport generation.
    QPointer<DeviceDiagnostics> self(this);
    client_->request(flint::Method::diagnostics, {}, [self](auto error, const auto &data) {
        if (!self)
            return;
        self->busy_ = false;
        self->error_ = error;
        if (error == flint::Error::ok) {
            if (auto snapshot = decodeSnapshot(data))
                self->snapshot_ = std::move(*snapshot);
            else
                self->error_ = flint::Error::invalid_argument;
        }
        emit self->changed();
    });
    if (self && busy_)
        emit changed();
}
