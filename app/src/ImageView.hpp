#pragma once
// #include "ff/TilePyramid.hpp"
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPointF>
#include <QThreadPool>
#include <functional>
#include <map>
#include <set>
class ImageView : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core
{
    Q_OBJECT
  public:
    explicit ImageView(QWidget *parent = nullptr);
    ~ImageView() override;
    // void setImage(std::shared_ptr<const ff::TilePyramid> pyramid, ff::FramePtr frame);
    bool verifyLut();
    void benchmark(std::function<void(double, bool)> done);
    void setBudget(size_t bytes)
    {
        budget_ = bytes;
    }
    // void setLut(ff::LutParams params);
  signals:
    void picked(QString);
    void hud(QString);

  protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int, int) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

  private:
    struct Draw
    {
        GLuint texture;
        QVector4D rect;
    };
    void refresh();
    void clearTextures();
    std::shared_ptr<const ff::TilePyramid> pyramid_;
    ff::FramePtr frame_;
    QThreadPool readers_;
    ff::TileLruCache decoded_{16 * 1024 * 1024};
    std::set<ff::TileId> pending_;
    size_t budget_ = 512ull * 1024 * 1024;
    ff::LutParams lut_;
    std::unique_ptr<QOpenGLShaderProgram> shader_;
    GLint rectLoc_ = -1, lutLoc_ = -1;
    std::vector<GLuint> spare_;
    std::map<ff::TileId, uint64_t> age_;
    uint64_t epoch_ = 0;
    void releaseGL();
    GLuint vao_ = 0, pbo_[2]{};
    int next_ = 0;
    std::map<ff::TileId, GLuint> cache_;
    std::vector<Draw> draws_;
    double zoom_ = 1;
    QPointF origin_, last_, mark_;
    bool measured_ = false, ready_ = false;
};
