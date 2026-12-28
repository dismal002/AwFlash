// Toolbar icons drawn with QPainter (no image files needed).
#pragma once

#include <QIcon>
#include <QString>

namespace icons {
// kind: "key", "image", "start", "help", "update", "exit"
QIcon make(const QString& kind);
}  // namespace icons
