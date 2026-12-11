#include "ImageView.hpp"
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QTimer>
#include <QWheelEvent>
#include <cmath>
ImageView::ImageView(QWidget *p) : QOpenGLWidget(p)
{
    setMouseTracking(true);
    readers_.setMaxThreadCount(2);
}
void ImageView::clearTextures()
{
    for (auto &item : cache_)
        spare_.push_back(item.second);
    cache_.clear();
    age_.clear();
    draws_.clear();
}
ImageView::~ImageView()
{
    readers_.clear();
    readers_.waitForDone();
    if (context())
        disconnect(context(), nullptr, this, nullptr);
    releaseGL();
}
void ImageView::releaseGL()
{
    if (context() && ready_)
    {
        makeCurrent();
        clearTextures();
        glDeleteBuffers(2, pbo_);
        glDeleteVertexArrays(1, &vao_);
        glDeleteTextures(GLsizei(spare_.size()), spare_.data());
        spare_.clear();
        shader_.reset();
        ready_ = false;
        doneCurrent();
    }
}
void ImageView::initializeGL()
{
    if (!initializeOpenGLFunctions())
        return;
    const char *vert = R"(#version 330 core
uniform vec4 rect;
out vec2 uv;
void main(){uv=vec2(gl_VertexID%2,gl_VertexID/2);gl_Position=vec4(rect.xy+uv*rect.zw,0,1);})";
    const char *frag = R"(#version 330 core
