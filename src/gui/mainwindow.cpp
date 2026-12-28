#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "icons.h"

namespace {

const int kMaxDevices = 8;
const char* const kAppVersion = "1.0.0";

QString procExeName() {
#ifdef Q_OS_WIN
  return QStringLiteral("phoenix-proc.exe");
#else
  return QStringLiteral("phoenix-proc");
#endif
}

}  // namespace

// ---- StatusLight --------------------------------------------------------

StatusLight::StatusLight(QWidget* parent) : QWidget(parent) {
  setFixedSize(68, 68);
  setToolTip(QStringLiteral("Idle: press Start to begin."));
}

void StatusLight::setRunning(bool running) {
  running_ = running;
  setToolTip(running ? QStringLiteral("Running: you may connect devices now.")
                     : QStringLiteral("Idle: press Start to begin."));
  update();
}

void StatusLight::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const QRectF r(4, 4, width() - 8, height() - 8);
  if (running_) {
    p.setPen(QPen(QColor(0x14, 0x5a, 0x28), 3));
    p.setBrush(QColor(0x2e, 0xb8, 0x4f));
    p.drawEllipse(r);
    QPen tick(Qt::white, 6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(tick);
    QPainterPath path;
    path.moveTo(r.left() + r.width() * 0.24, r.top() + r.height() * 0.52);
    path.lineTo(r.left() + r.width() * 0.43, r.top() + r.height() * 0.72);
    path.lineTo(r.left() + r.width() * 0.78, r.top() + r.height() * 0.30);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
  } else {
    p.setPen(QPen(QColor(0x7a, 0x15, 0x12), 3));
    p.setBrush(QColor(0xd6, 0x3a, 0x30));
    p.drawEllipse(r);
    QPen cross(Qt::white, 6, Qt::SolidLine, Qt::RoundCap);
    p.setPen(cross);
    qreal a = r.width() * 0.28;
    p.drawLine(QPointF(r.center().x() - a, r.center().y() - a), QPointF(r.center().x() + a, r.center().y() + a));
    p.drawLine(QPointF(r.center().x() + a, r.center().y() - a), QPointF(r.center().x() - a, r.center().y() + a));
  }
}

