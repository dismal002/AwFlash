// phoenix-gui main window: Qt5 Widgets, Fusion style, light theme.
#pragma once

#include <QMainWindow>
#include <QProcess>
#include <QStringList>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QTableWidget;
class QToolBar;
class QTreeWidget;

// Round status light: red with a cross when idle, green with a tick while running.
class StatusLight : public QWidget {
 public:
  explicit StatusLight(QWidget* parent = nullptr);
  void setRunning(bool running);
  bool isRunning() const { return running_; }
  QSize sizeHint() const override { return QSize(68, 68); }

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  bool running_ = false;
};

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

 private slots:
  void chooseKey();
  void chooseImage();
  void onStart();
  void onHelp();
  void onUpdate();
  void onExit();
  void onRebootToggled(bool checked);
  void saveSettings();
  void refreshDevices();
  void onProcFinished(int exitCode, QProcess::ExitStatus status);
  void onProcError(QProcess::ProcessError error);
  void updateStartState();

 private:
  QWidget* buildToolbar();
  QWidget* buildPathRow(const QString& label, QLineEdit*& edit);
  void clearResults();
  void setLight(bool running);
  void rescanAndFill();
  QString findProc() const;
  void appendResult(const QString& id, const QString& result, bool ok);

  QToolBar* toolbar_ = nullptr;
  QLineEdit* keyEdit_ = nullptr;
  QLineEdit* imageEdit_ = nullptr;
  QCheckBox* rebootCheck_ = nullptr;
  StatusLight* light_ = nullptr;
  QTreeWidget* tree_ = nullptr;
  QTableWidget* results_ = nullptr;
  QLabel* sucessLabel_ = nullptr;
  QLabel* failedLabel_ = nullptr;
  QLabel* totalLabel_ = nullptr;
  QLabel* hintLabel_ = nullptr;

  QProcess* proc_ = nullptr;
  bool running_ = false;
  bool devicesResolved_ = false;
  int successCount_ = 0;
  int failedCount_ = 0;
  QStringList flashDevices_;  // selectors passed to flash
};