uniform usampler2D tile;
uniform vec4 lut;
in vec2 uv;out vec4 color;
void main(){float v=float(texture(tile,uv).r);float y=pow(clamp((v-lut.y)/lut.x+0.5,0.,1.),1./lut.z);color=vec4(vec3(mix(y,1.-y,lut.w)),1.);})";
    shader_ = std::make_unique<QOpenGLShaderProgram>();
    if (!shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, vert) ||
        !shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, frag) || !shader_->link())
        return;
    glGenVertexArrays(1, &vao_);
    glGenBuffers(2, pbo_);
    ready_ = true;
    rectLoc_ = shader_->uniformLocation("rect");
    lutLoc_ = shader_->uniformLocation("lut");
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ImageView::releaseGL, Qt::DirectConnection);
}
// void ImageView::setImage(std::shared_ptr<const ff::TilePyramid> p, ff::FramePtr f)
// {
//     bool fit = !pyramid_ || pyramid_->width() != p->width() || pyramid_->height() != p->height();
//     pending_.clear();
//     decoded_.clear();
//     readers_.clear();
//     pyramid_ = std::move(p);
//     frame_ = std::move(f);
//     if (fit)
//     {
//         zoom_ = std::min(double(width()) / pyramid_->width(), double(height()) / pyramid_->height());
//         origin_ = {0, 0};
//     }
//     if (ready_)
//     {
//         makeCurrent();
//         clearTextures();
//         refresh();
//         doneCurrent();
//     }
//     update();
// }
// void ImageView::setLut(ff::LutParams l)
// {
//     lut_ = l;
//     update();
// }
void ImageView::resizeGL(int, int)
{
    if (ready_)
        refresh();
}
void ImageView::refresh()
{
    draws_.clear();
    if (!pyramid_ || width() < 1 || height() < 1)
        return;
    int level = std::clamp(int(std::floor(std::log2(1 / std::max(zoom_, 0.00001)))), 0, pyramid_->levels() - 1);
    auto scale = 1u << level;
    auto w = (pyramid_->width() + scale - 1) / scale, h = (pyramid_->height() + scale - 1) / scale;
    double px = zoom_ * scale;
    int nx = pyramid_->tilesX(level), ny = pyramid_->tilesY(level);
    int x0 = std::clamp(int(std::floor(-origin_.x() / (256 * px))), 0, nx),
        y0 = std::clamp(int(std::floor(-origin_.y() / (256 * px))), 0, ny);
    int x1 = std::clamp(int(std::ceil((width() - origin_.x()) / (256 * px))), 0, nx),
        y1 = std::clamp(int(std::ceil((height() - origin_.y()) / (256 * px))), 0, ny);
    ++epoch_;
    // 保留视口及一圈预取区域，预算不足时回收最近最少使用的纹理。
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (cache_.count({level, x, y}))
                age_[{level, x, y}] = epoch_;
    QElapsedTimer timer;
    timer.start();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    for (int y = std::max(0, y0 - 1); y < std::min(ny, y1 + 1); ++y)
        for (int x = std::max(0, x0 - 1); x < std::min(nx, x1 + 1); ++x)
        {
            ff::TileId id{level, x, y};
            int tw = int(std::min(256u, w - 256 * x)), th = int(std::min(256u, h - 256 * y));
            if (!cache_.count(id))
            {
                if (pyramid_->diskBacked() && !decoded_.contains(id))
                {
                    if (pending_.insert(id).second)
                    {
                        auto source = pyramid_;
                        readers_.start([this, source, id] {
                            auto tile = source->tile(id.level, id.x, id.y);
                            QMetaObject::invokeMethod(
                                this,
                                [this, source, id, tile = std::move(tile)] {
                                    if (source != pyramid_)
                                        return;
                                    pending_.erase(id);
                                    if (!tile)
                                    {
                                        emit picked(QString::fromStdString(tile.error().toString()));
                                        return;
                                    }
                                    decoded_.put(id, tile.value());
                                    makeCurrent();
                                    refresh();
                                    doneCurrent();
                                    update();
                                },
                                Qt::QueuedConnection);
                        });
                    }
                    continue;
                }
                if (spare_.empty() && (cache_.size() + 1) * 256ull * 256 * 2 > budget_)
                {
                    auto victim = std::min_element(age_.begin(), age_.end(),
                                                   [](auto &a, auto &b) { return a.second < b.second; });
                    if (victim != age_.end() && victim->second < epoch_)
                    {
                        spare_.push_back(cache_.at(victim->first));
                        cache_.erase(victim->first);
                        age_.erase(victim);
                    }
                }
                if (spare_.empty() && (cache_.size() + 1) * 256ull * 256 * 2 > budget_)
                    continue;
                auto tile = pyramid_->diskBacked() ? ff::Result<std::vector<uint16_t>>::success(decoded_.get(id))
                                                   : pyramid_->tile(level, x, y);
                if (!tile)
                    continue;
                GLuint texture;
                if (spare_.empty())
                    glGenTextures(1, &texture);
                else
                {
                    texture = spare_.back();
                    spare_.pop_back();
                }
                glBindTexture(GL_TEXTURE_2D, texture);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, tw, th, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, nullptr);
                glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo_[next_]);
                next_ = 1 - next_;
                glBufferData(GL_PIXEL_UNPACK_BUFFER, tw * th * 2, tile.value().data(), GL_STREAM_DRAW);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tw, th, GL_RED_INTEGER, GL_UNSIGNED_SHORT, nullptr);
                glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
                cache_[id] = texture;
            }
            age_[id] = epoch_;
            if (x < x0 || x >= x1 || y < y0 || y >= y1)
                continue;
            draws_.push_back({cache_.at(id), QVector4D(float(2 * (origin_.x() + x * 256 * px) / width() - 1),
                                                       float(1 - 2 * (origin_.y() + y * 256 * px) / height()),
                                                       float(2 * tw * px / width()), float(-2 * th * px / height()))});
        }
    emit hud(QString("瓦片更新 %1 ms   |   L%2   |   %3 个瓦片   |   纹理约 %4 MiB")
                 .arg(timer.nsecsElapsed() / 1e6, 0, 'f', 1)
                 .arg(level)
                 .arg(draws_.size())
                 .arg(cache_.size() / 8., 0, 'f', 1));
}
void ImageView::benchmark(std::function<void(double, bool)> done)
{
    if (!ready_ || !pyramid_)
    {
        done(0, false);
        return;
    }
    struct Samples
    {
        QElapsedTimer elapsed;
        std::vector<double> ms;
        double fit;
        int frames = 0;
    };
    auto samples = std::make_shared<Samples>();
    samples->fit = zoom_;
    auto *ticks = new QTimer(this);
    ticks->setInterval(1);
    samples->elapsed.start();
    connect(ticks, &QTimer::timeout, this, [this, samples, ticks, done] {
        if (!pending_.empty())
            return;
        // 同步 GPU 后记录完整帧延迟，包含缺页读取和上传时间。
        makeCurrent();
        glFinish();
        doneCurrent();
        if (samples->frames > 0)
            samples->ms.push_back(samples->elapsed.nsecsElapsed() / 1e6);
        if (++samples->frames > 120)
        {
            ticks->stop();
            ticks->deleteLater();
            std::sort(samples->ms.begin(), samples->ms.end());
            done(samples->ms[113], verifyLut());
            return;
        }
        samples->elapsed.restart();
        double phase = samples->frames * .1;
        zoom_ = samples->fit * (1.2 + .18 * std::sin(phase));
        origin_ = {-width() * (.08 + .07 * std::sin(phase)), -height() * (.05 + .04 * std::cos(phase))};
        makeCurrent();
        refresh();
        doneCurrent();
        repaint();
    });
    ticks->start();
}
bool ImageView::verifyLut()
{
    if (!ready_ || !pyramid_ || draws_.empty() || !pending_.empty())
        return false;
    auto snapshot = grabFramebuffer();
    if (snapshot.isNull())
        return false;
    int level = std::clamp(int(std::floor(std::log2(1 / std::max(zoom_, 0.00001)))), 0, pyramid_->levels() - 1);
    auto scale = 1u << level;
    ff::TileLruCache testCache(8 * 1024 * 1024);
    auto ratio = devicePixelRatioF();
    int checked = 0;
    for (int y = 1; y < snapshot.height(); y += std::max(1, snapshot.height() / 72))
        for (int x = 1; x < snapshot.width(); x += std::max(1, snapshot.width() / 72))
        {
            int u = int(std::floor(((x + .5) / ratio - origin_.x()) / (scale * zoom_)));
            int v = int(std::floor(((y + .5) / ratio - origin_.y()) / (scale * zoom_)));
            if (u < 0 || v < 0 || u >= int(pyramid_->width(level)) || v >= int(pyramid_->height(level)))
                continue;
            ff::TileId id{level, u / 256, v / 256};
            if (!cache_.count(id))
                continue;
            if (!testCache.contains(id))
            {
                auto t = pyramid_->tile(level, id.x, id.y);
                if (!t)
                    return false;
                testCache.put(id, t.value());
            }
            auto values = testCache.get(id);
            auto width = std::min(256u, pyramid_->width(level) - id.x * 256);
            auto expected = ff::applyLut(lut_, values[(v % 256) * width + u % 256]);
            if (std::abs(qRed(snapshot.pixel(x, y)) - std::lround(expected)) > 1)
                return false;
            ++checked;
        }
    return checked >= 1000;
}
void ImageView::paintGL()
{
    if (!ready_)
        return;
    glClearColor(.06f, .07f, .08f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(shader_->programId());
    glBindVertexArray(vao_);
    shader_->setUniformValue(lutLoc_, QVector4D(float(lut_.windowWidth), float(lut_.windowLevel), float(lut_.gamma),
                                                lut_.invert ? 1.f : 0.f));
    for (auto &draw : draws_)
    {
        shader_->setUniformValue(rectLoc_, draw.rect);
        glBindTexture(GL_TEXTURE_2D, draw.texture);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}
void ImageView::wheelEvent(QWheelEvent *e)
{
    auto next = std::clamp(zoom_ * std::pow(1.2, e->angleDelta().y() / 120.), 0.001, 64.);
    origin_ = e->position() - (e->position() - origin_) * (next / zoom_);
    zoom_ = next;
    if (ready_)
    {
        makeCurrent();
        refresh();
        doneCurrent();
    }
    update();
}
void ImageView::mousePressEvent(QMouseEvent *e)
{
    last_ = e->position();
    if (e->button() == Qt::RightButton)
    {
        mark_ = (last_ - origin_) / zoom_;
        measured_ = true;
    }
}
void ImageView::mouseMoveEvent(QMouseEvent *e)
{
    if (!pyramid_)
        return;
    if (e->buttons() & Qt::LeftButton)
    {
        origin_ += e->position() - last_;
        if (ready_)
        {
            makeCurrent();
            refresh();
            doneCurrent();
        }
        update();
    }
    last_ = e->position();
    auto p = (last_ - origin_) / zoom_;
    int x = int(std::floor(p.x())), y = int(std::floor(p.y()));
    if (x < 0 || y < 0 || x >= int(pyramid_->width()) || y >= int(pyramid_->height()))
        return;
    if (!frame_)
    {
        emit picked(QString("(%1, %2) px").arg(x).arg(y));
        return;
    }
    auto v = frame_->pixels()[size_t(y) * frame_->stride() + x];
    QString s = QString("(%1, %2)   %3 LSB   %4 OD")
                    .arg(x)
                    .arg(y)
                    .arg(v)
                    .arg(-std::log10(std::max(.5, double(v)) / 65535), 0, 'f', 3);
    if (measured_)
        s += QString("   %1 mm")
                 .arg(std::hypot((p.x() - mark_.x()) * frame_->pixelPitchUmX,
                                 (p.y() - mark_.y()) * frame_->pixelPitchUmY) /
                          1000,
                      0, 'f', 3);
    emit picked(s);
}