// ---- MainWindow ---------------------------------------------------------

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle(QStringLiteral("Phoenix FEL/FES Tool"));
  resize(900, 520);
  setMinimumSize(760, 440);

  QWidget* central = new QWidget(this);
  QVBoxLayout* root = new QVBoxLayout(central);
  root->setContentsMargins(10, 8, 10, 8);
  root->setSpacing(8);

  // 1. Toolbar.
  toolbar_ = qobject_cast<QToolBar*>(buildToolbar());
  root->addWidget(toolbar_);

  // 2. Path rows and 3. status light at the top right.
  QHBoxLayout* topRow = new QHBoxLayout();
  QVBoxLayout* pathCol = new QVBoxLayout();
  pathCol->setSpacing(6);
  pathCol->addWidget(buildPathRow(QStringLiteral("Key"), keyEdit_));
  pathCol->addWidget(buildPathRow(QStringLiteral("Image"), imageEdit_));
  topRow->addLayout(pathCol, 1);
  light_ = new StatusLight(this);
  topRow->addWidget(light_, 0, Qt::AlignTop | Qt::AlignRight);
  root->addLayout(topRow);

  // 4. Device tree (wider) and 5. result table side by side.
  QHBoxLayout* midRow = new QHBoxLayout();
  tree_ = new QTreeWidget(this);
  tree_->setColumnCount(4);
  tree_->setHeaderLabels(QStringList() << QStringLiteral("Device") << QStringLiteral("Type") << QStringLiteral("ID")
                                       << QStringLiteral("Progress"));
  tree_->setRootIsDecorated(true);
  tree_->setSelectionMode(QAbstractItemView::NoSelection);
  tree_->setFocusPolicy(Qt::NoFocus);
  tree_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  tree_->setColumnWidth(0, 300);
  tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  tree_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  tree_->setMinimumHeight(120);
  midRow->addWidget(tree_, 3);

  results_ = new QTableWidget(0, 2, this);
  results_->setHorizontalHeaderLabels(QStringList() << QStringLiteral("ID") << QStringLiteral("Result"));
  results_->verticalHeader()->setVisible(false);
  results_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  results_->setSelectionMode(QAbstractItemView::NoSelection);
  results_->setFocusPolicy(Qt::NoFocus);
  results_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  results_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  results_->setMinimumHeight(120);
  midRow->addWidget(results_, 2);
  root->addLayout(midRow, 1);

  // 6. Easy Wizard group.
  QGroupBox* wizard = new QGroupBox(QStringLiteral("Easy Wizard"), this);
  QVBoxLayout* wizLayout = new QVBoxLayout(wizard);
  wizLayout->setSpacing(2);
  const QStringList steps = QStringList()
                            << QStringLiteral("1. Connect the USB hub first, with no device plugged into it.")
                            << QStringLiteral("2. Choose the key file and the image file, then press Start.")
                            << QStringLiteral("3. Plug in new devices only while the light is green. Never plug them in "
                                              "while the light is red.")
                            << QStringLiteral("4. Do not unplug a device while it is processing. After that, identify "
                                              "each device by its ID.");
  for (const QString& s : steps) {
    QLabel* l = new QLabel(s, wizard);
    l->setWordWrap(true);
    wizLayout->addWidget(l);
  }
  root->addWidget(wizard);

  // 7. Statistics group.
  QGroupBox* stats = new QGroupBox(QStringLiteral("Statistics"), this);
  QHBoxLayout* statsLayout = new QHBoxLayout(stats);
  sucessLabel_ = new QLabel(QStringLiteral("Sucess: 0"), stats);
  failedLabel_ = new QLabel(QStringLiteral("Failed: 0"), stats);
  totalLabel_ = new QLabel(QStringLiteral("Total: 0"), stats);
  hintLabel_ = new QLabel(QStringLiteral("Waiting for Start."), stats);
  hintLabel_->setStyleSheet(QStringLiteral("color: #555;"));
  statsLayout->addWidget(sucessLabel_);
  statsLayout->addSpacing(18);
  statsLayout->addWidget(failedLabel_);
  statsLayout->addSpacing(18);
  statsLayout->addWidget(totalLabel_);
  statsLayout->addStretch(1);
  statsLayout->addWidget(hintLabel_);
  root->addWidget(stats);

  setCentralWidget(central);

  // Start at up to 8 rows in the hidden Devices table? Not needed; no device message is shown.
  // Load saved settings.
  {
    QSettings s(QStringLiteral("PhoenixUSBPro"), QStringLiteral("phoenix-gui"));
    keyEdit_->setText(s.value(QStringLiteral("key")).toString());
    imageEdit_->setText(s.value(QStringLiteral("image")).toString());
    rebootCheck_->setChecked(s.value(QStringLiteral("reboot"), false).toBool());
  }

  connect(keyEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updateStartState(); });
  connect(imageEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updateStartState(); });
  connect(rebootCheck_, &QCheckBox::toggled, this, &MainWindow::onRebootToggled);

  refreshDevices();
  updateStartState();
}

MainWindow::~MainWindow() {
  if (proc_) {
    proc_->disconnect(this);
    if (proc_->state() != QProcess::NotRunning) {
      proc_->kill();
      proc_->waitForFinished(1000);
    }
    delete proc_;
    proc_ = nullptr;
  }
}

QWidget* MainWindow::buildToolbar() {
  QToolBar* bar = new QToolBar(this);
  bar->setMovable(false);
  bar->setFloatable(false);
  bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  bar->setIconSize(QSize(24, 24));
  bar->setStyleSheet(QStringLiteral("QToolBar { background: #f4f6f9; border: 1px solid #cfd6df; spacing: 4px; padding: 3px; }"
                                    "QToolButton { padding: 4px 10px; }"));

  auto addButton = [&](const QString& text, const QString& icon, const QString& tip) {
    QAction* a = bar->addAction(icons::make(icon), text);
    a->setToolTip(tip);
    if (QWidget* w = bar->widgetForAction(a)) w->setToolTip(tip);
    return a;
  };
  QAction* keyAct = addButton(QStringLiteral("Key"), QStringLiteral("key"),
                              QStringLiteral("Choose the key file (not sent to the device)."));
  QAction* imageAct = addButton(QStringLiteral("Image"), QStringLiteral("image"),
                                QStringLiteral("Choose the image file to flash."));
  QAction* startAct = addButton(QStringLiteral("Start"), QStringLiteral("start"),
                                QStringLiteral("Start flashing the listed devices."));
  QAction* helpAct = addButton(QStringLiteral("Help"), QStringLiteral("help"),
                               QStringLiteral("Show the version and the four steps."));
  QAction* updateAct = addButton(QStringLiteral("Update"), QStringLiteral("update"),
                                 QStringLiteral("Show update information."));
  QAction* exitAct = addButton(QStringLiteral("Exit"), QStringLiteral("exit"),
                               QStringLiteral("Save settings and close the program."));
  connect(keyAct, &QAction::triggered, this, &MainWindow::chooseKey);
  connect(imageAct, &QAction::triggered, this, &MainWindow::chooseImage);
  connect(startAct, &QAction::triggered, this, &MainWindow::onStart);
  connect(helpAct, &QAction::triggered, this, &MainWindow::onHelp);
  connect(updateAct, &QAction::triggered, this, &MainWindow::onUpdate);
  connect(exitAct, &QAction::triggered, this, &MainWindow::onExit);

  bar->addSeparator();
  rebootCheck_ = new QCheckBox(QStringLiteral("Reboot"), bar);
  rebootCheck_->setToolTip(QStringLiteral("Save the reboot option. It does not reboot any device."));
  bar->addWidget(rebootCheck_);
  return bar;
}

