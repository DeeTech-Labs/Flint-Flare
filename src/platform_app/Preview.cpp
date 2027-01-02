#include "Preview.h"
#include <QFile>
#include <QPointer>
#include <QQuickWindow>
#include <algorithm>
Preview::Preview(PlatformClient *client)
    : client_(client), cache_(std::make_unique<QTemporaryDir>()) {
    clock_.start();
    image_ = QImage(280, 240, QImage::Format_RGB32);
    image_.fill(QColor("#080d18"));
    timer_.setInterval(1000);
    connect(&timer_, &QTimer::timeout, this, &Preview::refresh);
    connect(client, &PlatformClient::simulationSceneChanged, this, [this] {
        if (pollingActive_ && !busy_)
            refresh();
    });
    connect(client, &PlatformClient::infoReady, this, [this] {
        if (!pollingActive_)
            return;
        if (client_->simulated()) {
            refresh();
        } else {
            timer_.start(1000);
            if (!busy_) {
                interrupted_ = false;
                busy_ = true;
                prepareRemote();
            }
        }
    });
    connect(client, &PlatformClient::disconnected, this, [this] {
        timer_.stop();
        busy_ = false;
        clearResources();
        stopTrackingFrame();
        pendingFrame_.reset();
        failedRevision_.reset();
        sample_.reset();
        status_.clear();
        image_.fill(QColor("#080d18"));
        ++revision_;
        emit changed();
    });
}
void Preview::refresh() {
    if (!client_->connected() || busy_)
        return;
    if (auto *core = client_->simulator()) {
        FlintRender::Scene scene;
        const auto start = clock_.nsecsElapsed();
        const auto error = core->scene(scene);
        const auto elapsed = clock_.nsecsElapsed() - start;
        busy_ = false;
        stopTrackingFrame();
        pendingFrame_.reset();
        if (error == flint::Error::ok) {
            paint(scene, elapsed, false);
            if (core->frameAcknowledgementPending())
                pendingFrame_ = scene;
            status_ = tr("Shared Ignite Renderer");
            ++revision_;
        } else {
            core->notifyFrameFailed();
            sample_.reset();
            status_ = platformError(error);
        }
        emit changed();
        return;
    }
    refreshRemote();
}
bool Preview::frameInView(QQuickItem *item) const {
    if (!item || !item->isVisible() || !item->window() || !item->window()->isExposed())
        return false;
    const QRectF bounds(0, 0, item->width(), item->height());
    // ScrollView and SwipeView can clip the image even when isVisible() is true.
    // A tap on a visible button must not approve an ID outside the viewport.
    const auto scene = item->mapRectToScene(bounds);
    if (scene.isEmpty() || !QRectF(QPointF(), item->window()->size()).contains(scene))
        return false;
    for (auto *parent = item; parent; parent = parent->parentItem()) {
        if (parent->opacity() <= 0 ||
            (parent->clip() && !parent->clipRect().contains(item->mapRectToItem(parent, bounds))))
            return false;
    }
    return true;
}
void Preview::stopTrackingFrame() {
    disconnect(frameSync_);
    disconnect(frameSwap_);
}
void Preview::trackFrame(QQuickItem *item, int revision, bool ready) {
    auto *core = client_->simulator();
    if (revision != revision_ || !pollingActive_ || !core || !item)
        return;
    stopTrackingFrame();
    if (!ready) {
        failedRevision_ = revision;
        pendingFrame_.reset();
        core->notifyFrameFailed();
        setInputFocus(false);
        return;
    }
    // An error can arrive after the card was already presented. Don't let a
    // subsequent tap fall through to the list behind the missing image.
    if ((!pendingFrame_ && !failedRevision_) || failedRevision_ == revision)
        return;
    QPointer<QQuickWindow> window(item->window());
    if (!window)
        return;
    const auto current = [this, frame = QPointer<QQuickItem>(item), window, revision] {
        return (pendingFrame_ || failedRevision_) && failedRevision_ != revision &&
            revision == revision_ && pollingActive_ && client_->simulator() &&
            frame && window && frame->window() == window && frameInView(frame);
    };
    // A ready image may still be waiting for the scene graph. Subscribe before the
    // next sync so a swap queued for an older image cannot arm a destructive tap.
    // While clipped, wait for the next natural scene update (e.g. scrolling
    // back into view). Do not request more frames or start a polling timer.
    frameSync_ = connect(
        window, &QQuickWindow::afterAnimating, this,
        [this, window, current] {
            if (frameSwap_ || !current())
                return;
            frameSwap_ = connect(
                window, &QQuickWindow::frameSwapped, this,
                [this, current] {
                    if (!current())
                        return;
                    stopTrackingFrame();
                    failedRevision_.reset();
                    if (pendingFrame_)
                        client_->simulator()->notifyFramePresented(*pendingFrame_);
                    pendingFrame_.reset();
                },
                Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        });
    window->update();
}
void Preview::refreshRemote() {
    if (!client_->packageBudgetKnown())
        return;
    interrupted_ = !pollingActive_;
    busy_ = true;
    client_->readInfo([this](flint::Error error) {
        if (error != flint::Error::ok)
            downloadFailed(error);
        else
            prepareRemote();
    });
}
Preview::SceneKey Preview::sceneKey() const {
    const auto info = client_->info();
    return {info.value("active").toString(), info.value("component").toString(),
        info.value("generation").toULongLong(), info.value("internal").toUInt(),
        info.value("external").toUInt()};
}
void Preview::prepareRemote() {
    const auto key = sceneKey();
    if (key != resourceKey_)
        clearResources();
    if (resourceKey_ || key.package.isEmpty() || key.component.isEmpty()) {
        scene(key);
        return;
    }
    download_.clear();
    total_ = 0;
    download(key);
}
void Preview::discardScene() {
    clearResources();
    sample_.reset();
    download_.clear();
    busy_ = false;
    status_ = tr("The active screen changed. Waiting for the next frame.");
    emit changed();
}
void Preview::downloadFailed(flint::Error error) {
    sample_.reset();
    download_.clear();
    busy_ = false;
    status_ = platformError(error);
    emit changed();
}
void Preview::download(const SceneKey &key) {
    flint::Writer w;
    w.text(key.package.toStdString());
    w.n(download_.size());
    client_->request(flint::Method::package_read, w.data, [this, key](auto error, auto bytes) {
        if (error != flint::Error::ok) {
            downloadFailed(error);
            return;
        }
        if (sceneKey() != key) {
            discardScene();
            return;
        }
        flint::Reader r{bytes};
        auto total = r.n();
        if (!r.valid || total > flint::MaxPackageBytes || !total || (total_ && total_ != total) ||
            bytes.size() <= 4) {
            downloadFailed(flint::Error::invalid_package);
            return;
        }
        total_ = total;
        download_.insert(download_.end(), bytes.begin() + 4, bytes.end());
        if (download_.size() > total_) {
            downloadFailed(flint::Error::invalid_package);
            return;
        }
        if (download_.size() < total_) {
            download(key);
            return;
        }
        auto path = cache_->path() + "/preview.ignit";
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) ||
            file.write(reinterpret_cast<const char *>(download_.data()), download_.size()) !=
                qint64(download_.size()) || !file.flush()) {
            downloadFailed(flint::Error::io_error);
            return;
        }
        file.close();
        // A remote preview only loads validated resources. Lua and private state remain on
        // the watch; replaying its module here would run without its actual Core services.
        flint::Manifest manifest;
        auto error2 = resourceFile_.open(path.toStdString())
            ? resourcePackage_.open(resourceFile_.source())
            : flint::Error::io_error;
        if (error2 == flint::Error::ok) {
            const auto budget = client_->packageBudget();
            error2 = budget ? flint::validateApplication(
                                  resourcePackage_, manifest, *budget, client_->capabilities())
                            : flint::Error::invalid_state;
        }
        const auto component = key.component.toStdString();
        if (error2 == flint::Error::ok &&
            (manifest.id != key.package.toStdString() ||
                std::none_of(manifest.components.begin(), manifest.components.end(),
                    [&](const auto &entry) { return entry.id == component; })))
            error2 = flint::Error::invalid_package;
        if (error2 != flint::Error::ok) {
            clearResources();
            downloadFailed(error2);
            return;
        }
        resources_.bind(&resourcePackage_);
        resourceKey_ = key;
        download_.clear();
        scene(key);
    });
}
void Preview::scene(const SceneKey &key) {
    client_->request(flint::Method::scene, {}, [this, key](auto error, auto bytes) {
        if (error != flint::Error::ok) {
            downloadFailed(error);
            return;
        }
        // A scene has no package identity on the wire. Never render it against resources
        // from a different component or generation, even if the switch occurred mid-transfer.
        client_->readInfo([this, key, bytes = std::move(bytes)](flint::Error result) {
            if (result != flint::Error::ok) {
                downloadFailed(result);
                return;
            }
            if (key != sceneKey()) {
                discardScene();
                return;
            }
            busy_ = false;
            FlintRender::Scene scene;
            const auto start = clock_.nsecsElapsed();
            if (FlintRender::decode(bytes.data(), bytes.size(), scene)) {
                paint(scene, clock_.nsecsElapsed() - start, true);
                status_ = tr("Shared Ignite Renderer");
                ++revision_;
            } else {
                sample_.reset();
                status_ = tr("Invalid scene");
            }
            emit changed();
        });
    });
}
QVariantMap Preview::frameMetrics() const {
    if (!sample_)
        return {};
    const auto &s = *sample_;
    QVariantMap values{{"decoded", s.decoded}, {"sceneMs", s.sceneNs / 1e6},
        {"rasterMs", s.rasterNs / 1e6}, {"commands", s.commands}};
    if (s.intervalNs) {
        values.insert(
            "changedPercent", 100.0 * s.changedPixels / (image_.width() * image_.height()));
        if (*s.intervalNs > 0)
            values.insert("framesPerSecond", 1e9 / *s.intervalNs);
    }
    return values;
}

