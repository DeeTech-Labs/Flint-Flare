#pragma once
#include <QPoint>
#include <QProcess>
#include <QUndoStack>
#include <QVariant>
#include <flint/graphics/scene.h>
#include <optional>

class StudioCanvas final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY inputChanged)
    Q_PROPERTY(bool invalidInput READ invalidInput NOTIFY inputChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(QStringList screens READ screens NOTIFY changed)
    Q_PROPERTY(int screen READ screen NOTIFY changed)
    Q_PROPERTY(int selected READ selected NOTIFY changed)
    Q_PROPERTY(QVariantList layers READ layers NOTIFY changed)
    Q_PROPERTY(QString image READ image NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    StudioCanvas();
    ~StudioCanvas() override;
    void open(const QString &path, const QString &python, const QString &script);
    bool busy() const {
        return busy_;
    }
    bool active() const {
        return !pages_.empty();
    }
    bool dirty() const {
        return pending_.has_value() || !history_.isClean();
    }
    bool invalidInput() const {
        return invalid_;
    }
    bool canUndo() const {
        return history_.canUndo();
    }
    bool canRedo() const {
        return history_.canRedo();
    }
    int screen() const {
        return screen_;
    }
    int selected() const {
        return selected_;
    }
    QStringList screens() const;
    QVariantList layers() const;
    QString image() const {
        return image_;
    }
    QString error() const {
        return error_;
    }
    Q_INVOKABLE void stageCoordinate(bool horizontal, const QString &text);
    Q_INVOKABLE void finishCoordinate();
    Q_INVOKABLE void select(int page, int layer);
    Q_INVOKABLE void moveLayer(int x, int y);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void save();
    Q_INVOKABLE void close();
signals:
    void changed();
    void inputChanged();

private:
    struct Page {
        QString id;
        FlintRender::Scene scene;
    };
    std::vector<Page> pages_;
    QUndoStack history_;
    std::optional<QPoint> pending_;
    bool invalid_{};
    QProcess process_;
    int screen_{}, selected_{};
    bool busy_{};
    QString path_, python_, script_, error_, image_;
    QByteArray original_, saved_;
    void compile();
    void finish(bool success);
    void render();
};
