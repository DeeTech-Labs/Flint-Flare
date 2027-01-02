#pragma once
#include "platform_app/StudioCanvas.h"
#include <QApplication>
#include <QEvent>
#include <QPointer>

class FlareApplication final : public QApplication {
    Q_OBJECT
public:
    using QApplication::QApplication;
    void guardStudio(StudioCanvas *canvas) {
        canvas_ = canvas;
    }

signals:
    void quitRequested();

protected:
    bool event(QEvent *event) override {
        // Application Quit (including the macOS Dock) can bypass QQuickWindow::closing.
        // The confirmed request comes back through Qt.quit() with a clean canvas.
        if (event->type() == QEvent::Quit && canvas_ && (canvas_->dirty() || canvas_->busy())) {
            event->ignore();
            emit quitRequested();
            return true;
        }
        return QApplication::event(event);
    }

private:
    QPointer<StudioCanvas> canvas_;
};
