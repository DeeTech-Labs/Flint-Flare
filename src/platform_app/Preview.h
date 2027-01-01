#pragma once
#include "PlatformClient.h"
#include <QImage>
#include <QQuickImageProvider>
class Preview : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit Preview(PlatformClient *client);
    bool active() const {
        return pollingActive_;
    }
    void setActive(bool active);
    int revision() const {
        return revision_;
    }
    QString status() const {
        return status_;
    }
    QImage image() const {
        return image_;
    }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool sendInput(const QString &kind, int value = 0);
    Q_INVOKABLE bool sendTouch(const QString &phase, qreal x = 0, qreal y = 0);
    Q_INVOKABLE void setInputFocus(bool focused);
    Q_INVOKABLE bool capture(const QUrl &url);
signals:
    void changed();

private:
    PlatformClient *client_;
    QTimer timer_;
    QImage image_;
    int revision_{};
    QString status_;
    bool busy_{};
    bool pollingActive_{true};
    struct SceneKey {
        QString package, component;
        uint64_t generation;
        uint32_t internal, external;
        bool operator==(const SceneKey &) const = default;
    };
    std::optional<SceneKey> resourceKey_;
    flint::Bytes download_;
    uint32_t total_{};
    std::unique_ptr<QTemporaryDir> cache_;
    flint::File resourceFile_;
    flint::Package resourcePackage_;
    flint::ResourceManager resources_;
    uint64_t pressedGeneration_{};
    std::optional<flint::InputEvent> contact_;
    friend struct PreviewTestAccess;
    void refreshRemote();
    void clearResources();
    SceneKey sceneKey() const;
    void prepareRemote();
    void discardScene();
    void scene(const SceneKey &key);
    void download(const SceneKey &key);
    void downloadFailed(flint::Error error);
    void paint(const FlintRender::Scene &scene);
};
class PreviewProvider : public QQuickImageProvider {
    Preview *preview_;

public:
    explicit PreviewProvider(Preview *p)
        : QQuickImageProvider(QQuickImageProvider::Image), preview_(p) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override {
        auto image = preview_->image();
        if (size)
            *size = image.size();
        return image;
    }
};