QWidget* MainWindow::buildPathRow(const QString& label, QLineEdit*& edit) {
  QWidget* row = new QWidget(this);
  QHBoxLayout* h = new QHBoxLayout(row);
  h->setContentsMargins(0, 0, 0, 0);
  h->setSpacing(6);
  QLabel* l = new QLabel(label, row);
  l->setFixedWidth(48);
  edit = new QLineEdit(row);
  edit->setPlaceholderText(label);
  edit->setClearButtonEnabled(true);
  h->addWidget(l);
  h->addWidget(edit, 1);
  return row;
}

void MainWindow::updateStartState() {
  // Start is enabled only when both fields are filled and nothing is running.
  bool ready = !running_ && !keyEdit_->text().trimmed().isEmpty() && !imageEdit_->text().trimmed().isEmpty();
  if (toolbar_) {
    for (QAction* a : toolbar_->actions()) {
      if (a->text() == QStringLiteral("Start")) a->setEnabled(ready);
    }
  }
}

void MainWindow::saveSettings() {
  QSettings s(QStringLiteral("PhoenixUSBPro"), QStringLiteral("phoenix-gui"));
  s.setValue(QStringLiteral("key"), keyEdit_->text());
  s.setValue(QStringLiteral("image"), imageEdit_->text());
  s.setValue(QStringLiteral("reboot"), rebootCheck_->isChecked());
  s.sync();
}

void MainWindow::onRebootToggled(bool) { saveSettings(); }

void MainWindow::chooseKey() {
  QString startDir;
  QString cur = keyEdit_->text().trimmed();
  if (!cur.isEmpty())
    startDir = QFileInfo(cur).absolutePath();
  else
    startDir = QDir::currentPath();
  QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Key File"), startDir,
                                           QStringLiteral("Key files (*.Key);;All files (*)"));
  if (f.isEmpty()) return;
  keyEdit_->setText(f);
  saveSettings();
  updateStartState();
}

void MainWindow::chooseImage() {
  QString startDir;
  QString cur = imageEdit_->text().trimmed();
  if (!cur.isEmpty())
    startDir = QFileInfo(cur).absolutePath();
  else
    startDir = QDir::currentPath();
  QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Image File"), startDir,
                                           QStringLiteral("Image files (*.img);;All files (*)"));
  if (f.isEmpty()) return;
  imageEdit_->setText(f);
  saveSettings();
  updateStartState();
}

QString MainWindow::findProc() const {
  const QString exe = procExeName();
  const QString env = qEnvironmentVariable("PHOENIX_PROC");
  if (!env.isEmpty() && QFileInfo(env).isFile()) return env;
  const QString appDir = QCoreApplication::applicationDirPath();
  const QString cwd = QDir::currentPath();
  const QStringList candidates = QStringList() << (appDir + QStringLiteral("/../") + exe) << (appDir + QStringLiteral("/") + exe)
                                               << (cwd + QStringLiteral("/") + exe)
                                               << (cwd + QStringLiteral("/linux-port/") + exe);
  for (const QString& c : candidates) {
    QFileInfo fi(c);
    if (fi.isFile() && fi.isExecutable()) return fi.canonicalFilePath();
  }
  return QString();
}

