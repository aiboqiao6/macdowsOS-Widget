#pragma once

#include <QImage>
#include <QPoint>

struct FontGlyphImage {
    enum Status { Missing, Rendered, Unsupported };
    Status status = Missing;
    QImage image;
    QPoint offset;
};
