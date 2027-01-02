#include "StudioCanvas.h"
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <flint/graphics/renderer.h>
#include <flint/manifest.h>
#include <flint/package.h>

namespace {
constexpr int MaxSource = 2 * 1024 * 1024;
QByteArray readBounded(const QString &path, int limit = MaxSource) {
    QFile file(path);
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || !file.open(QFile::ReadOnly))
        return {};
    auto data = file.read(limit + 1);
    return data.size() <= limit && data.size() == file.size() && file.error() == QFile::NoError
        ? data
        : QByteArray{};
}
class Move final : public QUndoCommand {
    std::function<void(QPoint)> apply_;
    QPoint before_, after_;

public:
    Move(std::function<void(QPoint)> apply, QPoint before, QPoint after)
        : apply_(std::move(apply)), before_(before), after_(after) {}
    void undo() override {
        apply_(before_);
    }
    void redo() override {
        apply_(after_);
    }
};
bool standalone(const FlintRender::Scene &scene) {
    for (int i = 0; i < scene.count; ++i) {
        const auto &op = scene.ops[i];
        if (op.kind == FlintRender::ResourceImage || op.kind == FlintRender::CatalogIcon ||
            (op.color >= 0xfff9 && op.color <= 0xfffe))
            return false;
        if (op.kind == FlintRender::Text &&
            (op.font >= 4 ||
                QByteArrayView(reinterpret_cast<const char *>(scene.data + op.offset), op.length)
                    .contains("${")))
            return false;
    }
    return true;
}
} // namespace
StudioCanvas::StudioCanvas() {
    connect(this, &StudioCanvas::changed, this, &StudioCanvas::inputChanged);
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    });
}
StudioCanvas::~StudioCanvas() {
    process_.disconnect(this);
    if (busy_) {
        process_.kill();
        process_.waitForFinished();
    }
}
void StudioCanvas::open(const QString &path, const QString &python, const QString &script) {
    if (busy_ || active())
        return;
    path_ = path;
    python_ = python;
    script_ = script;
    original_ = saved_ = readBounded(path);
    if (original_.isEmpty() || python.isEmpty()) {
        error_ = python.isEmpty()
            ? tr("Python 3 is required.")
            : tr("Open a regular JSON file up to 2 MiB. Symbolic links are unsupported.");
        emit changed();
        return;
    }
    compile();
}
void StudioCanvas::compile() {
    QJsonObject positions;
    for (const auto &page : pages_) {
        QJsonArray nodes;
        for (int i = 0; i < page.scene.count; ++i) {
            const auto &op = page.scene.ops[i];
            nodes.append(QJsonArray{op.x, op.y});
        }
        positions.insert(page.id, nodes);
    }
    busy_ = true;
    error_.clear();
    process_.start(python_,
        {"-I", "-c",
            "import runpy,sys,pathlib; p=sys.argv.pop(1); "
            "sys.path.insert(0,str(pathlib.Path(p).parent)); runpy.run_path(p,run_name='__main__')",
            script_, path_});
    process_.write(QJsonDocument(positions).toJson(QJsonDocument::Compact) + '\n' + original_);
    process_.closeWriteChannel();
    emit changed();
}
void StudioCanvas::finish(bool success) {
    busy_ = false;
    const auto draft = process_.readAllStandardOutput();
    const auto details = QString::fromUtf8(process_.readAllStandardError()).trimmed().right(1024);
    // Qt opens the Unicode path. Keep one immutable snapshot alive for all SDK views.
    auto data = success
        ? readBounded(QFileInfo(script_).absolutePath() + "/canvas.ignit", flint::MaxPackageBytes)
        : QByteArray{};
    const flint::Source source{&data, uint32_t(data.size()),
        [](void *context, uint32_t offset, std::span<uint8_t> output) {
            const auto &bytes = *static_cast<const QByteArray *>(context);
            if (offset > bytes.size() || output.size() > size_t(bytes.size() - offset))
                return false;
            std::copy_n(bytes.constData() + offset, output.size(), output.begin());
            return true;
        }};
    flint::Package package;
    flint::Manifest manifest;
    std::vector<Page> decoded;
    const bool valid = !draft.isEmpty() && draft.size() <= MaxSource &&
        package.open(source) == flint::Error::ok &&
        flint::loadManifest(package, manifest) == flint::Error::ok;
    if (valid) {
        for (const auto &component : manifest.components) {
            flint::Package::View view;
            if (component.logicSection || !component.section ||
                package.view(component.section, view) != flint::Error::ok ||
                view.info().type != flint::Section::ui ||
                view.info().size > FlintRender::MaxEncoded)
                continue;
            flint::Bytes bytes(view.info().size);
            Page page{QString::fromStdString(component.id), {}};
            if (view.read(0, bytes) == flint::Error::ok &&
                FlintRender::decode(bytes.data(), bytes.size(), page.scene) &&
                page.scene.width == 280 && page.scene.height == 240 && standalone(page.scene))
                decoded.push_back(page);
        }
    }
    if (!success)
        error_ = tr("Cannot compile the project. %1")
                     .arg(details.isEmpty() ? process_.errorString() : details);
    else if (data.isEmpty())
        error_ = tr(
            "Could not read the temporary Ignite package. Check access to the temporary folder.");
    else if (!valid)
        error_ = tr("The temporary Ignite package is invalid. Rebuild the project.");
    else if (decoded.empty())
        error_ = tr("No editable screen. Use Build for scripts, bindings, theme colors or external "
                    "resources.");
    else if (active() && !std::ranges::equal(decoded, pages_, [](const Page &a, const Page &b) {
                 uint8_t actual[FlintRender::MaxEncoded], expected[FlintRender::MaxEncoded];
                 const auto n = FlintRender::encode(a.scene, actual, sizeof(actual));
                 return a.id == b.id && n &&
                     n == FlintRender::encode(b.scene, expected, sizeof(expected)) &&
                     std::equal(actual, actual + n, expected);
             }))
        error_ = tr("The compiled layout differs from the draft. The project was not saved.");
    else if (readBounded(path_) != saved_)
        error_ = tr("The file changed outside Studio. Reopen it before saving.");
    else if (!active()) {
        pages_ = std::move(decoded);
        selected_ = pages_[0].scene.count > 1 ? 1 : 0;
        render();
    } else {
        QSaveFile output(path_);
        if (!output.open(QFile::WriteOnly) || output.write(draft) != draft.size() ||
            readBounded(path_) != saved_ || !output.commit())
            error_ = tr("Could not save the project. Check file permissions and external changes.");
        else {
            saved_ = draft;
            history_.setClean();
        }
    }
    emit changed();
}
QStringList StudioCanvas::screens() const {
    QStringList ids;
    for (const auto &page : pages_)
        ids.append(page.id);
    return ids;
}
QVariantList StudioCanvas::layers() const {
    QVariantList layers;
    if (!active())
        return layers;
    const auto &scene = pages_[screen_].scene;
    for (int i = 0; i < scene.count; ++i) {
        const auto &op = scene.ops[i];
        const auto b = FlintRender::bounds(scene, op);
        layers.append(QVariantMap{{"kind", op.kind}, {"x", op.x}, {"y", op.y}, {"left", b.x},
            {"top", b.y}, {"width", b.w}, {"height", b.h},
            {"text",
                op.kind == FlintRender::Text
                    ? QString::fromUtf8(
                          reinterpret_cast<const char *>(scene.data + op.offset), op.length)
                    : QString{}}});
    }
    return layers;
}
void StudioCanvas::render() {
    QImage image(280, 240, QImage::Format_RGB16);
    FlintRender::Canvas canvas(reinterpret_cast<uint16_t *>(image.bits()), 280, 240);
    FlintRender::render(pages_[screen_].scene, canvas);
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    image_ = "data:image/png;base64," + QString::fromLatin1(buffer.data().toBase64());
}
// Keep partial input out of the scene and the undo stack until the edit is committed.
void StudioCanvas::stageCoordinate(bool horizontal, const QString &text) {
    if (busy_ || !active() || !selected_)
        return;
    bool ok = false;
    const auto value = text.toInt(&ok);
    invalid_ = !ok || value < -320 || value > 640;
    pending_.reset();
    const auto &op = pages_[screen_].scene.ops[selected_];
    if (!invalid_ && value != (horizontal ? op.x : op.y))
        pending_ = horizontal ? QPoint(value, op.y) : QPoint(op.x, value);
    emit inputChanged();
}
void StudioCanvas::finishCoordinate() {
    if (busy_)
        return;
    if (invalid_) {
        invalid_ = false;
        emit changed();
    } else if (pending_) {
        const auto point = *pending_;
        pending_.reset();
        moveLayer(point.x(), point.y());
    }
}
void StudioCanvas::select(int page, int layer) {
    if (busy_ || page < 0 || size_t(page) >= pages_.size() || layer < 0 ||
        layer >= pages_[page].scene.count)
        return;
    finishCoordinate();
    if (screen_ != page) {
        screen_ = page;
        render();
    }
    selected_ = layer;
    emit changed();
}
void StudioCanvas::moveLayer(int x, int y) {
    if (!active() || busy_ || !selected_ || x < -320 || y < -320 || x > 640 || y > 640)
        return;
    const auto &op = pages_[screen_].scene.ops[selected_];
    if (x == op.x && y == op.y)
        return;
    history_.push(new Move(
        [this, page = screen_, index = selected_](QPoint point) {
            screen_ = page;
            selected_ = index;
            auto &node = pages_[page].scene.ops[index];
            node.x = point.x();
            node.y = point.y();
            render();
        },
        {op.x, op.y}, {x, y}));
    emit changed();
}
void StudioCanvas::undo() {
    finishCoordinate();
    if (!busy_ && canUndo()) {
        history_.undo();
        emit changed();
    }
}
void StudioCanvas::redo() {
    finishCoordinate();
    if (!busy_ && canRedo()) {
        history_.redo();
        emit changed();
    }
}
void StudioCanvas::save() {
    if (busy_ || invalid_)
        return;
    finishCoordinate();
    if (dirty())
        compile();
}
void StudioCanvas::close() {
    if (busy_)
        return;
    pending_.reset();
    invalid_ = false;
    history_.clear();
    pages_.clear();
    screen_ = selected_ = 0;
    image_.clear();
    error_.clear();
    emit changed();
}