void MainWindow::refreshDevices() {
  devicesResolved_ = false;
  QStringList ports;
  QString proc = findProc();
  if (!proc.isEmpty()) {
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(proc, QStringList() << QStringLiteral("device") << QStringLiteral("list"));
    if (p.waitForStarted(3000) && p.waitForFinished(5000)) {
      const QString out = QString::fromUtf8(p.readAllStandardOutput());
      const QRegularExpression re(QStringLiteral("^\\[\\d+\\]\\s+(\\S+)\\s+devpath="));
      for (const QString& line : out.split(QLatin1Char('\n'))) {
        QRegularExpressionMatch m = re.match(line.trimmed());
        if (m.hasMatch() && ports.size() < kMaxDevices) ports << m.captured(1);
      }
    } else {
      p.kill();
      p.waitForFinished(500);
    }
  }
  flashDevices_ = ports;

  tree_->clear();
  QTreeWidgetItem* root = new QTreeWidgetItem(QStringList()
                                              << QStringLiteral("USB Allwinner devices") << QStringLiteral("USB"));
  tree_->addTopLevelItem(root);
  if (ports.isEmpty()) {
    QTreeWidgetItem* none = new QTreeWidgetItem(
        QStringList() << QStringLiteral("No device in FEL/FES mode") << QStringLiteral("-"));
    root->addChild(none);
  } else {
    for (int i = 0; i < ports.size(); i++) {
      QTreeWidgetItem* child = new QTreeWidgetItem(
          QStringList() << ports[i] << QStringLiteral("Device") << QString::number(i + 1) << QStringLiteral("Ready"));
      root->addChild(child);
    }
  }
  tree_->expandAll();
}

void MainWindow::clearResults() {
  results_->setRowCount(0);
  successCount_ = 0;
  failedCount_ = 0;
  sucessLabel_->setText(QStringLiteral("Sucess: 0"));
  failedLabel_->setText(QStringLiteral("Failed: 0"));
  totalLabel_->setText(QStringLiteral("Total: 0"));
  QTreeWidgetItem* root = tree_->topLevelItem(0);
  if (root) {
    for (int i = 0; i < root->childCount(); i++) root->child(i)->setText(3, QStringLiteral("Ready"));
  }
}

void MainWindow::setLight(bool running) {
  running_ = running;
  light_->setRunning(running);
  updateStartState();
}

void MainWindow::appendResult(const QString& id, const QString& result, bool ok) {
  int row = results_->rowCount();
  results_->insertRow(row);
  QTableWidgetItem* idItem = new QTableWidgetItem(id);
  QTableWidgetItem* resItem = new QTableWidgetItem(result);
  resItem->setForeground(ok ? QColor(0x1b, 0x7d, 0x36) : QColor(0xc0, 0x28, 0x20));
  results_->setItem(row, 0, idItem);
  results_->setItem(row, 1, resItem);
}

void MainWindow::onStart() {
  const QString key = keyEdit_->text().trimmed();
  const QString image = imageEdit_->text().trimmed();
  if (running_) return;
  if (key.isEmpty() || image.isEmpty()) {
    QMessageBox::warning(this, QStringLiteral("Start"), QStringLiteral("Choose a key file and an image file first."));
    return;
  }
  if (!QFileInfo::exists(key)) {
    QMessageBox::warning(this, QStringLiteral("Start"), QStringLiteral("The key file does not exist:\n") + key);
    return;
  }
  if (!QFileInfo::exists(image)) {
    QMessageBox::warning(this, QStringLiteral("Start"), QStringLiteral("The image file does not exist:\n") + image);
    return;
  }

  // Clear results, counters and progress, save settings and rescan.
  clearResults();
  saveSettings();
  refreshDevices();

  if (flashDevices_.isEmpty()) {
    QMessageBox::warning(this, QStringLiteral("Start"),
                         QStringLiteral("No device in FEL/FES mode was found. Connect a device and press Start again."));
    return;
  }
  const QString proc = findProc();
  if (proc.isEmpty()) {
    QMessageBox::warning(this, QStringLiteral("Start"),
                         QStringLiteral("phoenix-proc was not found. Set PHOENIX_PROC or place it beside phoenix-gui."));
    return;
  }

  QStringList args;
  args << QStringLiteral("flash") << image;
  for (const QString& d : flashDevices_) args << d;

  if (proc_) {
    proc_->disconnect(this);
    delete proc_;
    proc_ = nullptr;
  }
  proc_ = new QProcess(this);
  proc_->setProcessChannelMode(QProcess::MergedChannels);
  connect(proc_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &MainWindow::onProcFinished);
  connect(proc_, &QProcess::errorOccurred, this, &MainWindow::onProcError);

  hintLabel_->setText(QStringLiteral("Running..."));
  setLight(true);
  proc_->start(proc, args);
  if (!proc_->waitForStarted(3000)) {
    setLight(false);
    hintLabel_->setText(QStringLiteral("Could not start phoenix-proc."));
    QMessageBox::warning(this, QStringLiteral("Start"),
                         QStringLiteral("phoenix-proc did not start within 3 seconds."));
    proc_->disconnect(this);
    proc_->kill();
    delete proc_;
    proc_ = nullptr;
    return;
  }
}

