#include "icons.h"

#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QPainterPath>

namespace icons {

QIcon make(const QString& kind) {
  QPixmap pm(32, 32);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  const QColor blue(0x1f, 0x5f, 0xa8);
  const QColor dark(0x22, 0x2a, 0x35);
  const QColor green(0x1f, 0x8a, 0x3c);
  const QColor amber(0xc8, 0x7a, 0x00);
  const QColor red(0xb3, 0x26, 0x1e);

  if (kind == "key") {
    // A key: ring on the left, shaft and two teeth to the right.
    p.setPen(QPen(amber.darker(130), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(10, 16), 6, 6);
    p.setPen(QPen(amber.darker(150), 3, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(16, 16), QPointF(29, 16));
    p.drawLine(QPointF(24, 16), QPointF(24, 21));
    p.drawLine(QPointF(28, 16), QPointF(28, 20));
  } else if (kind == "image") {
    // A framed picture: mountains and a sun.
    p.setPen(QPen(blue, 2));
    p.setBrush(QColor(0xdf, 0xee, 0xfb));
    p.drawRoundedRect(QRectF(4, 6, 24, 20), 2, 2);
    QPolygonF hill;
    hill << QPointF(5, 25) << QPointF(12, 15) << QPointF(18, 22) << QPointF(22, 18) << QPointF(27, 24)
         << QPointF(27, 25);
    p.setPen(Qt::NoPen);
    p.setBrush(blue);
    p.drawPolygon(hill);
    p.setBrush(amber);
    p.drawEllipse(QPointF(21, 12), 2.2, 2.2);
  } else if (kind == "start") {
    // Play triangle.
    p.setPen(QPen(green.darker(130), 2));
    p.setBrush(green);
    QPolygonF tri;
    tri << QPointF(9, 5) << QPointF(26, 16) << QPointF(9, 27);
    p.drawPolygon(tri);
  } else if (kind == "help") {
    // Question mark in a circle.
    p.setPen(QPen(blue, 2));
    p.setBrush(QColor(0xe8, 0xf1, 0xfb));
    p.drawEllipse(QPointF(16, 16), 12, 12);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(17);
    p.setFont(f);
    p.setPen(blue.darker(120));
    p.drawText(QRectF(4, 3, 24, 26), Qt::AlignCenter, "?");
  } else if (kind == "update") {
    // Two curved arrows in a circle.
    p.setPen(QPen(amber.darker(120), 3, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    QRectF r(6, 6, 20, 20);
    p.drawArc(r, 30 * 16, 140 * 16);
    p.drawArc(r, 210 * 16, 140 * 16);
    p.setPen(Qt::NoPen);
    p.setBrush(amber.darker(120));
    QPolygonF a1;
    a1 << QPointF(22, 6) << QPointF(28, 10) << QPointF(21, 13);
    p.drawPolygon(a1);
    QPolygonF a2;
    a2 << QPointF(10, 26) << QPointF(4, 22) << QPointF(11, 19);
    p.drawPolygon(a2);
  } else if (kind == "exit") {
    // Door frame with an arrow going out to the right.
    p.setPen(QPen(red.darker(120), 2));
    p.setBrush(Qt::NoBrush);
    QPainterPath door;
    door.moveTo(15, 5);
    door.lineTo(6, 5);
    door.lineTo(6, 27);
    door.lineTo(15, 27);
    p.drawPath(door);
    p.setPen(QPen(red, 3, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(14, 16), QPointF(27, 16));
    p.setPen(Qt::NoPen);
    p.setBrush(red);
    QPolygonF arr;
    arr << QPointF(27, 10) << QPointF(31, 16) << QPointF(27, 22);
    // Keep the arrow head inside the 32 px box.
    arr.clear();
    arr << QPointF(23, 11) << QPointF(28, 16) << QPointF(23, 21);
    p.drawPolygon(arr);
  } else {
    p.setPen(QPen(dark, 2));
    p.drawRect(6, 6, 20, 20);
  }
  p.end();
  return QIcon(pm);
}

}  // namespace icons
