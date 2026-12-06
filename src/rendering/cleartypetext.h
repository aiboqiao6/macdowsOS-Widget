#pragma once

#include <QCache>
#include <QColor>
#include <QImage>
#include <QOpenGLShaderProgram>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <memory>

class QPainter;
class QPainterPath;
class QOpenGLContext;
class QPaintDevice;
class QFont;
class QGlyphRun;
class WidgetRegression;

namespace ClearTypeText {
enum class FontSelection { Application, Painter };
void setEnabled(bool enabled);
bool enabled();
// macOS 风格单通道面积覆盖率；Qt 仅负责整形和提供矢量轮廓。
QImage coverage(const QFont& font, const QString& text, QPoint* offset = nullptr, bool phonetic = false);
// 已排版的字形在同一覆盖率扫描器中绘制，保留调用者的换行和字形位置。
bool drawGlyphRun(QPainter& painter, const QPointF& baseline, const QGlyphRun& run);
bool rasterizeGlyphRuns(const QList<QGlyphRun>& runs, const QFont& font, const QColor& color,
                       const QPointF& offset, qreal scale, QImage& image, QRect& bounds);
// Horizontal ink bounds for single-line fitting; vertical positioning still uses
// the primary font ascent/descent, as on the original drawing path.
QRectF phoneticBounds(const QFont& font, const QString& text);
bool draw(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic = false,
          FontSelection selection = FontSelection::Application);
// 普通控件与 GL 共用字形缓存，统计用于验证控件确实经过统一入口。
quint64 rasterDrawCount();
#ifdef QT_TESTLIB_LIB
QImage rasterizeOutlineForTest(const QPainterPath& outline, const QRect& bounds);
QImage rasterizeSvgOutlineForTest(const QPainterPath& outline, const QRect& bounds, bool aliased);
#endif

// 每个 GL 窗口独立拥有纹理和着色器；必须在所属上下文当前时释放。
class Renderer final
{
public:
    void begin(QPaintDevice* device, const QSize& nativeSize);
    void end();
    void clear();
    bool paint(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic,
               FontSelection selection);
private:
    friend class ::WidgetRegression;
    struct Mask {
        ~Mask();
        QPointer<QOpenGLContext> owner;
        QImage pixels;
        QSize size;
        QPoint offset;
        unsigned int texture = 0;
    };
    std::unique_ptr<QOpenGLShaderProgram> m_shader;
    QCache<QString, Mask> m_masks{4096};
    unsigned int m_vertexBuffer = 0;
    int m_viewportLocation = -1;
    int m_rectangleLocation = -1;
    int m_maskTextureLocation = -1;
    int m_inkLocation = -1;
    QPaintDevice* m_device = nullptr;
    QSize m_nativeSize;
};
}
