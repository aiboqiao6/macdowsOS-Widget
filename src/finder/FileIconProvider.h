#pragma once

#include <QQuickImageProvider>

class FinderGlyphProvider final : public QQuickImageProvider
{
public:
    FinderGlyphProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

// Uses Windows Shell associations for files with Windows-specific types.
class FileIconProvider final : public QQuickImageProvider
{
public:
    FileIconProvider();

    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &requestedSize) override;
};
