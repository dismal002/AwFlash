// phoenix-gui entry point.
#include <QApplication>
#include <QFileInfo>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QTimer>

#include "mainwindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setOrganizationName(QStringLiteral("PhoenixUSBPro"));
  app.setApplicationName(QStringLiteral("phoenix-gui"));
  app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

  // Light theme.
  QPalette pal = app.style()->standardPalette();
  pal.setColor(QPalette::Window, QColor(0xf7, 0xf8, 0xfa));
  pal.setColor(QPalette::WindowText, QColor(0x1c, 0x21, 0x28));
  pal.setColor(QPalette::Base, QColor(0xff, 0xff, 0xff));
  pal.setColor(QPalette::AlternateBase, QColor(0xf0, 0xf3, 0xf7));
  pal.setColor(QPalette::Text, QColor(0x1c, 0x21, 0x28));
  pal.setColor(QPalette::Button, QColor(0xec, 0xef, 0xf3));
  pal.setColor(QPalette::ButtonText, QColor(0x1c, 0x21, 0x28));
  pal.setColor(QPalette::Highlight, QColor(0x2f, 0x6f, 0xb7));
  pal.setColor(QPalette::HighlightedText, QColor(0xff, 0xff, 0xff));
  pal.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xdc));
  pal.setColor(QPalette::ToolTipText, QColor(0x1c, 0x21, 0x28));
  app.setPalette(pal);

  // Hidden switch: --screenshot <file> shows the window, saves a picture after
  // about 250 ms and quits.
  QString shotFile;
  const QStringList args = app.arguments();
  for (int i = 1; i < args.size(); i++) {
    if (args[i] == QStringLiteral("--screenshot") && i + 1 < args.size()) shotFile = args[i + 1];
  }

  MainWindow w;
  w.show();
  if (!shotFile.isEmpty()) {
    QTimer::singleShot(250, &w, [&w, shotFile]() {
      w.grab().save(shotFile);
      QApplication::quit();
    });
  }
  return app.exec();
}
