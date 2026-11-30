#pragma once
#include "shellsurface.h"
#include "windowmodel.h"
class WindowOverview final : public ShellSurface {
  public:
    WindowOverview(WindowModel *, bool stage, std::function<void(const QString &)>);
    ~WindowOverview() override;
    void open(QScreen *screen, const QString &app = {});
    void synchronize();

  protected:
    void paintOverlay(QPainter &) override;
    void hideEvent(QHideEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool event(QEvent *) override;
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;

  private:
    friend class WidgetRegression;
    struct Entry {
        DesktopWindow window;
        QRectF tile, preview;
        quintptr thumbnail = 0;
    };
    void releaseThumbnails();
    void updateThumbnails();
    WindowModel *m_model;
    std::function<void(const QString &)> m_action;
    bool m_stage = false;
    QString m_filter;
    QVector<Entry> m_entries;
};
