#pragma once
#include "StudioCanvas.h"
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QUrl>
class Studio : public QObject {
    Q_OBJECT
    Q_PROPERTY(StudioCanvas *canvas READ canvas CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QUrl project READ project WRITE setProject NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QUrl output READ output NOTIFY changed)
public:
    explicit Studio(QObject *parent = nullptr);
    ~Studio() override;
    bool busy() const {
        return process_.state() != QProcess::NotRunning;
    }
    QUrl project() const {
        return project_;
    }
    void setProject(const QUrl &project);
    QString message() const {
        return message_;
    }
    QUrl output() const {
        return output_;
    }
    StudioCanvas *canvas() {
        return &canvas_;
    }
    Q_INVOKABLE void edit();
    Q_INVOKABLE void build(const QUrl &project, const QUrl &output);
signals:
    void changed();

private:
    QTemporaryDir tools_;
    StudioCanvas canvas_;
    QString message_;
    QUrl project_, output_, pendingOutput_;
    QProcess process_;
};