void MainWindow::onProcError(QProcess::ProcessError error) {
  if (error == QProcess::FailedToStart) {
    // The start path already reports this case. Ignore late errors here.
  }
}

void MainWindow::onProcFinished(int exitCode, QProcess::ExitStatus status) {
  if (!proc_) return;
  const QString out = QString::fromUtf8(proc_->readAllStandardOutput());
  proc_->disconnect(this);
  proc_->deleteLater();
  proc_ = nullptr;

  const int n = flashDevices_.size();
  QVector<bool> ok(n, false);
  QVector<int> code(n, 0);
  QVector<bool> hasCode(n, false);
  QVector<bool> failed(n, false);

  const QRegularExpression reStart(QStringLiteral("^\\[device id: (\\d+)\\]\\s+.*\\s+0%$"));
  const QRegularExpression reFinish(QStringLiteral("^\\[device id: (\\d+)\\]\\s+Burn Finish;"));
  const QRegularExpression reError(QStringLiteral("^\\[device id: (\\d+)\\]\\s+Error!!!:\\s+rc=(-?\\d+)"));

  for (const QString& lineRaw : out.split(QLatin1Char('\n'))) {
    const QString line = lineRaw.trimmed();
    QRegularExpressionMatch m;
    if ((m = reFinish.match(line)).hasMatch()) {
      int id = m.captured(1).toInt();
      if (id >= 0 && id < n) ok[id] = true;
    } else if ((m = reError.match(line)).hasMatch()) {
      int id = m.captured(1).toInt();
      if (id >= 0 && id < n) {
        failed[id] = true;
        code[id] = m.captured(2).toInt();
        hasCode[id] = true;
      }
    }
  }

  QTreeWidgetItem* root = tree_->topLevelItem(0);
  const bool crashed = (status == QProcess::CrashExit);
  for (int i = 0; i < n; i++) {
    const bool success = !crashed && ok[i] && !failed[i];
    int failCode = 0;
    bool showCode = false;
    if (!success) {
      if (!crashed && hasCode[i]) {
        failCode = code[i];
        showCode = true;
      } else if (!crashed && exitCode != 0) {
        failCode = exitCode;
        showCode = true;
      }
    }
    const QString progress = success ? QStringLiteral("100%")
                                     : (showCode ? QStringLiteral("Fail (%1)").arg(failCode) : QStringLiteral("Fail"));
    if (root && i < root->childCount()) root->child(i)->setText(3, progress);
    const QString idText = QString::number(i + 1);
    if (success) {
      appendResult(idText, QStringLiteral("Success"), true);
      successCount_++;
    } else {
      appendResult(idText, showCode ? QStringLiteral("Failed (rc=%1)").arg(failCode) : QStringLiteral("Failed"), false);
      failedCount_++;
    }
  }
  sucessLabel_->setText(QStringLiteral("Sucess: %1").arg(successCount_));
  failedLabel_->setText(QStringLiteral("Failed: %1").arg(failedCount_));
  totalLabel_->setText(QStringLiteral("Total: %1").arg(successCount_ + failedCount_));
  hintLabel_->setText(crashed ? QStringLiteral("phoenix-proc crashed.") : QStringLiteral("Finished."));
  setLight(false);
}

void MainWindow::onHelp() {
  QMessageBox::information(
      this, QStringLiteral("Help"),
      QStringLiteral("Phoenix FEL/FES Tool, version %1\n\n"
                     "1. Press Key and pick the key file.\n"
                     "2. Press Image and pick the image file.\n"
                     "3. Press Start.\n"
                     "4. Connect devices in FEL or FES mode. The tool finds them and flashes them.\n\n"
                     "On Linux, USB access needs a udev rule or root permission.")
          .arg(QString::fromLatin1(kAppVersion)));
}

void MainWindow::onUpdate() {
  QMessageBox::information(this, QStringLiteral("Update"), QStringLiteral("Updating is not available on Linux."));
}

void MainWindow::onExit() {
  saveSettings();
  close();
}