void Preview::recordFrame(Sample sample) {
    if (!pollingActive_ || (sample.decoded && interrupted_))
        return;
    if (sample_ && sample_->decoded == sample.decoded)
        sample.intervalNs = sample.publishedNs - sample_->publishedNs;
    sample_ = sample;
}

void Preview::paint(const FlintRender::Scene &scene, qint64 sceneNs, bool decoded) {
    std::vector<uint16_t> pixels(280 * 240);
    FlintRender::Canvas canvas(pixels.data(), 280, 240);
    const auto start = clock_.nsecsElapsed();
    if (auto *core = client_->simulator())
        core->paint(scene, canvas);
    else {
        FlintRender::resourceContext = &resources_;
        FlintRender::resourceMetrics = [](void *c, unsigned f, uint32_t cp) {
            return static_cast<flint::ResourceManager *>(c)->metrics(f, cp);
        };
        FlintRender::resourceGlyph = [](void *c, unsigned f, uint32_t cp) {
            return static_cast<flint::ResourceManager *>(c)->glyph(f, cp);
        };
        FlintRender::resourceImage = [](void *c, FlintRender::Canvas &canvas,
                                         const FlintRender::Op &op) {
            static_cast<flint::ResourceManager *>(c)->image(canvas, op);
        };
        FlintRender::render(scene, canvas);
        FlintRender::resourceContext = nullptr;
        FlintRender::resourceGlyph = nullptr;
        FlintRender::resourceMetrics = nullptr;
        FlintRender::resourceImage = nullptr;
    }
    const auto rasterNs = clock_.nsecsElapsed() - start;
    // Compare the final RGB values while converting, before overwriting the previous frame.
    int changedPixels = 0;
    for (int y = 0; y < 240; ++y) {
        const auto *source = pixels.data() + y * 280;
        auto *row = reinterpret_cast<QRgb *>(image_.scanLine(y));
        for (int x = 0; x < 280; ++x) {
            const auto c = source[x];
            const auto pixel =
                qRgb(((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31);
            changedPixels += pixel != row[x];
            row[x] = pixel;
        }
    }
    recordFrame(
        {decoded, sceneNs, rasterNs, clock_.nsecsElapsed(), scene.count, changedPixels, {}});
}

bool Preview::capture(const QUrl &url) {
    return url.isLocalFile() && image_.save(url.toLocalFile());
}

void Preview::setActive(bool active) {
    if (pollingActive_ == active) {
        return;
    }
    if (!active) {
        setInputFocus(false);
        stopTrackingFrame();
        pendingFrame_.reset();
        sample_.reset();
        interrupted_ = busy_;
    }
    pollingActive_ = active;
    if (active && client_->connected()) {
        if (!client_->simulated())
            timer_.start(1000);
        refresh();
    } else {
        timer_.stop();
    }
    emit changed();
}

void Preview::clearResources() {
    resourceKey_.reset();
    resources_.bind(nullptr);
    resourcePackage_.close();
    resourceFile_.close();
    pressedGeneration_ = 0;
    contact_.reset();
}
void Preview::setInputFocus(bool focused) {
    if (!focused) {
        sendTouch("cancel");
        pressedGeneration_ = 0;
    }
    auto *core = client_->simulator();
    if (!core || !pollingActive_)
        return;
    const auto error = client_->simulatorInput(
        {focused ? flint::InputKind::focus_gained : flint::InputKind::focus_lost, 0,
            core->runtime().generation()});
    // Declarative screens and packages without input.focused legitimately reject focus events.
    if (error != flint::Error::ok && error != flint::Error::permission_denied &&
        error != flint::Error::invalid_state) {
        status_ = platformError(error);
        emit changed();
    }
}
bool Preview::sendTouch(const QString &phase, qreal x, qreal y) {
    using flint::InputKind;
    auto *core = client_->simulator();
    if (!core || !pollingActive_ || (failedRevision_ && phase != "cancel"))
        return false;
    const auto &runtime = core->runtime();
    const auto generation = runtime.generation();
    if (contact_ && contact_->generation != generation)
        contact_.reset();
    const bool down = phase == "down";
    if (down ? contact_.has_value() : !contact_)
        return false;
    if (phase == "hold") {
        if (contact_->kind != InputKind::press)
            return false;
        auto hold = *contact_;
        hold.kind = InputKind::hold;
        hold.at = core->platform().monotonic();
        return client_->simulatorInput(hold) == flint::Error::ok;
    }
    if (!down && phase != "move" && phase != "up" && phase != "cancel")
        return false;

    // Match the visible Spark panel, including its rounded corners. A drag that
    // leaves the panel must not release over a different target at the edge.
    const auto dx = std::max({43.0 - x, x - 237.0, 0.0});
    const auto dy = std::max({43.0 - y, y - 197.0, 0.0});
    const bool inside = x >= 0 && x < 280 && y >= 0 && y < 240 &&
        dx * dx + dy * dy <= 43 * 43;
    if (down && !inside)
        return false;
    const bool cancel = phase == "cancel" || !inside;
    const auto &component = runtime.component();
    // Button-only apps such as Counter still accept a click. Never send both
    // kinds of input for one contact. Reserve the bottom band for Home.
    const bool button = down
        ? runtime.scripted() && component.type == flint::Component::app &&
            !(component.capabilities & flint::CapTouchEvents) && y < 212
        : contact_->kind == InputKind::press;
    if (button && phase == "move" && !cancel)
        return true;
    flint::InputEvent event = down ? flint::InputEvent{} : *contact_;
    event.generation = generation;
    event.at = core->platform().monotonic();
    if (!cancel) {
        event.x = int16_t(x);
        event.y = int16_t(y);
    }
    if (button) {
        event.kind = cancel ? InputKind::focus_lost : down ? InputKind::press : InputKind::release;
        event.value = down ? 1 : 0;
    } else {
        event.kind = cancel ? InputKind::touch_cancel : down ? InputKind::touch_down :
            phase == "move" ? InputKind::touch_move : InputKind::touch_up;
    }
    if (down)
        setInputFocus(true);
    if (cancel || phase == "up")
        contact_.reset();
    const auto error = client_->simulatorInput(event);
    if (down && error == flint::Error::ok)
        contact_ = event;
    return !cancel && error == flint::Error::ok;
}
bool Preview::sendInput(const QString &kind, int value) {
    auto *core = client_->simulator();
    if (!core || !pollingActive_ || failedRevision_)
        return false;
    flint::InputKind input;
    if (kind == "press")
        input = flint::InputKind::press;
    else if (kind == "release")
        input = flint::InputKind::release;
    else if (kind == "hold")
        input = flint::InputKind::hold;
    else if (kind == "rotate")
        input = flint::InputKind::rotate;
    else
        return false;
    const auto current = core->runtime().generation();
    if (input == flint::InputKind::press || input == flint::InputKind::rotate)
        setInputFocus(true);
    if (input == flint::InputKind::press)
        pressedGeneration_ = current;
    const auto generation = input == flint::InputKind::release || input == flint::InputKind::hold
        ? pressedGeneration_
        : current;
    const auto error = client_->simulatorInput({input, value, generation});
    if (input == flint::InputKind::release)
        pressedGeneration_ = 0;
    if (error != flint::Error::ok) {
        if (error == flint::Error::stale_handle)
            return false;
        status_ = error == flint::Error::permission_denied || error == flint::Error::invalid_state
            ? tr("This application does not accept input.")
            : platformError(error);
        emit changed();
    }
    return error == flint::Error::ok;
}
