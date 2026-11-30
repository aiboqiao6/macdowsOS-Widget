#include <cmath>
#include <QWheelEvent>
#include <QClipboard>
#include <QDesktopServices>
#include <QPicture>
#include <QUrlQuery>
#include "ui/macdialog.h"
#include "ui/macfiledialog.h"
#include "ui/maccolordialog.h"
#include "ui/weathercitydialog.h"
#include <QFileSystemModel>
#include <stdexcept>
#include <QFontDatabase>
#include <QGlyphRun>
#include <QRawFont>
#include <QTextLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <QCalendarWidget>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QDialogButtonBox>
#include "rendering/desktopcapture.h"
#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include "rendering/responsivelayout.h"
#include "rendering/renderdiagnostics.h"
#include "ui/widgetlibrarydialog.h"
#include "ui/firstrunwizard.h"
#include "ui/scaleselector.h"
#include "widgets/musiccard.h"
#include "media/systemmediasession.h"
#include "rendering/cleartypetext.h"
#include "app/appsettings.h"
#include "ui/liquidglassmenu.h"
#include "ui/windowtransitions.h"
#include <QPropertyAnimation>
#include <QAbstractNativeEventFilter>
#include "widgets/desktopwidget.h"
#include "finder/FinderHost.h"
#include "finder/WindowsIntegration.h"
#include "finder/WindowManager.h"
#include "finder/FileLocations.h"
#include "finder/NativeShell.h"
#include "finder/FileFilterModel.h"
#include <QQuickItem>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QJSValue>
#include "widgets/cardink.h"
#include "widgets/widgetgeometry.h"
#include "widgets/cardmetrics.h"
#include "widgets/customwidget.h"
#include "ui/htmlwidgetview.h"
#include "ui/widgeteditordialog.h"
#include "ui/settingsdialog.h"
#include "ui/settingscontrolpaint.h"
#include "ui/settingsbackdrop.h"
#include "ui/textcontrols.h"
#include "app/fontsettings.h"
#include "network/updatechecker.h"
#include "config.h"
#include "shell/desktopbranding.h"
#include "shell/shellpreferences.h"
#include "shell/applicationcatalog.h"
#include "shell/windowmodel.h"
#include "shell/windowmotion.h"
#include "shell/dockminimizeprotocol.h"
#include "shell/desktopinput.h"
#include "desktopnativefixture.h"
#include "desktopcompositionprobe.h"
#include "shell/systemcontrols.h"
#include "shell/dockfolderstack.h"
#include "shell/dockwindow.h"
#include "shell/menubarwindow.h"
#include "shell/searchpanel.h"
#include "shell/controlcenter.h"
#include "shell/controlgallery.h"
#include <QDragEnterEvent>
#include <QDropEvent>
#include "shell/notificationstore.h"
#include "shell/notificationpanel.h"
#include "shell/desktopcontroller.h"
#include "shell/shellsettings.h"
#include "shell/shellicons.h"
#include "shell/windowoverview.h"
#include <QListWidget>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QStackedWidget>

#include <QApplication>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QDir>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDateEdit>
#include <QTimeZone>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QFrame>
#include <QFormLayout>
#include <QGridLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLabel>
#include <QMouseEvent>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QPainter>
#include <QPaintEvent>
#include <QRawFont>
#include <QOpenGLExtraFunctions>
#include <QPushButton>
#include <QPointer>
#include <QProcess>
#include <QScreen>
#include <QWindow>
#include <QSettings>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QSpinBox>
#include <QSignalSpy>
#include <QSharedMemory>
#include <QScopeGuard>
#include <shlobj.h>
#include <QSemaphore>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QMenu>
#include <QtTest>
#include <algorithm>
#include <vector>
#include <atomic>
#include <memory>
#include <thread>
static QString updateTag(int days = 1, const QString& suffix = "110B2")
{
    const QDate local = QDate::fromString(QString::fromLatin1(AppConfig::BuildId).left(8), "yyyyMMdd");
    return local.addDays(days).toString("yyyyMMdd") + suffix;
}
static QWidget* activeTestDialog()
{
    if (auto* modal = QApplication::activeModalWidget()) return modal;
    for (auto* widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && widget->objectName() == QStringLiteral("settingsDialog")) return widget;
    return nullptr;
}


#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
static std::atomic<int> captureFirstChanceExceptions{0};
static quintptr captureModuleStart = 0;
static quintptr captureModuleEnd = 0;
static LONG CALLBACK recordCaptureExceptions(EXCEPTION_POINTERS* exception) {
    if (exception->ExceptionRecord->ExceptionCode == 0xe06d7363) {
        void* frames[32]{};
        const USHORT count = CaptureStackBackTrace(0, 32, frames, nullptr);
        for (USHORT index = 0; index < count; ++index) {
            const quintptr address = reinterpret_cast<quintptr>(frames[index]);
            if (address >= captureModuleStart && address < captureModuleEnd) {
                ++captureFirstChanceExceptions;
                break;
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

class ColorWindow : public QWidget {
public:
    QColor color{210, 35, 25};
    QColor centerStripe;
    int paintedFrames = 0;
    ColorWindow() {
        // 捕获源使用普通窗口；未带 APPWINDOW 的工具窗口不受 WGC 支持。
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    }
    void paintEvent(QPaintEvent*) override {
        ++paintedFrames;
        QPainter painter(this);
        painter.fillRect(rect(), color);
        if (centerStripe.isValid())
            painter.fillRect(QRect(width() / 3, 0, width() / 3, height()), centerStripe);
    }
};

class TestGlass : public LiquidGlassWidget {
public:
    QColor overlay;
    TestGlass() {
        setDesktopLayerEnabled(false);
        setFixedSize(200, 140);
        setWindowFlag(Qt::WindowStaysOnTopHint);
        setNoiseAmount(0);
        setRefractionPower(0);
    }
    bool dragging() const { return windowDragging(); }
    bool excluded() const { return captureExclusionAvailable(); }
    void captureMode(bool active) { setSystemCaptureMode(active); }
    void paintOverlay(QPainter& painter) override {
        if (overlay.isValid())
            painter.fillRect(rect().adjusted(30, 30, -30, -30), overlay);
    }
};

class DisplayCadenceSource : public QOpenGLWidget {
public:
    bool animate = false;
    bool patterned = false;
    int frame = 0;
    std::function<void()> didPaint;
    DisplayCadenceSource() {
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        QSurfaceFormat surface = format();
        surface.setSwapInterval(0);
        setFormat(surface);
        connect(this, &QOpenGLWidget::frameSwapped, this, [this]() {
            if (animate) update();
        });
    }
    void paintGL() override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor::fromHsv((++frame * 23) % 360, 220, 210));
        if (patterned) {
            painter.fillRect(rect(), QColor(220, 30, 25));
            painter.fillRect(QRect(width() / 2, 0, width() / 2, height()), QColor(20, 50, 230));
        }
        if (didPaint) didPaint();
    }
};

class ToggleLiveGlass : public TestGlass {
protected:
    bool wallpaperOnlyWhenIdle() const override { return !liveBackdropEnabled(); }
};

class DesktopDragGlass : public ToggleLiveGlass {
protected:
    bool directBackdropDuringDrag() const override { return true; }
};

class DesktopLayerProbe : public LiquidGlassWidget {
public:
    int layerRequests = 0;
    DesktopLayerProbe() {
        setDesktopCaptureEnabled(false);
        setGlassRenderingEnabled(false);
        setFixedSize(120, 80);
    }
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override {
#ifdef Q_OS_WIN
        if (type == "windows_generic_MSG" && message) {
            auto* native = static_cast<MSG*>(message);
            if (native->message == WM_WINDOWPOSCHANGING) {
                const auto* position = reinterpret_cast<WINDOWPOS*>(native->lParam);
                if (position && !(position->flags & SWP_NOZORDER))
                    ++layerRequests;
            }
        }
#endif
        return LiquidGlassWidget::nativeEvent(type, message, result);
    }
};

class TextQualityGlass : public TestGlass {
public:
    int quality = 0;
    void paintOverlay(QPainter& painter) override {
        painter.scale(.85, .85);
        QFont font(DesktopWidget::pingFangFontFamily(), 52, QFont::Normal);
        DesktopWidget::applyFontSmoothing(font);
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.setRenderHint(QPainter::TextAntialiasing, quality > 0);
        ResponsiveLayout::drawSingleLine(painter, QRectF(12, 12, 530, 94),
            Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("长沙 28.8°"));
        font.setPointSize(19);
        painter.setFont(font);
        ResponsiveLayout::drawSingleLine(painter, QRectF(12, 110, 530, 45),
            Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("11时  14时  17时  32°"));
    }
};

class ImageQualityGlass : public TestGlass {
public:
    std::function<void(QPainter&)> content;
    void paintOverlay(QPainter& painter) override { content(painter); }
};

class ClearTypeGlass : public TestGlass {
public:
    QString sample = QStringLiteral("音乐 Aa 123");
    bool phonetic = false;
    bool complexClip = false;
    void paintOverlay(QPainter& painter) override {
        painter.fillRect(rect(), QColor(32, 32, 32));
        if (complexClip) {
            QPainterPath clip;
            clip.addRoundedRect(QRectF(5, 5, width()-10, height()-10), 8, 8);
            painter.setClipPath(clip);
        }
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(25);
        DesktopWidget::applyFontSmoothing(font);
        painter.setFont(font);
        painter.setPen(Qt::white);
        ResponsiveLayout::drawSingleLine(painter, QRectF(10, 20, 180, 40),
            Qt::AlignCenter, sample, phonetic);
        painter.fillRect(QRectF(50, 95, 80, 12), Qt::red);
    }
};

// 固定内容用于跨版本逐像素比较，避免系统捕获、网络和时钟影响测量。
class PipelineProbe : public QtGlassFlowScene {
public:
    using QtGlassFlowScene::setLiquidGlassSurface;
    bool withText = false;
    void paintOverlay(QPainter& painter) override {
        if (!withText)
            return;
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(22);
        DesktopWidget::applyFontSmoothing(font);
        painter.setFont(font);
        for (int row = 0; row < 8; ++row) {
            painter.setPen(QColor(245 - row * 17, 150 + row * 10, 220, 255 - row * 18));
            painter.setOpacity(1.0 - row * .07);
            ResponsiveLayout::drawSingleLine(painter, QRectF(20, 12 + row * 32, 330, 30),
                Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("清晰音乐 Aa 123 — %1").arg(row));
        }
        painter.setOpacity(1);
        painter.fillRect(QRectF(30, 280, 200, 8), Qt::red);
    }
};

static void mouse(QWidget& widget, QEvent::Type type, QPoint local, QPoint global,
                  Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, QPointF(local), QPointF(global), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

static QColor centerPixel(QOpenGLWidget& widget)
{
    const QImage image = widget.grabFramebuffer();
    return image.isNull() ? QColor() : image.pixelColor(image.rect().center());
}

// 材质规范的颜色响应用于隔离空间折射，零折射测试仍单独检查原始高斯采样。
static QColor expectedGlassColor(const QColor& pixel)
{
    const double luminance = pixel.red()*.2126 + pixel.green()*.7152 + pixel.blue()*.0722;
    return QColor(qBound(0, qRound(pixel.red()*.94 - luminance*.35 + 255*.129), 255),
                  qBound(0, qRound(pixel.green()*.94 - luminance*.35 + 255*.147), 255),
                  qBound(0, qRound(pixel.blue()*.94 - luminance*.35 + 255*.159), 255));
}

class PendingReply : public QNetworkReply {
public:
    explicit PendingReply(QObject* parent) : QNetworkReply(parent) {
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }
    void abort() override {
        setError(OperationCanceledError, QStringLiteral("Cancelled"));
        setFinished(true);
        emit finished();
    }
protected:
    qint64 readData(char*, qint64) override { return -1; }
};

class PendingNetwork : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
    QPointer<QNetworkReply> pending;
protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest&, QIODevice*) override {
        pending = new PendingReply(this);
        return pending;
    }
};

class FakeReply : public QNetworkReply {
public:
    explicit FakeReply(QByteArray payload, QObject* parent) : QNetworkReply(parent), body(std::move(payload)) {
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        setFinished(true);
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return body.size() - offset + QNetworkReply::bytesAvailable(); }
protected:
    qint64 readData(char* data, qint64 maxSize) override {
        const qint64 count = qMin(maxSize, qint64(body.size()) - offset);
        if (count <= 0) return -1;
        memcpy(data, body.constData() + offset, size_t(count));
        offset += count;
        return count;
    }
private:
    QByteArray body;
    qint64 offset = 0;
};

class UpdateTestReply final : public QNetworkReply {
public:
    UpdateTestReply(const QNetworkRequest& request, const QByteArray& data, int status, QObject* parent)
        : QNetworkReply(parent), m_data(data) {
        setRequest(request); setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status != 200) setError(QNetworkReply::ContentAccessDenied, QStringLiteral("测试请求失败"));
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(0, this, [this] { setFinished(true); emit readyRead(); emit finished(); });
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return m_data.size() - m_offset + QNetworkReply::bytesAvailable(); }
protected:
    qint64 readData(char* data, qint64 maximum) override {
        const qint64 count = qMin(maximum, qint64(m_data.size()) - m_offset);
        if (count <= 0) return -1;
        memcpy(data, m_data.constData() + m_offset, size_t(count));
        m_offset += count;
        return count;
    }
private:
    QByteArray m_data;
    qint64 m_offset = 0;
};

class UpdateTestNetwork final : public QNetworkAccessManager {
public:
    QByteArray payload = "[]";
    int status = 200, requests = 0;
    QNetworkRequest lastRequest;
protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
        ++requests; lastRequest = request;
        return new UpdateTestReply(request, payload, status, this);
    }
};

class SettingsUrlReceiver : public QObject {
    Q_OBJECT
  public:
    QList<QUrl> urls;

  public slots:
    void receive(const QUrl &url) { urls.append(url); }
};

class WidgetRegression : public QObject {
    Q_OBJECT
    QTemporaryDir settings;
private slots:

  void settingsRetryLockedFileAndKeepLatestChoice() {
#ifdef Q_OS_WIN
      const QString path = AppSettings::filePath();
      QDir().mkpath(QFileInfo(path).absolutePath());
      QJsonObject seed{{"version", 4},
                       {"widgets",
                        QJsonArray {
                            QJsonObject {
                                {"id", "retained-widget"}
                            }
                        }},
                       {"foreign", "retained-value"},
                       { "settings",
                         QJsonObject {
                             { "appearance",
                               QJsonObject {
                                   { "liveBackdrop",
                                     true }
                               } }
                         } }};
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QVERIFY(file.write(QJsonDocument(seed).toJson()) > 0);
      file.close();
      HANDLE handle =
          CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
      QVERIFY(handle != INVALID_HANDLE_VALUE);
      const auto unlock = qScopeGuard([&] {
          if (handle != INVALID_HANDLE_VALUE)
              CloseHandle(handle);
      });
      QElapsedTimer elapsed;
      elapsed.start();
      AppSettings pending;
      pending.setValue("appearance/liveBackdrop", false);
      QTest::ignoreMessage(QtWarningMsg,
                           QRegularExpression("Cannot commit settings transaction:.*"));
      QVERIFY(!pending.sync());
      QVERIFY2(elapsed.elapsed() < 100, "Saving waited for a locked file on the UI thread");
      QCOMPARE(AppSettings().value("appearance/liveBackdrop").toBool(), false);
      AppSettings newer;
      newer.setValue("appearance/liveBackdrop", true);
      newer.setValue("performance/renderScale", 1.25);
      QVERIFY(!newer.sync());
      AppSettings newest;
      newest.setValue("appearance/liveBackdrop", false);
      QVERIFY(!newest.sync());
      QCOMPARE(AppSettings().value("appearance/liveBackdrop").toBool(), false);
      CloseHandle(handle);
      handle = INVALID_HANDLE_VALUE;
      auto disk = [&] {
          QFile saved(path);
          if (!saved.open(QIODevice::ReadOnly))
              return QJsonObject{};
          return QJsonDocument::fromJson(saved.readAll()).object();
      };
      QTRY_VERIFY_WITH_TIMEOUT(disk().value("settings")
                                       .toObject()
                                       .value("appearance")
                                       .toObject()
                                       .value("liveBackdrop") == QJsonValue(false),
                               1800);
      QCOMPARE(disk()
                   .value("settings")
                   .toObject()
                   .value("performance")
                   .toObject()
                   .value("renderScale")
                   .toDouble(),
               1.25);
      QVERIFY(pending.sync());
      QVERIFY(newer.sync());
      QCOMPARE(
          disk().value("settings").toObject().value("appearance").toObject().value("liveBackdrop"),
          QJsonValue(false));
      QCOMPARE(disk().value("widgets"), seed.value("widgets"));
      QCOMPARE(disk().value("foreign"), seed.value("foreign"));
      DesktopWidget restored(nullptr, DesktopWidget::CardKind::Battery, false,
                             "locked-settings-restored", 0, false);
      QVERIFY(!restored.liveBackdropEnabled());
#endif
  }

  void settingsRetryPreservesMalformedFileUntilRepaired() {
      const QString path = AppSettings::filePath();
      QDir().mkpath(QFileInfo(path).absolutePath());
      const QByteArray malformed("{\"widgets\":[unfinished");
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(malformed), malformed.size());
      file.close();
      QTest::ignoreMessage(QtWarningMsg,
                           QRegularExpression("Settings snapshot is not a JSON object:.*"));
      AppSettings pending;
      pending.setValue("appearance/liveBackdrop", false);
      QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot read settings transaction:.*"));
      QVERIFY(!pending.sync());
      QVERIFY(file.open(QIODevice::ReadOnly));
      QCOMPARE(file.readAll(), malformed);
      file.close();
      const QJsonObject repaired{{"version", 4},
                                 {"widgets", QJsonArray{QJsonObject{{"id", "repaired-widget"}}}},
                                 {"foreign", "repaired-value"}};
      QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QVERIFY(file.write(QJsonDocument(repaired).toJson()) > 0);
      file.close();
      QVERIFY(AppSettings::flushPendingWrites());
      QVERIFY(file.open(QIODevice::ReadOnly));
      const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
      file.close();
      QCOMPARE(saved.value("widgets"), repaired.value("widgets"));
      QCOMPARE(saved.value("foreign"), repaired.value("foreign"));
      QCOMPARE(
          saved.value("settings").toObject().value("appearance").toObject().value("liveBackdrop"),
          QJsonValue(false));
      AppSettings().setValue("appearance/liveBackdrop", true);
      QTest::qWait(80);
      QVERIFY(file.open(QIODevice::ReadOnly));
      const auto final = QJsonDocument::fromJson(file.readAll()).object();
      file.close();
      QCOMPARE(
          final.value("settings").toObject().value("appearance").toObject().value("liveBackdrop"),
          QJsonValue(true));
  }

  void settingsDefaultMigrationDoesNotOverwriteLiveChoices() {
      const QString path = AppSettings::filePath();
      QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("{\"settings\":{\"appearance\":{\"darkMode\":false}}}");
      file.close();
      AppSettings earlierReader;
      AppSettings explicitChoice;
      earlierReader.ensureDefaults();
      explicitChoice.setValue("interaction/lowPowerRefresh", true);
      explicitChoice.setValue("interaction/mouseThrough", true);
      QVERIFY(explicitChoice.sync());
      QVERIFY(earlierReader.sync());
      QVERIFY(AppSettings().value("interaction/lowPowerRefresh").toBool());
      QVERIFY(AppSettings().value("interaction/mouseThrough").toBool());
      AppSettings explicitDefault;
      explicitDefault.setValue("interaction/lowPowerRefresh", false);
      QVERIFY(explicitDefault.sync());
      QVERIFY(!AppSettings().value("interaction/lowPowerRefresh").toBool());
  }

  void desktopAsyncReadersDoNotBlockOwnerDestruction() {
      auto released = std::make_shared<std::atomic_bool>(false);
      auto release = qScopeGuard([&] { released->store(true); });
      auto apps = std::make_unique<ApplicationCatalog>(nullptr, false);
      auto windows = std::make_unique<WindowModel>(nullptr, false);
      const auto finish = [released] {
          while (!released->load())
              QThread::msleep(1);
      };
      auto appsFuture = QtConcurrent::run([finish] {
          finish();
          return QVector<DesktopApplication>{};
      });
      auto windowsFuture = QtConcurrent::run([finish] {
          finish();
          return QVector<DesktopWindow>{};
      });
      apps->m_scan.setFuture(appsFuture);
      windows->m_scan.setFuture(windowsFuture);
      QElapsedTimer elapsed;
      elapsed.start();
      apps.reset();
      windows.reset();
      QVERIFY2(elapsed.elapsed() < 100,
               "Closing joined an independent OS reader on the GUI thread");
      released->store(true);
      appsFuture.waitForFinished();
      windowsFuture.waitForFinished();
  }

  void macButtonRolesUseMacOrderAndThemedPrimaryFill() {
      MacDialog dialog;
      auto *layout = new QVBoxLayout(dialog.body());
      auto *buttons =
          new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Save, dialog.body());
      layout->addWidget(buttons);
      dialog.resize(420, 200);
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      auto *save = buttons->button(QDialogButtonBox::Save);
      auto *cancel = buttons->button(QDialogButtonBox::Cancel);
      QVERIFY(save->mapTo(&dialog, QPoint()).x() > cancel->mapTo(&dialog, QPoint()).x());
      QVERIFY(save->property("primary").toBool());
      const auto pixels = save->grab().toImage();
      const auto fill =
          pixels.pixelColor(pixels.width() / 2, qRound(4 * save->devicePixelRatioF()));
      QVERIFY2(fill.blue() > fill.red() + 40, qPrintable(fill.name()));
      dialog.reject();
  }

  void macCalendarPopupAndMonthMenuUseOwnedAppearance() {
      MacDialog dialog;
      auto *layout = new QVBoxLayout(dialog.body());
      auto *date = new AppText::DateEdit(dialog.body());
      date->setCalendarPopup(true);
      date->setDate(QDate(2026, 11, 26));
      layout->addWidget(date);
      dialog.resize(440, 200);
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      QVERIFY(date->property("macDatePicker").toBool());
      QTest::mouseClick(date, Qt::LeftButton, {}, QPoint(date->width() - 12, date->height() / 2));
      QWidget *popup = QApplication::activePopupWidget();
      QVERIFY(popup && popup->objectName() == "macDatePicker");
      QVERIFY(popup->windowFlags().testFlag(Qt::FramelessWindowHint));
      QCOMPARE(popup->findChildren<QPushButton *>("macCalendarDay").size(), 42);
      QVERIFY(popup->grab().save("artifacts/mac-calendar-popup.png"));
      bool glassMonth = false;
      QTimer::singleShot(0, popup, [&] {
          if (auto *menu = dynamic_cast<LiquidGlassMenu *>(QApplication::activePopupWidget())) {
              glassMonth = true;
              QTest::keyClick(menu, Qt::Key_Escape);
          }
      });
      popup->findChild<QPushButton *>("macCalendarMonth")->click();
      QVERIFY(glassMonth);
      popup->setFocus();
      QTest::keyClick(popup, Qt::Key_Right);
      QTest::keyClick(popup, Qt::Key_Return);
      QCOMPARE(date->date(), QDate(2026, 11, 27));
      dialog.reject();
  }

  void macFilePickerReturnNavigatesAndRejectsReservedNames() {
      QTemporaryDir directory;
      QVERIFY(QDir(directory.path()).mkdir("nested"));
      MacFileDialog dialog(nullptr, QStringLiteral("存储组件"), MacFileDialog::Save,
                           directory.path(), QStringLiteral("组件 (*.json)"));
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      QCOMPARE(dialog.m_model->headerData(0, Qt::Horizontal).toString(), QStringLiteral("名称"));
      dialog.m_name->setText("CON.json");
      dialog.accept();
      QVERIFY(dialog.isVisible());
      QVERIFY(!dialog.m_status->text().isEmpty());
      dialog.m_name->setText("valid.json");
      dialog.m_location->setText(directory.filePath("nested"));
      QTest::keyClick(dialog.m_location, Qt::Key_Return);
      QVERIFY(dialog.isVisible());
      QCOMPARE(QDir(dialog.m_directory).dirName(), QStringLiteral("nested"));
      QCOMPARE(dialog.selectedFile(), QString());
      dialog.m_name->setText("saved");
      QTest::keyClick(dialog.m_name, Qt::Key_Return);
      QCOMPARE(QDir::cleanPath(dialog.selectedFile()),
               QDir::cleanPath(directory.filePath("nested/saved.json")));
  }

  void macWizardQualityPopupUsesSharedGlassAndPreservesPreviewOnlySettings() {
      FirstRunWizard wizard;
      wizard.setLiveBackdropEnabled(false, false);
      QImage background(780, 540, QImage::Format_RGB32);
      background.fill(QColor("#223f5e"));
      wizard.setBackgroundImage(background);
      wizard.show();
      QVERIFY(QTest::qWaitForWindowExposed(&wizard));
      wizard.findChild<QPushButton *>("continueButton")->click();
      QTest::qWait(380);
      wizard.findChild<QPushButton *>("primaryButton")->click();
      QTest::qWait(380);
      auto *combo = wizard.findChild<QComboBox *>();
      QVERIFY(combo && combo->isVisible());
      bool sharedGlass = false;
      QTimer::singleShot(0, &wizard, [&] {
          if (auto *menu = dynamic_cast<LiquidGlassMenu *>(QApplication::activePopupWidget())) {
              sharedGlass = true;
              menu->setActiveAction(menu->actions().last());
              QTest::keyClick(menu, Qt::Key_Return);
          }
      });
      QTest::keyClick(combo, Qt::Key_F4);
      QVERIFY(sharedGlass);
      QCOMPARE(combo->currentData().toDouble(), 1.5);
      QVERIFY(!QFile::exists(AppSettings::filePath()));
      QVERIFY(wizard.grab().save("artifacts/mac-wizard-controls.png"));
      wizard.close();
  }

  void macOwnedDialogsFollowShellThemeAndAccentWhileOpen() {
      auto *prefs = ShellPreferences::instance();
      prefs->setValue("shell/dock/enabled", false);
      prefs->setValue("shell/bar/enabled", false);
      DesktopController controller(nullptr, false);
      MacColorDialog dialog(QColor("#0a84ff"));
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      prefs->setValue("shell/theme", 1);
      QVERIFY(dialog.property("settingsDark").toBool());
      prefs->setValue("shell/accent", 4);
      QVERIFY(dialog.styleSheet().contains(prefs->accent().name()));
      QVERIFY(dialog.grab().save("artifacts/mac-color-panel-dark.png"));
      prefs->setValue("shell/theme", 0);
      QVERIFY(!dialog.property("settingsDark").toBool());
      dialog.reject();
  }

  void macDialogChromeUsesSettingsThemeAndReleasesNativeRegistration() {
      MacDialog dialog;
      dialog.setWindowTitle(QStringLiteral("macOS 窗口"));
      dialog.resize(440, 240);
      auto *layout = new QVBoxLayout(dialog.body());
      auto *input = new AppText::LineEdit(QStringLiteral("保持输入与键盘操作"), dialog.body());
      layout->addWidget(input);
      QVERIFY(dialog.windowFlags().testFlag(Qt::FramelessWindowHint));
      QVERIFY(dialog.testAttribute(Qt::WA_TranslucentBackground));
      QVERIFY(!dialog.findChild<QPushButton *>("macZoom")->isEnabled());
      dialog.setResizable(true);
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      const WId id = dialog.winId();
      QVERIFY(NativeWindows::isGlassWindow(id));
#ifdef Q_OS_WIN
        QVERIFY(!(GetWindowLongPtrW(reinterpret_cast<HWND>(id), GWL_STYLE) & WS_CAPTION));
#endif
        QVERIFY(dialog.findChild<QPushButton*>("macZoom")->isEnabled());
        QCOMPARE(dialog.findChild<QLabel*>("macWindowTitle")->text(), dialog.windowTitle());
        const auto light = dialog.grab().toImage();
        QVERIFY(light.pixelColor(0, 0).alpha() < 20);
        QVERIFY(light.save("artifacts/mac-dialog-light.png"));
        dialog.setDarkAppearance(true);
        const auto dark = dialog.grab().toImage();
        QVERIFY(dark.save("artifacts/mac-dialog-dark.png"));
        QVERIFY(light.pixelColor(light.width() / 2, light.height() - 8).lightness()
              > dark.pixelColor(dark.width() / 2, dark.height() - 8).lightness() + 80);
        dialog.hide();
        QVERIFY(!NativeWindows::isGlassWindow(id));
    }

    void ownedTitleDoubleClickRespectsSettings_data() {
        QTest::addColumn<bool>("settingsWindow");
        QTest::addColumn<int>("behavior");
        QTest::addColumn<int>("mouseButton");
        const char* policies[] = {"zoom", "minimize", "none"};
        for (bool settingsWindow : {false, true})
            for (int behavior : {0, 1, 2})
                for (Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton}) {
                    const QString row = QStringLiteral("%1-%2-%3")
                        .arg(settingsWindow ? "settings" : "mac", policies[behavior],
                             button == Qt::LeftButton ? "left" : button == Qt::RightButton ? "right" : "middle");
                    QTest::newRow(qPrintable(row)) << settingsWindow << behavior << int(button);
                }
    }

    void ownedTitleDoubleClickRespectsSettings() {
        QFETCH(bool, settingsWindow);
        QFETCH(int, behavior);
        QFETCH(int, mouseButton);
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/windows/titleDoubleClick", behavior);
        std::unique_ptr<QDialog> window;
        QWidget* title = nullptr;
        if (settingsWindow) {
            window = std::make_unique<SettingsDialog>(false);
            for (auto* child : window->findChildren<QWidget*>())
                if (child->property("settingsDragRegion").toBool()) { title = child; break; }
        } else {
            auto dialog = std::make_unique<MacDialog>();
            dialog->setResizable(true);
            dialog->resize(400, 280);
            title = dialog->findChild<QWidget*>("macWindowToolbar");
            window = std::move(dialog);
        }
        QVERIFY(title);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        const QRect original = window->geometry();
        const QPointF local(title->width() - 15, title->height()/2);
        const auto button = Qt::MouseButton(mouseButton);
        if (settingsWindow && button == Qt::LeftButton) {
            QMouseEvent press(QEvent::MouseButtonPress, local, title->mapToGlobal(local.toPoint()),
                              button, button, Qt::NoModifier);
            QApplication::sendEvent(title, &press);
        } else title->grabMouse();
        const auto doubleClick = [&] {
            QMouseEvent event(QEvent::MouseButtonDblClick, local, title->mapToGlobal(local.toPoint()),
                              button, button, Qt::NoModifier);
            QApplication::sendEvent(title, &event);
        };
        doubleClick();
        if (button == Qt::LeftButton) {
            QVERIFY(QWidget::mouseGrabber() != title);
            if (behavior == 0) {
                QTRY_VERIFY_WITH_TIMEOUT(window->isMaximized(), 1000);
                prefs->setValue("shell/windows/titleDoubleClick", 2);
                doubleClick();
                QVERIFY(window->isMaximized());
                prefs->setValue("shell/windows/titleDoubleClick", 0);
                doubleClick();
                QTRY_VERIFY_WITH_TIMEOUT(!window->isMaximized(), 1000);
            } else if (behavior == 1) {
                QTRY_VERIFY_WITH_TIMEOUT(window->isMinimized(), 1000);
                window->showNormal();
                QVERIFY(QTest::qWaitForWindowExposed(window.get()));
            } else QCOMPARE(window->windowState(), Qt::WindowStates(Qt::WindowNoState));
        } else {
            // A non-left double click must not resize or minimize the window.
            QCOMPARE(window->windowState(), Qt::WindowStates(Qt::WindowNoState));
            title->releaseMouse();
        }
        QTRY_COMPARE(window->geometry(), original);
        if (settingsWindow) {
            // An outstanding title press must not leave the next motion dragging.
            QMouseEvent motion(QEvent::MouseMove, local + QPointF(30, 30),
                               title->mapToGlobal(local.toPoint()) + QPointF(30, 30),
                               Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(title, &motion);
            QCOMPARE(window->geometry(), original);
        }
    }

    void ownedTitleMinimizePreservesFixedAndModalRestrictions() {
        ShellPreferences::instance()->setValue("shell/windows/titleDoubleClick", 1);
        for (bool modal : {false, true}) {
            MacDialog dialog;
            dialog.setModal(modal);
            dialog.setResizable(modal);
            dialog.resize(400, 280);
            auto* title = dialog.findChild<QWidget*>("macWindowToolbar");
            QVERIFY(title);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            const QRect original = dialog.geometry();
            QTest::mouseDClick(title, Qt::LeftButton, Qt::NoModifier,
                              QPoint(title->width()-15, title->height()/2));
            QCOMPARE(dialog.windowState(), Qt::WindowStates(Qt::WindowNoState));
            QVERIFY(dialog.isVisible());
            QCOMPARE(dialog.geometry(), original);
        }
    }

    void macPromptsKeepCancelDefaultAndDistinctSaveDiscardResults() {
        for (int choice : {0, 1, 2, 3}) {
            MacMessageDialog dialog(nullptr, QStringLiteral("保存修改"),
                QStringLiteral("保留保存、放弃和取消三种操作。"),
                QStringLiteral("保存"), false, QStringLiteral("放弃修改"));
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            auto* cancel = dialog.findChild<QPushButton*>("macMessageCancel");
            QVERIFY(cancel->isDefault());
            QVERIFY(!dialog.actionButton()->autoDefault());
            if (choice == 0) QTest::keyClick(&dialog, Qt::Key_Return);
            if (choice == 1) dialog.actionButton()->click();
            if (choice == 2) dialog.findChild<QPushButton*>("macMessageDiscard")->click();
            if (choice == 3) QTest::keyClick(&dialog, Qt::Key_Escape);
            QCOMPARE(dialog.result(), choice == 3 ? 0 : choice);
            QVERIFY(!dialog.isVisible());
        }
        MacMessageDialog danger(nullptr, QStringLiteral("清倒废纸篓"),
                                QStringLiteral("测试只检查界面，不执行系统操作。"),
                                QStringLiteral("清倒废纸篓"), true, {}, MacMessageDialog::Symbol::Trash);
        danger.show();
        QVERIFY(QTest::qWaitForWindowExposed(&danger));
        QVERIFY(danger.actionButton()->property("destructive").toBool());
        QVERIFY(danger.grab().save("artifacts/mac-confirmation.png"));
        QTest::keyClick(&danger, Qt::Key_Escape);
        QCOMPARE(danger.result(), int(QDialog::Rejected));
    }

    void macAlertReferenceActionGeometry() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        DesktopController controller(nullptr, false);
        prefs->setValue("shell/theme", 1);
        MacMessageDialog dialog(nullptr, QStringLiteral("确定要永久抹掉废纸篓中的项目吗？"),
                                QStringLiteral("此操作无法撤销。"), QStringLiteral("清倒废纸篓"),
                                true, {}, MacMessageDialog::Symbol::Trash);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *glass = dialog.findChild<QtGlassFlowScene *>("macMessageGlass");
        QTRY_VERIFY(glass && glass->frameRevision() > 0);
        auto *scroll = dialog.findChild<QScrollArea *>("macMessageContentScroll");
        auto *heading = dialog.findChild<QLabel *>("macMessageHeading");
        auto *description = dialog.findChild<QLabel *>("macMessageText");
        const auto image = dialog.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(image.save("artifacts/mac-alert-reference-geometry.png"));
        QRect blue;
        for (int y = image.height() * .55; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const auto c = image.pixelColor(x, y);
                if (c.blue() > 200 && c.blue() > c.red() + 60 && c.green() > c.red() + 40 &&
                    c.alpha() > 220)
                    blue |= QRect(x, y, 1, 1);
            }
        }
        qInfo() << "alert_reference_geometry" << "DPR" << dialog.devicePixelRatioF() << "window"
                << dialog.size() << "available" << dialog.screen()->availableGeometry()
                << "viewport" << scroll->viewport()->size() << "content" << scroll->widget()->size()
                << "content_min" << scroll->widget()->minimumSize() << "content_height_for_width"
                << scroll->widget()->layout()->totalHeightForWidth(scroll->viewport()->width())
                << "heading" << heading->geometry() << heading->font() << "description"
                << description->geometry() << "button" << dialog.actionButton()->geometry()
                << "blue" << blue << "scroll_max" << scroll->verticalScrollBar()->maximum()
                << "content_position" << scroll->widget()->pos() << "viewport_origin"
                << scroll->viewport()->mapTo(&dialog, QPoint()) << "heading_origin"
                << heading->mapTo(&dialog, QPoint()) << "horizontal_scroll"
                << scroll->horizontalScrollBar()->maximum()
                << scroll->horizontalScrollBar()->value();
        const auto isPrimaryBlue = [](const QColor& c) {
            return c.blue() > 200 && c.blue() > c.red() + 60 && c.green() > c.red() + 40;
        };
        int squareCorners = 0;
        for (const QPoint& point : {blue.topLeft() + QPoint(2, 2), blue.topRight() + QPoint(-2, 2),
                                   blue.bottomLeft() + QPoint(2, -2), blue.bottomRight() - QPoint(2, 2)})
            squareCorners += isPrimaryBlue(image.pixelColor(point));
        int redOutlinePixels = 0;
        const QRect buttonBounds(QPointF(dialog.actionButton()->mapTo(&dialog, QPoint()))
                                     .toPoint() * dialog.devicePixelRatioF(),
                                 dialog.actionButton()->size() * dialog.devicePixelRatioF());
        for (int y = buttonBounds.top(); y <= buttonBounds.bottom(); ++y)
            for (int x = buttonBounds.left(); x <= buttonBounds.right(); ++x) {
                const auto c = image.pixelColor(x, y);
                redOutlinePixels += c.red() > 170 && c.red() > c.green() + 70 && c.red() > c.blue() + 50;
            }
        qInfo() << "primary_square_corners" << squareCorners << "primary_red_outline_pixels" << redOutlinePixels;
        QCOMPARE(squareCorners, 0);
        QCOMPARE(redOutlinePixels, 0);
        const auto visibleTextBounds = [&](QLabel *label) {
            const qreal scale = dialog.devicePixelRatioF();
            const QRect region = QRectF(QPointF(label->mapTo(&dialog, QPoint())) * scale,
                                        QSizeF(label->size()) * scale).toAlignedRect()
                                     .intersected(image.rect());
            QRect ink;
            for (int y = region.top(); y <= region.bottom(); ++y)
                for (int x = region.left(); x <= region.right(); ++x) {
                    const auto c = image.pixelColor(x, y);
                    const int low = qMin(c.red(), qMin(c.green(), c.blue()));
                    const int high = qMax(c.red(), qMax(c.green(), c.blue()));
                    if (c.alpha() > 220 && low > 140 && high - low < 12)
                        ink |= QRect(x, y, 1, 1);
                }
            return ink;
        };
        for (auto *label : {heading, description}) {
            const QRect ink = visibleTextBounds(label);
            QVERIFY(!ink.isEmpty());
            const qreal centerError = (ink.left() + ink.right() + 1) * .5 - image.width() * .5;
            qInfo() << "alert_visible_text_center" << label->objectName() << ink << centerError;
            QVERIFY2(qAbs(centerError) <= qMax(1.0, dialog.devicePixelRatioF() * 1.25),
                     "Short alert text is visibly offset by punctuation side bearings");
        }
        // The supplied alert title spans 399 physical pixels at DPR 1.25.
        // Centering alone misses cumulative tracking drift across its 16 glyphs.
        const qreal headingLogicalWidth = visibleTextBounds(heading).width() / dialog.devicePixelRatioF();
        qInfo() << "alert_reference_heading_logical_width" << headingLogicalWidth;
        QVERIFY2(qAbs(headingLogicalWidth - 399.0 / 1.25) <= 1.5,
                 "Alert title tracking differs from the reference ink width");
        const auto dominantNeutralInk = [&](QWidget *control) {
            const qreal scale = dialog.devicePixelRatioF();
            const QRect region = QRectF(QPointF(control->mapTo(&dialog, QPoint())) * scale,
                                        QSizeF(control->size()) * scale).toAlignedRect()
                                     .intersected(image.rect());
            QHash<QRgb, int> histogram;
            for (int y = region.top(); y <= region.bottom(); ++y)
                for (int x = region.left(); x <= region.right(); ++x) {
                    const auto c = image.pixelColor(x, y);
                    const int low = qMin(c.red(), qMin(c.green(), c.blue()));
                    const int high = qMax(c.red(), qMax(c.green(), c.blue()));
                    if (c.alpha() > 220 && low > 140 && high - low < 12)
                        ++histogram[c.rgb()];
                }
            int count = 0;
            QRgb ink = 0;
            for (auto i = histogram.cbegin(); i != histogram.cend(); ++i)
                if (i.value() > count) {
                    count = i.value();
                    ink = i.key();
                }
            return count >= qRound(20 * scale * scale) ? QColor::fromRgb(ink) : QColor();
        };
        const QColor headingInk = dominantNeutralInk(heading);
        const QColor descriptionInk = dominantNeutralInk(description);
        auto *cancel = dialog.findChild<QPushButton *>("macMessageCancel");
        QVERIFY(cancel);
        const QColor cancelInk = dominantNeutralInk(cancel);
        const QPointF cancelOrigin = QPointF(cancel->mapTo(&dialog, QPoint())) * dialog.devicePixelRatioF();
        const QColor cancelFill = image.pixelColor(qRound(cancelOrigin.x() + cancel->width() *
                                                           dialog.devicePixelRatioF() * .5),
                                                  qRound(cancelOrigin.y() + 6 * dialog.devicePixelRatioF()));
        qInfo() << "alert_reference_neutrals" << headingInk << descriptionInk << cancelInk << cancelFill;
        QCOMPARE(headingInk, QColor("#dddddd"));
        QCOMPARE(descriptionInk, QColor("#dddddd"));
        QCOMPARE(cancelInk, QColor("#dfdfdf"));
        QCOMPARE(cancelFill, QColor("#303030"));
        QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        QVERIFY(!scroll->verticalScrollBar()->isVisible());
        QVERIFY(!blue.isEmpty());
        // User reference: the opaque primary pill is 220 x 56 physical pixels.
        const qreal referenceHeight = blue.height() * 220.0 / blue.width();
        qInfo() << "primary_pill_height_at_reference_width" << referenceHeight;
        QVERIFY2(qAbs(referenceHeight - 56) <= 1,
                 "Visible primary pill height differs from reference");
        QCOMPARE(image.pixelColor(blue.center().x(), blue.top() + 5), QColor("#007aff"));
    }

    void macAlertsUseReferenceCompositionAndLiveTheme() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        DesktopController controller(nullptr, false);
        MacMessageDialog dialog(nullptr, QStringLiteral("确定要永久抹掉废纸篓中的项目吗？"),
                                QStringLiteral("此操作无法撤销。"), QStringLiteral("清倒废纸篓"),
                                true, {}, MacMessageDialog::Symbol::Trash);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *glass = dialog.findChild<QtGlassFlowScene*>("macMessageGlass");
        QVERIFY(glass);
        QTRY_VERIFY(glass->frameRevision() > 0);
        QCOMPARE(glass->m_liquidGlassSurface, LiquidGlassStyle::Surface::Alert);
        QVERIFY(glass->m_gpuReady);
        QVERIFY(!glass->m_bgImage.isNull());
        QVERIFY(!dialog.findChild<QWidget*>("macWindowToolbar")->isVisible());
        QVERIFY(!dialog.findChild<QPushButton*>("macClose")->isVisible());
        QVERIFY(!dialog.isResizable());
        auto *cancel = dialog.findChild<QPushButton*>("macMessageCancel");
        auto *heading = dialog.findChild<QLabel*>("macMessageHeading");
        auto *description = dialog.findChild<QLabel*>("macMessageText");
        auto *icon = dialog.findChild<QLabel*>("macMessageIcon");
        QVERIFY(cancel->isDefault());
        QVERIFY(!dialog.property("macKeyboardNavigation").toBool());
        QCOMPARE(icon->property("iconResource").toString(), QStringLiteral(":/desktop/trash-full.png"));
        QVERIFY(!icon->pixmap().isNull());
        QCOMPARE(heading->textFormat(), Qt::PlainText);
        QCOMPARE(description->textFormat(), Qt::PlainText);
        QVERIFY(qAbs(cancel->width() - dialog.actionButton()->width()) <= 1);
        QVERIFY(cancel->height() >= 44);
        auto *scroll = dialog.findChild<QScrollArea*>("macMessageContentScroll");
        QVERIFY(scroll);
        QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        QCOMPARE(scroll->focusPolicy(), Qt::NoFocus);
        QVERIFY2(qreal(dialog.width()) / dialog.height() > 1.25, qPrintable(QString::number(dialog.height())));
        QVERIFY(icon->geometry().bottom() < heading->geometry().top());
        QVERIFY(heading->geometry().bottom() < description->geometry().top());
        QVERIFY(description->geometry().bottom() < cancel->geometry().top());
        const WId id = dialog.winId();
        QVERIFY(NativeWindows::isGlassWindow(id));
        prefs->setValue("shell/theme", 1);
        QTRY_VERIFY(glass->darkModeEnabled());
        QCOMPARE(icon->property("iconResource").toString(), QStringLiteral(":/desktop/trash-full-dark.png"));
        const auto dark = dialog.grab().toImage();
        QVERIFY(dark.save("artifacts/mac-confirmation.png"));
        QVERIFY(dark.save("artifacts/mac-alert-dark.png"));
        QVERIFY(dark.pixelColor(0, 0).alpha() < 20);
        const auto blueButton = dialog.actionButton()->grab().toImage();
        const QColor blue = blueButton.pixelColor(blueButton.width()/2, 6);
        QVERIFY2(blue.blue() > blue.red() + 70, qPrintable(blue.name()));
        prefs->setValue("shell/theme", 0);
        QTRY_VERIFY(!glass->darkModeEnabled());
        QCOMPARE(icon->property("iconResource").toString(), QStringLiteral(":/desktop/trash-full.png"));
        const auto light = dialog.grab().toImage();
        QVERIFY(light.save("artifacts/mac-alert-light.png"));
        const QPoint sample(qRound(32 * dialog.devicePixelRatioF()),
                            qRound(150 * dialog.devicePixelRatioF()));
        QVERIFY(light.pixelColor(sample).lightness() > dark.pixelColor(sample).lightness() + 80);
        prefs->setValue("shell/accent", 4);
        QVERIFY(dialog.styleSheet().contains(prefs->accent().name()));
        dialog.activateWindow();
        cancel->setFocus();
        QTRY_VERIFY(cancel->hasFocus());
        QTest::keyClick(cancel, Qt::Key_Tab);
        QVERIFY(dialog.actionButton()->hasFocus());
        QVERIFY(dialog.property("macKeyboardNavigation").toBool());
        const auto focusedPrimary = dialog.actionButton()->grab().toImage();
        const QColor focusEdge = focusedPrimary.pixelColor(focusedPrimary.width() / 2,
                                                           qRound(dialog.devicePixelRatioF()));
        QVERIFY2(qAbs(focusEdge.red() - 181) <= 3 && qAbs(focusEdge.green() - 215) <= 3 &&
                     qAbs(focusEdge.blue() - 255) <= 3,
                 qPrintable(QStringLiteral("Primary action has no visible focus ring: %1")
                                .arg(focusEdge.name())));
        prefs->setValue("material/transparency", .25);
        QCOMPARE(glass->liquidGlassTransparency(), .25f);
        QTest::mouseClick(cancel, Qt::LeftButton);
        QVERIFY(!dialog.property("macKeyboardNavigation").toBool());
        QVERIFY(!NativeWindows::isGlassWindow(id));
        QTest::qWait(60);
        const quint64 hiddenRevision = glass->frameRevision();
        QTest::qWait(150);
        QCOMPARE(glass->frameRevision(), hiddenRevision);
    }

    void macLongAlertsKeepActionsVisibleAndMessagesReachable() {
        MacMessageDialog dialog(nullptr, QStringLiteral("保存较长的更新说明"),
                                QStringLiteral("这里是完整的说明内容，应可滚动查看，按钮始终可用。\n").repeated(90),
                                QStringLiteral("保存修改"), false, QStringLiteral("放弃修改"));
        dialog.setMaximumSize(350, 330);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *cancel = dialog.findChild<QPushButton*>("macMessageCancel");
        auto *discard = dialog.findChild<QPushButton*>("macMessageDiscard");
        QVERIFY(discard);
        dialog.activateWindow();
        cancel->setFocus();
        QTRY_VERIFY(cancel->hasFocus());
        QTest::keyClick(cancel, Qt::Key_Tab);
        QVERIFY(discard->hasFocus());
        const auto focusedDiscard = discard->grab().toImage();
        const QColor discardEdge = focusedDiscard.pixelColor(focusedDiscard.width() / 2,
                                                              qRound(dialog.devicePixelRatioF()));
        const QColor expectedRing = SettingsAppearance::color(&dialog, "accent");
        QVERIFY2(qAbs(discardEdge.red() - expectedRing.red()) <= 3 &&
                     qAbs(discardEdge.green() - expectedRing.green()) <= 3 &&
                     qAbs(discardEdge.blue() - expectedRing.blue()) <= 3,
                 qPrintable(QStringLiteral("Discard action has no visible focus ring: %1")
                                .arg(discardEdge.name())));
        QTest::keyClick(discard, Qt::Key_Backtab);
        QVERIFY(cancel->hasFocus());

        const QRect actionBounds(dialog.actionButton()->mapTo(&dialog, QPoint()), dialog.actionButton()->size());
        QVERIFY2(dialog.rect().contains(actionBounds), "Long alert clipped its confirmation button");
        QVERIFY(dialog.width() <= 350 && dialog.height() <= 330);
        auto *scroll = dialog.findChild<QScrollArea*>("macMessageContentScroll");
        QVERIFY2(scroll, "Long alert content must remain reachable by scrolling");
        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
        auto *description = dialog.findChild<QLabel*>("macMessageText");
        QCOMPARE(description->contentsMargins(), QMargins());
        dialog.setProperty("macKeyboardNavigation", false);
        scroll->setFocus();
        QTest::keyClick(scroll, Qt::Key_Backtab);
        QVERIFY(dialog.actionButton()->hasFocus());
        QVERIFY(dialog.property("macKeyboardNavigation").toBool());
        scroll->setFocus();
        QTest::keyClick(scroll, Qt::Key_End);
        QCOMPARE(scroll->verticalScrollBar()->value(), scroll->verticalScrollBar()->maximum());
        QTest::keyClick(scroll, Qt::Key_Home);
        QCOMPARE(scroll->verticalScrollBar()->value(), 0);
        QTest::keyClick(scroll, Qt::Key_PageDown);
        QVERIFY(scroll->verticalScrollBar()->value() > 0);
        QTest::keyClick(scroll, Qt::Key_End);
        const QPoint lastLine = description->mapTo(scroll->viewport(), QPoint(description->width()/2, description->height()-1));
        QVERIFY(lastLine.y() >= 0 && lastLine.y() < scroll->viewport()->height());
        QVERIFY(dialog.grab().save("artifacts/mac-alert-long.png"));
        const auto checkButtons = [&] {
            for (const char *name : {"macMessageCancel", "macMessageDiscard", "macMessageAccept"}) {
                auto *button = dialog.findChild<QPushButton*>(name);
                if (!button || !dialog.rect().contains(QRect(button->mapTo(&dialog, QPoint()), button->size())))
                    return false;
            }
            return true;
        };
        QVERIFY(checkButtons());
        auto *actions = dialog.findChild<QBoxLayout*>("macMessageActions");
        QVERIFY(actions);
        QCOMPARE(actions->direction(), QBoxLayout::TopToBottom);
        dialog.setMaximumSize(700, 600);
        dialog.resize(560, 450);
        QTRY_COMPARE(actions->direction(), QBoxLayout::LeftToRight);
        QTRY_VERIFY(checkButtons());
        QCOMPARE(cancel->y(), dialog.actionButton()->y());
        dialog.resize(320, 350);
        QTRY_COMPARE(actions->direction(), QBoxLayout::TopToBottom);
        QTRY_VERIFY(checkButtons());
        QFont larger = dialog.font();
        larger.setPointSizeF(larger.pointSizeF() + 3);
        dialog.setFont(larger);
        QTRY_VERIFY(checkButtons());
        QTest::mouseClick(cancel, Qt::LeftButton);
        QCOMPARE(dialog.result(), int(QDialog::Rejected));
    }

    void macAlertGlassUsesRealBackdropAndSharedOpticalParameters() {
        PipelineProbe glass;
        glass.setAttribute(Qt::WA_DontShowOnScreen);
        glass.setLiquidGlassSurface(LiquidGlassStyle::Surface::Alert);
        glass.setLightSurface(true);
        glass.setDarkModeEnabled(true);
        glass.setNoiseAmount(0);
        glass.resize(416, 322);
        glass.addGlassObject(QPointF(.5, .5), QSizeF(415, 321));
        glass.setGlassObjectCornerRadius(0, 44);
        glass.show();
        QImage black(416, 322, QImage::Format_RGB32); black.fill(Qt::black);
        QImage stripes(416, 322, QImage::Format_RGB32);
        for (int y=0; y<stripes.height(); ++y)
            for (int x=0; x<stripes.width(); ++x)
                stripes.setPixelColor(x, y, (x/12)%2 ? QColor(240, 80, 40) : QColor(40, 100, 220));
        glass.setLiquidGlassTransparency(0);
        glass.setBackgroundImage(black);
        const auto opaqueBlack = glass.grabFramebuffer();
        QVERIFY(!opaqueBlack.isNull());
        glass.setBackgroundImage(stripes);
        const auto opaqueStripes = glass.grabFramebuffer();
        QCOMPARE(opaqueBlack, opaqueStripes);
        glass.setLiquidGlassTransparency(1);
        const auto transmitted = glass.grabFramebuffer();
        QVERIFY(transmitted != opaqueStripes);
        glass.setRefractionPower(0);
        const auto flat = glass.grabFramebuffer();
        QVERIFY(flat != transmitted);
        glass.setDarkModeEnabled(false);
        const auto light = glass.grabFramebuffer();
        QVERIFY(light.pixelColor(light.width()/2, light.height()/2).lightness()
                > flat.pixelColor(flat.width()/2, flat.height()/2).lightness() + 100);
        QVERIFY(transmitted.pixelColor(0,0).alpha() < 20);
    }

    void macAlertBackdropIncludesOwnedWindowsWithoutSelfFeedback() {
        MacDialog owner;
        owner.body()->setStyleSheet("background:#bd5b1c;border:0;");
        owner.resize(650, 500);
        owner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&owner));
        MacMessageDialog dialog(&owner, QStringLiteral("下层内容测试"),
                                QStringLiteral("不执行任何系统操作。"));
        dialog.move(owner.mapToGlobal(QPoint(70, 90)));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        const QRect area(dialog.mapToGlobal(QPoint()), dialog.size());
        QImage base(area.size(), QImage::Format_ARGB32_Premultiplied); base.fill(Qt::black);
        QImage first = base.copy();
        LiquidGlassWidget::compositeDesktopGlass(first, area, dialog.winId());
        const QColor expected("#bd5b1c");
        QCOMPARE(first.pixelColor(first.width()/2, first.height()/2), expected);
        QImage second = base.copy();
        LiquidGlassWidget::compositeDesktopGlass(second, area, dialog.winId());
        QCOMPARE(first, second);
        dialog.reject();
        owner.reject();
    }

    void desktopPopupThemeRetriesKeepLatestChoice_data() {
        QTest::addColumn<int>("initialTheme");
        QTest::addColumn<bool>("returnToOriginal");
        QTest::newRow("light-to-dark") << 0 << false;
        QTest::newRow("dark-to-light") << 1 << false;
        QTest::newRow("light-return") << 0 << true;
        QTest::newRow("dark-return") << 1 << true;
    }

    void desktopPopupThemeRetriesKeepLatestChoice() {
#ifdef Q_OS_WIN
        QFETCH(int, initialTheme);
        QFETCH(bool, returnToOriginal);
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/dock/enabled", false));
        QVERIFY(prefs->setValue("shell/bar/enabled", false));
        DesktopController controller(nullptr, false);
        MacMessageDialog dialog(nullptr, QStringLiteral("主题保存重试"),
                                QStringLiteral("只锁定回归测试配置文件。"), QStringLiteral("完成"));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *scene = dialog.findChild<QtGlassFlowScene*>("macMessageGlass");
        QVERIFY(scene);
        QVERIFY(prefs->setValue("shell/theme", initialTheme));
        QTRY_COMPARE(scene->darkModeEnabled(), initialTheme == 1);
        const QString config = AppSettings::filePath();
        HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(config.utf16()), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        const auto unlock = qScopeGuard([&] { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); });
        QSignalSpy failed(prefs, &ShellPreferences::saveFailed);
        QSignalSpy changed(prefs, &ShellPreferences::changed);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot commit settings transaction:.*"));
        QElapsedTimer submission;
        submission.start();
        QVERIFY(!prefs->setValue("shell/theme", 1 - initialTheme));
        QVERIFY(submission.elapsed() < 100);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(prefs->value("shell/theme").toInt(), initialTheme);
        const int expectedTheme = returnToOriginal ? initialTheme : 1 - initialTheme;
        if (returnToOriginal) prefs->setValue("shell/theme", initialTheme);
        qInfo() << "popup_theme_retry" << initialTheme << "return_original" << returnToOriginal
                << "pending_theme" << AppSettings().value("shell/theme").toInt();
        QCOMPARE(AppSettings().value("shell/theme").toInt(), expectedTheme);
        CloseHandle(handle);
        handle = INVALID_HANDLE_VALUE;
        const auto savedTheme = [&] {
            QFile file(config);
            if (!file.open(QIODevice::ReadOnly)) return -1;
            return QJsonDocument::fromJson(file.readAll()).object().value("settings")
                .toObject().value("shell").toObject().value("theme").toInt(-1);
        };
        if (returnToOriginal) QVERIFY(AppSettings::flushPendingWrites());
        QTRY_COMPARE_WITH_TIMEOUT(savedTheme(), expectedTheme, 1800);
        QTRY_COMPARE_WITH_TIMEOUT(prefs->value("shell/theme").toInt(), expectedTheme, 1800);
        QTRY_COMPARE_WITH_TIMEOUT(scene->darkModeEnabled(), expectedTheme == 1, 1800);
        QTest::qWait(180);
        QCOMPARE(savedTheme(), expectedTheme);
        QCOMPARE(prefs->value("shell/theme").toInt(), expectedTheme);
        QCOMPARE(scene->darkModeEnabled(), expectedTheme == 1);
        int themeSignals = 0;
        for (const auto &row : changed) if (row[0].toString() == "shell/theme") ++themeSignals;
        QCOMPARE(themeSignals, returnToOriginal ? 0 : 1);
#endif
    }

    void desktopPopupBackdropSamplingBaseline_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("notifications");
        QTest::newRow("menu-polling") << QStringLiteral("menu") << false;
        QTest::newRow("menu-notifications") << QStringLiteral("menu") << true;
        QTest::newRow("alert-polling") << QStringLiteral("alert") << false;
        QTest::newRow("alert-notifications") << QStringLiteral("alert") << true;
    }

    void desktopPopupBackdropSamplingBaseline() {
        QFETCH(QString, kind);
        QFETCH(bool, notifications);
        const auto savedBackdrop = qgetenv("WIDGET_MENU_REFERENCE_BACKDROP");
        qunsetenv("WIDGET_MENU_REFERENCE_BACKDROP");
        auto restoreBackdrop = qScopeGuard([savedBackdrop] {
            if (savedBackdrop.isNull()) qunsetenv("WIDGET_MENU_REFERENCE_BACKDROP");
            else qputenv("WIDGET_MENU_REFERENCE_BACKDROP", savedBackdrop);
        });
        const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
        ColorWindow background;
        background.color = QColor(206, 35, 27);
        background.setGeometry(QRect(available.center() - QPoint(340, 250), QSize(680, 500)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        std::unique_ptr<LiquidGlassMenu> menu;
        std::unique_ptr<MacMessageDialog> alert;
        QWidget *popup = nullptr;
        QtGlassFlowScene *scene = nullptr;
        QObject *receiver = nullptr;
        int submitted = 0;
        QObject observer;
        DesktopCapture::observeRequestsForTest(&observer, [&](QObject *context) {
            if (context == receiver) ++submitted;
        });
        auto removeObserver = qScopeGuard([] { DesktopCapture::observeRequestsForTest(nullptr, {}); });
        if (kind == "menu") {
            menu = std::make_unique<LiquidGlassMenu>(QFont());
            menu->addAction(QStringLiteral("受控操作"));
            menu->addAction(QStringLiteral("第二项"));
            menu->setProperty("forcePopupPollingForTest", !notifications);
            receiver = menu.get();
            popup = menu.get();
            menu->popup(background.pos() + QPoint(65, 75));
            scene = menu->findChild<QtGlassFlowScene*>();
        } else {
            alert = std::make_unique<MacMessageDialog>(nullptr, QStringLiteral("实时玻璃背景"),
                QStringLiteral("受控窗口，无外部操作。"), QStringLiteral("完成"));
            alert->setWindowFlag(Qt::WindowStaysOnTopHint);
            alert->adjustSize();
            alert->move(background.pos() + QPoint(45, 65));
            popup = alert.get();
            scene = alert->findChild<QtGlassFlowScene*>("macMessageGlass");
            scene->setProperty("forcePopupPollingForTest", !notifications);
            receiver = scene;
            alert->show();
        }
        QVERIFY(scene);
        QVERIFY(QTest::qWaitForWindowExposed(popup));
        const auto redCaptured = [&] {
            if (scene->m_bgImage.isNull()) return false;
            const auto c = scene->m_bgImage.pixelColor(scene->m_bgImage.width()/2,
                                                      scene->m_bgImage.height()/2);
            return c.red() > c.green() + 80 && c.red() > c.blue() + 80;
        };
        QTRY_VERIFY_WITH_TIMEOUT(redCaptured(), 5000);
        QTest::qWait(700);
        const auto cpuTime = []() -> double {
#ifdef Q_OS_WIN
            FILETIME created{}, exited{}, kernel{}, user{};
            if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
            const auto ticks = [](FILETIME value) {
                return (quint64(value.dwHighDateTime) << 32) | value.dwLowDateTime;
            };
            return (ticks(kernel) + ticks(user)) / 10000.0;
#else
            return 0;
#endif
        };
        int before = submitted;
        double cpuBefore = cpuTime();
        QElapsedTimer elapsed;
        elapsed.start();
        QTest::qWait(600);
        const double staticSeconds = elapsed.nsecsElapsed()/1e9;
        const double staticRequests = (submitted - before)/staticSeconds;
        const double staticCpu = (cpuTime() - cpuBefore)/staticSeconds;
        const bool profile = qEnvironmentVariableIsSet("WIDGET_PROFILE_POPUP");
        QJsonArray captureStages, renderStages;
        bool measuring = false;
        if (profile) {
            DesktopCapture::observeTimingsForTest(&observer,
                [&](QObject *context, const DesktopCapture::TimingForTest &t) {
                    if (context != receiver || !measuring) return;
                    captureStages.append(QJsonObject{{"prepareMs", t.prepareNs/1e6},
                        {"queueMs", t.queueNs/1e6}, {"workerMs", t.workerNs/1e6},
                        {"workerCpuMs", t.workerCpuNs/1e6}, {"snapshotMs", t.snapshotNs/1e6},
                        {"reconstructionMs", t.reconstructionNs/1e6}, {"scaleMs", t.scaleNs/1e6},
                        {"readbackMs", t.readbackNs/1e6}, {"deliveryMs", t.deliveryNs/1e6},
                        {"validationMs", t.validationNs/1e6}, {"readbacks", t.readbacks},
                        {"sourceBitmapCreates", t.sourceBitmapCreates},
                        {"targetBitmapCreates", t.targetBitmapCreates}, {"bitmapReuses", t.bitmapReuses}});
                });
            scene->m_measureFrameStages = true;
            connect(scene, &QtGlassFlowScene::frameRendered, &observer, [&] {
                if (!measuring) return;
                QJsonArray stages;
                qint64 previous = 0;
                for (qint64 end : scene->m_lastFrameStagesNs) {
                    stages.append((end-previous)/1e6);
                    previous = end;
                }
                renderStages.append(stages);
            });
        }
        auto removeTimingObserver = qScopeGuard([] {
            DesktopCapture::observeTimingsForTest(nullptr, {});
        });
        int sourceFrames = 0, changed = 0;
        QTimer source;
        source.setTimerType(Qt::PreciseTimer);
        source.setInterval(16);
        connect(&source, &QTimer::timeout, &background, [&] {
            ++sourceFrames;
            background.color = QColor::fromHsv((sourceFrames * 29) % 360, 205, 215);
            background.repaint();
        });
        qint64 key = scene->m_bgImage.cacheKey();
        before = submitted;
        cpuBefore = cpuTime();
        elapsed.restart();
        measuring = true;
        source.start();
        while (elapsed.elapsed() < 2000) {
            QTest::qWait(4);
            const qint64 current = scene->m_bgImage.cacheKey();
            if (current != key) { ++changed; key = current; }
        }
        source.stop();
        measuring = false;
        if (profile) {
            QFile profileFile("artifacts/popup-profile-" + kind
                + (notifications ? "-notifications" : "-polling") + ".json");
            QVERIFY(profileFile.open(QIODevice::WriteOnly));
            profileFile.write(QJsonDocument(QJsonObject{{"captureStages", captureStages},
                {"renderStages", renderStages}, {"synchronizedGpu", false},
                {"renderStageNames", QJsonArray{"uploadAndSetup", "blur", "glass", "overlay", "finish"}}}).toJson());
        }
        const double dynamicSeconds = elapsed.nsecsElapsed()/1e9;
        const double dynamicRequests = (submitted-before)/dynamicSeconds;
        const double dynamicFps = changed/dynamicSeconds;
        const double dynamicCpu = (cpuTime()-cpuBefore)/dynamicSeconds;
        qInfo() << "popup_backdrop_sampling" << kind << "notifications" << notifications
                << "static_requests_per_second" << staticRequests
                << "static_cpu_ms_per_second" << staticCpu << "dynamic_requests_per_second" << dynamicRequests
                << "changed_backdrops_per_second" << dynamicFps << "dynamic_cpu_ms_per_second" << dynamicCpu
                << "source_frames" << sourceFrames;
        QVERIFY(changed >= 10); // Liveness only; the benchmark never certifies display cadence.
        QJsonArray latencySamples;
        QVector<double> sortedLatencies;
        for (const QColor color : {QColor(211, 32, 24), QColor(24, 201, 48), QColor(32, 49, 209),
                                   QColor(198, 173, 25), QColor(180, 30, 192), QColor(29, 181, 195)}) {
            QTest::qWait(250); // Let both implementations return to their idle polling state.
            QElapsedTimer response;
            response.start();
            background.color = color;
            background.repaint();
            const auto delivered = [&] {
                if (scene->m_bgImage.isNull()) return false;
                const QColor observed = scene->m_bgImage.pixelColor(scene->m_bgImage.rect().center());
                return qAbs(observed.red() - color.red()) + qAbs(observed.green() - color.green())
                       + qAbs(observed.blue() - color.blue()) <= 20;
            };
            while (!delivered() && response.elapsed() < 1000) QTest::qWait(4);
            QVERIFY2(delivered(), "The repainted source was not delivered to the raw popup background.");
            const double latency = response.nsecsElapsed()/1e6;
            latencySamples.append(latency);
            sortedLatencies.append(latency);
        }
        std::sort(sortedLatencies.begin(), sortedLatencies.end());
        const double latencyMedian = (sortedLatencies[2] + sortedLatencies[3])/2;
        const double latencyMax = sortedLatencies.last();
        qInfo() << "popup_raw_background_delivery" << kind << "notifications" << notifications
                << "median_ms" << latencyMedian << "max_ms" << latencyMax << latencySamples;
        popup->hide();
        QTest::qWait(60);
        before = submitted;
        background.color = QColor(25, 190, 60);
        background.repaint();
        QTest::qWait(180);
        QCOMPARE(submitted, before);
        const QJsonObject result{{"kind", kind}, {"notifications", notifications}, {"staticRequestsPerSecond", staticRequests},
            {"staticCpuMsPerSecond", staticCpu}, {"dynamicRequestsPerSecond", dynamicRequests},
            {"changedBackdropsPerSecond", dynamicFps}, {"dynamicCpuMsPerSecond", dynamicCpu},
            {"sourceFrames", sourceFrames}, {"hiddenAdditionalRequests", submitted-before},
            {"latencySamplesMs", latencySamples}, {"latencyMedianMs", latencyMedian}, {"latencyMaxMs", latencyMax},
            {"latencyScope", "source repaint to raw background delivery"},
            {"presentationCadenceProven", false}};
        QFile file("artifacts/popup-backdrop-sampling-" + kind
                   + (notifications ? "-notifications" : "-polling") + ".json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(result).toJson());
    }

    void desktopPopupKeepsOwnedGlassBackdropCurrent_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("menu") << QStringLiteral("menu");
        QTest::newRow("alert") << QStringLiteral("alert");
    }

    void desktopPopupKeepsOwnedGlassBackdropCurrent() {
        QFETCH(QString, kind);
        const auto savedBackdrop = qgetenv("WIDGET_MENU_REFERENCE_BACKDROP");
        qunsetenv("WIDGET_MENU_REFERENCE_BACKDROP");
        auto restoreBackdrop = qScopeGuard([savedBackdrop] {
            if (savedBackdrop.isNull()) qunsetenv("WIDGET_MENU_REFERENCE_BACKDROP");
            else qputenv("WIDGET_MENU_REFERENCE_BACKDROP", savedBackdrop);
        });
        ColorWindow background;
        background.color = QColor(80, 80, 80);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                    - QPoint(340, 250), QSize(680, 500)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass lower;
        lower.setDesktopCaptureEnabled(false);
        lower.setAnimationEnabled(false);
        lower.setFixedSize(660, 480);
        lower.move(background.pos() + QPoint(10, 10));
        QImage neutral(660, 480, QImage::Format_RGB32);
        neutral.fill(QColor(80, 80, 80));
        lower.setBackgroundImage(neutral);
        lower.overlay = QColor(211, 32, 24);
        lower.show();
        lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        QVERIFY(NativeWindows::isGlassWindow(lower.winId()));
        QTRY_VERIFY(lower.frameRevision() > 0);
        std::unique_ptr<LiquidGlassMenu> menu;
        std::unique_ptr<MacMessageDialog> alert;
        QWidget *popup = nullptr;
        QtGlassFlowScene *scene = nullptr;
        if (kind == "menu") {
            menu = std::make_unique<LiquidGlassMenu>(QFont());
            menu->addAction(QStringLiteral("下层玻璃实时内容"));
            menu->addAction(QStringLiteral("第二项"));
            popup = menu.get();
            menu->popup(background.pos() + QPoint(65, 75));
            scene = menu->findChild<QtGlassFlowScene*>();
        } else {
            alert = std::make_unique<MacMessageDialog>(nullptr, QStringLiteral("下层玻璃内容"),
                QStringLiteral("只改变下层项目窗口的内容。"), QStringLiteral("完成"));
            alert->setWindowFlag(Qt::WindowStaysOnTopHint);
            alert->adjustSize();
            alert->move(background.pos() + QPoint(45, 65));
            popup = alert.get();
            scene = alert->findChild<QtGlassFlowScene*>("macMessageGlass");
            alert->show();
        }
        QVERIFY(scene);
        QVERIFY(QTest::qWaitForWindowExposed(popup));
        const auto delivered = [&](const QColor &color) {
            if (scene->m_bgImage.isNull()) return false;
            const QColor observed = scene->m_bgImage.pixelColor(scene->m_bgImage.rect().center());
            return qAbs(observed.red() - color.red()) + qAbs(observed.green() - color.green())
                   + qAbs(observed.blue() - color.blue()) <= 20;
        };
        QTRY_VERIFY_WITH_TIMEOUT(delivered(lower.overlay), 3000);
        QJsonArray samples;
        for (const QColor color : {QColor(24, 201, 48), QColor(32, 49, 209), QColor(198, 173, 25)}) {
            QTest::qWait(250);
            const quint64 revision = lower.frameRevision();
            QElapsedTimer response;
            response.start();
            lower.overlay = color;
            lower.update();
            while (!delivered(color) && response.elapsed() < 500) QTest::qWait(4);
            const double latency = response.nsecsElapsed()/1e6;
            qInfo() << "popup_owned_glass_delivery" << kind << "ms" << latency
                    << "lower_frames" << lower.frameRevision() - revision;
            QVERIFY(lower.frameRevision() > revision);
            QVERIFY2(delivered(color), "Changing an excluded project glass window did not refresh the popup backdrop.");
            samples.append(latency);
        }
        popup->hide();
        const QJsonObject result{{"kind", kind}, {"latencySamplesMs", samples},
            {"latencyScope", "owned glass update to raw popup background delivery"},
            {"presentationCadenceProven", false}};
        QFile file("artifacts/popup-owned-glass-" + kind + ".json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(result).toJson());
    }

    void macAlertMinimizedKeepsBackdropRequestsStoppedAcrossChanges() {
        ColorWindow background;
        background.color = QColor(205, 35, 27);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                    - QPoint(340, 250), QSize(680, 500)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        MacMessageDialog dialog(nullptr, QStringLiteral("最小化采样验证"),
                                QStringLiteral("仅改变项目测试窗口。"), QStringLiteral("完成"));
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.adjustSize();
        dialog.move(background.pos() + QPoint(45, 65));
        auto *scene = dialog.findChild<QtGlassFlowScene*>("macMessageGlass");
        QVERIFY(scene);
        int submitted = 0;
        QObject observer;
        DesktopCapture::observeRequestsForTest(&observer, [&](QObject *context) {
            if (context == scene) ++submitted;
        });
        auto removeObserver = qScopeGuard([] { DesktopCapture::observeRequestsForTest(nullptr, {}); });
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QTRY_VERIFY(submitted >= 2);
        dialog.showMinimized();
        QTRY_VERIFY(dialog.isMinimized());
        QTest::qWait(60);
        const int before = submitted;
        QTest::qWait(180);
        QCOMPARE(submitted, before);
        ShellPreferences::instance()->setValue("performance/renderScale", .85);
        QTest::qWait(180);
        qInfo() << "alert_minimized_requests_after_settings_change" << submitted-before;
        QCOMPARE(submitted, before);
        background.color = QColor(25, 50, 210);
        background.repaint();
        dialog.showNormal();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QTRY_VERIFY(submitted > before);
        QTRY_VERIFY(!scene->m_bgImage.isNull() &&
            scene->m_bgImage.pixelColor(scene->m_bgImage.width()/2, scene->m_bgImage.height()/2).blue() > 160);
        dialog.hide();
        QTest::qWait(60);
        const int hidden = submitted;
        QTest::qWait(150);
        QCOMPARE(submitted, hidden);
    }

    void macAlertsFadeReverseWithoutBlockingResultsOrLeakingCapture() {
        qApp->setProperty("windowMotionDisabled", false);
        auto restore = qScopeGuard([] { qApp->setProperty("windowMotionDisabled", true); });
        const auto ghosts = [] {
            QList<QWidget*> result;
            for (auto *w : QApplication::topLevelWidgets())
                if (w->objectName() == "windowClosingFrame") result.append(w);
            return result;
        };
        MacMessageDialog dialog(nullptr, QStringLiteral("保留修改？"),
                                QStringLiteral("只检查过渡，不执行系统操作。"),
                                QStringLiteral("保存"), false, QStringLiteral("放弃修改"));
        dialog.show();
        QVERIFY(dialog.windowOpacity() < .1);
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QTRY_VERIFY(dialog.windowOpacity() > .99);
        const WId id = dialog.winId();
        dialog.hide();
        QVERIFY(!dialog.isVisible());
        QVERIFY(!NativeWindows::isGlassWindow(id));
        QCOMPARE(ghosts().size(), 1);
        QVERIFY(ghosts().first()->testAttribute(Qt::WA_TransparentForMouseEvents));
        dialog.show();
        QTRY_VERIFY(ghosts().isEmpty());
        QTRY_VERIFY(dialog.windowOpacity() > .99);
        QVERIFY(NativeWindows::isGlassWindow(dialog.winId()));
        dialog.actionButton()->click();
        QCOMPARE(dialog.result(), int(MacMessageDialog::Accept));
        QVERIFY(!dialog.isVisible());
        QTRY_VERIFY(ghosts().isEmpty());
        QVERIFY(!NativeWindows::isGlassWindow(dialog.winId()));
    }

    void macFilePickerUsesAsyncModelAndPreservesNavigationAndFilters() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        for (const QString& name : {"one.json", "two.html", "ignore.txt"}) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly)); file.write("{}"); file.close();
        }
        QVERIFY(QDir(directory.path()).mkdir("nested"));
        MacFileDialog dialog(nullptr, QStringLiteral("导入组件"), MacFileDialog::Open,
                             directory.path(), QStringLiteral("组件 (*.json *.html)"));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QVERIFY(dialog.windowFlags().testFlag(Qt::FramelessWindowHint));
        QTRY_VERIFY(dialog.m_model->rowCount(dialog.m_files->rootIndex()) >= 3);
        QStringList rows;
        for (int i = 0; i < dialog.m_model->rowCount(dialog.m_files->rootIndex()); ++i)
            rows << dialog.m_model->fileName(dialog.m_model->index(i, 0, dialog.m_files->rootIndex()));
        QVERIFY(rows.contains("one.json")); QVERIFY(rows.contains("two.html"));
        QVERIFY(rows.contains("nested")); QVERIFY(!rows.contains("ignore.txt"));
        dialog.m_name->setText("missing.json"); dialog.accept();
        QVERIFY(dialog.isVisible());
        QVERIFY(!dialog.m_status->text().isEmpty());
        dialog.m_name->setText("nested"); dialog.accept();
        QCOMPARE(QDir(dialog.m_directory).dirName(), QStringLiteral("nested"));
        dialog.m_back->click();
        QCOMPARE(QDir::cleanPath(dialog.m_directory), QDir::cleanPath(directory.path()));
        QVERIFY(dialog.m_forward->isEnabled());
        dialog.m_forward->click();
        QCOMPARE(QDir(dialog.m_directory).dirName(), QStringLiteral("nested"));
        dialog.m_back->click();
        QVERIFY(dialog.grab().save("artifacts/mac-file-open.png"));
        dialog.m_name->setText("one.json"); dialog.accept();
        QCOMPARE(QDir::cleanPath(dialog.selectedFile()), QDir::cleanPath(directory.filePath("one.json")));
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
    }

    void macSavePickerAddsExtensionAndRequiresExplicitOverwrite() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString existing = directory.filePath("existing.json");
        QFile file(existing); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("original"); file.close();
        MacFileDialog fresh(nullptr, QStringLiteral("导出组件"), MacFileDialog::Save,
                            directory.filePath("new"), QStringLiteral("组件 (*.json)"));
        fresh.show(); fresh.accept();
        QCOMPARE(fresh.selectedFile(), QDir::fromNativeSeparators(directory.filePath("new.json")));
        QVERIFY(!QFileInfo::exists(fresh.selectedFile()));
        MacFileDialog dialog(nullptr, QStringLiteral("导出组件"), MacFileDialog::Save,
                             existing, QStringLiteral("组件 (*.json)"));
        dialog.show();
        bool sawPrompt = false;
        QTimer::singleShot(0, &dialog, [&] {
            if (auto* prompt = dynamic_cast<MacMessageDialog*>(QApplication::activeModalWidget())) {
                sawPrompt = true; QTest::keyClick(prompt, Qt::Key_Escape);
            }
        });
        dialog.accept();
        QVERIFY(sawPrompt); QVERIFY(dialog.selectedFile().isEmpty()); QVERIFY(dialog.isVisible());
        QVERIFY(dialog.grab().save("artifacts/mac-file-save.png"));
        QTimer::singleShot(0, &dialog, [&] {
            if (auto* prompt = dynamic_cast<MacMessageDialog*>(QApplication::activeModalWidget()))
                prompt->actionButton()->click();
        });
        dialog.accept();
        QCOMPARE(QDir::cleanPath(dialog.selectedFile()), QDir::cleanPath(existing));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("original"));
    }

    void macFilePickerCreatesFolderInChosenLocation() {
        QTemporaryDir directory;
        MacFileDialog dialog(nullptr, QStringLiteral("导出组件"), MacFileDialog::Save,
                             directory.path(), QStringLiteral("组件 (*.json)"));
        dialog.show();
        bool sawPrompt = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto* prompt = dynamic_cast<MacDialog*>(QApplication::activeModalWidget());
            if (!prompt) return;
            auto* name = prompt->findChild<QLineEdit*>("macFolderName");
            if (!name) { prompt->reject(); return; }
            sawPrompt = true;
            name->setText(QStringLiteral("新目录"));
            auto* buttons = prompt->findChild<QDialogButtonBox*>();
            buttons->button(QDialogButtonBox::Ok)->click();
        });
        dialog.newFolder();
        QVERIFY(sawPrompt);
        QVERIFY(QFileInfo(directory.filePath(QStringLiteral("新目录"))).isDir());
        QCOMPARE(QDir(dialog.m_directory).dirName(), QStringLiteral("新目录"));
        dialog.reject();
    }

    void macColorPanelPreservesAlphaAndSupportsKeyboardWithoutNativeDialogs() {
        MacColorDialog dialog(QColor(18, 52, 86, 128));
        QCOMPARE(dialog.currentColor(), QColor(18, 52, 86, 128));
        QCOMPARE(dialog.m_hex->text(), QStringLiteral("#80123456"));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        dialog.m_components[0]->setValue(127);
        QCOMPARE(dialog.currentColor().red(), 127);
        dialog.m_hex->setFocus(); dialog.m_hex->selectAll();
        QTest::keyClicks(dialog.m_hex, "#40ABCDEF");
        QCOMPARE(dialog.currentColor(), QColor(171, 205, 239, 64));
        auto* plane = dialog.findChild<QWidget*>("macColorPlane");
        plane->setFocus();
        const float saturation = dialog.currentColor().hsvSaturationF();
        QTest::keyClick(plane, Qt::Key_Right);
        QVERIFY(dialog.currentColor().hsvSaturationF() > saturation);
        QCOMPARE(dialog.currentColor().alpha(), 64);
        for (auto *preset : dialog.findChildren<QPushButton *>("macColorPreset"))
            QCOMPARE(preset->size(), QSize(28, 28));
        QVERIFY(dialog.grab().save("artifacts/mac-color-panel.png"));
        dialog.reject();
        bool sawPanel = false;
        QTimer::singleShot(0, qApp, [&] {
            if (auto* panel = dynamic_cast<MacColorDialog*>(QApplication::activeModalWidget())) {
                sawPanel = true; panel->setCurrentColor(Qt::red); panel->reject();
            }
        });
        QVERIFY(!MacColorDialog::getColor(Qt::blue).isValid());
        QVERIFY(sawPanel);
    }

    void macComboChoicesUseSharedGlassAndKeepModelSelection() {
        MacDialog dialog;
        auto* layout = new QVBoxLayout(dialog.body());
        auto* combo = new QComboBox(dialog.body());
        combo->addItem(QStringLiteral("第一项"), 12);
        combo->addItem(QStringLiteral("第二项"), 24);
        layout->addWidget(combo);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QSignalSpy activated(combo, &QComboBox::activated);
        bool sawGlass = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto* menu = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            sawGlass = true;
            menu->setActiveAction(menu->actions().last());
            QTest::keyClick(menu, Qt::Key_Return);
        });
        QTest::keyClick(combo, Qt::Key_Space);
        QVERIFY(sawGlass);
        QCOMPARE(combo->currentData().toInt(), 24);
        QCOMPARE(activated.size(), 1);
        dialog.reject();
    }

    void macStudioUsesChromeAndCloseCancelPreservesEdits() {
        WidgetEditorDialog editor;
        editor.setAttribute(Qt::WA_DeleteOnClose, false);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QTRY_VERIFY_WITH_TIMEOUT(editor.m_preview->hasLoaded() || !editor.m_preview->errorText().isEmpty(), 20000);
        QVERIFY2(editor.m_preview->hasLoaded(), qPrintable(editor.m_preview->errorText()));
        QVERIFY(editor.windowFlags().testFlag(Qt::FramelessWindowHint));
        editor.m_name->setText(QStringLiteral("保留我的编辑"));
        bool sawPrompt = false;
        QTimer::singleShot(0, &editor, [&] {
            if (auto* prompt = dynamic_cast<MacMessageDialog*>(QApplication::activeModalWidget())) {
                sawPrompt = true; prompt->reject();
            }
        });
        editor.findChild<QPushButton*>("macClose")->click();
        QVERIFY(sawPrompt); QVERIFY(editor.isVisible());
        QCOMPARE(editor.m_name->text(), QStringLiteral("保留我的编辑"));
        auto preview = std::make_shared<QImage>();
        editor.m_preview->capturePreview([preview](QImage image) { *preview = std::move(image); });
        QTRY_VERIFY_WITH_TIMEOUT(!preview->isNull(), 5000);
        const auto renderStudio = [&] {
            QImage image = editor.grab().toImage();
            QPainter painter(&image);
            painter.drawImage(QRectF(editor.m_preview->mapTo(&editor, QPoint()), editor.m_preview->size()), *preview);
            return image;
        };
        QVERIFY(renderStudio().save("artifacts/mac-studio-light.png"));
        editor.setDarkAppearance(true);
        QVERIFY(renderStudio().save("artifacts/mac-studio-dark.png"));
        editor.m_baseline = QJsonDocument(editor.collect().toJson()).toJson(QJsonDocument::Compact);
        editor.close();
        QVERIFY(!editor.isVisible());
    }

    void macWeatherAndAboutUseOwnedChromeAndCancelCleanly() {
        PendingNetwork network;
        bool weather = false;
        QTimer::singleShot(0, qApp, [&] {
            if (auto* dialog = dynamic_cast<MacDialog*>(QApplication::activeModalWidget())) {
                weather = dialog->objectName() == "weatherCityDialog"
                    && dialog->windowFlags().testFlag(Qt::FramelessWindowHint);
                dialog->grab().save("artifacts/mac-weather-city.png");
                dialog->reject();
            }
        });
        const auto result = WeatherCityDialog::choose(nullptr, &network, QStringLiteral("长沙"));
        QVERIFY(weather); QVERIFY(result.cityId.isEmpty());
        QVERIFY(!network.pending);
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Battery, false);
        bool about = false;
        QTimer::singleShot(0, &widget, [&] {
            if (auto* dialog = dynamic_cast<MacDialog*>(QApplication::activeModalWidget())) {
                about = dialog->objectName() == "aboutDialog";
                dialog->grab().save("artifacts/mac-about.png");
                dialog->reject();
            }
        });
        widget.showAboutDialog();
        QVERIFY(about);
    }



    void desktopDestroyedOwnedWindowEventsNeverRequestExternalRescans() {
#ifdef Q_OS_WIN
        QObject allContext, externalContext;
        int allEvents = 0, externalEvents = 0;
        NativeWindows::observeTopology(&allContext, [&] { ++allEvents; });
        NativeWindows::observeTopology(&externalContext, [&] { ++externalEvents; }, true);
        WindowModel model(nullptr, true);
        model.m_verify.stop();
        QSignalSpy scans(&model, &WindowModel::changed);
        QTRY_VERIFY_WITH_TIMEOUT(!scans.isEmpty(), 3000);
        QTest::qWait(120);
        scans.clear();
        const int beforeAll = allEvents, beforeExternal = externalEvents;
        for (int i = 0; i < 20; ++i) {
            auto* owned = new QWidget;
            const HWND window = reinterpret_cast<HWND>(owned->winId());
            NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE, window, OBJID_WINDOW, CHILDID_SELF);
            delete owned; // Delivery is queued until after its HWND has been destroyed.
        }
        QTRY_VERIFY(allEvents > beforeAll);
        QTest::qWait(120);
        qInfo() << "destroyed_own_topology_events" << allEvents - beforeAll
                << "external_observer_events" << externalEvents - beforeExternal
                << "application_rescans" << scans.count();
        QCOMPARE(externalEvents, beforeExternal);
        QCOMPARE(scans.count(), 0);
#endif
    }

    void desktopOwnAnimationsDoNotRescanExternalApplications() {
#ifdef Q_OS_WIN
        QWidget owned;
        const HWND handle=reinterpret_cast<HWND>(owned.winId());
        QObject allContext,externalContext;
        int allEvents=0,externalEvents=0;
        NativeWindows::observeTopology(&allContext,[&]{++allEvents;});
        NativeWindows::observeTopology(&externalContext,[&]{++externalEvents;},true);
        WindowModel model(nullptr,true);
        model.m_verify.stop();
        QSignalSpy scans(&model,&WindowModel::changed);
        QTRY_VERIFY_WITH_TIMEOUT(!scans.isEmpty(),3000);
        QTest::qWait(120);
        scans.clear();
        const int beforeAll=allEvents,beforeExternal=externalEvents;
        for(int i=0;i<50;++i)
            NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE,handle,OBJID_WINDOW,CHILDID_SELF);
        QTRY_VERIFY(allEvents>beforeAll);
        QTest::qWait(120);
        qInfo()<<"own_topology_events"<<allEvents-beforeAll
               <<"external_observer_events"<<externalEvents-beforeExternal
               <<"application_rescans"<<scans.count();
        QCOMPARE(externalEvents,beforeExternal);
        QCOMPARE(scans.count(),0);
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        QTest::qWait(100);
        const int externalBefore=externalEvents;
        NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE,reinterpret_cast<HWND>(fixture.windows[0]),OBJID_WINDOW,CHILDID_SELF);
        QTRY_VERIFY(externalEvents>externalBefore);
        QTRY_VERIFY(!scans.isEmpty());
#endif
    }

    void desktopTilingGeometryCoversOddSizedAndNegativeOriginDisplays() {
        for(const QRect& screen : {QRect(0,0,1921,1081),QRect(-2560,-400,2561,1441),QRect(3840,120,1281,1025)}) {
            for(int gap : {0,8,12,16}) {
                const auto left=WindowModel::tileRectangle(screen,1,gap);
                const auto right=WindowModel::tileRectangle(screen,2,gap);
                QCOMPARE(left.left(),screen.left()+gap);
                QCOMPARE(right.right(),screen.right()-gap);
                QCOMPARE(right.left()-left.right()-1,gap);
                QCOMPARE(left.top(),screen.top()+gap);
                QCOMPARE(left.bottom(),screen.bottom()-gap);
                const auto topRight=WindowModel::tileRectangle(screen,5,gap);
                const auto bottomRight=WindowModel::tileRectangle(screen,7,gap);
                QCOMPARE(topRight.left(),right.left());
                QCOMPARE(bottomRight.right(),right.right());
                QCOMPARE(topRight.bottom()+gap+1,bottomRight.top());
                QCOMPARE(bottomRight.bottom(),screen.bottom()-gap);
                const auto top = WindowModel::tileRectangle(screen,WindowModel::Top,gap);
                const auto bottom = WindowModel::tileRectangle(screen,WindowModel::Bottom,gap);
                QCOMPARE(top.width(),screen.width()-2*gap);
                QCOMPARE(top.bottom()+gap+1,bottom.top());
                QCOMPARE(bottom.bottom(),screen.bottom()-gap);
                const QSize current(513,311);
                const auto center = WindowModel::tileRectangle(screen,WindowModel::Center,gap,current);
                QCOMPARE(center.size(),current);
                QVERIFY((center.center()-screen.center()).manhattanLength()<=2);
            }
        }
    }

    void desktopForegroundClearsDesktopTargetAndPrunesClosedWindows() {
        WindowModel model(nullptr,false);
        DesktopWindow first; first.id=101; first.executable="A.exe"; first.active=true;
        DesktopWindow second; second.id=202; second.executable="B.exe";
        QSignalSpy changes(&model,&WindowModel::activeChanged);
        model.acceptSnapshot({first,second},false);
        QCOMPARE(model.activeWindow().id,quintptr(101));
        first.active=false;
        model.acceptSnapshot({first,second},true);
        QCOMPARE(model.activeWindow().id,quintptr(101));
        model.m_hidden.insert(101);model.m_stageHidden.insert(202);
        model.acceptSnapshot({first,second},false);
        QCOMPARE(model.activeWindow().id,quintptr(0));
        QVERIFY(!changes.isEmpty());
        QCOMPARE(changes.last().first().value<quintptr>(),quintptr(0));
        model.acceptSnapshot({},false);
        QVERIFY(model.m_hidden.isEmpty());
        QVERIFY(model.m_stageHidden.isEmpty());
    }


    void desktopReusedWindowHandlesDropPreviousProcessState() {
        WindowModel model(nullptr,false);
        DesktopWindow old;old.id=101;old.process=100;old.executable="old.exe";old.active=true;
        model.acceptSnapshot({old},false);
        model.m_hidden.insert(old.id);
        model.m_stageHidden.insert(old.id);
        model.m_pendingMinimize.insert(old.id);
        model.m_tileRequests.insert(old.id,33);
        model.m_restore.insert(old.id,{old.process,QByteArray("placement")});
        DesktopWindow replacement=old;
        replacement.process=200;replacement.executable="new.exe";replacement.active=false;
        model.acceptSnapshot({replacement},true);
        QVERIFY(!model.m_hidden.contains(old.id));
        QVERIFY(!model.m_stageHidden.contains(old.id));
        QVERIFY(!model.m_pendingMinimize.contains(old.id));
        QVERIFY(!model.m_tileRequests.contains(old.id));
        QVERIFY(!model.m_restore.contains(old.id));
        QCOMPARE(model.activeWindow().id,quintptr(0));
    }

    void desktopNativeTilingRestoresPlacementAndAvoidsHungWindowWaits() {
#ifdef Q_OS_WIN
        DesktopNativeFixture fixture;
        QVERIFY2(fixture.start(),qPrintable(fixture.process.errorString()));
        const auto id=fixture.windows.first();
        const HWND hwnd=reinterpret_cast<HWND>(id);
        auto bounds=[&](bool visible) {
            RECT rect{};
            if(!visible || FAILED(DwmGetWindowAttribute(hwnd,DWMWA_EXTENDED_FRAME_BOUNDS,&rect,sizeof(rect))))
                GetWindowRect(hwnd,&rect);
            return QRect(rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top);
        };
        const auto initial=bounds(false);
        WindowModel model(nullptr,false);
        auto* prefs=ShellPreferences::instance();
        prefs->setValue("shell/windows/margins",true);
        MONITORINFO monitor{sizeof(monitor)};
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
        const QRect work(monitor.rcWork.left,monitor.rcWork.top,monitor.rcWork.right-monitor.rcWork.left,monitor.rcWork.bottom-monitor.rcWork.top);
        const int gap=qRound(8*GetDpiForWindow(hwnd)/96.);
        auto closeRect=[](QRect a,QRect b) {
            return qAbs(a.left()-b.left())<=1 && qAbs(a.top()-b.top())<=1 &&
                   qAbs(a.right()-b.right())<=1 && qAbs(a.bottom()-b.bottom())<=1;
        };
        for(int layout : {1,2,4,5,6,7}) {
            QVERIFY(model.tile(id,layout));
            const QRect expected=WindowModel::tileRectangle(work,layout,gap);
            QTRY_VERIFY_WITH_TIMEOUT(closeRect(bounds(true),expected),2000);
        }
        QVERIFY(model.tile(id,0));
        QTRY_VERIFY_WITH_TIMEOUT(closeRect(bounds(false),initial),2000);
        QVERIFY(!model.tile(id,8));
        QVERIFY(!model.tile(id,-1));
        QVERIFY(fixture.pause());
        QElapsedTimer elapsed;elapsed.start();
        QVERIFY(model.tile(id,1));
        const double submitMs=elapsed.nsecsElapsed()/1e6;
        qInfo()<<"cross_process_hung_window_tile_submit_ms"<<submitMs;
        QVERIFY2(submitMs<60,"Tiling waited on the paused target GUI thread");
        QTRY_VERIFY_WITH_TIMEOUT(closeRect(bounds(true),WindowModel::tileRectangle(work,1,gap)),2000);
        QVERIFY(model.tile(id,3));
        QTRY_VERIFY_WITH_TIMEOUT(IsZoomed(hwnd),1500);
        QVERIFY(model.tile(id,2));
        QTRY_VERIFY_WITH_TIMEOUT(!IsZoomed(hwnd)&&closeRect(bounds(true),WindowModel::tileRectangle(work,2,gap)),2500);
        QVERIFY(model.tile(id,0));
        QTRY_VERIFY_WITH_TIMEOUT(closeRect(bounds(false),initial),2000);
        QVERIFY(model.tile(id,3));
        QTRY_VERIFY_WITH_TIMEOUT(IsZoomed(hwnd),1500);
        QVERIFY(model.tile(id,1));
        QVERIFY(model.tile(id,0));
        QTest::qWait(230);
        QVERIFY2(closeRect(bounds(false),initial),"A cancelled tile ran after the restore request");
        QVERIFY(model.m_tileRequests.isEmpty());
        const auto all=WindowModel::enumerate();
        int count=0;
        for(const auto& window:all) if(window.process==fixture.process.processId()) ++count;
        QCOMPARE(count,3);
        const auto closingId = fixture.windows[1];
        QVERIFY(model.tile(closingId,3));
        QTRY_VERIFY(IsZoomed(reinterpret_cast<HWND>(closingId)));
        QVERIFY(model.tile(closingId,1));
        QVERIFY(model.closeWindow(closingId));
        QVERIFY(!model.m_tileRequests.contains(closingId));
        QTRY_VERIFY_WITH_TIMEOUT(!IsWindowVisible(reinterpret_cast<HWND>(fixture.windows[1])),1500);
#endif
    }

    void desktopNativeStageSwitchesRealProcessesAndPreservesUserMinimization() {
#ifdef Q_OS_WIN
        QTemporaryDir directory;
        DesktopNativeFixture first,second;
        QVERIFY(first.start());
        QVERIFY(directory.isValid());
        const QString otherExe=directory.filePath("desktop-stage-fixture.exe");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(),otherExe));
        QVERIFY2(second.start(otherExe),qPrintable(second.process.errorString()));
        auto minimized=[](quintptr id){return IsIconic(reinterpret_cast<HWND>(id))!=FALSE;};
        ShowWindowAsync(reinterpret_cast<HWND>(second.windows[1]),SW_MINIMIZE);
        QTRY_VERIFY(minimized(second.windows[1]));
        WindowModel model(nullptr,false);
        auto refresh=[&] {
            model.m_windows.clear();
            for(const auto& window:WindowModel::enumerate())
                if(window.process==first.process.processId()||window.process==second.process.processId())
                    model.m_windows.append(window);
        };
        refresh();QCOMPARE(model.m_windows.size(),6);
        auto* prefs=ShellPreferences::instance();prefs->setValue("shell/stage/allWindows",0);
        model.m_active=first.windows.first();
        model.setStageEnabled(true);
        QTRY_VERIFY(minimized(second.windows[0]));
        QVERIFY(!minimized(first.windows[0]));
        QVERIFY(!minimized(first.windows[1]));
        QVERIFY(!model.m_stageHidden.contains(first.windows[2]));
        QVERIFY(!model.m_stageHidden.contains(second.windows[1]));
        refresh();model.applyStage(second.windows[0]);
        QTRY_VERIFY(!minimized(second.windows[0])&&minimized(first.windows[0])&&minimized(first.windows[1]));
        QVERIFY(minimized(second.windows[1]));
        refresh();model.m_active=first.windows[0];
        prefs->setValue("shell/stage/allWindows",1);
        QTRY_VERIFY(!minimized(first.windows[0]));
        QVERIFY(minimized(first.windows[1]));
        model.setStageEnabled(false);
        QTRY_VERIFY(!minimized(first.windows[1])&&!minimized(second.windows[0]));
        QVERIFY(minimized(first.windows[2]));
        QVERIFY(minimized(second.windows[1]));
        QVERIFY(minimized(second.windows[2]));
        QVERIFY(model.m_stageHidden.isEmpty());
        for(int pass=0;pass<3;++pass) {
            refresh();model.m_active=first.windows[0];
            model.setStageEnabled(true);
            model.setStageEnabled(false);
            QTRY_VERIFY(!minimized(first.windows[1])&&!minimized(second.windows[0]));
            QVERIFY(minimized(first.windows[2])&&minimized(second.windows[1])&&minimized(second.windows[2]));
        }
        refresh();
        prefs->setValue("shell/dock/minimizeAnimation",2);
        model.hideApplication(model.m_windows.last().executable);
        model.restoreHidden();
        QTRY_VERIFY(!minimized(first.windows[1])&&!minimized(second.windows[0]));
        QVERIFY(minimized(first.windows[2])&&minimized(second.windows[1])&&minimized(second.windows[2]));
#endif
    }

    void desktopMenuBarAutoHideModesMatchDisplayFullscreenState() {
        const QRect upper(-1920, -1080, 1920, 1080);
        const QRect lower(-1920, 0, 1920, 1080);
        const QRect windowed = lower.adjusted(0, 0, 0, -100);
        const QString target = QStringLiteral("DISPLAY1");
        const QString other = QStringLiteral("DISPLAY2");

        QVERIFY(!MenuBarWindow::hidePolicy(0, lower, lower, target, target));
        QVERIFY(MenuBarWindow::hidePolicy(1, {}, {}, {}, target));
        QVERIFY(MenuBarWindow::hidePolicy(2, lower, lower, target.toLower(), target));
        QVERIFY(!MenuBarWindow::hidePolicy(2, upper, upper, other, target));
        QVERIFY(!MenuBarWindow::hidePolicy(2, windowed, lower, target, target));
        QVERIFY(!MenuBarWindow::hidePolicy(2, lower, lower, {}, {}));
        QVERIFY(!MenuBarWindow::hidePolicy(3, lower, lower, target, target));
        QVERIFY(MenuBarWindow::hidePolicy(3, upper, upper, other, target));
        QVERIFY(MenuBarWindow::hidePolicy(3, windowed, lower, target, target));
        QVERIFY(MenuBarWindow::hidePolicy(3, {}, {}, {}, target));
    }

    void desktopMenuBarEdgeDwellCancelsAndRechecksRevealTarget() {
        using Dwell = MenuBarWindow::EdgeDwell;
        ShellPreferences::instance()->setValue("shell/bar/enabled", false);
        qApp->setProperty("desktopReduceMotion", true);
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        SystemControls system(nullptr, [](auto, const auto &) { return SystemControlSnapshot{}; });
        MenuBarWindow bar(&apps, &windows, &system, [](const QString &) {});

        const QRectF barFrame(-1920, -300, 1920, 24);
        QCOMPARE(MenuBarWindow::hideDwellMs(barFrame, -262), 300);
        QCOMPARE(MenuBarWindow::hideDwellMs(barFrame, -212), 66);
        QCOMPARE(MenuBarWindow::hideDwellMs(barFrame, -162), 50);
        QCOMPARE(MenuBarWindow::hideDwellMs(barFrame, -161), 0);
        QCOMPARE(MenuBarWindow::hideDwellMs(barFrame, -350), 66);

        bar.updateRevealTarget(true, false, 300);
        QVERIFY(!bar.m_hidden);
        QVERIFY(bar.m_edgeDwell.isActive());
        QCOMPARE(bar.m_edgeDwell.interval(), 300);
        bar.updateRevealTarget(true, false, 66);
        QCOMPARE(bar.m_edgeDwell.interval(), 66);
        bar.updateRevealTarget(true, false, 300);
        QCOMPARE(bar.m_edgeDwell.interval(), 66);
        bar.updateRevealTarget(true, true, 300, Dwell::Hide);
        QVERIFY(!bar.m_hidden);
        QVERIFY(!bar.m_edgeDwell.isActive());

        bar.updateRevealTarget(true, false, 0);
        QVERIFY(bar.m_hidden);
        bar.updateRevealTarget(true, true, 300);
        QVERIFY(bar.m_hidden);
        QVERIFY(bar.m_edgeDwell.isActive());
        QCOMPARE(bar.m_edgeDwell.interval(), 50);

        bar.updateRevealTarget(true, false, 0);
        QVERIFY(!bar.m_edgeDwell.isActive());
        bar.updateRevealTarget(true, false, 0, Dwell::Reveal);
        QVERIFY(bar.m_hidden);

        bar.updateRevealTarget(true, true, 300);
        bar.updateRevealTarget(true, true, 300, Dwell::Reveal);
        QVERIFY(!bar.m_edgeDwell.isActive());
        QVERIFY(!bar.m_hidden);

        bar.updateRevealTarget(true, false, 300);
        bar.updateRevealTarget(true, false, 300, Dwell::Hide);
        QVERIFY(bar.m_hidden);
        bar.updateRevealTarget(true, true, 300);
        bar.updateRevealTarget(false, true, 300);
        QVERIFY(!bar.m_edgeDwell.isActive());
        QVERIFY(!bar.m_hidden);
    }

    void desktopMenuBarRevealUsesNativeBaseDurationAndKeepsPositionOnReverse() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/bar/enabled", false);
        prefs->setValue("shell/bar/background", false);
        prefs->setValue("shell/motion", true);
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        SystemControls system(nullptr, [](auto, const auto &) { return SystemControlSnapshot{}; });
        MenuBarWindow bar(&apps, &windows, &system, [](const QString &) {});

        bar.animateHidden(true);
        QCOMPARE(bar.m_reveal.duration(), 150);
        bar.m_reveal.setCurrentTime(15);
        QVERIFY(qAbs(bar.m_hiddenProgress - 0.10208590092270675) < 1e-9);
        bar.m_reveal.setCurrentTime(30);
        QVERIFY(qAbs(bar.m_hiddenProgress - 0.216) < 1e-9);
        bar.m_reveal.setCurrentTime(60);
        const qreal progress = bar.m_hiddenProgress;
        QVERIFY(qAbs(progress - 0.4005925925925925) < 1e-9);

        bar.animateHidden(false);
        QCOMPARE(bar.m_hiddenProgress, progress);
        QCOMPARE(bar.m_reveal.duration(), qRound(150 * progress));
        bar.m_reveal.setCurrentTime(bar.m_reveal.duration());
        QCOMPARE(bar.m_hiddenProgress, 0.0);

        qApp->setProperty("desktopReduceMotion", true);
        bar.animateHidden(true);
        QCOMPARE(bar.m_reveal.state(), QAbstractAnimation::Stopped);
        QCOMPARE(bar.m_hiddenProgress, 1.0);
    }

    void desktopMenuBarRoutesFinderMenusAndHidesOnlyOnItsFullscreenDisplay() {
        auto* prefs=ShellPreferences::instance();
        prefs->setValue("shell/bar/enabled",false);
        ApplicationCatalog apps(nullptr,false);WindowModel windows(nullptr,false);
        SystemControls system(nullptr,[](auto,const auto&){return SystemControlSnapshot{};});
        QStringList routed;
        MenuBarWindow bar(&apps,&windows,&system,[&](const QString& action){routed.append(action);});
        bar.showMenu("go",QPoint(60,60));
        auto find=[&](QString title)->QAction* {
            for(auto* action:bar.m_menu->actions()) if(action->text().section(QLatin1Char('\t'),0)==title) return action;
            return nullptr;
        };
        QVERIFY(find(QStringLiteral("下载")));
        find(QStringLiteral("下载"))->trigger();
        QCOMPARE(routed.last(),QStringLiteral("location:downloads"));
        bar.m_menu->hide();
        bar.showMenu("file",QPoint(60,60));
        QVERIFY(find(QStringLiteral("新建访达窗口")));
        find(QStringLiteral("新建访达窗口"))->trigger();
        QCOMPARE(routed.last(),QStringLiteral("finder:new"));
        bar.m_menu->hide();
        QVERIFY(prefs->setValue("shell/bar/enabled", true));
        QVERIFY(QTest::qWaitForWindowExposed(&bar));
        bar.showMenu("file", bar.anchorFor("file").bottomLeft());
        QCOMPARE(bar.m_openMenu, QStringLiteral("file"));
        QTest::keyClick(bar.m_menu, Qt::Key_Right);
        QCOMPARE(bar.m_openMenu, QStringLiteral("edit"));
        QTest::keyClick(bar.m_menu, Qt::Key_Escape);
        QTRY_VERIFY(bar.m_openMenu.isEmpty());
    }


    void desktopFinderMenuSwitchesBetweenOwnedWindowMenus() {
        LiquidGlassMenu::installApplicationMenus();
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *finder = nullptr;
        for (auto *window : QGuiApplication::allWindows())
            if (window->isVisible() && window->objectName() == "finderWindow")
                finder = qobject_cast<QQuickWindow *>(window);
        QVERIFY(finder);
        QVERIFY(QTest::qWaitForWindowExposed(finder));
        if (qEnvironmentVariableIsSet("MACDOWS_RECORD_FINDER_MOTION"))
            finder->setPosition(finder->screen()->availableGeometry().topLeft());
        finder->raise();
        finder->requestActivate();
        QTRY_VERIFY(finder->isActive());

        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/bar/enabled", true));
        QVERIFY(prefs->setValue("shell/bar/reserve", false));
        QVERIFY(prefs->setValue("shell/motion", true));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        SystemControls system(nullptr, [](auto, const auto &) { return SystemControlSnapshot{}; });
        DesktopWindow owner;
        owner.id = finder->winId();
        owner.process = QCoreApplication::applicationPid();
        owner.title = finder->title();
        owner.executable = QStringLiteral("builtin:finder");
        owner.active = true;
        windows.acceptSnapshot({owner}, true);
        MenuBarWindow bar(&apps, &windows, &system, [](const QString &) {});
        QVERIFY(QTest::qWaitForWindowExposed(&bar));

        const auto holdFrame = [] {
            if (qEnvironmentVariableIsSet("MACDOWS_RECORD_FINDER_MOTION"))
                QTest::qWait(450);
        };
        holdFrame();
        const QPoint filePoint = bar.mapFromGlobal(bar.anchorFor("file").center());
        QTest::mouseClick(&bar, Qt::LeftButton, {}, filePoint);
        QVERIFY(bar.m_menu && bar.m_menu->isVisible());
        const auto actions = bar.m_menu->actions();
        QVERIFY(actions.size() > 2);
        const auto firstRow = bar.m_menu->actionGeometry(actions[0]);
        const auto secondRow = bar.m_menu->actionGeometry(actions[1]);
        QCOMPARE(firstRow.height(), 24);
        QCOMPARE(secondRow.top() - firstRow.top(), 24);
        const int surfaceInset = qRound(ShellAppearance::number("menu.panelInset"));
        QCOMPARE(bar.m_menu->geometry().left() + surfaceInset, bar.anchorFor("file").left());
        QCOMPARE(bar.m_menu->geometry().top() + surfaceInset, bar.anchorFor("file").bottom() + 1);
        QVERIFY(std::any_of(actions.cbegin(), actions.cend(), [](QAction *action) {
            return action->text().startsWith(QStringLiteral("全部关闭"));
        }));
        holdFrame();

        QSignalSpy closed(bar.m_menu, &QMenu::aboutToHide);
        const QPoint editPoint = bar.anchorFor("edit").center();
        QMouseEvent hover(QEvent::MouseMove, bar.m_menu->mapFromGlobal(editPoint), editPoint,
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(bar.m_menu, &hover);
        QTRY_COMPARE(bar.m_openMenu, QStringLiteral("edit"));
        QVERIFY(bar.m_menu->isVisible());
        QCOMPARE(closed.count(), 0);
        const auto editActions = bar.m_menu->actions();
        QVERIFY(std::any_of(editActions.cbegin(), editActions.cend(), [](QAction *action) {
            return action->text().startsWith(QStringLiteral("取消全选"));
        }));
        holdFrame();
        QTest::keyClick(bar.m_menu, Qt::Key_Right);
        QTRY_COMPARE(bar.m_openMenu, QStringLiteral("view"));
        const auto viewActions = bar.m_menu->actions();
        QVERIFY(viewActions.size() >= 8);
        QCOMPARE(viewActions[6]->text(), QStringLiteral("整理方式"));
        QVERIFY(viewActions[6]->menu());
        QCOMPARE(viewActions[7]->text(), QStringLiteral("排序方式"));
        QVERIFY(viewActions[7]->menu());
        QVERIFY(bar.m_menu->activeAction());
        QVERIFY(bar.m_menu->activeAction()->isEnabled());
        QVERIFY(!bar.m_menu->activeAction()->isSeparator());
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(bar.m_menu, &escape);
        QTRY_VERIFY(bar.m_openMenu.isEmpty());
        holdFrame();
        if (!qEnvironmentVariableIsSet("MACDOWS_RECORD_FINDER_MOTION")) {
            QTest::mouseClick(&bar, Qt::LeftButton, {}, filePoint);
            QVERIFY(bar.m_menu->isVisible());
            finder->hide();
            QTRY_VERIFY(bar.m_openMenu.isEmpty());
        }
    }

    void desktopMenuBarForwardsRegisteredNotificationIconEvents() {
#ifdef Q_OS_WIN
        constexpr UINT callback = WM_APP + 73;
        struct Receiver : QWidget {
            QList<QPair<WPARAM, LPARAM>> events;
            bool nativeEvent(const QByteArray &, void *native, qintptr *result) override {
                const auto *message = static_cast<const MSG *>(native);
                if (message->message != callback) return false;
                events.append({message->wParam, message->lParam});
                *result = 0;
                return true;
            }
        } receiver;
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/bar/enabled", true));
        QVERIFY(prefs->setValue("shell/bar/reserve", false));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        SystemControls system(nullptr, [](auto, const auto &) { return SystemControlSnapshot{}; });
        MenuBarWindow bar(&apps, &windows, &system, [](const QString &) {});

        QImage fixture(32, 32, QImage::Format_ARGB32_Premultiplied);
        fixture.fill(Qt::transparent);
        QPainter painter(&fixture);
        painter.fillRect(4, 4, 24, 24, Qt::red);
        painter.end();
        NOTIFYICONDATAW icon{sizeof(icon)};
        icon.hWnd = reinterpret_cast<HWND>(receiver.winId());
        icon.uID = 71;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        icon.uCallbackMessage = callback;
        icon.hIcon = fixture.toHICON();
        QVERIFY(icon.hIcon);
        const auto iconCleanup = qScopeGuard([&] { DestroyIcon(icon.hIcon); });
        wcscpy_s(icon.szTip, L"Finder notification icon fixture");
        QVERIFY(Shell_NotifyIconW(NIM_ADD, &icon));
        const auto trayCleanup = qScopeGuard([&] { Shell_NotifyIconW(NIM_DELETE, &icon); });
        icon.uVersion = NOTIFYICON_VERSION_4;
        QVERIFY(Shell_NotifyIconW(NIM_SETVERSION, &icon));

        QVERIFY(QTest::qWaitForWindowExposed(&bar));
        NotificationAreaIcon identity;
        identity.owner = reinterpret_cast<quintptr>(icon.hWnd);
        identity.process = GetCurrentProcessId();
        identity.id = icon.uID;
        const auto key = identity.key();
        const auto reflected = [&] {
            if (!bar.m_items.contains(key))
                return static_cast<const NotificationAreaIcon *>(nullptr);
            return bar.trayIconAt(bar.m_items.value(key).center());
        };
        // The first scan can overlap NIM_ADD and NIM_SETVERSION.
        QTRY_VERIFY_WITH_TIMEOUT(reflected() && reflected()->version == NOTIFYICON_VERSION_4, 6000);
        QVERIFY(!reflected()->image.isNull());
        const auto previousTheme = prefs->value("shell/theme");
        const auto restoreTheme = qScopeGuard([&] { prefs->setValue("shell/theme", previousTheme); });
        for (const auto theme : {0, 1}) {
            QVERIFY(prefs->setValue("shell/theme", theme));
            const QImage frame = bar.grabFramebuffer();
            const QPoint sample = (bar.m_items.value(key).center() * bar.devicePixelRatioF()).toPoint();
            QVERIFY(frame.rect().contains(sample));
            QCOMPARE(frame.pixelColor(sample), QColor(theme ? Qt::white : Qt::black));
        }
        const auto position = bar.m_items.value(key).center().toPoint();
        QTest::mouseClick(&bar, Qt::LeftButton, {}, position);
        QTest::mouseDClick(&bar, Qt::LeftButton, {}, position);
        QTest::mouseClick(&bar, Qt::RightButton, {}, position);
        QTRY_COMPARE(receiver.events.size(), 7);
        const QList<UINT> codes{WM_LBUTTONDOWN, WM_LBUTTONUP, NIN_SELECT, WM_LBUTTONDBLCLK,
                                WM_RBUTTONDOWN, WM_RBUTTONUP, WM_CONTEXTMENU};
        POINT physical{qRound(position.x() * bar.devicePixelRatioF()), qRound(position.y() * bar.devicePixelRatioF())};
        QVERIFY(ClientToScreen(reinterpret_cast<HWND>(bar.winId()), &physical));
        for (qsizetype i = 0; i < codes.size(); ++i) {
            QCOMPARE(UINT(HIWORD(receiver.events[i].second)), icon.uID);
            QCOMPARE(UINT(LOWORD(receiver.events[i].second)), codes[i]);
            QCOMPARE(receiver.events[i].first, WPARAM(MAKEWPARAM(physical.x, physical.y)));
        }
        QVERIFY(Shell_NotifyIconW(NIM_DELETE, &icon));
        QTRY_VERIFY_WITH_TIMEOUT(!bar.m_items.contains(key), 6000);
#endif
    }

    void desktopOwnedApplicationWindowsParticipateWithoutShellOverlays_data() {
        QTest::addColumn<bool>("settingsWindow");
        QTest::newRow("settings") << true;
        QTest::newRow("editor-chrome") << false;
    }
    void desktopOwnedApplicationWindowsParticipateWithoutShellOverlays() {
#ifdef Q_OS_WIN
        QFETCH(bool, settingsWindow);
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        std::unique_ptr<QWidget> owned;
        if (settingsWindow) owned = std::make_unique<SettingsDialog>(true);
        else {
            auto editor = std::make_unique<MacDialog>(nullptr, Qt::Window);
            editor->setWindowTitle(QStringLiteral("真实工作室窗口测试"));
            editor->resize(440, 280);
            owned = std::move(editor);
        }
        ShellSurface panel("desktopOwnedWindowExcludedPanel", true);
        panel.setDismissOnOutside(false);
        panel.present(QRect(70, 70, 220, 120));
        DesktopWidget clock(nullptr, DesktopWidget::CardKind::Clock, false,
                            "owned-window-excluded-clock", 0);
        clock.show();
        owned->show();
        QVERIFY(QTest::qWaitForWindowExposed(owned.get()));
        owned->raise(); owned->activateWindow();
        // Native foreground activation can be denied on unattended desktops.
        WindowModel model;
        auto contains = [&](WId id) {
            for (const auto &window : model.windows()) if (window.id == id) return true;
            return false;
        };
        auto refresh = [&] {
            model.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!model.m_scan.isRunning() && !model.m_again, 2500);
        };
        refresh();
        QVERIFY2(contains(owned->winId()), "Normal project window was omitted from application windows");
        auto snapshot = model.windows();
        WindowModel::resolveActiveWindow(snapshot, owned->winId());
        model.acceptSnapshot(snapshot, true);
        QCOMPARE(model.activeWindow().id, quintptr(owned->winId()));
        QVERIFY(!contains(panel.winId()));
        QVERIFY(!contains(clock.winId()));
        const QString updatedTitle = QStringLiteral("更新后的应用窗口标题");
        owned->setWindowTitle(updatedTitle);
        auto currentTitle = [&] {
            for (const auto &window : model.windows())
                if (window.id == owned->winId()) return window.title;
            return QString{};
        };
        QTRY_COMPARE_WITH_TIMEOUT(currentTitle(), updatedTitle, 1500);
        {
        MacDialog modal(owned.get());
        modal.setWindowTitle(QStringLiteral("所属对话框测试"));
        modal.setWindowModality(Qt::WindowModal);
        modal.resize(300, 160); modal.show();
        QVERIFY(QTest::qWaitForWindowExposed(&modal));
        modal.raise(); modal.activateWindow();

        refresh();
        QVERIFY(!contains(modal.winId()));
        snapshot = model.windows();
        WindowModel::resolveActiveWindow(snapshot, modal.winId());
        model.acceptSnapshot(snapshot, true);
        QCOMPARE(model.activeWindow().id, quintptr(owned->winId()));
        QVERIFY(model.activeWindow().active);
        modal.reject();
        }
        const WId id = owned->winId();
        owned->hide();
        QTRY_VERIFY_WITH_TIMEOUT(!contains(id), 1500);
        owned->show();
        QTRY_VERIFY_WITH_TIMEOUT(contains(id), 1500);
        owned.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!contains(id), 1500);
        QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(fixture.windows.first())));
        panel.hide(); clock.hide();
#endif
    }

    void desktopMenuEditsAndClosesOwnedWindowWithoutTargetingExternalApp() {
#ifdef Q_OS_WIN
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        prefs->setValue("shell/notifications/banner", false);
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        DesktopController controller(nullptr, false);
        SettingsDialog dialog(true);
        auto *field = new AppText::LineEdit("base", &dialog);
        dialog.addRow(dialog.addGroup(SettingsDialog::General), QStringLiteral("编辑目标"), field);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        dialog.raise(); dialog.activateWindow(); field->setFocus();
        auto *model = controller.windows();
        model->m_verify.stop(); model->m_debounce.stop();
        qApp->removeEventFilter(model);
        // Keep the retained menu target deterministic without changing system focus.
        QObject::disconnect(&model->m_scan, nullptr, model, nullptr);
        QVector<DesktopWindow> snapshot;
        for (const auto &window : WindowModel::enumerate(QSet<quintptr>{dialog.winId()}))
            if (window.process == QCoreApplication::applicationPid() ||
                window.process == fixture.process.processId()) snapshot.append(window);
        WindowModel::resolveActiveWindow(snapshot, dialog.winId());
        model->acceptSnapshot(snapshot, true);
        QCOMPARE(model->activeWindow().id, quintptr(dialog.winId()));
        QCOMPARE(controller.menuBar()->m_application, QGuiApplication::applicationDisplayName());
        field->setCursorPosition(field->text().size()); field->insert(" edited");
        QCOMPARE(field->text(), QString("base edited"));
        auto trigger = [&](const QString &menu, const QString &title) {
            // No command is sent unless the real settings HWND is the retained target.
            QCOMPARE(model->activeWindow().id, quintptr(dialog.winId()));
            controller.menuBar()->showMenu(menu, dialog.pos() + QPoint(50, 55));
            auto *popup = controller.menuBar()->m_menu;
            QAction *selected = nullptr;
            for (auto *action : popup->actions()) if (action->text() == title) selected = action;
            QVERIFY2(selected, qPrintable(title));
            popup->setActiveAction(selected);
            QTest::keyClick(popup, Qt::Key_Return);
            QTRY_VERIFY(!popup->isVisible());
        };
        trigger("edit", QStringLiteral("撤销"));
        QTRY_COMPARE_WITH_TIMEOUT(field->text(), QString("base"), 2000);
        trigger("edit", QStringLiteral("重做"));
        QTRY_COMPARE_WITH_TIMEOUT(field->text(), QString("base edited"), 2000);
        trigger("edit", QStringLiteral("全选"));
        QTRY_COMPARE_WITH_TIMEOUT(field->selectedText(), field->text(), 2000);
        field->deselect();
        {
            MacDialog modal(&dialog);
            modal.setWindowTitle(QStringLiteral("所属编辑对话框"));
            modal.setWindowModality(Qt::WindowModal);
            auto *layout = new QVBoxLayout(modal.body());
            auto *modalField = new AppText::LineEdit("modal-only", modal.body());
            layout->addWidget(modalField);
            modal.resize(340, 180); modal.show();
            QVERIFY(QTest::qWaitForWindowExposed(&modal));
            modalField->setFocus();
            controller.dispatch("edit:all");
            QCOMPARE(modalField->selectedText(), QString("modal-only"));
            QVERIFY(field->selectedText().isEmpty());
            // A local modal blocks commands aimed at a retained external app.
            model->m_active = fixture.windows.first();
            QCOMPARE(model->activeWindow().process, quint32(fixture.process.processId()));
            controller.dispatch("closeActive");
            QTest::qWait(80);
            QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(fixture.windows.first())));
            QVERIFY(modal.isVisible());
            QVERIFY(dialog.isVisible());
            model->m_active = dialog.winId();
            controller.dispatch("closeActive");
            QTRY_VERIFY_WITH_TIMEOUT(!modal.isVisible(), 1500);
            QVERIFY(dialog.isVisible());
        }
        trigger("file", QStringLiteral("关闭活动窗口"));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog.isVisible(), 1500);
        QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(fixture.windows.first())));
        field->setText("closed"); field->insert(" pending");
        controller.dispatch("edit:undo");
        QTest::qWait(70);
        QCOMPARE(field->text(), QString("closed pending"));
        qInfo() << "owned_menu_real_edit_results" << "undo" << "redo" << "select-all"
                << "external_test_window_remains_visible" << true;
#endif
    }
    void desktopOwnedWindowsReuseSettingsDockEntry_data() {
        QTest::addColumn<bool>("pinned");
        QTest::newRow("pinned") << true;
        QTest::newRow("running-unpinned") << false;
    }
    void desktopOwnedWindowsReuseSettingsDockEntry() {
#ifdef Q_OS_WIN
        QFETCH(bool, pinned);
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/minimizeAnimation", 2);
        prefs->setValue("shell/dock/click", 1);
        QStringList pins{"builtin:finder", "builtin:launchpad"};
        if (pinned) pins.append("builtin:settings");
        prefs->setValue("shell/dock/pins", pins);
        SettingsDialog dialog(true);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        WindowModel model(nullptr, false);
        QVector<DesktopWindow> own;
        for (const auto &window : WindowModel::enumerate(QSet<quintptr>{dialog.winId()}))
            if (window.id == dialog.winId()) own.append(window);
        QCOMPARE(own.size(), 1);
        WindowModel::resolveActiveWindow(own, dialog.winId());
        model.acceptSnapshot(own, true);
        ApplicationCatalog apps(nullptr, false);
        QStringList routed;
        DockWindow dock(&apps, &model, [&](const QString &command) { routed.append(command); });
        int index = -1, ownEntries = 0;
        for (int i = 0; i < dock.m_items.size(); ++i) {
            const auto &item = dock.m_items[i];
            if (item.app.id == "builtin:settings") index = i;
            if (item.app.id == "builtin:settings" || item.app.target == QCoreApplication::applicationFilePath())
                ++ownEntries;
        }
        QVERIFY(index >= 0);
        QCOMPARE(ownEntries, 1);
        QVERIFY(dock.m_items[index].running);
        QCOMPARE(dock.m_items[index].pinned, pinned);
        dock.menu(index, QPoint(70, 70));
        bool closeWindows = false;
        for (const auto *action : dock.m_menu->actions()) {
            QVERIFY(!action->text().contains(QStringLiteral("强制退出")));
            closeWindows |= action->text() == QStringLiteral("关闭应用窗口");
        }
        QVERIFY(closeWindows);
        dock.m_menu->hide();
        dock.open(index);
        QTRY_VERIFY_WITH_TIMEOUT(dialog.isMinimized(), 1500);
        QVERIFY(model.activate(dialog.winId()));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog.isMinimized(), 1500);
        dock.open(index, true);
        QCOMPARE(routed, QStringList{"settings"});
        dialog.hide();
        model.acceptSnapshot({}, false);
        bool settingsStillPresent = false;
        for (const auto &item : dock.m_items)
            if (item.app.id == "builtin:settings") {
                settingsStillPresent = true;
                QVERIFY(!item.running);
            }
        QCOMPARE(settingsStillPresent, pinned);
#endif
    }
    void desktopOverviewSettingsAliasIncludesOwnedWindowsOnly_data() {
        QTest::addColumn<QString>("filter");
        QTest::newRow("settings-shortcut") << QString("builtin:settings");
        QTest::newRow("executable-path") << QCoreApplication::applicationFilePath();
        QTest::newRow("native-executable-path")
            << QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    }
    void desktopOverviewSettingsAliasIncludesOwnedWindowsOnly() {
#ifdef Q_OS_WIN
        QFETCH(QString, filter);
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        prefs->setValue("shell/overview/allDisplays", true);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString otherExe = directory.filePath("desktop-overview-fixture.exe");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), otherExe));
        DesktopNativeFixture fixture;
        QVERIFY2(fixture.start(otherExe), qPrintable(fixture.process.errorString()));
        DesktopController controller(nullptr, false);
        SettingsDialog settings(true);
        MacDialog studio(nullptr, Qt::Window);
        studio.setWindowTitle(QStringLiteral("工作室筛选测试"));
        settings.show(); studio.show();
        QVERIFY(QTest::qWaitForWindowExposed(&settings));
        QVERIFY(QTest::qWaitForWindowExposed(&studio));
        auto *model = controller.windows();
        model->m_verify.stop(); model->m_debounce.stop();
        qApp->removeEventFilter(model);
        QObject::disconnect(&model->m_scan, nullptr, model, nullptr);
        const QSet<quintptr> expected{settings.winId(), studio.winId()};
        QVector<DesktopWindow> snapshot;
        for (const auto &window : WindowModel::enumerate(expected))
            if (expected.contains(window.id) || window.process == fixture.process.processId())
                snapshot.append(window);
        QVERIFY(snapshot.size() > expected.size());
        model->acceptSnapshot(snapshot, false);
        controller.dispatch("overview:" + filter);
        WindowOverview *overview = nullptr;
        for (auto *window : QApplication::topLevelWidgets())
            if (window->objectName() == "desktopWindowOverview")
                overview = dynamic_cast<WindowOverview *>(window);
        QVERIFY(overview);
        QVERIFY(QTest::qWaitForWindowExposed(overview));
        QSet<quintptr> actual;
        for (const auto &entry : overview->m_entries) {
            actual.insert(entry.window.id);
            QCOMPARE(entry.window.process, quint32(QCoreApplication::applicationPid()));
            QVERIFY(entry.thumbnail != 0);
        }
        QCOMPARE(actual, expected);
        controller.dispatch("overview:" + filter);
        QTRY_VERIFY(!overview->isVisible());
        for (const auto &entry : overview->m_entries) QCOMPARE(entry.thumbnail, quintptr(0));
#endif
    }
    void desktopHotkeysReportConflictsAndKeepUnaffectedBindings() {
#ifdef Q_OS_WIN
        auto* prefs=ShellPreferences::instance();
        prefs->setValue("shell/windows/tileModifier",false);
        prefs->setValue("shell/windows/tileEdges",false);
        prefs->setValue("shell/windows/tileTop",false);
        prefs->setValue("shell/overview/topEdge",false);
        prefs->setValue("shell/windows/titleDoubleClick",0);
        prefs->setValue("shell/desktop/clickWallpaper",0);
        for(const auto& key:QStringList{"search","control","overview","notifications"})
            prefs->setValue("shell/shortcuts/"+key,QString{});
        for(int i=0;i<4;++i) prefs->setValue(QString("shell/corners/%1").arg(i),0);
        HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        QVERIFY(stop);
        std::atomic<int> ready{0};
        std::thread blocker([&] {
            const bool registered=RegisterHotKey(nullptr,0x7f01,MOD_CONTROL|MOD_ALT|MOD_SHIFT|MOD_NOREPEAT,VK_F21);
            ready=registered?1:-1;
            WaitForSingleObject(stop,6000);
            if(registered) UnregisterHotKey(nullptr,0x7f01);
        });
        auto cleanup=qScopeGuard([&]{SetEvent(stop);blocker.join();CloseHandle(stop);});
        QTRY_VERIFY_WITH_TIMEOUT(ready.load()!=0,1000);
        QVERIFY2(ready==1,"Fixture hotkey was already occupied before the conflict test");
        QStringList actions,errors;
        DesktopInput input([&](const QString& action){actions.append(action);},
                           [&](const QString& error){errors.append(error);});
        prefs->setValue("shell/shortcuts/search","Ctrl+Alt+Shift+F21");
        QVERIFY(!errors.isEmpty());
        QVERIFY(!input.m_keys.contains(0x6200));
        prefs->setValue("shell/shortcuts/control","Ctrl+Alt+Shift+F22");
        QVERIFY(input.m_keys.contains(0x6201));
        const int reported=errors.size();
        prefs->setValue("shell/windows/margins",true);
        QCOMPARE(errors.size(),reported);
        QVERIFY(input.m_keys.contains(0x6201));
        MSG message{};message.message=WM_HOTKEY;message.wParam=0x6201;
        qintptr result=1;
        QVERIFY(input.nativeEventFilter({},&message,&result));
        QTRY_COMPARE(actions.size(),1);
        QCOMPARE(actions.first(),QStringLiteral("panel:control"));
        prefs->setValue("shell/shortcuts/control",QString{});
        QVERIFY(!input.nativeEventFilter({},&message,&result));
        prefs->setValue("shell/shortcuts/search",QString{});
        QVERIFY(qApp->property("desktopShortcutErrors").toString().isEmpty());
#endif
    }

    void desktopEdgeGesturesUseDisplayScaleAndSymmetricBounds_data() {
        QTest::addColumn<qreal>("scale");
        for (qreal scale : {1., 1.25, 1.5, 1.75, 2., 3.})
            QTest::newRow(qPrintable(QString::number(scale))) << scale;
    }

    void desktopEdgeGesturesUseDisplayScaleAndSymmetricBounds() {
        QFETCH(qreal, scale);
        using Gesture = DesktopInput::EdgeGesture;
        const int pixels = qRound(14*scale);
        const QVector<QRect> displays{{0,0,1920,1080},{-3840,-1080,3840,2160},{1920,-720,2560,1440}};
        for (const auto& bounds : displays) {
            const int y = bounds.center().y(), x = bounds.center().x();
            const DesktopInput::EdgePolicy sides{true,false,false,false};
            QCOMPARE(DesktopInput::edgeGesture({bounds.left()+pixels-1,y},bounds,scale,sides), Gesture::Left);
            QCOMPARE(DesktopInput::edgeGesture({bounds.left()+pixels,y},bounds,scale,sides), Gesture::None);
            QCOMPARE(DesktopInput::edgeGesture({bounds.right()-pixels+1,y},bounds,scale,sides), Gesture::Right);
            QCOMPARE(DesktopInput::edgeGesture({bounds.right()-pixels,y},bounds,scale,sides), Gesture::None);
            const DesktopInput::EdgePolicy top{false,true,false,false};
            QCOMPARE(DesktopInput::edgeGesture({x,bounds.top()+pixels-1},bounds,scale,top), Gesture::Maximize);
            QCOMPARE(DesktopInput::edgeGesture({x,bounds.top()+pixels},bounds,scale,top), Gesture::None);
            const DesktopInput::EdgePolicy all{true,true,true,true};
            QCOMPARE(DesktopInput::edgeGesture({bounds.left()-1,y},bounds,scale,all), Gesture::None);
            QCOMPARE(DesktopInput::edgeGesture({bounds.right()+1,y},bounds,scale,all), Gesture::None);
            QCOMPARE(DesktopInput::edgeGesture({x,bounds.top()-1},bounds,scale,all), Gesture::None);
            QCOMPARE(DesktopInput::edgeGesture({x,bounds.bottom()+1},bounds,scale,all), Gesture::None);
        }
    }

    void desktopEdgeGesturesKeepCornersAvailableWhenTopActionIsDisabled() {
        using Gesture = DesktopInput::EdgeGesture;
        const QRect bounds(-2560, -500, 2560, 1440);
        const DesktopInput::EdgePolicy sides{true,false,false,false};
        QCOMPARE(DesktopInput::edgeGesture(bounds.topLeft(),bounds,1,sides), Gesture::Left);
        QCOMPARE(DesktopInput::edgeGesture(bounds.topRight(),bounds,1,sides), Gesture::Right);
        QCOMPARE(DesktopInput::edgeGesture(bounds.topLeft(),bounds,1,{}), Gesture::None);
        const DesktopInput::EdgePolicy alt{false,false,true,false};
        QCOMPARE(DesktopInput::edgeGesture(bounds.topLeft(),bounds,1,alt), Gesture::Maximize);
        QCOMPARE(DesktopInput::edgeGesture({bounds.left(),bounds.center().y()},bounds,1,alt), Gesture::Left);
        const DesktopInput::EdgePolicy overview{true,true,true,true};
        QCOMPARE(DesktopInput::edgeGesture(bounds.topLeft(),bounds,1,overview), Gesture::Overview);
        QCOMPARE(DesktopInput::edgeGesture(bounds.topRight(),bounds,1,overview), Gesture::Overview);
        QCOMPARE(DesktopInput::edgeGesture({},QRect{},1,overview), Gesture::None);
        for (qreal scale : {0., -1., qQNaN(), qInf()}) {
            QCOMPARE(DesktopInput::edgeGesture({bounds.left()+13,bounds.center().y()},bounds,scale,sides), Gesture::Left);
            QCOMPARE(DesktopInput::edgeGesture({bounds.left()+14,bounds.center().y()},bounds,scale,sides), Gesture::None);
        }
    }

    void desktopHotCornersUseLogicalMonitorBoundsAndOneShotDwell() {
        const QVector<QRect> monitors={QRect(-1920,0,1920,1080),QRect(0,-300,2560,1440)};
        QCOMPARE(DesktopInput::cornerAt(QPoint(-1920,0),monitors),0);
        QCOMPARE(DesktopInput::cornerAt(QPoint(-1,0),monitors),1);
        QCOMPARE(DesktopInput::cornerAt(QPoint(0,-300),monitors),0);
        QCOMPARE(DesktopInput::cornerAt(QPoint(2559,1139),monitors),3);
        QCOMPARE(DesktopInput::cornerAt(QPoint(-1921,0),monitors),-1);
        QCOMPARE(DesktopInput::cornerAt(QPoint(100,200),monitors),-1);
        auto* prefs=ShellPreferences::instance();
        for(const auto& key:QStringList{"search","control","overview","notifications"})
            prefs->setValue("shell/shortcuts/"+key,QString{});
        prefs->setValue("shell/windows/tileModifier",false);
        prefs->setValue("shell/windows/tileEdges",false);
        prefs->setValue("shell/windows/tileTop",false);
        prefs->setValue("shell/overview/topEdge",false);
        prefs->setValue("shell/windows/titleDoubleClick",0);
        prefs->setValue("shell/desktop/clickWallpaper",0);
        for(int i=0;i<4;++i) prefs->setValue(QString("shell/corners/%1").arg(i),0);
        QStringList invoked;
        DesktopInput input([&](const QString& action){invoked.append(action);},[](const QString&){});
        prefs->setValue("shell/corners/0",1);input.m_corners.stop();
        input.trackCorner(0);input.trackCorner(0);QVERIFY(invoked.isEmpty());
        QTest::qWait(370);input.trackCorner(0);
        QTRY_COMPARE(invoked.size(),1);
        QCOMPARE(invoked.first(),QStringLiteral("search"));
        for(int i=0;i<8;++i) input.trackCorner(0);
        QTest::qWait(30);QCOMPARE(invoked.size(),1);
        input.trackCorner(-1);input.trackCorner(0);
        QTest::qWait(370);input.trackCorner(0);
        QTest::qWait(30);QCOMPARE(invoked.size(),1);
        prefs->setValue("shell/corners/0",0);
    }


    void desktopPeripheralIdentityRequiresBluetoothProtocolAndExactAddress() {
        const QString classic = "{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}";
        const QString le = "{bb7bb05e-5972-42b5-94fc-76eaa7084d49}";
        QCOMPARE(PowerDevices::normalizedBluetoothAddress("A1:B2:C3:D4:E5:F6"), QString("a1b2c3d4e5f6"));
        QCOMPARE(PowerDevices::normalizedBluetoothAddress("00-00-00-00-00-42"), QString("000000000042"));
        QCOMPARE(PowerDevices::normalizedBluetoothAddress("42"), QString("000000000042"));
        for (const auto& invalid : QStringList{"", "000000000000", "1:2:3:4:5:6", "aabb:ccdd:eeff", "not-a-device", "1234567890123"})
            QVERIFY(PowerDevices::normalizedBluetoothAddress(invalid).isEmpty());
        QCOMPARE(PowerDevices::bluetoothAddressForDevice(classic, "A1:B2:C3:D4:E5:F6", {}), QString("a1b2c3d4e5f6"));
        QCOMPARE(PowerDevices::bluetoothAddressForDevice(le, "a1b2c3d4e5f6", {}), QString("a1b2c3d4e5f6"));
        QCOMPARE(PowerDevices::bluetoothAddressForDevice({}, {}, "BTHENUM\\DEV_A1B2C3D4E5F6\\instance"), QString("a1b2c3d4e5f6"));
        QCOMPARE(PowerDevices::bluetoothAddressForDevice({}, {}, "bthle\\dev_000000000042\\instance"), QString("000000000042"));
        QVERIFY(PowerDevices::bluetoothAddressForDevice("{0407d24e-53de-4c9a-9ba1-9ced54641188}", "A1:B2:C3:D4:E5:F6", {}).isEmpty());
        QVERIFY(PowerDevices::bluetoothAddressForDevice({}, {}, "USB\\DEV_A1B2C3D4E5F6\\instance").isEmpty());
        QVERIFY(PowerDevices::bluetoothAddressForDevice({}, {}, "BTHENUM\\DEV_A1B2C3D4E5F600\\instance").isEmpty());
    }

    void desktopPeripheralReadingsKeepSameNamesSeparateAndRejectAmbiguousPower() {
        using PowerDevices::Device;
        QVector<Device> readings{
            {"Headphones", 78, 3, "container:a", "A1:B2:C3:D4:E5:F6", false},
            {"Headphones", -1, 3, "native:a", "a1b2c3d4e5f6", true},
            {"Headphones", 20, 3, "container:b", "000000000042", true},
            {"Headphones Pro", 31, 3, "container:c", {}, true},
            {"Headphones", 101, 3, "container:d", {}, true},
            {"Offline", 50, 3, "container:offline", {}, false}};
        const auto merged = PowerDevices::mergeDeviceReadings(readings, 64);
        QCOMPARE(merged.size(), 4);
        QCOMPARE(merged[0].level, 78);
        QVERIFY(merged[0].connected);
        QCOMPARE(merged[1].level, 20);
        QCOMPARE(merged[2].name, QString("Headphones Pro"));
        QCOMPARE(merged[3].level, -1);
        const auto all = PowerDevices::mergeDeviceReadings(readings, 64, false);
        QCOMPARE(all.size(), 5);
        QCOMPARE(all.last().name, QString("Offline"));
        QVERIFY(!all.last().connected);
        readings.append({"Same physical device", 10, 3, "another-node", "a1b2c3d4e5f6", true});
        readings.append({"Same physical device", 78, 3, "third-node", "a1b2c3d4e5f6", true});
        QCOMPARE(PowerDevices::mergeDeviceReadings(readings, 64)[0].level, -1);
        QCOMPARE(PowerDevices::mergeDeviceReadings(readings, 2).size(), 2);
        QVERIFY(PowerDevices::mergeDeviceReadings(readings, 0).isEmpty());
        QCOMPARE(PowerDevices::mergeDeviceReadings({{"Same", 20, 3}, {"Same", 30, 3}}, 64).size(), 2);
    }

    void desktopPeripheralSnapshotsShareBackgroundWorkAndBoundLifetime() {
        auto gate = std::make_shared<QSemaphore>();
        auto calls = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(20); });
        PowerDevices::DeviceSnapshotCache cache([gate, calls] {
            const int call = ++*calls;
            gate->tryAcquire(1, 5000);
            return QVector<PowerDevices::Device>{{QString::number(call), 82, 3, "stable"}};
        });
        QElapsedTimer elapsed; elapsed.start();
        const auto first = cache.request();
        for (int i = 0; i < 20; ++i) cache.request();
        QVERIFY(elapsed.nsecsElapsed()/1e6 < 30);
        QTRY_COMPARE(calls->load(), 1);
        QVERIFY(!first.isFinished());
        QFutureWatcher<QVector<PowerDevices::Device>> a, b;
        QSignalSpy readyA(&a, &QFutureWatcherBase::finished), readyB(&b, &QFutureWatcherBase::finished);
        a.setFuture(first); b.setFuture(cache.request());
        gate->release();
        QTRY_COMPARE(readyA.size(), 1);
        QTRY_COMPARE(readyB.size(), 1);
        QCOMPARE(a.result(), b.result());
        QCOMPARE(cache.request().result().first().level, 82);
        QCOMPARE(calls->load(), 1);
        const auto second = cache.request(0);
        QTRY_COMPARE(calls->load(), 2);
        for (int i = 0; i < 20; ++i) cache.request(0);
        gate->release();
        QTRY_COMPARE(calls->load(), 3);
        QVERIFY(!second.isFinished()); // Never publish the invalidated second read.
        const auto third = cache.request();
        gate->release();
        QTRY_VERIFY(second.isFinished());
        QTRY_VERIFY(third.isFinished());
        QCOMPARE(second.result().first().name, QString("3"));
        QCOMPARE(cache.request().result().first().name, QString("3"));
        QCOMPARE(calls->load(), 3);
        QFuture<QVector<PowerDevices::Device>> retained;
        {
            PowerDevices::DeviceSnapshotCache temporary([gate] {
                gate->tryAcquire(1, 5000);
                return QVector<PowerDevices::Device>{{"Survived", 40, 3}};
            });
            retained = temporary.request();
        }
        gate->release();
        QTRY_VERIFY(retained.isFinished());
        QCOMPARE(retained.result().first().name, QString("Survived"));
        PowerDevices::DeviceSnapshotCache bounded([] {
            QVector<PowerDevices::Device> list;
            for (int i = 0; i < 100; ++i) list.append({QString::number(i), 20, 3, QString::number(i)});
            return list;
        });
        auto boundedRead = bounded.request();
        QTRY_VERIFY(boundedRead.isFinished());
        QCOMPARE(boundedRead.result().size(), 64);
        PowerDevices::DeviceSnapshotCache failing([]() -> QVector<PowerDevices::Device> { throw 1; });
        auto failed = failing.request(); QTRY_VERIFY(failed.isFinished());
        QVERIFY(failed.result().isEmpty());
    }

    void desktopBluetoothPowerMergePreservesIdentityConnectionsAndUnknowns() {
        SystemControlSnapshot state;
        state.bluetoothOn = true;
        state.devices = {{"a1b2c3d4e5f6", "Headphones", true},
                         {"000000000042", "Headphones", false},
                         {"000000000043", "Headphones Pro", true}};
        const QVector<PowerDevices::Device> power{
            {"Headphones", 0, 3, "a", "a1b2c3d4e5f6"},
            {"Headphones", 65, 3, "b", "000000000042"},
            {"Headphones Pro", 101, 3, "c", "000000000043"},
            {"LE Keyboard", 90, 2, "d", "000000000044"},
            {"Headphones Pro", 88, 3, "unrelated-no-address"},
            {"Paired BLE", 66, 4, "paired", "000000000045", false, true},
            {"Not paired or connected", 66, 4, "unpaired", "000000000046", false, false}};
        state.mergeDevicePower(power);
        QCOMPARE(state.devices.size(), 5);
        QCOMPARE(state.devices[4].name, QString("Paired BLE"));
        QVERIFY(!state.devices[4].connected);
        QCOMPARE(state.devices[4].battery, -1);
        QCOMPARE(state.devices[0].battery, 0);
        QCOMPARE(state.devices[1].battery, -1);
        QVERIFY(!state.devices[1].connected);
        QCOMPARE(state.devices[2].battery, -1);
        QCOMPARE(state.devices[3].name, QString("LE Keyboard"));
        QCOMPARE(state.devices[3].battery, 90);
        QVERIFY(state.devices[3].fromPowerSnapshot);
        state.mergeDevicePower({});
        QCOMPARE(state.devices.size(), 3);
        QCOMPARE(state.devices[0].battery, -1);
        state.bluetoothOn = false;
        state.mergeDevicePower(power);
        QCOMPARE(state.devices.size(), 3);
        for (const auto& device : state.devices) QCOMPARE(device.battery, -1);
    }

    void desktopBluetoothPowerReadsNeverDelayVolumeOrReviveAfterRadioOff() {
        auto gate = std::make_shared<QSemaphore>();
        auto calls = std::make_shared<std::atomic<int>>(0);
        auto radio = std::make_shared<std::atomic<bool>>(true);
        auto volume = std::make_shared<std::atomic<int>>(40);
        auto release = qScopeGuard([gate] { gate->release(20); });
        PowerDevices::DeviceSnapshotCache cache([gate, calls] {
            ++*calls;
            gate->tryAcquire(1, 5000);
            return QVector<PowerDevices::Device>{{"Headphones", 84, 3, "device", "a1b2c3d4e5f6"}};
        });
        SystemControls system(nullptr, [radio, volume](auto command, const auto& argument) {
            if (command == SystemControls::Command::Volume) *volume = argument.toInt();
            if (command == SystemControls::Command::Bluetooth) *radio = argument.toBool();
            SystemControlSnapshot state;
            state.audioAvailable = true; state.volume = *volume;
            state.bluetoothAvailable = true; state.bluetoothOn = *radio;
            state.devices = {{"a1b2c3d4e5f6", "Headphones", bool(*radio)}};
            return state;
        }, [&cache](int age) { return cache.request(age); });
        system.request();
        QTRY_VERIFY(system.snapshot().initialized);
        QCOMPARE(calls->load(), 0); // No peripheral scan until Bluetooth details need it.
        system.setDetailsVisible(true, "bluetooth");
        QTRY_COMPARE(calls->load(), 1);
        const auto first = cache.request();
        QElapsedTimer elapsed; elapsed.start();
        system.request(SystemControls::Command::Volume, 67);
        QTRY_COMPARE_WITH_TIMEOUT(system.snapshot().volume, 67, 1000);
        QVERIFY(elapsed.elapsed() < 1000);
        QVERIFY(!first.isFinished());
        system.request(SystemControls::Command::Bluetooth, false);
        QTRY_VERIFY(!system.snapshot().bluetoothOn);
        gate->release(); QTRY_VERIFY(first.isFinished());
        QTest::qWait(60);
        QVERIFY(!system.snapshot().bluetoothOn);
        QCOMPARE(system.snapshot().devices.first().battery, -1);
        system.request(SystemControls::Command::Bluetooth, true);
        QTRY_COMPARE(calls->load(), 2);
        gate->release();
        QTRY_COMPARE(system.snapshot().devices.first().battery, 84);
        system.setDetailsVisible(false);
        const int count = calls->load();
        system.request(SystemControls::Command::Volume, 68);
        QTRY_COMPARE(system.snapshot().volume, 68);
        QCOMPARE(system.snapshot().devices.first().battery, 84);
        QCOMPARE(calls->load(), count);
    }

    void desktopBluetoothRapidRadioChangesRejectOlderPowerAndDestroySafely() {
        auto gate = std::make_shared<QSemaphore>();
        auto calls = std::make_shared<std::atomic<int>>(0);
        auto radio = std::make_shared<std::atomic<bool>>(true);
        auto release = qScopeGuard([gate] { gate->release(20); });
        PowerDevices::DeviceSnapshotCache cache([gate, calls] {
            const int round = ++*calls;
            gate->tryAcquire(1, 5000);
            return QVector<PowerDevices::Device>{{"Headphones", round == 1 ? 30 : 90, 3,
                                                  "device", "a1b2c3d4e5f6"}};
        });
        auto backend = [radio](auto command, const auto& argument) {
            if (command == SystemControls::Command::Bluetooth) *radio = argument.toBool();
            SystemControlSnapshot state;
            state.bluetoothAvailable = true; state.bluetoothOn = *radio;
            state.devices = {{"a1b2c3d4e5f6", "Headphones", bool(*radio)}};
            return state;
        };
        auto system = std::make_unique<SystemControls>(nullptr, backend,
            [&cache](int age) { return cache.request(age); });
        system->setDetailsVisible(true, "bluetooth");
        QTRY_COMPARE(calls->load(), 1);
        system->request(SystemControls::Command::Bluetooth, false);
        QTRY_VERIFY(!system->snapshot().bluetoothOn);
        system->request(SystemControls::Command::Bluetooth, true);
        QTRY_VERIFY(system->snapshot().bluetoothOn);
        gate->release(); // Completes the now-stale 30% snapshot.
        QTRY_COMPARE(calls->load(), 2);
        QCOMPARE(system->snapshot().devices.first().battery, -1);
        gate->release();
        QTRY_COMPARE(system->snapshot().devices.first().battery, 90);
        // Also reject data when the radio changes outside our command queue.
        *radio = false; system->request();
        QTRY_VERIFY(!system->snapshot().bluetoothOn);
        QCOMPARE(system->snapshot().devices.first().battery, -1);
        *radio = true; system->request();
        QTRY_COMPARE(calls->load(), 3);
        QCOMPARE(system->snapshot().devices.first().battery, -1);
        QElapsedTimer closed; closed.start();
        system.reset(); // An unrelated device read must not block owner destruction.
        QVERIFY(closed.elapsed() < 100);
        gate->release();
        auto surviving = cache.request();
        QTRY_VERIFY(surviving.isFinished());
        QCOMPARE(surviving.result().first().level, 90);
    }

    void desktopPeripheralReadOnlySnapshotIsSharedAndKeepsUiResponsive() {
        QElapsedTimer elapsed; elapsed.start();
        QFutureWatcher<QVector<PowerDevices::Device>> first, second;
        first.setFuture(PowerDevices::requestDeviceSnapshot());
        second.setFuture(PowerDevices::requestDeviceSnapshot());
        const double submittedMs = elapsed.nsecsElapsed()/1e6;
        QVERIFY(submittedMs < 30);
        int heartbeats = 0;
        QTimer heartbeat;
        heartbeat.setInterval(10);
        connect(&heartbeat, &QTimer::timeout, this, [&] { ++heartbeats; });
        heartbeat.start();
        QTRY_VERIFY_WITH_TIMEOUT(first.isFinished(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(second.isFinished(), 20000);
        heartbeat.stop();
        QCOMPARE(first.result(), second.result());
        QVERIFY(first.result().size() <= 64);
        int known = 0, connected = 0, paired = 0, addressed = 0;
        for (const auto& device : first.result()) {
            QVERIFY(device.level >= -1 && device.level <= 100);
            QVERIFY(!device.name.trimmed().isEmpty());
            known += device.level >= 0;
            connected += device.connected;
            paired += device.paired;
            addressed += !device.bluetoothAddress.isEmpty();
            if (!device.bluetoothAddress.isEmpty())
                QCOMPARE(device.bluetoothAddress, PowerDevices::normalizedBluetoothAddress(device.bluetoothAddress));
        }
        if (elapsed.elapsed() >= 100) QVERIFY(heartbeats >= 3);
        const QJsonObject evidence{{"submittedMs", submittedMs}, {"completedMs", elapsed.elapsed()},
            {"heartbeats", heartbeats}, {"devices", first.result().size()}, {"knownLevels", known},
            {"connected", connected}, {"paired", paired}, {"bluetoothAddresses", addressed},
            {"sharedResultIdentical", first.result() == second.result()}, {"readOnly", true}};
        QFile report("material-analysis/desktop-peripheral-readonly.json");
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write(QJsonDocument(evidence).toJson());
        qInfo() << "peripheral_readonly" << evidence;
    }

    void desktopControlBluetoothBatteryAndAsyncListResizeStayContinuous() {
        auto count = std::make_shared<std::atomic<int>>(1);
        SystemControls system(nullptr, [count](auto, const auto&) {
            SystemControlSnapshot state;
            state.bluetoothAvailable = state.bluetoothOn = true;
            for (int i = 0; i < *count; ++i)
                state.devices.append({QString::number(i+1), QString("Headphones %1").arg(i), true, i == 0 ? 78 : -1});
            return state;
        });
        ControlCenter center(&system, [](const QString&) {});
        center.setDismissOnOutside(false);
        center.open("bluetooth", {}, QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        QTRY_COMPARE(center.transitionProgress(), 1.);
        QTRY_COMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
        system.setDetailsVisible(false);
        const int objectCount = center.m_objects.size();
        center.grabFramebuffer();
        bool batteryVisible = false;
        for (const auto& hit : center.m_hits)
            if (hit.id == "Headphones 0") batteryVisible = hit.label.contains("78%");
        QVERIFY(batteryVisible);
        const qreal initialHeight = center.m_destination.height();
        *count = 4; system.request();
        QTRY_COMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Running);
        center.m_heightAnimation.pause();
        center.m_heightAnimation.setCurrentTime(60);
        const qreal midway = center.m_destination.height();
        QVERIFY(midway > initialHeight);
        qreal retargeted = -1;
        connect(&system, &SystemControls::changed, &center, [&] { retargeted = center.m_destination.height(); });
        *count = 2; system.request();
        QTRY_VERIFY(retargeted > 0);
        QVERIFY(qAbs(retargeted - midway) < .001);
        QTRY_COMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
        QCOMPARE(center.m_destination.height(), center.detailHeight("bluetooth"));
        QCOMPARE(center.m_objects.size(), objectCount);
        const auto image = center.grabFramebuffer();
        QVERIFY(image.save("artifacts/desktop-bluetooth-device-power.png"));
        *count = 5; system.request();
        QTRY_COMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Running);
        center.m_heightAnimation.pause(); center.m_heightAnimation.setCurrentTime(45);
        const QRectF beforeBack = center.m_current;
        center.back();
        QCOMPARE(center.m_current, beforeBack);
        QTRY_VERIFY(center.detail().isEmpty());
        center.hide();
        QCOMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
        const auto revision = center.frameRevision(); QTest::qWait(80);
        QCOMPARE(center.frameRevision(), revision);
    }

    void desktopControlAsyncListGrowthKeepsAllRowsReachable_data() {
        QTest::addColumn<QString>("control");
        QTest::newRow("wifi") << QString("wifi");
        QTest::newRow("bluetooth") << QString("bluetooth");
    }

    void desktopControlAsyncListGrowthKeepsAllRowsReachable() {
        QFETCH(QString, control);
        ShellPreferences::instance()->setValue("shell/motion", false);
        auto count = std::make_shared<std::atomic<int>>(0);
        SystemControls system(nullptr, [count](auto, const auto&) {
            SystemControlSnapshot state;
            state.bluetoothAvailable = state.bluetoothOn = state.wifiAvailable = state.wifiOn = true;
            for (int i = 0; i < *count; ++i) {
                state.devices.append({QString::number(i+1), QString("Device %1").arg(i), true});
                state.networks.append({QString("Network %1").arg(i), "profile", 70, true});
            }
            return state;
        });
        ControlCenter center(&system, [](const QString&) {});
        center.setDismissOnOutside(false);
        center.open(control, {}, QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        QTRY_COMPARE(center.transitionProgress(), 1.);
        system.setDetailsVisible(false);
        const qreal compact = center.m_destination.height();
        *count = 35; system.request();
        QTRY_COMPARE(system.snapshot().devices.size(), 35);
        QCOMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
        QCOMPARE(center.m_destination.height(), center.detailHeight(control));
        QVERIFY(center.m_destination.height() > compact);
        center.grabFramebuffer();
        QVERIFY(center.m_detailScrollMaximum > 0);
        for (int i = 0; i < 12; ++i) QTest::keyClick(&center, Qt::Key_PageDown);
        center.grabFramebuffer();
        const QString last = control == "wifi" ? "Network 34" : "Device 34";
        bool visible = false;
        for (const auto& hit : center.m_hits)
            if (hit.id == last) {
                visible = true;
                QVERIFY(center.rect().contains(hit.rect.toAlignedRect()));
                for (const auto &footer : center.m_hits)
                    if (footer.id == "nativeSettings")
                        QVERIFY(hit.rect.bottom() <= footer.rect.top());
            }
        QVERIFY(visible);
        *count = 0; system.request();
        QTRY_COMPARE(system.snapshot().devices.size(), 0);
        QCOMPARE(center.m_destination.height(), compact);
        center.grabFramebuffer();
        QCOMPARE(center.m_detailScrollMaximum, 0);
        QCOMPARE(center.m_detailScroll, 0);
        QCOMPARE(center.m_current, center.m_destination);
        center.hide();
        QCOMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
    }

    void desktopControlMotionSettingFinalizesZeroAndRunningTransitions() {
        auto count = std::make_shared<std::atomic<int>>(1);
        SystemControls system(nullptr, [count](auto, const auto&) {
            SystemControlSnapshot state;
            state.wifiAvailable = state.wifiOn = true;
            state.bluetoothAvailable = state.bluetoothOn = true;
            state.audioAvailable = state.brightnessAvailable = true;
            for (int i = 0; i < *count; ++i) state.devices.append({QString::number(i+1), QString::number(i), true});
            return state;
        });
        ControlCenter center(&system, [](const QString&) {});
        center.setDismissOnOutside(false);
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", false);
        center.open("control", {}, QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        for (const auto& control : QStringList{"bluetooth", "wifi", "sound", "display"}) {
            center.openDetail(control);
            QCOMPARE(center.detail(), control);
            QCOMPARE(center.transitionProgress(), 1.);
            QCOMPARE(center.m_animation.state(), QAbstractAnimation::Stopped);
            QVERIFY(center.desktopCaptureEnabled());
            QCOMPARE(center.m_current, center.m_destination);
            center.grabFramebuffer();
            bool back = false;
            for (const auto& hit : center.m_hits) back |= hit.id == "controlBack";
            QVERIFY(!back);
            center.back();
            QVERIFY(center.detail().isEmpty());
            QCOMPARE(center.transitionProgress(), 0.);
            QCOMPARE(center.m_animation.state(), QAbstractAnimation::Stopped);
            QVERIFY(center.desktopCaptureEnabled());
        }
        prefs->setValue("shell/motion", true);
        center.openDetail("bluetooth");
        center.m_animation.pause();
        center.m_animation.setCurrentTime(90);
        QVERIFY(center.transitionProgress() > 0 && center.transitionProgress() < 1);
        prefs->setValue("shell/motion", false);
        QCOMPARE(center.transitionProgress(), 1.);
        QCOMPARE(center.detail(), QString("bluetooth"));
        QVERIFY(center.desktopCaptureEnabled());
        system.setDetailsVisible(false);
        prefs->setValue("shell/motion", true);
        *count = 5; system.request();
        QTRY_COMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Running);
        center.m_heightAnimation.pause();
        center.m_heightAnimation.setCurrentTime(50);
        prefs->setValue("shell/motion", false);
        QCOMPARE(center.m_destination.height(), center.detailHeight("bluetooth"));
        QCOMPARE(center.m_heightAnimation.state(), QAbstractAnimation::Stopped);
        prefs->setValue("shell/motion", true);
        center.back();
        center.m_animation.pause();
        center.m_animation.setCurrentTime(80);
        prefs->setValue("shell/motion", false);
        QVERIFY(center.detail().isEmpty());
        QCOMPARE(center.transitionProgress(), 0.);
        QVERIFY(center.desktopCaptureEnabled());
        center.hide();
    }

    void desktopWifiPermissionErrorsDoNotPretendToBeDisconnected() {
        SystemControlSnapshot state;
        QCOMPARE(state.wifiStatus(),QStringLiteral("不可用"));
        state.wifiAvailable=true;state.wifiOn=true;
        QCOMPARE(state.wifiStatus(),QStringLiteral("未连接"));
        state.networkError="Access denied";
        QCOMPARE(state.wifiStatus(),QStringLiteral("状态受限"));
        state.wifiConnectionKnown = true;
        QCOMPARE(state.wifiStatus(), QStringLiteral("未连接"));
        state.wifiConnected=true;
        QCOMPARE(state.wifiStatus(),QStringLiteral("已连接"));
        state.wifiName="Actual network";
        QCOMPARE(state.wifiStatus(),QStringLiteral("Actual network"));
        state.wifiOn=false;
        QCOMPARE(state.wifiStatus(),QStringLiteral("关闭"));
    }

    void desktopSystemReadOnlySnapshotKeepsRequestOffUiThread() {
        SystemControls system;
        if (auto *screen = QGuiApplication::primaryScreen())
            system.m_brightnessScreen = screen->name();
        QElapsedTimer elapsed;elapsed.start();
        system.request();
        const double submissionMs=elapsed.nsecsElapsed()/1e6;
        QVERIFY(submissionMs<30);
        QTRY_VERIFY_WITH_TIMEOUT(system.snapshot().initialized,15000);
        const auto& state=system.snapshot();
        QVERIFY(state.volume>=0&&state.volume<=100);
        QVERIFY(state.brightness>=0&&state.brightness<=100);
        QVERIFY(state.battery>=-1&&state.battery<=100);
        const QJsonObject capability{
            {"audioAvailable",state.audioAvailable},{"wifiAvailable",state.wifiAvailable},
            {"bluetoothAvailable",state.bluetoothAvailable},{"brightnessAvailable",state.brightnessAvailable},
            {"hasBattery",state.hasBattery},{"audioError",!state.audioError.isEmpty()},
            {"wifiError",!state.networkError.isEmpty()},{"bluetoothError",!state.bluetoothError.isEmpty()},
            {"displayError",!state.displayError.isEmpty()},{"submissionMs",submissionMs},
            {"completedMs",elapsed.elapsed()}};
        QFile report("material-analysis/desktop-system-capabilities.json");
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write(QJsonDocument(capability).toJson());
        qInfo()<<"system_readonly_submit_ms"<<submissionMs<<"completed_ms"<<elapsed.elapsed()
               <<"audio"<<state.audioAvailable<<"wifi"<<state.wifiAvailable
               <<"bluetooth"<<state.bluetoothAvailable<<"brightness"<<state.brightnessAvailable;
#ifdef Q_OS_WIN
        system.setDetailsVisible(true, "display", QStringLiteral("missing-brightness-display"));
        QTRY_VERIFY_WITH_TIMEOUT(!system.snapshot().displayError.isEmpty(), 15000);
        QVERIFY(!system.snapshot().brightnessAvailable);
        QVERIFY(system.snapshot().brightnessId.isEmpty());
        qInfo() << "brightness_unknown_screen_disabled";
#endif
        system.setDetailsVisible(false);
    }

    void desktopMigrationCopiesNestedDataWithoutOverwriting() {
        QTemporaryDir before,after;QVERIFY(before.isValid());QVERIFY(after.isValid());
        QDir().mkpath(before.filePath("assets"));QDir().mkpath(before.filePath("logs"));
        const auto save=[](const QString& path,const QByteArray& bytes){QFile file(path);if(!file.open(QIODevice::WriteOnly))return false;return file.write(bytes)==bytes.size();};
        QVERIFY(save(before.filePath("widgets.json"),"old-layout"));QVERIFY(save(before.filePath("custom-widgets.json"),"definitions"));QVERIFY(save(before.filePath("assets/photo.bin"),"asset-content"));QVERIFY(save(before.filePath("logs/render.txt"),"transient"));QVERIFY(save(after.filePath("widgets.json"),"new-layout"));
        QString error;QVERIFY2(DesktopBranding::copyConfiguration(before.path(),after.path(),&error),qPrintable(error));
        QFile layout(after.filePath("widgets.json"));QVERIFY(layout.open(QIODevice::ReadOnly));QCOMPARE(layout.readAll(),QByteArray("new-layout"));
        QFile asset(after.filePath("assets/photo.bin"));QVERIFY(asset.open(QIODevice::ReadOnly));QCOMPARE(asset.readAll(),QByteArray("asset-content"));QVERIFY(QFileInfo::exists(before.filePath("widgets.json")));QVERIFY(!QFileInfo::exists(after.filePath("logs/render.txt")));
        QVERIFY(DesktopBranding::copyConfiguration(before.path(),after.path(),&error));
    }

    void desktopPreferencesPersistExternalChangesAndDefaults() {
        auto* prefs=ShellPreferences::instance();QSet<QString> keys;
        for(const auto& row:ShellPreferences::schema()){QVERIFY2(!keys.contains(row.key),qPrintable(row.key));keys.insert(row.key);QVERIFY(!row.label.isEmpty());QVERIFY(!row.page.isEmpty());if(row.kind==ShellSetting::Choice)QVERIFY(row.initial.toInt()<row.choices.size());}
        QVERIFY(keys.size()>70);QVERIFY(prefs->value("shell/dock/enabled").toBool());
        QVERIFY(prefs->setValue("shell/dock/enabled",false));QVERIFY(!AppSettings().value("shell/dock/enabled").toBool());prefs->reload();QVERIFY(!prefs->value("shell/dock/enabled").toBool());
        {AppSettings external;external.setValue("shell/dock/size",79);QVERIFY(external.sync());}prefs->reload();QCOMPARE(prefs->value("shell/dock/size").toInt(),79);
        prefs->restoreGroup("shell/dock/");QCOMPARE(prefs->value("shell/dock/size").toInt(),32);
    }

    void desktopCatalogFiltersCategoriesAndMultiwordQueries() {
        QTemporaryDir directory;QVERIFY(directory.isValid());for(const QString& name:QStringList{"Visual Studio Code.lnk","微信.lnk","Microsoft Edge.lnk"}){QVERIFY(QFile::link(QCoreApplication::applicationFilePath(),directory.filePath(name)));}
        const auto result=ApplicationCatalog::scan({directory.path()});QCOMPARE(result.size(),3);ApplicationCatalog catalog(nullptr,false);catalog.m_apps=result;
        QCOMPARE(catalog.search("studio code").size(),1);QCOMPARE(catalog.search("微信","社交").size(),1);QCOMPARE(catalog.search("edge","社交").size(),0);QCOMPARE(catalog.search("",{},2).size(),2);
        for(const auto& app:result){QVERIFY(!app.icon.isNull());QVERIFY(QFileInfo::exists(app.id));}
        QCOMPARE(ApplicationCatalog::categoryFor("Visual Studio Code"),QStringLiteral("开发者工具"));
    }

    void desktopDockPinsMovesMagnifiesAndTogglesIndependently() {
        auto* prefs=ShellPreferences::instance();prefs->setValue("shell/dock/enabled",false);prefs->setValue("shell/bar/enabled",false);prefs->setValue("shell/dock/pins",QStringList{"builtin:finder","builtin:launchpad","builtin:settings"});
        ApplicationCatalog catalog(nullptr,false);WindowModel windows(nullptr,false);SystemControls system(nullptr,[](auto,const auto&){return SystemControlSnapshot{};});
        DockWindow dock(&catalog,&windows,[](const QString&){});MenuBarWindow bar(&catalog,&windows,&system,[](const QString&){});QVERIFY(!dock.isVisible());QVERIFY(!bar.isVisible());
        dock.pin("builtin:settings",0);QCOMPARE(dock.pinned().first(),QStringLiteral("builtin:settings"));dock.unpin("builtin:launchpad");QVERIFY(!dock.pinned().contains("builtin:launchpad"));dock.pin("builtin:launchpad",1);
        prefs->setValue("shell/dock/enabled",true);QVERIFY(QTest::qWaitForWindowExposed(&dock));QVERIFY(!bar.isVisible());
        const qreal before=dock.itemRect(1).width();QMouseEvent hover(QEvent::MouseMove,dock.itemRect(1).center(),dock.mapToGlobal(dock.itemRect(1).center().toPoint()),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QCoreApplication::sendEvent(&dock,&hover);QTest::qWait(240);QVERIFY2(dock.itemRect(1).width()>before*1.10,qPrintable(QString("before=%1 after=%2 pointer=%3,%4 base=%5").arg(before).arg(dock.itemRect(1).width()).arg(dock.m_pointer.x()).arg(dock.m_pointer.y()).arg(dock.m_base)));
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(&dock,&leave);QTRY_VERIFY(qAbs(dock.itemRect(1).width()-before)<1.);
        prefs->setValue("shell/dock/position",1);QVERIFY(dock.height()>dock.width());prefs->setValue("shell/bar/enabled",true);QVERIFY(bar.isVisible());prefs->setValue("shell/dock/enabled",false);QVERIFY(!dock.isVisible());QVERIFY(bar.isVisible());
    }

    void desktopDockShelfRadiusFollowsNativeTileSizeThresholds() {
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/motion", false));
        QVERIFY(prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"}));
        ApplicationCatalog catalog(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&catalog, &windows, [](const QString &) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));

        struct SizeAndRadius { int size; float radius; };
        const SizeAndRadius cases[] = {{31, 12}, {32, 15}, {47, 15}, {48, 22},
                                       {63, 22}, {64, 28}};
        for (int edge : {0, 1, 2}) {
            QVERIFY(prefs->setValue("shell/dock/position", edge));
            for (const auto &entry : cases) {
                QVERIFY(prefs->setValue("shell/dock/size", entry.size));
                QCOMPARE(dock.m_base, qreal(entry.size));
                QCOMPARE(dock.m_objects[0].cornerRadius, entry.radius);
            }
        }
    }

    void desktopPanelsIgnoreDismissalsFromPreviousPresentation() {
        ShellSurface panel("desktopPanelDismissFixture");
        panel.setDismissOnOutside(true);
        const QRect bounds(90, 90, 220, 160);
        panel.present(bounds);
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        panel.setDesktopCaptureEnabled(false);
        QVERIFY(!panel.isActiveWindow());
        QEvent previous(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&panel, &previous);
        panel.present(bounds.translated(15, 0));
        panel.setDesktopCaptureEnabled(false);
        QTest::qWait(35);
        QVERIFY2(panel.isVisible(), "A queued dismissal closed a newer panel presentation");
        QEvent current(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&panel, &current);
        QTRY_VERIFY(!panel.isVisible());
        panel.present(bounds);
        QEvent cancelled(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&panel, &cancelled);
        panel.setDismissOnOutside(false);
        QEvent ignored(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&panel, &ignored);
        QTest::qWait(35);
        QVERIFY(panel.isVisible());
        panel.setDismissOnOutside(true);
        QMouseEvent outside(QEvent::MouseButtonPress, QPointF(-20, -20),
                            panel.mapToGlobal(QPoint(-20, -20)), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&panel, &outside);
        QTRY_VERIFY(!panel.isVisible());
    }

    void desktopFinderBarKeepsControlCenterAnchoredWhenChangingViews() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/wifi", 1);
        prefs->setValue("shell/motion", false);
        DesktopController desktop(nullptr, false);
        auto *bar = desktop.menuBar();
        QVERIFY(QTest::qWaitForWindowExposed(bar));
        QVERIFY(!bar->m_objects[0].visible);
        QVERIFY(!bar->desktopCaptureEnabled());
        bar->grabFramebuffer();
        const auto barFrame = bar->surfaceSnapshot(true);
        QVERIFY(!barFrame.isNull());
        QCOMPARE(barFrame.pixelColor(barFrame.width() / 2, 0).alpha(), 0);
        const auto controlButton = bar->anchorFor("control");
        const auto clickBar = [bar](const QRect &anchor) {
            QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->mapFromGlobal(anchor.center()));
        };
        clickBar(controlButton);
        ControlCenter *center = nullptr;
        for (auto *window : QApplication::topLevelWidgets())
            if ((center = dynamic_cast<ControlCenter *>(window)))
                break;
        QVERIFY(center);
        QVERIFY(center->isVisible());
        QVERIFY(center->detail().isEmpty());
        QCOMPARE(center->geometry().top(), controlButton.bottom() + 1
                 + qRound(ShellAppearance::number("control.anchorGap")));
        QCOMPARE(center->geometry().right(), bar->targetScreen()->availableGeometry().right()
                 - qRound(ShellAppearance::number("control.screenMargin")));
        const QPoint anchored = center->geometry().topRight();

        const auto wifiButton = bar->anchorFor("wifi");
        QVERIFY(wifiButton != controlButton);
        clickBar(wifiButton);
        QCOMPARE(center->detail(), QStringLiteral("wifi"));
        QCOMPARE(center->transitionProgress(), 1.);
        const QPoint wifiAnchor = center->geometry().topRight();
        QCOMPARE(wifiAnchor.y(), wifiButton.bottom() + 1 + qRound(ShellAppearance::number("control.anchorGap")));
        QVERIFY(wifiAnchor.x() < anchored.x());
        prefs->setValue("shell/controls/hidden", QStringList());
        QCOMPARE(center->geometry().topRight(), wifiAnchor);
        center->back();
        QCOMPARE(center->geometry().topRight(), anchored);
        QVERIFY(center->detail().isEmpty());
        QVERIFY(center->grab().save("artifacts/desktop-control-anchored.png"));

        bar->move(bar->pos() + QPoint(-10, 12));
        QCOMPARE(center->geometry().topRight(), anchored + QPoint(0, 12));
        prefs->setValue("shell/motion", true);
        clickBar(bar->anchorFor("control"));
        QVERIFY(center->isDismissing());
        center->m_visibilityAnimation.pause();
        center->m_visibilityAnimation.setCurrentTime(center->m_visibilityAnimation.duration() / 2);
        const qreal opacity = center->windowOpacity();
        QVERIFY(opacity > 0 && opacity < 1);
        clickBar(bar->anchorFor("control"));
        QVERIFY(!center->isDismissing());
        QCOMPARE(center->windowOpacity(), opacity);
        QTRY_COMPARE(center->windowOpacity(), 1.);
        QCOMPARE(center->geometry().topRight(), anchored + QPoint(0, 12));
        clickBar(bar->anchorFor("control"));
        prefs->setValue("shell/motion", false);
        QVERIFY(!center->isVisible());
    }

    void desktopControlCenterCompletesButtonAndWifiTransitions() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/bar/enabled", true);
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/motion", true);
        SystemControls system(nullptr, [](auto, const auto &) {
            SystemControlSnapshot state;
            state.wifiAvailable = true;
            state.wifiOn = true;
            state.wifiName = QStringLiteral("Fixture network");
            return state;
        });
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        ControlCenter *panel = nullptr;
        MenuBarWindow bar(&apps, &windows, &system, [&](const QString &action) {
            if (action != "panel:control") return;
            if (panel->isVisible() && !panel->isDismissing()) panel->dismiss();
            else panel->open("control", bar.anchorFor("control"), bar.targetScreen());
        });
        ControlCenter center(&system, [](const QString &) {}, &bar);
        panel = &center;
        center.setDismissOnOutside(false);
        QVERIFY(QTest::qWaitForWindowExposed(&bar));
        const auto anchor = bar.anchorFor("control");
        QVERIFY(!anchor.isEmpty());
        const auto clickButton = [&] {
            QTest::mouseClick(&bar, Qt::LeftButton, {}, bar.mapFromGlobal(anchor.center()));
        };
        const auto capturePause = [] {
            if (qEnvironmentVariableIsSet("MACDOWS_RECORD_FINDER_MOTION"))
                QTest::qWait(450);
        };
        capturePause();
        clickButton();
        QTRY_COMPARE(center.windowOpacity(), 1.);
        QVERIFY(center.isVisible());
        const QPoint position = center.geometry().topRight();
        capturePause();

        center.openDetail("wifi");
        QTRY_COMPARE(center.transitionProgress(), 1.);
        QCOMPARE(center.detail(), QStringLiteral("wifi"));
        QCOMPARE(center.geometry().topRight(), position);
        capturePause();
        center.back();
        QTRY_VERIFY(center.detail().isEmpty());
        QCOMPARE(center.geometry().topRight(), position);
        capturePause();

        clickButton();
        QVERIFY(center.isDismissing());
        QTRY_VERIFY(center.windowOpacity() < 1. && center.windowOpacity() > 0.);
        clickButton();
        QVERIFY(!center.isDismissing());
        QTRY_COMPARE(center.windowOpacity(), 1.);
        QCOMPARE(center.geometry().topRight(), position);
        capturePause();
        clickButton();
        QTRY_VERIFY(!center.isVisible());
        capturePause();
    }

    void desktopControlCenterSliderTracksPointer_data() {
        QTest::addColumn<QString>("control");
        QTest::addColumn<QString>("sliderName");
        QTest::addColumn<SystemControls::Command>("writeCommand");
        QTest::newRow("volume") << QStringLiteral("sound") << QStringLiteral("controlCenterVolume")
                                << SystemControls::Command::Volume;
        QTest::newRow("brightness") << QStringLiteral("display") << QStringLiteral("controlCenterBrightness")
                                    << SystemControls::Command::Brightness;
    }

    void desktopControlCenterSliderTracksPointer() {
        QFETCH(QString, control);
        QFETCH(QString, sliderName);
        QFETCH(SystemControls::Command, writeCommand);
        ShellPreferences::instance()->setValue("shell/motion", false);
        struct SliderState {
            std::atomic_bool available{true};
            std::atomic_int value{50};
        };
        const auto fixture = std::make_shared<SliderState>();
        SystemControls system(nullptr, [fixture, writeCommand](SystemControls::Command command,
                                                               const QVariant &argument) {
            if (command == writeCommand)
                fixture->value.store(argument.toInt());
            SystemControlSnapshot state;
            state.audioAvailable = state.brightnessAvailable = fixture->available.load();
            state.volume = state.brightness = fixture->value.load();
            return state;
        });
        ControlCenter center(&system, [](const QString &) {});
        center.setDismissOnOutside(false);
        center.open("control", {}, QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        const auto slider = center.findChild<QSlider *>(sliderName);
        QVERIFY(slider);
        QTRY_VERIFY(slider->isEnabled());
        const auto thumbPixel = [slider] {
            const QImage image = slider->grab().toImage();
            const QPoint point(slider->width() / 2, slider->height() / 2 - 5);
            return image.pixelColor(point * image.devicePixelRatio());
        };

        for (bool expanded : {false, true}) {
            if (expanded)
                center.openDetail(control);
            fixture->value.store(50);
            system.request();
            QTRY_COMPARE(slider->value(), 50);
            QVERIFY(slider->isVisible());
            QVERIFY(thumbPixel() != QColor(Qt::white));

            QStyleOptionSlider option;
            option.initFrom(slider);
            option.orientation = Qt::Horizontal;
            option.minimum = slider->minimum();
            option.maximum = slider->maximum();
            const auto groove = slider->style()->subControlRect(QStyle::CC_Slider, &option,
                                                               QStyle::SC_SliderGroove, slider);
            QCOMPARE(groove.height(), expanded ? 6 : 4);
            const int handleLength = expanded ? 16 : 18;
            const auto handle = slider->style()->subControlRect(QStyle::CC_Slider, &option,
                                                               QStyle::SC_SliderHandle, slider);
            QCOMPARE(handle.width(), handleLength);
            const auto renderTrack = [&](int value) {
                option.sliderPosition = value;
                QImage image(slider->size(), QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                slider->style()->drawComplexControl(QStyle::CC_Slider, &option, &painter, slider);
                painter.end();
                return image;
            };
            const auto empty = renderTrack(0);
            const auto full = renderTrack(100);
            for (int value : {1, 25, 75, 99}) {
                const qreal fraction = value / 100.;
                // At 1% and 99%, the virtual handle has half its usual length.
                const qreal effectiveLength = (value == 1 || value == 99) ? handleLength / 2. : handleLength;
                const qreal edge = groove.x() + effectiveLength / 2 +
                                   fraction * (groove.width() - effectiveLength);
                const QPoint before(qFloor(edge - 1.5), groove.center().y());
                const QPoint after(qCeil(edge + 1), groove.center().y());
                const auto image = renderTrack(value);
                if (expanded) {
                    // Native expanded sliders have a round thumb across this edge;
                    // the compact filled-track boundary assertion does not apply.
                    QVERIFY(image.pixelColor(before).alpha() > 0);
                    continue;
                }
                QVERIFY(full.pixelColor(before) != empty.pixelColor(before));
                QCOMPARE(image.pixelColor(before), full.pixelColor(before));
                QCOMPARE(image.pixelColor(after), empty.pixelColor(after));
            }

            const QPoint maximum(slider->width() - 1, slider->height() / 2);
            const QPoint minimum(1, maximum.y());
            const int travel = groove.width() - handleLength;
            const int quarterOffset = qRound(travel * .25);
            const int quarterValue = qRound(quarterOffset * 100. / travel);
            const QPoint quarter(groove.left() + handleLength / 2 + quarterOffset, maximum.y());
            QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, quarter);
            QCOMPARE(slider->value(), quarterValue);
            QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, quarter);
            QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, maximum);
            QCOMPARE(slider->value(), 100);
            QVERIFY(slider->isSliderDown());
            QMouseEvent moveToQuarter(QEvent::MouseMove, quarter, slider->mapToGlobal(quarter),
                                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(slider, &moveToQuarter);
            QCOMPARE(slider->value(), quarterValue);
            QMouseEvent move(QEvent::MouseMove, minimum, slider->mapToGlobal(minimum),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(slider, &move);
            QCOMPARE(slider->value(), 0);
            QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, minimum);
            QVERIFY(!slider->isSliderDown());
            const auto systemValue = [&] {
                const auto &state = system.snapshot();
                return writeCommand == SystemControls::Command::Volume ? state.volume : state.brightness;
            };
            QTRY_COMPARE(systemValue(), 0);

            fixture->available.store(false);
            system.request();
            QTRY_VERIFY(!slider->isEnabled());
            QVERIFY(slider->isVisible());
            QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, maximum);
            QCOMPARE(slider->value(), 0);
            QCOMPARE(fixture->value.load(), 0);
            fixture->available.store(true);
            system.request();
            QTRY_VERIFY(slider->isEnabled());
        }

        center.back();
        QVERIFY(slider->isVisible());
    }

    void desktopControlCenterSharesShapeAndReversesMidflight() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", true);
        SystemControls system(nullptr, [](auto, const auto &) {
            SystemControlSnapshot state;
            state.audioAvailable = true;
            state.volume = 42;
            state.wifiAvailable = true;
            state.wifiOn = true;
            state.wifiName = "Fixture network";
            state.brightnessAvailable = true;
            state.brightness = 61;
            return state;
        });
        ControlCenter center(&system, [](const QString &) {});
        // Focus dismissal is covered independently of shared-element geometry.
        center.setDismissOnOutside(false);
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        center.open("control", QRect(area.right()-40, area.top(), 25, 25),
                    QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        center.setDesktopCaptureEnabled(false);
        QImage background(360, 680, QImage::Format_ARGB32_Premultiplied);
        background.fill(QColor(39, 92, 106));
        center.setBackgroundImage(background);
        QVERIFY(center.grab().save("artifacts/desktop-control-center.png"));

        center.openDetail("wifi");
        QCOMPARE(center.m_animation.state(), QAbstractAnimation::Running);
        // Advance the real animation's timeline explicitly: qWait can return
        // after the entire animation under graphics initialization load.
        center.m_animation.pause();
        center.m_animation.setCurrentTime(90);
        const qreal forwardProgress = center.transitionProgress();
        QVERIFY(forwardProgress > 0 && forwardProgress < 1);
        const QRectF forwardRect = center.m_current;
        center.back();
        QCOMPARE(center.transitionProgress(), forwardProgress);
        QCOMPARE(center.m_current, forwardRect);
        center.m_animation.pause();
        center.m_animation.setCurrentTime(qMin(45, center.m_animation.duration()/2));
        QVERIFY(center.transitionProgress() > 0);
        QVERIFY(center.transitionProgress() < forwardProgress);
        const qreal returningProgress = center.transitionProgress();
        const QRectF returningRect = center.m_current;
        center.openDetail("wifi");
        QCOMPARE(center.transitionProgress(), returningProgress);
        QCOMPARE(center.m_current, returningRect);
        center.m_animation.pause();
        center.m_animation.setCurrentTime(qMin(45, center.m_animation.duration()/2));
        QVERIFY(center.transitionProgress() > returningProgress);
        center.openDetail("bluetooth");
        QTRY_COMPARE_WITH_TIMEOUT(center.transitionProgress(), 1., 1000);
        QCOMPARE(center.detail(), QStringLiteral("bluetooth"));
        QVERIFY(center.desktopCaptureEnabled());
        QVERIFY(center.grab().save("artifacts/desktop-bluetooth-detail.png"));
        center.back();
        QTRY_COMPARE(center.detail(), QString());
        QCOMPARE(center.transitionProgress(), 0.);
        center.hide();
        const auto frames = center.frameRevision();
        QTest::qWait(100);
        QCOMPARE(center.frameRevision(), frames);
    }

    void desktopSystemWorkerPoolBoundsAndCancelsQueuedOwners() {
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto completed = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(16); });
        std::vector<std::unique_ptr<SystemControls>> owners;
        for (int i = 0; i < 8; ++i) {
            owners.push_back(std::make_unique<SystemControls>(nullptr,
                [gate, entered, completed](auto, const auto&) {
                    ++*entered;
                    gate->tryAcquire(1, 2000);
                    ++*completed;
                    return SystemControlSnapshot{};
                }));
            owners.back()->request();
        }
        QTRY_VERIFY(entered->load() >= 2);
        QTest::qWait(30);
        QCOMPARE(entered->load(), 2);
        QElapsedTimer elapsed;
        elapsed.start();
        owners.clear();
        const double closingMs = elapsed.nsecsElapsed() / 1e6;
        qInfo() << "system_pool_owner_destroy_ms" << closingMs
                << "entered_backends" << entered->load();
        QVERIFY(closingMs < 100);
        QCOMPARE(completed->load(), 0);
        gate->release(2);
        QTRY_COMPARE(completed->load(), 2);
        QTest::qWait(50);
        QCOMPARE(entered->load(), 2); // The six canceled queued owners never call a backend.
    }

    void desktopSystemRefreshDuringWorkKeepsLatestSnapshot_data() {
        QTest::addColumn<bool>("queueCommand");
        QTest::newRow("refresh-only") << false;
        QTest::newRow("after-explicit-command") << true;
    }

    void desktopSystemRefreshDuringWorkKeepsLatestSnapshot() {
        QFETCH(bool, queueCommand);
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto count = std::make_shared<std::atomic<int>>(0);
        auto commands = std::make_shared<QList<SystemControls::Command>>();
        auto release = qScopeGuard([gate] { gate->release(8); });
        SystemControls system(nullptr, [gate, entered, count, commands](auto command, const auto&) {
            const int items = count->load();
            commands->append(command);
            ++*entered;
            gate->tryAcquire(1, 2000);
            SystemControlSnapshot state;
            state.bluetoothAvailable = state.bluetoothOn = true;
            for (int i = 0; i < items; ++i)
                state.devices.append({QString::number(i), "Controlled device", true});
            return state;
        });
        QSignalSpy changed(&system, &SystemControls::changed);
        system.request();
        QTRY_COMPARE(entered->load(), 1);
        *count = 35;
        if (queueCommand) system.request(SystemControls::Command::Volume, 30);
        for (int i = 0; i < 20; ++i) system.request();
        gate->release();
        QTRY_COMPARE_WITH_TIMEOUT(entered->load(), 2, 1000);
        QCOMPARE(commands->at(1), queueCommand ? SystemControls::Command::Volume
                                               : SystemControls::Command::Refresh);
        QCOMPARE(system.snapshot().devices.size(), 0);
        gate->release();
        if (queueCommand) {
            QTRY_COMPARE_WITH_TIMEOUT(entered->load(), 3, 1000);
            QCOMPARE(commands->at(2), SystemControls::Command::Refresh);
            gate->release();
        }
        QTRY_COMPARE(system.snapshot().devices.size(), 35);
        QTRY_COMPARE(changed.size(), queueCommand ? 3 : 2);
        QTest::qWait(30);
        QCOMPARE(entered->load(), queueCommand ? 3 : 2);
    }

    void desktopBrightnessDropsReadFromPreviousPanelScreen() {
        auto calls = std::make_shared<std::atomic_int>(0);
        auto gate = std::make_shared<QSemaphore>();
        const auto release = qScopeGuard([gate] { gate->release(2); });
        SystemControls system(nullptr, [calls, gate](auto, const auto &) {
            const int call = ++*calls;
            gate->tryAcquire(1, 2000);
            SystemControlSnapshot state;
            state.brightnessAvailable = true;
            state.brightnessId = call == 1 ? "wmi:Old-screen" : "wmi:New-screen";
            state.brightness = call == 1 ? 25 : 60;
            return state;
        });
        system.setDetailsVisible(true, {}, "screen-A");
        QTRY_COMPARE(calls->load(), 1);
        system.setDetailsVisible(true, {}, "screen-B");
        system.setDetailsVisible(false);
        gate->release();
        QTRY_COMPARE(calls->load(), 2);
        QVERIFY(!system.snapshot().brightnessAvailable);
        QVERIFY(system.snapshot().brightnessId.isEmpty());
        gate->release();
        QTRY_COMPARE(system.snapshot().brightnessId, QStringLiteral("wmi:New-screen"));
        QCOMPARE(system.snapshot().brightness, 60);
    }

    void desktopBrightnessDragKeepsItsOutputWhileRefreshChangesDisplays() {
        auto gate = std::make_shared<QSemaphore>();
        auto release = qScopeGuard([gate] { gate->release(); });
        auto calls = std::make_shared<std::atomic<int>>(0);
        QString targetDuringDrag;
        QString targetOnNewInput;
        SystemControls system(nullptr, [gate, calls](auto command, const auto &argument) {
            const int call = ++*calls;
            if (call == 2)
                gate->tryAcquire(1, 2000);
            SystemControlSnapshot state;
            state.brightnessAvailable = true;
            state.brightnessId = call == 1 ? "wmi:Panel-A" : "wmi:Panel-B";
            state.brightness = command == SystemControls::Command::Brightness
                ? argument.toInt() : 30;
            return state;
        });
        system.request();
        QTRY_COMPARE(system.snapshot().brightnessId, QStringLiteral("wmi:Panel-A"));
        ControlCenter center(&system, [](const QString &) {});
        center.m_brightness->setSliderDown(true);
        system.request();
        QTRY_COMPARE(calls->load(), 2);
        center.m_brightness->setValue(40);
        QCOMPARE(system.m_pending.size(), 1);
        QCOMPARE(system.m_pending.head().brightnessId, QStringLiteral("wmi:Panel-A"));

        connect(&system, &SystemControls::changed, &center, [&] {
            if (system.snapshot().brightnessId != "wmi:Panel-B" ||
                !center.m_brightness->isSliderDown())
                return;
            center.m_brightness->setValue(55);
            QCOMPARE(system.m_pending.size(), 1);
            targetDuringDrag = system.m_pending.head().brightnessId;
            center.m_brightness->setSliderDown(false);
            center.m_brightness->setValue(70);
            QCOMPARE(system.m_pending.size(), 1);
            targetOnNewInput = system.m_pending.head().brightnessId;
        });
        gate->release();
        QTRY_COMPARE(system.snapshot().brightness, 70);
        QCOMPARE(targetDuringDrag, QStringLiteral("wmi:Panel-A"));
        QCOMPARE(targetOnNewInput, QStringLiteral("wmi:Panel-B"));
    }

    void desktopSystemSlowWorkDoesNotBlockDestruction_data() {
        QTest::addColumn<bool>("readSucceeds");
        QTest::newRow("late-success") << true;
        QTest::newRow("late-error") << false;
    }

    void desktopSystemSlowWorkDoesNotBlockDestruction() {
        QFETCH(bool, readSucceeds);
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto completed = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(8); });
        auto system = std::make_unique<SystemControls>(nullptr,
            [gate, entered, completed, readSucceeds](auto, const auto&) {
                ++*entered;
                gate->tryAcquire(1, 2000);
                SystemControlSnapshot state;
                state.audioAvailable = readSucceeds;
                if (!readSucceeds) state.error = "Controlled late system error";
                ++*completed;
                return state;
            });
        QSignalSpy oldChanged(system.get(), &SystemControls::changed);
        QSignalSpy oldFailed(system.get(), &SystemControls::failed);
        system->request();
        QTRY_COMPARE(entered->load(), 1);
        system->request(SystemControls::Command::Volume, 42);
        system->request(SystemControls::Command::Mute, true);
        QPointer<SystemControls> original(system.get());
        QElapsedTimer elapsed;
        elapsed.start();
        system.reset();
        const double closingMs = elapsed.nsecsElapsed() / 1e6;
        qInfo() << "system_control_destroy_ms" << closingMs
                << "completed_on_destroy" << completed->load();
        QVERIFY(!original);
        QVERIFY2(closingMs < 100, "System control owner waited for a blocked backend or private pool");
        QCOMPARE(completed->load(), 0);
        SystemControls replacement(nullptr, [](auto, const auto&) {
            SystemControlSnapshot state;
            state.audioAvailable = true;
            state.volume = 77;
            return state;
        });
        QSignalSpy newChanged(&replacement, &SystemControls::changed);
        replacement.request();
        QTRY_VERIFY_WITH_TIMEOUT(replacement.snapshot().initialized, 500);
        QCOMPARE(replacement.snapshot().volume, 77);
        QCOMPARE(completed->load(), 0); // An old call cannot hold up a new controller.
        QCOMPARE(newChanged.size(), 1);
        gate->release();
        QTRY_COMPARE(completed->load(), 1);
        QTest::qWait(30);
        QCOMPARE(entered->load(), 1); // Pending volume/mute were canceled, not performed.
        QCOMPARE(oldChanged.size(), 0);
        QCOMPARE(oldFailed.size(), 0);
        QCOMPARE(newChanged.size(), 1);
        QCOMPARE(replacement.snapshot().volume, 77);
    }

    void desktopSystemResultObserversMayDestroyOwner_data() {
        QTest::addColumn<bool>("onFailure");
        QTest::newRow("changed") << false;
        QTest::newRow("failed") << true;
    }

    void desktopSystemResultObserversMayDestroyOwner() {
        QFETCH(bool, onFailure);
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(8); });
        auto system = std::make_unique<SystemControls>(nullptr,
            [gate, entered, onFailure](auto, const auto&) {
                ++*entered;
                gate->tryAcquire(1, 2000);
                SystemControlSnapshot state;
                state.audioAvailable = true;
                if (onFailure) state.error = "Controlled observer error";
                return state;
            });
        QPointer<SystemControls> original(system.get());
        QSignalSpy changed(system.get(), &SystemControls::changed);
        QSignalSpy failed(system.get(), &SystemControls::failed);
        int observations = 0;
        if (onFailure)
            connect(system.get(), &SystemControls::failed, qApp, [&](const QString&) {
                ++observations;
                system.reset();
            });
        else
            connect(system.get(), &SystemControls::changed, qApp, [&] {
                ++observations;
                system.reset();
            });
        system->request();
        QTRY_COMPARE(entered->load(), 1);
        system->request(SystemControls::Command::Volume, 65);
        gate->release();
        QTRY_VERIFY(!original);
        QCOMPARE(observations, 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(failed.size(), onFailure ? 1 : 0);
        QTest::qWait(30);
        QCOMPARE(entered->load(), 1);
        QVERIFY(!system);
    }

    void desktopSystemReentrantRequestsCommitLatestWithoutExtraWork() {
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto batches = std::make_shared<QList<QPair<SystemControls::Command,QVariant>>>();
        auto release = qScopeGuard([gate] { gate->release(8); });
        SystemControls system(nullptr, [gate, entered, batches](auto command, const QVariant& value) {
            batches->append({command, value});
            ++*entered;
            gate->tryAcquire(1, 2000);
            SystemControlSnapshot state;
            state.audioAvailable = true;
            state.volume = command == SystemControls::Command::Volume ? value.toInt() : 30;
            state.muted = command == SystemControls::Command::Mute && value.toBool();
            return state;
        });
        bool reentered = false;
        connect(&system, &SystemControls::changed, qApp, [&] {
            if (reentered) return;
            reentered = true;
            system.request(SystemControls::Command::Volume, 20);
            system.request(SystemControls::Command::Volume, 30);
            system.request(SystemControls::Command::Mute, true);
        });
        QSignalSpy changed(&system, &SystemControls::changed);
        system.request(SystemControls::Command::Volume, 10);
        QTRY_COMPARE(entered->load(), 1);
        system.request(SystemControls::Command::Volume, 90);
        gate->release();
        QTRY_COMPARE(entered->load(), 2);
        QVERIFY(reentered);
        QCOMPARE(batches->at(1).first, SystemControls::Command::Volume);
        QCOMPARE(batches->at(1).second.toInt(), 30);
        QCOMPARE(system.snapshot().volume, 10);
        gate->release();
        QTRY_COMPARE(entered->load(), 3);
        QCOMPARE(batches->at(2).first, SystemControls::Command::Mute);
        QCOMPARE(batches->at(2).second.toBool(), true);
        QCOMPARE(system.snapshot().volume, 30);
        gate->release();
        QTRY_VERIFY(system.snapshot().muted);
        QCOMPARE(changed.size(), 3);
        QTest::qWait(30);
        QCOMPARE(entered->load(), 3);
    }

    void desktopVolumeQueueKeepsLatestAndNeverBlocksUi() {
        std::atomic<int> finalVolume{0},commands{0};SystemControls system(nullptr,[&](auto command,const QVariant& value){std::this_thread::sleep_for(std::chrono::milliseconds(35));if(command==SystemControls::Command::Volume){finalVolume=value.toInt();++commands;}SystemControlSnapshot s;s.audioAvailable=true;s.volume=finalVolume;return s;});
        QElapsedTimer elapsed;elapsed.start();system.request(SystemControls::Command::Volume,10);for(int i=11;i<=90;++i)system.request(SystemControls::Command::Volume,i);QVERIFY(elapsed.elapsed()<25);QTRY_COMPARE_WITH_TIMEOUT(system.snapshot().volume,90,1500);QVERIFY(commands<=3);QCOMPARE(finalVolume.load(),90);
    }

    void desktopNotificationsHonorFocusAndClearGroupsWithoutPermissions() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/focus", false);
        prefs->setValue("shell/notifications/history", true);
        NotificationStore notices;
        notices.m_readBackend = [](const QStringList &) {
            NotificationStore::Read result;
            result.permissionDenied = true;
            return result;
        };
        notices.refreshSystem();
        QTRY_COMPARE(notices.systemStatus(), QStringLiteral("未获得系统通知权限"));
        QVERIFY(!notices.connected());

        notices.clearAll();
        notices.post("First", "Actual event one");
        notices.post("Second", "Actual event two");
        QCOMPARE(notices.notifications().size(), 2);
        prefs->setValue("shell/focus", true);
        notices.post("Suppressed", "Focus mode");
        QCOMPARE(notices.notifications().size(), 2);
        prefs->setValue("shell/focus", false);
        notices.clear(notices.notifications().first().id);
        QCOMPARE(notices.notifications().size(), 1);
        notices.clearGroup("macdowsOS.Desktop");
        QVERIFY(notices.notifications().isEmpty());
    }

    void desktopNotificationGlassTracksCurrentRowsAndClipsOnScroll() {
        NotificationStore store;
        store.m_readBackend = [](const QStringList &) { return NotificationStore::Read{}; };
        store.clearAll();
        for (int i = 0; i < 28; ++i)
            store.post(QStringLiteral("Event %1").arg(i), QStringLiteral("Message"));

        NotificationPanel panel(&store, [](const QString &) {});
        panel.setDismissOnOutside(false);
        panel.open(QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        panel.setDesktopCaptureEnabled(false);
        const auto topNotice = [&]() {
            for (const auto &hit : std::as_const(panel.m_hits))
                if (hit.id.startsWith("notice:"))
                    return hit.rect;
            return QRectF{};
        };
        const QRectF collapsed = topNotice();
        QVERIFY(!collapsed.isEmpty());
        const auto clickAt = [&](QPointF point) {
            QTest::mouseClick(&panel, Qt::LeftButton, Qt::NoModifier, point.toPoint());
        };
        clickAt(collapsed.center());
        QTRY_COMPARE_WITH_TIMEOUT(panel.m_groupAnimation.state(), QAbstractAnimation::Stopped, 2000);

        const QRectF expanded = topNotice();
        QVERIFY(expanded.top() > collapsed.top());
        QCOMPARE(QRectF(panel.m_objects[1].position, panel.m_objects[1].size), expanded);
        const QPointF probe(45, expanded.top() + 3);
        QWheelEvent wheel(probe, panel.mapToGlobal(probe.toPoint()), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
        QCoreApplication::sendEvent(&panel, &wheel);
        QVERIFY(topNotice().top() < expanded.top());

        const QImage frame = panel.grabFramebuffer();
        QVERIFY(!frame.isNull());
        const qreal dpr = panel.devicePixelRatioF();
        const qreal clipTop = panel.contentRect().top();
        QCOMPARE(frame.pixelColor(qRound(45 * dpr), qRound((clipTop - 2) * dpr)).alpha(), 0);
        QVERIFY(frame.pixelColor(qRound(45 * dpr), qRound((clipTop + 5) * dpr)).alpha() > 0);
    }

    void desktopNotificationGroupSpringSharesLayoutAndReverses() {
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/motion", true));
        QVERIFY(prefs->setValue("shell/focus", false));
        QVERIFY(prefs->setValue("shell/notifications/enabled", true));
        NotificationStore store;
        store.m_readBackend = [](const QStringList &) { return NotificationStore::Read{}; };
        store.clearAll();
        for (int i = 0; i < 4; ++i)
            store.post(QStringLiteral("Event %1").arg(i), QStringLiteral("Message"));
        QCOMPARE(store.notifications().size(), 4);

        NotificationPanel panel(&store, [](const QString &) {});
        panel.setDismissOnOutside(false);
        panel.open(QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        panel.setDesktopCaptureEnabled(false);
        auto hitRect = [&](const QString &id) {
            for (const auto &hit : std::as_const(panel.m_hits))
                if (hit.id == id)
                    return hit.rect;
            return QRectF{};
        };
        const auto front = store.notifications().first();
        const QString frontHit = "notice:" + front.id;
        const QString collapseHit = "collapse:" + front.appId;
        const QRectF collapsed = hitRect(frontHit);
        QVERIFY(!collapsed.isEmpty());
        QCOMPARE(panel.groupExpansion(front.appId), 0.);
        const auto click = [&](const QRectF &rect) {
            QTest::mouseClick(&panel, Qt::LeftButton, Qt::NoModifier, rect.center().toPoint());
        };
        const auto hasGlassAt = [&](const QRectF &rect) {
            for (const auto &object : std::as_const(panel.m_objects))
                if (object.visible && QRectF(object.position, object.size) == rect)
                    return true;
            return false;
        };

        click(collapsed);
        QCOMPARE(panel.m_groupAnimation.state(), QAbstractAnimation::Running);
        QCOMPARE(hitRect(frontHit), collapsed);
        panel.m_groupAnimation.setCurrentTime(100);
        const auto expandedPartway = hitRect(frontHit);
        const qreal at100ms = 0.5371617970503009;
        QVERIFY(qAbs(panel.groupExpansion(front.appId) - at100ms) < 0.0001);
        QVERIFY(expandedPartway.top() > collapsed.top());
        QVERIFY(expandedPartway.top() < collapsed.top() + 34);
        QVERIFY(hasGlassAt(expandedPartway));
        QVERIFY(!hitRect(collapseHit).isEmpty());

        click(hitRect(collapseHit));
        QCOMPARE(hitRect(frontHit), expandedPartway);
        panel.m_groupAnimation.setCurrentTime(100);
        const auto collapsing = hitRect(frontHit);
        QVERIFY(collapsing.top() < expandedPartway.top());
        QVERIFY(collapsing.top() > collapsed.top());
        QVERIFY(hasGlassAt(collapsing));

        click(collapsing);
        QCOMPARE(hitRect(frontHit), collapsing);
        QVERIFY(prefs->setValue("shell/motion", false));
        QCOMPARE(panel.m_groupAnimation.state(), QAbstractAnimation::Stopped);
        QCOMPARE(hitRect(frontHit).top(), collapsed.top() + 34);
        click(hitRect(collapseHit));
        QCOMPARE(hitRect(frontHit), collapsed);
        QVERIFY(hitRect(collapseHit).isEmpty());
    }

    void desktopSidebarRendersLiveCardContentsAndStopsWhenHidden() {
        DesktopWidget clock(nullptr,DesktopWidget::CardKind::Clock,false,"sidebar-live-clock",0);const auto image=clock.renderSidebar(300,1.25);QVERIFY(!image.isNull());QCOMPARE(image.width(),375);int ink=0;for(int y=0;y<image.height();y+=3)for(int x=0;x<image.width();x+=3)ink+=qAlpha(image.pixel(x,y))>0;QVERIFY(ink>30);
        NotificationStore store;
        store.m_readBackend = [](const QStringList &) { return NotificationStore::Read{}; };
        store.post("Live event","Notification from an actual test action");NotificationPanel panel(&store,[](const QString&){});panel.open(QGuiApplication::primaryScreen());QVERIFY(QTest::qWaitForWindowExposed(&panel));QCOMPARE(panel.property("sidebarWidgetCount").toInt(),1);QTest::qWait(100);panel.grabFramebuffer().save("artifacts/desktop-notification-center.png");panel.hide();const auto frame=panel.frameRevision();QTest::qWait(120);QCOMPARE(panel.frameRevision(),frame);
    }

    void desktopSettingsExposeRealControlsAndPreserveChanges() {
        SettingsDialog dialog(true);DesktopSettings::populate(dialog);auto* toggle=dialog.findChild<QCheckBox*>("shell/dock/enabled");QVERIFY(toggle);toggle->setChecked(false);QVERIFY(!AppSettings().value("shell/dock/enabled").toBool());
        auto* choice=dialog.findChild<QComboBox*>("shell/bar/autoHide");QVERIFY(choice);choice->setCurrentIndex(2);QCOMPARE(AppSettings().value("shell/bar/autoHide").toInt(),2);
        for(const auto& row:ShellPreferences::schema())QVERIFY2(dialog.findChild<QWidget*>(row.key),qPrintable(row.key));dialog.selectPage(SettingsDialog::Desktop);dialog.show();QVERIFY(QTest::qWaitForWindowExposed(&dialog));QTest::qWait(70);dialog.grab().save("artifacts/desktop-dock-settings.png");
        dialog.selectPage(SettingsDialog::MenuBar);QTest::qWait(260);dialog.grab().save("artifacts/desktop-menubar-settings.png");
    }

    void desktopSettingsTextControlsTrackPreferenceChanges_data() {
        QTest::addColumn<QString>("key");
        for (const QString &name : {"search", "control", "overview", "notifications"})
            QTest::newRow(qPrintable(name)) << ("shell/shortcuts/" + name);
        QTest::newRow("display") << QString("shell/display");
        QTest::newRow("search-directories") << QString("shell/search/directories");
    }

    void desktopSettingsTextControlsTrackPreferenceChanges() {
        QFETCH(QString, key);
        auto *prefs = ShellPreferences::instance();
        const bool shortcut = key.startsWith("shell/shortcuts/");
        const QString initial = shortcut ? QString("Ctrl+Alt+F18") : QString("first-display");
        const QString replacement = shortcut ? QString("Ctrl+Alt+F19") : QString("second-display");
        QVERIFY(prefs->setValue(key, initial));
        SettingsDialog dialog(true);
        DesktopSettings::populate(dialog);
        auto *editor = dialog.findChild<QKeySequenceEdit *>(key);
        auto *text = dialog.findChild<QLineEdit *>(key);
        QVERIFY(shortcut ? editor != nullptr : text != nullptr);
        auto read = [&] {
            return editor ? editor->keySequence().toString(QKeySequence::PortableText) : text->text();
        };
        QCOMPARE(read(), initial);
        QVERIFY(prefs->setValue(key, replacement));
        QCOMPARE(read(), replacement);
        QVERIFY(prefs->setValue(key, QString{}));
        QCOMPARE(read(), QString{});
        // A late focus-loss notification must not re-save the obsolete field value.
        QVERIFY(QMetaObject::invokeMethod(editor ? static_cast<QObject *>(editor) : text,
                                          "editingFinished", Qt::DirectConnection));
        QCOMPARE(prefs->value(key).toString(), QString{});
        QCOMPARE(AppSettings().value(key).toString(), QString{});
    }
    void desktopSettingsPendingTextSavesOnClose_data() {
        QTest::addColumn<QString>("key");
        QTest::addColumn<bool>("destroy");
        for (const QString &name : {"shell/display", "shell/shortcuts/search", "shell/search/directories"}) {
            QTest::newRow(qPrintable(name + "-hide")) << name << false;
            QTest::newRow(qPrintable(name + "-destroy")) << name << true;
        }
    }
    void desktopSettingsPendingTextSavesOnClose() {
        QFETCH(QString, key);
        QFETCH(bool, destroy);
        auto *prefs = ShellPreferences::instance();
        const QString replacement = key.startsWith("shell/shortcuts/")
            ? QString("Ctrl+Alt+F20") : QString("  latest-value  ");
        auto dialog = std::make_unique<SettingsDialog>(true);
        DesktopSettings::populate(*dialog);
        dialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(dialog.get()));
        if (auto *editor = dialog->findChild<QKeySequenceEdit *>(key))
            editor->setKeySequence(QKeySequence(replacement));
        else {
            auto *text = dialog->findChild<QLineEdit *>(key);
            QVERIFY2(text, qPrintable(key));
            text->setText(replacement);
        }
        // No editingFinished is sent: close must preserve a just-entered choice.
        if (destroy) dialog.reset();
        else dialog->hide();
        QCOMPARE(prefs->value(key).toString(), replacement.trimmed());
        QCOMPARE(AppSettings().value(key).toString(), replacement.trimmed());
    }

    void desktopSearchDirectorySettingReachesActualFileIndex() {
        QTemporaryDir first, second;
        QVERIFY(first.isValid() && second.isValid());
        auto writeFile = [](const QString &path) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write("fixture") == 7;
        };
        QVERIFY(writeFile(first.filePath("function-first-root-one.txt")));
        QVERIFY(writeFile(second.filePath("function-first-root-two.txt")));
        SettingsDialog dialog(true);
        DesktopSettings::populate(dialog);
        auto *field = dialog.findChild<QLineEdit *>("shell/search/directories");
        QVERIFY(field);
        field->setText(first.path() + "; " + second.path());
        DesktopSettings::flushPending(dialog);
        QCOMPARE(AppSettings().value("shell/search/directories").toString(), field->text());
        ApplicationCatalog apps(nullptr, false);
        SearchPanel panel(&apps, [](const QString &) {});
        panel.setDismissOnOutside(false);
        panel.open(false, QGuiApplication::primaryScreen());
        QTRY_VERIFY_WITH_TIMEOUT(!panel.m_fileIndexBusy, 4000);
        panel.m_category = QStringLiteral("文件");
        panel.setQuery("function-first-root");
        QTRY_COMPARE(panel.resultCount(), 2);
        QStringList paths;
        for (const auto &result : panel.m_results) paths.append(result.id);
        QVERIFY(paths.contains(first.filePath("function-first-root-one.txt")));
        QVERIFY(paths.contains(second.filePath("function-first-root-two.txt")));
        panel.hide();
    }
    void desktopDockDropReordersAtEachEdge_data() {
        QTest::addColumn<int>("position");
        QTest::newRow("bottom") << 0;
        QTest::newRow("left") << 1;
        QTest::newRow("right") << 2;
    }

    void desktopDockDropReordersAtEachEdge() {
        QFETCH(int, position);
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/position", position);
        const QString a = "builtin:finder", b = "builtin:launchpad", c = "builtin:settings";
        const QString missing = "D:/removed-dock-fixture.exe";
        prefs->setValue("shell/dock/pins", QStringList{missing, a, b, c});
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        auto point = [&](const QString &id, qreal side) {
            for (const auto &item : dock.m_items) {
                if (item.app.id == id) {
                    QPointF result = item.rect.center();
                    if (position == 0)
                        result.rx() += item.rect.width() * side;
                    else
                        result.ry() += item.rect.height() * side;
                    return result;
                }
            }
            return QPointF(-1000, -1000);
        };
        auto drop = [&](const QString &id, QPointF where) {
            QMimeData mime;
            mime.setData("application/x-macdows-dock", id.toUtf8());
            QDragEnterEvent enter(where.toPoint(), Qt::MoveAction, &mime, Qt::LeftButton,
                                  Qt::NoModifier);
            dock.dragEnterEvent(&enter);
            QDropEvent event(where, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            dock.dropEvent(&event);
            return event.isAccepted();
        };
        QVERIFY(drop(a, point(b, -.25))); // Before b remains a,b after excluding the moving a.
        QCOMPARE(dock.pinned(), QStringList({missing, a, b, c}));
        QVERIFY(drop(a, point(b, .25)));
        QCOMPARE(dock.pinned(), QStringList({missing, b, a, c}));
        QVERIFY(drop(a, point("builtin:trash", 0)));
        QCOMPARE(dock.pinned(), QStringList({missing, b, c, a}));
        QVERIFY(drop(c, point(b, -.25)));
        QCOMPARE(dock.pinned(), QStringList({missing, c, b, a}));
        QCOMPARE(AppSettings().value("shell/dock/pins").toStringList(), dock.pinned());
        QVERIFY(!dock.m_dropActive);
        QCOMPARE(dock.m_hovered, -1);
        QVERIFY(!drop("builtin:missing", point(a, 0)));
        QCOMPARE(dock.pinned(), QStringList({missing, c, b, a}));
    }

    void dockReorderMovesNeighborsBeforeDropAndRestoresOnLeave() {
        auto* prefs = ShellPreferences::instance();
        const QString a = "builtin:finder", b = "builtin:launchpad", c = "builtin:settings";
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/position", 0));
        QVERIFY(prefs->setValue("shell/dock/magnificationEnabled", false));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/dock/pins", QStringList{a, b, c}));
        QVERIFY(prefs->setValue("shell/motion", true));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        const QRect bounds = dock.geometry();
        const QRectF originalA = dock.itemRect(0), originalB = dock.itemRect(1);
        const QRectF originalC = dock.itemRect(2);
        const QPoint afterB = ((originalB.center() + originalC.center()) / 2).toPoint();
        QMimeData mime;
        mime.setData("application/x-macdows-dock", a.toUtf8());
        auto enter = [&] {
            QDragEnterEvent event(afterB, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            dock.dragEnterEvent(&event);
            return event.isAccepted();
        };
        QVERIFY(enter());
        QCOMPARE(dock.itemRect(1), originalB);
        QVERIFY(dock.m_itemTransition.isValid());
        QTRY_COMPARE(dock.itemRect(1), originalA);
        QCOMPARE(dock.itemRect(0), originalB);
        QCOMPARE(dock.geometry(), bounds);
        QCOMPARE(dock.pinned(), QStringList({a,b,c}));
        for (int count = 0; count < 3; ++count) {
            QDragMoveEvent move(afterB, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            dock.dragMoveEvent(&move);
            QVERIFY(move.isAccepted());
            QCOMPARE(dock.itemRect(1), originalA);
        }
        QDragLeaveEvent leave;
        dock.dragLeaveEvent(&leave);
        QTRY_COMPARE(dock.itemRect(1), originalB);
        QCOMPARE(dock.pinned(), QStringList({a,b,c}));

        QVERIFY(enter());
        QTRY_COMPARE(dock.itemRect(1), originalA);
        QDropEvent drop(afterB, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        dock.dropEvent(&drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(dock.pinned(), QStringList({b,a,c}));
        QCOMPARE(dock.itemRect(0), originalA);
        QCOMPARE(dock.itemRect(1), originalB);
        QVERIFY(dock.m_reorderId.isEmpty());
    }

#ifdef Q_OS_WIN
    void dockNativeDragRemovesOnlyOnReleaseBeyondShelf() {
        auto *prefs = ShellPreferences::instance();
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString a = directory.path();
        const QString b = "builtin:settings";
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/position", 0));
        QVERIFY(prefs->setValue("shell/dock/magnificationEnabled", true));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/dock/pins", QStringList{a, b}));
        QVERIFY(prefs->setValue("shell/motion", true));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        const auto hwnd = reinterpret_cast<HWND>(dock.winId());
        POINT original{};
        QVERIFY(GetCursorPos(&original));
        const bool swapped = GetSystemMetrics(SM_SWAPBUTTON);
        const DWORD down = swapped ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
        const DWORD up = swapped ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
        const auto button = [](DWORD flags) {
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = flags;
            return SendInput(1, &input, sizeof(input)) == 1;
        };
        const auto restoreInput = qScopeGuard([&] {
            button(up);
            SetCursorPos(original.x, original.y);
        });
        const auto nativePoint = [&](QPointF logical) {
            const qreal dpr = dock.devicePixelRatioF();
            POINT physical{qRound(logical.x() * dpr), qRound(logical.y() * dpr)};
            ClientToScreen(hwnd, &physical);
            return physical;
        };
        const auto move = [](POINT point) { return SetCursorPos(point.x, point.y); };
        const auto escape = [](DWORD flags) {
            INPUT key{};
            key.type = INPUT_KEYBOARD;
            key.ki.wVk = VK_ESCAPE;
            key.ki.dwFlags = flags;
            return SendInput(1, &key, sizeof(key)) == 1;
        };
        const auto source = [&] { return dock.m_items[1].rect.center(); };
        QCOMPARE(dock.m_items[1].app.id, a);
        QVERIFY(move(nativePoint(source())));
        QTRY_VERIFY(!dock.m_tick.isActive());
        const QPointF inside = source();
        const QPointF outside(inside.x(), dock.m_restShelf.top() -
            dock.scaledMetric("dock.dragRemovalDistance") - dock.m_base);
        const QPointF nearShelf(inside.x(),
            dock.m_restShelf.top() - dock.scaledMetric("dock.dragRemovalDistance") / 2);

        const auto dragOut = [&](QPointF target, bool cancel) {
            const QPointF offset(QApplication::startDragDistance() * 1.5, 0);
            const POINT press = nativePoint(inside);
            const POINT start = nativePoint(inside + offset);
            const POINT release = nativePoint(target);
            if (!move(press))
                return false;
            bool observedDrag = false;
            bool completedInput = false;
            QTimer observation;
            connect(&observation, &QTimer::timeout, &dock, [&] {
                observedDrag |= dock.m_dragging;
            });
            observation.start(25);
            // The Windows OLE drag startup waits for another native mouse event
            // before entering the event loop that delivers Qt timers.
            std::thread input([&] {
                QThread::msleep(150);
                const bool pressed = button(down);
                QThread::msleep(200);
                const bool started = move(start);
                QThread::msleep(200);
                const bool continued = move(press);
                QThread::msleep(200);
                const bool moved = move(release);
                QThread::msleep(300);
                const bool escaped = !cancel || escape(0);
                QThread::msleep(200);
                const bool released = button(up);
                const bool resetKey = !cancel || escape(KEYEVENTF_KEYUP);
                completedInput = pressed && started && continued && moved && escaped && released && resetKey;
            });
            QTest::qWait(1600);
            input.join();
            return observedDrag && completedInput && !dock.m_dragging;
        };
        QVERIFY(dragOut(outside, true));
        QVERIFY(dock.pinned().contains(a));
        QVERIFY(dragOut(nearShelf, false));
        QVERIFY(dock.pinned().contains(a));
        QVERIFY(dragOut(outside, false));
        QCOMPARE(dock.pinned(), QStringList{b});
        QVERIFY(QFileInfo::exists(a));
    }
#endif
    void dockUsesCatalogIconsAndMasksUnmatchedArtwork() {
        ApplicationCatalog apps(nullptr, false);
        const auto finder = ShellIcons::dockIcon(apps.application("builtin:finder"));
        QCOMPARE(finder.size(), QSize(256, 256));
        QCOMPARE(finder, QImage(":/dock/finder.png"));

        DesktopApplication app;
        app.id = "C:/fixture/code.exe";
        app.target = app.id;
        QCOMPARE(ShellIcons::dockIcon(app), QImage(":/dock/vscode.png"));

        app.id = "C:/fixture/codex.exe";
        app.target = app.id;
        app.icon = QImage(40, 20, QImage::Format_ARGB32);
        app.icon.fill(Qt::blue);
        app.nativeIcon = QImage(40, 20, QImage::Format_ARGB32);
        app.nativeIcon.fill(Qt::red);
        const auto fallback = ShellIcons::dockIcon(app);
        QCOMPARE(fallback.size(), QSize(256, 256));
        QCOMPARE(fallback.pixelColor(128, 128), QColor(Qt::red));
        QCOMPARE(fallback.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(ShellIcons::dockIcon(app).cacheKey(), fallback.cacheKey());
    }

    void dockReferenceScaleGroupsAndSharedTooltipLifecycle() {
        auto* prefs = ShellPreferences::instance();
        prefs->restoreGroup("shell/dock/");
        prefs->setValue("shell/motion", false);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder", "builtin:launchpad"});
        prefs->setValue("shell/recent", QStringList{"builtin:settings"});
        QCOMPARE(prefs->value("shell/dock/size").toInt(), 32);
        QCOMPARE(prefs->value("shell/dock/magnification").toInt(), 320);
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        QTRY_VERIFY(dock.m_gpuReady);
        QCOMPARE(dock.m_base, qreal(32));
        int previous = -1;
        for (const auto& item : dock.m_items) {
            QVERIFY(item.group >= previous);
            previous = item.group;
        }
        QCOMPARE(dock.m_separators.size(), 2);
        QVERIFY(!dock.m_items.isEmpty());
        const QRect dockBounds = dock.geometry();
        const QRectF restShelf = dock.m_shelf;
        const QPointF first = dock.m_items.first().rect.center();
        const QPointF last = dock.m_items.last().rect.center();
        dock.m_pointer = last;
        dock.tick();
        QVERIFY(dock.m_items.last().size > dock.m_base);
        QCOMPARE(dock.geometry(), dockBounds);
        QVERIFY(dock.m_shelf.center().x() < restShelf.center().x());
        QVERIFY(dock.m_shelf.width() > restShelf.width());

        dock.m_pointer = first;
        dock.tick();
        QCOMPARE(dock.geometry(), dockBounds);
        QVERIFY(dock.m_shelf.center().x() > restShelf.center().x());
        QVERIFY(qAbs(dock.m_items.first().size - dock.m_base * 3.2) < .001);
        // Compare the visible neighbor with the native transform of its two resting edges.
        const auto &neighbor = dock.m_items[1];
        constexpr qreal pi = 3.14159265358979323846;
        const qreal radius = 3 * dock.m_base;
        const qreal amplitude = dock.m_base * 2.2 / (2 * std::sin(pi / 12));
        const qreal distance = neighbor.restCenter - first.x();
        const auto displacement = [=](qreal edge) {
            return amplitude * std::sin(qBound(-1., edge / radius, 1.) * pi / 2);
        };
        const qreal expected = dock.m_base + displacement(distance + dock.m_base / 2)
            - displacement(distance - dock.m_base / 2);
        QVERIFY(qAbs(neighbor.size - expected) < .001);
        QCOMPARE(dock.m_items.last().size, dock.m_base);
        QVERIFY(qAbs(dock.m_items.first().rect.center().x() - dock.m_pointer.x()) < .01);
        QVERIFY(dock.rect().contains(dock.m_items.first().rect.toAlignedRect()));
        const qreal boundary = (dock.m_items[1].restCenter + dock.m_items[2].restCenter) / 2;
        constexpr qreal step = .01;
        for (const qreal direction : {1., -1.}) {
            dock.m_pointer = QPointF(boundary - direction * step, first.y());
            dock.tick();
            const qreal start = dock.m_shelf.left();
            dock.m_pointer.setX(boundary + direction * step);
            dock.tick();
            QVERIFY(qAbs(dock.m_shelf.left() - start) < step * 8);
            const QRectF stable = dock.m_shelf;
            dock.tick();
            QCOMPARE(dock.m_shelf, stable);
        }
        dock.m_pointer = first;
        dock.tick();
        const QPointF point = dock.m_items.first().rect.center();
        QMouseEvent move(QEvent::MouseMove, point, dock.mapToGlobal(point.toPoint()),
                         Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&dock, &move);
        ShellSurface* tip = nullptr;
        for (auto* candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "desktopDockTooltip") tip = dynamic_cast<ShellSurface*>(candidate);
        QVERIFY(tip);
        QVERIFY(tip->isVisible());
        QVERIFY(tip->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(tip->windowFlags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(tip->materialStyle(), dock.materialStyle());
        QCOMPARE(tip->materialParameters().refraction, dock.materialParameters().refraction);
        QCOMPARE(tip->materialParameters().noise, dock.materialParameters().noise);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&dock, &leave);
        QVERIFY(!tip->isVisible());
        dock.tick();
        QCOMPARE(dock.m_shelf, restShelf);
        QVERIFY(prefs->setValue("shell/dock/size", 48));
        QCOMPARE(dock.m_base, qreal(48));
        QCOMPARE(dock.m_shelf.height(), restShelf.height() * 1.5);
        QCOMPARE(dock.m_shelf.width(), restShelf.width() * 1.5);

        for (const int edge : {1, 2}) {
            QVERIFY(prefs->setValue("shell/dock/position", edge));
            const QRect bounds = dock.geometry();
            const qreal shelfCenter = dock.m_shelf.center().y();
            dock.m_pointer = dock.m_items.last().rect.center();
            dock.tick();
            QCOMPARE(dock.geometry(), bounds);
            QVERIFY(dock.m_shelf.center().y() < shelfCenter);
            QVERIFY(dock.m_items.last().size > dock.m_base);
            QApplication::sendEvent(&dock, &leave);
            dock.tick();
        }
        dock.hide();
        QVERIFY(!dock.m_tick.isActive());
    }

    void dockFolderStackAnimatesOpenAndEscape() {
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", true);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QDir folder(directory.path());
        for (int index = 0; index < 9; ++index)
            QVERIFY(folder.mkdir(QStringLiteral("Folder %1").arg(index + 1)));

        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect anchor(QPoint(area.center().x() - 24, area.bottom() - 48), QSize(48, 48));
        const bool recording = qEnvironmentVariableIsSet("WIDGET_DOCK_STACK_RECORD");
        QWidget owner;
        if (recording) {
            owner.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
            owner.setStyleSheet("background: #263b46");
            owner.setGeometry(area);
            owner.show();
            QVERIFY(QTest::qWaitForWindowExposed(&owner));
            QTest::qWait(600);
        }
        ApplicationCatalog applications(nullptr, false);
        DockFolderStack stack(&applications, &owner);
        stack.setDismissOnOutside(false);
        for (const auto view : {DockFolderStack::View::Grid, DockFolderStack::View::Fan}) {
            QVERIFY(DockFolderStack::savePreferences(directory.path(), {view}));
            QSignalSpy running(&stack.m_presentation, &QVariantAnimation::stateChanged);
            stack.openFolder(directory.path(), anchor, 0);
            QVERIFY(stack.isOpen());
            QTRY_VERIFY(!stack.m_loading);
            QCOMPARE(stack.m_view, view);
            QCOMPARE(stack.m_entries.size(), 9);
            const QRect geometry = stack.geometry();
            QTRY_COMPARE(stack.m_expansion, qreal(1));
            QVERIFY(!running.isEmpty());
            QCOMPARE(stack.geometry(), geometry);
            const auto expanded = view == DockFolderStack::View::Grid
                ? stack.m_surfaceRect : stack.fanPresentation(stack.m_rows).mapRect(stack.imageRect(stack.m_rows));
            if (recording)
                QTest::qWait(500);
            QTest::keyClick(&stack, Qt::Key_Escape);
            QVERIFY(!stack.isOpen());
            QCOMPARE(stack.m_presentation.state(), QAbstractAnimation::Running);
            if (!recording) {
                stack.m_presentation.setCurrentTime(stack.m_presentation.duration() / 2);
                QVERIFY(stack.m_expansion > 0 && stack.m_expansion < 1);
                if (view == DockFolderStack::View::Grid) {
                    const qreal expectedOpacity = .2 + .8 * stack.m_expansion;
                    QVERIFY(qAbs(stack.windowOpacity() - expectedOpacity) <= 1. / 255.);
                    const qreal expectedScale = .00001 + .99999 * stack.m_expansion;
                    const auto transform = stack.gridPresentation();
                    QVERIFY(qAbs(transform.m11() - expectedScale) < .000001);
                    const QPointF tile = stack.mapFromGlobal(QRectF(anchor).center());
                    const QPointF expectedCenter = tile + (stack.m_panel.center() - tile) * expectedScale;
                    QVERIFY(QLineF(transform.map(stack.m_panel.center()), expectedCenter).length() < .001);
                    QVERIFY(stack.rect().contains(tile.toPoint()));
                    QVERIFY(!stack.containsPopupPress(anchor.center()));
                }
            }
            QCOMPARE(stack.geometry(), geometry);
            const auto collapsing = view == DockFolderStack::View::Grid
                ? stack.m_surfaceRect : stack.fanPresentation(stack.m_rows).mapRect(stack.imageRect(stack.m_rows));
            if (!recording)
                QVERIFY(collapsing.width() < expanded.width());
            QTRY_VERIFY(!stack.isVisible());
            if (recording)
                QTest::qWait(400);
        }
    }

    void dockFolderListUsesFinalSizeAndDockAnchor() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QDir folder(directory.path());
        const QString name = QStringLiteral("Folder with a long name for the Dock list");
        QVERIFY(folder.mkdir(name));
        QVERIFY(DockFolderStack::savePreferences(directory.path(), {DockFolderStack::View::List}));

        QWidget owner;
        ApplicationCatalog applications(nullptr, false);
        DockFolderStack stack(&applications, &owner);
        const QRect work = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect anchor(QPoint(work.center().x() - 24, work.bottom() - 48), QSize(48, 48));

        stack.openFolder(directory.path(), anchor, 0);
        QVERIFY(stack.isOpen());
        QVERIFY(stack.m_list && !stack.m_list->isVisible());
        stack.dismiss();
        QVERIFY(!stack.isOpen());

        stack.openFolder(directory.path(), anchor, 0);
        QTRY_VERIFY(stack.m_list && stack.m_list->isVisible());
        auto *menu = stack.m_list.data();
        QVERIFY(menu->actions().front()->menu());
        QCOMPARE(menu->actions().front()->text(), name);
        QVERIFY(work.contains(menu->geometry()));
        QVERIFY(menu->geometry().bottom() <= anchor.top());
        QVERIFY(qAbs(menu->geometry().center().x() - anchor.center().x()) <= 2);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!stack.isOpen());
    }

    void dockFolderGridFitsWorkAreaAtEachEdge() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QDir folder(directory.path());
        for (int index = 0; index < 40; ++index) {
            QFile entry(folder.filePath(QStringLiteral("Long filename for grid layout %1.txt").arg(index)));
            QVERIFY(entry.open(QIODevice::WriteOnly));
        }

        const auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        ApplicationCatalog applications(nullptr, false);
        QWidget owner;
        DockFolderStack stack(&applications, &owner);
        // Exercise sizing independently of which application owns the desktop focus.
        stack.setDismissOnOutside(false);
        const QSize anchorSize(32, 32);
        const QPoint anchors[] = {
            QPoint(area.center().x() - anchorSize.width() / 2, area.bottom() - anchorSize.height()),
            QPoint(area.left(), area.center().y() - anchorSize.height() / 2),
            QPoint(area.right() - anchorSize.width(), area.center().y() - anchorSize.height() / 2),
        };
        for (int edge = 0; edge < 3; ++edge) {
            const QRect anchor(anchors[edge], anchorSize);
            stack.openFolder(directory.path(), anchor, edge);
            QTRY_VERIFY(!stack.m_loading);
            QCOMPARE(stack.m_view, DockFolderStack::View::Grid);
            QCOMPARE(stack.m_entries.size(), 40);
            QVERIFY(area.contains(stack.geometry()));
            QVERIFY(!stack.m_popupBounds.intersects(anchor));
            QVERIFY(stack.m_panel.contains(stack.m_content));
            QVERIFY(stack.m_panel.contains(stack.m_footer));
            for (int index = 0; index < qMin(40, stack.m_rows * stack.m_columns); ++index) {
                const auto tile = stack.cellRect(index);
                const auto image = stack.imageRect(index);
                QVERIFY(!image.isEmpty());
                QVERIFY(stack.m_content.adjusted(-.01, -.01, .01, .01).contains(tile));
                QVERIFY(tile.contains(image));
                QVERIFY(tile.bottom() - image.bottom() >= stack.m_nameHeight);
            }
            stack.dismiss();
        }
    }

    void dockMembershipAnimatesFromCurrentGeometry() {
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", true);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));

        const QRect band = dock.geometry();
        const QRectF shelf = dock.m_shelf;
        const QRectF finder = dock.itemRect(0);
        dock.pin("builtin:launchpad");
        QVERIFY(dock.m_itemTransition.isValid());
        QCOMPARE(dock.geometry(), band);
        QCOMPARE(dock.m_shelf, shelf);
        QCOMPARE(dock.itemRect(0), finder);
        QVERIFY(dock.itemRect(1).isEmpty());
        QTRY_VERIFY(!dock.m_itemTransition.isValid());
        QVERIFY(dock.m_shelf.width() > shelf.width());
        QVERIFY(dock.itemRect(0).center().x() < finder.center().x());
        QVERIFY(!dock.itemRect(1).isEmpty());

        const QRectF expanded = dock.m_shelf;
        dock.unpin("builtin:launchpad");
        QCOMPARE(dock.geometry(), band);
        QCOMPARE(dock.m_shelf, expanded);
        QCOMPARE(dock.m_retiringItems.size(), 1);
        QCOMPARE(dock.m_retiringItems.first().app.id, QStringLiteral("builtin:launchpad"));
        QTRY_VERIFY(!dock.m_itemTransition.isValid());
        QVERIFY(dock.m_retiringItems.isEmpty());
        QCOMPARE(dock.m_shelf, shelf);
        QCOMPARE(dock.itemRect(0), finder);

        dock.pin("builtin:launchpad");
        dock.unpin("builtin:launchpad");
        dock.pin("builtin:launchpad");
        QTRY_VERIFY(!dock.m_itemTransition.isValid());
        QCOMPARE(dock.geometry(), band);
        QCOMPARE(dock.m_shelf, expanded);
        QVERIFY(dock.m_retiringItems.isEmpty());

        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        for (const int edge : {0, 1, 2}) {
            QVERIFY(prefs->setValue("shell/dock/position", edge));
            dock.pin(folder.path());
            auto tile = std::find_if(dock.m_items.cbegin(), dock.m_items.cend(),
                                    [](const auto &item) {
                                        return item.app.folder && !item.special;
                                    });
            QVERIFY(tile != dock.m_items.cend());
            QVERIFY(dock.m_itemTransition.isValid());
            QCOMPARE(edge == 0 ? tile->rect.width() : tile->rect.height(), qreal(0));
            QCOMPARE(edge == 0 ? tile->rect.height() : tile->rect.width(), dock.m_base);
            QTRY_VERIFY(!dock.m_itemTransition.isValid());
            QCOMPARE(tile->rect.size(), QSizeF(dock.m_base, dock.m_base));
            dock.unpin(folder.path());
            QTRY_VERIFY(dock.m_retiringItems.isEmpty());
        }
    }

    void dockNativeHitPassesUncoveredBandToOtherProcess() {
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        const auto other = reinterpret_cast<HWND>(fixture.windows.first());
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/dock/pins", QStringList{"builtin:finder", "builtin:launchpad"}));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        const auto hwnd = reinterpret_cast<HWND>(dock.winId());
        const auto pointAt = [hwnd, &dock](QPointF logical) {
            const qreal dpr = dock.devicePixelRatioF();
            POINT pixels{qRound(logical.x() * dpr), qRound(logical.y() * dpr)};
            ClientToScreen(hwnd, &pixels);
            return pixels;
        };
        for (int position = 0; position < 3; ++position) {
            QVERIFY(prefs->setValue("shell/dock/position", position));
            const QPointF empty(12, 12);
            const POINT outside = pointAt(empty);
            QVERIFY(SetWindowPos(other, HWND_TOP, outside.x - 8, outside.y - 8, 120, 120,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW));
            QTRY_VERIFY(GetAncestor(WindowFromPoint(outside), GA_ROOT) == other);
            const POINT tile = pointAt(dock.itemRect(0).center());
            QTRY_VERIFY(GetAncestor(WindowFromPoint(tile), GA_ROOT) == hwnd);
        }
    }

    void dockNativeHoverSettlesAfterPointerStops() {
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/position", 0));
        QVERIFY(prefs->setValue("shell/dock/magnificationEnabled", true));
        QVERIFY(prefs->setValue("shell/dock/magnification", 320));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/dock/pins",
                                QStringList{"builtin:finder", "builtin:launchpad", "builtin:settings"}));
        QVERIFY(prefs->setValue("shell/motion", true));
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));

        QTRY_VERIFY(dock.m_gpuReady);
        const auto hwnd = reinterpret_cast<HWND>(dock.winId());
        POINT original{};
        QVERIFY(GetCursorPos(&original));
        const auto restore = qScopeGuard([&] { SetCursorPos(original.x, original.y); });
        const qreal ratio = dock.devicePixelRatioF();
        const auto move = [&](QPointF point) {
            POINT pixel{qRound(point.x() * ratio), qRound(point.y() * ratio)};
            if (!ClientToScreen(hwnd, &pixel))
                return false;
            const int virtualX = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int virtualY = GetSystemMetrics(SM_YVIRTUALSCREEN);
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dx = qRound((pixel.x - virtualX + 0.5) * 65536 / GetSystemMetrics(SM_CXVIRTUALSCREEN));
            input.mi.dy = qRound((pixel.y - virtualY + 0.5) * 65536 / GetSystemMetrics(SM_CYVIRTUALSCREEN));
            input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
            return SendInput(1, &input, sizeof(INPUT)) == 1;
        };

        QVERIFY(move(QPointF(dock.width() / 2, -dock.m_base)));
        QTRY_COMPARE(dock.m_zoomLevel, qreal(0));
        const QRect band = dock.geometry();
        const QRectF restShelf = dock.m_shelf;
        const qreal axis = (dock.m_items[0].restCenter + dock.m_items[1].restCenter) / 2;
        const qreal tileY = dock.itemRect(0).center().y();
        const qreal nativePixel = 1 / ratio;
        const bool recording = qEnvironmentVariableIsSet("WIDGET_DOCK_HOVER_RECORD");
        if (recording)
            QTest::qWait(350);

        QVERIFY(move(QPointF(dock.m_items[0].restCenter, tileY)));
        const auto cursorOverDock = [&] {
            POINT actual{};
            return GetCursorPos(&actual)
                && GetAncestor(WindowFromPoint(actual), GA_ROOT) == hwnd;
        };
        QTRY_VERIFY(cursorOverDock());
        QTRY_VERIFY(dock.m_hoverInputValid);
        QTRY_VERIFY(dock.m_items[0].size > dock.m_base);
        QTRY_VERIFY(!dock.m_tick.isActive());
        QVERIFY(dock.m_shelf.width() > restShelf.width());
        QCOMPARE(dock.geometry(), band);
        if (recording)
            QTest::qWait(500);

        for (const qreal side : {-nativePixel, nativePixel}) {
            QVERIFY(move(QPointF(axis + side, tileY)));
            QTRY_VERIFY(qAbs(dock.m_pointer.x() - axis - side) <= nativePixel);
            QTRY_VERIFY(!dock.m_tick.isActive());
            const QRectF shelf = dock.m_shelf;
            const QRectF first = dock.itemRect(0), second = dock.itemRect(1);
            const auto ticks = dock.property("dockAnimationTicks");
            QTest::qWait(recording ? 650 : 250);
            QCOMPARE(dock.property("dockAnimationTicks"), ticks);
            QCOMPARE(dock.m_shelf, shelf);
            QCOMPARE(dock.itemRect(0), first);
            QCOMPARE(dock.itemRect(1), second);
            QCOMPARE(dock.geometry(), band);
        }

        QVERIFY(move(QPointF(dock.width() / 2, -dock.m_base)));
        QTRY_VERIFY(!cursorOverDock());
        QTRY_COMPARE(dock.m_zoomLevel, qreal(0));
        QTRY_VERIFY(!dock.m_tick.isActive());
        QCOMPARE(dock.m_shelf, restShelf);
        QCOMPARE(dock.geometry(), band);
        if (recording)
            QTest::qWait(350);
    }

    void dockFolderContextMenuTracksTileAtEachEdge() {
        auto *preferences = ShellPreferences::instance();
        preferences->restoreGroup("shell/dock/");
        preferences->setValue("shell/dock/magnificationEnabled", false);

        const bool recording = qEnvironmentVariableIsSet("WIDGET_DOCK_MENU_RECORD");
        QWidget backdrop;
        if (recording) {
            backdrop.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
            backdrop.setStyleSheet("background: #263b46");
            backdrop.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
            backdrop.show();
            QVERIFY(QTest::qWaitForWindowExposed(&backdrop));
        }

        ApplicationCatalog applications(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&applications, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        if (recording)
            QTest::qWait(600);

        const qreal inset = ShellAppearance::number("menu.panelInset");
        const int tipInset = qFloor(qRound(inset) - qMin(inset, ShellAppearance::number("dock.menuPointerDepth")));
        const int gap = qRound(ShellAppearance::number("dock.menuAnchorGap"));
        for (const int edge : {0, 1, 2}) {
            if (recording && edge != 0)
                break;
            QVERIFY(preferences->setValue("shell/dock/position", edge));
            const auto tile = std::find_if(dock.m_items.cbegin(), dock.m_items.cend(), [](const auto &item) {
                return item.app.folder && item.app.name == QStringLiteral("下载");
            });
            QVERIFY(tile != dock.m_items.cend());
            const QRect anchor(dock.mapToGlobal(tile->rect.topLeft().toPoint()), tile->rect.size().toSize());
            const QPoint click = dock.mapFromGlobal(anchor.center());
            QContextMenuEvent context(QContextMenuEvent::Mouse, click, anchor.center());
            QApplication::sendEvent(&dock, &context);

            QVERIFY(dock.m_menu->isVisible());
            const QRect frame = dock.m_menu->geometry();
            QVERIFY(dock.screen()->availableGeometry().contains(frame));
            if (edge == 0)
                QCOMPARE(frame.bottom() + 1 - tipInset, anchor.top() - gap);
            else if (edge == 1)
                QCOMPARE(frame.left() + tipInset, anchor.right() + 1 + gap);
            else
                QCOMPARE(frame.right() + 1 - tipInset, anchor.left() - gap);

            const auto actions = dock.m_menu->actions();
            QVERIFY(!actions.isEmpty());
            QCOMPARE(actions.front()->text(), QStringLiteral("排序方式"));
            QCOMPARE(actions.back()->text(), QStringLiteral("打开“下载”"));
            if (recording) {
                qInfo() << "dock menu logical geometry" << frame << "tile" << anchor
                        << "device pixel ratio" << dock.devicePixelRatioF();
                QTest::qWait(750);
                QCOMPARE(dock.m_menu->geometry(), frame);
            }
            QTest::keyClick(dock.m_menu, Qt::Key_Escape);
            QTRY_VERIFY(!dock.m_menu->isVisible());
            if (recording)
                QTest::qWait(350);
        }
    }

    void dockDividerMenuPreservesConfiguredMagnification() {
        auto* preferences = ShellPreferences::instance();
        preferences->restoreGroup("shell/dock/");
        preferences->setValue("shell/dock/magnification", 250);
        ApplicationCatalog applications(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&applications, &windows, [](const QString&) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        const QPoint anchor = dock.mapToGlobal(dock.m_shelf.center().toPoint());
        dock.menu(-1, anchor);
        QVERIFY(dock.m_menu->isVisible());
        QVERIFY(dock.screen()->availableGeometry().contains(dock.m_menu->geometry()));
        const qreal inset = ShellAppearance::number("menu.panelInset");
        const int tipInset = qFloor(qRound(inset) - qMin(inset, ShellAppearance::number("dock.menuPointerDepth")));
        const int gap = qRound(ShellAppearance::number("dock.menuAnchorGap"));
        const int shelfTop = dock.mapToGlobal(dock.m_shelf.topLeft().toPoint()).y();
        QCOMPARE(dock.m_menu->geometry().bottom() + 1 - tipInset, shelfTop - gap);
        QCOMPARE(dock.m_menu->font().pixelSize(), qRound(ShellAppearance::number("dock.menuFont")));
        const auto actions = dock.m_menu->actions();
        QVERIFY(actions.size() >= 4);
        QVERIFY(actions.at(2)->menu());
        QCOMPARE(actions.at(2)->menu()->actions().size(), 3);
        actions.at(1)->trigger();
        QVERIFY(!preferences->value("shell/dock/magnificationEnabled").toBool());
        QCOMPARE(dock.m_magnification, 1.);
        dock.m_menu->hide();
        dock.menu(-1, anchor);
        dock.m_menu->actions().at(1)->trigger();
        QVERIFY(preferences->value("shell/dock/magnificationEnabled").toBool());
        QCOMPARE(preferences->value("shell/dock/magnification").toInt(), 250);
        QVERIFY(dock.m_magnification > 1.);
        dock.m_menu->hide();
    }

    void desktopSearchDestructionNeverWaitsForFileIndex() {
        ApplicationCatalog apps(nullptr, false);
        auto panel = std::make_unique<SearchPanel>(&apps, [](const QString &) {});
        auto gate = std::make_shared<QSemaphore>();
        auto started = std::make_shared<QSemaphore>();
        panel->m_fileWorker.setFuture(QtConcurrent::run([gate, started] {
            started->release();
            gate->acquire();
            return QVector<SearchPanel::FileEntry>{};
        }));
        QTRY_VERIFY(started->available() == 1);
        std::thread releaser([gate] {
            QThread::msleep(450);
            gate->release();
        });
        const auto join = qScopeGuard([&] { releaser.join(); });
        QElapsedTimer close;
        close.start();
        panel.reset();
        const auto closeMs = close.elapsed();
        qInfo() << "search_index_close_ms" << closeMs;
        QVERIFY2(closeMs < 150, "Search destruction waited for the file index worker");
    }

    void desktopSearchDirectoryChangesCancelStaleAndMergeLatestRoots() {
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString first = files.filePath("first"), second = files.filePath("second");
        const QString latest = files.filePath("latest");
        for (const auto &root : {first, second, latest}) {
            QVERIFY(QDir().mkpath(root));
            QFile file(QDir(root).filePath("document.txt"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("index fixture");
        }
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/search/directories", first);
        ApplicationCatalog apps(nullptr, false);
        SearchPanel panel(&apps, [](const QString &) {});
        auto gate = std::make_shared<QSemaphore>();
        auto started = std::make_shared<QSemaphore>();
        const auto release = qScopeGuard([gate] { gate->release(); });
        const auto staleToken = panel.m_fileCancel;
        panel.m_fileIndexBusy = true;
        panel.m_fileWorker.setFuture(QtConcurrent::run([gate, started, first] {
            started->release();
            gate->acquire();
            return QVector<SearchPanel::FileEntry>{{QDir(first).filePath("stale.txt"), "stale.txt", false}};
        }));
        panel.open(false, QGuiApplication::primaryScreen());
        QTRY_VERIFY(started->available() == 1);
        prefs->setValue("shell/search/directories", second);
        prefs->setValue("shell/search/directories", latest);
        QVERIFY(staleToken->load());
        QVERIFY(panel.m_fileIndexBusy);
        QVERIFY(panel.m_fileIndexRestart);
        QVERIFY(panel.m_files.isEmpty());
        gate->release();
        QTRY_VERIFY(!panel.m_fileIndexBusy);
        QCOMPARE(panel.m_files.size(), 1);
        QCOMPARE(panel.m_files.first().path, QDir(latest).filePath("document.txt"));
        QVERIFY(!panel.m_fileIndexRestart);
        QCOMPARE(panel.property("fileIndexCount").toInt(), 1);
        panel.hide();
        prefs->setValue("shell/search/directories", first);
        QVERIFY(panel.m_files.isEmpty());
        QVERIFY(!panel.m_fileIndexBusy);
        panel.open(false, QGuiApplication::primaryScreen());
        QTRY_VERIFY(!panel.m_fileIndexBusy);
        QCOMPARE(panel.m_files.size(), 1);
        QCOMPARE(panel.m_files.first().path, QDir(first).filePath("document.txt"));
        const auto canceled = std::make_shared<std::atomic_bool>(true);
        QVERIFY(SearchPanel::indexFiles({latest}, canceled).isEmpty());
        qInfo() << "search_index_latest_roots_committed" << true << "hidden_rebuild_deferred" << true;
    }

    void desktopLaunchQueueKeepsUiResponsiveAndCommitsOnlyCompletedRequests() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/recent", QStringList{});
        auto gate = std::make_shared<QSemaphore>();
        auto started = std::make_shared<QSemaphore>();
        const auto release = qScopeGuard([gate] { gate->release(32); });
        auto *uiThread = QThread::currentThread();
        auto offUi = std::make_shared<std::atomic<bool>>(true);
        ApplicationCatalog apps(nullptr, false,
            [gate, started, offUi, uiThread](const QString &target, const QStringList &) {
                if (QThread::currentThread() == uiThread)
                    offUi->store(false);
                started->release();
                gate->acquire();
                if (target == "throws.exe")
                    throw std::runtime_error("fixture launch failure");
                return target != "failure.exe";
            });
        QSignalSpy launched(&apps, &ApplicationCatalog::launched);
        QSignalSpy failed(&apps, &ApplicationCatalog::failed);
        QElapsedTimer submit;
        submit.start();
        for (int i = 0; i < 16; ++i)
            QVERIFY(apps.launch(QString("queued-%1.exe").arg(i)));
        const auto submitMs = submit.elapsed();
        QVERIFY2(submitMs < 200, "Launch submission blocked the UI thread");
        QVERIFY(!apps.launch("overflow.exe"));
        QCOMPARE(failed.count(), 1);
        QTRY_VERIFY(started->available() == 1);
        QVERIFY(offUi->load());
        bool heartbeat = false;
        QTimer::singleShot(0, &apps, [&] { heartbeat = true; });
        QTRY_VERIFY(heartbeat);
        QCOMPARE(launched.count(), 0);
        QCOMPARE(prefs->value("shell/recent").toStringList(), QStringList{});
        QCOMPARE(apps.m_launchQueue.size(), 15);
        gate->release();
        QTRY_COMPARE(launched.count(), 1);
        QCOMPARE(launched.first().first().toString(), QString("queued-0.exe"));
        QCOMPARE(prefs->value("shell/recent").toStringList(), QStringList{"queued-0.exe"});
        gate->release(15);
        QTRY_COMPARE(launched.count(), 16);
        for (int i = 0; i < 16; ++i)
            QCOMPARE(launched[i].first().toString(), QString("queued-%1.exe").arg(i));
        const auto recent = prefs->value("shell/recent").toStringList();
        QVERIFY(apps.launch("failure.exe"));
        gate->release();
        QTRY_COMPARE(failed.count(), 2);
        QCOMPARE(launched.count(), 16);
        QCOMPARE(prefs->value("shell/recent").toStringList(), recent);
        QVERIFY(apps.launch("throws.exe"));
        gate->release();
        QTRY_COMPARE(failed.count(), 3);
        QCOMPARE(prefs->value("shell/recent").toStringList(), recent);
        qInfo() << "launch_submit_16_ms" << submitMs << "worker_off_ui" << offUi->load();
    }

    void desktopLaunchDestructionDropsQueuedWorkAndLateResults() {
        auto gate = std::make_shared<QSemaphore>();
        auto started = std::make_shared<QSemaphore>();
        auto finished = std::make_shared<QSemaphore>();
        auto calls = std::make_shared<std::atomic<int>>(0);
        const auto release = qScopeGuard([gate] { gate->release(4); });
        const auto recent = ShellPreferences::instance()->value("shell/recent").toStringList();
        auto apps = std::make_unique<ApplicationCatalog>(nullptr, false,
            [gate, started, finished, calls](const QString &, const QStringList &) {
                ++*calls;
                started->release();
                gate->acquire();
                finished->release();
                return true;
            });
        QVERIFY(apps->launch("running.exe"));
        QVERIFY(apps->launch("never-started.exe"));
        QTRY_VERIFY(started->available() == 1);
        QElapsedTimer closing;
        closing.start();
        apps.reset();
        const auto closeMs = closing.elapsed();
        QVERIFY2(closeMs < 200, "Destroying catalog waited on a shell worker");
        gate->release();
        QTRY_VERIFY(finished->available() == 1);
        QTest::qWait(30);
        QCOMPARE(calls->load(), 1);
        QCOMPARE(ShellPreferences::instance()->value("shell/recent").toStringList(), recent);
        qInfo() << "launch_catalog_close_ms" << closeMs;
        for (bool succeeds : {true, false}) {
            auto counter = std::make_shared<std::atomic<int>>(0);
            QPointer<ApplicationCatalog> catalog = new ApplicationCatalog(nullptr, false,
                [counter, succeeds](const QString &, const QStringList &) {
                    ++*counter;
                    return succeeds;
                });
            if (succeeds)
                connect(catalog, &ApplicationCatalog::launched, this, [catalog] { delete catalog.data(); });
            else
                connect(catalog, &ApplicationCatalog::failed, this, [catalog] { delete catalog.data(); });
            QVERIFY(catalog->launch("delete-on-result.exe"));
            QVERIFY(catalog->launch("must-stay-queued.exe"));
            QTRY_VERIFY(catalog.isNull());
            QCOMPARE(counter->load(), 1);
        }
    }

    void desktopNativeLaunchDeliversUnicodeDocumentsAndReportsPartialFailures() {
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString executable = files.filePath("macdows-launch-fixture.exe");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), executable));
        const auto oldDirectory = qgetenv("MACDOWS_LAUNCH_FIXTURE_DIR");
        const bool wasSet = qEnvironmentVariableIsSet("MACDOWS_LAUNCH_FIXTURE_DIR");
        qputenv("MACDOWS_LAUNCH_FIXTURE_DIR", files.path().toUtf8());
        const auto restore = qScopeGuard([oldDirectory, wasSet] {
            if (wasSet) qputenv("MACDOWS_LAUNCH_FIXTURE_DIR", oldDirectory);
            else qunsetenv("MACDOWS_LAUNCH_FIXTURE_DIR");
        });
        ApplicationCatalog apps(nullptr, false);
        QSignalSpy launched(&apps, &ApplicationCatalog::launched);
        QSignalSpy failed(&apps, &ApplicationCatalog::failed);
        const auto readReport = [&](const QStringList &arguments) {
            QFile report(desktopLaunchFixtureReport(files.path(), arguments));
            if (!report.open(QIODevice::ReadOnly)) return QJsonObject{};
            return QJsonDocument::fromJson(report.readAll()).object();
        };
        QVERIFY(apps.launch(executable));
        QTRY_COMPARE(launched.count(), 1);
        QTRY_VERIFY(!readReport({}).isEmpty());
        auto report = readReport({});
        QJsonArray evidence{report};
        QCOMPARE(QDir::fromNativeSeparators(report["executable"].toString()), executable);
        QVERIFY(report["pid"].toString().toULongLong() != quint64(QCoreApplication::applicationPid()));
        const QString first = files.filePath(QStringLiteral("第一份 文档.txt"));
        const QString second = files.filePath("second file.txt");
        const QString folder = files.filePath(QStringLiteral("尾部 空格目录")) + '/';
        QVERIFY(QDir().mkpath(folder));
        for (const auto &path : {first, second}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("original fixture contents");
        }
        QVERIFY(apps.launch(executable, {first, second, folder, files.filePath("missing.txt")}));
        QTRY_COMPARE(launched.count(), 2);
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(failed.first().first().toString().contains("missing.txt"));
        for (const auto &path : {first, second, folder}) {
            const QStringList expected{QDir::toNativeSeparators(path)};
            QTRY_VERIFY(!readReport(expected).isEmpty());
            QCOMPARE(readReport(expected)["arguments"].toArray(), QJsonArray::fromStringList(expected));
            evidence.append(readReport(expected));
        }
        QVERIFY(apps.launch(files.filePath("moved-away.exe")));
        QTRY_COMPARE(failed.count(), 2);
        QCOMPARE(launched.count(), 2);
        QCOMPARE(ShellPreferences::instance()->value("shell/recent").toStringList().first(), executable);
        for (const auto &path : {first, second}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("original fixture contents"));
        }
        QFile evidenceFile("artifacts/desktop-native-launch-verified.json");
        QVERIFY(evidenceFile.open(QIODevice::WriteOnly));
        evidenceFile.write(QJsonDocument(QJsonObject{
            {"reports", evidence}, {"originalDocumentsIntact", true},
            {"launchedSignals", launched.count()}, {"failedSignals", failed.count()},
            {"physicalDeviceOrUserFileOperations", false}}).toJson(QJsonDocument::Indented));
        qInfo() << "native_launch_reports" << 4 << "original_documents_intact" << true;
    }

    void desktopDockDocumentDropUsesCurrentPositionAndRejectsUnsupportedTargets() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        const QString a = "D:/dock-fixture/Alpha.exe", b = "D:/dock-fixture/Beta.exe";
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString first = files.filePath(QStringLiteral("第一份 文档.txt"));
        const QString second = files.filePath("second document.pdf");
        for (const auto &path : {first, second}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("document");
        }
        QList<QPair<QString, QStringList>> requests;
        bool allow = true;
        ApplicationCatalog apps(nullptr, false,
                                [&](const QString &target, const QStringList &docs) {
                                    requests.append({target, docs});
                                    return allow;
                                });
        for (const auto &id : {a, b, files.path()}) {
            DesktopApplication app;
            app.id = app.target = id;
            app.name = QFileInfo(id).fileName();
            app.folder = id == files.path();
            apps.m_apps.append(app);
        }
        prefs->setValue("shell/dock/pins",
                        QStringList{a, b, files.path(), "builtin:settings", "builtin:launchpad"});
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        auto center = [&](const QString &id) {
            for (const auto &item : dock.m_items)
                if (item.app.id == id)
                    return item.rect.center();
            return QPointF(-1000, -1000);
        };
        auto drop = [&](QPointF where, const QList<QUrl> &urls) {
            QMimeData mime;
            mime.setUrls(urls);
            QDropEvent event(where, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            dock.dropEvent(&event);
            return event.isAccepted();
        };
        dock.m_hovered = 0; // No mouse move is delivered while dragging.
        QSignalSpy launched(&apps, &ApplicationCatalog::launched);
        QSignalSpy failed(&apps, &ApplicationCatalog::failed);
        QVERIFY(drop(center(b), {QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)}));
        QTRY_COMPARE(launched.count(), 1);
        QCOMPARE(requests.size(), 1);
        QCOMPARE(requests.first().first, b);
        QCOMPARE(requests.first().second, QStringList({first, second}));
        QCOMPARE(launched.count(), 1);
        QCOMPARE(prefs->value("shell/recent").toStringList().first(), b);
        for (const auto &id : {QString("builtin:settings"),
                               QString("builtin:launchpad"), QString("builtin:trash")})
            QVERIFY(!drop(center(id), {QUrl::fromLocalFile(first)}));
        QVERIFY(!drop(QPointF(-1000, -1000), {QUrl::fromLocalFile(first)}));
        QVERIFY(!drop(center(a), {QUrl("https://example.invalid/document.txt"),
                                  QUrl::fromLocalFile(files.filePath("missing.txt"))}));
        QCOMPARE(requests.size(), 1);
        allow = false;
        QVERIFY(drop(center(a), {QUrl::fromLocalFile(first)}));
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(requests.size(), 2);
        QCOMPARE(launched.count(), 1);
        QCOMPARE(prefs->value("shell/recent").toStringList().first(), b);
    }

    void desktopDockExternalDropsNeverReportMovingOriginals() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString document = files.filePath("original.txt");
        QFile file(document);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("original contents");
        file.close();
        ApplicationCatalog apps(nullptr, false);
        QSignalSpy opened(&apps, &ApplicationCatalog::finderRequested);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        const QPoint point = dock.itemRect(0).center().toPoint();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(document)});
        for (const auto actions :
             {Qt::DropActions(Qt::CopyAction | Qt::MoveAction),
              Qt::DropActions(Qt::LinkAction | Qt::MoveAction), Qt::DropActions(Qt::MoveAction)}) {
            const auto expected = actions.testFlag(Qt::CopyAction)   ? Qt::CopyAction
                                  : actions.testFlag(Qt::LinkAction) ? Qt::LinkAction
                                                                     : Qt::IgnoreAction;
            QDragEnterEvent enter(point, actions, &mime, Qt::LeftButton, Qt::NoModifier);
            enter.setDropAction(Qt::MoveAction);
            dock.dragEnterEvent(&enter);
            QCOMPARE(enter.isAccepted(), expected != Qt::IgnoreAction);
            if (enter.isAccepted())
                QCOMPARE(enter.dropAction(), expected);
            QDragMoveEvent move(point, actions, &mime, Qt::LeftButton, Qt::NoModifier);
            move.setDropAction(Qt::MoveAction);
            dock.dragMoveEvent(&move);
            QCOMPARE(move.isAccepted(), expected != Qt::IgnoreAction);
            if (move.isAccepted())
                QCOMPARE(move.dropAction(), expected);
            QDropEvent drop(point, actions, &mime, Qt::LeftButton, Qt::NoModifier);
            drop.setDropAction(Qt::MoveAction);
            dock.dropEvent(&drop);
            QCOMPARE(drop.isAccepted(), expected != Qt::IgnoreAction);
            if (drop.isAccepted())
                QCOMPARE(drop.dropAction(), expected);
            QVERIFY(!dock.m_dropActive);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("original contents"));
            file.close();
        }
        QCOMPARE(opened.count(), 2);
        for (const auto &request : opened)
            QCOMPARE(request.first().toString(), QDir::cleanPath(document));
    }

    void desktopDockMixedDropPinsOnceAndKeepsOriginalDocumentTarget() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString a = "D:/dock-fixture/Alpha.exe", b = "D:/dock-fixture/Beta.exe";
        const QString added = files.filePath("Added.exe"), doc = files.filePath("read me.txt");
        for (const auto &path : {added, doc}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("fixture");
        }
        QString launchedTarget;
        QStringList launchedDocuments;
        ApplicationCatalog apps(nullptr, false,
                                [&](const QString &target, const QStringList &docs) {
                                    launchedTarget = target;
                                    launchedDocuments = docs;
                                    return true;
                                });
        for (const auto &id : {a, b, added, files.path()}) {
            DesktopApplication app;
            app.id = app.target = id;
            app.name = QFileInfo(id).fileName();
            app.folder = id == files.path();
            apps.m_apps.append(app);
        }
        prefs->setValue("shell/dock/pins", QStringList{a, b});
        QSignalSpy completed(&apps, &ApplicationCatalog::launched);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        QPointF where = dock.itemRect(1).center();
        where.rx() -= dock.itemRect(1).width() * .2;
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(files.path()), QUrl::fromLocalFile(added),
                      QUrl::fromLocalFile(doc), QUrl::fromLocalFile(added)});
        QSignalSpy changed(prefs, &ShellPreferences::changed);
        QDropEvent event(where, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        dock.dropEvent(&event);
        QVERIFY(event.isAccepted());
        QCOMPARE(dock.pinned(), QStringList({a, files.path(), added, b}));
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(launchedTarget, b);
        QCOMPARE(launchedDocuments, QStringList({doc}));
        int pinWrites = 0;
        for (const auto &row : changed)
            pinWrites += row.first().toString() == "shell/dock/pins";
        QCOMPARE(pinWrites, 1);
        QCOMPARE(AppSettings().value("shell/dock/pins").toStringList(), dock.pinned());
    }

    void desktopDockLaunchBounceFollowsNativeParabolicArcs() {
        QCOMPARE(DockWindow::launchBounceFraction(0), 0.);
        QCOMPARE(DockWindow::launchBounceFraction(125), .75);
        QCOMPARE(DockWindow::launchBounceFraction(250), 1.);
        QCOMPARE(DockWindow::launchBounceFraction(500), 0.);
        QCOMPARE(DockWindow::launchBounceFraction(663), .5);
        QCOMPARE(DockWindow::launchBounceFraction(826), 0.);
        QCOMPARE(DockWindow::launchBounceFraction(932), .25);
        QCOMPARE(DockWindow::launchBounceFraction(1038), 0.);
        QCOMPARE(DockWindow::launchBounceFraction(1100), 0.);

        ShellPreferences::instance()->setValue("shell/dock/enabled", false);
        ShellPreferences::instance()->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        QVERIFY(dock.m_items.size() >= 2);
        dock.m_items[0].launchBounce.start();
        dock.m_items[1].launchBounce.start();
        dock.refreshItems();
        QVERIFY(dock.m_items[0].launchBounce.isValid());
        QVERIFY(dock.m_items[1].launchBounce.isValid());
        qApp->setProperty("desktopReduceMotion", true);
        dock.tick();
        QVERIFY(!dock.m_items[0].launchBounce.isValid());
        QVERIFY(!dock.m_items[1].launchBounce.isValid());
    }

    void desktopDockAutoHideReversesFromDisplayedPosition() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});

        dock.setVisibilityTarget(0);
        QVERIFY(dock.m_visibilityClock.isValid());
        const qreal fullDuration = dock.m_visibilityDurationMs;
        QVERIFY(fullDuration > 0);

        // Reverse from the last displayed position in the outgoing transition.
        dock.m_visible = .95;
        dock.setVisibilityTarget(1);
        QCOMPARE(dock.m_visible, .95);
        QCOMPARE(dock.m_visibilityStart, .95);
        QVERIFY(dock.m_visibilityDurationMs < fullDuration);

        qApp->setProperty("desktopReduceMotion", true);
        dock.tick();
        QCOMPARE(dock.m_visible, 1.);
        QVERIFY(!dock.m_visibilityClock.isValid());
    }

    void desktopDockDragLifetimeKeepsAutoHideOpenAndCleansOnLeave() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/autoHide", true);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        ApplicationCatalog apps(nullptr, false);
        WindowModel windows(nullptr, false);
        DockWindow dock(&apps, &windows, [](const QString &) {});
        const QPoint point = dock.itemRect(0).center().toPoint();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile("D:/document.txt")});
        QDragEnterEvent enter(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        dock.dragEnterEvent(&enter);
        QVERIFY(enter.isAccepted());
        QVERIFY(dock.m_dropActive);
        QCOMPARE(dock.m_pointer.toPoint(), point);
        dock.m_visibilityTarget = 0;
        dock.updateAutoHide();
        QCOMPARE(dock.m_visibilityTarget, 1.);
        QVERIFY(!dock.m_left.isValid());
        QDragMoveEvent move(point + QPoint(8, 0), Qt::CopyAction, &mime, Qt::LeftButton,
                            Qt::NoModifier);
        dock.dragMoveEvent(&move);
        QCOMPARE(dock.m_pointer.toPoint(), point + QPoint(8, 0));
        QDragLeaveEvent leave;
        dock.dragLeaveEvent(&leave);
        QVERIFY(!dock.m_dropActive);
        QCOMPARE(dock.m_hovered, -1);
        QVERIFY(dock.m_left.isValid());
        dock.m_dragging = true;
        dock.m_visibilityTarget = 0;
        dock.updateAutoHide();
        QCOMPARE(dock.m_visibilityTarget, 1.);
        dock.m_dragging = false;
        dock.trackDrag(point, {});
        dock.applyPreferences();
        QVERIFY(!dock.m_dropActive);
        QVERIFY(!dock.m_tick.isActive());
        QVERIFY(!dock.m_edgePoll.isActive());
        QMimeData remote;
        remote.setUrls({QUrl("https://example.invalid/remote.exe")});
        QDragEnterEvent rejected(point, Qt::CopyAction, &remote, Qt::LeftButton, Qt::NoModifier);
        dock.dragEnterEvent(&rejected);
        QVERIFY(!rejected.isAccepted());
        QVERIFY(!dock.m_dropActive);
    }

    void desktopDockMinimizedItemsRespectSettingAndScreenBounds() {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/dock/minimizeIntoApp", false);
        prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"});
        ApplicationCatalog apps(nullptr, false);
        WindowModel model(nullptr, false);
        DesktopWindow window;
        window.id = 123;
        window.title = "Minimized document";
        window.executable = QCoreApplication::applicationFilePath();
        window.minimized = true;
        model.m_windows = {window};
        DockWindow dock(&apps, &model, [](const QString &) {});
        const auto independentCount = [&] {
            return std::count_if(dock.m_items.begin(), dock.m_items.end(),
                                 [](const auto &item) { return item.window != 0; });
        };
        QCOMPARE(independentCount(), 1);
        prefs->setValue("shell/dock/minimizeIntoApp", true);
        QCOMPARE(independentCount(), 0);
        for (int position : {0, 1, 2}) {
            prefs->setValue("shell/dock/position", position);
            QVERIFY(dock.edgeAt(position == 0 ? QPointF(dock.width()/2, dock.height()-1)
                                : QPointF(position == 1 ? 1 : dock.width()-1, dock.height()/2)));
            QVERIFY(!dock.edgeAt(QPointF(-200, -200)));
            QVERIFY(!dock.edgeAt(QPointF(dock.width()+200, dock.height()+200)));
        }
        prefs->setValue("shell/dock/size", 80);
        for (const auto& item : dock.m_items)
            QVERIFY(qAbs(item.size-dock.m_base) < .01);
    }

    void desktopMenusRetireOwnedSubmenusWithoutDeletingBorrowedMenus() {
        LiquidGlassMenu root(QApplication::font());
        auto* borrowed = new LiquidGlassMenu(QApplication::font());
        QPointer<LiquidGlassMenu> borrowedGuard(borrowed);
        for (int i=0; i<12; ++i) {
            auto* owned = new LiquidGlassMenu(QApplication::font(), &root);
            owned->addAction("One");
            root.addMenu(owned);
            root.addMenu(borrowed);
            root.clear();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QVERIFY(borrowedGuard);
            QVERIFY(root.findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly).isEmpty());
        }
        delete borrowed;
    }

    void desktopSettingsSlidersFlushWhenHiddenOrDestroyed() {
        auto* prefs = ShellPreferences::instance();
        {
            auto dialog = std::make_unique<SettingsDialog>(true);
            DesktopSettings::populate(*dialog);
            auto* slider = dialog->findChild<QSlider*>("shell/dock/size");
            QVERIFY(slider);
            slider->setValue(83);
            dialog.reset();
            QCOMPARE(prefs->value("shell/dock/size").toInt(), 83);
            QCOMPARE(AppSettings().value("shell/dock/size").toInt(), 83);
        }
        SettingsDialog dialog(true);
        DesktopSettings::populate(dialog);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        dialog.findChild<QSlider*>("shell/dock/size")->setValue(71);
        dialog.hide();
        QCOMPARE(prefs->value("shell/dock/size").toInt(), 71);
    }

    void desktopSpotlightClipboardRetentionFiltersCurrentResults() {
        auto *preferences = ShellPreferences::instance();
        const QString accessKey = QStringLiteral("shell/search/clipboard");
        const QString retentionKey = QStringLiteral("shell/search/clipboardRetention");
        const auto access = preferences->value(accessKey);
        const auto retention = preferences->value(retentionKey);
        const auto restorePreferences = qScopeGuard([&] {
            preferences->setValue(accessKey, access);
            preferences->setValue(retentionKey, retention);
        });
        QVERIFY(preferences->setValue(accessKey, true));
        QVERIFY(preferences->setValue(retentionKey, 1));

        ApplicationCatalog apps(nullptr, false);
        SearchPanel panel(&apps, {});
        panel.m_category = QStringLiteral("clipboard");
        constexpr qint64 hour = 60 * 60 * 1000;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        panel.m_clipboardItems = {
            {"recent", "recent text", {}, {}, {}, now - 20 * 60 * 1000},
            {"short-boundary", "older text", {}, {}, {}, now - hour / 2},
            {"day-old", "day-old text", {}, {}, {}, now - 24 * hour},
            {"week-boundary", "oldest text", {}, {}, {}, now - 7 * 24 * hour}
        };
        const auto names = [&] {
            QStringList ids;
            for (const auto &result : std::as_const(panel.m_results)) {
                if (result.id == "recent" || result.id == "short-boundary"
                    || result.id == "day-old" || result.id == "week-boundary")
                    ids.append(result.id);
            }
            return ids;
        };

        panel.rebuild();
        QCOMPARE(names(), (QStringList{"recent", "short-boundary"}));
        QVERIFY(preferences->setValue(retentionKey, 0));
        QCOMPARE(names(), QStringList{"recent"});
        QVERIFY(preferences->setValue(retentionKey, 2));
        QCOMPARE(names(), (QStringList{"recent", "short-boundary", "day-old"}));
        panel.setQuery("day-old");
        QCOMPARE(names(), QStringList{"day-old"});
        QVERIFY(preferences->setValue(retentionKey, 1));
        QVERIFY(names().isEmpty());
        QCOMPARE(panel.m_clipboardItems.size(), 4);
    }

    void desktopSearchSwitchesModesAndExpandsWithoutClosing() {
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled", false);
        prefs->setValue("shell/bar/enabled", false);
        DesktopController controller(nullptr, false);
        controller.dispatch("search");
        SearchPanel* panel = nullptr;
        for (auto* widget : QApplication::topLevelWidgets())
            if (auto* search = dynamic_cast<SearchPanel*>(widget)) panel = search;
        QVERIFY(panel);
        QVERIFY(QTest::qWaitForWindowExposed(panel));
        QVERIFY(panel->compact());
        const int compactHeight = panel->height();
        controller.dispatch("launchpad");
        QVERIFY(panel->isVisible());
        QVERIFY(panel->launchpadMode());
        QVERIFY(panel->height() > compactHeight);
        controller.dispatch("search");
        QVERIFY(panel->isVisible());
        QVERIFY(panel->compact());
        panel->setQuery("settings");
        QVERIFY(panel->height() > compactHeight);
        panel->setQuery("");
        QCOMPARE(panel->height(), compactHeight);
        controller.dispatch("search");
        QVERIFY(!panel->isVisible());
    }

    void desktopStagePlanPreservesManuallyMinimizedWindows() {
        WindowModel model(nullptr, false);
        auto make = [](quintptr id, QString app, bool minimized) {
            DesktopWindow result; result.id=id; result.executable=app; result.minimized=minimized;
            return result;
        };
        model.m_windows = {make(1,"A.exe",false), make(2,"A.exe",false),
                           make(3,"B.exe",false), make(4,"B.exe",true),
                           make(5,"A.exe",true)};
        model.m_stageHidden.insert(5);
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/stage/allWindows",0);
        const auto all = model.stagePlan(1);
        QCOMPARE(all.restore,QVector<quintptr>{5});
        QCOMPARE(all.minimize,QVector<quintptr>{3});
        prefs->setValue("shell/stage/allWindows",1);
        const auto single = model.stagePlan(1);
        QVERIFY(single.restore.isEmpty());
        QCOMPARE(single.minimize,(QVector<quintptr>{2,3}));
        QVERIFY(model.stagePlan(99).minimize.isEmpty());
    }

    void desktopOverviewReusesThumbnailsAndReleasesOnHide() {
        ColorWindow source;
        source.setGeometry(70,90,360,230);
        source.show();
        QVERIFY(QTest::qWaitForWindowExposed(&source));
        WindowModel model(nullptr,false);
        DesktopWindow entry;
        entry.id=source.winId();entry.title="Preview";entry.executable=QCoreApplication::applicationFilePath();
        model.m_windows={entry};
        WindowOverview overview(&model,false,[](const QString&){});
        overview.open(QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&overview));
        QCOMPARE(overview.m_entries.size(),1);
        const auto thumbnail=overview.m_entries.first().thumbnail;
#ifdef Q_OS_WIN
        QVERIFY(thumbnail);
#endif
        for (int i=0;i<20;++i) {
            overview.synchronize();
            QCOMPARE(overview.m_entries.first().thumbnail,thumbnail);
        }
        overview.hide();
        QCOMPARE(overview.m_entries.first().thumbnail,quintptr(0));
    }


    void desktopThemeRejectsOverlappingInvalidGroupsAndPreservesIndependentOverrides() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile bundled(":/desktop/theme.json");
        QVERIFY(bundled.open(QIODevice::ReadOnly));
        const auto defaults = QJsonDocument::fromJson(bundled.readAll()).object();
        const QJsonObject overrides{{"schemaVersion", 999},
            {"metricBounds", QJsonObject{{"finder.rowHeight", QJsonArray{-100, 1000}}}},
            {"metricRelations", QJsonArray{}}, {"finder.rowHeight", -1},
            {"widget.dictionary.definitionTop", .55}, {"widget.dictionary.footerTop", .65},
            {"widget.dictionary.footerHeight", .32}, {"motion.windowOpenMs", 217},
            {"widget.dictionary.titleInk", "#ff34aabb"}};
        QFile input(directory.filePath("override.json"));
        QVERIFY(input.open(QIODevice::WriteOnly));
        input.write(QJsonDocument(overrides).toJson()); input.close();
        const auto outputPath = directory.filePath("effective.json");
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("MACDOWSOS_SHELL_THEME", input.fileName());
        child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(), {"--desktop-theme-probe", outputPath});
        QVERIFY2(child.waitForFinished(10000), qPrintable(child.errorString()));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        QFile output(outputPath);
        QVERIFY2(output.open(QIODevice::ReadOnly), child.readAllStandardError().constData());
        const auto effective = QJsonDocument::fromJson(output.readAll()).object();
        // A late body-height rejection restores footerTop; this must cause the
        // earlier footer-sum rule to be re-evaluated and restore footerHeight.
        for (const auto& key : {"schemaVersion", "metricBounds", "metricRelations", "finder.rowHeight",
                               "widget.dictionary.definitionTop", "widget.dictionary.footerTop",
                               "widget.dictionary.footerHeight"})
            QCOMPARE(effective.value(key), defaults.value(key));
        QCOMPARE(effective.value("motion.windowOpenMs").toInt(), 217);
        QCOMPARE(effective.value("widget.dictionary.titleInk").toString(), QString("#ff34aabb"));
    }

    void desktopGenieMeshMatchesNativePhasesAndEndsAtDock() {
        const QRectF source(100, 100, 600, 400);
        const QRectF target(480, 800, 48, 32);
        using DesktopWindowMotion::genieMesh;

        const auto checkRow = [](const DesktopWindowMotion::GenieRow &row,
                                 qreal y, qreal left, qreal right) {
            QVERIFY(qAbs(row.y - y) < 0.00001);
            QVERIFY(qAbs(row.left - left) < 0.00001);
            QVERIFY(qAbs(row.right - right) < 0.00001);
        };
        const auto start = genieMesh(source, target, 0.0);
        QCOMPARE(start.size(), 2);
        checkRow(start.front(), 100, 100, 700);
        checkRow(start.back(), 500, 100, 700);

        const auto middle = genieMesh(source, target, 0.5);
        QVERIFY(middle.size() > 4);
        checkRow(middle.front(), 370.632743196, 223.118444114, 644.272704243);
        checkRow(middle.back(), 770.632743196, 476.438854650, 529.611886843);

        const auto entering = genieMesh(source, target, 0.8);
        QVERIFY(entering.size() > 2);
        checkRow(entering.front(), 713.173565805, 465.756107494, 534.447235555);
        checkRow(entering.back(), 832, 480, 528);

        const QRectF overlapping(480, 475, 48, 32);
        const auto retracting = genieMesh(source, overlapping, 0.2);
        QVERIFY(retracting.size() > 2);
        checkRow(retracting.front(), 86.193394209, 100, 700);

        for (const QRectF &destination : {target, overlapping}) {
            for (int percent = 1; percent < 100; ++percent) {
                const auto rows = genieMesh(source, destination, percent / 100.0);
                QVERIFY(rows.size() >= 2 && rows.size() <= 67);
                for (qsizetype i = 0; i < rows.size(); ++i) {
                    QVERIFY(rows[i].left < rows[i].right);
                    if (i)
                        QVERIFY(rows[i - 1].y < rows[i].y);
                }
            }
        }

        const auto end = genieMesh(source, target, 1.0);
        QCOMPARE(end.size(), 2);
        checkRow(end.front(), 800, 480, 528);
        checkRow(end.back(), 832, 480, 528);
    }

    void desktopMinimizeMotionSettingCancelsFramesAndPreservesSystemAttributes_data() {
        QTest::addColumn<int>("effect");
        QTest::newRow("scale") << 0;
        QTest::newRow("genie") << DesktopWindowMotion::Genie;
    }

    void desktopMinimizeMotionSettingCancelsFramesAndPreservesSystemAttributes() {
#ifdef Q_OS_WIN
        QFETCH(int, effect);
        ColorWindow source;
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", true);
        WindowModel model(nullptr, false);
        source.setWindowTitle("Motion lifecycle source");
        source.setGeometry(100,100,340,220);
        source.show();
        QVERIFY(QTest::qWaitForWindowExposed(&source));
        const auto hwnd = reinterpret_cast<HWND>(source.winId());
        const auto style = GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        BOOL before = FALSE;
        QVERIFY(SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_NCRENDERING_ENABLED, &before, sizeof(before))));
        auto cleanup = qScopeGuard([&] { DesktopWindowMotion::cancelAll(); source.showNormal(); });
        QVERIFY(DesktopWindowMotion::minimize(source.winId(), QRect(200,600,45,45), effect));
        bool hasFrame = false;
        for (auto* widget : QApplication::topLevelWidgets())
            hasFrame |= widget->objectName() == "desktopMinimizeFrame";
        QVERIFY(hasFrame);
        // The preference change must remove the live compositor frame immediately.
        prefs->setValue("shell/motion", false);
        for (auto* widget : QApplication::topLevelWidgets())
            QVERIFY(widget->objectName() != "desktopMinimizeFrame");
        QTRY_VERIFY_WITH_TIMEOUT(IsIconic(hwnd), 1000);
        BOOL after = !before;
        QVERIFY(SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_NCRENDERING_ENABLED, &after, sizeof(after))));
        QCOMPARE(after, before);
        QCOMPARE(GetWindowLongPtrW(hwnd,GWL_EXSTYLE),style);
        for (auto* widget : QApplication::topLevelWidgets())
            QVERIFY(widget->objectName() != "desktopMinimizeFrame");
#endif
    }

    void desktopGenieAnimatesRetainedThumbnailAfterExternalMinimize() {
#ifdef Q_OS_WIN
        ShellPreferences::instance()->setValue("shell/motion", true);
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        const WId id = fixture.windows[1];
        const auto hwnd = reinterpret_cast<HWND>(id);
        RECT position{};
        QVERIFY(GetWindowRect(hwnd, &position));
        const QRect bounds(position.left, position.top,
                           position.right - position.left, position.bottom - position.top);
        QVERIFY(ShowWindowAsync(hwnd, SW_MINIMIZE));
        QTRY_VERIFY_WITH_TIMEOUT(IsIconic(hwnd), 2000);

        auto cleanup = qScopeGuard([] { DesktopWindowMotion::cancelAll(); });
        const QPoint dock = QGuiApplication::primaryScreen()->availableGeometry().bottomLeft();
        QVERIFY(DesktopWindowMotion::animateNativeMinimize(id, bounds,
            QRect(dock + QPoint(50, -48), QSize(48, 48)), DesktopWindowMotion::Genie, 0));
        const auto hasVisibleFrame = [] {
            for (auto *widget : QApplication::topLevelWidgets())
                if (widget->isVisible() && widget->objectName() == "desktopMinimizeFrame")
                    return true;
            return false;
        };
        QVERIFY(hasVisibleFrame());
        QTRY_VERIFY_WITH_TIMEOUT(!hasVisibleFrame(), 2000);
        QVERIFY(IsIconic(hwnd));
#endif
    }

    void desktopDockRestoresMinimizedWindowWithReverseGenie_data() {
        QTest::addColumn<bool>("intoApp");
        QTest::addColumn<bool>("initiallyMinimized");
        QTest::addColumn<bool>("interrupt");
        QTest::newRow("independent-tile") << false << false << false;
        QTest::newRow("app-tile-existing-window") << true << true << false;
        QTest::newRow("disable-motion-midway") << false << false << true;
    }

    void desktopDockRestoresMinimizedWindowWithReverseGenie() {
#ifdef Q_OS_WIN
        QFETCH(bool, intoApp);
        QFETCH(bool, initiallyMinimized);
        QFETCH(bool, interrupt);
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/motion", true));
        QVERIFY(prefs->setValue("shell/dock/enabled", true));
        QVERIFY(prefs->setValue("shell/dock/autoHide", false));
        QVERIFY(prefs->setValue("shell/dock/position", intoApp ? 1 : 0));
        QVERIFY(prefs->setValue("shell/dock/minimizeIntoApp", intoApp));
        QVERIFY(prefs->setValue("shell/dock/pins", QStringList{"builtin:finder"}));
        QVERIFY(prefs->setValue("shell/dock/minimizeAnimation", DesktopWindowMotion::Genie));
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        const WId id = fixture.windows[initiallyMinimized ? 2 : 1];
        const auto hwnd = reinterpret_cast<HWND>(id);
        WindowModel model(nullptr, false);
        const auto snapshot = [&] {
            auto windows = WindowModel::enumerate();
            windows.erase(std::remove_if(windows.begin(), windows.end(),
                [id](const DesktopWindow &window) { return window.id != id; }), windows.end());
            return windows;
        };
        model.acceptSnapshot(snapshot(), false);
        QCOMPARE(model.windows().size(), 1);
        if (!initiallyMinimized) {
            QVERIFY(!model.windows().front().lastVisibleBounds.isEmpty());
            QVERIFY(ShowWindowAsync(hwnd, SW_MINIMIZE));
            QTRY_VERIFY_WITH_TIMEOUT(IsIconic(hwnd), 2000);
            model.acceptSnapshot(snapshot(), false);
            QVERIFY(!model.windows().front().lastVisibleBounds.isEmpty());
        } else {
            QVERIFY(model.windows().front().lastVisibleBounds.isEmpty());
        }
        QVERIFY(model.windows().front().minimized);

        ApplicationCatalog apps(nullptr, false);
        DockWindow dock(&apps, &model, [](const QString &) {});
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        const QString executable = model.windows().front().executable;
        const auto found = std::find_if(dock.m_items.cbegin(), dock.m_items.cend(),
            [&](const auto &item) { return intoApp ? !item.window && item.app.target == executable : item.window == id; });
        QVERIFY(found != dock.m_items.cend());
        const int index = int(found - dock.m_items.cbegin());
        const QPoint anchor = dock.mapToGlobal(dock.itemRect(index).center().toPoint());
        const auto frames = [] {
            const auto all = QApplication::topLevelWidgets();
            QList<QWidget *> matches;
            for (auto *widget : all)
                if (widget->isVisible() && widget->objectName() == "desktopMinimizeFrame")
                    matches.append(widget);
            return matches;
        };

        dock.open(index);
        QVERIFY(IsIconic(hwnd));
        QCOMPARE(frames().size(), 1);
        QVERIFY(frames().front()->geometry().contains(anchor));
        QPointer<QWidget> first = frames().front();
        dock.open(index);
        QCOMPARE(frames().size(), 1);
        QCOMPARE(frames().front(), first.data());
        if (interrupt) {
            QVERIFY(prefs->setValue("shell/motion", false));
            QVERIFY(!first);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!IsIconic(hwnd), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!first, 2000);
#endif
    }

    void desktopDockGenieReversesAnInFlightMinimize() {
#ifdef Q_OS_WIN
        auto *prefs = ShellPreferences::instance();
        QVERIFY(prefs->setValue("shell/motion", true));
        QVERIFY(prefs->setValue("shell/dock/minimizeAnimation", DesktopWindowMotion::Genie));
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        const WId id = fixture.windows[1];
        const auto hwnd = reinterpret_cast<HWND>(id);
        WindowModel model(nullptr, false);
        model.acceptSnapshot(WindowModel::enumerate(), false);
        const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect target(available.center().x(), available.bottom() - 52, 48, 48);
        model.setMinimizeTarget([target](const QString &) { return target; });
        QVERIFY(model.minimize(id));
        QPointer<QWidget> original;
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->isVisible() && widget->objectName() == "desktopMinimizeFrame")
                original = widget;
        QVERIFY(original);
        QTRY_VERIFY_WITH_TIMEOUT(IsIconic(hwnd), 1000);
        QVERIFY(original);
        QVERIFY(model.activateFromDock(id, target, 0));
        QVERIFY(original);
        QTRY_VERIFY_WITH_TIMEOUT(!IsIconic(hwnd), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!original, 2000);
#endif
    }

    void desktopNativeMinimizeInterceptsExternalWindowWithoutChangingSystemSetting() {
#ifdef Q_OS_WIN
        ANIMATIONINFO previous{sizeof(ANIMATIONINFO), 0};
        QVERIFY(SystemParametersInfoW(SPI_GETANIMATION, previous.cbSize, &previous, 0));
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", true);
        prefs->setValue("shell/dock/enabled", true);
        prefs->setValue("shell/dock/nativeMinimize", true);
        prefs->setValue("shell/dock/minimizeAnimation", DesktopWindowMotion::Genie);
        DesktopNativeFixture fixture;
        QVERIFY(fixture.start());
        const auto id = fixture.windows[1];
        const auto hwnd = reinterpret_cast<HWND>(id);
        QVERIFY(!IsIconic(hwnd));
        WindowModel model(nullptr, false);
        model.acceptSnapshot(WindowModel::enumerate(), false);
        QVERIFY(std::any_of(model.windows().cbegin(), model.windows().cend(),
                            [id](const DesktopWindow &window) { return window.id == id; }));
        int animated = 0;
        model.setMinimizeTarget([&](const QString &executable) {
            ++animated;
            return executable.isEmpty() ? QRect() : QRect(200, 600, 45, 45);
        }, true);
        ANIMATIONINFO current{sizeof(ANIMATIONINFO), 0};
        QVERIFY(SystemParametersInfoW(SPI_GETANIMATION, current.cbSize, &current, 0));
        QCOMPARE(current.iMinAnimate, previous.iMinAnimate);
        QVERIFY2(GetPropW(hwnd, DockMinimizeHook::receiverProperty), "No minimize broker attached to the fixture window");
        QVERIFY(PostMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0));
        const auto frameVisible = [] {
            const auto widgets = QApplication::topLevelWidgets();
            return std::any_of(widgets.cbegin(), widgets.cend(), [](const QWidget *widget) {
                return widget->isVisible() && widget->objectName() == "desktopMinimizeFrame";
            });
        };
        QTRY_COMPARE_WITH_TIMEOUT(animated, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(frameVisible(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(IsIconic(hwnd), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!frameVisible(), 2000);
        QCOMPARE(animated, 1);
        prefs->setValue("shell/dock/nativeMinimize", false);
        QVERIFY(SystemParametersInfoW(SPI_GETANIMATION, current.cbSize, &current, 0));
        QCOMPARE(current.iMinAnimate, previous.iMinAnimate);
#endif
    }

    void desktopNotificationBannersRespectFocusAndSettings() {
        auto* prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/enabled",false);
        prefs->setValue("shell/bar/enabled",false);
        prefs->setValue("shell/notifications/banner",true);
        prefs->setValue("shell/notifications/sound",false);
        DesktopController controller(nullptr,false);
        auto banner = []() -> QWidget* {
            for(auto* widget:QApplication::topLevelWidgets())
                if(widget->isVisible() && widget->objectName()=="desktopNotificationBanner") return widget;
            return nullptr;
        };
        controller.notifications()->post("Actual event","Completed a test action");
        QTRY_VERIFY(banner());
        QWidget* shown = banner();
        QVERIFY(QTest::qWaitForWindowExposed(shown));
        shown->grab().save("artifacts/desktop-notification-banner.png");
        shown->hide();
        prefs->setValue("shell/focus",true);
        controller.notifications()->post("Suppressed","Focus enabled");
        QVERIFY(!banner());
        prefs->setValue("shell/focus",false);
        prefs->setValue("shell/notifications/banner",false);
        controller.notifications()->post("History only","Banner disabled");
        QVERIFY(!banner());
    }

    void desktopNotificationPreviewFollowsPolicyAndSession() {
        auto *prefs = ShellPreferences::instance();
        const auto key = NotificationStore::previewSetting;
        QCOMPARE(prefs->value(key).toInt(), int(NotificationStore::Always));

        AppSettings legacy;
        legacy.setValue("shell/notifications/private", true);
        QVERIFY(legacy.sync());
        prefs->reload();
        QCOMPARE(prefs->value(key).toInt(), int(NotificationStore::Never));

        NotificationStore store;
        store.m_readBackend = [](const QStringList &) { return NotificationStore::Read{}; };
        store.m_local = {{"local:preview", "test", "Test", "Preview title",
                         QString(130, QLatin1Char('x')), QDateTime::currentDateTime()}};
        NotificationPanel panel(&store, [](const QString &) {});
        panel.open(QGuiApplication::primaryScreen());
        QVERIFY(panel.isVisible());

        const auto noticeHeight = [&panel] {
            for (const auto &row : panel.m_rows)
                if (row.type == NotificationPanel::RowType::Notice)
                    return row.rect.height();
            return qreal(0);
        };

        store.setSessionUnlocked(true);
        QVERIFY(!store.showsPreviews());
        QCOMPARE(panel.m_privateMode, true);
        const auto hiddenHeight = noticeHeight();
        QCOMPARE(hiddenHeight, 56.);

        QVERIFY(prefs->setValue(key, NotificationStore::WhenUnlocked));
        prefs->reload();
        QCOMPARE(prefs->value(key).toInt(), int(NotificationStore::WhenUnlocked));
        QVERIFY(store.showsPreviews());
        QCOMPARE(panel.m_privateMode, false);
        const auto previewHeight = noticeHeight();
        QVERIFY(previewHeight > hiddenHeight);

        QSignalSpy changes(&store, &NotificationStore::previewVisibilityChanged);
        store.setSessionUnlocked(false);
        QVERIFY(!store.showsPreviews());
        QCOMPARE(noticeHeight(), hiddenHeight);
        QCOMPARE(changes.count(), 1);
        store.setSessionUnlocked(false);
        QCOMPARE(changes.count(), 1);

        store.setSessionUnlocked(true);
        QCOMPARE(noticeHeight(), previewHeight);
        QCOMPARE(changes.count(), 2);
        QVERIFY(prefs->setValue(key, NotificationStore::Always));
        store.setSessionUnlocked(false);
        QVERIFY(store.showsPreviews());
        QCOMPARE(noticeHeight(), previewHeight);
        QCOMPARE(changes.count(), 3);
        QCOMPARE(store.notifications().first().title, QString("Preview title"));
    }

    void desktopNotificationSlowReadDoesNotBlockDestruction_data() {
        QTest::addColumn<bool>("readSucceeds");
        QTest::newRow("late-success") << true;
        QTest::newRow("late-error") << false;
    }

    void desktopNotificationSlowReadDoesNotBlockDestruction() {
        QFETCH(bool, readSucceeds);
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto completed = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(8); });
        auto store = std::make_unique<NotificationStore>();
        store->m_readBackend = [gate, entered, completed, readSucceeds](QStringList remove) {
            ++*entered;
            // Values only; never request permission or touch real system notifications.
            gate->tryAcquire(1, 1000);
            NotificationStore::Read result;
            result.allowed = result.complete = readSucceeds;
            if (readSucceeds)
                result.items = {{"system:controlled", "fixture", "Fixture", "Late read",
                                 remove.join(','), QDateTime::currentDateTime(), {}, true}};
            else
                result.error = QStringLiteral("Controlled late error");
            ++*completed;
            return result;
        };
        QSignalSpy oldSignals(store.get(), &NotificationStore::changed);
        store->startRead({"controlled-first"});
        QTRY_COMPARE(entered->load(), 1);
        QVERIFY(store->m_reader.isRunning());
        store->startRead({"controlled-queued"});
        QCOMPARE(store->m_remove, QStringList{"controlled-queued"});
        const auto detachedRead = store->m_reader.future();
        QPointer<NotificationStore> original(store.get());
        QElapsedTimer closing;
        closing.start();
        store.reset();
        const double closingMs = closing.nsecsElapsed() / 1e6;
        qInfo() << "notification_destroy_ms" << closingMs
                << "reader_finished_on_destroy" << detachedRead.isFinished();
        QVERIFY(!original);
        QVERIFY2(closingMs < 100, "Notification owner destruction waited for its slow system reader");
        QVERIFY(!detachedRead.isFinished());
        QCOMPARE(oldSignals.size(), 0);
        // A new store must never receive results intended for the destroyed owner.
        NotificationStore replacement;
        const auto initialStatus = replacement.systemStatus();
        const auto initialCount = replacement.notifications().size();
        QSignalSpy newSignals(&replacement, &NotificationStore::changed);
        gate->release();
        QTRY_VERIFY(detachedRead.isFinished());
        QCOMPARE(completed->load(), 1);
        QTest::qWait(30);
        QCOMPARE(entered->load(), 1); // No queued removal was submitted after destruction.
        QCOMPARE(oldSignals.size(), 0);
        QCOMPARE(newSignals.size(), 0);
        QCOMPARE(replacement.systemStatus(), initialStatus);
        QCOMPARE(replacement.notifications().size(), initialCount);
    }

    void desktopNotificationObserversMayDestroyOwner_data() {
        QTest::addColumn<bool>("systemRead");
        QTest::newRow("reader-result") << true;
        QTest::newRow("local-post") << false;
    }

    void desktopNotificationObserversMayDestroyOwner() {
        QFETCH(bool, systemRead);
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(8); });
        auto store = std::make_unique<NotificationStore>();
        store->m_readBackend = [gate, entered](QStringList) {
            ++*entered;
            gate->tryAcquire(1, 1000);
            NotificationStore::Read result;
            result.allowed = result.complete = true;
            return result;
        };
        if (systemRead) {
            store->startRead({"controlled-first"});
            QTRY_COMPARE(entered->load(), 1);
            store->startRead({"controlled-queued"});
        }
        QPointer<NotificationStore> original(store.get());
        QSignalSpy posted(store.get(), &NotificationStore::posted);
        int observations = 0;
        connect(store.get(), &NotificationStore::changed, qApp, [&] {
            ++observations;
            store.reset();
        });
        if (systemRead) gate->release();
        else store->post("Controlled local notification", "No system notification or sound");
        QTRY_VERIFY(!original);
        QCOMPARE(observations, 1);
        QTest::qWait(30);
        QCOMPARE(entered->load(), systemRead ? 1 : 0);
        QCOMPARE(posted.size(), 0);
        QVERIFY(!store);
    }

    void desktopNotificationGroupingUsesSourceThreadAndItemIdentity() {
        auto *preferences = ShellPreferences::instance();
        const QString key = QStringLiteral("shell/notifications/grouping");
        const QString source = QStringLiteral("macdowsOS.Desktop");
        QVERIFY(preferences->setValue(key, QVariantMap{}));
        NotificationStore store;
        store.m_local.clear();
        store.post("First", {}, "thread-A");
        store.post("Second", {}, "thread-A");
        store.post("Third", {}, "thread-B");
        store.post("No thread", {});

        NotificationPanel panel(&store, {});
        panel.setFixedSize(360, 640);
        panel.m_notices = store.notifications();
        panel.updateRows();
        QCOMPARE(panel.m_groupMembers.size(), 3);
        const auto threadA = panel.m_groupKeys.at(3);
        QCOMPARE(panel.m_groupMembers.value(threadA).size(), 2);

        QVERIFY(preferences->setValue(key, QVariantMap{{source, 1}}));
        panel.updateRows();
        QCOMPARE(panel.m_groupMembers.size(), 1);
        QCOMPARE(panel.m_groupMembers.value(source).size(), 4);
        QVERIFY(preferences->setValue(key, QVariantMap{{source, 2}}));
        preferences->reload();
        panel.updateRows();
        QCOMPARE(panel.m_groupMembers.size(), 4);
        for (const auto &members : std::as_const(panel.m_groupMembers))
            QCOMPARE(members.size(), 1);

        QVERIFY(preferences->setValue(key, QVariantMap{}));
        panel.updateRows();
        QCOMPARE(panel.m_groupMembers.value(threadA).size(), 2);
        panel.updateHitsAndGlass();
        const auto dismiss = std::find_if(panel.m_hits.cbegin(), panel.m_hits.cend(),
            [&threadA](const auto &hit) { return hit.id == "dismissGroup:" + threadA; });
        if (dismiss == panel.m_hits.cend()) {
            qInfo() << panel.size() << panel.contentRect() << panel.m_groupKeys;
            for (const auto &row : std::as_const(panel.m_rows))
                qInfo() << int(row.type) << row.rect << row.index << row.interactive << row.groupFront;
            for (const auto &hit : std::as_const(panel.m_hits))
                qInfo() << hit.id << hit.rect;
        }
        QVERIFY(dismiss != panel.m_hits.cend());
        QVERIFY(dismiss->activate);
        const auto clearThread = dismiss->activate;
        QSignalSpy changed(&store, &NotificationStore::changed);
        clearThread();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(store.notifications().size(), 2);
        NotificationStore restored;
        QCOMPARE(restored.notifications().size(), 2);
        QCOMPARE(restored.notifications().at(1).threadId, QStringLiteral("thread-B"));
    }

    void desktopNotificationGroupsCommitOnce_data() {
        QTest::addColumn<bool>("hasLocal");
        QTest::addColumn<bool>("hasSystem");
        QTest::addColumn<bool>("readInFlight");
        QTest::newRow("local-100") << true << false << false;
        QTest::newRow("system-only") << false << true << false;
        QTest::newRow("mixed") << true << true << false;
        QTest::newRow("queued-read") << true << true << true;
    }

    void desktopNotificationGroupsCommitOnce() {
        QFETCH(bool, hasLocal);
        QFETCH(bool, hasSystem);
        QFETCH(bool, readInFlight);
        NotificationStore store;
        store.m_local.clear();
        store.m_system.clear();
        const QString group = QStringLiteral("controlled.group");
        const auto now = QDateTime::currentDateTime();
        const DesktopNotification otherLocal{"local:keep", "other", "Other", "Keep", {}, now, {}, false};
        store.m_local.append(otherLocal);
        if (hasLocal)
            for (int i = 0; i < 100; ++i)
                store.m_local.append({"local:remove-" + QString::number(i), group, "Group",
                                      "Remove", {}, now, {}, false});
        const DesktopNotification otherSystem{"system:99", "other", "Other", "Keep", {}, now, {}, true};
        if (hasSystem) {
            store.m_system.append(otherSystem);
            for (int id : {11, 12, 13})
                store.m_system.append({"system:" + QString::number(id), group, "Group",
                                       "Remove", {}, now, {}, true});
        }
        store.save();
        const QString history = QDir(QFileInfo(AppSettings::filePath()).absolutePath())
                                    .filePath("desktop-notifications.json");
        auto stampHistory = [&] {
            QFile file(history);
            if (!file.open(QIODevice::ReadWrite)) return false;
            return file.setFileTime(QDateTime::fromSecsSinceEpoch(978307200),
                                    QFileDevice::FileModificationTime);
        };
        QVERIFY(stampHistory());
        const auto beforeModified = QFileInfo(history).lastModified();
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto batches = std::make_shared<QList<QStringList>>();
        auto release = qScopeGuard([gate] { gate->release(8); });
        const auto initialSystem = store.m_system;
        store.m_readBackend = [gate, entered, batches, initialSystem, otherSystem](QStringList remove) {
            // Sequential controlled backend; entered publishes the recorded batch.
            batches->append(remove);
            ++*entered;
            gate->tryAcquire(1, 2000);
            NotificationStore::Read result;
            result.complete = result.allowed = true;
            result.items = remove.isEmpty() ? initialSystem : QVector<DesktopNotification>{otherSystem};
            return result;
        };
        if (readInFlight) {
            store.startRead();
            QTRY_COMPARE(entered->load(), 1);
            QVERIFY(store.m_reader.isRunning());
        }
        QSignalSpy changed(&store, &NotificationStore::changed);
        int localAtFirstChange = -1;
        int persistedAtFirstChange = -1;
        connect(&store, &NotificationStore::changed, qApp, [&] {
            if (localAtFirstChange >= 0) return;
            localAtFirstChange = 0;
            for (const auto &n : store.m_local) localAtFirstChange += n.appId == group;
            QFile file(history);
            if (!file.open(QIODevice::ReadOnly)) return;
            persistedAtFirstChange = 0;
            for (const auto &v : QJsonDocument::fromJson(file.readAll()).array())
                persistedAtFirstChange += v.toObject()["id"].toString().startsWith("local:remove-");
        });
        QElapsedTimer elapsed;
        elapsed.start();
        store.clearGroup(group);
        qInfo() << "notification_group_commit_ms" << elapsed.nsecsElapsed() / 1e6
                << "local_items" << (hasLocal ? 100 : 0) << "immediate_changed" << changed.size();
        QCOMPARE(localAtFirstChange, 0);
        QCOMPARE(persistedAtFirstChange, 0);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(store.m_local.size(), 1);
        QCOMPARE(store.m_local.first().id, otherLocal.id);
        if (!hasLocal) QCOMPARE(QFileInfo(history).lastModified(), beforeModified);
        if (hasSystem) {
            // Keep the last valid system snapshot until the controlled read returns.
            QCOMPARE(store.m_system.size(), initialSystem.size());
            if (readInFlight) {
                QCOMPARE(store.m_remove, (QStringList{"11", "12", "13"}));
                gate->release();
                QTRY_COMPARE(entered->load(), 2);
            } else {
                QTRY_COMPARE(entered->load(), 1);
            }
            QCOMPARE(batches->constLast(), (QStringList{"11", "12", "13"}));
            gate->release();
            QTRY_COMPARE(changed.size(), readInFlight ? 3 : 2);
            QTRY_VERIFY(!store.m_reader.isRunning());
            QCOMPARE(entered->load(), readInFlight ? 2 : 1);
            QCOMPARE(store.m_system.size(), 1);
            QCOMPARE(store.m_system.first().id, otherSystem.id);
        } else {
            QCOMPARE(entered->load(), 0);
        }
        QVERIFY(stampHistory());
        const auto afterModified = QFileInfo(history).lastModified();
        const int beforeNoOp = changed.size();
        store.clearGroup(group);
        QCOMPARE(changed.size(), beforeNoOp);
        QCOMPARE(QFileInfo(history).lastModified(), afterModified);
    }

    void desktopNotificationGroupObserversMayDestroyOwner_data() {
        QTest::addColumn<bool>("systemRead");
        QTest::newRow("local-batch") << false;
        QTest::newRow("mixed-pending-read") << true;
    }

    void desktopNotificationGroupObserversMayDestroyOwner() {
        QFETCH(bool, systemRead);
        auto store = std::make_unique<NotificationStore>();
        store->m_local.clear();
        store->m_system.clear();
        const QString group = QStringLiteral("controlled.group");
        for (int i = 0; i < 100; ++i)
            store->m_local.append({"local:remove-" + QString::number(i), group, "Group", "Remove",
                                   {}, QDateTime::currentDateTime(), {}, false});
        auto gate = std::make_shared<QSemaphore>();
        auto entered = std::make_shared<std::atomic<int>>(0);
        auto release = qScopeGuard([gate] { gate->release(8); });
        store->m_readBackend = [gate, entered](QStringList) {
            ++*entered;
            gate->tryAcquire(1, 2000);
            NotificationStore::Read result;
            result.complete = result.allowed = true;
            return result;
        };
        QFuture<NotificationStore::Read> detached;
        if (systemRead) {
            store->m_system.append({"system:11", group, "Group", "Remove", {}, {}, {}, true});
            store->startRead();
            QTRY_COMPARE(entered->load(), 1);
            detached = store->m_reader.future();
        }
        QPointer<NotificationStore> original(store.get());
        int observations = 0, remainingOnClose = -1;
        connect(store.get(), &NotificationStore::changed, qApp, [&] {
            ++observations;
            remainingOnClose = store->m_local.size();
            store.reset();
        });
        store->clearGroup(group);
        QVERIFY(!original);
        QVERIFY(!store);
        QCOMPARE(observations, 1);
        QCOMPARE(remainingOnClose, 0);
        gate->release();
        if (systemRead) QTRY_VERIFY(detached.isFinished());
        QTest::qWait(30);
        QCOMPARE(entered->load(), systemRead ? 1 : 0);
    }

    void desktopNotificationsReadExistingSystemAccessOnOpen() {
        NotificationStore store;
        store.m_readBackend = [](const QStringList &) {
            NotificationStore::Read result;
            result.allowed = result.complete = true;
            DesktopNotification item;
            item.id = QStringLiteral("system:42");
            item.system = true;
            result.items.append(item);
            return result;
        };
        store.setVisible(true);
        QTRY_VERIFY(store.connected());
        QCOMPARE(store.m_system.size(), 1);
        QCOMPARE(store.m_system.first().id, QStringLiteral("system:42"));
        store.setVisible(false);
    }

    void desktopNotificationsKeepLastSnapshotOnTransientErrors() {
        NotificationStore store;
        NotificationStore::Read data;
        data.complete=true;data.allowed=true;
        DesktopNotification item;item.id="system:42";item.appId="app";item.system=true;
        data.items={item};
        store.applyRead(data);
        QVERIFY(store.connected());
        QCOMPARE(store.m_system.size(),1);
        NotificationStore::Read transient;
        transient.error="Temporary listener error";
        store.applyRead(transient);
        QVERIFY(store.connected());
        QCOMPARE(store.m_system.size(),1);
        QCOMPARE(store.systemStatus(),transient.error);
        transient.permissionDenied=true;
        store.applyRead(transient);
        QVERIFY(!store.connected());
        QVERIFY(store.m_system.isEmpty());
    }

    void desktopControlEditorPillUsesGlassAndTracksCustomizedLayout_data() {
        QTest::addColumn<QString>("layout");
        QTest::newRow("default") << QStringLiteral("default");
        QTest::newRow("all-controls") << QStringLiteral("all-controls");
        QTest::newRow("empty") << QStringLiteral("empty");
    }

    void desktopControlEditorPillUsesGlassAndTracksCustomizedLayout() {
        QFETCH(QString, layout);
        auto *prefs = ShellPreferences::instance();
        const QStringList controls{"wifi", "media", "bluetooth", "focus", "airplay", "dark", "screenshot", "stage", "mirror",
                                   "sound", "display", "battery", "energyMode", "mute", "lock", "desktop", "settings", "notifications", "input"};
        prefs->setValue("shell/controls/hidden", layout == "empty" ? controls
                                                 : layout == "all-controls"
                                                     ? QStringList{}
                                                     : QStringList{"battery"});
        prefs->setValue("shell/motion", true);
        SystemControls system(nullptr, [](auto, const auto &) { return SystemControlSnapshot{}; });
        ControlCenter center(&system, [](const QString &) {});
        center.setDismissOnOutside(false);
        center.open("control", {}, QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        center.setDesktopCaptureEnabled(false);
        QImage background(360, qCeil(center.m_rootHeight), QImage::Format_RGB32);
        QPainter backdrop(&background);
        QLinearGradient colors(0, 0, background.width(), background.height());
        colors.setColorAt(0, QColor(27, 69, 96));
        colors.setColorAt(1, QColor(187, 99, 46));
        backdrop.fillRect(background.rect(), colors);
        backdrop.end();
        center.setBackgroundImage(background);
        const QImage frame = center.grab().toImage();
        const QRectF expected = center.editorButtonRect();
        QVERIFY(expected.isValid());
        QCOMPARE(expected.center().x(), 180.);
        for (const auto &tile : center.m_tiles)
            QVERIFY(tile.rect.bottom() < expected.top());
        if (layout == "empty")
            QVERIFY(center.m_rootHeight < 200.);
        const QPoint sample = ((expected.topLeft() + QPointF(15, expected.height() / 2)) *
                               center.m_scale * frame.devicePixelRatio())
                                  .toPoint();
        QVERIFY2(qAlpha(frame.pixel(sample)) > 180,
                 "The edit pill is a flat translucent fill instead of a glass surface");
        QVERIFY(center.m_objects[0].visible);
        QCOMPARE(QRectF(center.m_objects[0].position, center.m_objects[0].size),
                 QRectF(expected.topLeft() * center.m_scale, expected.size() * center.m_scale));
        QVERIFY(qAbs(center.m_objects[0].cornerRadius - expected.height() / 2 * center.m_scale) <
                .01);
        if (layout == "all-controls")
            QVERIFY(!center.m_tiles.isEmpty());
        if (layout == "empty")
            QVERIFY(center.m_tiles.isEmpty());
        QVERIFY(frame.save(QString("artifacts/desktop-control-editor-pill-%1.png").arg(layout)));
        const auto objectCount = center.m_objects.size();
        center.openDetail("edit");
        QVERIFY(center.isEditing());
        QCOMPARE(center.transitionProgress(), 0.);
        QVERIFY(center.m_gallery && center.m_gallery->isVisible());
        center.back();
        QVERIFY(!center.isEditing());
        QTRY_COMPARE_WITH_TIMEOUT(center.detail(), QString{}, 1000);
        QCOMPARE(center.m_objects.size(), objectCount);
        QCOMPARE(QRectF(center.m_objects[0].position, center.m_objects[0].size),
                 QRectF(expected.topLeft() * center.m_scale, expected.size() * center.m_scale));
        QVERIFY(center.m_objects[0].visible);
    }

    void desktopControlCenterKeepsReferenceGridAndAllEditorActionsReachable() {
        SystemControls system(nullptr, [](auto, const auto&) { return SystemControlSnapshot{}; });
        ControlCenter center(&system, [](const QString&){});
        center.setDismissOnOutside(false);
        center.open("control",{},QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        auto tile = [&](const QString& id) -> QRectF {
            for(const auto& item:center.m_tiles) if(item.id==id) return item.rect;
            return {};
        };
        QCOMPARE(center.m_tiles.size(),11);
        const auto frame = center.grab().toImage();
        for(const auto& item:center.m_tiles) {
            const QPoint sample = (item.rect.center()*center.m_scale*frame.devicePixelRatio()).toPoint();
            QVERIFY2(qAlpha(frame.pixel(sample))>80,qPrintable(item.id));
        }
        QVERIFY(frame.save("artifacts/desktop-control-all-tiles.png"));
        QVERIFY(qAbs(tile("media").height() * center.m_scale - 140.) < 1.);
        for(const auto& id:QStringList{"airplay","dark","screenshot","stage","mirror"})
            QVERIFY(qAbs(tile(id).height() * center.m_scale - 64.) < 1.);
        QCOMPARE(tile("display").width(),336.);
        const auto objectCount = center.m_objects.size();
        for(int i=0; i<50; ++i) {
            ShellPreferences::instance()->setValue("shell/controls/hidden",QStringList{"battery","wifi"});
            ShellPreferences::instance()->setValue("shell/controls/hidden",QStringList{"battery"});
        }
        QCOMPARE(center.m_objects.size(),objectCount);
        QVERIFY(tile("display").top()>tile("sound").bottom());
        center.openDetail("edit");
        QVERIFY(center.isEditing());
        QCOMPARE(center.transitionProgress(),0.);
        QVERIFY(center.m_gallery && center.m_gallery->isVisible());
        center.grabFramebuffer();
        int actions=0;
        for(const auto& hit:center.m_hits) if(hit.id.startsWith("remove:")) ++actions;
        QCOMPARE(actions,center.m_tiles.size());
        center.m_gallery->grabFramebuffer();
        QVERIFY(std::any_of(center.m_gallery->m_hits.cbegin(),center.m_gallery->m_hits.cend(),[](const auto &hit){return hit.id.startsWith("add:");}));
        center.grab().save("artifacts/desktop-control-editor.png");
    }



    void desktopControlCenterEditorDragsResizesAddsAndPersists() {
        auto *prefs=ShellPreferences::instance();
        prefs->setValue("shell/motion",false);
        prefs->setValue("shell/controls/order",QStringList{});
        prefs->setValue("shell/controls/hidden",QStringList{"battery"});
        prefs->setValue("shell/controls/added",QStringList{});
        prefs->setValue("shell/controls/positions",QVariantMap{});
        prefs->setValue("shell/controls/sizes",QVariantMap{});
        SystemControls system(nullptr,[](auto,const auto &){
            SystemControlSnapshot state;state.wifiAvailable=state.wifiOn=state.bluetoothAvailable=state.bluetoothOn=true;
            state.audioAvailable=state.brightnessAvailable=state.hasBattery=true;return state;
        });
        system.request();QTRY_VERIFY(system.snapshot().initialized);
        ControlCenter center(&system,[](const QString &){});
        center.setDismissOnOutside(false);center.open("control",{},QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        for(const auto &tile:center.m_tiles)QVERIFY((!QStringList{"nearby","music","keyboard","voice"}.contains(tile.id)));
        center.startEditing();QVERIFY(center.isEditing());QVERIFY(center.m_gallery&&center.m_gallery->isVisible());
        const auto findTile=[&](const QString &id){
            for(const auto &tile:center.m_tiles)if(tile.id==id)return tile;
            return ControlCenter::Tile{};
        };
        const auto drag=[&](const QPointF &start,const QPointF &finish){
            QTest::mousePress(&center,Qt::LeftButton,Qt::NoModifier,(start*center.m_scale).toPoint());
            const QPoint local=(finish*center.m_scale).toPoint();
            QMouseEvent move(QEvent::MouseMove,local,center.mapToGlobal(local),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(&center,&move);
            QTest::mouseRelease(&center,Qt::LeftButton,Qt::NoModifier,local);
            center.grabFramebuffer();
        };
        center.grabFramebuffer();
        for (const auto &hit : center.m_hits) QVERIFY(hit.id != "editControls");
        center.resizeControl("sound", QSize(1, 1));
        center.resizeControl("display", QSize(1, 1));
        QVERIFY(!center.m_volume->isVisible());
        QVERIFY(!center.m_brightness->isVisible());
        center.resizeControl("sound", QSize(2, 1));
        center.resizeControl("display", QSize(4, 1));
        auto original=findTile("bluetooth");QVERIFY(!original.id.isEmpty());
        const QPointF start=original.rect.center();
        const QPointF destination=center.gridRect(QPoint(0,3),original.span).topLeft()+(start-original.rect.topLeft());
        drag(start,destination);
        QCOMPARE(findTile("bluetooth").cell,QPoint(0,3));
        center.grabFramebuffer();
        auto moved=findTile("bluetooth");
        drag(moved.rect.bottomRight()-QPointF(8,8),center.gridRect(moved.cell,QSize(4,1)).bottomRight()-QPointF(8,8));
        QCOMPARE(findTile("bluetooth").span,QSize(4,1));
        QMimeData mime;mime.setData("application/x-macdows-control","lock");
        const QPoint drop=(center.gridRect(QPoint(2,1),QSize(1,1)).center()*center.m_scale).toPoint();
        QDragEnterEvent enter(drop,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&center,&enter);QVERIFY(enter.isAccepted());
        QDropEvent release(drop,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&center,&release);QVERIFY(release.isAccepted());
        QVERIFY(!findTile("lock").id.isEmpty());
        for(qsizetype i=0;i<center.m_tiles.size();++i)for(qsizetype j=i+1;j<center.m_tiles.size();++j)
            QVERIFY(!center.m_tiles[i].rect.intersects(center.m_tiles[j].rect));
        auto *search=center.m_gallery->findChild<QLineEdit*>("controlGallerySearch");QVERIFY(search);search->setText(QStringLiteral("锁定"));
        center.m_gallery->grabFramebuffer();
        int matches=0;for(const auto &hit:center.m_gallery->m_hits)if(hit.id.startsWith("add:")){QCOMPARE(hit.id,QString("add:lock"));++matches;}
        QCOMPARE(matches,1);search->clear();
        const QString out=qEnvironmentVariable("MACDOWS_CONTROL_REFERENCE");
        if(!out.isEmpty()){
            QDir().mkpath(out);
            QVERIFY(center.grab().save(QDir(out).filePath("windows-editor-grid.png")));
            QVERIFY(center.m_gallery->grab().save(QDir(out).filePath("windows-editor-gallery.png")));
        }
        center.finishEditing();QVERIFY(!center.isEditing());QVERIFY(!center.m_gallery->isVisible());
        prefs->reload();
        QCOMPARE(prefs->value("shell/controls/sizes").toMap().value("bluetooth").toString(),QString("4x1"));
        QVERIFY(prefs->value("shell/controls/added").toStringList().contains("lock"));
        ControlCenter restored(&system,[](const QString &){});
        bool recovered=false;for(const auto &tile:restored.m_tiles)if(tile.id=="lock")recovered=true;
        QVERIFY(recovered);
        center.hide();
    }
    void desktopControlCenterChildTitleAndMenuBarReturnWithoutButtons() {
        auto *prefs=ShellPreferences::instance();prefs->setValue("shell/motion",false);prefs->setValue("shell/dock/enabled",false);
        DesktopController desktop(nullptr,false);auto *bar=desktop.menuBar();
        QVERIFY(QTest::qWaitForWindowExposed(bar));bar->grabFramebuffer();
        const auto clickBar=[&]{QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->mapFromGlobal(bar->anchorFor("control").center()));};
        clickBar();ControlCenter *center=nullptr;
        for(auto *window:QApplication::topLevelWidgets())if((center=dynamic_cast<ControlCenter*>(window)))break;
        QVERIFY(center);QVERIFY(center->isVisible());
        QTRY_VERIFY(!center->m_system->m_workActive);
        center->m_system->m_backend=[](auto,const auto &){SystemControlSnapshot state;state.wifiAvailable=state.wifiOn=state.bluetoothAvailable=state.bluetoothOn=true;return state;};
        center->m_system->request();QTRY_VERIFY(center->m_system->snapshot().wifiAvailable);
        for(const auto &id:QStringList{"wifi","bluetooth"}) {
            center->openDetail(id);center->grabFramebuffer();QCOMPARE(center->detail(),id);
            QPoint point;bool found=false;
            for(const auto &hit:center->m_hits)if(hit.id=="headerBack"){point=hit.rect.center().toPoint();found=true;}
            QVERIFY(found);QTest::mouseClick(center,Qt::LeftButton,Qt::NoModifier,point);QVERIFY(center->detail().isEmpty());
            center->openDetail(id);clickBar();QVERIFY(center->isVisible());QVERIFY(center->detail().isEmpty());
        }
        center->startEditing();QVERIFY(center->isEditing());clickBar();QVERIFY(!center->isEditing());QVERIFY(center->isVisible());
        clickBar();QVERIFY(!center->isVisible());
    }
    void desktopControlCenterDoesNotMislabelSavedWifiAsScanResults() {
        SystemControls system(nullptr,[](auto,const auto &){
            SystemControlSnapshot state;state.wifiAvailable=state.wifiOn=state.wifiScanLimited=true;
            state.networkError=QStringLiteral("当前显示已保存网络；附近网络扫描受系统权限限制。");
            state.networks={{"Saved profile","profile",-1,true,false,false}};return state;
        });
        system.request();QTRY_VERIFY(system.snapshot().initialized);
        ControlCenter center(&system,[](const QString &){});center.setDismissOnOutside(false);
        center.open("wifi",{},QGuiApplication::primaryScreen());QVERIFY(QTest::qWaitForWindowExposed(&center));
        QTRY_COMPARE(center.transitionProgress(),1.);center.grabFramebuffer();
        bool profile=false;
        for(const auto &hit:center.m_hits){QVERIFY(hit.id!="otherNetworks");if(hit.id=="Saved profile")profile=true;}
        QVERIFY(profile);center.hide();
    }

    void desktopControlCenterNativeReferencePanels() {
        const QString directory = qEnvironmentVariable("MACDOWS_CONTROL_REFERENCE");
        if (directory.isEmpty()) QSKIP("Set MACDOWS_CONTROL_REFERENCE for native panel visual inspection");
        QDir().mkpath(directory);
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/motion", false);
        prefs->setValue("shell/theme", 1);
        prefs->setValue("shell/controls/hidden", QStringList{"battery"});
        SystemControls system(nullptr, [](auto command, const QVariant &value) {
            SystemControlSnapshot state;
            state.wifiAvailable = state.wifiOn = state.wifiConnected = true;
            state.bluetoothAvailable = state.bluetoothOn = true;
            state.wifiName = QStringLiteral("TP-LINK_5G_4-709");
            state.networks = {{state.wifiName, "connected", 100, true, true}, {"Nearby fixture", {}, 60, true, false}};
            state.devices = {{"1", QStringLiteral("Maus@LOFREE"), true, 35, false, 1},
                             {"2", QStringLiteral("雾蓝回针MistBlueSt的Ma..."), false, -1, false, 5},
                             {"3", QStringLiteral("AirPods Pro - Find My"), false, -1, false, 3},
                             {"4", "BOW5.0", false, -1, false, 2}, {"5", "KONKA", false, -1, false, 3}};
            state.audioAvailable = state.brightnessAvailable = true;
            state.volume = 0; state.brightness = 46;
            state.outputs = {{"laptop", QStringLiteral("MacBook Air扬声器"), true}};
            state.batteryPresenceKnown = state.hasBattery = state.acPowerKnown = state.acPower = state.charging = true;
            state.battery = 95;
            if (command == SystemControls::Command::Volume) state.volume = value.toInt();
            return state;
        });
        system.request(); QTRY_VERIFY(system.snapshot().initialized);
        ControlCenter center(&system, [](const QString &) {});
        center.setDismissOnOutside(false);
        QJsonArray panels;
        for (const auto &id : QStringList{"control", "wifi", "bluetooth", "sound", "display", "focus", "mirror", "media", "battery"}) {
            center.hide();
            center.open(id, {}, QGuiApplication::primaryScreen());
            QVERIFY(QTest::qWaitForWindowExposed(&center));
            QTest::qWait(50);
            const auto framebuffer = center.grab().toImage();
            QVERIFY(!framebuffer.isNull());
            QRectF panel = center.m_destination;
            if (id == "control") panel = QRectF(0, 0, 360, center.m_rootHeight);
            const qreal pixels = center.m_scale * framebuffer.devicePixelRatio();
            // Use native point size for review; DPI and backdrop are independent.
            QImage frame = framebuffer.copy(QRectF(panel.topLeft() * pixels, panel.size() * pixels).toAlignedRect());
            frame = frame.scaled(qRound(panel.width() * center.m_scale), qRound(panel.height() * center.m_scale),
                                 Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            QVERIFY(frame.save(QDir(directory).filePath("windows-" + id + ".png")));
            QJsonArray hits;
            for (const auto &hit : center.m_hits)
                hits.append(QJsonObject{{"id", hit.id}, {"x", hit.rect.x()}, {"y", hit.rect.y()},
                    {"width", hit.rect.width()}, {"height", hit.rect.height()}, {"enabled", hit.enabled}});
            panels.append(QJsonObject{{"id", id}, {"width", frame.width()}, {"height", frame.height()}, {"hits", hits}});
            if (id == "display") {
                bool dark = false;
                for (const auto &hit : center.m_hits) if (hit.id == "displayOption:dark") dark = hit.enabled;
                QVERIFY(dark);
            }
        }
        center.hide();
        QFile output(QDir(directory).filePath("windows-panels.json"));
        QVERIFY(output.open(QIODevice::WriteOnly)); output.write(QJsonDocument(panels).toJson());
    }

    void desktopStatusPanelKeepsLongDeviceNamesInOneRow() {
        const QString name(165, QLatin1Char('W'));
        SystemControls system(nullptr, [name](auto, const auto &) {
            SystemControlSnapshot state;
            state.bluetoothAvailable = state.bluetoothOn = true;
            state.devices.append({QStringLiteral("first"), QStringLiteral("Short name"), true, 78});
            state.devices.append({QStringLiteral("second"), name, true, 50});
            return state;
        });
        system.request();
        QTRY_COMPARE(system.snapshot().devices.size(), 2);
        ControlCenter center(&system, [](const QString &) {});
        center.m_detail = "bluetooth";
        center.m_progress = 1.;
        center.m_destination = QRectF(12, 4, 336, center.detailHeight("bluetooth"));
        QPicture commands;
        QPainter painter(&commands);
        center.paintDetail(painter);
        painter.end();
        const auto boundsOf = [&](const QString &id) {
            for (const auto &hit : center.m_hits)
                if (hit.id == id)
                    return hit.rect;
            return QRectF();
        };
        const auto first = boundsOf("Short name");
        const auto second = boundsOf(name);
        const auto footer = boundsOf("nativeSettings");
        QVERIFY(!first.isEmpty() && !second.isEmpty() && !footer.isEmpty());
        QVERIFY(first.bottom() <= second.top());
        QCOMPARE(second.height(), first.height());
        QVERIFY(second.bottom() < footer.top());
        QCOMPARE(center.m_detailScrollMaximum, 0);
    }

    void desktopControlCenterSoundRowsSelectTheRequestedEndpoint() {
        const QString speakers = "{0.0.0.00000000}.{aaaaaaaa-0000-1111-2222-bbbbbbbbbbbb}";
        const QString headphones = "{0.0.0.00000000}.{cccccccc-0000-1111-2222-dddddddddddd}";
        auto selected = std::make_shared<QString>();
        SystemControls system(nullptr, [speakers, headphones, selected](auto command, const QVariant &argument) {
            if (command == SystemControls::Command::AudioOutput) *selected = argument.toString();
            SystemControlSnapshot state;
            state.audioAvailable = true;
            state.outputs.append({speakers, "Speakers", *selected != headphones});
            state.outputs.append({headphones, "Headphones", *selected == headphones});
            return state;
        });
        system.request();
        QTRY_VERIFY_WITH_TIMEOUT(system.snapshot().initialized, 1000);
        ControlCenter center(&system, [](const QString &) {});
        center.m_detail = "sound";
        center.m_destination = QRectF(0, 0, 360, 590);
        center.m_progress = 1.;
        QPicture commands;
        QPainter painter(&commands); center.paintDetail(painter); painter.end();
        const auto choose = [&](const QString &id) {
            for (const auto &hit : center.m_hits) if (hit.id == id) { hit.activate(); return true; }
            return false;
        };
        QVERIFY(choose("Headphones"));
        QTRY_VERIFY(system.snapshot().outputs.constLast().current);
        QCOMPARE(*selected, headphones);
        QVERIFY(choose("Speakers"));
        QTRY_VERIFY(system.snapshot().outputs.constFirst().current);
        QCOMPARE(*selected, speakers);
    }

    void desktopControlCenterScrollsLongListsAndReopensRoot() {
        SystemControls system(nullptr, [](auto, const auto&) {
            SystemControlSnapshot state;
            state.wifiAvailable=true;state.wifiOn=true;state.initialized=true;
            for(int i=0;i<35;++i) state.networks.append({QString("Network %1").arg(i),"profile",70,true,false});
            return state;
        });
        ControlCenter center(&system,[](const QString&){});
        center.setDismissOnOutside(false);
        center.open("wifi",{},QGuiApplication::primaryScreen());
        QVERIFY(QTest::qWaitForWindowExposed(&center));
        QTRY_COMPARE_WITH_TIMEOUT(center.transitionProgress(),1.,1200);
        QVERIFY(center.m_rootFrame.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(!system.snapshot().networks.isEmpty(),1200);
        QTRY_COMPARE_WITH_TIMEOUT(center.m_destination.height(), center.detailHeight("wifi"), 1200);
        center.grabFramebuffer();
        QVERIFY(center.m_detailScrollMaximum>0);
        QTest::keyClick(&center,Qt::Key_PageDown);
        QVERIFY(center.m_detailScroll>0);
        center.grabFramebuffer();
        const auto boundsOf = [&](const QString &id) {
            for (const auto &hit : center.m_hits)
                if (hit.id == id)
                    return hit.rect;
            return QRectF();
        };
        const auto headerSwitch = boundsOf("radioToggle");
        const auto settings = boundsOf("nativeSettings");
        QVERIFY(!headerSwitch.isEmpty() && !settings.isEmpty());
        bool networkVisible = false;
        for (const auto &hit : center.m_hits) {
            if (!hit.id.startsWith("Network"))
                continue;
            networkVisible = true;
            QVERIFY(hit.rect.top() >= headerSwitch.bottom());
            QVERIFY(hit.rect.bottom() <= settings.top());
        }
        QVERIFY(networkVisible);
        center.hide();
        center.open("control",{},QGuiApplication::primaryScreen());
        QVERIFY(center.detail().isEmpty());
        QCOMPARE(center.transitionProgress(),0.);
        center.hide();
        const auto revision=center.frameRevision();
        QTest::qWait(100);
        QCOMPARE(center.frameRevision(),revision);
    }

    void desktopIconStylesPreserveAlphaAndChangePixels() {
        auto* prefs=ShellPreferences::instance();QImage icon(24,24,QImage::Format_ARGB32_Premultiplied);icon.fill(Qt::transparent);QPainter p(&icon);p.fillRect(QRect(4,4,16,16),QColor(190,210,245));p.end();
        prefs->setValue("shell/iconStyle",0);const auto normal=ShellIcons::styled(icon);prefs->setValue("shell/iconStyle",3);prefs->setValue("shell/accent",4);const auto tinted=ShellIcons::styled(icon);QVERIFY(normal!=tinted);QCOMPARE(qAlpha(tinted.pixel(0,0)),0);QCOMPARE(qAlpha(tinted.pixel(10,10)),255);QVERIFY(tinted.pixelColor(10,10).red()>tinted.pixelColor(10,10).blue());
        prefs->setValue("shell/iconStyle",2);const auto clear=ShellIcons::styled(icon);QVERIFY(qAlpha(clear.pixel(10,10))<qAlpha(normal.pixel(10,10)));
    }

    void imageAntialiasingSmoothsBatteryAndPreservesText() {
        const int originalFont = DesktopWidget::globalFontSmoothing();
        auto restore = qScopeGuard([&] { DesktopWidget::setGlobalFontSmoothing(originalFont); });
        DesktopWidget::setGlobalFontSmoothing(4);
        DesktopWidget battery(nullptr, DesktopWidget::CardKind::Battery, false,
                              QStringLiteral("aa-ring-source"), 0, true);
        ImageQualityGlass surface;
        surface.setFixedSize(380, 130);
        surface.setDesktopCaptureEnabled(false);
        surface.setGlassRenderingEnabled(false);
        surface.content = [&](QPainter& painter) {
            const bool previousInk = CardInk::dark();
            const auto restoreInk = qScopeGuard([previousInk] { CardInk::setDark(previousInk); });
            CardInk::setDark(true);
            painter.fillRect(QRectF(0, 0, 380, 130), QColor(28, 48, 58));
            battery.drawDeviceRing(painter, QPointF(61.35, 60.65), 42.4, 95, 0, true, false);
            QFont font(DesktopWidget::pingFangFontFamily());
            font.setPixelSize(23);
            DesktopWidget::applyFontSmoothing(font);
            painter.setFont(font);
            painter.setPen(Qt::white);
            ResponsiveLayout::drawSingleLine(painter, QRectF(125, 20, 245, 50),
                Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("电量 95% Aa"));
            battery.drawWeatherIcon(painter, QRectF(145, 80, 26, 26), false, 0);
            // 文字原生混合之后继续绘制另一组圆环，检查 GL 抗锯齿状态恢复。
            battery.drawDeviceRing(painter, QPointF(322.35, 97.65), 20.4, 45, 1, true, false);
        };
        surface.show();
        QVERIFY(QTest::qWaitForWindowExposed(&surface));
        const auto grab = [&](bool enabled) {
            surface.setImageAntialiasingEnabled(enabled);
            return surface.grabFramebuffer().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        };
        const QImage off = grab(false);
        const QImage on = grab(true);
        QVERIFY(surface.m_antialiasingFbo);
        QVERIFY(surface.m_antialiasingFbo->format().samples() >= 2);
        QCOMPARE(surface.m_antialiasingFbo->size(), on.size());
        const qreal dpr = surface.devicePixelRatioF();
        QImage reference(on.size(), on.format());
        reference.setDevicePixelRatio(dpr);
        reference.fill(Qt::transparent);
        {
            GraphicsQuality::Scope quality(true);
            QPainter painter(&reference);
            painter.setRenderHint(QPainter::Antialiasing);
            surface.content(painter);
        }
        const auto error = [&](const QImage& actual, QRectF logical) {
            const QRect area = QRectF(logical.topLeft() * dpr, logical.size() * dpr)
                                   .toAlignedRect().intersected(actual.rect());
            double sum = 0;
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x) {
                    const QColor a = actual.pixelColor(x, y), b = reference.pixelColor(x, y);
                    sum += qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) + qAbs(a.blue() - b.blue());
                }
            return sum / (area.width() * area.height() * 3.0);
        };
        const double offError = error(off, QRectF(12, 10, 100, 102));
        const double onError = error(on, QRectF(12, 10, 100, 102));
        qInfo() << "图像抗锯齿样本数:" << surface.m_antialiasingFbo->format().samples()
                << "圆环及笔记本边缘误差:" << offError << onError;
        QVERIFY2(onError < offError * .6, "Battery ring and laptop edges did not improve");
        QVERIFY2(error(on, QRectF(295, 70, 55, 55)) < error(off, QRectF(295, 70, 55, 55)) * .6,
                 "Native text blending did not restore antialiasing for subsequent rings");
        const QRect textArea = QRectF(QPointF(125, 20) * dpr, QSizeF(245, 50) * dpr).toAlignedRect();
        QCOMPARE(on.copy(textArea), off.copy(textArea));
        const QString folder = QStringLiteral("artifacts/image-aa");
        QDir().mkpath(folder);
        QVERIFY(off.save(folder + QStringLiteral("/battery-off.png")));
        QVERIFY(on.save(folder + QStringLiteral("/battery-on.png")));
        QVERIFY(reference.save(folder + QStringLiteral("/battery-reference.png")));
        QCOMPARE(grab(false), off);
        const quint64 revision = surface.frameRevision();
        QVERIFY(!surface.surfaceSnapshot().isNull());
        QCOMPARE(surface.frameRevision(), revision);
        surface.setImageAntialiasingEnabled(true);
        surface.setFixedSize(410, 150);
        surface.grabFramebuffer();
        QCOMPARE(surface.m_antialiasingFbo->size(), QSize(qRound(410 * dpr), qRound(150 * dpr)));
    }

    void imageAntialiasingPrefiltersSmallImages() {
        QImage stripes(256, 256, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < stripes.height(); ++y)
            for (int x = 0; x < stripes.width(); ++x)
                stripes.setPixelColor(x, y, x % 2 ? Qt::white : Qt::black);
        const auto render = [&](bool enabled, qreal dpr) {
            QImage result(QSize(qRound(25 * dpr), qRound(25 * dpr)), stripes.format());
            result.setDevicePixelRatio(dpr);
            result.fill(Qt::transparent);
            GraphicsQuality::Scope quality(enabled);
            QPainter painter(&result);
            GraphicsQuality::drawImage(painter, QRectF(0, 0, 25, 25), stripes);
            return result;
        };
        for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
            const QImage on = render(true, dpr), off = render(false, dpr);
            double onError = 0, offError = 0;
            // 排除分数 DPR 下目标矩形末端的覆盖像素，检查图像内部的面积平均。
            for (int y = 1; y < on.height() - 1; ++y)
                for (int x = 1; x < on.width() - 1; ++x) {
                    onError += qAbs(qRed(on.pixel(x, y)) - 128);
                    offError += qAbs(qRed(off.pixel(x, y)) - 128);
                }
            QVERIFY(onError < offError * .1);
        }
    }

    void imageAntialiasingSettingsApplyImmediatelyAndRefreshGallery() {
        QVERIFY(AppSettings().value("appearance/imageAntialiasing").toBool());
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Battery, false,
                             QStringLiteral("aa-settings"), 0, true);
        WidgetLibraryDialog library;
        const QImage enabled = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, {164, 164});
        const int font = DesktopWidget::globalFontSmoothing();
        const auto edit = [&](bool accept) {
            bool found = false;
            QTimer::singleShot(0, &widget, [&] {
                auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
                if (!dialog) return;
                auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
                auto* box = dialog->findChild<QCheckBox*>("imageAntialiasing");
                if (box) {
                    box->setChecked(!box->isChecked());
                    QCOMPARE(widget.imageAntialiasingEnabled(), box->isChecked());
                    QCOMPARE(library.imageAntialiasingEnabled(), box->isChecked());
                    QCOMPARE(AppSettings().value("appearance/imageAntialiasing").toBool(), box->isChecked());
                    found = true;
                }
                accept && found ? dialog->accept() : dialog->reject();
            });
            widget.showSettingsDialog();
            return found;
        };
        QVERIFY(edit(false));
        QVERIFY(!widget.imageAntialiasingEnabled());
        QVERIFY(!library.imageAntialiasingEnabled());
        QVERIFY(!AppSettings().value("appearance/imageAntialiasing").toBool());
        QtGlassFlowScene restored;
        QVERIFY(!restored.imageAntialiasingEnabled());
        const QImage disabled = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, {164, 164});
        QVERIFY(enabled != disabled);
        QCOMPARE(DesktopWidget::globalFontSmoothing(), font);
        QVERIFY(edit(true));
        QVERIFY(widget.imageAntialiasingEnabled());
        QVERIFY(library.imageAntialiasingEnabled());
        QVERIFY(restored.imageAntialiasingEnabled());
        QCOMPARE(DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, {164, 164}), enabled);
    }

    void updatesCompareOnlyFirstEightDigits_data() {
        QTest::addColumn<QString>("tag");
        QTest::addColumn<bool>("available");
        QTest::newRow("newer-date-beta") << updateTag() << true;
        QTest::newRow("same-date-other-version") << updateTag(0, "999B9") << false;
        QTest::newRow("same-date-no-suffix") << updateTag(0, {}) << false;
        QTest::newRow("older-date-high-version") << updateTag(-1, "999") << false;
        QTest::newRow("identical") << QString::fromLatin1(AppConfig::BuildId) << false;
    }

    void updatesCompareOnlyFirstEightDigits() {
        QFETCH(QString, tag); QFETCH(bool, available);
        UpdateChecker checker;
        const QJsonObject release{{"tag_name", tag}, {"name", QStringLiteral("新版本标题")},
            {"body", QStringLiteral("修复天气刷新\n新增玻璃效果")}, {"prerelease", true}};
        checker.readReleases(QJsonDocument(QJsonArray{release}).toJson());
        QCOMPARE(checker.state(), available ? UpdateChecker::State::Available : UpdateChecker::State::Current);
        QCOMPARE(checker.releaseName(), QStringLiteral("新版本标题"));
        QCOMPARE(checker.releaseNotes(), QStringLiteral("修复天气刷新\n新增玻璃效果"));
        QCOMPARE(checker.releaseUrl().host(), QStringLiteral("github.com"));
    }

    void updatesHandleUnsortedDraftAndInvalidResponses() {
        UpdateChecker checker;
        QJsonArray releases{
            QJsonObject{{"tag_name", updateTag(5, {})}, {"name", "草稿"}, {"draft", true}},
            QJsonObject{{"tag_name", updateTag(1, "beta")}, {"name", "新版本"}},
            QJsonObject{{"tag_name", updateTag(0, "110B1")}, {"name", "旧版本"}},
            QJsonObject{{"tag_name", "20269999"}, {"name", "无效日期"}},
            QJsonObject{{"tag_name", "latest"}, {"name", "无日期"}}};
        checker.readReleases(QJsonDocument(releases).toJson());
        QCOMPARE(checker.state(), UpdateChecker::State::Available);
        QCOMPARE(checker.releaseName(), QStringLiteral("新版本"));
        for (const QByteArray& response : {QByteArray("[]"), QByteArray("{}"), QByteArray("bad json")}) {
            checker.readReleases(response);
            QCOMPARE(checker.state(), UpdateChecker::State::Error);
            QVERIFY(!checker.message().isEmpty());
        }
    }

    void updatesRecoverFromNetworkFailureAndPreventDuplicateRequests() {
        UpdateTestNetwork network;
        UpdateChecker checker(nullptr, &network);
        QSignalSpy changes(&checker, &UpdateChecker::changed);
        network.status = 403;
        checker.check(); checker.check();
        QCOMPARE(network.requests, 1);
        QCOMPARE(checker.state(), UpdateChecker::State::Checking);
        QTRY_COMPARE(checker.state(), UpdateChecker::State::Error);
        QVERIFY(checker.message().contains(QStringLiteral("上限")));
        network.status = 200;
        network.payload = QJsonDocument(QJsonArray{QJsonObject{{"tag_name", updateTag()}, {"name", "Update title"}, {"body", "Release notes"}, {"prerelease", true}}}).toJson();
        checker.check();
        QTRY_COMPARE(checker.state(), UpdateChecker::State::Available);
        QCOMPARE(network.requests, 2);
        QCOMPARE(network.lastRequest.url().scheme(), QStringLiteral("https"));
        QCOMPARE(network.lastRequest.url().path(), QStringLiteral("/repos/aiboqiao6/macdowsOS-Widget/releases"));
        QVERIFY(network.lastRequest.transferTimeout() > 0);
        QCOMPARE(changes.count(), 4);
    }

    void settingsNavigationAndUpdatePopupShowTitleAndNotes() {
        SettingsDialog dialog(true);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* pages = dialog.findChild<QStackedWidget*>("settingsPages");
        auto* search = dialog.findChild<QLineEdit*>("settingsSearch");
        QVERIFY(pages && search);
        auto* back = dialog.findChild<QPushButton*>("settingsBack");
        auto* forward = dialog.findChild<QPushButton*>("settingsForward");
        QVERIFY(back && forward);
        QVERIFY(!back->isEnabled() && !forward->isEnabled());
        QCOMPARE(pages->count(), int(SettingsDialog::PageCount));
        QVERIFY(!dialog.findChild<QWidget*>("settingsAvatar"));
        QVERIFY(!dialog.findChild<QWidget*>("settingsIdentity"));
        QVERIFY(!dialog.findChild<QWidget*>("settingsHistory"));
        QVERIFY(!dialog.findChild<QWidget*>("historyButton"));
        auto* version = dialog.findChild<QLabel*>("aboutVersion");
        auto* build = dialog.findChild<QLabel*>("aboutBuild");
        QVERIFY(version && build);
        QVERIFY(pages->widget(SettingsDialog::About)->isAncestorOf(version));
        QVERIFY(pages->widget(SettingsDialog::About)->isAncestorOf(build));
        QVERIFY(pages->widget(SettingsDialog::About)->isAncestorOf(
            dialog.findChild<QPushButton*>("checkForUpdates")));
        for (auto* label : dialog.findChild<QWidget*>("settingsSidebar")->findChildren<QLabel*>())
            QVERIFY(!label->text().contains(QString::fromLatin1(AppConfig::Version)));
        dialog.findChild<QPushButton*>("settingsNav5")->click();
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::About));
        QVERIFY(back->isEnabled() && !forward->isEnabled());
        back->click();
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::General));
        QVERIFY(!back->isEnabled() && forward->isEnabled());
        forward->click();
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::About));
        back->click();
        dialog.findChild<QPushButton*>("settingsNav1")->click();
        QVERIFY(!forward->isEnabled());
        dialog.selectPage(SettingsDialog::About);
        dialog.selectPage(SettingsDialog::About);
        back->click();
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::Appearance));
        forward->click();
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::About));
        for (int i=0;i<SettingsDialog::PageCount;++i) QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("settingsNav%1").arg(i)));
        QVERIFY(!dialog.findChild<QPushButton*>(QStringLiteral("settingsNav%1").arg(SettingsDialog::PageCount)));
        search->setText(QStringLiteral("软件更新"));
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::About));
        search->setText(QStringLiteral("天气"));
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::Weather));
        QVERIFY(dialog.findChild<QPushButton*>("settingsNav5")->isHidden());
        back->click();
        QVERIFY(search->text().isEmpty());
        QVERIFY(!dialog.findChild<QPushButton*>("settingsNav5")->isHidden());
        QCOMPARE(pages->currentIndex(), int(SettingsDialog::About));
        auto* checker = dialog.findChild<UpdateChecker*>();
        QVERIFY(checker);
        checker->readReleases(QJsonDocument(QJsonArray{QJsonObject{{"tag_name", updateTag()}, {"name", "macdowsOS Desktop 新版"}, {"body", QStringLiteral("更新日志第一行\n修复玻璃渲染")}}}).toJson());
        auto* popup = dialog.findChild<QDialog*>("updateAvailableDialog");
        QVERIFY(popup);
        QTRY_VERIFY(popup->isVisible());
        QCOMPARE(popup->windowModality(), Qt::WindowModal);
        QCOMPARE(popup->findChild<QLabel*>("updateReleaseTitle")->text(), QStringLiteral("macdowsOS Desktop 新版"));
        QCOMPARE(popup->findChild<QTextBrowser*>("updateReleaseNotes")->toPlainText(), QStringLiteral("更新日志第一行\n修复玻璃渲染"));
        QVERIFY(QTest::qWaitForWindowExposed(popup));
        popup->grab().save("artifacts/settings-update-popup.png");
        popup->reject();
        QTest::qWait(100);
        dialog.selectPage(SettingsDialog::General);
        dialog.grab().save("artifacts/settings-dark.png");
        dialog.setDarkAppearance(false);
        QTest::qWait(100);
        dialog.grab().save("artifacts/settings-light.png");
        dialog.reject();
    }

    void settingsPagesRemainUsableWithoutFooterAtCompactSize() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool inspected = false;
        QTimer::singleShot(100, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            for (bool dark : {true, false}) {
                dialog->setDarkAppearance(dark);
                for (int i = SettingsDialog::General; i <= SettingsDialog::About; ++i) {
                    dialog->selectPage(i);
                    QTest::qWait(80);
                    dialog->grab().save((dark ? QStringLiteral("artifacts/settings-page-%1.png")
                        : QStringLiteral("artifacts/settings-light-page-%1.png")).arg(i));
                }
            }
            dialog->setDarkAppearance(true);
            dialog->resize(720, 520);
            dialog->selectPage(SettingsDialog::Appearance);
            QTest::qWait(80);
            QVERIFY(!dialog->findChild<QPushButton*>("settingsDone"));
            QVERIFY(!dialog->findChild<QPushButton*>("settingsCancel"));
            QVERIFY(!dialog->findChild<QWidget*>("settingsFooter"));
            auto* pages = dialog->findChild<QStackedWidget*>("settingsPages");
            auto* scroll = qobject_cast<QScrollArea*>(pages->currentWidget());
            QVERIFY(scroll && scroll->verticalScrollBar()->maximum() > 0);
            dialog->grab().save("artifacts/settings-compact.png");
            dialog->setDarkAppearance(false);
            dialog->resize(960, 720);
            QTest::qWait(80);
            dialog->grab().save("artifacts/settings-appearance-light.png");
            inspected = true;
            dialog->reject();
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
    }

    void settingsScaleFollowsSliderAndFitsScreen_data() {
        QTest::addColumn<int>("percent");
        for (int percent : {40, 75, 125, 200})
            QTest::newRow(qPrintable(QString::number(percent))) << percent;
    }

    void settingsScaleFollowsSliderAndFitsScreen() {
        QFETCH(int, percent);
        AppSettings().setValue("appearance/scale", .8);
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool inspected = false;
        QTimer::singleShot(80, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            QCOMPARE(dialog->property("settingsInterfaceScale").toDouble(), .8);
            const qreal basePoints = dialog->font().pointSizeF()
                / dialog->property("settingsEffectiveScale").toDouble();
            QWidget reference;
            AppFonts::useInterfaceText(&reference);
            const qreal referencePoints = reference.font().pointSizeF() > 0 ? reference.font().pointSizeF()
                : QFontInfo(reference.font()).pixelSize() * 72. / reference.logicalDpiY();
            QVERIFY(qAbs(basePoints - referencePoints * SettingsAppearance::number(dialog, "fontScale") * 1.3) < .00001);
            const QSize original = dialog->size();
            auto* slider = dialog->findChild<QSlider*>("scaleSlider");
            QVERIFY(slider);
            dialog->selectPage(SettingsDialog::Appearance);
            slider->setValue(percent);
            QCoreApplication::processEvents();
            QCOMPARE(dialog->property("settingsInterfaceScale").toDouble(), percent / 100.);
            const qreal effective = dialog->property("settingsEffectiveScale").toDouble();
            QVERIFY(effective <= percent / 100.);
            QCOMPARE(dialog->font().pointSizeF(), basePoints * effective);
            QCOMPARE(dialog->findChild<QPushButton*>("settingsNav0")->height(),
                SettingsAppearance::px(dialog, "navigationHeight"));
            auto* toggle = dialog->findChild<QCheckBox*>("mouseThrough");
            QCOMPARE(toggle->width(), SettingsAppearance::px(dialog, "toggleWidth"));
            QVERIFY(dialog->screen()->availableGeometry().contains(dialog->geometry()));
            QVERIFY(dialog->size() != original);
            dialog->selectPage(SettingsDialog::Material);
            QCoreApplication::processEvents();
            auto* number = dialog->findChild<QDoubleSpinBox*>("materialOpacity");
            auto* indicator = number->findChild<QWidget*>("settingsStepperIndicator");
            QVERIFY(number->rect().contains(indicator->geometry()));
            QVERIFY2(!number->findChild<QLineEdit*>()->geometry().intersects(indicator->geometry()),
                qPrintable(QStringLiteral("editor %1,%2 %3x%4, stepper %5,%6 %7x%8")
                    .arg(number->findChild<QLineEdit*>()->x()).arg(number->findChild<QLineEdit*>()->y())
                    .arg(number->findChild<QLineEdit*>()->width()).arg(number->findChild<QLineEdit*>()->height())
                    .arg(indicator->x()).arg(indicator->y()).arg(indicator->width()).arg(indicator->height())));
            const QFont scaledFont = dialog->font();
            const QSize scaledSize = dialog->size();
            dialog->setDarkAppearance(!dialog->property("settingsDark").toBool());
            QCOMPARE(dialog->font(), scaledFont);
            QCOMPARE(dialog->size(), scaledSize);
            dialog->grab().save(QStringLiteral("artifacts/settings-interface-scale-%1.png").arg(percent));
            slider->setValue(80);
            QCoreApplication::processEvents();
            QCOMPARE(dialog->size(), original);
            slider->setValue(percent);
            inspected = true;
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
        QCOMPARE(widget.m_widgetScale, percent / 100.);
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), percent / 100.);
    }

    void settingsBottomRightCornerStaysRounded_data() {
        QTest::addColumn<int>("percent");
        for (int percent : {40, 100, 200})
            QTest::newRow(qPrintable(QString::number(percent))) << percent;
    }

    void settingsBottomRightCornerStaysRounded() {
        QFETCH(int, percent);
        AppSettings().setValue("appearance/scale", percent / 100.);
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool inspected = false;
        QTimer::singleShot(80, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto* pages = dialog->findChild<QStackedWidget*>("settingsPages");
            for (bool dark : {false, true}) {
                dialog->setDarkAppearance(dark);
                for (int page = SettingsDialog::General; page <= SettingsDialog::About; ++page) {
                    dialog->selectPage(page);
                    QCoreApplication::processEvents();
                    auto* scroll = qobject_cast<QScrollArea*>(pages->currentWidget());
                    QVERIFY(scroll);
                    for (bool bottom : {false, true}) {
                        scroll->verticalScrollBar()->setValue(bottom ? scroll->verticalScrollBar()->maximum() : 0);
                        QCoreApplication::processEvents();
                        const QImage frame = dialog->grab().toImage();
                        const int radius = qRound(SettingsAppearance::px(dialog, "windowRadius") * frame.devicePixelRatio());
                        const auto pixel = [&](qreal x, qreal y) {
                            return frame.pixelColor(frame.width() - 1 - qRound(radius * x),
                                frame.height() - 1 - qRound(radius * y));
                        };
                        const QString context = QStringLiteral("scale %1, dark %2, page %3, bottom %4")
                            .arg(percent).arg(dark).arg(page).arg(bottom);
                        // Test alpha, not just background color: the desktop must
                        // remain visible outside the curve, even at scroll end.
                        QVERIFY2(pixel(0, 0).alpha() == 0, qPrintable(context));
                        QVERIFY2(pixel(.1, .1).alpha() == 0, qPrintable(context));
                        QVERIFY2(pixel(.7, .7).alpha() == 255, qPrintable(context));
                        QVERIFY2(pixel(1.5, .1).alpha() == 255, qPrintable(context));
                        QVERIFY2(pixel(.1, 1.5).alpha() == 255, qPrintable(context));
                        int partial = 0;
                        for (int y = 0; y < radius; ++y)
                            for (int x = 0; x < radius; ++x) {
                                const int alpha = frame.pixelColor(frame.width() - 1 - x, frame.height() - 1 - y).alpha();
                                partial += alpha > 0 && alpha < 255;
                            }
                        QVERIFY2(partial > 0, qPrintable(context));
                        if (page == SettingsDialog::Appearance && bottom)
                            QVERIFY(frame.save(QStringLiteral("artifacts/settings-rounded-%1-%2.png")
                                .arg(percent).arg(dark ? "dark" : "light")));
                    }
                }
            }
            inspected = true;
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
    }

    void settingsTrafficIsFlatAndRespondsToPress() {
        SettingsDialog dialog(true);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto close = qScopeGuard([&] { dialog.reject(); });
        auto* search = dialog.findChild<QLineEdit*>("settingsSearch");
        const QStringList names{"settingsClose", "settingsMinimize", "settingsZoom"};
        const char* roles[]{"trafficClose", "trafficMinimize", "trafficZoom"};
        for (bool dark : {true, false}) {
            dialog.setDarkAppearance(dark);
            search->setFocus();
            QTest::mouseMove(&dialog, dialog.rect().bottomRight() - QPoint(30, 30));
            for (int i = 0; i < names.size(); ++i) {
                auto* button = dialog.findChild<QPushButton*>(names[i]);
                QVERIFY(button);
                const QImage frame = button->grab().toImage();
                const QColor fill = SettingsAppearance::color(&dialog, roles[i]);
                for (qreal y : {.25, .5, .75})
                    QCOMPARE(frame.pixelColor(frame.width() / 2, qRound(frame.height() * y)), fill);
            }
        }
        auto* zoom = dialog.findChild<QPushButton*>("settingsZoom");
        QSignalSpy zoomed(zoom, &QPushButton::clicked);
        const QImage normal = zoom->grab().toImage();
        QTest::mousePress(zoom, Qt::LeftButton);
        QVERIFY(zoom->isDown());
        const QImage pressed = zoom->grab().toImage();
        QVERIFY(pressed != normal);
        QVERIFY(pressed.pixelColor(pressed.width() / 2, pressed.height() / 4).lightness()
            < normal.pixelColor(normal.width() / 2, normal.height() / 4).lightness());
        QCOMPARE(zoomed.count(), 0);
        QTest::mouseRelease(zoom, Qt::LeftButton);
        QCOMPARE(zoomed.count(), 1);
        QTRY_VERIFY(dialog.isMaximized());
        zoom->setFocus();
        QTest::keyPress(zoom, Qt::Key_Space);
        QVERIFY(zoom->isDown());
        QTest::keyRelease(zoom, Qt::Key_Space);
        QTRY_VERIFY(!dialog.isMaximized());
        auto* minimize = dialog.findChild<QPushButton*>("settingsMinimize");
        QTest::mousePress(minimize, Qt::LeftButton);
        QVERIFY(minimize->isDown());
        QTest::mouseRelease(minimize, Qt::LeftButton);
        QTRY_VERIFY(dialog.isMinimized());
        dialog.showNormal();
        auto* red = dialog.findChild<QPushButton*>("settingsClose");
        QSignalSpy closed(&dialog, &QDialog::rejected);
        QTest::mouseClick(red, Qt::LeftButton, Qt::NoModifier, QPoint(1, 1));
        QCOMPARE(closed.count(), 0);
        QTest::mousePress(red, Qt::LeftButton);
        QVERIFY(red->isDown());
        QVERIFY(dialog.isVisible());
        QTest::mouseRelease(red, Qt::LeftButton);
        QCOMPARE(closed.count(), 1);
        QVERIFY(!dialog.isVisible());
    }

    void settingsFocusOutlinesFollowActualControls() {
        SettingsDialog dialog(true);
        auto* group = dialog.addGroup(SettingsDialog::General);
        auto* combo = new QComboBox(&dialog);
        combo->addItems({QStringLiteral("短选项"), QStringLiteral("用于展开列表宽度的一条较长选项")});
        auto* toggle = new QCheckBox(&dialog);
        auto* number = new AppText::DoubleSpinBox(&dialog);
        number->setRange(0, 100);
        number->setValue(65);
        auto* scale = new ScaleSelector(100, &dialog);
        scale->setPreviewEnabled(false);
        dialog.addRow(group, QStringLiteral("下拉框"), combo);
        dialog.addRow(group, QStringLiteral("开关"), toggle);
        dialog.addRow(group, QStringLiteral("数值"), number);
        group->addWidget(scale);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto close = qScopeGuard([&] { dialog.reject(); });
        for (qreal factor : {.75, 1., 1.5}) {
            dialog.setInterfaceScale(factor);
            QCoreApplication::processEvents();
            const QRectF track = SettingsAppearance::toggleRect(&dialog, toggle);
            const auto switchOutline = SettingsAppearance::focusOutline(&dialog, toggle);
            QVERIFY(track.contains(switchOutline.boundingRect()));
            QVERIFY(switchOutline.boundingRect().height() < toggle->height());
            QVERIFY(!switchOutline.contains(switchOutline.boundingRect().topLeft()));
            const QRectF comboOutline = SettingsAppearance::focusOutline(&dialog, combo).boundingRect();
            QVERIFY(comboOutline.left() > combo->width() / 4.);
            QVERIFY(QRectF(combo->rect()).contains(comboOutline));
            const QRectF numberOutline = SettingsAppearance::focusOutline(&dialog, number).boundingRect();
            QVERIFY(numberOutline.left() > 0);
            QVERIFY(QRectF(number->rect()).contains(numberOutline));
            auto* overlay = number->findChild<QWidget*>("settingsFocusIndicator");
            QVERIFY(overlay && overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
            QCOMPARE(overlay->geometry(), number->rect());
            auto* slider = scale->slider();
            slider->setValue(60);
            const QRectF first = SettingsAppearance::focusOutline(&dialog, slider).boundingRect();
            slider->setValue(180);
            const QRectF last = SettingsAppearance::focusOutline(&dialog, slider).boundingRect();
            QVERIFY(last.left() > first.right());
            QCOMPARE(first.size(), last.size());
            QVERIFY(last.width() < slider->width() / 3.);
            int index = 0;
            for (QWidget* control : QList<QWidget*>{combo, toggle, number, slider}) {
                control->setFocus(Qt::TabFocusReason);
                QCoreApplication::processEvents();
                if (auto* focus = control->findChild<QWidget*>("settingsFocusIndicator"))
                    QVERIFY(focus->isVisible());
                if (control == slider) {
                    const QImage frame = slider->grab().toImage();
                    QRect whiteHandle;
                    for (int y = 0; y < frame.height(); ++y)
                        for (int x = 0; x < frame.width(); ++x) {
                            const QColor pixel = frame.pixelColor(x, y);
                            if (pixel.red() > 230 && pixel.green() > 230 && pixel.blue() > 230)
                                whiteHandle |= QRect(x, y, 1, 1);
                        }
                    QVERIFY(!whiteHandle.isEmpty());
                    const QPointF outlineCenter = SettingsAppearance::focusOutline(&dialog, slider).boundingRect().center()
                        * slider->devicePixelRatioF();
                    QVERIFY(qAbs(outlineCenter.x() - whiteHandle.center().x()) <= slider->devicePixelRatioF() * 1.5);
                    QVERIFY(qAbs(outlineCenter.y() - whiteHandle.center().y()) <= slider->devicePixelRatioF() * 1.5);
                }
                dialog.grab().save(QStringLiteral("artifacts/settings-shaped-focus-%1-%2.png").arg(factor).arg(index++));
            }
        }
    }

    void settingsControlsMatchPaintedHitAreasAndApplyLive() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        const bool originalStartup = widget.isStartupEnabled();
        bool inspected = false;
        QTimer::singleShot(100, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto* through = dialog->findChild<QCheckBox*>("mouseThrough");
            auto* power = dialog->findChild<QCheckBox*>("lowPowerRefresh");
            auto* backdrop = dialog->findChild<QCheckBox*>("liveBackdrop");
            auto* quality = dialog->findChild<QComboBox*>("renderQuality");
            auto* opacity = dialog->findChild<QDoubleSpinBox*>("materialOpacity");
            QVERIFY(through && power && backdrop && quality && opacity);
            QVERIFY(dialog->findChild<QComboBox*>("fontAntialiasing"));
            for (auto* label : dialog->findChildren<QLabel*>()) {
                QVERIFY(label->text() != QStringLiteral("文字显示"));
                QVERIFY(!label->text().contains(QStringLiteral("统一使用内置苹方与自研灰阶栅格器")));
            }
            const QFont initialFont = dialog->font();
            const int initialNavigationHeight = dialog->findChild<QPushButton*>("settingsNav0")->height();
            for (bool dark : {true, false}) {
                dialog->setDarkAppearance(dark);
                dialog->selectPage(SettingsDialog::General);
                QTest::qWait(30);
                QCOMPARE(through->width(), SettingsAppearance::px(dialog, "toggleWidth"));
                QVERIFY(!power->isEnabled());
                // Both ends of the visible switch must operate the native control.
                QTest::mouseClick(through, Qt::LeftButton, Qt::NoModifier,
                    QPoint(through->width() - 4, through->height() / 2));
                QVERIFY(widget.mouseThroughEnabled());
                QVERIFY(power->isEnabled());
                QTest::keyClick(power, Qt::Key_Space);
                QVERIFY(widget.lowPowerRefreshEnabled());
                QVERIFY(AppSettings().value("interaction/lowPowerRefresh").toBool());
                QTest::mouseClick(through, Qt::LeftButton, Qt::NoModifier,
                    QPoint(4, through->height() / 2));
                QVERIFY(!widget.mouseThroughEnabled());
                QVERIFY(!power->isChecked() && !power->isEnabled());
                QVERIFY(!widget.lowPowerRefreshEnabled());
                QVERIFY(!AppSettings().value("interaction/mouseThrough").toBool());
                QVERIFY(!AppSettings().value("interaction/lowPowerRefresh").toBool());

                dialog->selectPage(SettingsDialog::Appearance);
                auto* pages = dialog->findChild<QStackedWidget*>("settingsPages");
                auto* scroll = qobject_cast<QScrollArea*>(pages->currentWidget());
                scroll->ensureWidgetVisible(quality);
                const bool before = backdrop->isChecked();
                QTest::mouseClick(backdrop, Qt::LeftButton);
                QCOMPARE(widget.liveBackdropEnabled(), !before);
                QCOMPARE(AppSettings().value("appearance/liveBackdrop").toBool(), !before);
                bool selectedInGlass = false;
                QTimer::singleShot(0, quality, [&] {
                    auto *menu = dynamic_cast<LiquidGlassMenu *>(QApplication::activePopupWidget());
                    if (!menu) return;
                    selectedInGlass = true;
                    QTest::keyClick(menu, Qt::Key_Down);
                    QTest::keyClick(menu, Qt::Key_Return);
                });
                quality->showPopup();
                QVERIFY(selectedInGlass);
                QVERIFY(!QApplication::activePopupWidget());
                QCOMPARE(widget.renderScale(), quality->currentData().toFloat());
                QCOMPARE(AppSettings().value("performance/renderScale").toFloat(), widget.renderScale());
                QCoreApplication::processEvents();
                QCOMPARE(dialog->font(), initialFont);
                QCOMPARE(dialog->findChild<QPushButton*>("settingsNav0")->height(), initialNavigationHeight);
                QCOMPARE(DesktopWidget::globalFontSmoothing(), 4);
                QCOMPARE(AppSettings().value("appearance/fontSmoothing").toInt(), 4);

                dialog->selectPage(SettingsDialog::Material);
                QTest::qWait(30);
                auto* indicator = opacity->findChild<QWidget*>("settingsStepperIndicator");
                auto* editor = opacity->findChild<QLineEdit*>();
                QVERIFY(indicator && editor);
                QCOMPARE(indicator->geometry().right(), opacity->rect().right());
                QVERIFY(!editor->geometry().intersects(indicator->geometry()));
                const double value = opacity->value();
                const QPoint upper = indicator->geometry().center() - QPoint(0, indicator->height() / 4);
                const QPoint lower = indicator->geometry().center() + QPoint(0, indicator->height() / 4);
                if (value == opacity->maximum()) {
                    QTest::mouseClick(opacity, Qt::LeftButton, Qt::NoModifier, lower);
                    QCOMPARE(opacity->value(), value - 1);
                    QTest::mouseClick(opacity, Qt::LeftButton, Qt::NoModifier, upper);
                } else {
                    QTest::mouseClick(opacity, Qt::LeftButton, Qt::NoModifier, upper);
                    QCOMPARE(opacity->value(), value + 1);
                    QTest::mouseClick(opacity, Qt::LeftButton, Qt::NoModifier, lower);
                }
                QCOMPARE(opacity->value(), value);
                editor->setFocus();
                editor->selectAll();
                QTest::keyClicks(editor, "65");
                QCOMPARE(widget.glassOpacity(), 0.65f);
                QCOMPARE(AppSettings().value("material/opacity").toFloat(), 0.65f);
                dialog->grab().save(dark ? "artifacts/settings-live-material-dark.png"
                    : "artifacts/settings-live-material-light.png");
            }
            inspected = true;
            // Close while the numeric editor still has focus.
            dialog->close();
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
        QCOMPARE(widget.glassOpacity(), 0.65f);
        QCOMPARE(AppSettings().value("material/opacity").toFloat(), 0.65f);
        QCOMPARE(widget.isStartupEnabled(), originalStartup);
    }

    void offlinePreviewsNeverJoinLiveSettingsGroup() {
        DesktopWidget live(nullptr, DesktopWidget::CardKind::Clock, false);
        live.setDesktopCaptureEnabled(false);
        DesktopWidget preview(nullptr, DesktopWidget::CardKind::Clock, false, {}, 0, true);
        const qreal previewScale = preview.m_widgetScale;
        const int count = DesktopWidget::desktopInstances().size();
        QVERIFY(DesktopWidget::desktopInstances().contains(&live));
        QVERIFY(!DesktopWidget::desktopInstances().contains(&preview));
        live.syncGroupSettings(1.4, true, true, false, .6, 4, true);
        QCOMPARE(live.m_widgetScale, 1.4);
        QVERIFY(live.mouseThroughEnabled() && live.lowPowerRefreshEnabled());
        QCOMPARE(preview.m_widgetScale, previewScale);
        QVERIFY(!preview.mouseThroughEnabled() && !preview.lowPowerRefreshEnabled());
        const auto image = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0,
                                                        QSize(240, 240), 1.5);
        QVERIFY(!image.isNull());
        QCOMPARE(DesktopWidget::desktopInstances().size(), count);
        QVERIFY(AppSettings().value("interaction/lowPowerRefresh").toBool());
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 1.4);
    }

    void settingsReentrantScaleKeepsNewestChoiceOnDisk() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        widget.setDesktopCaptureEnabled(false);
        widget.setDesktopLayerEnabled(false);
        widget.setAnimationEnabled(false);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        class ResizeObserver final : public QObject {
          public:
            std::function<void()> resized;
            bool eventFilter(QObject *, QEvent *event) override {
                if (event->type() == QEvent::Resize && resized)
                    resized();
                return false;
            }
        } observer;
        bool nested = false, consistentBeforeResize = false;
        observer.resized = [&] {
            if (nested) return;
            nested = true;
            consistentBeforeResize = qFuzzyCompare(
                AppSettings().value("appearance/scale").toDouble(), widget.m_widgetScale);
            widget.applyScale(1.55);
        };
        widget.installEventFilter(&observer);
        widget.applyScale(1.4);
        QVERIFY(nested);
        QVERIFY(consistentBeforeResize);
        QCOMPARE(widget.m_widgetScale, 1.55);
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 1.55);
        widget.removeEventFilter(&observer);
        widget.hide();
    }

    void settingsScaleDragFlushesOnClose() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool inspected = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto* slider = dialog->findChild<QSlider*>("scaleSlider");
            QVERIFY(slider);
            dialog->selectPage(SettingsDialog::Appearance);
            slider->setSliderDown(true);
            slider->setValue(140);
            QTRY_COMPARE_WITH_TIMEOUT(widget.m_widgetScale, 1.4, 500);
            slider->setValue(155);
            inspected = true;
            dialog->close();
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
        QCOMPARE(widget.m_widgetScale, 1.55);
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 1.55);
    }

    void rightClickMenusOmitAbout() {
        if (!QSystemTrayIcon::isSystemTrayAvailable()) QSKIP("No Windows tray available");
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        widget.setupTrayIcon();
        QVERIFY(widget.m_trayIcon && !widget.m_trayIcon->contextMenu());
        auto* trayMenu = qobject_cast<QMenu*>(widget.m_trayIcon->property("glassContextMenu").value<QObject*>());
        QVERIFY(trayMenu);
        bool settings = false;
        for (QAction* action : trayMenu->actions()) {
            QVERIFY(!action->text().contains(QStringLiteral("关于")));
            settings |= action->text() == QStringLiteral("设置…");
        }
        QVERIFY(settings);
    }

    void settingsTextFollowsAntialiasingIndependentlyOfImageQuality() {
        DesktopWidget::setGlobalFontSmoothing(4);
        SettingsDialog dialog(true);
        auto* combo = new QComboBox(&dialog);
        combo->addItem(QStringLiteral("文字 Aa 123"));
        dialog.addRow(dialog.addGroup(SettingsDialog::General), QStringLiteral("渲染检查"), combo);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto close = qScopeGuard([&] { dialog.reject(); DesktopWidget::setGlobalFontSmoothing(4); });
        auto* title = dialog.findChild<QLabel*>("settingsTitle");
        auto* navigation = dialog.findChild<QPushButton*>("settingsNav1");
        QVERIFY(title && navigation);
        const auto snapshot = [](QWidget* widget) {
            QImage image(widget->size() * widget->devicePixelRatioF(), QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(widget->devicePixelRatioF());
            image.fill(Qt::transparent);
            widget->render(&image, QPoint(), QRegion(), QWidget::DrawChildren);
            return image;
        };
        const QImage originalTitle = snapshot(title);
        const QSize originalSize = dialog.size();
        const QFont originalFont = title->font();
        const QColor originalInk = navigation->property("settingsNavigationInk").value<QColor>();
        QVERIFY(originalFont.styleStrategy() & QFont::NoSubpixelAntialias);
        int glyphs = 0;
        for (int y = 0; y < originalTitle.height(); ++y)
            for (int x = 0; x < originalTitle.width(); ++x) {
                const QColor pixel = originalTitle.pixelColor(x, y);
                if (!pixel.alpha()) continue;
                ++glyphs;
                QCOMPARE(pixel.red(), pixel.green());
                QCOMPARE(pixel.green(), pixel.blue());
            }
        QVERIFY(glyphs > 20);
        const bool originalImages = AppSettings().value("appearance/imageAntialiasing", true).toBool();
        auto restoreImages = qScopeGuard([&] { DesktopWidget::setGlobalImageAntialiasing(originalImages); });
        for (int level : {0, 1, 2, 3, 4, 0, 4}) {
            DesktopWidget::setGlobalFontSmoothing(level);
            DesktopWidget::setGlobalImageAntialiasing(level % 2);
            AppSettings().setValue("performance/renderScale", level % 2 ? .6 : 1.5);
            QCoreApplication::processEvents();
            QCOMPARE(dialog.size(), originalSize);
            QCOMPARE(title->font().family(), originalFont.family());
            QCOMPARE(title->font().pixelSize(), originalFont.pixelSize());
            QCOMPARE(title->font().weight(), originalFont.weight());
            QCOMPARE(bool(title->font().styleStrategy() & QFont::NoAntialias), level == 0);
            if (level > 0) QVERIFY(title->font().styleStrategy() & QFont::NoSubpixelAntialias);
            const QImage antialiasedTitle = snapshot(title);
            const QImage antialiasedCombo = snapshot(combo);
            const QImage antialiasedNavigation = snapshot(navigation);
            DesktopWidget::setGlobalImageAntialiasing(!(level % 2));
            AppSettings().setValue("performance/renderScale", level % 2 ? 1.5 : .6);
            QCoreApplication::processEvents();
            QCOMPARE(snapshot(title), antialiasedTitle);
            QCOMPARE(snapshot(combo), antialiasedCombo);
            QCOMPARE(snapshot(navigation), antialiasedNavigation);
            if (level == 0) QVERIFY(antialiasedTitle != originalTitle);
            QCOMPARE(navigation->property("settingsNavigationInk").value<QColor>(), originalInk);
            // A settings window opened after changing the preference must match too.
            SettingsDialog next(true);
            QCOMPARE(next.font().styleStrategy(), dialog.font().styleStrategy());
            QCOMPARE(next.font().hintingPreference(), dialog.font().hintingPreference());
        }
        dialog.grab().save("artifacts/settings-stable-text.png");
    }

    void settingsLayoutCacheTracksFontAndNewControls() {
        SettingsDialog dialog(false);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto close = qScopeGuard([&] { dialog.reject(); });
        auto* navigation = dialog.findChild<QPushButton*>("settingsNav0");
        QVERIFY(navigation);
        const int originalHeight = navigation->height();
        QFont font = dialog.font();
        font.setPointSizeF(font.pointSizeF() * 1.2);
        dialog.setFont(font);
        QTRY_COMPARE(navigation->height(), SettingsAppearance::px(&dialog, "navigationHeight"));
        QVERIFY(navigation->height() > originalHeight);
        auto* combo = new QComboBox(&dialog);
        combo->addItems({QStringLiteral("较短"), QStringLiteral("更长的动态设置选项")});
        dialog.addRow(dialog.addGroup(SettingsDialog::General), QStringLiteral("新增设置"), combo);
        dialog.resize(dialog.size() + QSize(10, 0));
        QVERIFY(combo->property("settingsBodyFont").toBool());
        QVERIFY(combo->font().styleStrategy() & QFont::NoSubpixelAntialias);
        QVERIFY(combo->minimumWidth() <= combo->maximumWidth());
        dialog.setDarkAppearance(true);
        QCOMPARE(navigation->property("settingsNavigationInk").value<QColor>(), SettingsAppearance::color(&dialog, "navigationLight"));
        delete combo;
        dialog.resize(dialog.size() + QSize(10, 0));
    }

    void settingsSelectorUsesSharedGlassAndKeepsKeyboardInput() {
        SettingsDialog dialog(true);
        auto* combo = new QComboBox(&dialog);
        combo->addItems({QStringLiteral("第一项"), QStringLiteral("第二项")});
        dialog.addRow(dialog.addGroup(SettingsDialog::General), QStringLiteral("选择"), combo);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QVERIFY(combo->isVisible());
        QTest::keyClick(combo, Qt::Key_Space);
        QTRY_VERIFY(dialog.property("settingsPopupOpen").toBool());
        auto* selectorGlass = dialog.findChild<QtGlassFlowScene*>(QStringLiteral("settingsSelectorGlass"));
        QVERIFY(selectorGlass);
        QVERIFY(selectorGlass->darkModeEnabled());
        QVERIFY(selectorGlass->frameRevision() > 0);
        const QImage selectorFrame = selectorGlass->surfaceSnapshot(true);
        QVERIFY(!selectorFrame.isNull());
        QVERIFY(selectorFrame.pixelColor(selectorFrame.width() / 2, selectorFrame.height() / 2).alpha() > 0);
        QTest::keyClick(combo, Qt::Key_Down);
        QCOMPARE(combo->currentIndex(), 0);
        QTest::keyClick(combo, Qt::Key_Return);
        QCOMPARE(combo->currentIndex(), 1);
        QTRY_VERIFY(!dialog.property("settingsPopupOpen").toBool());
    }

    void settingsClockStopsWhileMinimizedAndRestarts() {
        SettingsDialog dialog(false);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto close = qScopeGuard([&] { dialog.reject(); });
        const auto clocks = dialog.findChildren<QThread*>(QString(), Qt::FindDirectChildrenOnly);
        QCOMPARE(clocks.size(), 1);
        QVERIFY(clocks.first()->isRunning());
        dialog.showMinimized();
        QTRY_VERIFY(dialog.isMinimized());
        QTRY_VERIFY(!clocks.first()->isRunning());
        const quint64 ticks = dialog.property("settingsVSyncTicks").toULongLong();
        QTest::qWait(120);
        QCOMPARE(dialog.property("settingsVSyncTicks").toULongLong(), ticks);
        dialog.showNormal();
        QTRY_VERIFY(clocks.first()->isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(dialog.property("settingsVSyncTicks").toULongLong() > ticks, 2000);
    }

    void settingsWindowPerformance() {
        ColorWindow background;
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool inspected = false;
        QTimer::singleShot(100, &widget, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([&] { dialog->reject(); });
            dialog->setWindowFlag(Qt::WindowStaysOnTopHint);
            dialog->show(); dialog->raise();
            auto* blur = static_cast<SettingsBackdrop*>(dialog->findChild<QWidget*>("settingsSidebarBlur"));
            QVERIFY(blur);
            QTRY_VERIFY_WITH_TIMEOUT(!blur->backdropPixelSize().isEmpty(), 4000);
            QList<double> resizeMs, responseMs, blurMs;
            const QSize original = dialog->size();
            for (int i = 0; i < 50; ++i) {
                QElapsedTimer elapsed; elapsed.start();
                dialog->resize(original + QSize((i % 2 ? 1 : -1) * (12 + i), 0));
                QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
                if (i >= 5) resizeMs.append(elapsed.nsecsElapsed() / 1e6);
                QCoreApplication::processEvents();
            }
            dialog->resize(original);
            QTest::qWait(150);
            for (int i = 0; i < 10; ++i) {
                background.color = i % 2 ? QColor(30, 60, 230) : QColor(230, 40, 30);
                QElapsedTimer elapsed; elapsed.start();
                background.update();
                const auto matches = [&] {
                    const auto image = blur->grab().toImage();
                    const QColor pixel = image.pixelColor(image.width() / 2, image.height() * 3 / 4);
                    return qAbs(pixel.red() - background.color.red()) < 15
                        && qAbs(pixel.blue() - background.color.blue()) < 15;
                };
                while (!matches() && elapsed.elapsed() < 1500) QTest::qWait(2);
                QVERIFY(matches());
                responseMs.append(elapsed.nsecsElapsed() / 1e6);
            }
            QImage source(240, 600, QImage::Format_RGB32);
            for (int y = 0; y < source.height(); ++y)
                for (int x = 0; x < source.width(); ++x)
                    source.setPixel(x, y, qRgb(x % 256, y % 256, (x + y) % 256));
            for (int i = 0; i < 25; ++i) {
                QElapsedTimer elapsed; elapsed.start();
                const auto result = SettingsBackdrop::blurred(source, 4);
                QVERIFY(!result.isNull());
                if (i >= 5) blurMs.append(elapsed.nsecsElapsed() / 1e6);
            }
            const auto report = [](const char* label, QList<double> samples) {
                std::sort(samples.begin(), samples.end());
                qInfo() << label << "median_ms" << samples[samples.size() / 2]
                    << "p95_ms" << samples[qMin(samples.size() - 1, qsizetype(samples.size() * .95))];
            };
            report("settings_resize", resizeMs);
            report("settings_background_response", responseMs);
            report("settings_blur_240x600", blurMs);
#ifdef Q_OS_WIN
            const auto cpuTime = [] {
                FILETIME created{}, exited{}, kernel{}, user{};
                GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
                const auto ticks = [](FILETIME time) {
                    return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
                };
                return (ticks(kernel) + ticks(user)) / 10000.;
            };
            const auto footprint = [&](const char* state) {
                const double before = cpuTime();
                const auto ticks = dialog->property("settingsVSyncTicks").toULongLong();
                const auto frames = dialog->property("settingsBackdropFrames").toULongLong();
                QElapsedTimer wall; wall.start();
                QTest::qWait(2000);
                PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb = sizeof(memory);
                QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
                qInfo() << state << "cpu_ms_per_second" << (cpuTime() - before) * 1000 / wall.elapsed()
                    << "private_bytes" << quint64(memory.PrivateUsage)
                    << "working_set_bytes" << quint64(memory.WorkingSetSize)
                    << "ticks" << dialog->property("settingsVSyncTicks").toULongLong() - ticks
                    << "backgrounds" << dialog->property("settingsBackdropFrames").toULongLong() - frames;
            };
            footprint("settings_stationary");
            dialog->showMinimized();
            QTest::qWait(100);
            footprint("settings_minimized");
            dialog->showNormal();
#endif
            inspected = true;
        });
        widget.showSettingsDialog();
        QVERIFY(inspected);
    }

    void settingsBlurPreservesPixelsAndBoundsWork() {
        const auto oldBlur = [](const QImage& source, int radius) {
            QImage input = source.convertToFormat(QImage::Format_RGB32);
            for (int pass = 0; pass < 6; ++pass) {
                const bool horizontal = pass % 2 == 0;
                QImage output(input.size(), QImage::Format_RGB32);
                const int length = horizontal ? input.width() : input.height();
                const int lines = horizontal ? input.height() : input.width();
                const int count = 2 * radius + 1;
                for (int line = 0; line < lines; ++line) {
                    const auto pixel = [&](int offset) {
                        offset = qBound(0, offset, length - 1);
                        return reinterpret_cast<const QRgb*>(input.constScanLine(horizontal ? line : offset))[horizontal ? offset : line];
                    };
                    int red = 0, green = 0, blue = 0;
                    for (int offset = -radius; offset <= radius; ++offset) {
                        const QRgb c = pixel(offset);
                        red += qRed(c); green += qGreen(c); blue += qBlue(c);
                    }
                    for (int offset = 0; offset < length; ++offset) {
                        reinterpret_cast<QRgb*>(output.scanLine(horizontal ? line : offset))[horizontal ? offset : line]
                            = qRgb(red / count, green / count, blue / count);
                        const QRgb before = pixel(offset - radius), after = pixel(offset + radius + 1);
                        red += qRed(after) - qRed(before); green += qGreen(after) - qGreen(before); blue += qBlue(after) - qBlue(before);
                    }
                }
                input = std::move(output);
            }
            return input;
        };
        for (const QSize size : {QSize(1, 1), QSize(1, 17), QSize(17, 1), QSize(59, 37), QSize(240, 600)}) {
            QImage source(size, QImage::Format_RGB32);
            for (int y = 0; y < size.height(); ++y)
                for (int x = 0; x < size.width(); ++x)
                    source.setPixel(x, y, qRgb((x * 13 + y * 7) % 256, (x * 29 + y * 3) % 256, (x + y * 31) % 256));
            for (int radius : {1, 4, 30, 129}) {
                QElapsedTimer timer; timer.start();
                const QImage expected = oldBlur(source, radius);
                const qint64 before = timer.nsecsElapsed(); timer.restart();
                const QImage actual = SettingsBackdrop::blurred(source, radius);
                const qint64 after = timer.nsecsElapsed();
                QCOMPARE(actual, expected);
                if (size == QSize(240, 600) && radius == 4)
                    qInfo() << "Sidebar blur CPU ms before:" << before / 1e6 << "after:" << after / 1e6;
            }
        }
        SettingsBackdrop backdrop(nullptr);
        backdrop.resize(240, 600);
        int delivered = 0;
        backdrop.presented = [&] { ++delivered; };
        QImage source(240, 600, QImage::Format_RGB32);
        source.fill(Qt::red);
        for (int i = 0; i < 100; ++i) backdrop.setBackdrop(source, 4);
        source.fill(Qt::blue);
        backdrop.setBackdrop(source, 4);
        QTRY_VERIFY_WITH_TIMEOUT(delivered == 2, 2000);
        QCOMPARE(backdrop.grab().toImage().pixelColor(120, 300), QColor(Qt::blue));
        backdrop.setBackdrop(source, 4);
        backdrop.clearPending();
        QTest::qWait(80);
        QCOMPARE(delivered, 2);
        QVERIFY(backdrop.backdropPixelSize().isEmpty());
        auto* destroyed = new SettingsBackdrop(nullptr);
        destroyed->setBackdrop(source, 4);
        delete destroyed;
        QTest::qWait(30); // A running worker must never deliver to a destroyed widget.
    }

    void settingsSidebarFollowsWindowBehindIt() {
        ColorWindow background;
        background.color = QColor(230, 40, 30);
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        SettingsDialog dialog(true);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.show(); dialog.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* blur = dialog.findChild<QWidget*>("settingsSidebarBlur");
        auto* sidebar = dialog.findChild<QWidget*>("settingsSidebar");
        QVERIFY(blur && sidebar);
        QCOMPARE(blur->geometry(), sidebar->geometry());
        const auto rightPixel = [&dialog] {
            const QImage frame = dialog.grab().toImage();
            return frame.pixelColor(frame.width() * 4 / 5, frame.height() * 3 / 4);
        };
        const auto sample = [blur] {
            const QImage frame = blur->grab().toImage();
            return frame.pixelColor(frame.width() / 2, frame.height() * 3 / 4);
        };
        QTRY_VERIFY_WITH_TIMEOUT(sample().red() > sample().blue() + 30, 5000);
        const QColor opaqueRight = rightPixel();
        background.color = QColor(30, 60, 230);
        background.centerStripe = QColor(90, 200, 230);
        background.update();
        QTRY_VERIFY_WITH_TIMEOUT(sample().blue() > sample().red() + 30, 5000);
        QCOMPARE(rightPixel(), opaqueRight);
        const auto renderedSidebar = [&dialog] {
            const QImage frame = dialog.grab().toImage();
            return frame.pixelColor(frame.width() / 6, frame.height() * 3 / 4);
        };
        const auto sidebarMatches = [&](const QColor& source) {
            const QColor overlay = SettingsAppearance::color(&dialog, "sidebar");
            const qreal alpha = overlay.alphaF();
            const QColor actual = renderedSidebar();
            return qAbs(actual.red() - qRound(source.red() * (1 - alpha) + overlay.red() * alpha)) <= 4
                && qAbs(actual.green() - qRound(source.green() * (1 - alpha) + overlay.green() * alpha)) <= 4
                && qAbs(actual.blue() - qRound(source.blue() * (1 - alpha) + overlay.blue() * alpha)) <= 4;
        };
        background.centerStripe = QColor();
        background.update();
        for (bool dark : {true, false}) {
            dialog.setDarkAppearance(dark);
            QTRY_VERIFY2_WITH_TIMEOUT(sidebarMatches(background.color),
                qPrintable(QStringLiteral("dark=%1 rendered=%2 raw=%3").arg(dark)
                    .arg(renderedSidebar().name()).arg(sample().name())), 2000);
        }
        auto* navigation = dialog.findChild<QPushButton*>("settingsNav1");
        QVERIFY(navigation);
        for (bool dark : {true, false}) {
            dialog.setDarkAppearance(dark);
            const QColor stableInk = navigation->property("settingsNavigationInk").value<QColor>();
            for (bool bright : {true, false}) {
                background.color = bright ? Qt::white : Qt::black;
                background.update();
                QTRY_VERIFY_WITH_TIMEOUT(bright ? sample().lightness() > 235 : sample().lightness() < 20, 3000);
                QTRY_VERIFY_WITH_TIMEOUT(dark
                    ? navigation->property("settingsNavigationInk").value<QColor>().lightness() > 200
                    : navigation->property("settingsNavigationInk").value<QColor>().lightness() < 60, 3000);
                QCOMPARE(navigation->property("settingsNavigationInk").value<QColor>(), stableInk);
            }
        }
        // In-process widgets are deliberately excluded from WGC and must still
        // animate through the sidebar after its current backdrop is rebuilt.
        ImageQualityGlass lower;
        lower.setDesktopCaptureEnabled(false);
        lower.setGlassRenderingEnabled(false);
        lower.setFixedSize(background.size());
        lower.move(background.pos());
        QColor lowerColor(230, 40, 30);
        lower.content = [&](QPainter& painter) { painter.fillRect(lower.rect(), lowerColor); };
        lower.show(); lower.raise(); dialog.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        for (bool warm : {true, false, true, false}) {
            lowerColor = warm ? QColor(230, 40, 30) : QColor(30, 60, 230);
            lower.update();
            QTRY_VERIFY_WITH_TIMEOUT(sidebarMatches(lowerColor), 3000);
        }
        dialog.grab().save("artifacts/settings-live-blur.png");
        dialog.reject();
    }

    void settingsSidebarStaysLiveWhileDraggingAtIndependentResolution() {
        AppSettings().setValue("performance/renderScale", 1.5);
        ColorWindow background;
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        SettingsDialog dialog(false);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.show(); dialog.raise();
        auto close = qScopeGuard([&] { dialog.reject(); });
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* blur = static_cast<SettingsBackdrop*>(dialog.findChild<QWidget*>("settingsSidebarBlur"));
        auto* region = dialog.findChild<QWidget*>("settingsToolbar");
        QVERIFY(blur && region);
        const qreal scale = dialog.devicePixelRatioF() * .6;
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(blur->backdropPixelSize().width() - qRound(blur->width() * scale)) <= 1, 3000);
        QVERIFY(qAbs(blur->backdropPixelSize().height() - qRound(blur->height() * scale)) <= 1);
        const QSize pixels = blur->backdropPixelSize();
        QCOMPARE(dialog.property("settingsCaptureArea").toRect().size(), blur->size());
        AppSettings().setValue("performance/renderScale", .6);
        for (auto* label : dialog.findChild<QWidget*>("settingsSidebar")->findChildren<QLabel*>())
            QVERIFY(label->text() != QStringLiteral("设置"));
        QTimer animation;
        int phase = 0;
        connect(&animation, &QTimer::timeout, &background, [&] {
            background.color = QColor::fromHsv((++phase * 19) % 360, 230, 210);
            background.update();
        });
        animation.start(30);
        const QPoint start = dialog.pos(), local(100, region->height() / 2);
        const QPoint anchor = region->mapToGlobal(local);
        mouse(*region, QEvent::MouseButtonPress, local, anchor, Qt::LeftButton, Qt::LeftButton);
        QVERIFY(QWidget::mouseGrabber() == region);
        QSet<QRgb> colors;
        QElapsedTimer elapsed;
        elapsed.start();
        qint64 lastUpdate = 0, largestGap = 0;
        QRgb previous = 0;
        QPoint global = anchor;
        for (int i = 0; i < 70; ++i) {
            global = anchor + QPoint(qRound(std::sin(i * .19) * 110), qRound(std::cos(i * .23) * 35) - 35);
            mouse(*region, QEvent::MouseMove, region->mapFromGlobal(global), global, Qt::NoButton, Qt::LeftButton);
            QTest::qWait(16);
            const QImage frame = blur->grab().toImage();
            const QRgb pixel = frame.pixel(frame.width() / 2, frame.height() * 3 / 4);
            colors.insert(pixel);
            if (pixel != previous) {
                largestGap = qMax(largestGap, elapsed.elapsed() - lastUpdate);
                lastUpdate = elapsed.elapsed();
                previous = pixel;
            }
        }
        mouse(*region, QEvent::MouseButtonRelease, region->mapFromGlobal(global), global, Qt::LeftButton, Qt::NoButton);
        animation.stop();
        QVERIFY(dialog.pos() != start);
        QVERIFY(QWidget::mouseGrabber() != region);
        qInfo() << "Sidebar updates while dragging:" << colors.size() << "longest gap ms:" << largestGap;
        QVERIFY2(colors.size() >= 12, "Sidebar stopped updating while the mouse was held and moving");
        QVERIFY2(largestGap < 250, "Sidebar froze for more than 250 ms while dragging");
        QCOMPARE(blur->backdropPixelSize(), pixels);
        dialog.grab().save("artifacts/settings-live-drag.png");
    }

    void settingsVSyncKeepsFramesDuringContinuousMovement() {
        ColorWindow background;
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        SettingsDialog dialog(false);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.show(); dialog.raise();
        auto close = qScopeGuard([&] { dialog.reject(); });
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QTRY_VERIFY_WITH_TIMEOUT(dialog.property("settingsBackdropFrames").toULongLong() > 0, 4000);
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(dialog.property("settingsVSyncActive").toBool(), 2000);
#endif
        auto* region = dialog.findChild<QWidget*>("settingsToolbar");
        QVERIFY(region);
        const QPoint local(100, region->height() / 2), anchor = region->mapToGlobal(local);
        mouse(*region, QEvent::MouseButtonPress, local, anchor, Qt::LeftButton, Qt::LeftButton);
        QVERIFY(QWidget::mouseGrabber() == region);
        const quint64 before = dialog.property("settingsBackdropFrames").toULongLong();
        QElapsedTimer clock;
        clock.start();
        QTimer motion, animation;
        int moves = 0, phase = 0;
        QPoint global = anchor;
        // Input runs much faster than capture completion. The old geometry checks
        // rejected every in-flight frame here, unlike a 16 ms step-and-wait test.
        connect(&motion, &QTimer::timeout, &dialog, [&] {
            const qreal t = clock.elapsed();
            global = anchor + QPoint(qRound(std::sin(t * .012) * 110), qRound(std::cos(t * .009) * 35));
            mouse(*region, QEvent::MouseMove, region->mapFromGlobal(global), global, Qt::NoButton, Qt::LeftButton);
            ++moves;
        });
        connect(&animation, &QTimer::timeout, &background, [&] {
            background.color = QColor::fromHsv((++phase * 23) % 360, 230, 210);
            background.update();
        });
        motion.setTimerType(Qt::PreciseTimer);
        motion.start(1);
        animation.start(20);
        QTest::qWait(2000);
        const quint64 submitted = dialog.property("settingsBackdropFrames").toULongLong() - before;
        motion.stop(); animation.stop();
        mouse(*region, QEvent::MouseButtonRelease, region->mapFromGlobal(global), global, Qt::LeftButton, Qt::NoButton);
        qInfo() << "Continuous drag moves:" << moves << "presented backgrounds:" << submitted
                << "DWM synced:" << dialog.property("settingsVSyncActive").toBool();
        QVERIFY(moves > 100);
        QVERIFY2(submitted >= 10, "Continuous mouse movement starved background presentation");
        dialog.grab().save("artifacts/settings-vsync-continuous-drag.png");
        dialog.hide();
        const quint64 ticks = dialog.property("settingsVSyncTicks").toULongLong();
        QTest::qWait(80);
        QCOMPARE(dialog.property("settingsVSyncTicks").toULongLong(), ticks);
        dialog.show();
        QTRY_VERIFY_WITH_TIMEOUT(dialog.property("settingsVSyncTicks").toULongLong() > ticks, 2000);
    }

    void customWidgetValidationAndImportExport() {
        QTemporaryDir directory;
        auto definition = CustomWidgets::makeTemplate(2);
        QString error;
        const QString path = directory.filePath("progress.json");
        QVERIFY2(CustomWidgets::exportFile(path, definition, &error), qPrintable(error));
        CustomWidgets::Definition imported;
        QVERIFY2(CustomWidgets::importFile(path, imported, &error), qPrintable(error));
        QVERIFY(imported.id != definition.id);
        QCOMPARE(imported.blocks, definition.blocks);
        QCOMPARE(imported.name, definition.name);
        QVERIFY(!imported.allowNetwork);
        auto invalid = definition.toJson(); invalid.insert("variant", 8);
        QVERIFY(!CustomWidgets::fromJson(invalid, imported, &error));
        auto text = CustomWidgets::makeTemplate();
        text.blocks.first().insert("text", "<script>window.injected=true</script>");
        QVERIFY(CustomWidgets::document(text).contains("&lt;script&gt;"));
        invalid = definition.toJson(); invalid.insert("background", "url(evil)");
        QVERIFY(!CustomWidgets::fromJson(invalid, imported, &error));
        invalid = definition.toJson(); invalid.insert("blocks", QJsonArray{QJsonObject{{"type", "execute"}}});
        QVERIFY(!CustomWidgets::fromJson(invalid, imported, &error));
        QFile html(directory.filePath("sample.html")); QVERIFY(html.open(QIODevice::WriteOnly));
        html.write("<!doctype html><h1>Imported</h1><script>window.x=42;</script>"); html.close();
        QVERIFY(CustomWidgets::importFile(html.fileName(), imported, &error));
        QCOMPARE(imported.mode, QString("html")); QVERIFY(imported.html.contains("window.x=42"));
        QVERIFY(imported.css.isEmpty()); QVERIFY(imported.javascript.isEmpty());
        QFile oversized(directory.filePath("large.json")); QVERIFY(oversized.open(QIODevice::WriteOnly));
        oversized.write(QByteArray(CustomWidgets::MaxFileBytes + 1, 'x')); oversized.close();
        QVERIFY(!CustomWidgets::importFile(oversized.fileName(), imported, &error));
    }

    void customCatalogPreservesBrokenFiles() {
        auto definition = CustomWidgets::makeTemplate(); QString error;
        QVERIFY(CustomWidgets::save(definition, &error));
        definition.name = QStringLiteral("更新后的便签"); QVERIFY(CustomWidgets::save(definition, &error));
        QCOMPARE(CustomWidgets::load().size(), 1); QCOMPARE(CustomWidgets::load().first().name, definition.name);
        QFile broken(CustomWidgets::catalogPath()); QVERIFY(broken.open(QIODevice::WriteOnly)); broken.write("{broken"); broken.close();
        QVERIFY(!CustomWidgets::save(definition, &error)); QVERIFY(!error.isEmpty());
        QVERIFY(broken.open(QIODevice::ReadOnly)); QCOMPARE(broken.readAll(), QByteArray("{broken")); broken.close();
        QFile::remove(CustomWidgets::catalogPath());
        QFile::remove(QDir(QFileInfo(AppSettings::filePath()).absolutePath()).filePath("desktop-notifications.json"));
        ShellPreferences::instance()->reload();
    }

    void customWidgetDesktopUpdatesAndRestoresSnapshot() {
        auto cleanup = qScopeGuard([]() { DesktopWidget::shutdown(); });
        auto definition = CustomWidgets::makeTemplate(); QString error;
        QVERIFY(DesktopWidget::saveCustomDefinition(definition, &error));
        auto* widget = DesktopWidget::addCustomWidget(definition, QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        QVERIFY(widget); QCOMPARE(widget->cardKind(), DesktopWidget::CardKind::Custom);
        QCOMPARE(widget->cardVariant(), 1); QVERIFY(widget->m_customView);
        QCOMPARE(widget->m_customView->parentWidget(), widget);
        definition.name = QStringLiteral("同步的自定义组件"); definition.variant = 0;
        QVERIFY2(DesktopWidget::saveCustomDefinition(definition, &error), qPrintable(error));
        QCOMPARE(widget->m_custom.name, definition.name); QCOMPARE(widget->cardVariant(), 0);
        const QPoint savedPosition = widget->pos();
        QVERIFY(CustomWidgets::remove(definition.id, &error));
        DesktopWidget::shutdown();
        const auto restored = DesktopWidget::restoreWidgets(); QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first()->m_custom.name, definition.name);
        QCOMPARE(restored.first()->m_custom.blocks, definition.blocks);
        QCOMPARE(restored.first()->pos(), savedPosition); QVERIFY(restored.first()->m_customView);
        DesktopWidget::initializeDesktopServices();
        if (QSystemTrayIcon::isSystemTrayAvailable()) QVERIFY(DesktopWidget::m_trayIcon);
        QTRY_VERIFY_WITH_TIMEOUT(restored.first()->m_customView->hasLoaded() || !restored.first()->m_customView->errorText().isEmpty(), 20000);
        QVERIFY2(restored.first()->m_customView->hasLoaded(), qPrintable(restored.first()->m_customView->errorText()));
    }

    void emptyDesktopKeepsApplicationServicesAndRestoresWithoutDefaults() {
        auto cleanup = qScopeGuard([] { DesktopWidget::shutdown(); });
        DesktopWidget::initializeDesktopServices();
        auto* tray = DesktopWidget::m_trayIcon;
        AppSettings().setValue("appearance/scale", .7);
        auto* card = DesktopWidget::addWidget(DesktopWidget::CardKind::Clock,
            QGuiApplication::primaryScreen()->availableGeometry().center(), 2);
        QVERIFY(card);
        DesktopWidget::openLibrary();
        QPointer<WidgetLibraryDialog> gallery = DesktopWidget::m_library;
        QVERIFY(gallery);
        gallery->hide();
        QPointer<DesktopWidget> guardedCard(card);
        card->removeFromDesktop();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!guardedCard);
        QVERIFY(DesktopWidget::desktopInstances().isEmpty());
        QCOMPARE(DesktopWidget::m_trayIcon, tray);
        QVERIFY(gallery);
        if (tray) {
            QVERIFY(tray->isVisible());
            QVERIFY(!DesktopWidget::m_visibilityAction->isEnabled());
            QVERIFY(!DesktopWidget::m_rearrangeAction->isEnabled());
        }
        DesktopWidget::shutdown();
        bool valid = false;
        QVERIFY(DesktopWidget::restoreWidgets(&valid).isEmpty());
        QVERIFY(valid);
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), .7);
        DesktopWidget::initializeDesktopServices();
        DesktopWidget::openLibrary();
        QVERIFY(DesktopWidget::m_library);
        DesktopWidget::m_library->hide();
        bool settingsOpened = false;
        QTimer::singleShot(0, qApp, [&settingsOpened] {
            for (QWidget* widget : QApplication::topLevelWidgets())
                if (auto* settings = dynamic_cast<SettingsDialog*>(widget)) {
                    settingsOpened = true;
                    settings->reject();
                }
        });
        DesktopWidget::showSettingsDialog();
        QVERIFY(settingsOpened);
        card = DesktopWidget::addWidget(DesktopWidget::CardKind::Clock,
            QGuiApplication::primaryScreen()->availableGeometry().center(), 2);
        QVERIFY(card);
        QCOMPARE(card->m_widgetScale, .7);
        if (DesktopWidget::m_visibilityAction) QVERIFY(DesktopWidget::m_visibilityAction->isEnabled());
    }

    void integratedFinderQuickLookReadsSelectedMarkdownAndWorkbook() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile markdown(directory.filePath("a.md"));
        QVERIFY(markdown.open(QIODevice::WriteOnly));
        const QString body = QStringLiteral("# 实际内容\n<plain text>\n");
        QCOMPARE(markdown.write(body.toUtf8()), body.toUtf8().size());
        markdown.close();

        // Minimal OPC workbook with a named worksheet, inline text and a sparse numeric cell.
        const auto workbook = QByteArray::fromBase64(
            "UEsDBBQAAAAIAJaDfF2Fce2wywAAAK0BAAATAAAAW0NvbnRlbnRfVHlwZXNdLnhtbK2Ru07EQAxFfyWaFu14RbEFStIA"
            "LWzBD5iJk4wyL429S/h7nAANDUKi8uPe61O4fXkvxM0aQ+LOzCLlDoDdTBHZ5kJJlTHXiKJjnaCgW3AiuD0eT+ByEkpy"
            "kO2G6dsHGvESpHlcdc0+p85UCmya+0/jxuoMlhK8Q1Edrmn4QTl8Eawmdw/PvvCNGgz07fOVavUDNWes8oRRz8Ea4DXn"
            "xW6WP5HyOHpHQ3aXqBHLpRIOPBNJDHavNqJPv7An3f0z+y3XZe+/0bB/qf8AUEsDBBQAAAAIAJaDfF0xYsWfhgAAAOwA"
            "AAALAAAAX3JlbHMvLnJlbHONzz0OAiEQBeCrEA6ws7GwMEBlY2u8AOLwkwWGAJustxe71VhYTt7L9zLiilH3QLn5UBrb"
            "UsxNct97OQE04zHpNlHBPBJLNek+zuqgaLNoh3CY5yPUvcGV2Jvs8pD8TrRwdnsW/Mcma4PBM5k1Ye4/Jr4aQ9bVYZd8"
            "i/CemgbIQQn4eE69AFBLAwQUAAAACACWg3xdRoh1XpIAAADlAAAACwAAAHhsL2Jvb2sueG1sjY9BDoMwDAS/EvkBNe2h"
            "hwg4VZX6jBQMiSBxZAeV5xdBufdk7648K9cflunNPJk1zkkb8KVki6idp+j0wpnSlgws0ZVNyoiahVyvnqjEGW9Vdcfo"
            "QoKDYOUfBg9D6OjB3RIplQMiNLsSOKkPWaGt9wb9TZNcpAaeYS2LEJjdfPUNXMGIDdsySugB2xrPOzxfa79QSwMEFAAA"
            "AAgAloN8XcUB/MKHAAAA5AAAABYAAAB4bC9fcmVscy9ib29rLnhtbC5yZWxzjc8xCgIxEAXQq4QcYGexsJBsKhtb8QIh"
            "O5uE3WRCZkS9vQGbFSwsPx/e55srbk4SFY6psnrmrfCko0g9AbCPmB0PVLH0ZqGWnfTYAlTnVxcQDuN4hLY3tDV7U13m"
            "SYeWZq1ur4r/2LQsyeOZ/D1jkR8T8KC2ckSUjroWUD4TQ4c0WANfp+wbUEsDBBQAAAAIAJaDfF2QggDmngAAANgAAAAL"
            "AAAAeGwvZ3JpZC54bWxNj0sOwjAMRK8SZdFl3Q9iQdNICG7ACaIQ2gjno8RqOT5pQYiNZc/TzMhiDemZZ2OIvRz6PPKZ"
            "KJ4Asp6NU7kO0fhCHiE5ReVME+SYjLrvJofQNc0RnLKeS7FrV0VKihRWlkbeFlVvy7nljEZuPVpvbpSKbrMUJCukoeQh"
            "0waxmmgQQFLABkF/zZctZpH9oe56AcuHQKko868Tfs/IN1BLAQIUABQAAAAIAJaDfF2Fce2wywAAAK0BAAATAAAAAAAA"
            "AAAAAACAAQAAAABbQ29udGVudF9UeXBlc10ueG1sUEsBAhQAFAAAAAgAloN8XTFixZ+GAAAA7AAAAAsAAAAAAAAAAAAA"
            "AIAB/AAAAF9yZWxzLy5yZWxzUEsBAhQAFAAAAAgAloN8XUaIdV6SAAAA5QAAAAsAAAAAAAAAAAAAAIABqwEAAHhsL2Jv"
            "b2sueG1sUEsBAhQAFAAAAAgAloN8XcUB/MKHAAAA5AAAABYAAAAAAAAAAAAAAIABZgIAAHhsL19yZWxzL2Jvb2sueG1s"
            "LnJlbHNQSwECFAAUAAAACACWg3xdkIIA5p4AAADYAAAACwAAAAAAAAAAAAAAgAEhAwAAeGwvZ3JpZC54bWxQSwUGAAAA"
            "AAUABQAwAQAA6AMAAAAA");
        QFile spreadsheet(directory.filePath("b.xlsx"));
        QVERIFY(spreadsheet.open(QIODevice::WriteOnly));
        QCOMPARE(spreadsheet.write(workbook), workbook.size());
        spreadsheet.close();

        FinderHost host;
        auto *engine = host.findChild<QQmlApplicationEngine *>();
        QStringList warnings;
        connect(engine, &QQmlEngine::warnings, &host, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors) warnings.append(error.toString());
        });
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows()) {
            if (candidate->objectName() == "finderWindow")
                window = qobject_cast<QQuickWindow *>(candidate);
        }
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        auto *quickLook = window->findChild<QQuickWindow *>("quickLookWindow");
        QVERIFY(browser);
        QVERIFY(quickLook);
        auto *editor = quickLook->findChild<QQuickItem *>("documentPreviewText");
        QVERIFY(editor);
        QTRY_COMPARE(browser->property("count").toInt(), 2);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY2(window->property("canQuickLook").toBool(), qPrintable(warnings.join(QChar(10))));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY2(quickLook->isVisible(), qPrintable(warnings.join(QChar(10))));
        QTRY_COMPARE(editor->property("text").toString(), body);
        QCOMPARE(editor->property("readOnly").toBool(), true);
        QVERIFY(window->screen()->availableGeometry().contains(quickLook->geometry()));
        QTest::keyClick(quickLook, Qt::Key_Escape);
        QTRY_VERIFY(!quickLook->isVisible());

        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_End);
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("quickLook"))));
        QTRY_VERIFY(quickLook->isVisible());
        QTRY_VERIFY(editor->property("text").toString().contains("34.23"));
        const QString table = editor->property("text").toString();
        QVERIFY(table.contains("&lt;real cell&gt;"));
        QVERIFY(window->screen()->availableGeometry().contains(quickLook->geometry()));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QChar(10))));
    }

    void integratedFinderRecentResolvesFileLinksAndSearchesTargets() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("links"));
        const QString target = directory.filePath("真实目标.md");
        QFile markdown(target);
        QVERIFY(markdown.open(QIODevice::WriteOnly));
        markdown.write("recent target");
        markdown.close();
        const QString links = directory.filePath("links");
        QVERIFY(QFile::link(target, links + "/recent.lnk"));
        QVERIFY(QFile::link(target, links + "/duplicate.lnk"));

        FinderHost host;
        QVERIFY(host.open(links, false));
        auto *manager = host.findChild<WindowManager *>();
        auto *finder = manager->findChild<QQuickWindow *>("finderWindow");
        QVERIFY(finder);
        auto *model = finder->findChild<FileFilterModel *>();
        QVERIFY(model);
        model->setRecent(true);
        QTRY_VERIFY(!model->searching());
        QCOMPARE(model->count(), 1);
        QCOMPARE(model->get(0, "fileName").toString(), QStringLiteral("真实目标.md"));
        QCOMPARE(model->get(0, "fileUrl").toUrl().toLocalFile(), target);
        QVERIFY(model->get(0, "fileOpened").toDateTime().isValid());

        model->setSearchText(QStringLiteral("真实"));
        QTRY_VERIFY(!model->searching());
        QCOMPARE(model->count(), 1);
        model->setSearchText("recent.lnk");
        QTRY_VERIFY(!model->searching());
        QCOMPARE(model->count(), 0);
    }

    void integratedFinderStartupTakesOverAndRemembersRestoration() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString root = QStringLiteral("Software\\macdowsOS\\Test-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup = qScopeGuard([root] { RegDeleteTreeW(HKEY_CURRENT_USER, root.toStdWString().c_str()); });
        const QVariant previous = qApp->property("finderActivationReady");
        const auto resetReady = qScopeGuard([previous] { qApp->setProperty("finderActivationReady", previous); });
        const QString backup = directory.filePath("association.ini");
        QSettings original(QStringLiteral("HKEY_CURRENT_USER\\") + root + QStringLiteral("\\Directory\\shell"), QSettings::NativeFormat);
        original.setValue("Default", "macdowsOSFiles");
        original.sync();
        const QString oldCommand = QStringLiteral("old-desktop.exe --open \"%1/\"");
        QSettings handler(original.fileName() + QStringLiteral("\\macdowsOSFiles\\command"), QSettings::NativeFormat);
        handler.setValue("Default", oldCommand);
        handler.sync();
        QSettings drive(QStringLiteral("HKEY_CURRENT_USER\\") + root + QStringLiteral("\\Drive\\shell"), QSettings::NativeFormat);
        drive.setValue("Default", "anotherFileManager");
        drive.sync();
        {
            QSettings legacy(backup, QSettings::IniFormat);
            const auto previousVerb = QStringLiteral("originalFolderAction").toStdWString();
            legacy.setValue("Directory/exists", true);
            legacy.setValue("Directory/type", uint(REG_SZ));
            legacy.setValue("Directory/data", QByteArray(reinterpret_cast<const char *>(previousVerb.c_str()),
                (previousVerb.size() + 1) * sizeof(wchar_t)));
            legacy.setValue("command", oldCommand);
            legacy.setValue("active", true);
            legacy.sync();
        }
        qApp->setProperty("finderActivationReady", false);
        WindowsIntegration integration(root, backup);
        QVERIFY(!integration.applyStartupDefault());
        QVERIFY(!integration.canRestore());
        qApp->setProperty("finderActivationReady", true);
        QVERIFY(integration.applyStartupDefault());
        QVERIFY(integration.enabled());
        QVERIFY(!integration.canRestore());
        QVERIFY(integration.setEnabled(false));
        QSettings restored(original.fileName(), QSettings::NativeFormat);
        QCOMPARE(restored.value("Default").toString(), QStringLiteral("originalFolderAction"));
        QCOMPARE(drive.value("Default").toString(), QStringLiteral("anotherFileManager"));
        HKEY oldHandler = nullptr;
        const auto legacyKey = (root + QStringLiteral("\\Directory\\shell\\macdowsOSFiles")).toStdWString();
        const auto legacyStatus = RegOpenKeyExW(HKEY_CURRENT_USER, legacyKey.c_str(), 0, KEY_READ, &oldHandler);
        if (oldHandler) RegCloseKey(oldHandler);
        QCOMPARE(legacyStatus, LSTATUS(ERROR_FILE_NOT_FOUND));

        WindowsIntegration restarted(root, backup);
        QVERIFY(restarted.applyStartupDefault());
        QVERIFY(!restarted.enabled());
        QVERIFY(restarted.setEnabled(true));
        QVERIFY(restarted.enabled());
        QVERIFY(restarted.setEnabled(false));
    }

    void integratedFinderRoutesRegisteredExplorerFolder_data() {
        QTest::addColumn<int>("entry");
        QTest::newRow("explorer") << 0;
        QTest::newRow("default-verb") << 1;
        QTest::newRow("reveal-file") << 2;
        QTest::newRow("deferred-close") << 3;
        QTest::newRow("stale-tab-snapshot") << 4;
        QTest::newRow("explorer-select") << 5;
        QTest::newRow("preexisting-window") << 6;
        QTest::newRow("reveal-files") << 7;
    }

    void integratedFinderRoutesRegisteredExplorerFolder() {
        QFETCH(int, entry);
        const bool explorerSelect = entry == 5;
        const bool preexisting = entry == 6;
        const bool selectsFiles = entry == 7;
        const bool selectsFile = entry == 2 || explorerSelect || selectsFiles;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir rootDirectory(QDir(directory.path()).canonicalPath());
        QVERIFY(rootDirectory.mkdir("Explorer routing fixture"));
        const QString folder = rootDirectory.filePath("Explorer routing fixture");
        const QString filePath = QDir(folder).filePath(QStringLiteral("reveal this file.txt"));
        QStringList expectedFiles;
        if (selectsFile)
            expectedFiles.append(filePath);
        if (selectsFiles)
            expectedFiles.append(QDir(folder).filePath(QStringLiteral("second selected file.txt")));
        for (const auto &path : expectedFiles) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("reveal fixture"), qint64(14));
        }
        const QString root = QStringLiteral("Software\\macdowsOS\\Test-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup = qScopeGuard([root] { RegDeleteTreeW(HKEY_CURRENT_USER, root.toStdWString().c_str()); });
        const QVariant previous = qApp->property("finderActivationReady");
        const auto resetReady = qScopeGuard([previous] { qApp->setProperty("finderActivationReady", previous); });
        qApp->setProperty("finderActivationReady", true);
        WindowsIntegration integration(root, directory.filePath("routing.ini"));
        QVERIFY(integration.applyStartupDefault());
        QStringList selection;
        HMONITOR sourceMonitor = nullptr;
        quintptr sourceWindow = 0;
        int preparedCount = 0;
        int openCount = 0;
        const bool deferClose = entry == 3;
        const bool staleTabs = entry == 4;
        bool stalePrepared = false;
        bool staleAccepted = false;
        const auto restoreFixture = qScopeGuard([&] {
            if (deferClose && sourceWindow && IsWindow(reinterpret_cast<HWND>(sourceWindow)))
                EnableWindow(reinterpret_cast<HWND>(sourceWindow), TRUE);
        });
        FinderHost host;
        const auto prepareWindow = [&](const ExplorerWindowState &state) -> ExplorerWindowActivation {
            if (state.tabs.size() != 1
                || QDir(state.tabs.first().path).canonicalPath().compare(folder, Qt::CaseInsensitive) != 0)
                return {};
            if (staleTabs && !stalePrepared) {
                stalePrepared = true;
                auto stale = state;
                stale.nativeTabs.insert(0);
                staleAccepted = bool(host.prepareExplorerWindow(stale));
                return {};
            }
            const auto frame = reinterpret_cast<HWND>(state.sourceWindow);
            sourceMonitor = MonitorFromWindow(frame, MONITOR_DEFAULTTONULL);
            auto activate = host.prepareExplorerWindow(state);
            if (!activate)
                return {};
            selection = state.tabs.first().selection;
            sourceWindow = state.sourceWindow;
            ++preparedCount;
            if (deferClose && preparedCount == 1)
                EnableWindow(frame, FALSE);
            return [&, activate = std::move(activate)] {
                activate();
                ++openCount;
            };
        };
        if (!preexisting)
            integration.startExplorerRouting(prepareWindow);

        if (entry == 0 || deferClose || staleTabs || explorerSelect || preexisting) {
            wchar_t windows[MAX_PATH]{};
            QVERIFY(GetWindowsDirectoryW(windows, MAX_PATH) > 0);
            const QString explorer = QDir(QString::fromWCharArray(windows)).filePath("explorer.exe");
            if (explorerSelect) {
                QProcess reveal;
                reveal.setProgram(explorer);
                reveal.setNativeArguments(QStringLiteral(R"(/select,"%1")").arg(QDir::toNativeSeparators(filePath)));
                QVERIFY(reveal.startDetached());
            } else {
                QVERIFY(QProcess::startDetached(explorer, {QDir::toNativeSeparators(folder)}));
            }
        } else if (entry == 1) {
            const auto shellPath = QDir::toNativeSeparators(folder).toStdWString();
            SHELLEXECUTEINFOW openFolder{sizeof(SHELLEXECUTEINFOW)};
            openFolder.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            openFolder.lpFile = shellPath.c_str();
            openFolder.nShow = SW_SHOWNORMAL;
            QVERIFY(ShellExecuteExW(&openFolder));
        } else {
            const auto nativeFolder = QDir::toNativeSeparators(folder).toStdWString();
            std::atomic<HRESULT> result{E_PENDING};
            const std::unique_ptr<QThread> reveal(QThread::create([&] {
                const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (FAILED(apartment)) {
                    result.store(apartment);
                    return;
                }
                const auto releaseApartment = qScopeGuard([] { CoUninitialize(); });
                PIDLIST_ABSOLUTE parent = nullptr;
                const HRESULT parsedParent = SHParseDisplayName(nativeFolder.c_str(), nullptr, &parent, 0, nullptr);
                const auto freeParent = qScopeGuard([parent] { CoTaskMemFree(parent); });
                if (FAILED(parsedParent)) {
                    result.store(parsedParent);
                    return;
                }
                QList<PIDLIST_ABSOLUTE> items;
                QList<PCUITEMID_CHILD> children;
                const auto freeItems = qScopeGuard([&items] {
                    for (auto item : items)
                        CoTaskMemFree(item);
                });
                for (const auto &path : expectedFiles) {
                    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
                    PIDLIST_ABSOLUTE item = nullptr;
                    const HRESULT parsed = SHParseDisplayName(nativePath.c_str(), nullptr, &item, 0, nullptr);
                    items.append(item);
                    if (FAILED(parsed)) {
                        result.store(parsed);
                        return;
                    }
                    children.append(ILFindLastID(item));
                }
                result.store(SHOpenFolderAndSelectItems(parent, UINT(children.size()), children.data(), 0));
            }));
            reveal->start();
            QTRY_VERIFY_WITH_TIMEOUT(reveal->isFinished(), 24000);
            QCOMPARE(result.load(), S_OK);
        }

        if (preexisting) {
            const QString expected = QFileInfo(folder).fileName();
            const auto existingFixture = [&] {
                struct Query { QString title; HWND window = nullptr; } query{expected};
                EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
                    auto &query = *reinterpret_cast<Query *>(data);
                    wchar_t title[256]{};
                    wchar_t kind[64]{};
                    if (!IsWindowVisible(hwnd) || !GetClassNameW(hwnd, kind, int(std::size(kind)))
                        || wcscmp(kind, L"CabinetWClass") != 0 || !GetWindowTextW(hwnd, title, int(std::size(title))))
                        return TRUE;
                    if (!QString::fromWCharArray(title).contains(query.title, Qt::CaseInsensitive))
                        return TRUE;
                    query.window = hwnd;
                    return FALSE;
                }, reinterpret_cast<LPARAM>(&query));
                return query.window;
            };
            HWND beforeRouting = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((beforeRouting = existingFixture()) != nullptr, 15000);
            integration.startExplorerRouting(prepareWindow);
            QTRY_COMPARE_WITH_TIMEOUT(sourceWindow, quintptr(beforeRouting), 15000);
        }

        QTRY_COMPARE_WITH_TIMEOUT(preparedCount, 1, 15000);
        const auto frame = reinterpret_cast<HWND>(sourceWindow);
        if (deferClose) {
            QVERIFY(IsWindowVisible(frame));
            QVERIFY(!IsWindowEnabled(frame));
            QTest::qWait(500);
            QCOMPARE(openCount, 0);
            const auto windows = QGuiApplication::allWindows();
            QVERIFY(std::none_of(windows.cbegin(), windows.cend(), [](const QWindow *window) {
                return window->objectName() == "finderWindow" && window->isVisible();
            }));
            EnableWindow(frame, TRUE);
        }
        QTRY_COMPARE_WITH_TIMEOUT(openCount, 1, 15000);
        QTRY_VERIFY(!IsWindowVisible(frame));
        QCOMPARE(preparedCount, 1);
        QCOMPARE(openCount, 1);
        if (staleTabs) {
            QVERIFY(stalePrepared);
            QVERIFY(!staleAccepted);
        }
        QVERIFY(sourceMonitor);
        const auto windows = QGuiApplication::allWindows();
        const auto finder = std::find_if(windows.cbegin(), windows.cend(), [](const QWindow *window) {
            return window->objectName() == "finderWindow" && window->isVisible();
        });
        QVERIFY(finder != windows.cend());
        const auto *screen = (*finder)->screen();
        QVERIFY(screen);
        QCOMPARE(MonitorFromWindow(reinterpret_cast<HWND>((*finder)->winId()), MONITOR_DEFAULTTONULL), sourceMonitor);
        QCOMPARE((*finder)->property("workArea").toRect(), screen->availableGeometry());
        QVERIFY(screen->availableGeometry().contains((*finder)->geometry()));
        if (!selectsFile)
            return;

        QSet<QString> expectedSelection;
        for (const auto &path : expectedFiles)
            expectedSelection.insert(QFileInfo(path).canonicalFilePath().toCaseFolded());
        const auto canonicalSelection = [](const QStringList &urls) {
            QSet<QString> paths;
            for (const auto &url : urls)
                paths.insert(QFileInfo(QUrl(url).toLocalFile()).canonicalFilePath().toCaseFolded());
            return paths;
        };
        QCOMPARE(canonicalSelection(selection), expectedSelection);
        QTRY_VERIFY(([&] {
            for (auto *window : QGuiApplication::allWindows()) {
                if (window->objectName() != "finderWindow") continue;
                const QVariant files = window->property("files");
                auto *browser = files.canConvert<QObject *>() ? files.value<QObject *>() : files.value<QJSValue>().toQObject();
                if (!browser) continue;
                QVariant selected;
                if (!QMetaObject::invokeMethod(browser, "selectedPaths", Q_RETURN_ARG(QVariant, selected)))
                    continue;
                if (selected.metaType() == QMetaType::fromType<QJSValue>())
                    selected = selected.value<QJSValue>().toVariant();
                QStringList urls;
                for (const auto &url : selected.toList())
                    urls.append(url.toString());
                if (canonicalSelection(urls) == expectedSelection)
                    return true;
            }
            return false;
        })());
    }

    void integratedFinderRoutesPinnedExplorerShortcut() {
        const auto shortcut = qEnvironmentVariable("WIDGET_REGRESSION_EXPLORER_SHORTCUT");
        if (shortcut.isEmpty())
            QSKIP("Set WIDGET_REGRESSION_EXPLORER_SHORTCUT to the pinned File Explorer shortcut.");
        const auto nativeShortcut = QDir::toNativeSeparators(shortcut).toStdWString();
        const DWORD attributes = GetFileAttributesW(nativeShortcut.c_str());
        QVERIFY(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY));
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto root = QStringLiteral("Software\\macdowsOS\\Test-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto previous = qApp->property("finderActivationReady");
        const auto resetReady = qScopeGuard([previous] { qApp->setProperty("finderActivationReady", previous); });
        qApp->setProperty("finderActivationReady", true);

        QSet<HWND> existing;
        EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
            reinterpret_cast<QSet<HWND> *>(data)->insert(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&existing));

        FinderHost host;
        WindowsIntegration integration(root, directory.filePath("routing.ini"));
        QVERIFY(integration.applyStartupDefault());
        ExplorerWindowState routed;
        integration.startExplorerRouting([&](const ExplorerWindowState &state) -> ExplorerWindowActivation {
            if (existing.contains(reinterpret_cast<HWND>(state.sourceWindow)) || state.tabs.size() != 1)
                return {};
            auto activate = host.prepareExplorerWindow(state);
            if (!activate)
                return {};
            return [&, state, activate = std::move(activate)] {
                activate();
                routed = state;
            };
        });

        SHELLEXECUTEINFOW launch{sizeof(SHELLEXECUTEINFOW)};
        launch.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        launch.lpFile = nativeShortcut.c_str();
        launch.nShow = SW_SHOWNORMAL;
        QVERIFY(ShellExecuteExW(&launch));
        QTRY_VERIFY_WITH_TIMEOUT(routed.sourceWindow != 0, 15000);
        QTRY_VERIFY(!IsWindowVisible(reinterpret_cast<HWND>(routed.sourceWindow)));
        const auto windows = QGuiApplication::allWindows();
        QVERIFY(std::any_of(windows.cbegin(), windows.cend(),
            [](const QWindow *window) { return window->isVisible() && window->objectName() == "finderWindow"; }));
    }

    void integratedFinderRoutesComputerAndTransfersExplorerTabs() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("Explorer tab fixture"));
        const auto folderPath = directory.filePath("Explorer tab fixture");
        const auto filePath = directory.filePath("Explorer tab fixture/keep selected.txt");
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("selected file fixture");
        file.close();
        const auto root = QStringLiteral("Software\\macdowsOS\\Test-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup = qScopeGuard([root] { RegDeleteTreeW(HKEY_CURRENT_USER, root.toStdWString().c_str()); });
        const QVariant previous = qApp->property("finderActivationReady");
        const auto resetReady = qScopeGuard([previous] { qApp->setProperty("finderActivationReady", previous); });
        qApp->setProperty("finderActivationReady", true);
        WindowsIntegration integration(root, directory.filePath("routing.ini"));
        QVERIFY(integration.applyStartupDefault());

        auto visibleExplorer = [](HWND window) {
            wchar_t name[64]{};
            return window && IsWindowVisible(window) && GetClassNameW(window, name, int(std::size(name)))
                && wcscmp(name, L"CabinetWClass") == 0;
        };
        QSet<HWND> originalWindows;
        EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
            reinterpret_cast<QSet<HWND> *>(data)->insert(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&originalWindows));
        auto press = [](WORD modifier, WORD key) {
            INPUT keys[4]{};
            const WORD codes[]{modifier, key, key, modifier};
            for (int i = 0; i < int(std::size(keys)); ++i) {
                keys[i].type = INPUT_KEYBOARD;
                keys[i].ki.wVk = codes[i];
                if (i >= 2) keys[i].ki.dwFlags = KEYEVENTF_KEYUP;
            }
            return SendInput(UINT(std::size(keys)), keys, sizeof(INPUT)) == std::size(keys);
        };

        wchar_t windowsDirectory[MAX_PATH]{};
        QVERIFY(GetWindowsDirectoryW(windowsDirectory, MAX_PATH) > 0);
        const auto explorer = QDir(QString::fromWCharArray(windowsDirectory)).filePath("explorer.exe");
        FinderHost host;
        ExplorerWindowState routed;
        integration.startExplorerRouting([&](const ExplorerWindowState &state) -> ExplorerWindowActivation {
            if (originalWindows.contains(reinterpret_cast<HWND>(state.sourceWindow)) || state.tabs.size() != 1)
                return {};
            auto activate = host.prepareExplorerWindow(state);
            if (!activate)
                return {};
            return [&, state, activate = std::move(activate)] {
                activate();
                routed = state;
            };
        });
        QVERIFY(press(VK_LWIN, 'E'));
        QTRY_COMPARE_WITH_TIMEOUT(routed.tabs.size(), 1, 12000);
        QTRY_VERIFY(!IsWindowVisible(reinterpret_cast<HWND>(routed.sourceWindow)));
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() == "finderWindow") window->close();
        }
        routed = {};
        integration.startExplorerRouting([&](const ExplorerWindowState &state) -> ExplorerWindowActivation {
            if (originalWindows.contains(reinterpret_cast<HWND>(state.sourceWindow)) || state.tabs.size() != 1
                || state.tabs.first().path != FileLocations::computerUrl())
                return {};
            auto activate = host.prepareExplorerWindow(state);
            if (!activate)
                return {};
            return [&, state, activate = std::move(activate)] {
                activate();
                routed = state;
            };
        });
        QVERIFY(QProcess::startDetached(explorer, {QStringLiteral("/n,shell:MyComputerFolder")}));
        QTRY_COMPARE_WITH_TIMEOUT(routed.tabs.size(), 1, 12000);
        QTRY_VERIFY(!IsWindowVisible(reinterpret_cast<HWND>(routed.sourceWindow)));
        QQuickWindow *computerWindow = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() == "finderWindow") {
                computerWindow = qobject_cast<QQuickWindow *>(window);
                break;
            }
        }
        QVERIFY(computerWindow);
        const auto computerTab = computerWindow->property("tabs").value<QJSValue>().property(0).toQObject();
        QVERIFY(computerTab);
        QCOMPARE(computerTab->property("currentPath").toString(), FileLocations::computerUrl());
        const auto driveView = computerTab->property("browser").value<QObject *>();
        QVERIFY(driveView);
        QTRY_VERIFY(driveView->property("count").toInt() > 0);
        integration.startExplorerRouting({});
        QVERIFY(computerWindow->close());

        QProcess folderExplorer;
        folderExplorer.setProgram(explorer);
        folderExplorer.setNativeArguments(QStringLiteral("/n,\"%1\"").arg(QDir::toNativeSeparators(folderPath)));
        QVERIFY(folderExplorer.startDetached());
        HWND frame = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            frame = GetForegroundWindow();
            if (!visibleExplorer(frame) || originalWindows.contains(frame)) return false;
            wchar_t title[256]{};
            GetWindowTextW(frame, title, int(std::size(title)));
            return QString::fromWCharArray(title).contains(QFileInfo(folderPath).fileName(), Qt::CaseInsensitive);
        })(), 12000);
        const auto closeFrame = qScopeGuard([frame] { if (IsWindow(frame)) PostMessageW(frame, WM_SYSCOMMAND, SC_CLOSE, 0); });
        const auto focusFrame = [frame] {
            if (GetForegroundWindow() != frame) SetForegroundWindow(frame);
            return GetForegroundWindow() == frame;
        };
        QTest::qWait(800);
        QTRY_VERIFY(focusFrame());
        QVERIFY(press(VK_CONTROL, 'A'));
        QTest::qWait(300);
        QTRY_VERIFY(focusFrame());
        QVERIFY(press(VK_CONTROL, 'T'));
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            int tabs = 0;
            EnumChildWindows(frame, [](HWND child, LPARAM parameter) -> BOOL {
                wchar_t name[64]{};
                if (GetClassNameW(child, name, int(std::size(name))) && wcscmp(name, L"ShellTabWindowClass") == 0)
                    ++*reinterpret_cast<int *>(parameter);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&tabs));
            return tabs == 2;
        })(), 12000);
        integration.startExplorerRouting([&](const ExplorerWindowState &state) -> ExplorerWindowActivation {
            if (state.sourceWindow != quintptr(frame) || state.tabs.size() != 2
                || QDir::cleanPath(state.tabs.first().path) != QDir::cleanPath(folderPath))
                return {};
            auto activate = host.prepareExplorerWindow(state);
            if (!activate)
                return {};
            return [&, state, activate = std::move(activate)] {
                activate();
                routed = state;
            };
        });
        QTRY_COMPARE_WITH_TIMEOUT(routed.tabs.size(), 2, 12000);
        QTRY_VERIFY(!IsWindowVisible(frame));
        QCOMPARE(QDir::cleanPath(routed.tabs.first().path), QDir::cleanPath(folderPath));
        QCOMPARE(routed.tabs.first().selection, QStringList{QUrl::fromLocalFile(filePath).toString()});
        QCOMPARE(routed.activeTab, qsizetype(1));

        QQuickWindow *finder = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() != "finderWindow") continue;
            const auto tabs = window->property("tabs").value<QJSValue>();
            if (tabs.property("length").toInt() == 2) {
                finder = qobject_cast<QQuickWindow *>(window);
                break;
            }
        }
        QVERIFY(finder);
        const auto tabs = finder->property("tabs").value<QJSValue>();
        QCOMPARE(finder->property("activeTab").value<QObject *>(), tabs.property(1).toQObject());
    }

    void integratedFinderRestoresExplorerTabSelection() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("Explorer tab fixture"));
        const QString folderPath = directory.filePath("Explorer tab fixture");
        const QString filePath = directory.filePath("Explorer tab fixture/keep selected.txt");
        const QString delayedPath = directory.filePath("Explorer tab fixture/also selected.txt");
        QFile fixture(filePath);
        QVERIFY(fixture.open(QIODevice::WriteOnly));
        QCOMPARE(fixture.write("fixture"), qint64(7));
        fixture.close();

        FinderHost host;
        ExplorerWindowState state;
        state.tabs = {{folderPath, {QUrl::fromLocalFile(filePath).toString(),
                                    QUrl::fromLocalFile(delayedPath).toString()}},
                      {FileLocations::computerUrl(), {}}};
        state.activeTab = 1;
        auto activate = host.prepareExplorerWindow(state);
        QVERIFY(activate);
        activate();

        QQuickWindow *finder = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() == "finderWindow" && window->isVisible()) {
                finder = qobject_cast<QQuickWindow *>(window);
                if (finder) break;
            }
        }
        QVERIFY(finder);
        const auto firstTab = finder->property("tabs").value<QJSValue>().property(0).toQObject();
        QVERIFY(firstTab);
        const auto browser = firstTab->property("browser").value<QObject *>();
        QVERIFY(browser);
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        QTRY_COMPARE(QUrl(browser->property("selectedPath").toString()).toLocalFile().toCaseFolded(), filePath.toCaseFolded());

        QFile delayed(delayedPath);
        QVERIFY(delayed.open(QIODevice::WriteOnly));
        QCOMPARE(delayed.write("late item"), qint64(9));
        delayed.close();
        QTRY_COMPARE(browser->property("count").toInt(), 2);
        QTRY_COMPARE(browser->property("selectedCount").toInt(), 2);

        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(browser, "selectedPaths", Q_RETURN_ARG(QVariant, result)));
        QStringList selected;
        for (const QVariant &value : result.value<QJSValue>().toVariant().toList())
            selected.append(QUrl(value.toString()).toLocalFile().toCaseFolded());
        selected.sort();
        QStringList expected{filePath.toCaseFolded(), delayedPath.toCaseFolded()};
        expected.sort();
        QCOMPARE(selected, expected);
    }

    void integratedFinderSharesSelectionAcrossItemViewsAndKeyboard() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        for (int i = 0; i < 5; ++i) {
            QFile file(directory.filePath(QStringLiteral("item-%1.txt").arg(i)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("fixture"), qint64(7));
        }
        FinderHost host;
        QStringList warnings;
        auto* engine = host.findChild<QQmlApplicationEngine*>();
        QVERIFY(engine);
        connect(engine, &QQmlEngine::warnings, &host, [&](const QList<QQmlError>& errors) {
            for (const auto& error : errors) warnings.append(error.toString());
        });
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder") {
                window = qobject_cast<QQuickWindow*>(candidate);
                if (window) break;
            }
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* browser = window->findChild<QQuickItem*>("fileBrowser");
        QVERIFY(browser);
        QTRY_COMPARE(browser->property("count").toInt(), 5);
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QCOMPARE(browser->property("selectedCount").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Down, Qt::ShiftModifier);
        QTest::keyClick(window, Qt::Key_Down, Qt::ShiftModifier);
        QCOMPARE(browser->property("selectedCount").toInt(), 3);
        auto* gridButton = window->findChild<QQuickItem*>("gridButton");
        QVERIFY(gridButton);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            gridButton->mapToScene(QPointF(gridButton->width() / 2, gridButton->height() / 2)).toPoint());
        QVERIFY(browser->property("iconView").toBool());
        QCOMPARE(browser->property("selectedCount").toInt(), 3);
        QVERIFY(browser->setProperty("viewMode", 3));
        QCOMPARE(browser->property("selectedCount").toInt(), 3);
        auto* strip = browser->findChild<QQuickItem*>("galleryStrip");
        QVERIFY(strip);
        QTRY_VERIFY(strip->isVisible());
        QTRY_COMPARE(strip->property("count").toInt(), 5);

        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(browser->property("selectedCount").toInt(), 5);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(browser->property("selectedCount").toInt(), 0);
        QCOMPARE(browser->property("selectedPath").toString(), QString());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QChar(10))));
    }

    void integratedFinderTabsRetainIndependentModelsAndRecycleClosedState() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        for (int index = 0; index < 31; ++index) {
            QFile file(directory.filePath(index < 30 ? QStringLiteral("top-%1.txt").arg(index) : QStringLiteral("other.txt")));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("fixture");
        }
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto object = [](const QVariant& value) -> QObject* {
            if (value.canConvert<QObject*>()) return value.value<QObject*>();
            return value.value<QJSValue>().toQObject();
        };
        auto* first = object(window->property("activeTab"));
        QVERIFY(first);
        auto* firstBrowser = qobject_cast<QQuickItem*>(object(first->property("browser")));
        QVERIFY(firstBrowser);
        QVERIFY(first->setProperty("searchText", "top"));
        QTRY_COMPARE(firstBrowser->property("count").toInt(), 30);
        QVERIFY(firstBrowser->setProperty("viewMode", 0));
        firstBrowser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QCOMPARE(firstBrowser->property("selectedCount").toInt(), 1);
        const auto selected = firstBrowser->property("selectedPath").toString();
        auto* firstGrid = firstBrowser->findChild<QQuickItem*>("fileGrid");
        QVERIFY(firstGrid);
        QTRY_VERIFY(firstGrid->property("contentHeight").toReal() > firstGrid->height());
        QVERIFY(firstGrid->setProperty("contentY", 80.0));
        const auto scrollY = firstGrid->property("contentY").toReal();
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        auto* tabStrip = window->findChild<QQuickItem*>("finderTabStrip");
        QVERIFY(tabStrip);
        QTRY_COMPARE(tabStrip->property("count").toInt(), 2);
        auto* second = object(window->property("activeTab"));
        QVERIFY(second && second != first);
        QVERIFY(object(second->property("folderModel")) != object(first->property("folderModel")));
        QCOMPARE(second->property("searchText").toString(), QString());
        auto* secondBrowser = object(second->property("browser"));
        QVERIFY(secondBrowser);
        QTRY_COMPARE(secondBrowser->property("count").toInt(), 31);
        QCOMPARE(secondBrowser->property("viewMode").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(object(window->property("activeTab")), first);
        QCOMPARE(first->property("searchText").toString(), QString("top"));
        QCOMPARE(firstBrowser->property("viewMode").toInt(), 0);
        QCOMPARE(firstBrowser->property("selectedPath").toString(), selected);
        QCOMPARE(firstGrid->property("contentY").toReal(), scrollY);
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QTRY_COMPARE(tabStrip->property("count").toInt(), 1);
        QCOMPARE(object(window->property("activeTab")), second);
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        QTRY_COMPARE(tabStrip->property("count").toInt(), 2);
        auto* reopened = object(window->property("activeTab"));
        QVERIFY(reopened);
        QCOMPARE(reopened->property("searchText").toString(), QString());
        auto* reopenedBrowser = object(reopened->property("browser"));
        QVERIFY(reopenedBrowser);
        QTRY_COMPARE(reopenedBrowser->property("count").toInt(), 31);
        QCOMPARE(reopenedBrowser->property("selectedCount").toInt(), 0);
        QCOMPARE(reopenedBrowser->property("viewMode").toInt(), 1);
    }

    void integratedFinderDetachesAndMergesTabsWithNavigationState() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("child"));
        FinderHost host;
        auto *manager = host.findChild<WindowManager *>();
        QVERIFY(manager);
        QVERIFY(host.open(directory.path(), false));
        const auto finderWindow = [](QWindow *except) -> QQuickWindow * {
            for (auto *window : QGuiApplication::allWindows())
                if (window != except && window->isVisible() && window->objectName() == "finderWindow")
                    return qobject_cast<QQuickWindow *>(window);
            return nullptr;
        };
        auto *original = finderWindow(nullptr);
        QVERIFY(original);
        const auto tabs = [](QQuickWindow *window) {
            return window->property("tabs").value<QJSValue>();
        };
        const auto state = [](QObject *tab) {
            QVariant value;
            QMetaObject::invokeMethod(tab, "transferState", Q_RETURN_ARG(QVariant, value));
            return value.metaType() == QMetaType::fromType<QJSValue>()
                ? value.value<QJSValue>().toVariant().toMap() : value.toMap();
        };
        const QVariant base = QUrl::fromLocalFile(directory.path()).toString();
        const QVariant child = QUrl::fromLocalFile(directory.filePath("child")).toString();
        QVERIFY(QMetaObject::invokeMethod(original, "addTab", Q_ARG(QVariant, base)));
        QCOMPARE(tabs(original).property("length").toInt(), 2);
        auto *moving = tabs(original).property(1).toQObject();
        QVERIFY(moving);
        const QVariant push = true;
        QVERIFY(QMetaObject::invokeMethod(moving, "navigateTo", Q_ARG(QVariant, child), Q_ARG(QVariant, push)));
        QVERIFY(QMetaObject::invokeMethod(moving, "goBack"));
        QVERIFY(moving->setProperty("searchText", "needle"));
        QVERIFY(moving->setProperty("searchExpanded", true));
        auto *browser = moving->property("browser").value<QObject *>();
        QVERIFY(browser && browser->setProperty("viewMode", 3));
        const auto expected = state(moving);
        QCOMPARE(expected.value("historyIndex").toInt(), 0);
        QCOMPARE(expected.value("history").toList().size(), 2);
        QCOMPARE(expected.value("viewMode").toInt(), 3);
        QVERIFY(QMetaObject::invokeMethod(original, "performFinderCommand",
                                          Q_ARG(QVariant, QVariant(QStringLiteral("detachTab")))));
        QPointer<QQuickWindow> detached = finderWindow(original);
        QVERIFY(detached);
        QCOMPARE(tabs(original).property("length").toInt(), 1);
        QCOMPARE(tabs(detached).property("length").toInt(), 1);
        QCOMPARE(state(tabs(detached).property(0).toQObject()), expected);
        QVERIFY(manager->canMergeFinderWindows(original));
        QVERIFY(QMetaObject::invokeMethod(original, "performFinderCommand",
                                          Q_ARG(QVariant, QVariant(QStringLiteral("mergeWindows")))));
        QTRY_VERIFY(detached.isNull());
        QVERIFY(!manager->canMergeFinderWindows(original));
        QCOMPARE(tabs(original).property("length").toInt(), 2);
        auto *merged = tabs(original).property(1).toQObject();
        QCOMPARE(state(merged), expected);
        QVERIFY(QMetaObject::invokeMethod(merged, "goForward"));
        QCOMPARE(merged->property("currentPath").toString(), child.toString());
    }

    void integratedFinderColumnsNavigateRealFoldersAndKeepParentSelection() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("child"));
        QFile file(directory.filePath("child/note.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("fixture");
        file.close();
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* browser = window->findChild<QQuickItem*>("fileBrowser");
        QVERIFY(browser);
        QVERIFY(browser->setProperty("viewMode", 2));
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY(browser->property("selectedIsDir").toBool());
        const auto childPath = QUrl::fromLocalFile(directory.filePath("child")).toString();
        QCOMPARE(QUrl(browser->property("selectedPath").toString()).toLocalFile().toLower(), QUrl(childPath).toLocalFile().toLower());
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(browser->property("selectedCount").toInt(), 0);
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Home);
        QCOMPARE(browser->property("selectedName").toString(), QString("note.txt"));
        QVERIFY(!browser->property("selectedIsDir").toBool());
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(QUrl(browser->property("selectedPath").toString()).toLocalFile().toLower(), QUrl(childPath).toLocalFile().toLower());
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(browser->property("selectedName").toString(), QString("note.txt"));
    }

    void integratedFinderFavoritesPersistOrderAndExplicitEmptyState() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("first"));
        QVERIFY(QDir(directory.path()).mkdir("second"));
        const auto first = QUrl::fromLocalFile(directory.filePath("first")).toString();
        const auto second = QUrl::fromLocalFile(directory.filePath("second")).toString();
        AppSettings settings;
        settings.setValue("finder/sidebarFavorites", QVariantList{});
        QVERIFY(settings.sync());
        FileLocations locations;
        QCOMPARE(locations.favoriteCount(), 0);
        QSignalSpy changed(&locations, &FileLocations::favoritesChanged);
        QVERIFY(locations.addFavorite(first));
        QVERIFY(locations.addFavorite(second));
        QVERIFY(locations.addFavorite(first.toUpper()));
        QCOMPARE(locations.favoriteCount(), 2);
        QCOMPARE(locations.favoriteIndex(first), 0);
        QVERIFY(locations.moveFavorite(second, 0));
        QCOMPARE(locations.favoriteIndex(second), 0);
        QVERIFY(!locations.moveFavorite(first, 2));
        QVERIFY(!locations.addFavorite(QUrl::fromLocalFile(directory.filePath("missing")).toString()));
        FileLocations restored;
        QCOMPARE(restored.favoriteIndex(second), 0);
        QCOMPARE(restored.favoriteIndex(first), 1);
        QVERIFY(locations.removeFavorite(first));
        QVERIFY(locations.removeFavorite(second));
        QCOMPARE(locations.favoriteCount(), 0);
        FileLocations empty;
        QCOMPARE(empty.favoriteCount(), 0);
        QCOMPARE(changed.count(), 5);
        QVERIFY(QDir(directory.filePath("first")).exists());
        QVERIFY(QDir(directory.filePath("second")).exists());
    }

    void integratedFinderCreatesUniqueFolderAndSelectsActualShellResult() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir(QStringLiteral("未命名文件夹")));
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* browser = window->findChild<QQuickItem*>("fileBrowser");
        auto* native = window->findChild<NativeShell*>();
        QVERIFY(browser);
        QVERIFY(native);
        QSignalSpy created(native, &NativeShell::folderCreated);
        QSignalSpy failed(native, &NativeShell::operationFailed);
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        window->requestActivate();
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(created.count(), 1);
        QCOMPARE(failed.count(), 0);
        const auto result = created.first().at(1).toString();
        QVERIFY(QFileInfo(QUrl(result).toLocalFile()).isDir());
        QVERIFY(result != QUrl::fromLocalFile(directory.filePath(QStringLiteral("未命名文件夹"))).toString());
        QTRY_COMPARE(QUrl(browser->property("selectedPath").toString()).toLocalFile().toLower(), QUrl(result).toLocalFile().toLower());
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(QDir(directory.filePath(QStringLiteral("未命名文件夹"))).exists());
        QCOMPARE(QDir(directory.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 2);
    }

    void integratedFinderDropCopiesAndMovesActualContents() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("source"));
        QVERIFY(QDir(directory.path()).mkdir("target"));
        for (const auto &name : {QString("copy.txt"), QString("move.txt")}) {
            QFile file(directory.filePath("source/" + name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("actual contents"), qint64(15));
        }
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* native = window->findChild<NativeShell*>();
        QVERIFY(native);
        const auto target = QUrl::fromLocalFile(directory.filePath("target")).toString();
        const auto copy = QUrl::fromLocalFile(directory.filePath("source/copy.txt")).toString();
        const auto move = QUrl::fromLocalFile(directory.filePath("source/move.txt")).toString();
        QCOMPARE(native->preferredTransferAction({copy}, target), int(Qt::MoveAction));
        QVERIFY(native->transferItems({copy}, target, Qt::CopyAction));
        QVERIFY(QFileInfo::exists(directory.filePath("source/copy.txt")));
        QFile copied(directory.filePath("target/copy.txt"));
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QCOMPARE(copied.readAll(), QByteArray("actual contents"));
        copied.close();
        QVERIFY(native->transferItems({move}, target, Qt::MoveAction));
        QVERIFY(!QFileInfo::exists(directory.filePath("source/move.txt")));
        QFile moved(directory.filePath("target/move.txt"));
        QVERIFY(moved.open(QIODevice::ReadOnly));
        QCOMPARE(moved.readAll(), QByteArray("actual contents"));
        QVERIFY(!native->transferItems({"https://example.invalid/file"}, target, Qt::CopyAction));
        QVERIFY(!native->transferItems({copy}, target, Qt::LinkAction));
    }

    void integratedFinderMovesCopiedFilesHereFromKeyboard() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("target"));
        const auto target = directory.filePath("target");
        const auto source = directory.filePath("copied.txt");
        const auto destination = directory.filePath("target/copied.txt");
        QFile file(source);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("clipboard fixture"), qint64(17));
        file.close();

        FinderHost host;
        QVERIFY(host.open(target, false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows()) {
            if (candidate->objectName() == "finderWindow" && candidate->isVisible()) {
                window = qobject_cast<QQuickWindow *>(candidate);
                if (window) break;
            }
        }
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        QVERIFY(browser);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        browser->forceActiveFocus();

        IDataObject *originalClipboard = nullptr;
        QVERIFY(SUCCEEDED(OleGetClipboard(&originalClipboard)));
        const auto restoreClipboard = qScopeGuard([originalClipboard] {
            OleSetClipboard(originalClipboard);
            if (originalClipboard) originalClipboard->Release();
        });
        auto *mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(source)});
        QApplication::clipboard()->setMimeData(mime);
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(QFileInfo::exists(destination));
        QVERIFY(!QFileInfo::exists(source));
        QFile moved(destination);
        QVERIFY(moved.open(QIODevice::ReadOnly));
        QCOMPARE(moved.readAll(), QByteArray("clipboard fixture"));
    }

    void integratedFinderCopiesAndGroupsSelectedFiles() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto write = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(directory.filePath("article.txt"), "source"));
        QVERIFY(write(directory.filePath(QStringLiteral("article_副本.txt")), "existing copy"));
        QVERIFY(QDir(directory.path()).mkdir("chapter"));
        QVERIFY(write(directory.filePath("chapter/page.txt"), "nested source"));

        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->objectName() == "finderWindow")
                window = qobject_cast<QQuickWindow *>(candidate);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        QVERIFY(browser);
        QTRY_COMPARE(browser->property("count").toInt(), 3);
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(browser->property("selectedCount").toInt(), 3);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);

        const auto verify = [&](const QString &name, const QByteArray &data) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), data);
        };
        QTRY_VERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("chapter_副本/page.txt"))));
        verify(QStringLiteral("article_副本2.txt"), "source");
        verify(QStringLiteral("article_副本.txt"), "existing copy");
        verify(QStringLiteral("article_副本3.txt"), "existing copy");
        verify(QStringLiteral("chapter_副本/page.txt"), "nested source");
        verify(QStringLiteral("article.txt"), "source");
        QTRY_COMPARE(browser->property("count").toInt(), 6);
        const auto selection = [&] {
            QVariant value;
            if (!QMetaObject::invokeMethod(browser, "selectedPaths", Q_RETURN_ARG(QVariant, value)))
                return QStringList{};
            if (value.metaType() == QMetaType::fromType<QJSValue>())
                value = value.value<QJSValue>().toVariant();
            QStringList names;
            for (const auto &path : value.toList())
                names.append(QFileInfo(QUrl(path.toString()).toLocalFile()).fileName());
            return names;
        };
        QTRY_VERIFY(selection().contains(QStringLiteral("article_副本2.txt")));
        QVERIFY(selection().contains(QStringLiteral("article_副本3.txt")));
        QVERIFY(selection().contains(QStringLiteral("chapter_副本")));

        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier | Qt::AltModifier);
        const QString folder = QStringLiteral("用所选项目新建的文件夹");
        QTRY_VERIFY(QFileInfo::exists(directory.filePath(folder + "/chapter_副本/page.txt")));
        verify(folder + "/article_副本2.txt", "source");
        verify(folder + "/article_副本3.txt", "existing copy");
        verify(folder + "/chapter_副本/page.txt", "nested source");
        QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("article_副本2.txt"))));
        QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("chapter_副本"))));
        verify(QStringLiteral("article.txt"), "source");
        QTRY_COMPARE(browser->property("selectedName").toString(), folder);
    }

    void integratedFinderConnectsToExistingSmbShare() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->objectName() == "finderWindow")
                window = qobject_cast<QQuickWindow *>(candidate);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        auto *dialog = window->findChild<QObject *>("finderServerDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *address = dialog->findChild<QQuickItem *>("finderServerAddress");
        QVERIFY(address);
        QVERIFY(address->setProperty("text", QStringLiteral("https://localhost/Users")));
        QVERIFY(QMetaObject::invokeMethod(dialog, "connectToAddress"));
        QVERIFY(!dialog->property("connecting").toBool());
        QVERIFY(!dialog->property("message").toString().isEmpty());

        const QString users = qEnvironmentVariable("SystemDrive", "C:") + QStringLiteral("/Users");
        const QString relative = QDir(users).relativeFilePath(directory.path());
        if (relative.startsWith(QStringLiteral("..")))
            QSKIP("The temporary fixture is outside the Users share");
        const QString sharedPath = QStringLiteral("//localhost/Users/") + relative;
        if (!QFileInfo(sharedPath).isDir())
            QSKIP("The local Users share is unavailable");
        QFile file(directory.filePath(QStringLiteral("SMB fixture.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("SMB"), 3);
        file.close();

        QUrl smb = QUrl::fromLocalFile(sharedPath);
        smb.setScheme(QStringLiteral("smb"));
        QVERIFY(address->setProperty("text", smb.toString(QUrl::FullyEncoded)));
        address->forceActiveFocus();
        QTRY_VERIFY(address->hasActiveFocus());
        QSignalSpy connecting(dialog, SIGNAL(connectingChanged()));
        QVERIFY(connecting.isValid());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!connecting.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("connecting").toBool(), 10000);
        QVERIFY2(!dialog->property("visible").toBool(), qPrintable(dialog->property("message").toString()));
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        QVERIFY(browser);
        const QUrl openedFolder(browser->property("currentFolder").toString());
        QCOMPARE(QDir::fromNativeSeparators(openedFolder.toLocalFile()).toCaseFolded(),
                 sharedPath.toCaseFolded());
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(browser->property("selectedName").toString(), QStringLiteral("SMB fixture.txt"));
        const QUrl selected(browser->property("selectedPath").toString());
        QCOMPARE(QDir::fromNativeSeparators(selected.toLocalFile()).toCaseFolded(),
                 (sharedPath + QStringLiteral("/SMB fixture.txt")).toCaseFolded());
        QFile fetched(selected.toLocalFile());
        QVERIFY(fetched.open(QIODevice::ReadOnly));
        QCOMPARE(fetched.readAll(), QByteArray("SMB"));
    }

    void integratedFinderCreatesNativeAliasesAndOpensFolderTarget() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString folder = directory.filePath(QStringLiteral("chapter.txt"));
        QVERIFY(QDir().mkdir(folder));
        QFile nested(QDir(folder).filePath(QStringLiteral("inside.txt")));
        QVERIFY(nested.open(QIODevice::WriteOnly));
        nested.close();
        QFile source(directory.filePath(QStringLiteral("article.txt")));
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write("content"), 7);
        source.close();
        QVERIFY(QFile::link(source.fileName(), directory.filePath(QStringLiteral("article.txt的替身.lnk"))));

        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->objectName() == "finderWindow")
                window = qobject_cast<QQuickWindow *>(candidate);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        QVERIFY(browser);
        QTRY_COMPARE(browser->property("count").toInt(), 3);
        const auto restore = [&](const QStringList &urls) {
            QVERIFY(QMetaObject::invokeMethod(browser, "restoreFileSelection", Q_ARG(QVariant, urls)));
            QTRY_COMPARE(browser->property("selectedCount").toInt(), urls.size());
        };
        restore({QUrl::fromLocalFile(source.fileName()).toString(), QUrl::fromLocalFile(folder).toString()});
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QStringLiteral("makeAlias"))));

        const QFileInfo fileAlias(directory.filePath(QStringLiteral("article.txt的替身 2.lnk")));
        const QFileInfo folderAlias(directory.filePath(QStringLiteral("chapter.txt的替身.lnk")));
        QVERIFY(fileAlias.isShortcut());
        QVERIFY(folderAlias.isShortcut());
        QCOMPARE(fileAlias.symLinkTarget(), source.fileName());
        QCOMPARE(folderAlias.symLinkTarget(), folder);
        QTRY_COMPARE(browser->property("count").toInt(), 5);
        restore({QUrl::fromLocalFile(folderAlias.absoluteFilePath()).toString()});
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(browser->property("selectedName").toString(), QStringLiteral("inside.txt"));
    }

    void integratedFinderTransferConflictStopsClosesAndReplaces() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString folder = QStringLiteral("a folder with a long name for the conflict dialog");
        const QString sourceFolder = directory.filePath("source/" + folder);
        const QString target = directory.filePath("target");
        const QString targetFolder = QDir(target).filePath(folder);
        QVERIFY(QDir().mkpath(sourceFolder));
        QVERIFY(QDir().mkpath(targetFolder));
        const auto write = [](const QString &path, const QByteArray &content) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
        };
        const auto read = [](const QString &path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
        };
        QVERIFY(write(QDir(sourceFolder).filePath("incoming.txt"), "new content"));
        QVERIFY(write(QDir(targetFolder).filePath("original.txt"), "prior content"));

        FinderHost host;
        QVERIFY(host.open(target, false));
        NativeShell *native = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() == "finderWindow" && window->isVisible()) {
                native = window->findChild<NativeShell*>();
                if (native) break;
            }
        }
        QVERIFY(native);
        const auto source = QUrl::fromLocalFile(sourceFolder).toString();
        const auto destination = QUrl::fromLocalFile(target).toString();
        const auto transferWith = [&](const QString &control, Qt::DropAction action) {
            bool handled = false;
            QTimer answer;
            answer.setInterval(20);
            QObject::connect(&answer, &QTimer::timeout, &answer, [&] {
                for (auto *widget : QApplication::topLevelWidgets()) {
                    if (widget->objectName() != "finderTransferConflict" || !widget->isVisible()) continue;
                    answer.stop();
                    const auto texts = widget->findChildren<QLabel*>();
                    const bool namesFolder = std::any_of(texts.begin(), texts.end(), [&folder](const QLabel *label) {
                        return label->text().contains(folder);
                    });
                    if (auto *button = widget->findChild<QPushButton*>(control)) {
                        handled = namesFolder;
                        button->click();
                    } else {
                        widget->close();
                    }
                    break;
                }
            });
            answer.start();
            const bool transferred = native->transferItems({source}, destination, action);
            return std::pair(handled, transferred);
        };
        for (const auto &control : {QStringLiteral("finderTransferStop"), QStringLiteral("macClose")}) {
            const auto [handled, transferred] = transferWith(control, Qt::CopyAction);
            QVERIFY(handled);
            QVERIFY(!transferred);
            QCOMPARE(read(QDir(targetFolder).filePath("original.txt")), QByteArray("prior content"));
            QVERIFY(!QFileInfo::exists(QDir(targetFolder).filePath("incoming.txt")));
            QVERIFY(QFileInfo::exists(QDir(sourceFolder).filePath("incoming.txt")));
        }
        const auto [handled, transferred] = transferWith(QStringLiteral("finderTransferReplace"), Qt::MoveAction);
        QVERIFY(handled);
        QVERIFY(transferred);
        QCOMPARE(read(QDir(targetFolder).filePath("incoming.txt")), QByteArray("new content"));
        QVERIFY(!QFileInfo::exists(QDir(targetFolder).filePath("original.txt")));
        QVERIFY(!QFileInfo::exists(sourceFolder));
    }

    void integratedFinderStopsAndClosesActiveTransfer() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto source = directory.filePath("source");
        const auto target = directory.filePath("target");
        QVERIFY(QDir().mkdir(source));
        QVERIFY(QDir().mkdir(target));
        const QDir sourceDirectory(source);
        for (int i = 0; i < 6000; ++i) {
            QFile file(sourceDirectory.filePath(QString::number(i) + QStringLiteral(".txt")));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("transfer fixture"), qint64(16));
        }

        FinderHost host;
        QVERIFY(host.open(target, false));
        QQuickWindow *finder = nullptr;
        NativeShell *native = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->objectName() != "finderWindow" || !window->isVisible()) continue;
            native = window->findChild<NativeShell *>();
            if (native) {
                finder = qobject_cast<QQuickWindow *>(window);
                break;
            }
        }
        QVERIFY(native);
        QVERIFY(finder);
        const auto existing = QGuiApplication::allWindows();
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *sourceWindow = nullptr;
        for (auto *window : QGuiApplication::allWindows()) {
            if (!existing.contains(window) && window->objectName() == "finderWindow" && window->isVisible()) {
                sourceWindow = qobject_cast<QQuickWindow *>(window);
                break;
            }
        }
        QVERIFY(sourceWindow);
        auto *sourceNative = sourceWindow->findChild<NativeShell *>();
        QVERIFY(sourceNative);
        const auto browser = sourceWindow->property("files");
        auto *items = browser.canConvert<QObject *>() ? browser.value<QObject *>() : browser.value<QJSValue>().toQObject();
        QVERIFY(items);
        QVERIFY(items->setProperty("viewMode", 0));
        QTRY_COMPARE(items->property("count").toInt(), 2);
        const auto targetBrowser = finder->property("files");
        auto *targetItems = targetBrowser.canConvert<QObject *>() ? targetBrowser.value<QObject *>()
                                                                  : targetBrowser.value<QJSValue>().toQObject();
        QVERIFY(targetItems);
        QVERIFY(targetItems->setProperty("viewMode", 0));
        const auto targetFilter = finder->property("filteredModel");
        auto *filter = targetFilter.canConvert<QObject *>() ? targetFilter.value<QObject *>()
                                                            : targetFilter.value<QJSValue>().toQObject();
        QVERIFY(filter);
        const auto sourceUrl = QUrl::fromLocalFile(source).toString();
        const auto targetUrl = QUrl::fromLocalFile(target).toString();
        const auto progressMenuEnabled = [&]() {
            QVariant description;
            if (!QMetaObject::invokeMethod(sourceWindow, "finderMenuEntries",
                    Q_RETURN_ARG(QVariant, description), Q_ARG(QVariant, QStringLiteral("window"))))
                return QVariant();
            if (description.metaType() == QMetaType::fromType<QJSValue>())
                description = description.value<QJSValue>().toVariant();
            for (const auto &entry : description.toList()) {
                const auto row = entry.toMap();
                if (row.value("command").toString() == QStringLiteral("showTransferWindow"))
                    return row.value("enabled");
            }
            return QVariant();
        };
        QCOMPARE(progressMenuEnabled(), QVariant(false));
        for (const auto &control : {QStringLiteral("finderTransferProgressStop"), QStringLiteral("macClose"),
             QStringLiteral("progressMenu"), QStringLiteral("finderTileTransferStop"), QStringLiteral("finderDestinationTransferStop"),
             QStringLiteral("groupedDestination")}) {
            const bool grouped = control == QStringLiteral("groupedDestination");
            QVERIFY(filter->setProperty("grouping", grouped ? 1 : 0));
            bool stopped = false;
            bool openedFromMenu = false;
            QTimer answer;
            QObject::connect(&answer, &QTimer::timeout, &answer, [&] {
                if (control == QStringLiteral("progressMenu") && !openedFromMenu) {
                    if (!progressMenuEnabled().toBool())
                        return;
                    openedFromMenu = QMetaObject::invokeMethod(sourceWindow, "performFinderCommand",
                        Q_ARG(QVariant, QStringLiteral("showTransferWindow")));
                    if (!openedFromMenu)
                        return;
                }
                const bool fromSource = control == QStringLiteral("finderTileTransferStop");
                const bool fromDestination = grouped || control == QStringLiteral("finderDestinationTransferStop");
                if (fromSource || fromDestination) {
                    const QString buttonName = fromDestination ? QStringLiteral("finderDestinationTransferStop") : control;
                    QList<QQuickItem *> pending{(fromSource ? sourceWindow : finder)->contentItem()};
                    while (!pending.isEmpty()) {
                        auto *item = pending.takeLast();
                        if (item->objectName() == buttonName && item->isVisible()
                            && sourceNative->transferProgress().contains(sourceNative->transferKey(sourceUrl))) {
                            if (fromDestination) {
                                const QDir targetDirectory(target);
                                const auto flags = QDir::Dirs | QDir::NoDotAndDotDot;
                                if (targetDirectory.entryList(flags | QDir::Hidden).isEmpty())
                                    return;
                                if (!targetDirectory.entryList(flags).isEmpty()
                                    || QFileInfo::exists(targetDirectory.filePath("source")))
                                    return;
                            }
                            answer.stop();
                            stopped = QMetaObject::invokeMethod(item, "clicked");
                            return;
                        }
                        pending.append(item->childItems());
                    }
                    return;
                }
                for (auto *widget : QApplication::topLevelWidgets()) {
                    if (widget->objectName() != "finderTransferProgress" || !widget->isVisible()) continue;
                    const auto buttonName = openedFromMenu ? QStringLiteral("finderTransferProgressStop") : control;
                    auto *button = widget->findChild<QPushButton *>(buttonName);
                    if (!button) continue;
                    answer.stop();
                    stopped = true;
                    button->click();
                    break;
                }
            });
            answer.start(20);
            QVERIFY2(!native->transferItems({sourceUrl}, targetUrl, Qt::CopyAction), qPrintable(control));
            QVERIFY2(stopped, qPrintable(control));
            if (control == QStringLiteral("progressMenu"))
                QVERIFY(openedFromMenu);
            QCOMPARE(progressMenuEnabled(), QVariant(false));
            QVERIFY(native->transferProgress().isEmpty());
            QVERIFY(native->transferPlaceholders().isEmpty());
            QVERIFY(sourceNative->transferProgress().isEmpty());
            QCOMPARE(sourceDirectory.entryList(QDir::Files).size(), 6000);
            QVERIFY(QDir(target).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty());
        }
    }

    void integratedFinderSavesAndReopensSmartFolder() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto write = [&](const QString &name) {
            QFile file(directory.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write("fixture") == 7;
        };
        QVERIFY(write("match-first.txt"));
        QVERIFY(write("other.txt"));
        QVERIFY(write("match-image.png"));
        QVERIFY(QDir(directory.path()).mkdir("nested"));
        QVERIFY(write("nested/match-nested.txt"));
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow *window = nullptr;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->objectName() == "finderWindow")
                window = qobject_cast<QQuickWindow *>(candidate);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto item = [&](const char *property) {
            const auto value = window->property(property);
            return value.canConvert<QObject *>() ? value.value<QObject *>() : value.value<QJSValue>().toQObject();
        };
        const auto *previousTab = item("activeTab");
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QStringLiteral("newSmartFolder"))));
        QVERIFY(item("activeTab") && item("activeTab") != previousTab);
        QVERIFY(window->property("searchExpanded").toBool());
        QVERIFY(item("activeTab")->setProperty("searchText", QStringLiteral("match-")));
        QVERIFY(item("activeTab")->setProperty("searchKind", 2));
        QVERIFY(item("filteredModel")->setProperty("recursiveSearch", false));
        QVERIFY(item("files"));
        QTRY_COMPARE(item("files")->property("count").toInt(), 1);
        auto *save = window->findChild<QQuickItem *>("finderSaveSmartFolder");
        QVERIFY(save && save->isVisible());
        const auto findDialog = []() -> MacFileDialog * {
            for (auto *widget : QApplication::topLevelWidgets())
                if (auto *dialog = dynamic_cast<MacFileDialog *>(widget); dialog && dialog->isVisible())
                    return dialog;
            return nullptr;
        };
        QTimer answer;
        connect(&answer, &QTimer::timeout, &answer, [&] {
            if (auto *dialog = findDialog()) {
                answer.stop();
                dialog->m_name->setText(QStringLiteral("Saved matches"));
                dialog->accept();
            }
        });
        answer.start(20);
        QTimer::singleShot(5000, &answer, [&] {
            if (auto *dialog = findDialog()) dialog->reject();
        });
        QVERIFY(QMetaObject::invokeMethod(save, "clicked"));
        const QString saved = directory.filePath(QStringLiteral("Saved matches.savedSearch"));
        QVERIFY(QFileInfo::exists(saved));
        QVERIFY(write("match-second.txt"));
        const auto *firstSearch = item("activeTab");
        QVERIFY(QMetaObject::invokeMethod(window, "fileActivated",
            Q_ARG(QVariant, QUrl::fromLocalFile(saved).toString())));
        QVERIFY(item("activeTab") && item("activeTab") != firstSearch);
        QCOMPARE(item("activeTab")->property("searchText").toString(), QStringLiteral("match-"));
        QCOMPARE(item("activeTab")->property("searchKind").toInt(), 2);
        QVERIFY(!item("filteredModel")->property("recursiveSearch").toBool());
        QTRY_COMPARE(item("files")->property("count").toInt(), 2);
    }

    void integratedFinderRecursiveSearchCancelsStaleQueriesAndRestoresDirectory() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkpath("nested/level"));
        for (const auto &name : {QString("literal[match]-root.txt"), QString("nested/level/literal[match].txt"), QString("nested/deep.txt")}) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("fixture");
        }
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto object = [](const QVariant &value) -> QObject* {
            return value.canConvert<QObject*>() ? value.value<QObject*>() : value.value<QJSValue>().toQObject();
        };
        auto* tab = object(window->property("activeTab"));
        QVERIFY(tab);
        auto* filter = qobject_cast<FileFilterModel*>(object(tab->property("filteredModel")));
        QVERIFY(filter);
        QVERIFY(tab->setProperty("searchText", "[match]"));
        QTRY_VERIFY(!filter->searching());
        QCOMPARE(filter->count(), 2);
        QVERIFY(!filter->searchIncomplete());
        filter->setRecursiveSearch(false);
        QTRY_COMPARE(filter->count(), 1);
        filter->setRecursiveSearch(true);
        QVERIFY(tab->setProperty("searchText", "old-query-no-result"));
        QVERIFY(tab->setProperty("searchText", "deep"));
        QTRY_VERIFY(!filter->searching());
        QCOMPARE(filter->count(), 1);
        QCOMPARE(filter->get(0, "fileName").toString(), QString("deep.txt"));
        QVERIFY(tab->setProperty("searchText", ""));
        QTRY_COMPARE(filter->count(), 2);
        QVERIFY(!filter->searching());
        QVERIFY(tab->setProperty("searchText", "[match]"));
        window->close();
    }

    void integratedFinderMenuDescriptionsFollowViewsAndFocusedEditor() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile file(directory.filePath("item.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("fixture");
        file.close();
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto entries = [window](const QString &name) {
            QVariant description;
            if (!QMetaObject::invokeMethod(window, "finderMenuEntries", Q_RETURN_ARG(QVariant, description), Q_ARG(QVariant, name))) return QVariantList{};
            return description.metaType() == QMetaType::fromType<QJSValue>() ? description.value<QJSValue>().toVariant().toList() : description.toList();
        };
        const auto views = entries("view");
        QCOMPARE(views.front().toMap().value("text").toString(), QStringLiteral("图标视图\t⌘1"));
        const auto sortMenu = std::find_if(views.cbegin(), views.cend(), [](const QVariant &item) {
            return item.toMap().value("text").toString() == QStringLiteral("排序方式");
        });
        QVERIFY(sortMenu != views.cend());
        QVERIFY(sortMenu->toMap().value("children").toList().size() > 3);
        QVERIFY(window->property("sidebarShown").toBool());
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("sidebar"))));
        QVERIFY(!window->property("sidebarShown").toBool());
        QTRY_COMPARE(window->property("sidebarBackdropWidth").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("sidebar"))));
        QVERIFY(window->property("sidebarBackdropWidth").toInt() > 0);
        const auto area = window->screen()->availableGeometry();
        QCOMPARE(window->property("workArea").toRect(), area);
        QVERIFY(area.contains(window->geometry()));
        qInfo() << "Finder screen DPR" << window->devicePixelRatio() << "work area" << area;
        const auto destinations = entries("go");
        QVERIFY(std::any_of(destinations.cbegin(), destinations.cend(), [](const QVariant &item) {
            return item.toMap().value("text").toString() == QStringLiteral("桌面\t⇧⌘D");
        }));
        QVERIFY(views.size() >= 4);
        QCOMPARE(views[1].toMap().value("checked").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("view:3"))));
        QCOMPARE(entries("view")[3].toMap().value("checked").toBool(), true);
        const auto files = entries("file");
        auto open = std::find_if(files.cbegin(), files.cend(), [](const QVariant &entry) { return entry.toMap().value("command").toString() == "open"; });
        QVERIFY(open != files.cend());
        QVERIFY(!open->toMap().value("enabled").toBool());
        const auto openWith = [&] {
            for (const auto &entry : entries("file")) {
                const auto row = entry.toMap();
                if (row.value("text").toString() == QStringLiteral("打开方式"))
                    return row;
            }
            return QVariantMap();
        };
        QVERIFY(!openWith().isEmpty());
        QVERIFY(!openWith().value("enabled").toBool());
        auto *browser = window->findChild<QQuickItem *>("fileBrowser");
        auto *native = window->findChild<NativeShell *>();
        QVERIFY(browser && native);
        const QString fileUrl = QUrl::fromLocalFile(file.fileName()).toString();
        QVERIFY(QMetaObject::invokeMethod(browser, "restoreFileSelection",
            Q_ARG(QVariant, QStringList{fileUrl})));
        QTRY_COMPARE(browser->property("selectedCount").toInt(), 1);
        const auto selectedMenu = openWith();
        QVERIFY(selectedMenu.value("enabled").toBool());
        const auto children = selectedMenu.value("children").toList();
        QVERIFY(!children.isEmpty());
        QCOMPARE(children.last().toMap().value("command").toString(), QStringLiteral("openWith:"));
        const auto handlers = native->openWithApplications(fileUrl);
        for (const auto &item : handlers) {
            const auto handler = item.toMap();
            const QString command = QStringLiteral("openWith:") + handler.value("id").toString();
            QVERIFY(std::any_of(children.cbegin(), children.cend(), [&](const QVariant &entry) {
                return entry.toMap().value("command").toString() == command;
            }));
        }
        qInfo() << "Windows Open With registrations for fixture" << handlers.size();
        window->resize(window->minimumWidth(), window->height());
        QVERIFY(window->setProperty("searchExpanded", true));
        auto *editor = window->findChild<QQuickItem*>("searchInput");
        auto *grid = window->findChild<QQuickItem*>("gridButton");
        QVERIFY(editor);
        QVERIFY(grid);
        QTRY_VERIFY(editor->isVisible() && grid->isVisible());
        const qreal regularSidebar = window->property("sidebarWidth").toReal();
        QVERIFY(window->setProperty("sidebarWidth", int(ShellAppearance::number("finder.sidebar.maximumWidth"))));
        QTRY_VERIFY(!grid->isVisible());
        QTRY_VERIFY(editor->width() > 0
            && editor->mapToScene(QPointF(editor->width(), 0)).x() <= window->width());
        auto *toolbar = window->findChild<QQuickItem *>("finderToolbarLayout");
        auto *browserStack = window->findChild<QQuickItem *>("finderBrowserStack");
        auto *preview = window->findChild<QQuickItem *>("finderPreviewPane");
        QVERIFY(toolbar && browserStack && preview);
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("view:1"))));
        window->resize(window->minimumWidth() + 12, window->height());
        QVERIFY(window->setProperty("previewRequested", true));
        QTRY_VERIFY(preview->isVisible());
        QVERIFY(browserStack->width() >= ShellAppearance::number("finder.columns.width"));
        QCOMPARE(browserStack->mapToScene(QPointF(browserStack->width(), 0)).x(),
                 preview->mapToScene(QPointF()).x());
        const auto previewMenuItem = [&] {
            for (const auto &item : entries("view")) {
                const auto row = item.toMap();
                if (row.value("command").toString() == "preview")
                    return row;
            }
            return QVariantMap();
        };
        QCOMPARE(previewMenuItem().value("text").toString(), QStringLiteral("隐藏预览\t⇧⌘P"));
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("view:3"))));
        QTRY_VERIFY(!preview->isVisible());
        QVERIFY(!previewMenuItem().value("enabled").toBool());
        QCOMPARE(previewMenuItem().value("text").toString(), QStringLiteral("显示预览\t⇧⌘P"));
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("view:1"))));
        QTRY_VERIFY(preview->isVisible());
        QTRY_VERIFY(editor->mapToScene(QPointF(editor->width(), 0)).x()
                    <= toolbar->mapToScene(QPointF(toolbar->width(), 0)).x());
        QVERIFY(window->setProperty("sidebarWidth", int(regularSidebar)));
        QTRY_VERIFY(grid->isVisible());
        QVERIFY(editor->setProperty("text", "draft"));
        editor->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
        QVERIFY(QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, QString("copy"))));
        QCOMPARE(QApplication::clipboard()->text(), QString("draft"));
    }

    void integratedFinderFileMenuCopiesPathsAndReplacesWindow() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("child"));
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        const auto mainWindows = [] {
            QList<QQuickWindow *> windows;
            for (auto *candidate : QGuiApplication::allWindows())
                if (candidate->isVisible() && candidate->objectName() == "finderWindow")
                    if (auto *window = qobject_cast<QQuickWindow *>(candidate))
                        windows.append(window);
            return windows;
        };
        QCOMPARE(mainWindows().size(), 1);
        QPointer<QQuickWindow> original = mainWindows().first();
        QVERIFY(QTest::qWaitForWindowExposed(original));
        auto *browser = original->findChild<QQuickItem *>("fileBrowser");
        QVERIFY(browser);
        QTRY_COMPARE(browser->property("count").toInt(), 1);
        browser->forceActiveFocus();
        QTest::keyClick(original, Qt::Key_Home);
        QCOMPARE(browser->property("selectedCount").toInt(), 1);

#ifdef Q_OS_WIN
        IDataObject *clipboard = nullptr;
        QVERIFY(SUCCEEDED(OleGetClipboard(&clipboard)));
        const auto restoreClipboard = qScopeGuard([clipboard] {
            OleSetClipboard(clipboard);
            if (clipboard) clipboard->Release();
        });
#endif
        const auto command = [](QQuickWindow *window, const QString &name) {
            const QVariant argument(name);
            return QMetaObject::invokeMethod(window, "performFinderCommand", Q_ARG(QVariant, argument));
        };
        const auto child = directory.filePath("child");
        QVERIFY(command(original, QStringLiteral("copyPath")));
        QCOMPARE(QApplication::clipboard()->text().compare(QDir::toNativeSeparators(child), Qt::CaseInsensitive), 0);
        QVERIFY(command(original, QStringLiteral("openReplacingWindow")));
        QTRY_VERIFY(original.isNull());
        QCOMPARE(mainWindows().size(), 1);
        auto *replacement = mainWindows().first();
        QCOMPARE(replacement->title(), QStringLiteral("child"));
        QVERIFY(command(replacement, QStringLiteral("parentInWindow")));
        QCOMPARE(mainWindows().size(), 2);
        QVERIFY(command(replacement, QStringLiteral("minimizeAll")));
        for (const auto *window : mainWindows())
            QCOMPARE(window->visibility(), QWindow::Minimized);
        QVERIFY(command(replacement, QStringLiteral("closeAll")));
        QTRY_VERIFY(mainWindows().isEmpty());
    }

    void integratedFinderInfoAndWindowMenuKeepOwnershipAndTargets() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile file(directory.filePath("subject.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly)); file.write("fixture"); file.close();
        FinderHost host;
        auto* manager = host.findChild<WindowManager*>();
        QVERIFY(manager);
        QVERIFY(host.open(directory.path(), false));
        QVERIFY(host.open(directory.path(), false));
        QList<QPointer<QQuickWindow>> mains;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                mains.append(qobject_cast<QQuickWindow*>(candidate));
        QCOMPARE(mains.size(), 2);
        QPointer<QQuickWindow> first = mains.first();
        QPointer<QQuickWindow> second = mains.last();
        QVERIFY(QTest::qWaitForWindowExposed(first));
        QCOMPARE(manager->windowMenuEntries(first).size(), 2);
        QPointer<QQuickWindow> info = first->findChild<QQuickWindow*>("fileInfoWindow");
        QVERIFY(info);
        const QVariant fileUrl = QUrl::fromLocalFile(file.fileName()).toString();
        QVERIFY(QMetaObject::invokeMethod(info, "showFile", Q_ARG(QVariant, fileUrl)));
        QVERIFY(QTest::qWaitForWindowExposed(info));
        const auto area = first->screen()->availableGeometry();
        QVERIFY(area.contains(info->geometry()));
        QVERIFY(QMetaObject::invokeMethod(info, "toggleExpanded"));
        QVERIFY(area.contains(info->geometry()));
        QCOMPARE(info->property("desktopApplicationId").toString(), QString("builtin:finder"));
        const QString token = info->property("desktopFinderWindowToken").toString();
        QVERIFY(!token.isEmpty());
        const auto entries = manager->windowMenuEntries(info);
        QCOMPARE(entries.size(), 3);
        int checked = 0;
        for (const auto& entry : entries) if (entry.toMap().value("checked").toBool()) {
            ++checked;
            QCOMPARE(entry.toMap().value("command").toString(), "window:" + token);
        }
        QCOMPARE(checked, 1);
        auto* editor = info->findChild<QQuickItem*>("infoNameInput");
        QVERIFY(editor);
        QVERIFY(editor->setProperty("text", "info-draft"));
        editor->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
        QVERIFY(QMetaObject::invokeMethod(info, "performFinderCommand", Q_ARG(QVariant, QString("copy"))));
        QCOMPARE(QApplication::clipboard()->text(), QString("info-draft"));
        info->showMinimized();
        QTRY_COMPARE(info->visibility(), QWindow::Minimized);
        QVERIFY(manager->activateWindow(token));
        QTRY_VERIFY(info->visibility() != QWindow::Minimized);
        info->hide();
        QCOMPARE(manager->windowMenuEntries(first).size(), 2);
        QVERIFY(!manager->activateWindow(token));
        QVERIFY(QMetaObject::invokeMethod(info, "showFile", Q_ARG(QVariant, fileUrl)));
        first->close();
        QTRY_VERIFY(first.isNull());
        QTRY_VERIFY(info.isNull());
        QVERIFY(!manager->activateWindow(token));
        QCOMPARE(manager->windowMenuEntries(second).size(), 1);
        QVERIFY(second && second->isVisible());
    }

    void integratedFinderGroupingKeepsRealIndicesAndSelectedPath() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("folder"));
        for (const auto &name : {QString("a.txt"), QString("b.pdf"), QString("c.png")}) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("fixture");
        }
        FinderHost host;
        QVERIFY(host.open(directory.path(), false));
        QQuickWindow* window = nullptr;
        for (auto* candidate : QGuiApplication::allWindows())
            if (candidate->objectName() == "finderWindow" && candidate->property("desktopApplicationId").toString() == "builtin:finder")
                if ((window = qobject_cast<QQuickWindow*>(candidate))) break;
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto object = [](const QVariant &value) -> QObject* {
            return value.canConvert<QObject*>() ? value.value<QObject*>() : value.value<QJSValue>().toQObject();
        };
        auto* tab = object(window->property("activeTab"));
        QVERIFY(tab);
        auto* filter = qobject_cast<FileFilterModel*>(object(tab->property("filteredModel")));
        auto* browser = qobject_cast<QQuickItem*>(object(tab->property("browser")));
        QVERIFY(filter);
        QVERIFY(browser);
        QTRY_COMPARE(filter->count(), 4);
        browser->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        const auto selected = browser->property("selectedPath").toString();
        filter->setGrouping(1);
        QTRY_COMPARE(browser->property("selectedPath").toString(), selected);
        auto rows = filter->groupGridRows(2);
        QSet<int> indices;
        int headers = 0;
        for (const auto &value : rows) {
            const auto row = value.toMap();
            if (row.contains("header")) ++headers;
            for (const auto &index : row.value("indices").toList()) {
                QVERIFY(!indices.contains(index.toInt()));
                indices.insert(index.toInt());
            }
        }
        QCOMPARE(headers, 3);
        QCOMPARE(indices.size(), 4);
        QCOMPARE(filter->count(), 4);
        QVERIFY(browser->setProperty("viewMode", 0));
        auto* grid = browser->findChild<QQuickItem*>("groupedFileGrid");
        QVERIFY(grid);
        QTRY_VERIFY(grid->isVisible());
        QTRY_COMPARE(grid->property("count").toInt(), rows.size());
        filter->setGrouping(2);
        QTRY_COMPARE(browser->property("selectedPath").toString(), selected);
        filter->setGrouping(0);
        QTRY_COMPARE(browser->property("selectedPath").toString(), selected);
    }

    void customSaveRollsBackOnCatalogFailure() {
        auto cleanup = qScopeGuard([]() { DesktopWidget::shutdown(); });
        auto definition = CustomWidgets::makeTemplate(); QString error;
        QVERIFY(DesktopWidget::saveCustomDefinition(definition, &error));
        auto* widget = DesktopWidget::addCustomWidget(definition, QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(40, 40));
        QVERIFY(widget); const QRect geometry = widget->geometry();
        QFile broken(CustomWidgets::catalogPath()); QVERIFY(broken.open(QIODevice::WriteOnly)); broken.write("broken"); broken.close();
        definition.variant = 0; definition.name = QStringLiteral("不应覆盖旧组件");
        QVERIFY(!DesktopWidget::saveCustomDefinition(definition, &error)); QVERIFY(!error.isEmpty());
        QCOMPARE(widget->geometry(), geometry); QCOMPARE(widget->m_cardVariant, 1);
        QVERIFY(widget->m_custom.name != definition.name);
    }

    void customEditorMaintainsBlocksAndSaves() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        auto definition = CustomWidgets::makeTemplate(2); QVERIFY(dialog.selectDefinition(definition));
        auto clickButton = [&dialog](const QString& text) {
            for (auto* button : dialog.findChildren<QPushButton*>())
                if (button->text() == text) { button->click(); return true; }
            return false;
        };
        dialog.m_blockType->setCurrentIndex(2);
        QVERIFY(clickButton(QStringLiteral("添加")));
        QCOMPARE(dialog.m_draft.blocks.last().value("type").toString(), QString("clock"));
        QVERIFY(dialog.m_draft.blocks.last().value("text").toString().isEmpty());
        QVERIFY(clickButton(QStringLiteral("上移")));
        QCOMPARE(dialog.m_draft.blocks[2].value("type").toString(), QString("clock"));
        QVERIFY(clickButton(QStringLiteral("复制"))); QCOMPARE(dialog.m_draft.blocks.size(), 5);
        QVERIFY(clickButton(QStringLiteral("删除"))); QCOMPARE(dialog.m_draft.blocks.size(), 4);
        dialog.m_name->setText(QStringLiteral("编辑页面回归"));
        dialog.m_blocks->setCurrentRow(0); dialog.m_blockText->setPlainText(QStringLiteral("本周目标"));
        dialog.m_size->setCurrentIndex(2); dialog.m_mode->setCurrentIndex(1);
        dialog.m_html->setPlainText("<h1>Custom</h1>");
        QVERIFY(dialog.dirty()); QVERIFY(dialog.saveDraft()); QVERIFY(!dialog.dirty());
        const auto saved = CustomWidgets::load(); QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().blocks.first().value("text").toString(), QStringLiteral("本周目标"));
        QCOMPARE(saved.first().mode, QString("html")); QCOMPARE(saved.first().html, QString("<h1>Custom</h1>"));
        QCOMPARE(saved.first().variant, 2);
        dialog.m_mode->setCurrentIndex(0); QCOMPARE(dialog.collect().blocks.first().value("text").toString(), QStringLiteral("本周目标"));
        QVERIFY(dialog.saveDraft());
        dialog.newDraft();
        QVERIFY(dialog.dirty());
        QVERIFY(dialog.collect().id != saved.first().id);
    }

    void customSettingsOpensUsableEditorAndRetainsLiveSettings_data() {
        QTest::addColumn<bool>("reuseEditor");
        QTest::newRow("new-editor") << false;
        QTest::newRow("reuse-desktop-editor") << true;
    }

    void customSettingsOpensUsableEditorAndRetainsLiveSettings() {
        QFETCH(bool, reuseEditor);
        auto cleanup = qScopeGuard([] { DesktopWidget::shutdown(); });
        auto* owner = new DesktopWidget(nullptr, DesktopWidget::CardKind::Clock, false);
        if (reuseEditor) DesktopWidget::openCustomWidgetEditor();
        const bool originalDarkMode = AppSettings().value("appearance/darkMode", false).toBool();
        bool foundEntry = false, usableEditor = false, saved = false, returnedToSettings = false;
        bool ownedWindowModal = false, nativeEnabled = false, nativeOwnerMatches = false;
        bool independentSettings = false;
        QTimer::singleShot(0, owner, [&] {
            auto* settingsDialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!settingsDialog) return;
            independentSettings = settingsDialog->parentWidget() == nullptr;
#ifdef Q_OS_WIN
            independentSettings = independentSettings
                && GetWindow(reinterpret_cast<HWND>(settingsDialog->winId()), GW_OWNER) != reinterpret_cast<HWND>(owner->winId());
#endif
            auto* entry = settingsDialog->findChild<QPushButton*>("customWidgetEditor");
            auto* colorMode = settingsDialog->findChild<QComboBox*>("colorMode");
            foundEntry = entry && colorMode;
            if (!foundEntry) { settingsDialog->reject(); return; }
            colorMode->setCurrentIndex(colorMode->findData(!originalDarkMode));
            settingsDialog->grab().save("artifacts/settings-custom-widget-entry.png");
            entry->click();
            auto* editor = dynamic_cast<WidgetEditorDialog*>(activeTestDialog());
            usableEditor = editor && editor->isVisible() && editor->isEnabled();
            if (editor) {
                ownedWindowModal = editor->windowModality() == Qt::WindowModal && editor->parentWidget() == settingsDialog
                    && editor->windowFlags().testFlag(Qt::FramelessWindowHint);
#ifdef Q_OS_WIN
                const HWND editorWindow = reinterpret_cast<HWND>(editor->winId());
                nativeEnabled = IsWindowEnabled(editorWindow);
                nativeOwnerMatches = GetWindow(editorWindow, GW_OWNER) == reinterpret_cast<HWND>(settingsDialog->winId())
                    && !(GetWindowLongPtrW(editorWindow, GWL_STYLE) & WS_CAPTION);
#else
                nativeEnabled = nativeOwnerMatches = true;
#endif
                editor->m_name->setText(QStringLiteral("从设置创建"));
                saved = editor->saveDraft();
                editor->m_baseline = QJsonDocument(editor->collect().toJson()).toJson(QJsonDocument::Compact);
                editor->close();
            }
            QTimer::singleShot(0, settingsDialog, [&, settingsDialog, colorMode] {
                returnedToSettings = activeTestDialog() == settingsDialog
                    && colorMode->currentData().toBool() != originalDarkMode;
                settingsDialog->reject();
            });
        });
        owner->showSettingsDialog();
        QVERIFY(foundEntry); QVERIFY(independentSettings); QVERIFY(usableEditor); QVERIFY(ownedWindowModal);
        QVERIFY(nativeEnabled); QVERIFY(nativeOwnerMatches); QVERIFY(saved); QVERIFY(returnedToSettings);
        QCOMPARE(CustomWidgets::load().first().name, QStringLiteral("从设置创建"));
        QCOMPARE(AppSettings().value("appearance/darkMode", false).toBool(), !originalDarkMode);
    }

    void customGallerySeparatesSearchesAndRefreshesCatalog() {
        WidgetLibraryDialog library;
        const int builtInCount = library.m_tiles.size();
        QVERIFY(library.m_navButtons.last()->isHidden());
        QVERIFY(library.m_categoryTitles.last()->isHidden());
        auto definition = CustomWidgets::makeTemplate();
        definition.name = QStringLiteral("读书笔记");
        QString error;
        QVERIFY(DesktopWidget::saveCustomDefinition(definition, &error));
        QCOMPARE(library.m_tiles.size(), builtInCount + 1);
        QVERIFY(!library.m_navButtons.last()->isHidden());
        QVERIFY(!library.m_categoryTitles.last()->isHidden());
        QCOMPARE(library.m_categoryTitles.last()->text(), QStringLiteral("自定义小组件"));
        auto* tile = library.m_tiles.last();
        QCOMPARE(tile->property("customDefinitionId").toString(), definition.id);
        library.m_navButtons.last()->click();
        QCOMPARE(library.m_tileLayout->count(), 1);
        QCOMPARE(library.m_sectionTitle->text(), QStringLiteral("自定义小组件"));
        for (int i = 0; i < builtInCount; ++i) QVERIFY(library.m_tiles.at(i)->isHidden());
        library.m_search->setText(QStringLiteral("读书"));
        QVERIFY(!tile->isHidden());
        library.m_search->setText(QStringLiteral("没有这个组件"));
        QVERIFY(tile->isHidden());
        library.m_search->clear();
        definition.name = QStringLiteral("每周阅读"); definition.variant = 2;
        QVERIFY(DesktopWidget::saveCustomDefinition(definition, &error));
        tile = library.m_tiles.last();
        QCOMPARE(tile->property("tileTitle").toString(), definition.name);
        QCOMPARE(tile->property("tileVariant").toInt(), 2);
        QCOMPARE(tile->width(), library.scaled(145) * 2 + library.scaled(12));
        QTemporaryDir directory;
        const QString path = directory.filePath("widget.json");
        QVERIFY(CustomWidgets::exportFile(path, definition, &error));
        CustomWidgets::Definition imported;
        QVERIFY(CustomWidgets::importFile(path, imported, &error));
        WidgetEditorDialog editor; editor.setAttribute(Qt::WA_DeleteOnClose, false);
        QVERIFY(editor.selectDefinition(imported));
        QVERIFY(editor.saveDraft());
        QCOMPARE(library.m_tiles.size(), builtInCount + 2);
        QCOMPARE(library.m_tiles.last()->property("customDefinitionId").toString(), imported.id);
        const auto removeCurrent = [&] {
            QTimer::singleShot(0, &editor, [] {
                auto* box = dynamic_cast<MacMessageDialog*>(activeTestDialog());
                if (box) box->actionButton()->click();

            });
            editor.deleteDefinition();
        };
        removeCurrent();
        QCOMPARE(library.m_tiles.size(), builtInCount + 1);
        removeCurrent();
        QCOMPARE(library.m_tiles.size(), builtInCount);
        QVERIFY(library.m_navButtons.last()->isHidden());
        QVERIFY(library.m_categoryTitles.last()->isHidden());
        QCOMPARE(library.m_selectedCategory, -1);
        library.m_search->setText(QStringLiteral("词典详情"));
        QCOMPARE(library.m_tileLayout->count(), 1);
        QCOMPARE(library.m_tileLayout->itemAt(0)->widget(), library.m_tiles.at(10));
    }

    void customGalleryDefersRefreshUntilDragEnds() {
        auto definition = CustomWidgets::makeTemplate();
        QVERIFY(DesktopWidget::saveCustomDefinition(definition));
        WidgetLibraryDialog library;
        library.m_navButtons.last()->click();
        QFrame* tile = library.m_tiles.last();
        QSignalSpy drops(&library, &WidgetLibraryDialog::customWidgetDropped);
        QSignalSpy builtInDrops(&library, &WidgetLibraryDialog::widgetDropped);
        const QPoint outside = library.geometry().topLeft() - QPoint(40, 40);
        const auto pressAndMove = [&] {
            mouse(*tile, QEvent::MouseButtonPress, {20, 20}, tile->mapToGlobal(QPoint(20, 20)), Qt::LeftButton, Qt::LeftButton);
            mouse(*tile, QEvent::MouseMove, {-80, -80}, outside, Qt::NoButton, Qt::LeftButton);
        };
        pressAndMove();
        QTest::keyClick(tile, Qt::Key_Escape);
        mouse(*tile, QEvent::MouseButtonRelease, {-80, -80}, outside, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(drops.size(), 0);
        pressAndMove();
        definition.name = QStringLiteral("拖动中更新");
        QVERIFY(DesktopWidget::saveCustomDefinition(definition));
        QCOMPARE(library.m_tiles.last(), tile);
        QVERIFY(tile->property("tileTitle").toString() != definition.name);
        mouse(*tile, QEvent::MouseButtonRelease, {-80, -80}, outside, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(drops.size(), 1); QCOMPARE(builtInDrops.size(), 0);
        QCOMPARE(drops.first().first().toString(), definition.id);
        QTRY_COMPARE(library.m_tiles.last()->property("tileTitle").toString(), definition.name);
    }

    void customGalleryDropAddsMatchingDefinitionAndSize() {
        auto cleanup = qScopeGuard([] { DesktopWidget::shutdown(); });
        auto first = CustomWidgets::makeTemplate(); first.variant = 2;
        auto selected = CustomWidgets::makeTemplate(3); selected.variant = 0;
        QVERIFY(DesktopWidget::saveCustomDefinition(first));
        QVERIFY(DesktopWidget::saveCustomDefinition(selected));
        auto* owner = new DesktopWidget(nullptr, DesktopWidget::CardKind::Clock, false);
        owner->showWidgetLibrary();
        auto* library = owner->m_library;
        QVERIFY(library); QVERIFY(QTest::qWaitForWindowExposed(library));
        library->m_navButtons.last()->click();
        QTest::qWait(350);
        auto* tile = library->m_tiles.last();
        QCOMPARE(tile->property("customDefinitionId").toString(), selected.id);
        QSignalSpy previews(library, &WidgetLibraryDialog::widgetDragPreview);
        const QPoint outside = QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(4, 4);
        QVERIFY(!library->geometry().contains(outside));
        mouse(*tile, QEvent::MouseButtonPress, {20, 20}, tile->mapToGlobal(QPoint(20, 20)), Qt::LeftButton, Qt::LeftButton);
        mouse(*tile, QEvent::MouseMove, {-80, -80}, outside, Qt::NoButton, Qt::LeftButton);
        QVERIFY(!previews.isEmpty());
        QCOMPARE(previews.last().first().toInt(), int(DesktopWidget::CardKind::Custom) * 100 + selected.variant);
        mouse(*tile, QEvent::MouseButtonRelease, {-80, -80}, outside, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(DesktopWidget::s_instances.size(), 2);
        auto* added = DesktopWidget::s_instances.last();
        QCOMPARE(added->cardKind(), DesktopWidget::CardKind::Custom);
        QCOMPARE(added->cardVariant(), selected.variant);
        QCOMPARE(added->m_custom.id, selected.id);
        QCOMPARE(added->m_custom.html, selected.html);
        QVERIFY(library->grab().save("artifacts/gallery-custom-widgets.png"));
        library->hide();
    }

    void customEditorImportImmediatelyAddsToCatalogAndGallery() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString htmlPath = directory.filePath("导入便签.html");
        QFile html(htmlPath);
        QVERIFY(html.open(QIODevice::WriteOnly));
        const QByteArray source = QStringLiteral("<!doctype html><html><body><h1>导入后立即可用</h1></body></html>").toUtf8();
        QCOMPARE(html.write(source), qint64(source.size())); html.close();
        WidgetLibraryDialog library;
        const int builtInCount = library.m_tiles.size();
        WidgetEditorDialog editor; editor.setAttribute(Qt::WA_DeleteOnClose, false);
        QVERIFY(editor.importFromFile(htmlPath));
        auto definitions = CustomWidgets::load();
        QCOMPARE(definitions.size(), 1);
        QCOMPARE(definitions.first().mode, QString("html"));
        QCOMPARE(definitions.first().html, QString::fromUtf8(source));
        QCOMPARE(editor.collect().id, definitions.first().id);
        QVERIFY(!editor.dirty());
        QCOMPARE(library.m_tiles.size(), builtInCount + 1);
        QCOMPARE(library.m_tiles.last()->property("customDefinitionId").toString(), definitions.first().id);
        const QString originalId = editor.collect().id;
        const QString jsonPath = directory.filePath("exported.json");
        QVERIFY(CustomWidgets::exportFile(jsonPath, editor.collect()));
        QVERIFY(editor.importFromFile(jsonPath));
        QVERIFY(editor.collect().id != originalId);
        QCOMPARE(CustomWidgets::load().size(), 2);
        QCOMPARE(library.m_tiles.size(), builtInCount + 2);
        QVERIFY(!editor.dirty());
        const QString importedId = editor.collect().id;
        const QString invalidPath = directory.filePath("invalid.json");
        QFile invalid(invalidPath); QVERIFY(invalid.open(QIODevice::WriteOnly));
        QCOMPARE(invalid.write("invalid widget"), qint64(14)); invalid.close();
        QVERIFY(!editor.importFromFile(invalidPath));
        QCOMPARE(editor.collect().id, importedId);
        QCOMPARE(CustomWidgets::load().size(), 2);
        QCOMPARE(library.m_tiles.size(), builtInCount + 2);
    }

    void customHtmlRunsScriptsInsideSandbox() {
        auto definition = CustomWidgets::makeTemplate(3);
        definition.javascript += QStringLiteral("document.getElementById('add').click();let isolated=false;try{parent.document.body}catch(e){isolated=true}let networkBlocked=false;document.addEventListener('securitypolicyviolation',e=>{if(e.violatedDirective==='connect-src')networkBlocked=true});fetch('http://127.0.0.1:9/widget-test').catch(()=>{});setInterval(()=>parent.postMessage({count:document.getElementById('count').textContent,isolated,networkBlocked,background:getComputedStyle(document.body).backgroundColor},'*'),100);");
        HtmlWidgetView view; view.resize(400, 240); view.setDocument(CustomWidgets::sandboxedDocument(definition)); view.show();
        QTRY_VERIFY_WITH_TIMEOUT(view.hasLoaded() || !view.errorText().isEmpty(), 20000);
        QVERIFY2(view.hasLoaded(), qPrintable(view.errorText()));
        QImage snapshot;
        bool captured = false;
        view.capturePreview([&](QImage image) { snapshot = std::move(image); captured = true; });
        QTRY_VERIFY_WITH_TIMEOUT(captured, 5000);
        QVERIFY(!snapshot.isNull());
        QVERIFY(snapshot.width() >= view.width());
        QVERIFY(snapshot.height() >= view.height());
        QVERIFY(snapshot.save("artifacts/custom-html-content-preview.png"));
        bool listening = false;
        view.evaluateScript("window.addEventListener('message',e=>window.probe=e.data);'listening'", [&listening](QString result) { listening = !result.isEmpty(); });
        QTRY_VERIFY(listening); QTest::qWait(350);
        QString probe; bool done = false;
        view.evaluateScript("JSON.stringify(window.probe)", [&probe, &done](QString result) { probe = result; done = true; });
        QTRY_VERIFY(done);
        QVERIFY2(probe.contains("isolated\\\":true"), qPrintable(probe));
        QVERIFY2(probe.contains("count\\\":\\\"1"), qPrintable(probe));
        QVERIFY2(probe.contains("rgb(24, 36, 59)"), qPrintable(probe));
        QVERIFY2(probe.contains("networkBlocked\\\":true"), qPrintable(probe));
        const QString sandbox = CustomWidgets::sandboxedDocument(definition);
        QVERIFY(sandbox.contains("sandbox=\"allow-scripts\"")); QVERIFY(sandbox.contains("connect-src &#39;none&#39;") || sandbox.contains("connect-src 'none'"));
        definition.allowNetwork = true; QVERIFY(CustomWidgets::sandboxedDocument(definition).contains("connect-src https: http:"));
        QVERIFY(view.grab().save("artifacts/custom-html-view.png"));
        for (int i = 0; i < 6; ++i) view.setDocument(CustomWidgets::sandboxedDocument(definition));
        QTRY_VERIFY_WITH_TIMEOUT(view.hasLoaded(), 10000);
        QVERIFY(view.errorText().isEmpty());
    }

    void customHtmlLoadsBundledPingFangOffline() {
        QFile originalFont(QStringLiteral(":/fonts/pingfang0.ttf"));
        QVERIFY(originalFont.open(QIODevice::ReadOnly));
        QRawFont original, web;
        original.loadFromData(originalFont.readAll(), 28, QFont::PreferNoHinting);
        web.loadFromData(AppFonts::webFontData(), 28, QFont::PreferNoHinting);
        QVERIFY(original.isValid() && web.isValid());
        QCOMPARE(original.familyName(), web.familyName());
        const auto glyphs = original.glyphIndexesForString(QStringLiteral("苹方 Aa 123 office"));
        QCOMPARE(web.glyphIndexesForString(QStringLiteral("苹方 Aa 123 office")), glyphs);
        QCOMPARE(original.advancesForGlyphIndexes(glyphs), web.advancesForGlyphIndexes(glyphs));
        for (quint32 glyph : glyphs) QCOMPARE(original.pathForGlyph(glyph), web.pathForGlyph(glyph));
        auto definition = CustomWidgets::makeTemplate(3);
        definition.allowNetwork = false;
        definition.javascript = QStringLiteral(
            "document.fonts.ready.then(()=>setInterval(()=>parent.postMessage({"
            "ready:document.fonts.check('18px \"macdows PingFang\"'),"
            "family:getComputedStyle(document.body).fontFamily},'*'),50));");
        HtmlWidgetView view;
        view.resize(400, 240);
        view.setDocument(CustomWidgets::sandboxedDocument(definition));
        view.show();
        QTRY_VERIFY_WITH_TIMEOUT(view.hasLoaded() || !view.errorText().isEmpty(), 20000);
        QVERIFY2(view.hasLoaded(), qPrintable(view.errorText()));
        bool listening = false;
        view.evaluateScript("window.addEventListener('message',e=>window.fontProbe=e.data);true",
            [&listening](QString) { listening = true; });
        QTRY_VERIFY(listening);
        bool waiting = false, loaded = false;
        QString probe;
        QTimer timer;
        connect(&timer, &QTimer::timeout, &view, [&] {
            if (waiting) return;
            waiting = true;
            view.evaluateScript("JSON.stringify(window.fontProbe)", [&](QString result) {
                probe = result;
                loaded = probe.contains("ready\\\":true") && probe.contains("macdows PingFang");
                waiting = false;
            });
        });
        timer.start(100);
        QTRY_VERIFY2_WITH_TIMEOUT(loaded, qPrintable(probe), 10000);
        timer.stop();
        QVERIFY(view.grab().save("artifacts/custom-html-pingfang.png"));
    }

    void customEditorButtonsDoNotTreatReturnAsAnAction() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        const QString originalId = dialog.collect().id;
        for (auto* button : dialog.findChildren<QPushButton*>()) {
            QVERIFY2(!button->autoDefault(), qPrintable(button->text()));
            QVERIFY2(!button->isDefault(), qPrintable(button->text()));
        }
        dialog.show(); dialog.m_name->setFocus();
        QTest::keyClick(dialog.m_name, Qt::Key_Return);
        QCOMPARE(dialog.collect().id, originalId);
        QVERIFY(activeTestDialog() == nullptr);
        dialog.m_baseline = QJsonDocument(dialog.collect().toJson()).toJson(QJsonDocument::Compact);
    }

    void customEditorShowsOnlyPropertiesForTheSelectedBlock() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        auto definition = CustomWidgets::makeTemplate(2);
        definition.blocks.append(QJsonObject{{"type", "clock"}, {"size", 32}, {"align", "center"}});
        definition.blocks.append(QJsonObject{{"type", "divider"}, {"size", 18}, {"align", "left"}});
        QVERIFY(dialog.selectDefinition(definition));
        dialog.show();
        QVERIFY(dialog.m_stylePanel->isHidden());
        QVERIFY(!dialog.m_network->isVisible());
        dialog.m_blocks->setCurrentRow(0);
        QVERIFY(dialog.m_blockForm->isRowVisible(dialog.m_blockText));
        QVERIFY(dialog.m_blockForm->isRowVisible(dialog.m_fontSize));
        QVERIFY(!dialog.m_blockForm->isRowVisible(dialog.m_progress));
        dialog.m_blocks->setCurrentRow(2);
        QVERIFY(dialog.m_blockForm->isRowVisible(dialog.m_blockText));
        QVERIFY(dialog.m_blockForm->isRowVisible(dialog.m_progress));
        dialog.m_blocks->setCurrentRow(3);
        QVERIFY(!dialog.m_blockForm->isRowVisible(dialog.m_blockText));
        QVERIFY(!dialog.m_blockForm->isRowVisible(dialog.m_progress));
        QVERIFY(dialog.m_blockForm->isRowVisible(dialog.m_fontSize));
        dialog.m_blocks->setCurrentRow(4);
        for (QWidget* field : QList<QWidget*>{dialog.m_blockText, dialog.m_fontSize,
                                            dialog.m_align, dialog.m_bold, dialog.m_progress})
            QVERIFY(!dialog.m_blockForm->isRowVisible(field));
        dialog.m_mode->setCurrentIndex(1);
        QVERIFY(dialog.m_network->isVisible());
        dialog.m_mode->setCurrentIndex(0);
        QVERIFY(!dialog.m_network->isVisible());
        dialog.m_baseline = QJsonDocument(dialog.collect().toJson()).toJson(QJsonDocument::Compact);
    }

    void customEditorUndoRedoRestoresBlockContentAndStructure() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        const auto definition = CustomWidgets::makeTemplate(2);
        QVERIFY(dialog.selectDefinition(definition));
        dialog.m_blocks->setCurrentRow(0);
        dialog.m_blockText->setPlainText(QStringLiteral("撤销和重做后的目标"));
        QCOMPARE(dialog.collect().blocks.first().value("text").toString(), QStringLiteral("撤销和重做后的目标"));
        QTest::keyClick(dialog.m_blockText, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(dialog.collect().blocks, definition.blocks);
        QTest::keyClick(dialog.m_blockText, Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(dialog.collect().blocks.first().value("text").toString(), QStringLiteral("撤销和重做后的目标"));
        const auto beforeAdd = dialog.collect().blocks;
        dialog.m_blockType->setCurrentIndex(dialog.m_blockType->findData("clock"));
        auto* add = dialog.findChild<QPushButton*>("addCustomBlock");
        if (!add) for (auto* button : dialog.findChildren<QPushButton*>())
            if (button->text() == QStringLiteral("添加")) { add = button; break; }
        QVERIFY(add); add->click();
        QCOMPARE(dialog.collect().blocks.size(), beforeAdd.size() + 1);
        QCOMPARE(dialog.collect().blocks.last().value("type").toString(), QString("clock"));
        dialog.undoEdit();
        QCOMPARE(dialog.collect().blocks, beforeAdd);
        dialog.redoEdit();
        QCOMPARE(dialog.collect().blocks.size(), beforeAdd.size() + 1);
        dialog.undoEdit();
        dialog.m_blocks->setCurrentRow(0);
        dialog.m_blockText->setPlainText(QStringLiteral("撤销后另写内容"));
        const auto afterBranch = dialog.collect().blocks;
        dialog.redoEdit();
        QCOMPARE(dialog.collect().blocks, afterBranch);
        dialog.m_baseline = QJsonDocument(dialog.collect().toJson()).toJson(QJsonDocument::Compact);
    }

    void customEditorBlockDragOrderMatchesSavedOrder() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        const auto definition = CustomWidgets::makeTemplate(2);
        QVERIFY(dialog.selectDefinition(definition));
        QVERIFY(dialog.m_blocks->model()->moveRows(QModelIndex(), 0, 1, QModelIndex(), definition.blocks.size()));
        auto reordered = definition.blocks;
        reordered.move(0, reordered.size() - 1);
        QCOMPARE(dialog.collect().blocks, reordered);
        QVERIFY(dialog.saveDraft());
        QCOMPARE(CustomWidgets::load().first().blocks, reordered);
        dialog.undoEdit();
        QCOMPARE(dialog.collect().blocks, definition.blocks);
    }

    void customEditorKeepsPrimaryActionsInsideCompactWindow() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.resize(720, 540); dialog.show();
        QTest::qWait(100);
        QCOMPARE(dialog.size(), QSize(720, 540));
        auto* save = dialog.findChild<QPushButton*>("saveCustomWidget");
        QVERIFY(save); QVERIFY(save->isVisible());
        const QRect saveRect(save->mapTo(&dialog, QPoint()), save->size());
        QVERIFY2(dialog.rect().contains(saveRect), qPrintable(QString("Save button outside compact window: %1,%2 %3x%4")
            .arg(saveRect.x()).arg(saveRect.y()).arg(saveRect.width()).arg(saveRect.height())));
        QVERIFY(saveRect.bottom() > dialog.height() - 110);
        const QRect nameRect(dialog.m_name->mapTo(&dialog, QPoint()), dialog.m_name->size());
        QVERIFY(dialog.rect().contains(nameRect));
        QVERIFY(dialog.grab().save("artifacts/custom-editor-compact.png"));
    }

    void customEditorKeepsInteractivePreviewWhenRenamedOrResized() {
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        QVERIFY(dialog.selectDefinition(CustomWidgets::makeTemplate(3)));
        dialog.show();
        QTRY_VERIFY_WITH_TIMEOUT(dialog.m_preview->hasLoaded() || !dialog.m_preview->errorText().isEmpty(), 20000);
        QVERIFY2(dialog.m_preview->hasLoaded(), qPrintable(dialog.m_preview->errorText()));
        bool installed = false;
        dialog.m_preview->evaluateScript("window.__editorInteraction = 7; window.__editorInteraction", [&installed](QString result) { installed = result == "7"; });
        QTRY_VERIFY(installed);
        dialog.m_name->setText(QStringLiteral("重命名时保留交互"));
        dialog.resize(dialog.size() - QSize(24, 24));
        QTest::qWait(700);
        QString state; bool read = false;
        dialog.m_preview->evaluateScript("window.__editorInteraction", [&state, &read](QString result) { state = result; read = true; });
        QTRY_VERIFY(read);
        QCOMPARE(state, QString("7"));
        dialog.m_html->appendPlainText("<!-- changed source -->");
        QTest::qWait(700);
        QTRY_VERIFY_WITH_TIMEOUT(dialog.m_preview->hasLoaded(), 10000);
        read = false;
        dialog.m_preview->evaluateScript("typeof window.__editorInteraction", [&state, &read](QString result) { state = result; read = true; });
        QTRY_VERIFY(read);
        QCOMPARE(state, QString("\"undefined\""));
        QPointer<HtmlWidgetView> previousPreview(dialog.m_preview);
        dialog.restartPreview();
        QTRY_VERIFY(previousPreview.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(dialog.m_preview->hasLoaded() || !dialog.m_preview->errorText().isEmpty(), 20000);
        QVERIFY2(dialog.m_preview->hasLoaded(), qPrintable(dialog.m_preview->errorText()));
        QCOMPARE(dialog.m_status->text(), QStringLiteral("有未保存的修改"));
        dialog.m_baseline = QJsonDocument(dialog.collect().toJson()).toJson(QJsonDocument::Compact);
    }

    void customEditorManualVisualCheck() {
        const int duration = qEnvironmentVariableIntValue("WIDGET_EDITOR_PREVIEW_MS");
        if (duration <= 0) QSKIP("Set WIDGET_EDITOR_PREVIEW_MS for manual visual verification");
        auto cleanup = qScopeGuard([]() { DesktopWidget::shutdown(); });
        const int settingsMode = qEnvironmentVariableIntValue("WIDGET_EDITOR_OPEN_SETTINGS");
        if (settingsMode > 0) {
            auto* owner = new DesktopWidget(nullptr, DesktopWidget::CardKind::Clock, false);
            owner->show();
            QPointer<QDialog> settings;
            bool sawEditor = false;
            QTimer observer;
            observer.setInterval(100);
            connect(&observer, &QTimer::timeout, owner, [&] {
                for (auto* widget : QApplication::topLevelWidgets()) {
                    if (auto* editor = dynamic_cast<WidgetEditorDialog*>(widget); editor && editor->isVisible()) {
                        if (!sawEditor) {
                            sawEditor = true;
#ifdef Q_OS_WIN
                            qInfo() << "Manual editor HWND enabled:" << bool(IsWindowEnabled(reinterpret_cast<HWND>(editor->winId())))
                                    << "owner:" << reinterpret_cast<quintptr>(GetWindow(reinterpret_cast<HWND>(editor->winId()), GW_OWNER));
#endif
                        }
                    }
                }
            });
            observer.start();
            QTimer timeout;
            timeout.setSingleShot(true);
            connect(&timeout, &QTimer::timeout, owner, [&] {
                for (auto* widget : QApplication::topLevelWidgets()) {
                    auto* dialog = qobject_cast<QDialog*>(widget);
                    if (dialog && dialog != settings && !dynamic_cast<WidgetEditorDialog*>(dialog)) dialog->reject();
                }
                QTimer::singleShot(0, owner, [&] {
                    for (auto* widget : QApplication::topLevelWidgets()) {
                        if (auto* editor = dynamic_cast<WidgetEditorDialog*>(widget)) {
                            if (editor->isVisible()) editor->grab().save("artifacts/custom-editor-from-settings.png");
                            editor->m_baseline = QJsonDocument(editor->collect().toJson()).toJson(QJsonDocument::Compact);
                            editor->close();
                        }
                    }
                    if (settings) settings->reject();
                });
            });
            timeout.start(qMin(duration, 180000));
            QTimer::singleShot(0, owner, [&] {
                settings = qobject_cast<QDialog*>(activeTestDialog());
                if (settings) settings->grab().save("artifacts/custom-editor-settings-start.png");
            });
            if (settingsMode == 2) QTimer::singleShot(500, owner, [&] {
                if (settings) if (auto* entry = settings->findChild<QPushButton*>("customWidgetEditor")) entry->click();
            });
            owner->showSettingsDialog();
            timeout.stop(); observer.stop();
            qInfo() << "Manual settings flow opened editor:" << sawEditor;
            return;
        }
        WidgetEditorDialog dialog; dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        QVERIFY(dialog.selectDefinition(CustomWidgets::makeTemplate(3)));
        dialog.show(); QTest::qWait(qMin(duration, 180000));
        QVERIFY(dialog.grab().save("artifacts/custom-widget-editor.png"));
        dialog.m_baseline = QJsonDocument(dialog.collect().toJson()).toJson(QJsonDocument::Compact);
    }

    void liquidGlassTransparencyChangesOpticsWithoutRemovingSurface() {
        PipelineProbe scene;
        scene.setLiquidGlassSurface(LiquidGlassStyle::Surface::DesktopCard);
        scene.setRenderScale(1.0f);
        scene.setNoiseAmount(0);
        scene.resize(672, 328);
        scene.addGlassObject(QPointF(), scene.size());
        scene.setGlassObjectCornerRadius(0, 52);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));

        const QImage background = [] {
            QImage image(672, 328, QImage::Format_RGB32);
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    image.setPixel(x, y, qRgb(24 + x / 3, 40 + y / 2, (x / 12) % 2 ? 220 : 50));
            return image;
        }();
        scene.setBackgroundImage(background);
        for (bool dark : {false, true}) {
            scene.setDarkModeEnabled(dark);
            const auto draw = [&](float transparency) {
                scene.setLiquidGlassTransparency(transparency);
                return scene.grabFramebuffer();
            };
            const QImage clear = draw(1.0f);
            const QImage midpoint = draw(0.5f);
            const QImage frosted = draw(0.0f);
            QVERIFY(!clear.isNull());
            QVERIFY(clear != midpoint && midpoint != frosted);
            const int y = clear.height() / 2;
            const auto detail = [y](const QImage& frame) {
                int maximum = 0, minimum = 255;
                for (int x = frame.width() * 2 / 5; x < frame.width() * 3 / 5; ++x) {
                    const int blue = frame.pixelColor(x, y).blue();
                    maximum = qMax(maximum, blue);
                    minimum = qMin(minimum, blue);
                }
                return maximum - minimum;
            };
            QVERIFY(detail(clear) > detail(frosted) + 15);
            QCOMPARE(frosted.pixelColor(frosted.width() / 2, y).alpha(), 255);
            scene.setRefractionPower(0);
            const QImage flatClear = draw(1.0f);
            scene.setRefractionPower(LiquidGlassStyle::kRefractionPower);
            int largestRimShift = 0;
            for (int x = clear.width() / 100; x < clear.width() / 25; ++x)
                largestRimShift = qMax(largestRimShift,
                    qAbs(clear.pixelColor(x, y).blue() - flatClear.pixelColor(x, y).blue()));
            QVERIFY(largestRimShift > 12);
            QCOMPARE(clear.pixelColor(clear.width() / 2, y), flatClear.pixelColor(clear.width() / 2, y));

            const QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
            QVERIFY(clear.save(QStringLiteral("artifacts/liquid-glass-%1-100.png").arg(theme)));
            QVERIFY(frosted.save(QStringLiteral("artifacts/liquid-glass-%1-0.png").arg(theme)));
        }

        // Clear glass should keep neighboring bright colors distinct at its strongest reflection.
        QImage brightBackdrop(background.size(), QImage::Format_RGB32);
        QPainter stripes(&brightBackdrop);
        stripes.fillRect(brightBackdrop.rect(), QColor(232, 76, 48));
        stripes.fillRect(brightBackdrop.width() / 2, 0, brightBackdrop.width() / 2,
                         brightBackdrop.height(), QColor(246, 76, 48));
        stripes.end();
        scene.setBackgroundImage(brightBackdrop);
        scene.setDarkModeEnabled(false);
        scene.setLiquidGlassTransparency(1.0f);
        const QImage bright = scene.grabFramebuffer();
        const int inset = bright.width() / 4;
        const int rimY = bright.height() - 1;
        const int centerContrast = bright.pixelColor(bright.width() - inset, bright.height() / 2).red()
            - bright.pixelColor(inset, bright.height() / 2).red();
        const int rimContrast = bright.pixelColor(bright.width() - inset, rimY).red()
            - bright.pixelColor(inset, rimY).red();
        qInfo() << "Red contrast at card center and bottom rim" << centerContrast << rimContrast;
        QVERIFY2(centerContrast >= 8, qPrintable(QString::number(centerContrast)));
        QVERIFY2(rimContrast >= centerContrast / 2, qPrintable(QString::number(rimContrast)));

        // Rounded glass has a short contact shadow beyond its edge without leaking into the corners.
        scene.setGlassObjectGeometry(0, QPointF(8, 8), scene.size() - QSize(16, 16));
        const QImage shadow = scene.grabFramebuffer();
        const qreal dpr = scene.devicePixelRatioF();
        const int midX = shadow.width() / 2;
        const int bottom = qRound((scene.height() - 8) * dpr);
        QVERIFY(shadow.pixelColor(midX, bottom + qRound(dpr)).alpha() > 0);
        QCOMPARE(shadow.pixelColor(midX, bottom + qRound(4 * dpr)).alpha(), 0);
        QCOMPARE(shadow.pixelColor(0, 0).alpha(), 0);

        const QString fixturePath = qEnvironmentVariable("WIDGET_GLASS_REFERENCE_BACKDROP");
        if (fixturePath.isEmpty())
            return;
        const QImage fixture(fixturePath);
        QVERIFY(!fixture.isNull());
        const QSize cardSize(688, 328);
        const QPoint cardPosition(148, 168);
        const int gap = 32;
        // The fixture and its coordinates describe native screenshot pixels.
        const qreal sceneDpr = scene.devicePixelRatioF();
        scene.resize((QSizeF(fixture.size()) / sceneDpr).toSize());
        const QSizeF renderedSize = QSizeF(cardSize) / sceneDpr;
        scene.setGlassObjectGeometry(0, QPointF(cardPosition) / sceneDpr, renderedSize);
        scene.setGlassObjectCornerRadius(0, 52.0 / sceneDpr);
        const QPointF secondPosition = cardPosition + QPoint(0, cardSize.height() + gap);
        const int second = scene.addGlassObject(secondPosition / sceneDpr, renderedSize);
        scene.setGlassObjectCornerRadius(second, 52.0 / sceneDpr);
        scene.setBackgroundImage(fixture);
        for (bool dark : {false, true}) {
            scene.setDarkModeEnabled(dark);
            for (int transparency : {0, 100}) {
                scene.setLiquidGlassTransparency(transparency / 100.0f);
                const QImage frame = scene.grabFramebuffer();
                QImage composite = fixture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QPainter painter(&composite);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(composite.rect(), frame);
                painter.end();
                QVERIFY(composite.save(QStringLiteral("artifacts/liquid-glass-wallpaper-%1-%2.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(transparency)));
            }
        }
        scene.hide();
        DesktopWidget clock(nullptr, DesktopWidget::CardKind::Clock, false, "glass-reference-clock", 7, true);
        DesktopWidget battery(nullptr, DesktopWidget::CardKind::Battery, false, "glass-reference-battery", 1, true);
        battery.m_hasBattery = true;
        battery.m_batteryLevel = 80;
        battery.m_connectedDevices = {{QStringLiteral("Mouse"), 36, 1}};
        for (bool dark : {false, true}) {
            for (int transparency : {0, 100}) {
                QImage composite = fixture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QPainter painter(&composite);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                for (DesktopWidget* card : {&clock, &battery}) {
                    const QPoint position = cardPosition + QPoint(0, card == &battery ? cardSize.height() + gap : 0);
                    const QRect bounds(position, cardSize);
                    const qreal cardDpr = card->devicePixelRatioF();
                    card->m_widgetScale = 1.0 / cardDpr;
                    card->setDesktopCaptureEnabled(false);
                    card->setGlassRadius(52.0 / cardDpr);
                    card->setFixedSize((QSizeF(cardSize) / cardDpr).toSize());
                    card->setRenderScale(1.25f);
                    card->setBackgroundImage(fixture.copy(bounds));
                    card->setDarkModeEnabled(dark);
                    card->setLiquidGlassTransparency(transparency / 100.0f);
                    card->show();
                    QVERIFY(QTest::qWaitForWindowExposed(card));
                    card->m_previewOnly = false;
                    painter.drawImage(bounds, card->grabFramebuffer());
                    card->m_previewOnly = true;
                    card->hide();
                }
                painter.end();
                QVERIFY(composite.save(QStringLiteral("artifacts/liquid-glass-cards-%1-%2.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(transparency)));
            }
        }
    }

    void opticalGlassKeepsCenterStableAndBendsOnlyRim() {
        PipelineProbe scene;
        scene.setNoiseAmount(0);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        for (QSize size : {QSize(240, 160), QSize(672, 328), QSize(360, 440)}) {
            scene.resize(size);
            scene.m_objects.clear();
            scene.addGlassObject(QPointF(), size);
            scene.setGlassObjectCornerRadius(0, qMin(size.width(), size.height()) * .16);
            const qreal dpr = scene.devicePixelRatioF();
            QImage background(size * dpr, QImage::Format_RGB32);
            for (int y = 0; y < background.height(); ++y)
                for (int x = 0; x < background.width(); ++x)
                    background.setPixel(x, y, qRgb(30 + 200 * x / background.width(),
                        30 + 200 * y / background.height(), (int(x / dpr) / 8) % 2 ? 220 : 40));
            scene.setBackgroundImage(background);
            for (float quality : {.6f, .8f, 1.f, 1.25f, 1.5f}) {
                scene.setRenderScale(quality);
                scene.setRefractionPower(0);
                scene.setBlurRadius(0);
                const QImage clear = scene.grabFramebuffer();
                scene.setBlurRadius(LiquidGlassStyle::kBlurRadius);
                const QImage frosted = scene.grabFramebuffer();
                scene.setRefractionPower(LiquidGlassStyle::kRefractionPower);
                const QImage optical = scene.grabFramebuffer();
                const int cx = optical.width() / 2, cy = optical.height() / 2;
                const int rimX = qRound(qMin(optical.width(), optical.height()) * .02);
                const int rimY = rimX;
                // 红绿通道编码背景坐标，检测边缘向内折射和中心位置保持。
                QVERIFY(optical.pixelColor(rimX, cy).red() > expectedGlassColor(clear.pixelColor(rimX, cy)).red() + 7);
                QVERIFY(optical.pixelColor(cx, rimY).green() > expectedGlassColor(clear.pixelColor(cx, rimY)).green() + 7);
                QVERIFY(qAbs(optical.pixelColor(cx, cy).red() - expectedGlassColor(frosted.pixelColor(cx, cy)).red()) <= 2);
                QVERIFY(qAbs(optical.pixelColor(cx, cy).green() - expectedGlassColor(frosted.pixelColor(cx, cy)).green()) <= 2);
                qint64 centerDelta = 0, frostedError = 0;
                for (int y = cy - optical.height() / 10; y < cy + optical.height() / 10; ++y)
                    for (int x = cx - optical.width() / 10; x < cx + optical.width() / 10; ++x) {
                        const int detail = qBlue(clear.pixel(x, y));
                        centerDelta += qAbs(qBlue(optical.pixel(x, y)) - expectedGlassColor(frosted.pixelColor(x, y)).blue());
                        frostedError += qAbs(qBlue(frosted.pixel(x, y)) - detail);
                    }
                QVERIFY2(frostedError > 100, "The glass did not soften the background");
                QVERIFY2(centerDelta < frostedError * .05,
                         "Refraction spread into the flat center of the glass");
                QVERIFY(optical.save(QStringLiteral("artifacts/optical-glass-%1x%2-%3.png")
                    .arg(size.width()).arg(size.height()).arg(quality)));
            }
        }
    }

    void specializedBlurMatchesFallbackAndBoundsCache() {
        PipelineProbe scene;
        scene.resize(240, 180);
        scene.setNoiseAmount(0);
        scene.addGlassObject(QPointF(0, 0), QSizeF(240, 180));
        scene.setGlassObjectCornerRadius(0, 24);
        QImage pattern(360, 270, QImage::Format_RGB32);
        for (int y = 0; y < pattern.height(); ++y)
            for (int x = 0; x < pattern.width(); ++x)
                pattern.setPixel(x, y, qRgb((x * 13) % 256, (y * 7) % 256, (x * y) % 256));
        scene.setBackgroundImage(pattern);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        for (float quality : {.6f, .8f, 1.f, 1.25f, 1.5f}) {
            scene.setRenderScale(quality);
            for (float radius : {0.f, 2.f, 8.f, 30.f}) {
                scene.setBlurRadius(radius);
                const QImage specialized = scene.grabFramebuffer();
                const int count = int(scene.m_blurKernelSamples.size());
                QCOMPARE(bool(scene.m_blurPrograms.object(count)), count >= 16);
                QVERIFY(scene.m_blurPrograms.size() <= 4);
                scene.makeCurrent();
                scene.m_blurPrograms.remove(count);
                scene.m_uploadedKernelProgram = nullptr;
                // 模拟驱动拒绝变体编译，确认完整高斯采样的回退路径保持画面。
                scene.m_failedBlurPrograms.insert(count);
                scene.m_blurCacheDirty = true;
                scene.doneCurrent();
                const QImage fallback = scene.grabFramebuffer();
                QCOMPARE(specialized, fallback);
                QVERIFY(!scene.m_blurPrograms.object(count));
                scene.m_failedBlurPrograms.remove(count);
            }
        }
        scene.hide();
        scene.makeCurrent();
        scene.cleanupGL();
        QVERIFY(scene.m_blurPrograms.isEmpty());
        QVERIFY(scene.m_failedBlurPrograms.isEmpty());
    }

    void largePanelRestrainsRefractionAndKeepsPreviewCardsReadable() {
        PipelineProbe scene;
        scene.resize(1000, 700);
        scene.setNoiseAmount(0);
        scene.setBlurRadius(0);
        scene.addGlassObject(QPointF(), scene.size());
        scene.setGlassObjectCornerRadius(0, 26);
        QImage background(1500, 1050, QImage::Format_RGB32);
        for (int y = 0; y < background.height(); ++y)
            for (int x = 0; x < background.width(); ++x)
                background.setPixel(x, y, qRgb(30 + 200*x/background.width(),
                                               30 + 200*y/background.height(), 80));
        scene.setBackgroundImage(background);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        for (float quality : {.6f, 1.f, 1.5f}) {
            scene.setRenderScale(quality);
            scene.setRefractionPower(0);
            const QImage clear = scene.grabFramebuffer();
            scene.setRefractionPower(LiquidGlassStyle::kRefractionPower);
            const QImage glass = scene.grabFramebuffer();
            const int x = qRound(8 * scene.devicePixelRatioF());
            const int cx = glass.width()/2, cy = glass.height()/2;
            // 大面板边缘只允许小幅折射，不把背景压缩成大面积的波纹。
            QVERIFY(qAbs(glass.pixelColor(x, cy).red() - expectedGlassColor(clear.pixelColor(x, cy)).red()) <= 5);
            QVERIFY(qAbs(glass.pixelColor(cx, x).green() - expectedGlassColor(clear.pixelColor(cx, x)).green()) <= 5);
        }
        for (auto kind : {DesktopWidget::CardKind::Battery, DesktopWidget::CardKind::Weather,
                          DesktopWidget::CardKind::Clock, DesktopWidget::CardKind::Dictionary}) {
            const QImage preview = DesktopWidget::renderPreview(kind, 0, QSize(204, 128), 1.5);
            QCOMPARE(preview.pixelColor(0, 0).alpha(), 0);
            const QColor surface = preview.pixelColor(preview.width()/2, qRound(4 * 1.5));
            QVERIFY2(surface.alpha() >= 240, "The gallery preview lost its independent card surface");
        }
    }

    void renderingPipelineParityAndTiming() {
        const QString output = qEnvironmentVariable("WIDGET_PIPELINE_OUTPUT");
        if (output.isEmpty())
            QSKIP("Set WIDGET_PIPELINE_OUTPUT to capture a rendering baseline or comparison");
        QVERIFY(QDir().mkpath(output));
        PipelineProbe scene;
        scene.resize(400, 310);
        scene.setBlurRadius(8);
        scene.addGlassObject(QPointF(0, 0), QSizeF(400, 310));
        scene.setGlassObjectCornerRadius(0, 34);
        QImage background(600, 465, QImage::Format_RGB32);
        for (int y = 0; y < background.height(); ++y)
            for (int x = 0; x < background.width(); ++x)
                background.setPixel(x, y, qRgb((x * 7 + y) % 256, (y * 3) % 256, (x + y * 5) % 256));
        scene.setBackgroundImage(background);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        for (bool dark : {false, true}) {
        scene.setDarkModeEnabled(dark);
        for (float quality : {.6f, .8f, 1.f, 1.25f, 1.5f}) {
            scene.setRenderScale(quality);
            for (int mode = 0; mode < 4; ++mode) {
                scene.withText = mode >= 2;
                const QString name = QStringLiteral("pipeline-%1-%2-%3").arg(dark).arg(quality).arg(mode);
                scene.makeCurrent();
                auto* gl = scene.context()->extraFunctions();
                QList<double> durations;
                // 每次完成 GPU 工作再计时；模式一强制背景变化，其他模式复用模糊缓存。
                for (int frame = 0; frame < 58; ++frame) {
                    if (mode == 1)
                        scene.m_blurCacheDirty = true;
                    if (mode == 3) {
                        scene.m_bgDirty = true;
                        scene.m_blurCacheDirty = true;
                    }
                    QElapsedTimer timer;
                    timer.start();
                    scene.paintGL();
                    gl->glFinish();
                    if (frame >= 10)
                        durations.append(timer.nsecsElapsed() / 1e6);
                }
                scene.doneCurrent();
                std::sort(durations.begin(), durations.end());
                qInfo() << name << "DPR" << scene.devicePixelRatioF()
                        << "median_ms" << durations[durations.size() / 2]
                        << "p95_ms" << durations[qFloor(durations.size() * .95)];
                const QImage frame = scene.grabFramebuffer().convertToFormat(QImage::Format_RGBA8888);
                QVERIFY(frame.save(output + '/' + name + ".png"));
                const QString baselinePath = qEnvironmentVariable("WIDGET_PIPELINE_BASELINE");
                if (!baselinePath.isEmpty()) {
                    const QImage baseline = QImage(baselinePath + '/' + name + ".png")
                        .convertToFormat(QImage::Format_RGBA8888);
                    QCOMPARE(frame.size(), baseline.size());
                    int maxDelta = 0;
                    qint64 totalDelta = 0;
                    for (int y = 0; y < frame.height(); ++y)
                        for (int x = 0; x < frame.width() * 4; ++x) {
                            const int delta = qAbs(int(frame.constScanLine(y)[x]) - baseline.constScanLine(y)[x]);
                            maxDelta = qMax(maxDelta, delta);
                            totalDelta += delta;
                        }
                    qInfo() << name << "max_channel_delta" << maxDelta
                            << "mean_channel_delta" << totalDelta / double(frame.sizeInBytes());
                    // 保留原有字体混合顺序，所有路径均要求逐像素一致。
                    QVERIFY2(maxDelta == 0, qPrintable(name));
                }
            }
        }
        }
        qint64 retainedGlyphBytes = 0;
        for (const QString& key : scene.m_textRenderer.m_masks.keys())
            retainedGlyphBytes += scene.m_textRenderer.m_masks.object(key)->pixels.sizeInBytes();
        qInfo() << "uploaded_glyph_cpu_bytes" << retainedGlyphBytes;

        WidgetLibraryDialog gallery;
        for (float quality : {.6f, .8f, 1.f, 1.25f, 1.5f}) {
            const qreal scale = gallery.devicePixelRatioF() * quality;
            const QSize size(qRound(gallery.width() * scale), qRound(gallery.height() * scale));
            QImage a(size, QImage::Format_RGB32), b(size, QImage::Format_RGB32);
            a.fill(QColor(42, 78, 110));
            b.fill(QColor(82, 118, 150));
            gallery.m_backdropCaptureRect = gallery.geometry();
            QList<double> durations;
            for (int frame = 0; frame < 58; ++frame) {
                gallery.m_backdropCanvas = frame % 2 ? a : b;
                gallery.m_lastBackdropGeometry = {};
                QElapsedTimer timer;
                timer.start();
                gallery.updateBackdropFrame();
                if (frame >= 10) durations.append(timer.nsecsElapsed() / 1e6);
            }
            std::sort(durations.begin(), durations.end());
            const QString name = QStringLiteral("gallery-cpu-%1").arg(quality);
            qInfo() << name << "median_ms" << durations[durations.size() / 2]
                    << "p95_ms" << durations[qFloor(durations.size() * .95)];
            const QImage frame = gallery.m_lastBackdropImage.convertToFormat(QImage::Format_RGBA8888);
            QVERIFY(frame.save(output + '/' + name + ".png"));
            const QString baseline = qEnvironmentVariable("WIDGET_PIPELINE_BASELINE");
            if (!baseline.isEmpty())
                QCOMPARE(frame, QImage(baseline + '/' + name + ".png").convertToFormat(QImage::Format_RGBA8888));
        }
#ifdef Q_OS_WIN
        PROCESS_MEMORY_COUNTERS_EX memory{};
        memory.cb = sizeof(memory);
        QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
        qInfo() << "process_private_bytes" << quint64(memory.PrivateUsage)
                << "process_working_set_bytes" << quint64(memory.WorkingSetSize);
#endif
    }

    void initTestCase() {
        // 复制到临时目录的原生测试进程也须能找到部署的 Qt DLL 和平台插件。
        qputenv("PATH", QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toLocal8Bit() + ';' + qgetenv("PATH"));
        qputenv("QT_PLUGIN_PATH", QCoreApplication::applicationDirPath().toLocal8Bit());
        qputenv("QT_QPA_PLATFORM_PLUGIN_PATH", QDir(QCoreApplication::applicationDirPath()).filePath("platforms").toLocal8Bit());
        QVERIFY(QDir().mkpath("material-analysis"));
        QCoreApplication::setOrganizationName("macdowsOS-regression");
        QCoreApplication::setApplicationName(qEnvironmentVariable("WIDGET_REGRESSION_APP_NAME", "widget-regression"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(!DesktopWidget::pingFangFontFamily().isEmpty());
        // 回归测试不访问真实的天气或词典服务。
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 9));
        QDir().mkpath("artifacts");
        LiquidGlassMenu::installApplicationMenus();
        WindowTransitions::install();
        MacUi::install();
    }

    void init() {
        DesktopWidget::shutdown(); // Application-owned services must not cross test cases.
        qApp->setProperty("windowMotionDisabled", true);
        qApp->setProperty("desktopReduceMotion", false);
        qApp->setProperty("desktopAccent", {});
        AppSettings::discardPendingWrites();
        // 每个测试独立清理显示与交互设置，避免鼠标穿透或实时模式影响后续用例。
        QSettings().clear();
        QFile::remove(AppSettings::filePath());
        QFile::remove(CustomWidgets::catalogPath());
        DesktopWidget::setGlobalFontSmoothing(4);
        QFile::remove(AppSettings::filePath());
        ShellPreferences::instance()->reload();
    }

    void dictionaryPhoneticShapingKeepsExistingBoundsAndCoverage() {
        const QStringList samples = {QStringLiteral("/ˌserənˈdɪpəti/"),
            QStringLiteral("/ˈwɜːd/"), QStringLiteral("/ˈkæt/"), QStringLiteral("/ˈtʃeɪndʒ/"),
            QStringLiteral("/ˈɪnˌfɪnɪt/"), QStringLiteral("/əˈbaʊt/"), QStringLiteral("/ˈã/"),
            QStringLiteral("/ˈwɜːd ðə θɪŋ ʃʊd tʃeɪndʒ/"), QStringLiteral("每日单词 123 /abc/")};
        for (int level : {0, 2, 4, 5}) {
            DesktopWidget::setGlobalFontSmoothing(level);
            for (int points : {13, 18}) {
                for (qreal dpr : {1., 1.5, 2.}) {
                    QFont font = AppFonts::displayFont(points);
                    font.setPointSizeF(points*dpr);
                    for (const auto& text : samples) {
                        // The optimized path runs first so the baseline cannot prime it.
                        const QRectF actual = ClearTypeText::phoneticBounds(font, text);
                        QPoint actualOffset, expectedOffset;
                        const QImage actualMask = ClearTypeText::coverage(font, text, &actualOffset, true);
                        const QRectF expected = QFontMetricsF(font).tightBoundingRect(text);
                        const QImage expectedMask = ClearTypeText::coverage(font, text, &expectedOffset);
                        if (actualOffset != expectedOffset || actualMask != expectedMask) {
                            actualMask.save("artifacts/phonetic-mask-new.png");
                            expectedMask.save("artifacts/phonetic-mask-legacy.png");
                        }
                        QCOMPARE(actualOffset, expectedOffset);
                        QCOMPARE(actualMask, expectedMask);
                        // Vertical positioning uses the primary font ascent/descent.
                        // Only the horizontal ink bounds determine left/center fitting.
                        QCOMPARE(actual.left(), expected.left());
                        QCOMPARE(actual.width(), expected.width());
                    }
                }
            }
        }
        DesktopWidget::setGlobalFontSmoothing(4);
    }

    void macTextUsesGrayscaleCoverageAndRestoresGlPainter() {
        DesktopWidget::setGlobalFontSmoothing(4);
        for (qreal scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
            QFont font(DesktopWidget::pingFangFontFamily());
            font.setPixelSize(qRound(19 * scale));
            DesktopWidget::applyFontSmoothing(font);
            const QImage mask = ClearTypeText::coverage(font, QStringLiteral("清晰 Aa 123"));
            QVERIFY(!mask.isNull());
            int coloredPixels = 0, partial = 0;
            for (int y = 0; y < mask.height(); ++y)
                for (int x = 0; x < mask.width(); ++x) {
                    const QColor pixel = mask.pixelColor(x, y);
                    if (pixel.red() != pixel.green() || pixel.green() != pixel.blue())
                        ++coloredPixels;
                    partial += pixel.red() > 0 && pixel.red() < 255;
                }
            QCOMPARE(coloredPixels, 0);
            QVERIFY(partial > 20);
            QCOMPARE(mask.format(), QImage::Format_Grayscale8);
        }
        ClearTypeGlass glass;
        glass.setGlassRenderingEnabled(false);
        glass.setDesktopCaptureEnabled(false);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage clear = glass.grabFramebuffer();
        const qreal dpr = glass.devicePixelRatioF();
        QCOMPARE(clear.pixelColor(qRound(60*dpr), qRound(100*dpr)), QColor(Qt::red));
        int coloredPixels = 0;
        for (int y = qRound(20*dpr); y < qRound(60*dpr); ++y)
            for (int x = 0; x < clear.width(); ++x) {
                const QColor pixel = clear.pixelColor(x,y);
                if (pixel.red() != pixel.green() || pixel.green() != pixel.blue())
                    ++coloredPixels;
            }
        QCOMPARE(coloredPixels, 0);
        DesktopWidget::setGlobalFontSmoothing(3);
        const QImage gray = glass.grabFramebuffer();
        QCOMPARE(clear, gray); // Legacy nonzero profiles now share macOS grayscale.
        QVERIFY(clear.save("artifacts/macos-native.png"));
        QVERIFY(gray.save("artifacts/grayscale-native.png"));
    }

    void dictionaryPhoneticCpuGlAndProxyMatchLegacy() {
        for (int quality : {0, 4}) {
            DesktopWidget::setGlobalFontSmoothing(quality);
            for (bool clipped : {false, true}) {
                ClearTypeGlass glass;
                glass.sample = QStringLiteral("/ˌserənˈdɪpəti/");
                glass.phonetic = true;
                glass.complexClip = clipped;
                glass.setGlassRenderingEnabled(false);
                glass.setDesktopCaptureEnabled(false);
                glass.show();
                QVERIFY(QTest::qWaitForWindowExposed(&glass));
                const QImage optimized = glass.grabFramebuffer();
                glass.phonetic = false;
                glass.update();
                QCOMPARE(glass.grabFramebuffer(), optimized);
                const auto raster = [&](bool phonetic, bool proxy) {
                    QImage image(optimized.size(), QImage::Format_ARGB32_Premultiplied);
                    image.setDevicePixelRatio(glass.devicePixelRatioF());
                    image.fill(Qt::transparent);
                    QPainter painter(&image);
                    glass.phonetic = phonetic;
                    if (proxy) {
                        AppText::PaintDevice device(painter);
                        QPainter nested(&device);
                        glass.paintOverlay(nested);
                    } else glass.paintOverlay(painter);
                    painter.end();
                    return image;
                };
                const QImage cpu = raster(false, false);
                QCOMPARE(raster(true, false), cpu);
                QCOMPARE(raster(true, true), cpu);
            }
        }
        DesktopWidget::setGlobalFontSmoothing(4);
    }

    void unifiedTextMatchesNativeImageAndGlCoverage() {
        DesktopWidget::setGlobalFontSmoothing(4);
        ClearTypeGlass glass;
        glass.setGlassRenderingEnabled(false);
        glass.setDesktopCaptureEnabled(false);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage gl = glass.grabFramebuffer().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const qreal dpr = glass.devicePixelRatioF();
        QImage cpu(gl.size(), QImage::Format_ARGB32_Premultiplied);
        cpu.setDevicePixelRatio(dpr);
        cpu.fill(Qt::transparent);
        QPainter painter(&cpu);
        painter.setRenderHint(QPainter::Antialiasing);
        glass.paintOverlay(painter);
        painter.end();
        QVERIFY(gl.save("artifacts/unified-text-gl.png"));
        QVERIFY(cpu.save("artifacts/unified-text-cpu.png"));
        int maximum = 0;
        // 只逐像素比较完整文字区域；下方红条的绘制恢复由独立检查覆盖。
        for (int y = 0; y < qRound(90 * dpr); ++y)
            for (int x = 0; x < gl.width(); ++x) {
                const QColor a = gl.pixelColor(x, y), b = cpu.pixelColor(x, y);
                maximum = qMax(maximum, qMax(qAbs(a.red() - b.red()), qMax(qAbs(a.green() - b.green()), qAbs(a.blue() - b.blue()))));
                QCOMPARE(a.alpha(), b.alpha());
            }
        QVERIFY2(maximum <= 1, qPrintable(QStringLiteral("CPU/GL native glyph difference: %1").arg(maximum)));
        PipelineProbe colored;
        colored.withText = true;
        colored.setGlassRenderingEnabled(false);
        colored.show();
        QVERIFY(QTest::qWaitForWindowExposed(&colored));
        const QImage reference = colored.grabFramebuffer().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage actual(reference.size(), reference.format());
        actual.setDevicePixelRatio(colored.devicePixelRatioF());
        actual.fill(Qt::transparent);
        QPainter raster(&actual);
        raster.setRenderHint(QPainter::Antialiasing);
        colored.paintOverlay(raster);
        raster.end();
        maximum = 0;
        for (int y = 0; y < qRound(270 * colored.devicePixelRatioF()); ++y) {
            const auto* a = reinterpret_cast<const QRgb*>(reference.constScanLine(y));
            const auto* b = reinterpret_cast<const QRgb*>(actual.constScanLine(y));
            for (int x = 0; x < reference.width(); ++x) {
                maximum = qMax(maximum, qMax(qAbs(qRed(a[x]) - qRed(b[x])),
                    qMax(qAbs(qGreen(a[x]) - qGreen(b[x])), qAbs(qBlue(a[x]) - qBlue(b[x])))));
                QVERIFY(qAbs(qAlpha(a[x]) - qAlpha(b[x])) <= 1);
            }
        }
        QVERIFY2(maximum <= 1, qPrintable(QStringLiteral("CPU/GL translucent glyph difference: %1").arg(maximum)));
        for (const QString& key : colored.m_textRenderer.m_masks.keys()) {
            const auto* mask = colored.m_textRenderer.m_masks.object(key);
            QVERIFY(mask->texture != 0);
            QVERIFY(mask->pixels.isNull());
            QVERIFY(!mask->size.isEmpty());
        }
    }

    void galleryBackdropSharesFullFramesAndPreservesEdgePixels() {
        WidgetLibraryDialog gallery;
        for (qreal scale : {.6, .8, 1., 1.25, 1.5}) {
            for (const QPoint shift : {QPoint(), QPoint(2, 3), QPoint(-2, -3)}) {
                const QRect area = gallery.geometry().translated(shift);
                QImage canvas(QSize(qRound(area.width() * scale), qRound(area.height() * scale)), QImage::Format_RGB32);
                for (int y = 0; y < canvas.height(); ++y) {
                    auto* row = reinterpret_cast<QRgb*>(canvas.scanLine(y));
                    for (int x = 0; x < canvas.width(); ++x)
                        row[x] = qRgb(x % 256, y % 256, (x + y) % 256);
                }
                gallery.m_backdropCanvas = canvas;
                gallery.m_backdropCaptureRect = area;
                gallery.m_lastBackdropGeometry = {};
                gallery.updateBackdropFrame();
                const QImage actual = gallery.m_lastBackdropImage;
                QVERIFY(!actual.isNull());
                if (shift.isNull()) {
                    QCOMPARE(actual.constBits(), canvas.constBits());
                    QCOMPARE(actual, canvas);
                } else {
                    // 边缘缺列继续延展最近像素，平移时不误用共享整帧分支。
                    const qreal sx = canvas.width() / qreal(area.width());
                    const qreal sy = canvas.height() / qreal(area.height());
                    for (const QPoint sample : {QPoint(actual.width()/2, 0), QPoint(0, actual.height()/2),
                                               QPoint(actual.width()-1, actual.height()/2), QPoint(actual.width()/2, actual.height()-1)}) {
                        const int x = qBound(0, sample.x() - qRound(shift.x()*sx), canvas.width()-1);
                        const int y = qBound(0, sample.y() - qRound(shift.y()*sy), canvas.height()-1);
                        QCOMPARE(actual.pixelColor(sample), canvas.pixelColor(x, y));
                    }
                }
            }
        }
    }

    void globalControlsUseSharedNativeGlyphPipeline() {
        QLabel label(QStringLiteral("添加小组件\n原生字体"));
        QPushButton button(QStringLiteral("完成"));
        QCheckBox check(QStringLiteral("每年重复"));
        QComboBox combo;
        combo.addItem(QStringLiteral("暗色模式"));
        for (QWidget* control : QList<QWidget*>{&label, &button, &check, &combo}) {
            control->resize(240, 80);
            control->ensurePolished();
            QImage image(control->size() * control->devicePixelRatioF(), QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(control->devicePixelRatioF());
            image.fill(QColor(24, 35, 45));
            const quint64 before = ClearTypeText::rasterDrawCount();
            control->render(&image);
            QVERIFY2(ClearTypeText::rasterDrawCount() > before, control->metaObject()->className());
        }
        WidgetLibraryDialog gallery;
        gallery.ensurePolished();
        const quint64 before = ClearTypeText::rasterDrawCount();
        gallery.m_navButtons.first()->grab();
        QVERIFY(ClearTypeText::rasterDrawCount() > before);
    }

    void customTextCoversEditorsSelectionsAndRichDocuments() {
        DesktopWidget::setGlobalFontSmoothing(4);
        AppText::LineEdit line(QStringLiteral("中文 Aa office 123"));
        QPlainTextEdit plain(QStringLiteral("编辑器 中文 Aa\n第二行 office"));
        QTextBrowser rich;
        rich.setHtml(QStringLiteral("<b>更新日志</b><p>中文 <a href='https://example.com'>链接</a> Aa</p>"));
        QListWidget list;
        list.addItem(QStringLiteral("列表项目 中文 Aa"));
        AppText::Label label(QStringLiteral("<b>富文本 中文</b><br>office Aa"));
        AppText::SpinBox number;
        number.setValue(42);
        for (QWidget* widget : QList<QWidget*>{&line, &plain, &rich, &list, &label, &number}) {
            widget->resize(380, 110);
            widget->ensurePolished();
            const quint64 before = ClearTypeText::rasterDrawCount();
            const QImage image = widget->grab().toImage();
            QVERIFY2(ClearTypeText::rasterDrawCount() > before, widget->metaObject()->className());
            QVERIFY(!image.isNull());
            QCOMPARE(widget->font().family(), AppFonts::family());
        }
        line.show();
        line.setFocus();
        line.selectAll();
        QTest::keyClicks(&line, "replacement");
        QCOMPARE(line.text(), QStringLiteral("replacement"));
        QTest::keyClick(&line, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(line.text(), QStringLiteral("中文 Aa office 123"));
        QInputMethodEvent composing(QStringLiteral("拼音"), {});
        QApplication::sendEvent(&line, &composing);
        const quint64 before = ClearTypeText::rasterDrawCount();
        QVERIFY(!line.grab().isNull());
        QVERIFY(ClearTypeText::rasterDrawCount() > before);
        QInputMethodEvent committed;
        committed.setCommitString(QStringLiteral("输入"));
        QApplication::sendEvent(&line, &committed);
        QVERIFY(line.text().contains(QStringLiteral("输入")));
        plain.selectAll();
        const auto selection = plain.grab();
        QVERIFY(!selection.isNull());
        QVERIFY(selection.save("artifacts/custom-text-editor-selection.png"));
    }

    void customTextEnforcesPingFangAndHandlesTransforms() {
        DesktopWidget::setGlobalFontSmoothing(4);
        QFont requested(QStringLiteral("Arial"));
        requested.setPixelSize(27);
        QFont expected(requested);
        expected.setFamily(AppFonts::family());
        QCOMPARE(ClearTypeText::coverage(requested, QStringLiteral("苹方 office 123")),
                 ClearTypeText::coverage(expected, QStringLiteral("苹方 office 123")));
        QImage image(400, 200, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setFont(requested);
        painter.setClipRect(QRect(30, 20, 300, 140));
        painter.translate(70, 70);
        painter.rotate(12);
        painter.scale(1.3, .85);
        QLinearGradient gradient(0, 0, 240, 0);
        gradient.setColorAt(0, Qt::white); gradient.setColorAt(1, Qt::blue);
        painter.setPen(QPen(QBrush(gradient), 1));
        QVERIFY(ClearTypeText::draw(painter, QPointF(), QStringLiteral("自研文字 office 123")));
        painter.end();
        int painted = 0, partial = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const int alpha = qAlpha(image.pixel(x, y));
                if (!QRect(30, 20, 300, 140).contains(x, y)) QCOMPARE(alpha, 0);
                painted += alpha > 0;
                partial += alpha > 0 && alpha < 255;
            }
        QVERIFY(painted > 200 && partial > 100);
        QVERIFY(image.save("artifacts/custom-text-transformed.png"));
    }

    void textAdapterScansAtFinalDeviceResolution() {
        const QFont font = AppFonts::displayFont(14);
        for (qreal dpr : {1., 1.25, 1.5, 2.}) {
            QImage expected(640, 160, QImage::Format_ARGB32_Premultiplied);
            expected.setDevicePixelRatio(dpr);
            expected.fill(Qt::transparent);
            const auto prepare = [](QPainter& painter) {
                painter.translate(7.25, 11.5);
                painter.scale(.9, .9);
            };
            QPainter direct(&expected);
            prepare(direct);
            direct.setFont(font); direct.setPen(Qt::white);
            direct.translate(3.5, 4.25); direct.scale(1.1, 1.1);
            ClearTypeText::draw(direct, QPointF(8.25, 40.25), QStringLiteral("苹方设备像素"));
            direct.end();
            for (bool nativeOperation : {false, true}) {
                QImage actual(expected.size(), expected.format());
                actual.setDevicePixelRatio(dpr); actual.fill(Qt::transparent);
                QPainter destination(&actual);
                prepare(destination);
                {
                    AppText::PaintDevice device(destination);
                    QPainter adapted(&device);
                    adapted.setFont(font); adapted.setPen(Qt::white);
                    adapted.translate(3.5, 4.25); adapted.scale(1.1, 1.1);
                    if (nativeOperation) adapted.drawText(QPointF(8.25, 40.25), QStringLiteral("苹方设备像素"));
                    else ClearTypeText::draw(adapted, QPointF(8.25, 40.25), QStringLiteral("苹方设备像素"));
                }
                destination.end();
                if (actual != expected) {
                    actual.save("artifacts/text-adapter-actual.png");
                    expected.save("artifacts/text-adapter-expected.png");
                    qInfo() << "Adapter mismatch DPR/native operation:" << dpr << nativeOperation;
                }
                QCOMPARE(actual, expected);
            }
        }
    }

    void musicLeavesLiquidGlassBackgroundVisible() {
        DesktopWidget music(nullptr, DesktopWidget::CardKind::Music, false, "glass-music", 1, true);
        music.setAnimationEnabled(false);
        QImage background(music.size(), QImage::Format_RGB32);
        background.fill(QColor(190, 40, 35));
        music.setBackgroundImage(background);
        music.show();
        QVERIFY(QTest::qWaitForWindowExposed(&music));
        const qreal dpr = music.devicePixelRatioF();
        const QPoint sample(qRound(music.width() * .65 * dpr), qRound(music.height() * .95 * dpr));
        const QColor red = music.grabFramebuffer().pixelColor(sample);
        background.fill(QColor(30, 60, 190));
        music.setBackgroundImage(background);
        const QColor blue = music.grabFramebuffer().pixelColor(sample);
        QVERIFY(red.red() > blue.red() + 60);
        QVERIFY(blue.blue() > red.blue() + 60);
        music.setDarkModeEnabled(true);
        const QColor dark = music.grabFramebuffer().pixelColor(sample);
        QVERIFY(qGray(dark.rgb()) < qGray(blue.rgb()));
    }

    void previewDoesNotStartServicesOrCreateConfiguration() {
        const auto services = qApp->findChildren<SystemMediaSession*>().size();
        for (auto kind : {DesktopWidget::CardKind::Battery, DesktopWidget::CardKind::Weather,
                          DesktopWidget::CardKind::Clock, DesktopWidget::CardKind::Dictionary,
                          DesktopWidget::CardKind::Music, DesktopWidget::CardKind::Countdown}) {
            const QImage image = DesktopWidget::renderPreview(kind, 0, QSize(328,328), 1.5);
            QVERIFY(!image.isNull());
            QVERIFY(!QFile::exists(AppSettings::filePath()));
        }
        QCOMPARE(qApp->findChildren<SystemMediaSession*>().size(), services);
    }

    void scalePreviewAnimatesWithoutBlockingControls() {
        FirstRunWizard wizard;
        wizard.setDesktopCaptureEnabled(false);
        wizard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        QTest::qWait(450);
        wizard.findChild<QPushButton*>("continueButton")->click();
        auto* actual = wizard.findChild<QWidget*>("actualSizePreview");
        auto* slider = wizard.findChild<QSlider*>("scaleSlider");
        QVERIFY(actual && slider);
        QTRY_VERIFY(actual->isVisible());
        slider->setValue(40);
        QTRY_COMPARE(actual->width(), 131);
        slider->setValue(200);
        QTest::qWait(35);
        QVERIFY(actual->width() > 131 && actual->width() < 656);
        QTRY_COMPARE_WITH_TIMEOUT(actual->width(), 656, 1000);
        const QRect controls = wizard.frameGeometry().translated(-actual->pos());
        QVERIFY(!actual->mask().intersects(controls));
        const QSize stableSurface = wizard.size();
        QVector<qint64> intervals;
        QElapsedTimer clock;
        clock.start();
        QTimer driver;
        driver.setTimerType(Qt::PreciseTimer);
        driver.setInterval(16);
        int step = 0;
        connect(&driver, &QTimer::timeout, &wizard, [&] {
            intervals.append(clock.restart());
            slider->setValue(40 + (step++ * 7) % 161);
        });
        driver.start();
        QTest::qWait(1200);
        driver.stop();
        QCOMPARE(wizard.size(), stableSurface);
        QVERIFY(intervals.size() > 30);
        std::sort(intervals.begin(), intervals.end());
        const qint64 p95 = intervals.at(intervals.size() * 95 / 100);
        qInfo() << "连续缩放界面定时器 P95 间隔:" << p95 << "ms，DPR:" << wizard.devicePixelRatioF();
        QVERIFY2(p95 < 50, "Continuous scaling blocks the UI event loop");
        QVERIFY(!QFile::exists(AppSettings::filePath()));
    }

    void settingsAndWizardShareScaleSelector() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool checked = false;
        bool materialOptionsPresent = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog) return;
            auto* slider = dialog->findChild<QSlider*>("scaleSlider");
            auto* selector = slider ? dynamic_cast<ScaleSelector*>(slider->parentWidget()) : nullptr;
            if (selector) {
                materialOptionsPresent = dialog->findChild<QSpinBox*>("materialBlurIterations")
                    && dialog->findChild<QDoubleSpinBox*>("materialOpacity")
                    && dialog->findChild<QDoubleSpinBox*>("materialRefraction")
                    && dialog->findChild<QDoubleSpinBox*>("materialBlurRadius")
                    && dialog->findChild<QDoubleSpinBox*>("materialNoise")
                    && dialog->findChild<QSlider*>("liquidGlassTransparency")
                    && dialog->findChild<QPushButton*>("resetMaterial");
                slider->setValue(125);
                checked = selector->previewSize() == DesktopWidget::cardSize(
                    DesktopWidget::CardKind::Battery, 0, 1.25, dialog->screen()->availableGeometry());
                dialog->accept();
            } else dialog->reject();
        });
        widget.showSettingsDialog();
        QVERIFY(checked);
        QVERIFY(materialOptionsPresent);
        QCOMPARE(widget.m_widgetScale, 1.25);
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 1.25);
        QCOMPARE(widget.glassOpacity(), 1.0f);
        QVERIFY(!AppSettings().contains("appearance/blurStrength"));
        QVERIFY(!AppSettings().contains("appearance/opacity"));
    }

    void materialSettingsApplyImmediatelyAndSurviveEscape() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        QtGlassFlowScene other;
        other.setNoiseAmount(0.04f);
        bool previewed = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
            auto* opacity = dialog->findChild<QDoubleSpinBox*>("materialOpacity");
            auto* refraction = dialog->findChild<QDoubleSpinBox*>("materialRefraction");
            auto* blur = dialog->findChild<QDoubleSpinBox*>("materialBlurRadius");
            auto* iterations = dialog->findChild<QSpinBox*>("materialBlurIterations");
            auto* noise = dialog->findChild<QDoubleSpinBox*>("materialNoise");
            if (opacity && refraction && blur && iterations && noise) {
                opacity->setValue(60);
                refraction->setValue(2);
                blur->setValue(4);
                iterations->setValue(4);
                noise->setValue(0.025);
                const auto material = widget.materialParameters();
                previewed = material.opacity == 0.6f && material.refraction == 2.0f
                    && material.blurRadius == 4.0f && material.blurIterations == 4
                    && material.noise == 0.025f && other.glassOpacity() == 0.6f;
                QCOMPARE(AppSettings().value("material/opacity").toFloat(), 0.6f);
                QtGlassFlowScene openedWhileEditing;
                QCOMPARE(openedWhileEditing.materialParameters().noise, 0.025f);
            }
            QTest::keyClick(dialog, Qt::Key_Escape);
        });
        widget.showSettingsDialog();
        QVERIFY(previewed);
        QCOMPARE(widget.materialParameters().opacity, 0.6f);
        QCOMPARE(widget.materialParameters().refraction, 2.0f);
        QCOMPARE(widget.materialParameters().blurRadius, 4.0f);
        QCOMPARE(widget.materialParameters().blurIterations, 4);
        QCOMPARE(widget.materialParameters().noise, 0.025f);
        QCOMPARE(other.materialParameters().noise, 0.025f);
        QCOMPARE(AppSettings().value("material/opacity").toFloat(), 0.6f);
    }

    void liquidGlassTransparencySliderAppliesAndPersists() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        WidgetLibraryDialog gallery;
        bool tested = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            QVERIFY(dialog);
            auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto* slider = dialog->findChild<QSlider*>("liquidGlassTransparency");
            auto* style = dialog->findChild<QComboBox*>("materialStyle");
            QVERIFY(slider && style);
            QCOMPARE(slider->minimum(), 0);
            QCOMPARE(slider->maximum(), 1000);
            auto* materialPage = dialog->findChild<QPushButton*>("settingsNav2");
            QVERIFY(materialPage);
            materialPage->click();
            QVERIFY(slider->isVisible());
            slider->setFocus();
            QTest::keyClick(slider, Qt::Key_Home);
            QCOMPARE(widget.liquidGlassTransparency(), 0.0f);
            QCOMPARE(gallery.liquidGlassTransparency(), 0.0f);
            QCOMPARE(widget.glassOpacity(), 1.0f);
            style->setCurrentIndex(1);
            QVERIFY(!slider->isEnabled());
            style->setCurrentIndex(0);
            QVERIFY(slider->isEnabled());
            QCOMPARE(slider->value(), 0);
            slider->setValue(413);
            QCOMPARE(widget.liquidGlassTransparency(), 0.413f);
            QVERIFY(dialog->findChild<QPushButton*>("resetMaterial"));
            dialog->findChild<QPushButton*>("resetMaterial")->click();
            QCOMPARE(gallery.liquidGlassTransparency(), 1.0f);
            slider->setValue(413);
            tested = true;
        });
        widget.showSettingsDialog();
        QVERIFY(tested);
        const QtGlassFlowScene restored;
        QCOMPARE(restored.liquidGlassTransparency(), 0.413f);
    }

    void materialSettingsPersistAndResetToOriginalDefaults() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        bool edited = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog) return;
            auto* opacity = dialog->findChild<QDoubleSpinBox*>("materialOpacity");
            auto* blur = dialog->findChild<QDoubleSpinBox*>("materialBlurRadius");
            if (opacity && blur) {
                opacity->setValue(73);
                blur->setValue(3.5);
                edited = true;
                dialog->accept();
            } else dialog->reject();
        });
        widget.showSettingsDialog();
        QVERIFY(edited);
        QCOMPARE(AppSettings().value("material/opacity").toFloat(), 0.73f);
        QCOMPARE(AppSettings().value("material/blurRadius").toFloat(), 3.5f);
        QtGlassFlowScene restored;
        QCOMPARE(restored.materialParameters().opacity, 0.73f);
        QCOMPARE(restored.materialParameters().blurRadius, 3.5f);
        bool reset = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog) return;
            auto* button = dialog->findChild<QPushButton*>("resetMaterial");
            if (button) {
                button->click();
                reset = widget.glassOpacity() == 1.0f
                    && restored.materialParameters().blurRadius == LiquidGlassStyle::kBlurRadius;
                dialog->accept();
            } else dialog->reject();
        });
        widget.showSettingsDialog();
        QVERIFY(reset);
        QtGlassFlowScene defaults;
        QCOMPARE(defaults.materialParameters().opacity, 1.0f);
        QCOMPARE(defaults.materialParameters().refraction, LiquidGlassStyle::kRefractionPower);
        QCOMPARE(defaults.materialParameters().blurRadius, LiquidGlassStyle::kBlurRadius);
        QCOMPARE(defaults.materialParameters().blurIterations, LiquidGlassStyle::kBlurIterations);
        QCOMPARE(defaults.materialParameters().noise, LiquidGlassStyle::kNoiseAmount);
    }

    void ios18BlurStyleUsesFlatFrostMaterial() {
        // 样式编号写入设置后，新场景按样式取默认参数；液态玻璃的常量保持不变。
        AppSettings().setValue("material/style",
            LiquidGlassStyle::styleIndex(LiquidGlassStyle::Style::Ios18Blur));
        QtGlassFlowScene frosted;
        QCOMPARE(frosted.materialStyle(), LiquidGlassStyle::Style::Ios18Blur);
        const auto optics = LiquidGlassStyle::optics(LiquidGlassStyle::Style::Ios18Blur, false);
        QCOMPARE(frosted.m_blurRadius, optics.blurRadius);
        QCOMPARE(frosted.m_blurIterations, optics.blurIterations);
        QCOMPARE(frosted.m_frost, optics.frost);
        QCOMPARE(frosted.m_saturation, optics.saturation);
        QCOMPARE(frosted.m_hairline, optics.hairline);
        // iOS 18 材质没有折射透镜，因此边缘反光与曲面变形都不参与绘制。
        QCOMPARE(frosted.m_fPower, 0.0f);
        // 亮暗模式只改变洗色与描边强度，不影响可调参数。
        frosted.setDarkModeEnabled(true);
        QCOMPARE(frosted.m_frost,
            LiquidGlassStyle::optics(LiquidGlassStyle::Style::Ios18Blur, true).frost);
        // 切回液态玻璃还原原有的折射与模糊，且不再叠加洗色和描边。
        frosted.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        frosted.setMaterialParameters(
            QtGlassFlowScene::styleParameters(LiquidGlassStyle::Style::LiquidGlass, true));
        QCOMPARE(frosted.m_fPower, LiquidGlassStyle::kRefractionPower);
        QCOMPARE(frosted.m_blurRadius, LiquidGlassStyle::kBlurRadius);
        QCOMPARE(frosted.m_frost, 0.0f);
        QCOMPARE(frosted.m_hairline, 0.0f);
    }

    void materialStylePickerAppliesPresetToEverySurface() {
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        QtGlassFlowScene other;
        bool applied = false;
        QTimer::singleShot(0, &widget, [&] {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog) return;
            auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
            auto* style = dialog->findChild<QComboBox*>("materialStyle");
            auto* refraction = dialog->findChild<QDoubleSpinBox*>("materialRefraction");
            if (!style || !refraction) return;
            style->setCurrentIndex(style->findData(
                LiquidGlassStyle::styleIndex(LiquidGlassStyle::Style::Ios18Blur)));
            applied = widget.materialStyle() == LiquidGlassStyle::Style::Ios18Blur
                && other.materialStyle() == LiquidGlassStyle::Style::Ios18Blur
                && widget.materialParameters().refraction == 0.0f
                && !refraction->isEnabled();
            dialog->accept();
        });
        widget.showSettingsDialog();
        QVERIFY(applied);
        QCOMPARE(AppSettings().value("material/style").toInt(),
                 LiquidGlassStyle::styleIndex(LiquidGlassStyle::Style::Ios18Blur));
        // 新场景重新启动后沿用保存的样式。
        QtGlassFlowScene restored;
        QCOMPARE(restored.materialStyle(), LiquidGlassStyle::Style::Ios18Blur);
    }

    void glassHostsUseTheirOwnOpticalSurface() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Weather, false,
                           QStringLiteral("unified-glass"), 1, true);
        FirstRunWizard wizard;
        WidgetLibraryDialog library;
        QFont font(DesktopWidget::pingFangFontFamily());
        LiquidGlassMenu menu(font);
        menu.addGlassAction(QStringLiteral("统一液态玻璃"), LiquidGlassMenu::Icon::Add);
        menu.popup(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(80, 80));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto* menuSurface = menu.findChild<QtGlassFlowScene*>();
        QVERIFY(menuSurface);
        for (QtGlassFlowScene* surface : QList<QtGlassFlowScene*>{&card, &wizard, &library}) {
            QCOMPARE(surface->m_fPower, LiquidGlassStyle::kRefractionPower);
            QCOMPARE(surface->m_blurRadius, LiquidGlassStyle::kBlurRadius);
            QCOMPARE(surface->m_blurIterations, LiquidGlassStyle::kBlurIterations);
            QCOMPARE(surface->m_noiseAmount, LiquidGlassStyle::kNoiseAmount);
            QCOMPARE(surface->glassOpacity(), 1.0f);
            QCOMPARE(surface->m_objects.first().powerFactor, LiquidGlassStyle::kShapePower);
        }
        // 桌面与向导沿用统一光学响应；菜单使用参考图的独立深色磨砂。
        const QColor backdrop(205, 155, 95);
        const QColor materialColor(169, 127, 73);
        const auto setBackdrop = [&](QtGlassFlowScene& surface) {
            QImage background(surface.size() * surface.devicePixelRatioF(), QImage::Format_RGB32);
            background.fill(backdrop);
            surface.setBackgroundImage(background);
            surface.setNoiseAmount(0);
            surface.update();
        };
        QVERIFY(menuSurface->m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu);
        QCOMPARE(menuSurface->materialParameters().blurIterations, 2);
        QCOMPARE(menuSurface->glassOpacity(), 1.0f);
        QTRY_COMPARE(menuSurface->glassPresentationOpacity(), 1.0f);
        setBackdrop(*menuSurface);
        const QImage menuFrame = menuSurface->grabFramebuffer();
        const QColor menuPixel = menuFrame.pixelColor(menuFrame.width() * 4 / 5,
            qRound(20 * menuSurface->devicePixelRatioF()));
        QVERIFY(menuPixel.alpha() > 245);
        QVERIFY2(qAbs(menuPixel.red() - 173) <= 4 && qAbs(menuPixel.green() - 137) <= 4
            && qAbs(menuPixel.blue() - 86) <= 4, qPrintable(menuPixel.name()));
        QVERIFY(menuFrame.save(QStringLiteral("artifacts/unified-glass-menu.png")));
        const float menuMaterialOpacity = menuSurface->materialParameters().opacity;
        menuSurface->setGlassPresentationOpacity(0);
        const QImage hiddenGlassFrame = menuSurface->grabFramebuffer();
        QCOMPARE(hiddenGlassFrame.pixelColor(hiddenGlassFrame.width() * 4 / 5,
            qRound(20 * menuSurface->devicePixelRatioF())).alpha(), 0);
        QCOMPARE(menuSurface->materialParameters().opacity, menuMaterialOpacity);
        menu.hide();
        wizard.setDesktopCaptureEnabled(false);
        wizard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        setBackdrop(wizard);
        QTest::qWait(40);
        const QImage wizardFrame = wizard.grabFramebuffer();
        for (qreal y : {.25, .5, .75}) {
            const QColor pixel = wizardFrame.pixelColor(wizardFrame.width() / 2,
                qRound(wizardFrame.height() * y));
            QVERIFY(qAbs(pixel.red() - materialColor.red()) <= 2);
            QVERIFY(qAbs(pixel.green() - materialColor.green()) <= 2);
            QVERIFY(qAbs(pixel.blue() - materialColor.blue()) <= 2);
        }
        QVERIFY(wizardFrame.save(QStringLiteral("artifacts/unified-glass-wizard.png")));
        QVERIFY(wizard.grab().save(QStringLiteral("artifacts/unified-glass-wizard-window.png")));
    }

    void sceneDragStopsOnReleaseAndObjectHide() {
        QtGlassFlowScene scene;
        scene.resize(240, 180);
        const int lower = scene.addGlassObject(QPointF(20, 20), QSizeF(80, 60));
        const int upper = scene.addGlassObject(QPointF(20, 20), QSizeF(80, 60));
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        QVERIFY(scene.m_timer);
        QVERIFY(!scene.m_timer->isActive());
        const auto send = [&](QEvent::Type type, QPoint point, Qt::MouseButton button,
                              Qt::MouseButtons buttons) {
            mouse(scene, type, point, scene.mapToGlobal(point), button, buttons);
        };
        send(QEvent::MouseButtonPress, QPoint(60, 50), Qt::LeftButton, Qt::LeftButton);
        QVERIFY(scene.m_timer->isActive());
        send(QEvent::MouseMove, QPoint(100, 80), Qt::NoButton, Qt::LeftButton);
        QCOMPARE(scene.m_objects[lower].position, QPointF(20, 20));
        QCOMPARE(scene.m_objects[upper].position, QPointF(60, 50));
        send(QEvent::MouseButtonRelease, QPoint(100, 80), Qt::LeftButton, Qt::NoButton);
        QVERIFY(!scene.m_timer->isActive());
        send(QEvent::MouseMove, QPoint(150, 100), Qt::NoButton, Qt::NoButton);
        QCOMPARE(scene.m_objects[upper].position, QPointF(60, 50));
        send(QEvent::MouseButtonPress, QPoint(100, 80), Qt::LeftButton, Qt::LeftButton);
        scene.setGlassObjectVisible(upper, false);
        QVERIFY(!scene.m_timer->isActive());
        send(QEvent::MouseMove, QPoint(150, 100), Qt::NoButton, Qt::LeftButton);
        QCOMPARE(scene.m_objects[upper].position, QPointF(60, 50));
        send(QEvent::MouseButtonRelease, QPoint(150, 100), Qt::LeftButton, Qt::NoButton);
    }

    void countdownHandlesCalendarDaysAndAnnualDates() {
        CountdownCard::Event event{QStringLiteral("旅行"), QDate(2026, 11, 1), false};
        auto result = CountdownCard::state(event, QDate(2026, 10, 11));
        QCOMPARE(result.days, 21);
        QVERIFY(!result.elapsed);
        result = CountdownCard::state(event, QDate(2026, 11, 1));
        QCOMPARE(result.days, 0);
        QVERIFY(!result.elapsed);
        result = CountdownCard::state(event, QDate(2026, 11, 3));
        QCOMPARE(result.days, 2);
        QVERIFY(result.elapsed);
        event.annual = true;
        result = CountdownCard::state(event, QDate(2026, 11, 2));
        QCOMPARE(result.occurrence, QDate(2027, 11, 1));
        QCOMPARE(result.days, 364);
        QVERIFY(!result.elapsed);
        event.date = QDate(2024, 2, 29);
        QCOMPARE(CountdownCard::state(event, QDate(2025, 2, 27)).occurrence, QDate(2025, 2, 28));
        QCOMPARE(CountdownCard::state(event, QDate(2025, 2, 28)).days, 0);
        QCOMPARE(CountdownCard::state(event, QDate(2027, 3, 1)).occurrence, QDate(2028, 2, 29));
        event.date = QDate(2030, 1, 1);
        QCOMPARE(CountdownCard::state(event, QDate(2026, 12, 31)).occurrence, event.date);
        event.date = {};
        QVERIFY(!CountdownCard::state(event).occurrence.isValid());
    }

    void countdownEditsCancelAndRestoreIndependentEvents() {
        {
            DesktopWidget first(nullptr, DesktopWidget::CardKind::Countdown, false, "countdown-first", 0);
            DesktopWidget second(nullptr, DesktopWidget::CardKind::Countdown, false, "countdown-second", 1);
            first.setDesktopCaptureEnabled(false); second.setDesktopCaptureEnabled(false);
            first.setDesktopLayerEnabled(false); second.setDesktopLayerEnabled(false);
            const auto original = first.m_countdown;
            for (bool accept : {false, true}) {
                bool found = false;
                QTimer::singleShot(0, &first, [&] {
                    auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
                    if (!dialog) return;
                    auto* title = dialog->findChild<QLineEdit*>("countdownTitle");
                    auto* date = dialog->findChild<QDateEdit*>("countdownDate");
                    auto* annual = dialog->findChild<QCheckBox*>("countdownAnnual");
                    found = title && date && annual;
                    if (found) {
                        title->setText(QStringLiteral("  我的生日  "));
                        date->setDate(QDate(2000, 2, 29));
                        annual->setChecked(true);
                        dialog->grab().save("artifacts/countdown-editor.png");
                    }
                    if (accept && found) dialog->accept(); else dialog->reject();
                });
                first.editCountdown();
                QVERIFY(found);
                QCOMPARE(first.m_countdown.title, accept ? QStringLiteral("我的生日") : original.title);
                QCOMPARE(first.m_countdown.date, accept ? QDate(2000, 2, 29) : original.date);
                QCOMPARE(first.m_countdown.annual, accept);
            }
            second.m_countdown = {QStringLiteral("毕业"), QDate(2027, 6, 20), false};
            first.saveConfiguration();
        }
        auto restored = DesktopWidget::restoreWidgets();
        const auto cleanup = qScopeGuard([&] { qDeleteAll(restored); });
        QCOMPARE(restored.size(), 2);
        QCOMPARE(restored[0]->cardKind(), DesktopWidget::CardKind::Countdown);
        QCOMPARE(restored[0]->m_countdown.title, QStringLiteral("我的生日"));
        QCOMPARE(restored[0]->m_countdown.date, QDate(2000, 2, 29));
        QVERIFY(restored[0]->m_countdown.annual);
        QCOMPARE(restored[0]->cardVariant(), 0);
        QCOMPARE(restored[1]->m_countdown.title, QStringLiteral("毕业"));
        QCOMPARE(restored[1]->m_countdown.date, QDate(2027, 6, 20));
        QVERIFY(!restored[1]->m_countdown.annual);
        QCOMPARE(restored[1]->cardVariant(), 1);
    }

    void countdownGalleryFiltersAndKeepsGridScale() {
        WidgetLibraryDialog gallery;
        QCOMPARE(gallery.m_navButtons.size(), 8);
        QVERIFY(gallery.m_navButtons.last()->isHidden());
        gallery.selectCategory(6);
        int shown = 0;
        for (auto* tile : gallery.m_tiles) {
            if (tile->isHidden()) continue;
            ++shown;
            QCOMPARE(tile->property("tileKind").toInt(), int(DesktopWidget::CardKind::Countdown));
            QCOMPARE(tile->property("tileCategory").toInt(), 6);
        }
        QCOMPARE(shown, 2);
        gallery.m_search->setText(QStringLiteral("纪念日"));
        shown = 0;
        for (auto* tile : gallery.m_tiles)
            if (!tile->isHidden()) ++shown;
        QCOMPARE(shown, 2);
        for (qreal scale : {.4, .7, 1.0, 1.5, 2.0}) {
            const QRect workArea(0, 0, 6000, 4000);
            const QSize compactSize = DesktopWidget::cardSize(DesktopWidget::CardKind::Countdown, 0, scale, workArea);
            const QSize wide = DesktopWidget::cardSize(DesktopWidget::CardKind::Countdown, 1, scale, workArea);
            QCOMPARE(compactSize, QSize(qRound(328 * scale), qRound(328 * scale)));
            QCOMPARE(wide.height(), compactSize.height());
            QCOMPARE(wide.width(), compactSize.width() * 2 + WidgetGeometry::gridGapForArea(workArea, scale));
        }
    }

    void musicAndCountdownVisualReview() {
        for (bool dark : {false, true}) {
            DesktopWidget::setGlobalDarkMode(dark);
            QImage board(1120, 820, QImage::Format_ARGB32_Premultiplied);
            board.fill(dark ? QColor(20, 25, 30) : QColor(233, 234, 238));
            QPainter painter(&board);
            for (int row = 0; row < 2; ++row) {
                const auto kind = row == 0 ? DesktopWidget::CardKind::Music : DesktopWidget::CardKind::Countdown;
                for (int variant = 0; variant < 2; ++variant) {
                    const QSize size(variant == 0 ? 328 : 672, 328);
                    const auto image = DesktopWidget::renderPreview(kind, variant, size, 2.0);
                    QVERIFY(!image.isNull());
                    QCOMPARE(image.devicePixelRatio(), 2.0);
                    QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
                    painter.drawImage(QPointF(40 + variant * 368, 40 + row * 390), image);
                }
            }
            painter.end();
            QVERIFY(board.save(QStringLiteral("artifacts/music-countdown-%1.png").arg(dark ? "dark" : "light")));
        }
        DesktopWidget::setGlobalDarkMode(false);
    }

    void musicCardsRenderStatesAndRestoreConfiguration() {
        MediaSnapshot media;
        media.available = true;
        media.playing = true;
        media.canNext = media.canPrevious = media.canToggle = true;
        media.title = QStringLiteral("从系统读取的曲目 · 测试很长的曲名不会溢出");
        media.artist = QStringLiteral("艺术家");
        media.durationMs = 240000;
        media.positionMs = 75000;
        for (const QSize size : {QSize(328,328), QSize(672,328)}) {
            const QRectF bounds(QPointF(0, 0), QSizeF(size));
            const auto regions = MusicCard::layout(bounds);
            QVERIFY(!regions.toggle.intersects(regions.previous));
            QVERIFY(!regions.toggle.intersects(regions.next));
            QVERIFY(bounds.contains(regions.artwork));
            QVERIFY(bounds.contains(regions.toggle));
            QVERIFY(!regions.title.intersects(regions.toggle));
            QVERIFY(!regions.artist.intersects(regions.toggle));
            const auto offset = MusicCard::layout(bounds.translated(40, 25));
            QCOMPARE(offset.toggle, regions.toggle.translated(40, 25));
            QCOMPARE(offset.artwork, regions.artwork.translated(40, 25));
            for (bool playing : {true, false}) {
                media.playing = playing;
                QImage image(size * 2, QImage::Format_ARGB32_Premultiplied);
                image.setDevicePixelRatio(2);
                image.fill(QColor(32,40,55));
                QPainter painter(&image);
                MusicCard::paint(painter, QRectF(QPointF(), QSizeF(size)), media);
                painter.end();
                QVERIFY(image.save(QStringLiteral("artifacts/music-%1-%2.png").arg(size.width()).arg(playing)));
            }
        }
        {
            DesktopWidget music(nullptr, DesktopWidget::CardKind::Music, false,
                QStringLiteral("music-restore"), 1);
            QCOMPARE(music.cardVariant(), 1);
            music.saveConfiguration();
        }
        auto restored = DesktopWidget::restoreWidgets();
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first()->cardKind(), DesktopWidget::CardKind::Music);
        QCOMPARE(restored.first()->instanceId(), QStringLiteral("music-restore"));
        QCOMPARE(restored.first()->cardVariant(), 1);
        qDeleteAll(restored);
    }

    void systemMediaReadsAndControlsOwnSession() {
#ifdef Q_OS_WIN
        using namespace winrt::Windows::Media;
        QWidget host;
        host.setWindowTitle(QStringLiteral("系统音乐回归测试"));
        host.resize(160,80);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        SystemMediaTransportControls controls{nullptr};
        try {
            auto interop = winrt::get_activation_factory<SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
            winrt::check_hresult(interop->GetForWindow(reinterpret_cast<HWND>(host.winId()),
                winrt::guid_of<SystemMediaTransportControls>(), winrt::put_abi(controls)));
            controls.IsEnabled(true);
            controls.IsPlayEnabled(true);
            controls.IsPauseEnabled(true);
            controls.IsPreviousEnabled(true);
            controls.IsNextEnabled(true);
            auto updater = controls.DisplayUpdater();
            updater.Type(MediaPlaybackType::Music);
            updater.MusicProperties().Title(L"macdowsOS 媒体会话回归测试");
            updater.MusicProperties().Artist(L"系统会话测试源");
            updater.Update();
            SystemMediaTransportControlsTimelineProperties timeline;
            timeline.StartTime(std::chrono::milliseconds(0));
            timeline.EndTime(std::chrono::milliseconds(240000));
            timeline.Position(std::chrono::milliseconds(75000));
            timeline.MinSeekTime(std::chrono::milliseconds(0));
            timeline.MaxSeekTime(std::chrono::milliseconds(240000));
            controls.UpdateTimelineProperties(timeline);
            controls.PlaybackStatus(MediaPlaybackStatus::Playing);
        } catch (const winrt::hresult_error&) {
            QSKIP("Windows session does not provide desktop SMTC");
        }
        const auto cleanup = qScopeGuard([&] { controls.IsEnabled(false); });
        auto* service = SystemMediaSession::instance();
        QElapsedTimer timeout;
        timeout.start();
        while (service->snapshot().title != QStringLiteral("macdowsOS 媒体会话回归测试") && timeout.elapsed() < 6000)
            QTest::qWait(100);
        if (service->snapshot().title != QStringLiteral("macdowsOS 媒体会话回归测试"))
            QSKIP("Another system media session is selected, or the shell did not publish the fixture");
        QVERIFY(service->snapshot().available);
        QVERIFY(service->snapshot().playing);
        QCOMPARE(service->snapshot().artist, QStringLiteral("系统会话测试源"));
        QCOMPARE(service->snapshot().durationMs, 240000);
        QVERIFY(service->snapshot().positionMs >= 75000 && service->snapshot().positionMs < 90000);
        // 只控制本测试创建的会话，避免影响用户已有的播放器。
        std::atomic<int> buttons{0};
        const auto token = controls.ButtonPressed([&](const auto&, const SystemMediaTransportControlsButtonPressedEventArgs& args) {
            if (args.Button() == SystemMediaTransportControlsButton::Pause) {
                ++buttons;
                controls.PlaybackStatus(MediaPlaybackStatus::Paused);
            } else if (args.Button() == SystemMediaTransportControlsButton::Next) {
                ++buttons;
                controls.DisplayUpdater().MusicProperties().Title(L"下一首测试曲目");
                controls.DisplayUpdater().Update();
            } else if (args.Button() == SystemMediaTransportControlsButton::Previous) {
                ++buttons;
                controls.DisplayUpdater().MusicProperties().Title(L"上一首测试曲目");
                controls.DisplayUpdater().Update();
            }
        });
        const auto revoke = qScopeGuard([&] { controls.ButtonPressed(token); });
        service->sendCommand(SystemMediaSession::Command::TogglePlayback);
        QTRY_VERIFY_WITH_TIMEOUT(buttons.load() > 0, 4000);
        QTRY_VERIFY_WITH_TIMEOUT(!service->snapshot().playing, 4000);
        QVERIFY(service->snapshot().canNext && service->snapshot().canPrevious);
        service->sendCommand(SystemMediaSession::Command::Next);
        QTRY_COMPARE_WITH_TIMEOUT(service->snapshot().title, QStringLiteral("下一首测试曲目"), 4000);
        service->sendCommand(SystemMediaSession::Command::Previous);
        QTRY_COMPARE_WITH_TIMEOUT(service->snapshot().title, QStringLiteral("上一首测试曲目"), 4000);
#else
        QSKIP("Requires Windows system media sessions");
#endif
    }

    void darkGlassSwitchKeepsLightPixelsAndBlurCache() {
        PipelineProbe scene;
        scene.resize(260, 180);
        scene.addGlassObject({}, QSizeF(scene.size()));
        scene.setGlassObjectCornerRadius(0, 36);
        scene.setNoiseAmount(0);
        QImage background(scene.size(), QImage::Format_RGB32);
        background.fill(QColor(180, 140, 100));
        scene.setBackgroundImage(background);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        const QImage light = scene.grabFramebuffer();
        QVERIFY(!light.isNull());
        QVERIFY(!scene.darkModeEnabled());
        QVERIFY(!scene.m_blurCacheDirty);
        const auto* cache = scene.m_sceneFbo;
        const quint64 before = scene.frameRevision();
        scene.setDarkModeEnabled(true);
        QTRY_VERIFY(scene.frameRevision() > before);
        const QImage dark = scene.grabFramebuffer();
        QCOMPARE(scene.m_sceneFbo, cache);
        QVERIFY(!scene.m_blurCacheDirty);
        const QColor pixel = dark.pixelColor(dark.width() / 2, dark.height() / 2);
        QVERIFY(qGray(pixel.rgb()) < qGray(light.pixelColor(light.width() / 2, light.height() / 2).rgb()) * .6);
        QVERIFY(pixel.red() > pixel.green() && pixel.green() > pixel.blue());
        QCOMPARE(pixel.alpha(), 255);
        QCOMPARE(dark.pixelColor(0, 0).alpha(), 0);
        scene.setDarkModeEnabled(false);
        QCOMPARE(scene.grabFramebuffer(), light);
        scene.setDarkModeEnabled(true);
        background.fill(QColor(20, 100, 200));
        scene.setBackgroundImage(background);
        const QColor changed = centerPixel(scene);
        QVERIFY(changed.blue() > changed.green() && changed.green() > changed.red());
        QVERIFY(changed != pixel);
    }

    void darkModePersistsAndSynchronizesExistingAndNewSurfaces() {
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Clock, false, "theme-card", 0, true);
        WidgetLibraryDialog gallery;
        FirstRunWizard wizard;
        const QSize initialSize = gallery.size();
        const QSize initialTileSize = gallery.m_tiles.first()->size();
        const QImage light = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, QSize(192, 192));
        QVERIFY(!card.darkModeEnabled());
        DesktopWidget::setGlobalDarkMode(true);
        QVERIFY(AppSettings().value("appearance/darkMode").toBool());
        QVERIFY(card.darkModeEnabled());
        QVERIFY(gallery.darkModeEnabled());
        QVERIFY(wizard.darkModeEnabled());
        QCOMPARE(gallery.size(), initialSize);
        QCOMPARE(gallery.m_tiles.first()->size(), initialTileSize);
        const QImage dark = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, QSize(192, 192));
        QVERIFY(dark != light);
        const auto tile = gallery.m_tiles.first();
        const qreal dpr = tile->devicePixelRatioF();
        const QImage reference = DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0,
            tile->size(), dpr, DesktopWidget::PreviewSurface::GalleryGlass);
        QImage rendered(reference.size(), reference.format());
        rendered.setDevicePixelRatio(dpr);
        rendered.fill(Qt::transparent);
        QPainter painter(&rendered);
        tile->render(&painter, {}, {}, QWidget::DrawChildren);
        painter.end();
        // The tile adds its own glass rim; compare the card content inside it.
        const int inset = qCeil(qMin(rendered.width(), rendered.height()) * .16);
        const QRect content = rendered.rect().adjusted(inset, inset, -inset, -inset);
        QVERIFY(!content.isEmpty());
        QCOMPARE(rendered.copy(content), reference.copy(content));
        DesktopWidget later(nullptr, DesktopWidget::CardKind::Battery, false, "theme-later", 0, true);
        QVERIFY(later.darkModeEnabled());
        LiquidGlassMenu menu{QFont(DesktopWidget::pingFangFontFamily())};
        menu.addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
        menu.popup(QGuiApplication::primaryScreen()->availableGeometry().center());
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto* surface = menu.findChild<QtGlassFlowScene*>();
        QVERIFY(surface && surface->darkModeEnabled());
        menu.hide();
        DesktopWidget::setGlobalDarkMode(false);
        QVERIFY(!AppSettings().value("appearance/darkMode").toBool());
        QVERIFY(!card.darkModeEnabled() && !gallery.darkModeEnabled() && !wizard.darkModeEnabled());
        QCOMPARE(DesktopWidget::renderPreview(DesktopWidget::CardKind::Battery, 0, QSize(192, 192)), light);
    }

    void settingsColorModeAppliesImmediatelyAndSurvivesClose() {
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Clock, false, "theme-settings", 0, true);
        for (int step = 0; step < 3; ++step) {
            bool foundControl = false;
            QTimer::singleShot(0, &card, [&]() {
                auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
                if (!dialog)
                    return;
                auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
                auto* mode = dialog->findChild<QComboBox*>("colorMode");
                foundControl = mode && mode->count() == 2;
                if (foundControl)
                    mode->setCurrentIndex(mode->findData(step == 0));
                QCOMPARE(card.darkModeEnabled(), step == 0);
                QCOMPARE(AppSettings().value("appearance/darkMode").toBool(), step == 0);
                if (foundControl && step != 1)
                    dialog->accept();
                else
                    dialog->reject();
            });
            card.showSettingsDialog();
            QVERIFY(foundControl);
            QCOMPARE(card.darkModeEnabled(), step == 0);
            QCOMPARE(AppSettings().value("appearance/darkMode").toBool(), step == 0);
        }
    }

    void darkModeReferenceComparison() {
        const QString wallpaperPath = qEnvironmentVariable("WIDGET_THEME_REFERENCE_BACKGROUND");
        if (wallpaperPath.isEmpty())
            QSKIP("Set WIDGET_THEME_REFERENCE_BACKGROUND for reference wallpaper rendering");
        const QImage wallpaper(wallpaperPath);
        QVERIFY(!wallpaper.isNull());
        DesktopWidget weather(nullptr, DesktopWidget::CardKind::Weather, false, "dark-reference-weather", 1, true);
        DesktopWidget battery(nullptr, DesktopWidget::CardKind::Battery, false, "dark-reference-battery", 1, true);
        weather.m_weatherLocation = QStringLiteral("天心区");
        weather.m_weatherTemperature = "20";
        weather.m_weatherDescription = QStringLiteral("晴朗无云");
        weather.m_weatherHigh = "30";
        weather.m_weatherLow = "20";
        weather.m_weatherCode = 0;
        weather.m_weatherNight = true;
        const QString times[] = {QStringLiteral("6时"), "06:25", QStringLiteral("7时"),
                                 QStringLiteral("8时"), QStringLiteral("9时"), QStringLiteral("10时")};
        for (int i = 0; i < 6; ++i)
            weather.m_weatherHours.append({times[i], QString::number(i < 4 ? 20 + qMin(i, 1) : 23 + (i - 4) * 2), 0, i == 0});
        battery.m_hasBattery = true;
        battery.m_batteryLevel = 95;
        battery.m_connectedDevices = {{QStringLiteral("Mouse"), 47, 1}};
        const QRect bounds[] = {QRect(401, 470, 570, 270), QRect(401, 769, 570, 270)};
        QList<DesktopWidget*> cards{&weather, &battery};
        for (int i = 0; i < cards.size(); ++i) {
            auto* card = cards[i];
            card->m_widgetScale = 270.0 / CardMetrics::gridBaseCell();
            card->setMinimumSize(0, 0);
            card->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            card->resize(bounds[i].size());
            card->setGlassRadius(LiquidGlassStyle::cardCornerRadius() * card->m_widgetScale);
            card->setRenderScale(1.25f);
            card->setBackgroundImage(wallpaper.copy(bounds[i]));
            card->show();
            QVERIFY(QTest::qWaitForWindowExposed(card));
        }
        for (bool dark : {false, true}) {
            QImage result = wallpaper.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&result);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            for (int i = 0; i < cards.size(); ++i) {
                cards[i]->setDarkModeEnabled(dark);
                painter.drawImage(bounds[i], cards[i]->grabFramebuffer());
            }
            painter.end();
            QVERIFY(result.save(dark ? "artifacts/dark-mode-reference-dark.png"
                                     : "artifacts/dark-mode-reference-light.png"));
        }
    }

    void settingsJsonMigratesAndPreservesLayout() {
        {
            AppSettings defaults;
            QCOMPARE(defaults.value("appearance/scale").toDouble(), 1.0);
            QCOMPARE(defaults.value("appearance/darkMode").toBool(), false);
            QCOMPARE(defaults.value("performance/renderScale").toDouble(), 0.60);
            QVERIFY(!defaults.value("appearance/blurStrength").isValid());
            QVERIFY(!defaults.value("appearance/opacity").isValid());
        }
        QVERIFY(!QFile::exists(AppSettings::filePath()));

        const QJsonArray oldWidgets{QJsonObject{{"id", "existing-card"},
                                                {"type", "clock"}, {"x", 50}, {"y", 60}}};
        QDir().mkpath(QFileInfo(AppSettings::filePath()).absolutePath());
        QFile oldFile(AppSettings::filePath());
        QVERIFY(oldFile.open(QIODevice::WriteOnly));
        oldFile.write(QJsonDocument(QJsonObject{
                          {"version", 4}, {"scale", 0.85}, {"widgets", oldWidgets},
                          {"settings", QJsonObject{{"appearance", QJsonObject{
                              {"systemBlur", true}, {"blurStrength", 65}, {"opacity", 0.2}}},
                              {"performance", QJsonObject{{"renderBackend", 2}}}}}}).toJson());
        oldFile.close();
        QSettings().setValue("appearance/scale", 0.85);
        QSettings().setValue("weather/location", "长沙");
        {
            AppSettings settings;
            QCOMPARE(settings.value("appearance/scale").toDouble(), 0.85);
            QCOMPARE(settings.value("weather/location").toString(), QStringLiteral("长沙"));
            settings.setValue("appearance/opacity", 0.65);
            QVERIFY(settings.sync());
        }
        QFile migrated(AppSettings::filePath());
        QVERIFY(migrated.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(migrated.readAll()).object();
        migrated.close();
        QCOMPARE(root.value("widgets").toArray(), oldWidgets);
        const QJsonObject appearance = root.value("settings").toObject()
                                           .value("appearance").toObject();
        QCOMPARE(appearance.value("scale").toDouble(), 0.85);
        QVERIFY(!appearance.contains("opacity"));
        QVERIFY(!appearance.contains("blurStrength"));
        QVERIFY(!appearance.contains("systemBlur"));
        QVERIFY(!root.value("settings").toObject().value("performance").toObject()
                     .contains("renderBackend"));
        QCOMPARE(root.value("settings").toObject().value("weather").toObject()
                     .value("location").toString(), QStringLiteral("长沙"));
        QVERIFY(root.value("settings").toObject().contains("interaction"));

        DesktopWidget::saveAllConfigurations();
        QFile layoutSaved(AppSettings::filePath());
        QVERIFY(layoutSaved.open(QIODevice::ReadOnly));
        root = QJsonDocument::fromJson(layoutSaved.readAll()).object();
        QVERIFY(!root.value("settings").toObject().value("appearance").toObject()
                     .contains("opacity"));
    }

    void responsiveLayoutUsesFontMetricsAndDeviceScale() {
        QImage image(QSize(480, 220), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPointSize(72);
        painter.setFont(font);
        painter.setPen(Qt::white);

        // 刻意使用小于字体行高的对齐区域，验证基线绘制能保留完整字形。
        const QRectF shortBox(30, 95, 400, 18);
        ResponsiveLayout::drawSingleLine(
            painter, shortBox, Qt::AlignLeft | Qt::AlignVCenter,
            QStringLiteral("19° 时间"));
        painter.end();

        QRect visible;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(image.pixel(x, y)) == 0)
                    continue;
                visible = visible.isNull() ? QRect(x, y, 1, 1)
                                           : visible.united(QRect(x, y, 1, 1));
            }
        }
        QVERIFY(!visible.isNull());
        QVERIFY(visible.height() > shortBox.height());

        QImage narrowImage(QSize(180, 140), QImage::Format_ARGB32_Premultiplied);
        narrowImage.fill(Qt::transparent);
        QPainter narrowPainter(&narrowImage);
        narrowPainter.setFont(font);
        narrowPainter.setPen(Qt::white);
        const QRectF narrowBox(20, 40, 90, 50);
        ResponsiveLayout::drawSingleLine(
            narrowPainter, narrowBox, Qt::AlignLeft | Qt::AlignVCenter,
            QStringLiteral("04:13"));
        narrowPainter.end();
        QRect narrowVisible;
        for (int y = 0; y < narrowImage.height(); ++y) {
            for (int x = 0; x < narrowImage.width(); ++x) {
                if (qAlpha(narrowImage.pixel(x, y)) == 0)
                    continue;
                narrowVisible = narrowVisible.isNull()
                    ? QRect(x, y, 1, 1)
                    : narrowVisible.united(QRect(x, y, 1, 1));
            }
        }
        QVERIFY(!narrowVisible.isNull());
        QVERIFY(narrowVisible.left() >= qFloor(narrowBox.left()) - 1);
        QVERIFY(narrowVisible.right() <= qCeil(narrowBox.right()) + 1);

        const ResponsiveLayout::Metrics smallMetrics(QRectF(0, 0, 120, 80));
        const ResponsiveLayout::Metrics largeMetrics(QRectF(0, 0, 360, 240));
        QCOMPARE(largeMetrics.size(.1), smallMetrics.size(.1) * 3.0);

        QImage strokeCanvas(QSize(100, 100), QImage::Format_ARGB32_Premultiplied);
        QPainter strokePainter(&strokeCanvas);
        const qreal normalHairline = smallMetrics.stroke(strokePainter, 0.0);
        strokePainter.scale(2.0, 2.0);
        const qreal scaledHairline = smallMetrics.stroke(strokePainter, 0.0);
        QCOMPARE(normalHairline, 1.0);
        QCOMPARE(scaledHairline * 2.0, 1.0);
    }

    void everyWeatherAssetIsPureWhiteAndHasVisibleContent() {
        QDir weather(QStringLiteral(":/weather"));
        const QStringList files = weather.entryList({QStringLiteral("*.png")},
                                                    QDir::Files, QDir::Name);
        QCOMPARE(files.size(), 47);
        for (const QString& file : files) {
            const QImage image(weather.filePath(file));
            QVERIFY2(!image.isNull(), qPrintable(file));
            bool hasVisiblePixel = false;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor pixel = image.pixelColor(x, y);
                    if (pixel.alpha() == 0)
                        continue;
                    hasVisiblePixel = true;
                    QVERIFY2(pixel.red() == 255 && pixel.green() == 255
                                 && pixel.blue() == 255,
                             qPrintable(file));
                }
            }
            QVERIFY2(hasVisiblePixel, qPrintable(file));
        }
    }

    void cardsPreserveOriginalSizeAndTransparentCorners() {
        for (auto kind : {DesktopWidget::CardKind::Battery, DesktopWidget::CardKind::Weather,
                          DesktopWidget::CardKind::Clock, DesktopWidget::CardKind::Dictionary}) {
            AppSettings().setValue("appearance/scale", 1.0);
            DesktopWidget widget(nullptr, kind, false, QStringLiteral("corner-probe"), 0);
            QCOMPARE(widget.size(), QSize(328, 328));
            QCOMPARE(widget.m_widgetScale, 1.0);
            QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 1.0);
            widget.setDesktopLayerEnabled(false);
            widget.setDesktopCaptureEnabled(false);
            widget.setAnimationEnabled(false);
            QImage background(328, 328, QImage::Format_RGB32);
            background.fill(QColor(53, 67, 84));
            widget.setBackgroundImage(background);
            widget.show();
            QVERIFY(QTest::qWaitForWindowExposed(&widget));
            const QImage frame = widget.grabFramebuffer().convertToFormat(QImage::Format_ARGB32);
            QVERIFY(!frame.isNull());
            for (int y = 0; y < 5; ++y) {
                for (int x = 0; x < 5; ++x) {
                    QCOMPARE(qAlpha(frame.pixel(x, y)), 0);
                    QCOMPARE(qAlpha(frame.pixel(frame.width() - 1 - x, y)), 0);
                    QCOMPARE(qAlpha(frame.pixel(x, frame.height() - 1 - y)), 0);
                    QCOMPARE(qAlpha(frame.pixel(frame.width() - 1 - x, frame.height() - 1 - y)), 0);
                }
            }
            QVERIFY(frame.save(QStringLiteral("artifacts/original-card-%1.png").arg(int(kind))));
            widget.hide();
        }
    }

    void batteryVariantsKeepGridShapeAndRender() {
        AppSettings().setValue("appearance/scale", 0.4);

        DesktopWidget compact(nullptr, DesktopWidget::CardKind::Battery, false,
                              QStringLiteral("battery-1x1"), 0);
        DesktopWidget wide(nullptr, DesktopWidget::CardKind::Battery, false,
                           QStringLiteral("battery-1x2"), 1);
        DesktopWidget list(nullptr, DesktopWidget::CardKind::Battery, false,
                           QStringLiteral("battery-2x2"), 2);
        QCOMPARE(compact.width(), compact.height());
        QCOMPARE(wide.height(), compact.height());
        QCOMPARE(list.width(), wide.width());
        QCOMPARE(list.width(), list.height());

        for (DesktopWidget* widget : {&compact, &wide, &list}) {
            widget->setDesktopLayerEnabled(false);
            widget->setDesktopCaptureEnabled(false);
            widget->setAnimationEnabled(false);
            QImage background(widget->size(), QImage::Format_RGB32);
            background.fill(QColor(53, 67, 84));
            widget->setBackgroundImage(background);
            widget->m_hasBattery = true;
            widget->m_batteryLevel = 95;
            widget->m_connectedDevices = {
                {QStringLiteral("Mouse @LOFREE"), 39, 1}
            };
            widget->show();
            QVERIFY(QTest::qWaitForWindowExposed(widget));
            widget->update();
            QTest::qWait(40);
        }

        const QImage compactImage = compact.grabFramebuffer();
        const QImage wideImage = wide.grabFramebuffer();
        const QImage listImage = list.grabFramebuffer();
        QVERIFY(!compactImage.isNull());
        QVERIFY(!wideImage.isNull());
        QVERIFY(!listImage.isNull());
        QVERIFY(compactImage.save("artifacts/battery-1x1.png"));
        QVERIFY(wideImage.save("artifacts/battery-1x2.png"));
        QVERIFY(listImage.save("artifacts/battery-2x2.png"));
    }

    void weatherVariantsUseReferenceShapesAndChinaWeatherPayload() {
        AppSettings().setValue("appearance/scale", 0.4);

        DesktopWidget compact(nullptr, DesktopWidget::CardKind::Weather, false,
                              QStringLiteral("weather-1x1"), 0);
        DesktopWidget hourly(nullptr, DesktopWidget::CardKind::Weather, false,
                             QStringLiteral("weather-1x2"), 1);
        DesktopWidget forecast(nullptr, DesktopWidget::CardKind::Weather, false,
                               QStringLiteral("weather-2x2"), 2);
        QCOMPARE(compact.width(), compact.height());
        QCOMPARE(hourly.height(), compact.height());
        QCOMPARE(forecast.width(), hourly.width());
        QCOMPARE(forecast.width(), forecast.height());

        const QByteArray payload =
            "var cityDZ ={\"weatherinfo\":{\"city\":\"天心\",\"weather\":\"多云\","
            "\"weathercode\":\"d01\",\"weathercoden\":\"n01\"}};"
            "var dataSK ={\"cityname\":\"天心\",\"temp\":\"30.1\","
            "\"weather\":\"多云\",\"weathercode\":\"d01\"};"
            "var fc ={\"f\":[{\"fa\":\"01\",\"fc\":\"32\",\"fd\":\"21\","
            "\"fi\":\"9/15\",\"fj\":\"今天\"},{\"fa\":\"07\",\"fc\":\"31\","
            "\"fd\":\"23\",\"fi\":\"9/16\",\"fj\":\"星期三\"}]};";
        auto* reply = new FakeReply(payload, &forecast);
        reply->setProperty("weatherSerial", forecast.m_weatherReplySerial);
        forecast.handleWeatherReply(reply);
        QCOMPARE(forecast.m_weatherLocation, QStringLiteral("天心"));
        QCOMPARE(forecast.m_weatherTemperature, QStringLiteral("30.1"));
        QCOMPARE(forecast.m_weatherDescription, QStringLiteral("多云"));
        QCOMPARE(forecast.m_weatherHigh, QStringLiteral("32"));
        QCOMPARE(forecast.m_weatherLow, QStringLiteral("21"));
        QCOMPARE(forecast.m_weatherDays.size(), 2);
        QCOMPARE(forecast.m_weatherDays.at(1).code, 7);
        QCOMPARE(forecast.m_weatherDays.at(1).label, QStringLiteral("周三"));

        const QVector<DesktopWidget::WeatherHour> hours = {
            {QStringLiteral("11时"), QStringLiteral("30"), 1},
            {QStringLiteral("12时"), QStringLiteral("30"), 1},
            {QStringLiteral("13时"), QStringLiteral("31"), 1},
            {QStringLiteral("14时"), QStringLiteral("31"), 1},
            {QStringLiteral("15时"), QStringLiteral("31"), 1},
            {QStringLiteral("16时"), QStringLiteral("31"), 1}
        };
        const QVector<DesktopWidget::WeatherDay> days = {
            {QStringLiteral("今天"), QStringLiteral("32"), QStringLiteral("21"), 1},
            {QStringLiteral("周三"), QStringLiteral("31"), QStringLiteral("23"), 7},
            {QStringLiteral("周四"), QStringLiteral("29"), QStringLiteral("20"), 7},
            {QStringLiteral("周五"), QStringLiteral("28"), QStringLiteral("21"), 1},
            {QStringLiteral("周六"), QStringLiteral("30"), QStringLiteral("22"), 0},
            {QStringLiteral("周日"), QStringLiteral("29"), QStringLiteral("21"), 1}
        };
        for (DesktopWidget* widget : {&compact, &hourly, &forecast}) {
            widget->setDesktopLayerEnabled(false);
            widget->setDesktopCaptureEnabled(false);
            widget->setAnimationEnabled(false);
            widget->m_weatherLocation = QStringLiteral("天心区");
            widget->m_weatherTemperature = QStringLiteral("29");
            widget->m_weatherDescription = QStringLiteral("多云");
            widget->m_weatherHigh = QStringLiteral("31");
            widget->m_weatherLow = QStringLiteral("24");
            widget->m_weatherHours = hours;
            widget->m_weatherDays = days;
            widget->m_weatherCode = 1;
            QImage background(widget->size(), QImage::Format_RGB32);
            background.fill(QColor(37, 59, 80));
            widget->setBackgroundImage(background);
            widget->show();
            QVERIFY(QTest::qWaitForWindowExposed(widget));
            widget->update();
            QTest::qWait(40);
        }
        QVERIFY(compact.grabFramebuffer().save("artifacts/weather-1x1.png"));
        QVERIFY(hourly.grabFramebuffer().save("artifacts/weather-1x2.png"));
        QVERIFY(forecast.grabFramebuffer().save("artifacts/weather-2x2.png"));

        struct WeatherState {
            const char* name;
            QString location;
            QString temperature;
            QString description;
            QString high;
            QString low;
            int code;
            bool night;
            bool hasForecast;
        };
        const QVector<WeatherState> states = {
            {"clear-night", QStringLiteral("长沙"), QStringLiteral("26.7"),
             QStringLiteral("晴"), QStringLiteral("33"), QStringLiteral("23"),
             0, true, true},
            {"negative-snow", QStringLiteral("呼伦贝尔市海拉尔区"), QStringLiteral("-12.8"),
             QStringLiteral("小雪"), QStringLiteral("-8.5"), QStringLiteral("-19.2"),
             14, false, true},
            {"long-condition", QStringLiteral("乌鲁木齐市天山区"), QStringLiteral("38.6"),
             QStringLiteral("雷阵雨伴有冰雹"), QStringLiteral("41.2"), QStringLiteral("26.4"),
             5, false, true},
            {"missing-data", QStringLiteral("定位中"), QString(), QString(),
             QString(), QString(), -1, false, false}
        };
        const auto renderState = [&](DesktopWidget& widget,
                                     const WeatherState& state,
                                     const char* variant) {
            widget.m_weatherLocation = state.location;
            widget.m_weatherTemperature = state.temperature;
            widget.m_weatherDescription = state.description;
            widget.m_weatherHigh = state.high;
            widget.m_weatherLow = state.low;
            widget.m_weatherCode = state.code;
            widget.m_weatherNight = state.night;
            widget.m_weatherHours = state.hasForecast ? hours
                                                       : QVector<DesktopWidget::WeatherHour>{
                                                           {QString(), QString(), -1},
                                                           {QStringLiteral("稍后"), QString(), -1}
                                                       };
            widget.m_weatherDays = state.hasForecast ? days
                                                      : QVector<DesktopWidget::WeatherDay>{
                                                           {QStringLiteral("今天"), QString(), QString(), -1},
                                                           {QStringLiteral("周三"), QString(), QString(), -1}
                                                       };
            widget.update();
            QTest::qWait(25);
            const QString path = QStringLiteral("artifacts/weather-state-%1-%2.png")
                                     .arg(QString::fromLatin1(state.name),
                                          QString::fromLatin1(variant));
            const QImage rendered = widget.grabFramebuffer();
            QVERIFY2(!rendered.isNull(), qPrintable(path));
            QVERIFY2(rendered.save(path), qPrintable(path));
        };
        for (const WeatherState& state : states) {
            renderState(compact, state, "1x1");
            renderState(hourly, state, "1x2");
            renderState(forecast, state, "2x2");
        }
    }

    void clockAndDictionaryUseResponsiveTextLayout() {
        AppSettings().setValue("appearance/scale", 0.4);

        DesktopWidget analog(nullptr, DesktopWidget::CardKind::Clock, false,
                             QStringLiteral("clock-responsive-analog"), 0);
        DesktopWidget digital(nullptr, DesktopWidget::CardKind::Clock, false,
                              QStringLiteral("clock-responsive-digital"), 2);
        DesktopWidget dark(nullptr, DesktopWidget::CardKind::Clock, false,
                           QStringLiteral("clock-responsive-dark"), 1);
        DesktopWidget city(nullptr, DesktopWidget::CardKind::Clock, false,
                           QStringLiteral("clock-responsive-city"), 4);
        DesktopWidget wideDigital(nullptr, DesktopWidget::CardKind::Clock, false,
                                  QStringLiteral("clock-responsive-wide"), 8);
        QVERIFY2(wideDigital.width() > wideDigital.height(),
                 "The 2x1 digital clock must be horizontal");
        DesktopWidget dictionary(nullptr, DesktopWidget::CardKind::Dictionary, false,
                                 QStringLiteral("dictionary-responsive-wide"), 1);
        dictionary.m_dictionaryWord = QStringLiteral("serendipity");
        dictionary.m_dictionaryPhonetic = QStringLiteral("/ˌserənˈdipədē/");
        dictionary.m_dictionaryPartOfSpeech = QStringLiteral("noun");
        dictionary.m_dictionaryDefinition = QStringLiteral("the chance occurrence of a happy discovery");

        for (DesktopWidget* widget : {&analog, &digital, &dark, &city,
                                      &wideDigital, &dictionary}) {
            widget->setDesktopLayerEnabled(false);
            widget->setDesktopCaptureEnabled(false);
            widget->setAnimationEnabled(false);
            QImage background(widget->size(), QImage::Format_RGB32);
            background.fill(QColor(37, 59, 80));
            widget->setBackgroundImage(background);
            widget->show();
            QVERIFY(QTest::qWaitForWindowExposed(widget));
            widget->update();
            QTest::qWait(40);
        }

        QVERIFY(analog.grabFramebuffer().save("artifacts/clock-analog.png"));
        QVERIFY(digital.grabFramebuffer().save("artifacts/clock-digital.png"));
        QVERIFY(dark.grabFramebuffer().save("artifacts/clock-dark.png"));
        QVERIFY(city.grabFramebuffer().save("artifacts/clock-city.png"));
        QVERIFY(wideDigital.grabFramebuffer().save("artifacts/clock-wide.png"));
        QVERIFY(dictionary.grabFramebuffer().save("artifacts/dictionary-wide.png"));
    }

    void dictionaryVariantsDisplayWrappedDefinitions() {
        const QString prefix = QStringLiteral(
            "An unexpected discovery that brings a pleasant surprise while looking for something else, "
            "and offers a new way to understand an ordinary event: ");
        for (qreal scale : {.4, 1.0, 2.0}) {
            AppSettings().setValue("appearance/scale", scale);
            for (bool dark : {false, true}) {
                AppSettings().setValue("appearance/darkMode", dark);
                for (int variant : {0, 1, 2}) {
                    DesktopWidget card(nullptr, DesktopWidget::CardKind::Dictionary, false,
                                       QStringLiteral("dictionary-content"), variant, true);
                    card.m_dictionaryWord = QStringLiteral("serendipity");
                    card.m_dictionaryPhonetic = QStringLiteral("/ˌserənˈdɪpəti/");
                    card.m_dictionaryPartOfSpeech = QStringLiteral("noun");
                    const auto render = [&](const QString& ending) {
                        card.m_dictionaryDefinition = ending + QChar(' ') + prefix;
                        constexpr qreal dpr = 1.5;
                        QImage image(QSize(qRound(card.width() * dpr), qRound(card.height() * dpr)),
                                     QImage::Format_ARGB32_Premultiplied);
                        image.setDevicePixelRatio(dpr);
                        image.fill(Qt::transparent);
                        QPainter painter(&image);
                        card.paintOverlay(painter);
                        return image;
                    };
                    const QImage first = render(QStringLiteral("quiet beauty."));
                    const QImage second = render(QStringLiteral("fresh ideas."));
                    if (first == second) first.save(QStringLiteral("artifacts/dictionary-content-failed.png"));
                    QVERIFY2(first != second, qPrintable(QStringLiteral("Definition must be visible: variant=%1 scale=%2 dark=%3 size=%4x%5")
                        .arg(variant).arg(scale).arg(dark).arg(card.width()).arg(card.height())));
                    const auto regions = WidgetGeometry::dictionaryLayout(
                        QRectF(0, 0, card.width() / scale, card.height() / scale), variant);
                    QVERIFY(regions.definition.isValid());
                    QVERIFY(!regions.definition.intersects(regions.title));
                    QVERIFY(!regions.definition.intersects(regions.refresh));
                    const auto pixels = [scale](const QRectF& area) {
                        return QRectF(area.topLeft() * (scale * 1.5), area.size() * (scale * 1.5)).toAlignedRect();
                    };
                    QCOMPARE(first.copy(pixels(regions.title)), second.copy(pixels(regions.title)));
                    QCOMPARE(first.copy(pixels(regions.refresh)), second.copy(pixels(regions.refresh)));
                    if (scale == 1.0 && !dark)
                        QVERIFY(second.save(QStringLiteral("artifacts/dictionary-content-%1.png").arg(variant)));
                }
            }
        }
    }

    void digitalClockSchedulesOnlyDisplayedMinuteChanges() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        for (int variant : {2, 8}) {
            DesktopWidget card(nullptr, DesktopWidget::CardKind::Clock, false,
                               QStringLiteral("minute-clock-%1").arg(variant), variant);
            card.setDesktopCaptureEnabled(false);
            QVERIFY(!card.m_animationEnabled);
            card.show();
            QVERIFY(QTest::qWaitForWindowExposed(&card));
            QVERIFY(card.m_clockMinuteTimer.isActive());
            const int delay = card.m_clockMinuteTimer.remainingTime();
            QVERIFY(delay > 0 && delay <= 60000);
            const quint64 initial = card.frameRevision();
            card.m_clockMinuteTimer.start(1);
            QTRY_VERIFY(card.frameRevision() > initial);
            QVERIFY(card.m_clockMinuteTimer.isActive());
            card.hide();
            QVERIFY(!card.m_clockMinuteTimer.isActive());
        }
    }

    void clockVariantsDrawTheTimeInTheirOwnZone() {
        const QDateTime local(QDate(2026, 11, 26), QTime(7, 2), QTimeZone("Asia/Shanghai"));
        QVERIFY(local.isValid());
        const auto render = [](int variant, const QDateTime& time) {
            DesktopWidget clock(nullptr, DesktopWidget::CardKind::Clock, false,
                                QStringLiteral("clock-zone-test"), variant, true);
            QImage image(328, 328, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            clock.paintClockCard(painter, image.rect(), time);
            painter.end();
            return image;
        };
        for (int variant : {3, 4, 5, 6})
            QCOMPARE(render(variant, local), render(variant, local.toUTC()));
        QVERIFY(render(2, local) != render(2, local.addSecs(60)));
    }

    void wideWorldClockUsesLocalDateAndCityTimeZones() {
        DesktopWidget clock(nullptr, DesktopWidget::CardKind::Clock, false,
                            QStringLiteral("wide-world-clock"), 7, true);
        clock.m_previewOnly = false;
        const QTimeZone shanghai("Asia/Shanghai");
        QVERIFY(shanghai.isValid());
        const QDateTime local(QDate(2026, 11, 26), QTime(7, 2), shanghai);
        const auto render = [&clock](const QDateTime& time) {
            QImage snapshot(688, 328, QImage::Format_ARGB32_Premultiplied);
            snapshot.fill(Qt::transparent);
            QPainter painter(&snapshot);
            clock.paintClockCard(painter, snapshot.rect(), time);
            painter.end();
            return snapshot;
        };
        const QImage before = render(local);
        const QImage after = render(local.addSecs(3600));
        clock.m_previewOnly = true;

        // After midnight in London, its date matches Shanghai's. Los Angeles is still one day behind.
        const QRect londonDay(52, 228, 112, 22);
        const QRect losAngelesDay(365, 228, 116, 22);
        QVERIFY(before.copy(londonDay) != after.copy(londonDay));
        QCOMPARE(before.copy(losAngelesDay), after.copy(losAngelesDay));
        const QRect londonOffset(52, 255, 112, 26);
        QCOMPARE(before.copy(londonOffset), after.copy(londonOffset));
        QVERIFY(before.save(QStringLiteral("artifacts/wide-world-clock-reference-time.png")));
    }

    void hiddenCardDoesNotBlockGridDrop() {
        AppSettings().setValue("appearance/scale", 0.4);
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        const qreal scale = 0.4;
        const QRect first = DesktopWidget::nearestGridRect(
            DesktopWidget::CardKind::Battery, 0, area.topLeft(), scale);
        QVERIFY(first.isValid());

        DesktopWidget hidden(nullptr, DesktopWidget::CardKind::Battery, false,
                             QStringLiteral("hidden-grid-card"), 0);
        hidden.setGeometry(first);
        hidden.hide();
        const QRect target = DesktopWidget::nearestGridRect(
            DesktopWidget::CardKind::Battery, 0, first.topLeft(), scale);
        QCOMPARE(target, first);
    }

    void freePlacementOnlySnapsBesideVisibleCards() {
        AppSettings().setValue("appearance/scale", 0.4);
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        const QPoint freePosition = area.topLeft() + QPoint(85, 95);
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Clock, false,
                           QStringLiteral("free-placement"), 0);
        QVERIFY(card.placeAtDesktopPoint(freePosition + QPoint(card.width() / 2,
                                                               card.height() / 2)));
        QCOMPARE(card.pos(), freePosition);
        QVERIFY(!DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                                                  freePosition + QPoint(45, 37), 0.4).isValid());

        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        const QPoint beside(card.geometry().right() + 9, card.y());
        const QRect snapped = DesktopWidget::nearbyWidgetRect(
            DesktopWidget::CardKind::Clock, 0, beside, 0.4);
        QVERIFY(snapped.isValid());
        QCOMPARE(snapped.top(), card.y());
        QVERIFY(snapped.left() > card.geometry().right());
        const QPoint alongEdge(beside.x(), card.y() + 30);
        const QRect edgeSnap = DesktopWidget::nearbyWidgetRect(
            DesktopWidget::CardKind::Clock, 0, alongEdge, 0.4);
        QVERIFY(edgeSnap.isValid());
        QCOMPARE(edgeSnap, snapped);
        QCOMPARE(DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                     QPoint(beside.x(), card.y() + 55), 0.4), snapped);
        QCOMPARE(DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                     beside + QPoint(40, 0), 0.4), snapped);
        QCOMPARE(DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                     beside + QPoint(60, 0), 0.4), snapped);
        QVERIFY(!DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                     beside + QPoint(130, 0), 0.4).isValid());
        QVERIFY(!DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                  area.center(), 0.4).isValid());

        DesktopWidget added(nullptr, DesktopWidget::CardKind::Clock, false,
                            QStringLiteral("overlap-drop"), 0);
        QVERIFY(added.placeAtDesktopPoint(card.geometry().center()));
        QVERIFY(!added.geometry().intersects(card.geometry()));

        DesktopWidget dragged(nullptr, DesktopWidget::CardKind::Clock, false,
                              QStringLiteral("overlap-drag"), 0);
        dragged.move(area.center());
        dragged.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dragged));
        dragged.m_dragOrigin = dragged.pos();
        dragged.move(card.pos());
        dragged.windowDragFinished();
        QVERIFY(!dragged.geometry().intersects(card.geometry()));

        DesktopWidget restored(nullptr, DesktopWidget::CardKind::Clock, false,
                               QStringLiteral("overlap-show"), 0);
        restored.move(card.pos());
        restored.show();
        QVERIFY(QTest::qWaitForWindowExposed(&restored));
        QVERIFY(!restored.geometry().intersects(card.geometry()));
        QVERIFY(!restored.geometry().intersects(dragged.geometry()));
    }

    void allFourCornerSlotsTriggerWithoutSliding() {
        AppSettings().setValue("appearance/scale", 0.4);
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        DesktopWidget anchor(nullptr, DesktopWidget::CardKind::Clock, false,
                             QStringLiteral("corner-anchor"), 0);
        anchor.move(screen->availableGeometry().center()
                    - QPoint(anchor.width() / 2, anchor.height() / 2));
        anchor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&anchor));

        const QRect bounds = anchor.geometry();
        const QPoint probes[] = {
            {bounds.left() - anchor.width() - 9, bounds.top() - anchor.height() - 9},
            {bounds.right() + 10, bounds.top() - anchor.height() - 9},
            {bounds.left() - anchor.width() - 9, bounds.bottom() + 10},
            {bounds.right() + 10, bounds.bottom() + 10}
        };
        const QPoint farther[] = {{-25, -25}, {25, -25}, {-25, 25}, {25, 25}};
        for (int index = 0; index < 4; ++index) {
            const QRect slot = DesktopWidget::nearbyWidgetRect(
                DesktopWidget::CardKind::Clock, 0, probes[index], 0.4);
            QVERIFY2(slot.isValid(), "Every corner needs a placement slot");
            QVERIFY(!slot.intersects(bounds));
            QCOMPARE(DesktopWidget::nearbyWidgetRect(DesktopWidget::CardKind::Clock, 0,
                         probes[index] + farther[index], 0.4), slot);
            if (index % 2 == 0)
                QVERIFY(slot.right() < bounds.left());
            else
                QVERIFY(slot.left() > bounds.right());
            if (index < 2)
                QVERIFY(slot.bottom() < bounds.top());
            else
                QVERIFY(slot.top() > bounds.bottom());
        }
    }

    void largeCardsSnapToStaggeredCellSlots() {
        using namespace WidgetGeometry;
        using Kind = DesktopWidget::CardKind;
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        for (qreal scale : {.4, .7}) {
            AppSettings().setValue("appearance/scale", scale);
            DesktopWidget anchor(nullptr, Kind::Weather, false, "cell-slot-anchor", 2);
            DesktopWidget moving(nullptr, Kind::Weather, false, "cell-slot-moving", 2);
            for (DesktopWidget* widget : {&anchor, &moving}) {
                widget->setDesktopCaptureEnabled(false);
                widget->setDesktopLayerEnabled(false);
                widget->setAnimationEnabled(false);
            }
            const int pitch = qRound(CardMetrics::gridBaseCell() * scale) + gridGapForArea(area, scale);
            anchor.move(area.center() - QPoint(anchor.width() / 2, anchor.height() / 2));
            anchor.show();
            QVERIFY(QTest::qWaitForWindowExposed(&anchor));
            const QRect bounds = anchor.geometry();
            const int gap = gridGapForArea(area, scale);
            for (int offset : {-1, 0, 1}) {
                const QPoint positions[] = {
                    {bounds.left() + offset * pitch, bounds.top() - gap - moving.height()},
                    {bounds.left() + offset * pitch, bounds.bottom() + gap + 1},
                    {bounds.left() - gap - moving.width(), bounds.top() + offset * pitch},
                    {bounds.right() + gap + 1, bounds.top() + offset * pitch}
                };
                for (const QPoint& slot : positions) {
                    QRect expected(slot, moving.size());
                    const QRect extent = bounds.united(expected);
                    QVERIFY(extent.width() <= area.width());
                    QVERIFY(extent.height() <= area.height());
                    const QPoint shift(
                        qBound(area.left(), extent.left(), area.right() - extent.width() + 1) - extent.left(),
                        qBound(area.top(), extent.top(), area.bottom() - extent.height() + 1) - extent.top());
                    anchor.move(bounds.topLeft() + shift);
                    expected.translate(shift);
                    QVERIFY(area.contains(expected));
                    const QRect actual = DesktopWidget::nearbyWidgetRect(
                        Kind::Weather, 2, expected.topLeft() + QPoint(7, 9), scale, &moving);
                    QCOMPARE(actual, expected);
                    QVERIFY(!actual.intersects(anchor.geometry()));
                }
            }
            anchor.move(area.topLeft() + QPoint(pitch * 2, 10));
            const QRect blockedAnchor = anchor.geometry();
            const QPoint blockedPosition(blockedAnchor.left() - pitch, blockedAnchor.bottom() + gap + 1);
            DesktopWidget blocker(nullptr, Kind::Clock, false, "cell-slot-blocker", 0);
            blocker.setDesktopCaptureEnabled(false);
            blocker.setDesktopLayerEnabled(false);
            blocker.setAnimationEnabled(false);
            blocker.move(blockedPosition);
            blocker.show();
            QVERIFY(QTest::qWaitForWindowExposed(&blocker));
            const QRect alternative = DesktopWidget::nearbyWidgetRect(
                Kind::Weather, 2, blockedPosition, scale, &moving);
            QVERIFY(alternative.isValid());
            QVERIFY(!alternative.intersects(blocker.geometry()));
            QVERIFY(!alternative.intersects(blockedAnchor));
            blocker.hide();
            QCOMPARE(DesktopWidget::nearbyWidgetRect(Kind::Weather, 2, blockedPosition, scale, &moving),
                     QRect(blockedPosition, moving.size()));
        }
    }

    void wideWeatherPreviewAndDropUseLeftCellSlot() {
        using namespace WidgetGeometry;
        using Kind = DesktopWidget::CardKind;
        const qreal scale = .7;
        AppSettings().setValue("appearance/scale", scale);
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        const int cell = qRound(CardMetrics::gridBaseCell() * scale);
        const int pitch = cell + gridGapForArea(area, scale);
        const QPoint origin = area.center() - QPoint(pitch * 3 / 2, pitch * 3 / 2);
        DesktopWidget battery(nullptr, Kind::Battery, false, "left-slot-battery", 1);
        DesktopWidget analog(nullptr, Kind::Clock, false, "left-slot-analog", 0);
        DesktopWidget digital(nullptr, Kind::Clock, false, "left-slot-digital", 8);
        DesktopWidget weather(nullptr, Kind::Weather, false, "left-slot-weather", 1);
        battery.move(origin);
        analog.move(origin + QPoint(2 * pitch, 0));
        digital.move(origin + QPoint(pitch, pitch));
        const QRect expected(origin + QPoint(0, 2 * pitch), weather.size());
        const QPoint requested = expected.topLeft() - QPoint(35, 7);
        weather.move(requested);
        for (DesktopWidget* widget : {&battery, &analog, &digital, &weather}) {
            widget->setDesktopCaptureEnabled(false);
            widget->setDesktopLayerEnabled(false);
            widget->setAnimationEnabled(false);
            widget->show();
            QVERIFY(QTest::qWaitForWindowExposed(widget));
        }
        const QRect preview = DesktopWidget::nearbyWidgetRect(Kind::Weather, 1, requested, scale, &weather);
        QCOMPARE(preview, expected);
        DesktopWidget::showGridPreviewRect(preview);
        bool foundPreview = false;
        for (QWidget* widget : QApplication::topLevelWidgets())
            if (widget->isVisible() && widget->windowFlags().testFlag(Qt::WindowTransparentForInput)
                && widget->geometry() == expected)
                foundPreview = true;
        QVERIFY(foundPreview);
        weather.m_dragOrigin = requested;
        weather.windowDragFinished();
        QCOMPARE(weather.geometry(), expected);
        QVERIFY(!DesktopWidget::overlapsVisibleWidget(weather.geometry(), &weather));
        weather.hide();
        // 图库添加与桌面拖动共用落点计算，隐藏的旧卡片不占位。
        QVERIFY(weather.placeAtDesktopPoint(requested + QPoint(weather.width() / 2, weather.height() / 2)));
        QCOMPARE(weather.geometry(), expected);
    }

    void firstRunWizardPersistsSelections() {
        FirstRunWizard wizard;
        auto* scale = wizard.findChild<QSlider*>();
        const auto boxes = wizard.findChildren<QComboBox*>();
        auto* live = wizard.findChild<QCheckBox*>();
        auto* welcomeNext = wizard.findChild<QPushButton*>(QStringLiteral("continueButton"));
        auto* scaleNext = wizard.findChild<QPushButton*>(QStringLiteral("primaryButton"));
        auto* start = wizard.findChild<QPushButton*>(QStringLiteral("startButton"));
        auto* welcome = wizard.findChild<QLabel*>(QStringLiteral("welcomeTitle"));
        QVERIFY(scale && boxes.size() == 1 && live && welcomeNext && scaleNext && start);
        QVERIFY(welcome && welcome->text().contains(QStringLiteral("欢迎使用")));
        QVERIFY(!QFile::exists(AppSettings::filePath()));
        QCOMPARE(wizard.renderScale(), 0.6f);
        QCOMPARE(wizard.glassOpacity(), 1.0);
        QVERIFY(wizard.liveBackdropEnabled());
        QVERIFY(wizard.desktopCaptureEnabled());
        QCOMPARE(scale->value(), 100);
        QCOMPARE(boxes.at(0)->currentData().toDouble(), 0.60);
        QVERIFY(live->isChecked());
        wizard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        QTest::qWait(450);
        QVERIFY(wizard.grab().save(QStringLiteral("artifacts/first-run-welcome.png")));
        QVERIFY(!QFile::exists(AppSettings::filePath()));
        const QPoint fixedPosition = wizard.pos();
        QTest::mousePress(&wizard, Qt::LeftButton, Qt::NoModifier, QPoint(8, 8));
        QTest::mouseMove(&wizard, QPoint(90, 80));
        QTest::mouseRelease(&wizard, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));
        QCOMPARE(wizard.pos(), fixedPosition);
        welcomeNext->click();
        QTRY_VERIFY_WITH_TIMEOUT(!welcomeNext->isVisible(), 1500);
        scale->setValue(85);
        QVERIFY(wizard.grab().save(QStringLiteral("artifacts/first-run-scale.png")));
        scaleNext->click();
        QTRY_VERIFY_WITH_TIMEOUT(!scaleNext->isVisible(), 1500);
        boxes.at(0)->setCurrentIndex(3);
        live->setChecked(true);
        QVERIFY(wizard.grab().save(QStringLiteral("artifacts/first-run-quality.png")));
        QCOMPARE(scale->value(), 85);
        start->click();
        QCOMPARE(AppSettings().value("appearance/scale").toDouble(), 0.85);
        QCOMPARE(AppSettings().value("performance/renderScale").toDouble(), 1.25);
        QVERIFY(!AppSettings().contains("performance/renderBackend"));
        QVERIFY(AppSettings().value("appearance/liveBackdrop").toBool());
        QVERIFY(!AppSettings().contains("onboarding/completed"));
        QVERIFY(QFile::exists(AppSettings::filePath()));
    }

    void firstRunWizardShowsActualSizeWithoutResizingSurface() {
        FirstRunWizard wizard;
        wizard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        QTest::qWait(450);
        const auto pages = wizard.findChildren<QWidget*>(QStringLiteral("wizardPage"));
        QCOMPARE(pages.size(), 3);
        auto* welcomeNext = wizard.findChild<QPushButton*>(QStringLiteral("continueButton"));
        auto* scaleNext = wizard.findChild<QPushButton*>(QStringLiteral("primaryButton"));
        QVERIFY(welcomeNext && scaleNext);
        welcomeNext->click();
        QTest::qWait(90);
        QVERIFY(pages.at(1)->x() > 0 && pages.at(1)->x() < wizard.width());
        QTest::qWait(320);
        QCOMPARE(pages.at(1)->x(), 0);
        auto* slider = wizard.findChild<QSlider*>();
        auto* scaleValue = wizard.findChild<QLabel*>(QStringLiteral("scaleValue"));
        QVERIFY(slider && scaleValue);
        QVERIFY(!wizard.findChild<QFrame*>(QStringLiteral("previewPanel")));
        QVERIFY(!wizard.findChild<QFrame*>(QStringLiteral("previewCard")));
        auto* selector = dynamic_cast<ScaleSelector*>(slider->parentWidget());
        QVERIFY(selector);
        const QSize wizardSize = wizard.size();
        for (int percent : {40, 85, 100, 150, 200, 100}) {
            slider->setValue(percent);
            QApplication::processEvents();
            QCOMPARE(scaleValue->text(), QStringLiteral("%1%").arg(percent));
            QCOMPARE(wizard.size(), wizardSize);
            QCOMPARE(scaleNext->height(), 48);
            const QSize expected = DesktopWidget::cardSize(DesktopWidget::CardKind::Battery,
                0, percent / 100.0, wizard.screen()->availableGeometry());
            QCOMPARE(selector->previewSize(), expected);
            auto* actual = wizard.findChild<QWidget*>(QStringLiteral("actualSizePreview"));
            QVERIFY(actual && actual->isVisible());
            QTRY_COMPARE_WITH_TIMEOUT(actual->size(), expected, 1000);
            DesktopWidget reference(nullptr, DesktopWidget::CardKind::Battery, false,
                QStringLiteral("size-reference"), 0, true);
            reference.applyScale(percent / 100.0);
            QCOMPARE(actual->size(), reference.size());
            QFile::remove(AppSettings::filePath());
            wizard.grab().save(QStringLiteral("artifacts/wizard-scale-%1.png").arg(percent));
        }
        scaleNext->click();
        QTest::qWait(90);
        QVERIFY(pages.at(2)->x() > 0 && pages.at(2)->x() < wizard.width());
        QTest::qWait(320);
        QCOMPARE(pages.at(2)->x(), 0);
        QCOMPARE(wizard.renderScale(), 0.6f);
        QCOMPARE(wizard.font().family(), DesktopWidget::pingFangFontFamily());
        wizard.hide();
    }

    void wizardSliderStaysRoundAtFractionalScales() {
        FirstRunWizard wizard;
        wizard.setDesktopCaptureEnabled(false);
        wizard.setLiveBackdropEnabled(false, false);
        wizard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        QTest::qWait(450);
        const auto pages = wizard.findChildren<QWidget*>("wizardPage");
        wizard.findChild<QPushButton*>("continueButton")->click();
        QTRY_VERIFY(pages[1]->isVisible() && pages[1]->pos() == QPoint());
        QTest::qWait(30);
        auto* slider = wizard.findChild<QSlider*>();
        QVERIFY(slider);
        for (int percent = 40; percent <= 200; percent += 5) {
            slider->setValue(percent);
            QApplication::processEvents();
            const QImage image = slider->grab().toImage().convertToFormat(QImage::Format_ARGB32);
            QRect whiteBounds;
            int whitePixels = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor color = image.pixelColor(x, y);
                    if (color.alpha() > 235 && color.red() > 235 && color.green() > 235 && color.blue() > 235) {
                        whiteBounds |= QRect(x, y, 1, 1);
                        ++whitePixels;
                    }
                }
            }
            QVERIFY2(!whiteBounds.isEmpty(), qPrintable(QStringLiteral("No thumb at %1%").arg(percent)));
            const qreal coverage = whitePixels / qreal(whiteBounds.width() * whiteBounds.height());
            QVERIFY2(coverage > .60 && coverage < .89,
                qPrintable(QStringLiteral("Thumb is square at %1% (white coverage %2)").arg(percent).arg(coverage)));
            QVERIFY(qAbs(whiteBounds.width() - whiteBounds.height()) <= 2);
            if (percent == 105 || percent == 125 || percent == 175)
                image.save(QStringLiteral("artifacts/wizard-slider-%1.png").arg(percent));
        }
    }

    void wizardQualityPopupIsExcludedFromCapture() {
#ifndef Q_OS_WIN
        QSKIP("Checks Windows capture preflight");
#endif
#ifdef Q_OS_WIN
        ColorWindow background;
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        FirstRunWizard wizard;
        wizard.show();
        wizard.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&wizard));
        QTest::qWait(450);
        const auto pages = wizard.findChildren<QWidget*>("wizardPage");
        wizard.findChild<QPushButton*>("continueButton")->click();
        QTRY_VERIFY(pages[1]->isVisible() && pages[1]->pos() == QPoint());
        QTest::qWait(30);
        wizard.findChild<QPushButton*>("primaryButton")->click();
        QTRY_VERIFY(pages[2]->isVisible() && pages[2]->pos() == QPoint());
        QTest::qWait(80);
        QTRY_VERIFY(!wizard.m_lastCompositedBackdrop.isNull());
        HMODULE captureModule = GetModuleHandleW(L"GraphicsCapture.dll");
        MODULEINFO module{};
        QVERIFY(captureModule && GetModuleInformation(GetCurrentProcess(), captureModule, &module, sizeof(module)));
        captureModuleStart = reinterpret_cast<quintptr>(module.lpBaseOfDll);
        captureModuleEnd = captureModuleStart + module.SizeOfImage;
        captureFirstChanceExceptions = 0;
        void* handler = AddVectoredExceptionHandler(1, recordCaptureExceptions);
        QVERIFY(handler);
        const auto removeHandler = qScopeGuard([&]() { RemoveVectoredExceptionHandler(handler); });
        auto* quality = wizard.findChild<QComboBox*>();
        QVERIFY(quality);
        for (int index : {0, 1, 3}) {
            bool glass = false;
            QTimer::singleShot(0, quality, [&] {
                auto *popup = dynamic_cast<LiquidGlassMenu *>(QApplication::activePopupWidget());
                if (!popup) return;
                auto close = qScopeGuard([&] { popup->close(); });
                glass = true;
                QVERIFY(!NativeWindows::isCaptureCandidate(popup->winId()));
                const auto stack = NativeWindows::snapshot();
                const int position = NativeWindows::indexOf(stack, popup->winId());
                QVERIFY(position >= 0 && stack[position].excluded);
                const auto revision = wizard.frameRevision();
                background.color = QColor::fromHsv(index * 70, 210, 210);
                background.update();
                QTRY_VERIFY_WITH_TIMEOUT(wizard.frameRevision() > revision, 1000);
            });
            quality->showPopup();
            QVERIFY(glass);
            quality->setCurrentIndex(index);
            QTest::qWait(150);
        }
        QCOMPARE(captureFirstChanceExceptions.load(), 0);
#endif
    }

    void firstRunWizardModalRunCompletes() {
        FirstRunWizard wizard;
        auto* welcomeNext = wizard.findChild<QPushButton*>(QStringLiteral("continueButton"));
        auto* scaleNext = wizard.findChild<QPushButton*>(QStringLiteral("primaryButton"));
        auto* start = wizard.findChild<QPushButton*>(QStringLiteral("startButton"));
        const auto pages = wizard.findChildren<QWidget*>(QStringLiteral("wizardPage"));
        QVERIFY(welcomeNext && scaleNext && start);
        QCOMPARE(pages.size(), 3);
        QTimer driver;
        driver.setInterval(50);
        int visibleTicks = 0;
        connect(&driver, &QTimer::timeout, &wizard, [&]() {
            if (!wizard.isVisible())
                return;
            if (visibleTicks < 8) {
                ++visibleTicks;
                return;
            }
            if (pages.at(2)->isVisible() && pages.at(2)->pos() == QPoint()) {
                driver.stop();
                wizard.grab().save(QStringLiteral("artifacts/first-run-modal-quality.png"));
                start->click();
            } else if (pages.at(1)->isVisible() && pages.at(1)->pos() == QPoint()) {
                wizard.grab().save(QStringLiteral("artifacts/first-run-modal-scale.png"));
                scaleNext->click();
            } else if (pages.at(0)->isVisible() && pages.at(0)->pos() == QPoint()) {
                wizard.grab().save(QStringLiteral("artifacts/first-run-modal-welcome.png"));
                welcomeNext->click();
            }
        });
        driver.start();
        QTimer::singleShot(8000, &wizard, &QWidget::close);
        QVERIFY(wizard.run());
        const AppSettings saved;
        QCOMPARE(saved.value("appearance/scale").toDouble(), 1.0);
        QCOMPARE(saved.value("performance/renderScale").toDouble(), 0.60);
        QCOMPARE(saved.value("appearance/liveBackdrop").toBool(), true);
        QVERIFY(!saved.contains("appearance/blurStrength"));
        QVERIFY(!saved.contains("appearance/opacity"));
        QCOMPARE(saved.value("appearance/fontSmoothing").toInt(), 4);
        QCOMPARE(saved.value("interaction/mouseThrough").toBool(), false);
        QCOMPARE(saved.value("interaction/lowPowerRefresh").toBool(), false);
        QCOMPARE(saved.value("weather/location").toString(), QStringLiteral("北京"));
        QCOMPARE(saved.value("weather/cityId").toString(), QStringLiteral("101010100"));
        QCOMPARE(saved.value("startup/enabled").toBool(), false);
    }

    void firstRunWizardLiveBackdropAtDisplayCadence_data() {
        QTest::addColumn<bool>("capture");
        QTest::addColumn<bool>("notifications");
        QTest::newRow("live") << true << true;
        QTest::newRow("polling") << true << false;
        QTest::newRow("static") << false << true;
    }

    void animatedBackdropSource() {
        const QString marker = qEnvironmentVariable("WIDGET_TEST_BACKDROP_MARKER");
        if (marker.isEmpty()) QSKIP("Helper process for live backdrop measurements");
        QSharedMemory counter(marker);
        QVERIFY(counter.attach());
        DisplayCadenceSource background;
        background.didPaint = [&]() {
            counter.lock();
            ++*static_cast<qint64*>(counter.data());
            counter.unlock();
        };
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        const bool moving = qEnvironmentVariableIntValue("WIDGET_TEST_BACKDROP_MOVE");
        const QPoint center = background.geometry().center();
        if (moving) {
            background.setGeometry(QRect(center - QPoint(450, 310), QSize(900, 620)));
            background.patterned = true;
        }
        background.animate = qEnvironmentVariableIntValue("WIDGET_TEST_BACKDROP_ANIMATE");
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        QFile ready(marker);
        QVERIFY(ready.open(QIODevice::WriteOnly));
        ready.write("ready");
        ready.close();
        QTimer movement;
        movement.setTimerType(Qt::PreciseTimer);
        movement.setInterval(16);
        int moves = 0;
        connect(&movement, &QTimer::timeout, &background, [&]() {
            const int phase = (++moves * 7) % 800;
            const int offset = phase < 400 ? phase - 200 : 600 - phase;
            background.move(center - QPoint(450, 310) + QPoint(offset, 0));
        });
        if (moving) movement.start();
        QEventLoop loop;
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
    }

    void firstRunWizardFollowsMovingBackground() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        QTemporaryDir sourceFiles;
        const QString marker = sourceFiles.filePath("ready");
        QSharedMemory counter(marker);
        QVERIFY(counter.create(sizeof(qint64)));
        *static_cast<qint64*>(counter.data()) = 0;
        QProcess source;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("WIDGET_TEST_BACKDROP_MARKER", marker);
        environment.insert("WIDGET_TEST_BACKDROP_MOVE", "1");
        environment.insert("WIDGET_TEST_BACKDROP_ANIMATE", "0");
        source.setProcessEnvironment(environment);
        source.start(QCoreApplication::applicationFilePath(), {"animatedBackdropSource", "-o", "-", "txt"});
        const auto stopSource = qScopeGuard([&]() { source.kill(); source.waitForFinished(); });
        QVERIFY(source.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(marker), 5000);
        FirstRunWizard wizard;
        QElapsedTimer clock;
        int updates = 0;
        qint64 lastUpdate = 0;
        qint64 longestGap = 0;
        qint64 previousKey = 0;
        connect(&wizard, &QOpenGLWidget::frameSwapped, &wizard, [&]() {
            if (!clock.isValid()) return;
            const qint64 key = wizard.m_lastCompositedBackdrop.cacheKey();
            if (key && key != previousKey) {
                previousKey = key;
                const qint64 now = clock.elapsed();
                longestGap = qMax(longestGap, now - lastUpdate);
                lastUpdate = now;
                ++updates;
            }
        });
        QTimer::singleShot(1200, &wizard, [&]() { clock.start(); });
        QTimer::singleShot(4200, &wizard, &QWidget::close);
        QVERIFY(!wizard.run());
        longestGap = qMax(longestGap, clock.elapsed() - lastUpdate);
        qInfo() << "Moving background:" << updates << "updates in" << clock.elapsed()
                << "ms; longest freeze" << longestGap << "ms";
        QVERIFY2(updates >= 60, "Moving lower window starved live background delivery");
        QVERIFY2(longestGap < 250, "Moving lower window froze the backdrop for over 250 ms");
    }

    void firstRunWizardLiveBackdropAtDisplayCadence() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        QFETCH(bool, capture);
        QFETCH(bool, notifications);
        QTemporaryDir sourceFiles;
        const QString marker = sourceFiles.filePath("ready");
        QSharedMemory counter(marker);
        QVERIFY(counter.create(sizeof(qint64)));
        *static_cast<qint64*>(counter.data()) = 0;
        const auto sourceCount = [&]() {
            counter.lock();
            const qint64 frames = *static_cast<qint64*>(counter.data());
            counter.unlock();
            return frames;
        };
        qint64 sourceStart = 0;
        quint64 captureStart = 0;
        const auto cpuTime = []() -> double {
#ifdef Q_OS_WIN
            FILETIME created{}, exited{}, kernel{}, user{};
            if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
            ULARGE_INTEGER kernelTicks{}, userTicks{};
            kernelTicks.LowPart = kernel.dwLowDateTime; kernelTicks.HighPart = kernel.dwHighDateTime;
            userTicks.LowPart = user.dwLowDateTime; userTicks.HighPart = user.dwHighDateTime;
            return (kernelTicks.QuadPart + userTicks.QuadPart) / 10000.0;
#else
            return 0;
#endif
        };
        double cpuStart = 0;
        QProcess source;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("WIDGET_TEST_BACKDROP_MARKER", marker);
        environment.insert("WIDGET_TEST_BACKDROP_ANIMATE", capture ? "1" : "0");
        source.setProcessEnvironment(environment);
        source.start(QCoreApplication::applicationFilePath(), {"animatedBackdropSource", "-o", "-", "txt"});
        QVERIFY(source.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(marker), 5000);
        FirstRunWizard wizard;
        wizard.m_measureFrameStages = true;
        wizard.m_frameNotificationsEnabled = notifications;
        QList<double> frameStages[5];
        wizard.setDesktopCaptureEnabled(capture);
        int changedFrames = 0;
        int presentedFrames = 0;
        QElapsedTimer composeClock;
        qint64 composeNs = 0;
        bool measuring = false;
        qint64 lastKey = 0;
        connect(&wizard, &QOpenGLWidget::frameSwapped, &wizard, [&]() {
            if (!measuring) return;
            if (composeClock.isValid()) composeNs += composeClock.nsecsElapsed();
            ++presentedFrames;
            qint64 stageStart = 0;
            for (int stage = 0; stage < 5; ++stage) {
                const qint64 stageEnd = wizard.m_lastFrameStagesNs[stage];
                frameStages[stage].append((stageEnd - (stage == 4 ? 0 : stageStart)) / 1e6);
                stageStart = stageEnd;
            }
            const qint64 key = wizard.m_lastCompositedBackdrop.cacheKey();
            if (key != lastKey) {
                ++changedFrames;
                lastKey = key;
            }
        });
        connect(&wizard, &QOpenGLWidget::aboutToCompose, &wizard, [&]() { composeClock.start(); });
        QElapsedTimer measured;
        QTimer::singleShot(1500, &wizard, [&]() {
            wizard.makeCurrent();
            qInfo() << "Renderer:" << reinterpret_cast<const char*>(
                wizard.context()->functions()->glGetString(GL_RENDERER));
            wizard.doneCurrent();
            measuring = true;
            sourceStart = sourceCount();
            captureStart = wizard.m_captureRequestsSubmitted;
            cpuStart = cpuTime();
            measured.start();
        });
        QTimer::singleShot(4000, &wizard, &QWidget::close);
        QVERIFY(!wizard.run());
        const qint64 elapsed = measured.elapsed();
        const double cpuMsPerSecond = (cpuTime() - cpuStart) * 1000.0 / qMax<qint64>(1, elapsed);
        const quint64 captures = wizard.m_captureRequestsSubmitted - captureStart;
        const qint64 paintedSourceFrames = sourceCount() - sourceStart;
        source.kill();
        QVERIFY(source.waitForFinished());
        const qreal fps = presentedFrames * 1000.0 / elapsed;
        const qreal hz = wizard.screen()->refreshRate();
        const int sourceFrames = qRound(hz * elapsed / 1000.0);
        qInfo() << "Wizard:" << fps << "presented FPS on" << hz << "Hz display;"
                << changedFrames << "changed backdrops /" << sourceFrames << "expected display ticks; compose ms"
                << composeNs / qreal(qMax(1, presentedFrames)) / 1e6;
        qInfo() << "Source paints:" << paintedSourceFrames;
        qInfo() << "Wizard sampling" << "notifications" << notifications
                << "requests_per_second" << captures * 1000.0 / elapsed
                << "cpu_ms_per_second" << cpuMsPerSecond;
        qInfo() << "Fresh backdrop FPS:" << changedFrames * 1000.0 / elapsed;
        const char* stageNames[] = {"upload", "blur", "glass", "overlay", "total"};
        for (int stage = 0; stage < 5; ++stage) {
            auto values = frameStages[stage];
            if (values.isEmpty()) continue;
            std::sort(values.begin(), values.end());
            qInfo() << "Wizard CPU stage" << stageNames[stage]
                    << "median_ms" << values[values.size() / 2]
                    << "p95_ms" << values[qMin(values.size() - 1, qFloor(values.size() * .95))];
        }
        if (!capture)
            QVERIFY2(presentedFrames < 10, "Static wizard keeps redrawing unchanged glass");
        if (capture)
            QVERIFY2(changedFrames >= qMax<qint64>(10, paintedSourceFrames / 2), "Wizard backdrop is stale");
        QVERIFY(!QFile::exists(AppSettings::filePath()));
    }

    void draggingCardHidesApplicationWindowsButKeepsWidgets() {
        AppSettings().setValue("appearance/scale", 0.4);

        DesktopWidget dragged(nullptr, DesktopWidget::CardKind::Weather, false,
                              QStringLiteral("drag-isolation-active"), 0);
        DesktopWidget visiblePeer(nullptr, DesktopWidget::CardKind::Clock, false,
                                  QStringLiteral("drag-isolation-visible"), 0);
        DesktopWidget hiddenPeer(nullptr, DesktopWidget::CardKind::Dictionary, false,
                                 QStringLiteral("drag-isolation-hidden"), 0);
        const QPoint origin = QGuiApplication::primaryScreen()
                                  ->availableGeometry().topLeft() + QPoint(80, 80);
        dragged.move(origin);
        visiblePeer.move(origin + QPoint(dragged.width() + 40, 0));
        QWidget applicationWindow;
        applicationWindow.setWindowTitle(QStringLiteral("drag isolation application"));
        applicationWindow.setGeometry(
            QRect(origin + QPoint(40, 160), QSize(260, 150)));
        dragged.show();
        visiblePeer.show();
        hiddenPeer.hide();
        applicationWindow.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dragged));
        QVERIFY(QTest::qWaitForWindowExposed(&visiblePeer));
        QVERIFY(QTest::qWaitForWindowExposed(&applicationWindow));

        mouse(dragged, QEvent::MouseButtonPress, {30, 30},
              origin + QPoint(30, 30), Qt::LeftButton, Qt::LeftButton);
        mouse(dragged, QEvent::MouseMove, {70, 30},
              origin + QPoint(70, 30), Qt::NoButton, Qt::LeftButton);
        QVERIFY(dragged.isVisible());
        QVERIFY(visiblePeer.isVisible());
        QVERIFY(!hiddenPeer.isVisible());
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(
            !IsWindowVisible(reinterpret_cast<HWND>(applicationWindow.winId())),
            1000);
        QVERIFY(!IsIconic(reinterpret_cast<HWND>(applicationWindow.winId())));
#endif

        mouse(dragged, QEvent::MouseButtonRelease, {70, 30},
              dragged.pos() + QPoint(70, 30), Qt::LeftButton, Qt::NoButton);
        QVERIFY(visiblePeer.isVisible());
        QVERIFY(!hiddenPeer.isVisible());
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(
            IsWindowVisible(reinterpret_cast<HWND>(applicationWindow.winId())),
            1000);
#endif

        // 取消和失去焦点应使用相同的窗口恢复路径。
        const QPoint secondOrigin = dragged.pos();
        mouse(dragged, QEvent::MouseButtonPress, {30, 30},
              secondOrigin + QPoint(30, 30), Qt::LeftButton, Qt::LeftButton);
        mouse(dragged, QEvent::MouseMove, {70, 30},
              secondOrigin + QPoint(70, 30), Qt::NoButton, Qt::LeftButton);
        QVERIFY(visiblePeer.isVisible());
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(
            !IsWindowVisible(reinterpret_cast<HWND>(applicationWindow.winId())),
            1000);
        QVERIFY(!IsIconic(reinterpret_cast<HWND>(applicationWindow.winId())));
#endif
        QEvent ungrab(QEvent::UngrabMouse);
        QApplication::sendEvent(&dragged, &ungrab);
        QVERIFY(visiblePeer.isVisible());
        QVERIFY(!hiddenPeer.isVisible());
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(
            IsWindowVisible(reinterpret_cast<HWND>(applicationWindow.winId())),
            1000);
#endif
    }

    void captureSkipsUnsupportedToolWindows() {
#ifdef Q_OS_WIN
        ColorWindow background;
        const QPoint center = QGuiApplication::primaryScreen()->availableGeometry().center();
        background.setGeometry(QRect(center - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        QVERIFY(NativeWindows::isCaptureCandidate(background.winId()));
        ColorWindow tool;
        tool.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        tool.color = QColor(20, 40, 220);
        tool.setGeometry(background.geometry());
        tool.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tool));
        const HWND toolWindow = reinterpret_cast<HWND>(tool.winId());
        const LONG_PTR toolStyle = GetWindowLongPtrW(toolWindow, GWL_EXSTYLE);
        QVERIFY(toolStyle & WS_EX_TOOLWINDOW);
        QVERIFY(!(toolStyle & WS_EX_APPWINDOW));
        QVERIFY(!NativeWindows::isCaptureCandidate(tool.winId()));
        const auto stack = NativeWindows::snapshot();
        const int position = NativeWindows::indexOf(stack, tool.winId());
        QVERIFY(position >= 0 && !stack[position].excluded && stack[position].opaque);
        for (const auto& window : stack)
            if (window.desktop) QVERIFY(!window.excluded);
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.move(center - QPoint(100, 70));
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTest::qWait(100);

        tool.hide();
        QTest::qWait(50);
        DesktopCapture::grab(glass.geometry(), 1, glass.winId());
        HMODULE captureModule = GetModuleHandleW(L"GraphicsCapture.dll");
        MODULEINFO module{};
        QVERIFY(captureModule && GetModuleInformation(GetCurrentProcess(), captureModule, &module, sizeof(module)));
        captureModuleStart = reinterpret_cast<quintptr>(module.lpBaseOfDll);
        captureModuleEnd = captureModuleStart + module.SizeOfImage;
        captureFirstChanceExceptions = 0;
        void* handler = AddVectoredExceptionHandler(1, recordCaptureExceptions);
        QVERIFY(handler);
        const auto removeHandler = qScopeGuard([&]() { RemoveVectoredExceptionHandler(handler); });
        // 工具窗口区域交由壁纸补齐，不把不受支持的像素标记为有效。
        tool.show();
        glass.raise();
        QTest::qWait(50);
        const auto excludedFrame = DesktopCapture::grab(glass.geometry(), 1, glass.winId());
        QVERIFY(!excludedFrame.image.isNull());
        QVERIFY(!excludedFrame.valid.contains(excludedFrame.image.rect().center()));
        tool.hide();
        QTest::qWait(50);
        // 隐藏工具窗口后，普通窗口仍应提供实时有效像素。
        for (int attempt = 0; attempt < 3; ++attempt) {
            const auto frame = DesktopCapture::grab(glass.geometry(), 1, glass.winId());
            QVERIFY(!frame.image.isNull());
            const QPoint sample = frame.image.rect().center();
            QVERIFY(frame.valid.contains(sample));
            QVERIFY(frame.image.pixelColor(sample).red() > 170);
            QTest::qWait(30);
        }
        bool completed = false;
        DesktopCapture::request(glass.geometry(), 1, glass.winId(), &glass,
            [&](DesktopCapture::Frame frame) {
                const QPoint sample = frame.image.rect().center();
                completed = !frame.image.isNull() && frame.valid.contains(sample)
                    && frame.image.pixelColor(sample).red() > 170;
            });
        QTRY_VERIFY_WITH_TIMEOUT(completed, 3000);
        // APPWINDOW 会使工具窗口成为有效捕获源，不能一概排除。
        SetWindowLongPtrW(toolWindow, GWL_EXSTYLE, toolStyle | WS_EX_APPWINDOW);
        const auto restoreStyle = qScopeGuard([&]() { SetWindowLongPtrW(toolWindow, GWL_EXSTYLE, toolStyle); });
        tool.show();
        glass.raise();
        QTest::qWait(50);
        QVERIFY(NativeWindows::isCaptureCandidate(tool.winId()));
        const auto frame = DesktopCapture::grab(glass.geometry(), 1, glass.winId());
        QVERIFY(!frame.image.isNull());
        const QPoint sample = frame.image.rect().center();
        QVERIFY(frame.valid.contains(sample));
        QVERIFY(frame.image.pixelColor(sample).blue() > 170);
        QCOMPARE(captureFirstChanceExceptions.load(), 0);
#else
        QSKIP("Requires Windows Graphics Capture");
#endif
    }

    void liveBackdropAndStableCapture() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows compositor");
#endif
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        ColorWindow background;
        background.setGeometry(QRect(area.center() - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass glass;
        glass.move(background.pos() + QPoint(180, 120));
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QVERIFY(glass.excluded());
        QColor initialBackdrop;
        QElapsedTimer initialCaptureClock;
        initialCaptureClock.start();
        do {
            initialBackdrop = centerPixel(glass);
            if (initialBackdrop.red() > 170)
                break;
            QTest::qWait(50);
        } while (initialCaptureClock.elapsed() < 6000);
        QVERIFY2(initialBackdrop.red() > 170,
                 qPrintable(QStringLiteral("initial backdrop rgba(%1,%2,%3,%4)")
                                .arg(initialBackdrop.red()).arg(initialBackdrop.green())
                                .arg(initialBackdrop.blue()).arg(initialBackdrop.alpha())));
        // 验证内部排除路径保留背景二维细节，不通过拉伸边缘像素填补组件区域。
        background.centerStripe = QColor(20, 210, 45);
        background.repaint();
        QColor observed;
        QTRY_VERIFY_WITH_TIMEOUT((observed = centerPixel(glass),
                                  observed.green() > 155 && observed.red() < 120), 3500);
        glass.grabFramebuffer().save("artifacts/live-pattern.png");
        for (int frame = 0; frame < 12; ++frame) {
            QTest::qWait(35);
            const QColor color = centerPixel(glass);
            QVERIFY2(color.green() > 155 && color.red() < 120,
                     qPrintable(QStringLiteral("stable frame %1 sampled rgba(%2,%3,%4,%5)")
                                    .arg(frame).arg(color.red()).arg(color.green())
                                    .arg(color.blue()).arg(color.alpha())));
#ifdef Q_OS_WIN
            DWORD affinity = 0;
            QVERIFY(GetWindowDisplayAffinity(reinterpret_cast<HWND>(glass.winId()), &affinity));
            QCOMPARE(affinity, DWORD(0x0));
#endif
        }
        const QPoint original = glass.pos();
        mouse(glass, QEvent::MouseButtonPress, {50, 50}, original + QPoint(50, 50), Qt::LeftButton, Qt::LeftButton);
        QVERIFY(!glass.dragging());
        for (int i = 1; i <= 20; ++i) {
            const QPoint global = original + QPoint(50 + i * 3, 50);
            mouse(glass, QEvent::MouseMove, {50, 50}, global, Qt::NoButton, Qt::LeftButton);
            QTest::qWait(16);
            const QColor color = centerPixel(glass);
            QVERIFY2(color.green() > 155 && color.red() < 120,
                     qPrintable(QStringLiteral("drag frame %1 sampled rgba(%2,%3,%4,%5)")
                                    .arg(i).arg(color.red()).arg(color.green())
                                    .arg(color.blue()).arg(color.alpha())));
        }
        QVERIFY(glass.dragging());
        mouse(glass, QEvent::MouseButtonRelease, {50, 50}, glass.pos() + QPoint(50, 50), Qt::LeftButton, Qt::NoButton);
        QVERIFY(!glass.dragging());
        // 隐藏场景不能继续定时重绘。
        glass.hide();
        QTest::qWait(100);
        const quint64 revision = glass.frameRevision();
        QTest::qWait(150);
        QCOMPARE(glass.frameRevision(), revision);
    }

    void draggingKeepsInteractiveRenderCadence() {
        TestGlass glass;
        // 隔离场景调度与捕获回调，验证静态卡片拖动时能独立按交互频率绘制。
        glass.setDesktopCaptureEnabled(false);
        glass.move(QGuiApplication::primaryScreen()->availableGeometry().center()
                   - QPoint(glass.width() / 2, glass.height() / 2));
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTest::qWait(80);

        const QPoint origin = glass.pos();
        mouse(glass, QEvent::MouseButtonPress, {30, 30}, origin + QPoint(30, 30),
              Qt::LeftButton, Qt::LeftButton);
        mouse(glass, QEvent::MouseMove, {60, 30}, origin + QPoint(60, 30),
              Qt::NoButton, Qt::LeftButton);
        QVERIFY(glass.dragging());
        QScreen* dragScreen = QGuiApplication::screenAt(glass.frameGeometry().center());
        qreal refreshRate = dragScreen ? dragScreen->refreshRate() : 60.0;
        if (!qIsFinite(refreshRate) || refreshRate < 24.0)
            refreshRate = 60.0;
        const int expectedInterval = qBound(
            2, qFloor(1000.0 / qMin<qreal>(refreshRate, 500.0)), 42);
        QCOMPARE(glass.refreshInterval(), expectedInterval);
        const quint64 startRevision = glass.frameRevision();
        QTest::qWait(140);
        QVERIFY2(glass.frameRevision() >= startRevision + 3,
                 qPrintable(QStringLiteral("drag produced only %1 frames in 140 ms")
                                .arg(glass.frameRevision() - startRevision)));

        mouse(glass, QEvent::MouseButtonRelease, {60, 30}, glass.pos() + QPoint(60, 30),
              Qt::LeftButton, Qt::NoButton);
        QVERIFY(!glass.dragging());
    }

    void desktopDragUsesSameWorkWithLiveOnAndOff() {
        DesktopDragGlass lower;
        DesktopDragGlass moving;
        TestGlass panel;
        const QPoint center = QGuiApplication::primaryScreen()->availableGeometry().center();
        panel.setLiveBackdropEnabled(true, false);
        panel.move(center + QPoint(110, 10));
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        lower.move(center - QPoint(110, 70));
        moving.move(center - QPoint(30, 45));
        lower.show();
        moving.show();
        moving.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&moving));
        for (const bool live : {false, true}) {
            lower.setLiveBackdropEnabled(live);
            moving.setLiveBackdropEnabled(live);
            const QPoint origin = moving.pos();
            mouse(moving, QEvent::MouseButtonPress, {30, 30}, origin + QPoint(30, 30),
                  Qt::LeftButton, Qt::LeftButton);
            mouse(moving, QEvent::MouseMove, {60, 30}, origin + QPoint(60, 30),
                  Qt::NoButton, Qt::LeftButton);
            QVERIFY(moving.dragging());
            QTest::qWait(150);
            QCOMPARE(lower.m_backdropTimer->interval(), 10000);
            QCOMPARE(moving.m_backdropTimer->interval(), moving.activeDisplayInterval());
            // 按下鼠标前已排队的 WGC 请求允许完成，拖动期间不能继续补充。
            QTRY_VERIFY_WITH_TIMEOUT(!moving.m_capturesInFlight && !lower.m_capturesInFlight, 2000);
            const quint64 lowerRevision = lower.frameRevision();
            const quint64 movingRevision = moving.frameRevision();
            const quint64 panelRequests = panel.m_captureRequestsSubmitted;
            int steps = 0;
            QTimer movement;
            movement.setInterval(moving.activeDisplayInterval());
            connect(&movement, &QTimer::timeout, &moving, [&]() {
                mouse(moving, QEvent::MouseMove, {60, 30},
                    origin + QPoint(60 + (++steps % 24), 30), Qt::NoButton, Qt::LeftButton);
            });
            movement.start();
            QTest::qWait(700);
            movement.stop();
            qInfo() << "Drag live=" << live << "frames=" << moving.frameRevision() - movingRevision
                    << "peer frames=" << lower.frameRevision() - lowerRevision;
            QCOMPARE(lower.frameRevision(), lowerRevision);
            QVERIFY(moving.frameRevision() > movingRevision + 10);
            QVERIFY(panel.m_captureRequestsSubmitted > panelRequests);
            QVERIFY(!moving.m_capturesInFlight);
            mouse(moving, QEvent::MouseButtonRelease, {60, 30}, moving.pos() + QPoint(60, 30),
                  Qt::LeftButton, Qt::NoButton);
            QCOMPARE(lower.m_backdropTimer->interval(), live ? qMax(100, lower.activeDisplayInterval()) : 10000);
            QTest::qWait(150);
        }
        lower.setLiveBackdropEnabled(false);
        moving.setLiveBackdropEnabled(false);
        auto removed = std::make_unique<DesktopDragGlass>();
        lower.setLiveBackdropEnabled(true);
        removed->move(center);
        removed->show();
        removed->raise();
        QVERIFY(QTest::qWaitForWindowExposed(removed.get()));
        mouse(*removed, QEvent::MouseButtonPress, {30, 30}, center + QPoint(30, 30),
              Qt::LeftButton, Qt::LeftButton);
        mouse(*removed, QEvent::MouseMove, {60, 30}, center + QPoint(60, 30),
              Qt::NoButton, Qt::LeftButton);
        QVERIFY(removed->dragging());
        QCOMPARE(lower.m_backdropTimer->interval(), 10000);
        removed.reset();
        QCOMPARE(lower.m_backdropTimer->interval(), qMax(100, lower.activeDisplayInterval()));
        QVERIFY(lower.m_frameListenerActive);
        lower.setLiveBackdropEnabled(false);
    }

    void systemScreenshotModeIncludesGlassWithoutFeedback() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows display affinity and screen capture");
#endif
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        ColorWindow background;
        background.setGeometry(QRect(area.center() - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));

        TestGlass glass;
        glass.overlay = QColor(25, 220, 50);
        glass.move(background.pos() + QPoint(180, 120));
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(glass).green() > 160, 6000);

        glass.captureMode(true);
        QTest::qWait(50);
        DWORD affinity = 0;
        QVERIFY(GetWindowDisplayAffinity(reinterpret_cast<HWND>(glass.winId()), &affinity));
        QCOMPARE(affinity, DWORD(0x0));
        const QImage screenshot = glass.screen()->grabWindow(
            0, glass.x(), glass.y(), glass.width(), glass.height()).toImage();
        QVERIFY(!screenshot.isNull());
        QVERIFY2(screenshot.pixelColor(screenshot.rect().center()).green() > 150,
                 "system screenshot omitted the glass card");
        QVERIFY(screenshot.save("artifacts/system-screenshot-visible.png"));

        // 系统截图期间暂停实时采样，避免变化的下层窗口把卡片反馈到自身材质。
        background.color = QColor(20, 60, 215);
        background.update();
        QTest::qWait(300);
        QVERIFY(centerPixel(glass).green() > 160);

        glass.captureMode(false);
        QVERIFY(GetWindowDisplayAffinity(reinterpret_cast<HWND>(glass.winId()), &affinity));
        QCOMPARE(affinity, DWORD(0x0));
    }

    void lowerWidgetIncludedWithoutFeedback() {
        ColorWindow background;
        background.color = QColor(20, 30, 180);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass lower;
        lower.overlay = QColor(25, 220, 50);
        lower.move(background.pos() + QPoint(150, 100));
        lower.show();
        lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        TestGlass upper;
        upper.move(lower.pos());
        upper.show();
        upper.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&upper));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).green() > 160, 3000);
        upper.grabFramebuffer().save("artifacts/lower-widget.png");
        for (int i = 0; i < 8; ++i) {
            QTest::qWait(50);
            QVERIFY(centerPixel(upper).green() > 160);
        }
        lower.hide();
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).blue() > 140, 1500);
    }

    void repeatedOverlapDoesNotAccumulateBrightness() {
        ColorWindow background;
        background.color = QColor(18, 34, 92);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));

        TestGlass lower;
        lower.overlay = QColor(35, 170, 95, 210);
        lower.move(background.pos() + QPoint(170, 130));
        lower.show(); lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));

        TestGlass upper;
        upper.setRefractionPower(1.32f);
        upper.move(lower.pos());
        upper.show(); upper.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&upper));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).green() > 100, 4000);
        QTest::qWait(250);

        QVector<int> brightnesses;
        for (int pass = 0; pass < 14; ++pass) {
            upper.move(lower.pos() + QPoint(96, 0));
            upper.captureDesktopBackdrop();
            QTest::qWait(80);
            upper.move(lower.pos());
            upper.captureDesktopBackdrop();
            QTest::qWait(100);
            const QColor sample = centerPixel(upper);
            const int brightness = sample.red() + sample.green() + sample.blue();
            brightnesses.append(brightness);
        }
        const auto stableBegin = brightnesses.cbegin() + brightnesses.size() / 2;
        const auto stableEnd = brightnesses.cend();
        const auto [minimum, maximum] = std::minmax_element(stableBegin, stableEnd);
        QVERIFY2(*maximum - *minimum <= 15,
                 qPrintable(QStringLiteral("Settled overlap brightness drifted by %1")
                                .arg(*maximum - *minimum)));
    }

    void defaultMacTextPreservesSavedSmoothingChoice_data() {
        QTest::addColumn<int>("previous");
        QTest::newRow("default") << -1;
        QTest::newRow("legacy-settings-off") << -2;
        for (int level = 0; level <= 5; ++level)
            QTest::newRow(qPrintable(QString::number(level))) << level;
    }

    void defaultMacTextPreservesSavedSmoothingChoice() {
        QFETCH(int, previous);
        if (previous >= 0)
            DesktopWidget::setGlobalFontSmoothing(previous);
        else if (previous == -2) {
            QSettings().setValue("appearance/fontSmoothing", 0);
            QDir().mkpath(QFileInfo(AppSettings::filePath()).absolutePath());
            QFile file(AppSettings::filePath());
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(R"({"version":4,"widgets":[]})");
        } else
            QCOMPARE(AppSettings().value("appearance/fontSmoothing").toInt(), 4);
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Clock, false);
        const int expected = previous >= 0 ? previous : previous == -2 ? 0 : 4;
        QCOMPARE(DesktopWidget::globalFontSmoothing(), expected);
        QCOMPARE(AppSettings().value("appearance/fontSmoothing").toInt(), expected);
        const QFont font = AppFonts::displayFont(16);
        QCOMPARE(font.family(), DesktopWidget::pingFangFontFamily());
        QCOMPARE(bool(font.styleStrategy() & QFont::NoAntialias), expected == 0);
        if (expected > 0) {
            QVERIFY(font.styleStrategy() & QFont::PreferAntialias);
            QVERIFY(font.styleStrategy() & QFont::NoSubpixelAntialias);
        }
    }

    void globalFontSmoothingProfiles() {
        for (int level = 0; level <= 3; ++level) {
            DesktopWidget::setGlobalFontSmoothing(level);
            QCOMPARE(DesktopWidget::globalFontSmoothing(), level);
            QCOMPARE(AppSettings().value("appearance/fontSmoothing").toInt(), level);
            QFont font(DesktopWidget::pingFangFontFamily());
            DesktopWidget::applyFontSmoothing(font);
            if (level == 0)
                QVERIFY(int(font.styleStrategy()) & int(QFont::NoAntialias));
            else
                QVERIFY(int(font.styleStrategy()) & int(QFont::PreferAntialias));
        }
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void fontSmoothingChangesRenderedCoverage() {
        const auto renderText = [](int level) {
            DesktopWidget::setGlobalFontSmoothing(level);
            QImage image(260, 100, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::TextAntialiasing, level > 0);
            QFont font(DesktopWidget::pingFangFontFamily(), 48, QFont::DemiBold);
            DesktopWidget::applyFontSmoothing(font);
            painter.setFont(font);
            painter.setPen(Qt::white);
            ResponsiveLayout::drawSingleLine(painter, image.rect(), Qt::AlignCenter, QStringLiteral("Aa 26"));
            painter.end();
            return image;
        };
        const QImage aliased = renderText(0);
        const QImage smoothed = renderText(3);
        QVERIFY(aliased != smoothed);
        int aliasedPartial = 0;
        int smoothedPartial = 0;
        for (int y = 0; y < aliased.height(); ++y) {
            for (int x = 0; x < aliased.width(); ++x) {
                const int a0 = qAlpha(aliased.pixel(x, y));
                const int a1 = qAlpha(smoothed.pixel(x, y));
                aliasedPartial += a0 > 0 && a0 < 255;
                smoothedPartial += a1 > 0 && a1 < 255;
            }
        }
        QVERIFY2(smoothedPartial > aliasedPartial,
                 qPrintable(QStringLiteral("partial alpha pixels: off=%1 on=%2")
                                .arg(aliasedPartial).arg(smoothedPartial)));
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void fontSmoothingRefreshesOpenGalleryPreviews() {
        DesktopWidget::setGlobalFontSmoothing(0);
        WidgetLibraryDialog library;
        QFrame* tile = nullptr;
        for (QFrame* candidate : library.findChildren<QFrame*>(QStringLiteral("widgetTile"))) {
            if (candidate->property("tileKind").toInt() == 2
                && candidate->property("tileVariant").toInt() == 8) {
                tile = candidate;
                break;
            }
        }
        QVERIFY(tile);
        const QImage aliased = tile->grab().toImage();
        DesktopWidget::setGlobalFontSmoothing(3);
        const QImage smoothed = tile->grab().toImage();
        QVERIFY(!aliased.isNull());
        QVERIFY2(aliased != smoothed,
                 "The open gallery kept the preview rendered with the previous font setting");
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void customTextRetainsNativeCoverageAtFractionalScale() {
        // 变换后的文字应与原生字号直接绘制一致，不能先栅格化再缩放。
        const QString text = QStringLiteral("添加小组件 时钟 28.4 Aa");
        for (int level : {2, 3}) {
            DesktopWidget::setGlobalFontSmoothing(level);
            for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
                for (qreal uiScale : {.7, 1.0}) {
                    for (int size : {12, 16, 28}) {
                        QImage actual(1100, 160, QImage::Format_ARGB32_Premultiplied);
                        actual.setDevicePixelRatio(dpr);
                        actual.fill(Qt::transparent);
                        QFont font(DesktopWidget::pingFangFontFamily());
                        font.setPixelSize(size);
                        DesktopWidget::applyFontSmoothing(font);
                        const QPointF baseline(16.25, 60.25);
                        QPainter painter(&actual);
                        painter.scale(uiScale, uiScale);
                        painter.setFont(font);
                        painter.setPen(Qt::white);
                        QVERIFY(ResponsiveLayout::drawHighQualityText(painter, baseline, text));
                        painter.end();

                        QImage expected(actual.size(), actual.format());
                        expected.fill(Qt::transparent);
                        font.setPointSizeF(size * dpr * uiScale * 72 / 96);
                        font.setStyleStrategy(static_cast<QFont::StyleStrategy>(
                            font.styleStrategy() | QFont::NoSubpixelAntialias));
                        QPainter reference(&expected);
                        reference.setFont(font);
                        reference.setPen(Qt::white);
                        reference.setRenderHint(QPainter::TextAntialiasing);
                        QVERIFY(ClearTypeText::draw(reference,
                            baseline * (dpr * uiScale), text));
                        reference.end();
                        expected.setDevicePixelRatio(dpr);
                        QCOMPARE(actual, expected);
                    }
                }
            }
        }
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void textPreservesFractionalGlyphPosition() {
        const auto render = [](const QPointF& baseline) {
            QImage image(240, 80, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            QFont font(DesktopWidget::pingFangFontFamily());
            font.setPixelSize(16);
            DesktopWidget::applyFontSmoothing(font);
            painter.setFont(font);
            painter.setPen(Qt::white);
            ClearTypeText::draw(painter, baseline, QStringLiteral("时钟 28.4"));
            painter.end();
            return image;
        };
        const QImage integer = render(QPointF(16, 36));
        const QImage x = render(QPointF(16.25, 36));
        const QImage y = render(QPointF(16, 36.25));
        QVERIFY(integer != x);
        QVERIFY(integer != y);
        QCOMPARE(x, render(QPointF(16.26, 36)));
        QCOMPARE(x, render(QPointF(17.25, 36)).copy(1, 0, 240, 80));
    }

    void customRasterizerPreservesCountersAndMixedScripts() {
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(96);
        font.setStyleStrategy(QFont::NoSubpixelAntialias);
        QPoint offset;
        const QImage mask = ClearTypeText::coverage(font, QStringLiteral("O"), &offset);
        QVERIFY(!mask.isNull());
        // O 的中央必须保留空洞，检测轮廓绕向填充而非简单叠加包围框。
        const QPoint center(mask.width() / 2, mask.height() / 2);
        QCOMPARE(qRed(mask.pixel(center)), 0);
        int solid = 0, partial = 0;
        for (int y = 0; y < mask.height(); ++y)
            for (int x = 0; x < mask.width(); ++x) {
                const QRgb pixel = mask.pixel(x, y);
                QCOMPARE(qRed(pixel), qGreen(pixel));
                QCOMPARE(qGreen(pixel), qBlue(pixel));
                solid += qRed(pixel) == 255;
                partial += qRed(pixel) > 0 && qRed(pixel) < 255;
            }
        QVERIFY(solid > 100 && partial > 100);
        font.setWeight(QFont::DemiBold);
        const QImage bold = ClearTypeText::coverage(font, QStringLiteral("O"));
        qint64 normalInk = 0, boldInk = 0;
        for (int y = 0; y < mask.height(); ++y)
            for (int x = 0; x < mask.width(); ++x) normalInk += qRed(mask.pixel(x, y));
        for (int y = 0; y < bold.height(); ++y)
            for (int x = 0; x < bold.width(); ++x) boldInk += qRed(bold.pixel(x, y));
        QVERIFY2(boldInk > normalInk * 1.08, "Semibold lost its stroke weight when extracting outlines");
        font.setWeight(QFont::Normal);
        font.setStyleStrategy(QFont::NoAntialias);
        const QImage binary = ClearTypeText::coverage(font, QStringLiteral("O"));
        QVERIFY(binary != mask);
        for (int y = 0; y < binary.height(); ++y)
            for (int x = 0; x < binary.width(); ++x)
                QVERIFY(qRed(binary.pixel(x, y)) == 0 || qRed(binary.pixel(x, y)) == 255);
        font.setPixelSize(24);
        font.setStyleStrategy(QFont::PreferAntialias);
        for (const QString& text : {QStringLiteral("天气 16° 06:33"),
             QStringLiteral("office e\u0301 Å"), QStringLiteral("العربية")}) {
            const QImage shaped = ClearTypeText::coverage(font, text);
            QVERIFY(!shaped.isNull());
            int ink = 0;
            for (int y = 0; y < shaped.height(); ++y)
                for (int x = 0; x < shaped.width(); ++x)
                    ink += qGray(shaped.pixel(x, y)) > 0;
            QVERIFY(ink > 60);
        }
    }

    void glassRimHighlightsStayVisibleInBothThemes() {
        PipelineProbe scene;
        scene.resize(460, 220);
        scene.setNoiseAmount(0);
        scene.addGlassObject({}, QSizeF(460, 220));
        scene.setGlassObjectCornerRadius(0, 35);
        QImage background(690, 330, QImage::Format_RGB32);
        background.fill(QColor(24, 55, 65));
        scene.setBackgroundImage(background);
        scene.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scene));
        const qreal dpr = scene.devicePixelRatioF();
        for (bool dark : {false, true}) {
            scene.setDarkModeEnabled(dark);
            for (float quality : {.6f, 1.f, 1.5f}) {
                scene.setRenderScale(quality);
                const QImage image = scene.grabFramebuffer();
                const int cx = image.width() / 2, cy = image.height() / 2;
                const int center = qGray(image.pixel(cx, cy));
                int top = 0, bottom = 0;
                for (int depth = 0; depth < qCeil(3 * dpr); ++depth) {
                    if (qAlpha(image.pixel(cx, depth)) > 220)
                        top = qMax(top, qGray(image.pixel(cx, depth)));
                    if (qAlpha(image.pixel(cx, image.height() - depth - 1)) > 220)
                        bottom = qMax(bottom, qGray(image.pixel(cx, image.height() - depth - 1)));
                }
                QVERIFY2(top > center + 12, "Upper rim reflection disappeared");
                QVERIFY2(bottom > center + 5, "Lower rim reflection disappeared");
                QVERIFY(qAbs(qGray(image.pixel(cx, qRound(12 * dpr))) - center) <= 1);
                QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
                QVERIFY(image.save(QString("artifacts/rim-%1-%2.png").arg(dark ? "dark" : "light").arg(quality)));
            }
        }
    }

    void weatherReferenceWithCustomTextAndRim() {
        DesktopWidget weather(nullptr, DesktopWidget::CardKind::Weather, false,
                              "weather-custom-text-reference", 1, true);
        weather.setDesktopLayerEnabled(false);
        weather.setDesktopCaptureEnabled(false);
        weather.setAnimationEnabled(false);
        const qreal dpr = weather.devicePixelRatioF();
        weather.m_widgetScale = 328.0 / (CardMetrics::gridBaseCell() * dpr);
        weather.setFixedSize(qRound(688 / dpr), qRound(328 / dpr));
        weather.setGlassRadius(LiquidGlassStyle::cardCornerRadius() * weather.m_widgetScale);
        weather.m_weatherLocation = QStringLiteral("天心区");
        weather.m_weatherTemperature = "16";
        weather.m_weatherDescription = QStringLiteral("多云");
        weather.m_weatherHigh = "20";
        weather.m_weatherLow = "16";
        weather.m_weatherCode = 1;
        const QString times[] = {QStringLiteral("6时"), "06:33", QStringLiteral("7时"),
                                 QStringLiteral("8时"), QStringLiteral("9时"), QStringLiteral("10时")};
        for (int i = 0; i < 6; ++i)
            weather.m_weatherHours.append({times[i], QString::number(i < 4 ? 16 : 17 + i - 4), 1});
        QImage background(688, 328, QImage::Format_RGB32);
        background.fill(QColor(24, 55, 65));
        weather.setBackgroundImage(background);
        weather.show();
        QVERIFY(QTest::qWaitForWindowExposed(&weather));
        for (int level : {3, 4}) {
            DesktopWidget::setGlobalFontSmoothing(level);
            for (bool dark : {false, true}) {
                weather.setDarkModeEnabled(dark);
                QVERIFY(weather.grabFramebuffer().save(QString("artifacts/weather-custom-%1-%2.png")
                    .arg(dark ? "dark" : "light").arg(level)));
            }
        }
    }

    void galleryPreviewsUseNativePixels() {
        DesktopWidget::setGlobalFontSmoothing(3);
        const QSize box(204, 128);
        for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
            const QImage image = DesktopWidget::renderPreview(
                DesktopWidget::CardKind::Dictionary, 0, box, dpr);
            QVERIFY(!image.isNull());
            QCOMPARE(image.devicePixelRatio(), dpr);
            QCOMPARE(image.size(), QSize(qRound(128 * dpr), qRound(128 * dpr)));
        }
        WidgetLibraryDialog library;
        library.selectCategory(1);
        // 布局和层级变化可能调整 QObject 子对象次序。
        auto* tile = library.m_tiles.first();
        QVERIFY(tile);
        const qreal dpr = tile->devicePixelRatioF();
        const QImage reference = DesktopWidget::renderPreview(
            DesktopWidget::CardKind::Battery, 0, tile->size(), dpr,
            DesktopWidget::PreviewSurface::GalleryGlass);
        const int centerAlpha = reference.pixelColor(reference.rect().center()).alpha();
        QVERIFY(centerAlpha > 0 && centerAlpha < 240);
        QImage rendered(tile->size() * dpr, reference.format());
        rendered.setDevicePixelRatio(dpr);
        rendered.fill(Qt::transparent);
        QPainter tilePainter(&rendered);
        tile->render(&tilePainter, QPoint(), QRegion(), QWidget::DrawChildren);
        tilePainter.end();
        rendered.save(QStringLiteral("artifacts/preview-native-tile.png"));
        reference.save(QStringLiteral("artifacts/preview-native-reference.png"));
        // The new rim adds depth at the perimeter; card content remains a
        // one-to-one native-pixel copy with no resampling.
        const int inset = qCeil(24 * dpr);
        const QRect content = reference.rect().adjusted(inset, inset, -inset, -inset);
        QVERIFY(!content.isEmpty());
        QCOMPARE(rendered.copy(content), reference.copy(content));
        QVERIFY(rendered != reference);
        for (auto* nav : library.m_navButtons) {
            const QPixmap icon = nav->icon().pixmap(QSize(27, 27), 2.0);
            QCOMPARE(icon.size(), QSize(54, 54));
            QCOMPARE(icon.devicePixelRatio(), 2.0);
        }
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void galleryDictionaryTextAppearance() {
        DesktopWidget::setGlobalFontSmoothing(3);
        WidgetLibraryDialog library;
        library.prepareBackdrop();
        library.selectCategory(4);
        library.show();
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTest::qWait(400);
        QVERIFY(library.grab().save(QStringLiteral("artifacts/gallery-dictionary-native.png")));
        QCOMPARE(qApp->font().family(), DesktopWidget::pingFangFontFamily());
        for (QWidget* control : library.findChildren<QWidget*>())
            QCOMPARE(control->font().family(), DesktopWidget::pingFangFontFamily());
        library.hide();
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void fontSmoothingReachesGalleryControls() {
        DesktopWidget::setGlobalFontSmoothing(0);
        WidgetLibraryDialog library;
        QFont menuFont(DesktopWidget::pingFangFontFamily());
        menuFont.setPixelSize(16);
        DesktopWidget::applyFontSmoothing(menuFont);
        LiquidGlassMenu menu(menuFont);
        auto* nav = library.findChild<QPushButton*>(QStringLiteral("navSelected"));
        auto* search = library.findChild<QLineEdit*>();
        QVERIFY(nav);
        QVERIFY(search);
        for (int level = 0; level <= 3; ++level) {
            DesktopWidget::setGlobalFontSmoothing(level);
            for (QWidget* control : {static_cast<QWidget*>(nav),
                                     static_cast<QWidget*>(search),
                                     static_cast<QWidget*>(&menu)}) {
                const auto strategy = control->font().styleStrategy();
                if (level == 0)
                    QVERIFY(int(strategy) & int(QFont::NoAntialias));
                else
                    QVERIFY(int(strategy) & int(QFont::PreferAntialias));
                QCOMPARE(bool(strategy & QFont::NoSubpixelAntialias), level != 0);
            }
        }
        WidgetLibraryDialog newlyOpened;
        for (QWidget* control : newlyOpened.findChildren<QWidget*>()) {
            if (!qobject_cast<QLabel*>(control)
                && !qobject_cast<QPushButton*>(control)
                && !qobject_cast<QLineEdit*>(control))
                continue;
            const auto strategy = control->font().styleStrategy();
            QVERIFY(int(strategy) & int(QFont::PreferAntialias));
            QVERIFY(int(strategy) & int(QFont::NoSubpixelAntialias));
        }
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void enablingLiveBackdropRefreshesStationaryCard() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows compositor");
#endif
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        ColorWindow background;
        background.color = QColor(210, 35, 25);
        background.setGeometry(QRect(area.center() - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));

        ToggleLiveGlass glass;
        glass.setLiveBackdropEnabled(false);
        QCOMPARE(glass.m_backdropTimer->interval(), 10000);
        glass.move(background.pos() + QPoint(180, 120));
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));

        glass.setLiveBackdropEnabled(true);
        QCOMPARE(glass.m_backdropTimer->interval(), qMax(100, glass.activeDisplayInterval()));
        QVERIFY(glass.m_frameListenerActive);
        QVERIFY(glass.m_backdropTimer->isActive());
        QColor observed;
        QTRY_VERIFY_WITH_TIMEOUT((observed = centerPixel(glass), observed.red() > 170), 3000);
        background.color = QColor(20, 205, 45);
        background.repaint();
        QTRY_VERIFY_WITH_TIMEOUT((observed = centerPixel(glass),
                                  observed.green() > 155 && observed.red() < 120), 3000);
        // 合法的纯色帧不能被捕获空洞检测误判为失败并替换成旧帧。
        for (const QColor color : {QColor(Qt::black), QColor(Qt::white), QColor(20, 40, 210)}) {
            background.color = color;
            background.repaint();
            QTRY_VERIFY_WITH_TIMEOUT((observed = centerPixel(glass),
                qAbs(observed.red() - color.red()) < 60
                && qAbs(observed.green() - color.green()) < 60
                && qAbs(observed.blue() - color.blue()) < 60), 3000);
        }
    }

    void stationaryLiveRenderingIsDrivenByBackgroundChanges() {
        ToggleLiveGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.setAnimationEnabled(false);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        glass.setLiveBackdropEnabled(true);
        QCOMPARE(glass.refreshInterval(), glass.activeDisplayInterval());
        QTest::qWait(100);
        quint64 revision = glass.frameRevision();
        QTest::qWait(250);
        qInfo() << "Unchanged live surface frames in 250 ms:" << glass.frameRevision() - revision;
        QCOMPARE(glass.frameRevision(), revision);
        QImage changed(200, 140, QImage::Format_RGB32);
        changed.fill(Qt::cyan);
        glass.setBackgroundImage(changed);
        QTRY_VERIFY_WITH_TIMEOUT(glass.frameRevision() > revision, 1000);

        glass.setLiveBackdropEnabled(false);
        QTest::qWait(100);
        revision = glass.frameRevision();
        QTest::qWait(150);
        QCOMPARE(glass.frameRevision(), revision);
        glass.setLiveBackdropEnabled(true);
        glass.hide();
        QTest::qWait(80);
        revision = glass.frameRevision();
        QTest::qWait(150);
        QCOMPARE(glass.frameRevision(), revision);
        glass.show();
        QTRY_VERIFY_WITH_TIMEOUT(glass.frameRevision() > revision, 1500);
        glass.setMouseThroughEnabled(true);
        glass.setLowPowerRefreshEnabled(true);
        QCOMPARE(glass.refreshInterval(), 250);
        glass.setLiveBackdropEnabled(false);
    }

    void desktopWidgetFollowsLiveWallpaperHost() {
#ifndef Q_OS_WIN
        QSKIP("Requires a native Windows wallpaper host");
#else
        // 模拟动态壁纸的桌面宿主，验证不会直接回退到静态壁纸文件。
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"WorkerW";
        type.lpfnWndProc = [](HWND window, UINT message, WPARAM wParam, LPARAM lParam) -> LRESULT {
            if (message == WM_NCCREATE) {
                SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(
                    reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
            }
            if (message == WM_PAINT) {
                PAINTSTRUCT paint{};
                HDC dc = BeginPaint(window, &paint);
                const auto* color = reinterpret_cast<COLORREF*>(GetWindowLongPtrW(window, GWLP_USERDATA));
                HBRUSH brush = CreateSolidBrush(color ? *color : RGB(0, 0, 0));
                RECT bounds{};
                GetClientRect(window, &bounds);
                FillRect(dc, &bounds, brush);
                DeleteObject(brush);
                EndPaint(window, &paint);
                return 0;
            }
            return DefWindowProcW(window, message, wParam, lParam);
        };
        QVERIFY(RegisterClassW(&type));
        const auto unregister = qScopeGuard([&]() { UnregisterClassW(type.lpszClassName, type.hInstance); });
        COLORREF color = RGB(220, 30, 20);
        QScreen* screen = QGuiApplication::primaryScreen();
        const QPoint center = screen->availableGeometry().center();
        const qreal dpr = screen->devicePixelRatio();
        // This fixture exercises a capturable wallpaper host. Unsupported tool-only
        // HWNDs are covered separately by captureSkipsUnsupportedToolWindows.
        HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_APPWINDOW, type.lpszClassName, L"Live wallpaper regression",
            WS_POPUP, qRound((center.x() - 350) * dpr), qRound((center.y() - 300) * dpr),
            qRound(700 * dpr), qRound(600 * dpr), nullptr, nullptr, type.hInstance, &color);
        QVERIFY(host);
        const auto destroy = qScopeGuard([&]() { DestroyWindow(host); NativeWindows::invalidate(); });
        ShowWindow(host, SW_SHOWNOACTIVATE);
        SetWindowPos(host, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        QVERIFY(NativeWindows::isCaptureCandidate(reinterpret_cast<WId>(host)));
        const auto stack = NativeWindows::snapshot();
        const int hostIndex = NativeWindows::indexOf(stack, reinterpret_cast<WId>(host));
        QVERIFY(hostIndex >= 0 && stack[hostIndex].desktop && !stack[hostIndex].excluded);
        AppSettings().setValue("appearance/scale", 0.4);
        DesktopWidget widget(nullptr, DesktopWidget::CardKind::Battery, false,
                             QStringLiteral("live-wallpaper-probe"), 0);
        // 隔离用户已经打开的桌面卡片。
        widget.setDesktopLayerEnabled(false);
        widget.setWindowFlag(Qt::WindowStaysOnTopHint);
        widget.move(center - QPoint(widget.width() / 2, widget.height() / 2));
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto backdropColor = [&]() {
            const QImage& frame = widget.m_lastCompositedBackdrop;
            return frame.isNull() ? QColor() : frame.pixelColor(frame.width() / 2, frame.height() / 2);
        };
        QTRY_VERIFY_WITH_TIMEOUT(backdropColor().red() > 180 && backdropColor().blue() < 80, 4000);
        color = RGB(20, 30, 220);
        InvalidateRect(host, nullptr, FALSE);
        QTRY_VERIFY_WITH_TIMEOUT(backdropColor().blue() > 180 && backdropColor().red() < 80, 1500);
        widget.setLiveBackdropEnabled(false);
        QTest::qWait(100);
        const QImage frozen = widget.m_lastCompositedBackdrop;
        color = RGB(20, 220, 30);
        InvalidateRect(host, nullptr, FALSE);
        QTest::qWait(200);
        QCOMPARE(widget.m_lastCompositedBackdrop, frozen);
        widget.setLiveBackdropEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(backdropColor().green() > 180 && backdropColor().blue() < 80, 1500);
#endif
    }

    void stationaryLiveBackdropFollowsAnimation() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        ColorWindow background;
        const QPoint center = QGuiApplication::primaryScreen()->availableGeometry().center();
        background.setGeometry(QRect(center - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        ToggleLiveGlass glass;
        glass.move(center - QPoint(100, 70));
        glass.setLiveBackdropEnabled(true);
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTest::qWait(500);
        int sourceFrames = 0;
        int changedFrames = 0;
        qint64 lastKey = glass.m_lastCompositedBackdrop.cacheKey();
        QTimer animation;
        animation.setInterval(glass.activeDisplayInterval());
        animation.setTimerType(Qt::PreciseTimer);
        connect(&animation, &QTimer::timeout, &background, [&]() {
            background.color = QColor::fromHsv((++sourceFrames * 23) % 360, 220, 210);
            background.update();
        });
        connect(&glass, &QtGlassFlowScene::frameRendered, &glass, [&]() {
            const qint64 key = glass.m_lastCompositedBackdrop.cacheKey();
            if (key != lastKey) {
                ++changedFrames;
                lastKey = key;
            }
        });
        animation.start();
        const int firstPaintedFrame = background.paintedFrames;
        QTest::qWait(2000);
        animation.stop();
        // 排空最后两次在途捕获，再比较已经实际绘制的源帧，而非定时器请求次数。
        QTest::qWait(glass.activeDisplayInterval() * 2);
        const int actualSourceFrames = background.paintedFrames - firstPaintedFrame;
        qInfo() << "Stationary backdrop:" << changedFrames << "changes /"
                << actualSourceFrames << "painted source frames;" << sourceFrames << "requested frames";
        QVERIFY(changedFrames >= qMax(20, actualSourceFrames / 2));
        glass.setLiveBackdropEnabled(false);
    }

    void captureSurvivesResizeRecreationAndCancelledReceivers() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        ColorWindow background;
        const QPoint center = QGuiApplication::primaryScreen()->availableGeometry().center();
        background.setGeometry(QRect(center - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        for (int cycle = 0; cycle < 12; ++cycle) {
            auto glass = std::make_unique<ToggleLiveGlass>();
            glass->move(center - QPoint(100, 70));
            glass->setLiveBackdropEnabled(true);
            glass->show();
            glass->raise();
            QVERIFY(QTest::qWaitForWindowExposed(glass.get()));
            background.resize(cycle % 2 ? QSize(620, 440) : QSize(680, 500));
            background.color = cycle % 2 ? QColor(20, 205, 45) : QColor(210, 35, 25);
            background.repaint();
            QTRY_VERIFY_WITH_TIMEOUT(!glass->m_lastCompositedBackdrop.isNull()
                && (cycle % 2
                    ? glass->m_lastCompositedBackdrop.pixelColor(glass->m_lastCompositedBackdrop.rect().center()).green() > 150
                    : glass->m_lastCompositedBackdrop.pixelColor(glass->m_lastCompositedBackdrop.rect().center()).red() > 170), 3000);
            for (int toggle = 0; toggle < 6; ++toggle) {
                glass->setLiveBackdropEnabled(false);
                glass->setRenderScale(toggle % 2 ? 1.0f : .5f);
                glass->setLiveBackdropEnabled(true);
            }
            // 保持请求在接收窗口销毁时仍然运行，验证回调生命周期。
            DesktopCapture::request(glass->frameGeometry(), 1, glass->winId(), glass.get(),
                                    [](DesktopCapture::Frame) {});
            glass.reset();
            QTest::qWait(20);
        }
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), false);
    }

    void liveCaptureSoak() {
#ifdef Q_OS_WIN
        const int duration = qMax(3000, qEnvironmentVariableIntValue("WIDGET_STRESS_MS"));
        ColorWindow background;
        const QPoint center = QGuiApplication::primaryScreen()->availableGeometry().center();
        background.setGeometry(QRect(center - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        ToggleLiveGlass glass;
        glass.move(center - QPoint(100, 70));
        glass.setLiveBackdropEnabled(true);
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        int sourceFrames = 0;
        QTimer animation;
        animation.setInterval(16);
        animation.setTimerType(Qt::PreciseTimer);
        connect(&animation, &QTimer::timeout, &background, [&]() {
            background.color = QColor::fromHsv((++sourceFrames * 13) % 360, 230, 210);
            background.update();
            if (sourceFrames % 60 == 0)
                background.resize(sourceFrames % 120 ? QSize(620, 440) : QSize(680, 500));
        });
        animation.start();
        QTest::qWait(3000); // 预热驱动、着色器和捕获池。
        PROCESS_MEMORY_COUNTERS_EX initial{};
        initial.cb = sizeof(initial);
        QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&initial), sizeof(initial)));
        DWORD initialHandles = 0;
        QVERIFY(GetProcessHandleCount(GetCurrentProcess(), &initialHandles));
        const DWORD initialGdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        QElapsedTimer elapsed;
        elapsed.start();
        int changes = 0;
        QImage previous = glass.m_lastCompositedBackdrop;
        while (elapsed.elapsed() < duration) {
            const quint64 revision = glass.frameRevision();
            QTest::qWait(250);
            QVERIFY(glass.frameRevision() > revision);
            if (glass.m_lastCompositedBackdrop != previous) {
                ++changes;
                previous = glass.m_lastCompositedBackdrop;
            }
        }
        animation.stop();
        PROCESS_MEMORY_COUNTERS_EX finalMemory{};
        finalMemory.cb = sizeof(finalMemory);
        QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&finalMemory), sizeof(finalMemory)));
        DWORD finalHandles = 0;
        QVERIFY(GetProcessHandleCount(GetCurrentProcess(), &finalHandles));
        const DWORD finalGdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        qInfo() << "Soak ms:" << elapsed.elapsed() << "source frames:" << sourceFrames
                << "changed samples:" << changes
                << "private bytes:" << initial.PrivateUsage << finalMemory.PrivateUsage
                << "handles:" << initialHandles << finalHandles
                << "GDI:" << initialGdi << finalGdi;
        QVERIFY(changes >= duration / 1000);
        QVERIFY(finalMemory.PrivateUsage <= initial.PrivateUsage + 64 * 1024 * 1024);
        QVERIFY(finalHandles <= initialHandles + 64);
        QVERIFY(finalGdi <= initialGdi + 8);
        glass.setLiveBackdropEnabled(false);
#else
        QSKIP("Requires Windows Graphics Capture");
#endif
    }

    void dragThresholdAndCancellation() {
        LiquidGlassWidget glass;
        glass.setDesktopCaptureEnabled(false);
        glass.move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(60, 60));
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QPoint original = glass.pos();
        mouse(glass, QEvent::MouseButtonPress, {40, 40}, original + QPoint(40, 40), Qt::LeftButton, Qt::LeftButton);
        mouse(glass, QEvent::MouseMove, {41, 40}, original + QPoint(41, 40), Qt::NoButton, Qt::LeftButton);
        QCOMPARE(glass.pos(), original);
        mouse(glass, QEvent::MouseMove, {70, 40}, original + QPoint(70, 40), Qt::NoButton, Qt::LeftButton);
#ifdef Q_OS_WIN
        QVERIFY(GetWindowLongPtrW(reinterpret_cast<HWND>(glass.winId()), GWL_EXSTYLE) & WS_EX_TOPMOST);
#endif
        QEvent ungrab(QEvent::UngrabMouse);
        QApplication::sendEvent(&glass, &ungrab);
#ifdef Q_OS_WIN
        QVERIFY(!(GetWindowLongPtrW(reinterpret_cast<HWND>(glass.winId()), GWL_EXSTYLE) & WS_EX_TOPMOST));
#endif
    }

    void cloakedWindowDoesNotEraseLowerCard() {
#ifdef Q_OS_WIN
        ColorWindow background;
        background.color = QColor(20, 30, 180);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass lower;
        lower.overlay = QColor(25, 220, 50);
        lower.move(background.pos() + QPoint(150, 100));
        lower.show();
        lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        ColorWindow cloaked;
        cloaked.setGeometry(lower.geometry().adjusted(-20, -20, 20, 20));
        cloaked.show();
        QVERIFY(QTest::qWaitForWindowExposed(&cloaked));
        using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, const void*, DWORD);
        const auto setAttribute = reinterpret_cast<SetAttribute>(
            GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
        QVERIFY(setAttribute);
        const BOOL cloak = TRUE;
        QVERIFY(SUCCEEDED(setAttribute(reinterpret_cast<HWND>(cloaked.winId()), 13, &cloak, sizeof(cloak))));
        TestGlass upper;
        upper.move(lower.pos());
        upper.show();
        upper.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&upper));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).green() > 160, 1000);
#endif
    }

    void samplingStaticCardMustNotRepaintIt() {
        TestGlass lower;
        lower.setDesktopCaptureEnabled(false);
        lower.overlay = QColor(25, 220, 50);
        lower.move(QGuiApplication::primaryScreen()->availableGeometry().center());
        lower.show();
        lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        QTest::qWait(100);
        const auto revision = lower.frameRevision();
        for (int i = 0; i < 5; ++i) {
            const auto image = LiquidGlassWidget::captureDesktopComposite(lower.screen(), lower.geometry());
            QVERIFY(!image.isNull());
            QVERIFY(image.pixelColor(image.rect().center()).green() > 160);
        }
        QCOMPARE(lower.frameRevision(), revision);
        const quint64 reads = lower.snapshotReadbacks();
        QElapsedTimer cached;
        cached.start();
        for (int i = 0; i < 2000; ++i)
            QVERIFY(!lower.surfaceSnapshot().isNull());
        QCOMPARE(lower.snapshotReadbacks(), reads);
        qInfo() << "2000 cached snapshots:" << cached.nsecsElapsed() / 1000 << "us; additional GPU readbacks: 0";
    }

    void everyCardPairComposites_data() {
        QTest::addColumn<int>("lowerKind");
        QTest::addColumn<int>("upperKind");
        const char* names[] = {"battery", "weather", "clock", "dictionary"};
        for (int lower = 0; lower < 4; ++lower)
            for (int upper = 0; upper < 4; ++upper)
                QTest::newRow(qPrintable(QString("%1-behind-%2").arg(names[lower], names[upper]))) << lower << upper;
    }

    void everyCardPairComposites() {
        QFETCH(int, lowerKind);
        QFETCH(int, upperKind);
        AppSettings().setValue("appearance/scale", 0.4);
        ColorWindow background;
        background.color = QColor(14, 22, 32);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(250, 170), QSize(500, 340)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        DesktopWidget lower(nullptr, static_cast<DesktopWidget::CardKind>(lowerKind), false);
        DesktopWidget upper(nullptr, static_cast<DesktopWidget::CardKind>(upperKind), false);
        for (DesktopWidget* widget : {&lower, &upper}) {
            widget->setDesktopLayerEnabled(false);
            widget->setDesktopCaptureEnabled(false);
            widget->setWindowFlag(Qt::WindowStaysOnTopHint);
            widget->setAnimationEnabled(false);
            widget->move(background.pos() + QPoint(80, 70));
            QImage source(200, 140, QImage::Format_RGB32);
            source.fill(QColor(42, 60, 90));
            widget->setBackgroundImage(source);
            widget->show();
            widget->raise();
            QVERIFY(QTest::qWaitForWindowExposed(widget));
        }
        QTest::qWait(70);
        const QImage snapshot = lower.surfaceSnapshot();
        QVERIFY(!snapshot.isNull());
        // 验证真实电量、天气、时钟与词典内容，包含首帧后未再次重绘的卡片。
        for (int frame = 0; frame < 6; ++frame) {
            const QImage actual = LiquidGlassWidget::captureDesktopComposite(lower.screen(), lower.geometry(), &upper);
            QVERIFY(!actual.isNull());
            QImage expected(actual.size(), QImage::Format_RGB32);
            expected.fill(background.color);
            QPainter painter(&expected);
            painter.drawImage(expected.rect(), lower.surfaceSnapshot());
            painter.end();
            qint64 error = 0;
            int samples = 0;
            for (int y = 8; y < actual.height() - 8; y += 4) {
                for (int x = 8; x < actual.width() - 8; x += 4) {
                    const QColor a = actual.pixelColor(x, y), b = expected.pixelColor(x, y);
                    error += qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) + qAbs(a.blue() - b.blue());
                    ++samples;
                }
            }
            QVERIFY2(error / qreal(qMax(1, samples) * 3) < 3.0,
                     qPrintable(QString("Missing/distorted lower card: mean channel error %1").arg(error / qreal(samples * 3))));
            QTest::qWait(10);
        }
    }

    void movingLowerCardUpdatesWithoutDesktopCapture() {
        ColorWindow background;
        background.color = QColor(20, 30, 180);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass lower;
        lower.overlay = QColor(25, 220, 50);
        lower.move(background.pos() + QPoint(150, 100));
        lower.show();
        lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        TestGlass upper;
        upper.setLowPowerRefreshEnabled(true); // 外部捕获间隔为 250 毫秒。
        upper.move(lower.pos());
        upper.show();
        upper.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&upper));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).green() > 160, 1500);
        QElapsedTimer latency;
        latency.start();
        lower.overlay = QColor(220, 25, 40);
        lower.update();
        while (latency.elapsed() < 150 && centerPixel(upper).red() < 160)
            QTest::qWait(5);
        QVERIFY2(centerPixel(upper).red() > 160, "Widget-to-widget update waited for the slow desktop capture");
        qInfo() << "Lower card update with 250 ms desktop cadence:" << latency.elapsed() << "ms";
        const QColor overlapping = centerPixel(upper);
        lower.move(lower.pos() + QPoint(240, 0));
        QColor uncovered;
        QTRY_VERIFY_WITH_TIMEOUT((uncovered = centerPixel(upper),
            qAbs(uncovered.red() - overlapping.red())
            + qAbs(uncovered.green() - overlapping.green())
            + qAbs(uncovered.blue() - overlapping.blue()) > 80), 250);
        upper.setLowPowerRefreshEnabled(false);
    }

    void foregroundNeverBecomesBackdrop_data() {
        QTest::addColumn<bool>("topmost");
        QTest::addColumn<bool>("translucent");
        QTest::newRow("normal") << false << false;
        QTest::newRow("topmost") << true << false;
        QTest::newRow("translucent-topmost") << true << true;
    }

    void foregroundNeverBecomesBackdrop() {
        QFETCH(bool, topmost);
        QFETCH(bool, translucent);
        ColorWindow background;
        background.setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
        background.color = QColor(20, 45, 215);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        // 显式建立背景与玻璃的原生层级，不依赖普通工具窗口显示后的默认位置。
        background.raise();
        TestGlass glass;
        glass.setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
        glass.setRefractionPower(1.32f);
        glass.move(background.pos() + QPoint(160, 120));
        glass.show();
        glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(glass).blue() > 170, 1500);
        ColorWindow foreground;
        foreground.setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
        if (translucent)
            foreground.setWindowOpacity(0.65);
        foreground.setGeometry(QRect(glass.pos() + QPoint(90, -30), QSize(160, 210)));
        foreground.show();
        foreground.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&foreground));
        for (int i = 0; i < 8; ++i) {
            foreground.move(glass.pos() + QPoint(35 + i * 10, -30));
            QTest::qWait(25);
            const auto image = LiquidGlassWidget::captureDesktopComposite(glass.screen(), glass.geometry(), &glass);
            QVERIFY(!image.isNull());
            // 验证包括遮挡半边在内的整个着色器输入，折射可能将这些像素带到可见边缘。
            for (int y = 8; y < image.height() - 8; y += 10)
                for (int x = 8; x < image.width() - 8; x += 10) {
                    const auto pixel = image.pixelColor(x, y);
                    QVERIFY2(pixel.blue() > 170 && pixel.red() < 65,
                             "Foreground contaminated the cached/refraction backdrop");
                }
            QVERIFY(centerPixel(glass).red() < 80);
        }
        foreground.hide();
        background.color = QColor(25, 180, 50);
        background.update();
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(glass).green() > 140, 1500);
    }

    void foregroundDoesNotEraseLowerGlass() {
        ColorWindow background;
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass lower, upper;
        lower.overlay = QColor(25, 220, 50);
        lower.move(background.pos() + QPoint(150, 100));
        upper.move(lower.pos());
        lower.show(); lower.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&lower));
        upper.show(); upper.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&upper));
        QTRY_VERIFY_WITH_TIMEOUT(centerPixel(upper).green() > 160, 1500);
        ColorWindow foreground;
        foreground.setGeometry(QRect(upper.pos() + QPoint(90, -10), QSize(150, 160)));
        foreground.show(); foreground.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&foreground));
        QTest::qWait(80);
        const auto image = LiquidGlassWidget::captureDesktopComposite(upper.screen(), upper.geometry(), &upper);
        QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(image.rect().center()).green() > 160);
    }

    void coldCaptureUsesOnlyValidExternalPixels() {
        ColorWindow background;
        background.color = QColor(20, 45, 215);
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.move(background.pos() + QPoint(160, 120));
        glass.show(); glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        ColorWindow foreground;
        foreground.setGeometry(QRect(glass.pos() + QPoint(95, -30), QSize(160, 210)));
        foreground.show(); foreground.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&foreground));
        QTest::qWait(60);
        // 系统截图允许包含组件，但内部背景必须排除目标卡片与前景，保留未遮挡桌面。
        const QImage image = LiquidGlassWidget::captureDesktopComposite(
            glass.screen(), glass.geometry(), &glass);
        QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(image.width() / 5, image.height() / 2).blue() > 170);
        QVERIFY(image.pixelColor(image.width() * 4 / 5, image.height() / 2)
                    != foreground.color);
    }

    void captureRejectsChangedLowerStack() {
        ColorWindow background;
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().center()
                                     - QPoint(300, 220), QSize(600, 440)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass glass;
        glass.move(background.pos() + QPoint(160, 120));
        glass.show(); glass.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        auto frame = DesktopCapture::grab(glass.geometry(), glass.devicePixelRatioF(), glass.winId());
        QVERIFY(!frame.image.isNull());
        bool delivered = false;
        bool movingDelivered = false;
        DesktopCapture::request(glass.geometry(), glass.devicePixelRatioF(), glass.winId(), &glass,
            [&delivered](DesktopCapture::Frame result) {
                QVERIFY2(result.image.isNull(), "Queued frame from a former lower window was accepted");
                delivered = true;
            });
        DesktopCapture::request(glass.geometry(), glass.devicePixelRatioF(), glass.winId(), &glass,
            [&movingDelivered](DesktopCapture::Frame result) {
                QVERIFY2(result.image.isNull(), "Moving target mode accepted a former lower window");
                movingDelivered = true;
            }, 0, false, true);
        background.raise();
        QVERIFY(!DesktopCapture::validate(frame));
        QTRY_VERIFY_WITH_TIMEOUT(delivered, 1500);
        QTRY_VERIFY_WITH_TIMEOUT(movingDelivered, 1500);
    }

    void libraryOwnsNoDesktopWindowAndCancelsDrags() {
#ifdef Q_OS_WIN
        AppSettings().setValue("appearance/scale", 0.4);
        DesktopWidget owner(nullptr, DesktopWidget::CardKind::Clock, false);
        owner.move(QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(150, 100));
        owner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&owner));
        for (int i = 0; i < 6; ++i) {
            const QPoint point = owner.pos();
            mouse(owner, QEvent::MouseButtonPress, {30, 30}, point + QPoint(30, 30), Qt::LeftButton, Qt::LeftButton);
            mouse(owner, QEvent::MouseMove, {60, 30}, point + QPoint(60, 30), Qt::NoButton, Qt::LeftButton);
            QVERIFY(NativeWindows::isTopmost(owner.winId()));
            owner.showWidgetLibrary();
            QVERIFY(QTest::qWaitForWindowExposed(owner.m_library));
            QVERIFY(!NativeWindows::isTopmost(owner.winId()));
            QCOMPARE(GetWindow(reinterpret_cast<HWND>(owner.m_library->winId()), GW_OWNER), HWND(nullptr));
            DesktopWidget added(nullptr, DesktopWidget::CardKind::Weather, false);
            added.move(owner.pos() + QPoint(200, 0));
            added.show();
            QVERIFY(QTest::qWaitForWindowExposed(&added));
            QVERIFY(!NativeWindows::isTopmost(added.winId()));
            // 图库打开时，拖动卡片仍需位于图库下方。
            const QPoint second = owner.pos();
            mouse(owner, QEvent::MouseButtonPress, {30, 30}, second + QPoint(30, 30), Qt::LeftButton, Qt::LeftButton);
            mouse(owner, QEvent::MouseMove, {60, 30}, second + QPoint(60, 30), Qt::NoButton, Qt::LeftButton);
            const auto stack = NativeWindows::snapshot();
            QVERIFY(NativeWindows::indexOf(stack, owner.m_library->winId()) < NativeWindows::indexOf(stack, owner.winId()));
            mouse(owner, QEvent::MouseButtonRelease, {60, 30}, owner.pos() + QPoint(60, 30), Qt::LeftButton, Qt::NoButton);
            QVERIFY(!NativeWindows::isTopmost(owner.winId()));
            owner.m_library->hide();
            QTest::qWait(30);
        }
#endif
    }

    void libraryHidesApplicationsForWholeSessionAndRestoresOnExit() {
#ifdef Q_OS_WIN
        AppSettings().setValue("appearance/liveBackdrop", false);
        QWidget application;
        application.setWindowTitle(QStringLiteral("Gallery restore regression"));
        application.resize(280, 160);
        application.show();
        QVERIFY(QTest::qWaitForWindowExposed(&application));
        const HWND window = reinterpret_cast<HWND>(application.winId());
        QWidget frameless;
        frameless.setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        frameless.setWindowTitle(QStringLiteral("Frameless gallery restore regression"));
        frameless.resize(220, 140);
        frameless.show();
        QVERIFY(QTest::qWaitForWindowExposed(&frameless));
        const HWND framelessWindow = reinterpret_cast<HWND>(frameless.winId());
        QWidget alreadyHidden;
        alreadyHidden.winId();
        TestGlass unshownCard;
        QVERIFY(!unshownCard.internalWinId());
        TestGlass card;
        card.setDesktopCaptureEnabled(false);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        {
            WidgetLibraryDialog library;
            QVERIFY(!library.internalWinId());
            library.prepareBackdrop();
            QVERIFY(!unshownCard.internalWinId());
            QVERIFY(!library.internalWinId());
            QTRY_VERIFY_WITH_TIMEOUT(!IsWindowVisible(window), 1000);
            QTRY_VERIFY_WITH_TIMEOUT(!IsWindowVisible(framelessWindow), 1000);
            library.show();
            QVERIFY(QTest::qWaitForWindowExposed(&library));
            QTest::qWait(350);
            QVERIFY(card.isVisible());
            QVERIFY(!IsIconic(window));
            library.notifyWidgetDragStarted(0);
            library.notifyWidgetDragFinished(0);
            QVERIFY(!IsWindowVisible(window));
            library.closeGallery();
            QTRY_VERIFY_WITH_TIMEOUT(!library.isVisible(), 1000);
            QTRY_VERIFY_WITH_TIMEOUT(IsWindowVisible(window), 1000);
            QTRY_VERIFY_WITH_TIMEOUT(IsWindowVisible(framelessWindow), 1000);
            library.prepareBackdrop();
            QTRY_VERIFY_WITH_TIMEOUT(!IsWindowVisible(window), 1000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(IsWindowVisible(window), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(IsWindowVisible(framelessWindow), 1000);
        QVERIFY(!IsWindowVisible(reinterpret_cast<HWND>(alreadyHidden.winId())));
#endif
    }

    void librarySearchesAllVariantsAndUsesNaturalGridSizes() {
        AppSettings().setValue("appearance/scale", 1.0);
        const quint64 beforeRaster = ClearTypeText::rasterDrawCount();
        QElapsedTimer clock;
        clock.start();
        WidgetLibraryDialog library;
        qInfo() << "gallery_constructor_ms" << clock.nsecsElapsed() / 1e6;
        QCOMPARE(ClearTypeText::rasterDrawCount(), beforeRaster);
        QCOMPARE(library.m_tiles.first()->size(), QSize(library.scaled(145), library.scaled(145)));
        QCOMPARE(library.m_tiles.at(4)->size(), QSize(library.scaled(145) * 2 + library.scaled(12), library.scaled(145)));
        QCOMPARE(library.m_tiles.at(5)->size(), QSize(library.scaled(145) * 2 + library.scaled(12), library.scaled(145) * 2 + library.scaled(12)));
        library.selectCategory(3);
        QSet<int> clockVariants;
        for (int i = 0; i < library.m_tileLayout->count(); ++i) {
            const auto* tile = library.m_tileLayout->itemAt(i)->widget();
            QCOMPARE(tile->property("tileCategory").toInt(), 3);
            clockVariants.insert(tile->property("tileVariant").toInt());
        }
        QCOMPARE(clockVariants, (QSet<int>{0, 1, 2, 3, 4, 5, 6, 7, 8}));
        library.selectCategory(0);
        // 所有组件分区保留全部变体，搜索不受建议列表限制。
        for (QFrame* tile : library.m_tiles)
            QVERIFY(library.m_tileLayout->indexOf(tile) >= 0);
        library.m_search->setText(QStringLiteral("词典详情"));
        QCOMPARE(library.m_tileLayout->count(), 1);
        QCOMPARE(library.m_tileLayout->itemAt(0)->widget(), library.m_tiles.at(10));
        library.m_search->clear();
        library.resize(600, 440);
        library.applyTileFilter();
        for (QFrame* tile : library.m_tiles) {
            int row, col, rows, cols;
            library.m_tileLayout->getItemPosition(library.m_tileLayout->indexOf(tile), &row, &col, &rows, &cols);
            QVERIFY(col + cols <= library.tileColumnCount());
        }
    }

    void libraryRepeatedFilteringAndIdlePerformance() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog library;
        library.prepareBackdrop();
        library.show();
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTest::qWait(450);
        library.m_search->setText(QStringLiteral("词典详情"));
        QCOMPARE(library.m_tileLayout->count(), 1);
        QLayoutItem* item = library.m_tileLayout->itemAt(0);
        QElapsedTimer elapsed;
        elapsed.start();
        for (int i = 0; i < 200; ++i)
            library.m_search->setText(i % 2 ? QStringLiteral("词典详情 ") : QStringLiteral(" 词典详情"));
        qInfo() << "gallery_unchanged_search_us" << elapsed.nsecsElapsed() / 200000.0;
        QCOMPARE(library.m_tileLayout->itemAt(0), item);
        library.m_search->clear();
        QList<double> searchTimes;
        for (int i = 0; i < 30; ++i) {
            elapsed.restart();
            library.m_search->setText(i % 2 ? QStringLiteral("天气") : QStringLiteral("时钟"));
            searchTimes.append(elapsed.nsecsElapsed() / 1e6);
        }
        std::sort(searchTimes.begin(), searchTimes.end());
        qInfo() << "gallery_filter_ms_median" << searchTimes.at(searchTimes.size() / 2)
            << "p95" << searchTimes.at(qMin(searchTimes.size() - 1, qsizetype(searchTimes.size() * .95)));
        library.m_search->clear();
        QTest::qWait(300);
        const auto revision = library.frameRevision();
        QTest::qWait(250);
        QCOMPARE(library.frameRevision(), revision);
        QVERIFY(!library.m_liveBackdropTimer.isActive());
        library.hide();
        const auto hiddenRevision = library.frameRevision();
        QTest::qWait(150);
        QCOMPARE(library.frameRevision(), hiddenRevision);
    }

    void libraryHonorsGlobalLiveBackdropSetting() {
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), false);
        WidgetLibraryDialog staticLibrary;
        QVERIFY(!staticLibrary.liveBackdropEnabled());
        QCOMPARE(staticLibrary.m_blurRadius, LiquidGlassStyle::kBlurRadius);
        QCOMPARE(staticLibrary.glassOpacity(), 1.0f);
        staticLibrary.prepareBackdrop();
        staticLibrary.show();
        QVERIFY(QTest::qWaitForWindowExposed(&staticLibrary));
        QTest::qWait(400);
        QVERIFY(!staticLibrary.m_liveBackdropTimer.isActive());
        staticLibrary.hide();

        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), true);
        WidgetLibraryDialog liveLibrary;
        QVERIFY(liveLibrary.liveBackdropEnabled());
        liveLibrary.prepareBackdrop();
        liveLibrary.show();
        QVERIFY(QTest::qWaitForWindowExposed(&liveLibrary));
        QTRY_VERIFY_WITH_TIMEOUT(liveLibrary.m_liveBackdropTimer.isActive(), 1000);
        const int interval = liveLibrary.m_liveBackdropTimer.interval();
        QVERIFY(interval == liveLibrary.activeDisplayInterval()
                || interval == qMax(1, liveLibrary.activeDisplayInterval() / 2)
                || interval == qMax(100, liveLibrary.activeDisplayInterval()));
        liveLibrary.hide();
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), false);
    }

    void libraryLiveBackdropFollowsAnimatedWindow() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), true);
        AppSettings().setValue(QStringLiteral("performance/renderScale"), 0.5);
        ColorWindow background;
        QScreen* output = QGuiApplication::screenAt(QCursor::pos());
        if (!output)
            output = QGuiApplication::primaryScreen();
        background.setGeometry(output->availableGeometry());
        WidgetLibraryDialog library;
        library.prepareBackdrop();
        // Opening the gallery hides ordinary apps. Present the test source
        // again underneath it to exercise live capture after opening.
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        library.show();
        library.raise();
        library.activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTRY_VERIFY_WITH_TIMEOUT(library.m_liveBackdropTimer.isActive(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!library.m_backdropCanvas.isNull(), 2000);

        const int interval = library.activeDisplayInterval();
        background.color = QColor(20, 90, 180);
        background.update();
        const quint64 warmupSamples = library.m_liveBackdropSamples;
        QTRY_VERIFY_WITH_TIMEOUT(library.m_liveBackdropSamples > warmupSamples, 1000);

        const int initialPaints = background.paintedFrames;
        const quint64 initialFrames = library.m_liveBackdropFrames;
        const quint64 initialSamples = library.m_liveBackdropSamples;
        int sourceFrames = 0;
        QTimer sourceTimer;
        sourceTimer.setTimerType(Qt::PreciseTimer);
        sourceTimer.setInterval(interval);
        connect(&sourceTimer, &QTimer::timeout, &background, [&]() {
            background.color = QColor::fromHsv((sourceFrames * 23) % 360, 220, 210);
            ++sourceFrames;
            background.repaint();
        });
        QElapsedTimer sampleClock;
        sampleClock.start();
        sourceTimer.start();
        QTest::qWait(1000);
        sourceTimer.stop();
        QTest::qWait(interval * 2);
        const qint64 sampleMs = sampleClock.elapsed();
        const int changedFrames = int(library.m_liveBackdropFrames - initialFrames);
        const int capturedSamples = int(library.m_liveBackdropSamples - initialSamples);
        // 以源窗口实际产生的帧为基准比较捕获速度，不假定测试进程收到所有显示器节拍。
        const int expectedSourceSamples = qMax(1, background.paintedFrames - initialPaints);
        qInfo() << "Library animated backdrop frames:" << changedFrames
                << "changed," << capturedSamples << "samples /" << expectedSourceSamples
                << "painted source frames at" << interval << "ms cadence in"
                << sampleMs << "ms";
        QVERIFY(expectedSourceSamples >= 15);
        QVERIFY2(capturedSamples >= expectedSourceSamples * 4 / 5,
                 qPrintable(QStringLiteral("library sampled only %1/%2 emitted source frames")
                                .arg(capturedSamples).arg(expectedSourceSamples)));
        // 允许 DWM 和 WGC 合并相邻帧，要求持续获取变化画面，而非每个节拍独立回读。
        QVERIFY2(changedFrames >= qMax(10, expectedSourceSamples / 3),
                 qPrintable(QStringLiteral("library received only %1/%2 animated source frames")
                                .arg(changedFrames).arg(expectedSourceSamples)));
        library.hide();
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), false);
    }

    void desktopCardStaysAboveWallpaperHost() {
#ifdef Q_OS_WIN
        LiquidGlassWidget glass;
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        for (HWND above = GetWindow(reinterpret_cast<HWND>(glass.winId()), GW_HWNDPREV);
             above; above = GetWindow(above, GW_HWNDPREV)) {
            if (!IsWindowVisible(above))
                continue;
            wchar_t name[128]{};
            GetClassNameW(above, name, 128);
            QVERIFY2(wcscmp(name, L"Progman") != 0 && wcscmp(name, L"WorkerW") != 0,
                     "Desktop host is above the widget");
        }
#endif
    }

    void stationaryCardsRejectNativeRaisesAndRecoverTheirLayer() {
#ifdef Q_OS_WIN
        ColorWindow application;
        application.setWindowFlag(Qt::WindowStaysOnTopHint, false);
        application.setGeometry(80, 80, 320, 240);
        application.show();
        QVERIFY(QTest::qWaitForWindowExposed(&application));
        application.raise();
        DesktopLayerProbe first, second;
        first.move(100, 100);
        second.move(240, 100);
        first.show();
        second.show();
        QVERIFY(QTest::qWaitForWindowExposed(&first));
        QVERIFY(QTest::qWaitForWindowExposed(&second));
        const auto belowApp = [&]() {
            const auto stack = NativeWindows::snapshot();
            const int appIndex = NativeWindows::indexOf(stack, application.winId());
            return appIndex >= 0 && NativeWindows::indexOf(stack, first.winId()) > appIndex
                && NativeWindows::indexOf(stack, second.winId()) > appIndex
                && !NativeWindows::isTopmost(first.winId())
                && !NativeWindows::isTopmost(second.winId());
        };
        QTRY_VERIFY_WITH_TIMEOUT(belowApp(), 1500);
        const HWND window = reinterpret_cast<HWND>(first.winId());
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        for (HWND after : {HWND_TOP, HWND_TOPMOST}) {
            QVERIFY(SetWindowPos(window, after, 0, 0, 0, 0, flags));
            // 原生提升必须在呈现前重定向，不能依靠下一轮事件循环修复。
            QVERIFY(belowApp());
        }
        first.raise();
        QVERIFY(belowApp());
        // 即使禁用捕获，拓扑监听也必须修复绕过窗口位置消息的层级变更。
        QVERIFY(SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, flags | SWP_NOSENDCHANGING));
        QTRY_VERIFY_WITH_TIMEOUT(belowApp(), 1500);
        QVERIFY(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, flags | SWP_NOSENDCHANGING));
        QTRY_VERIFY_WITH_TIMEOUT(belowApp(), 1500);
        first.hide();
        first.show();
        QTRY_VERIFY_WITH_TIMEOUT(belowApp(), 1500);
        QTest::qWait(150);
        const int settledRequests = first.layerRequests + second.layerRequests;
        QTest::qWait(250);
        QVERIFY2(first.layerRequests + second.layerRequests <= settledRequests + 2,
                 "Idle cards repeatedly reorder one another");

        const QPoint origin = first.pos();
        mouse(first, QEvent::MouseButtonPress, {10, 10}, origin + QPoint(10, 10), Qt::LeftButton, Qt::LeftButton);
        mouse(first, QEvent::MouseMove, {50, 10}, origin + QPoint(50, 10), Qt::NoButton, Qt::LeftButton);
        QVERIFY(NativeWindows::isTopmost(first.winId()));
        mouse(first, QEvent::MouseButtonRelease, {50, 10}, first.pos() + QPoint(50, 10), Qt::LeftButton, Qt::NoButton);
        QVERIFY(belowApp());
#else
        QSKIP("Requires native Windows Z-order");
#endif
    }

    void dockShelfRenderUsesContinuousCorners() {
        const QRectF shelf(16, 16, 268, 128);
        const auto setup = [&](QtGlassFlowScene &surface, LiquidGlassStyle::Surface material) {
            surface.resize(300, 160);
            surface.setLiquidGlassSurface(material);
            surface.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
            surface.setRenderScale(1.0f);
            const int object = surface.addGlassObject(shelf.topLeft(), shelf.size());
            surface.setGlassObjectCornerRadius(object, 48);
            QImage backdrop(surface.size() * surface.devicePixelRatioF(), QImage::Format_RGB32);
            backdrop.fill(QColor(42, 76, 83));
            surface.setBackgroundImage(backdrop);
            surface.show();
            return QTest::qWaitForWindowExposed(&surface);
        };
        const auto alpha = [](const QImage &frame, QPointF point) {
            const QPoint position(qFloor(point.x() * frame.width() / 300),
                                  qFloor(point.y() * frame.height() / 160));
            return qAlpha(frame.pixel(position));
        };
        QtGlassFlowScene dock;
        QVERIFY(setup(dock, LiquidGlassStyle::Surface::Dock));
        const QImage continuous = dock.grabFramebuffer();
        QVERIFY(!continuous.isNull());
        QCOMPARE(alpha(continuous, shelf.center()), 255);
        QCOMPARE(alpha(continuous, shelf.topLeft() + QPointF(5, 5)), 0);
        QtGlassFlowScene menu;
        QVERIFY(setup(menu, LiquidGlassStyle::Surface::ContextMenu));
        const QImage circular = menu.grabFramebuffer();
        QCOMPARE(circular.size(), continuous.size());

        // Check a short flank where the contours diverge across pixel densities.
        const qreal dpr = continuous.width() / 300.0;
        const QRect flankPixels(QPoint(qFloor((shelf.left() + 1) * dpr),
                                       qFloor((shelf.top() + 36) * dpr)),
                                QPoint(qCeil((shelf.left() + 3) * dpr),
                                       qCeil((shelf.top() + 47) * dpr)));
        int largestDifference = 0;
        for (int row = flankPixels.top(); row <= flankPixels.bottom(); ++row) {
            for (int col = flankPixels.left(); col <= flankPixels.right(); ++col) {
                const int dockAlpha = qAlpha(continuous.pixel(col, row));
                const int reflectedX = continuous.width() - 1 - col;
                const int reflectedY = continuous.height() - 1 - row;
                QVERIFY(qAbs(qAlpha(continuous.pixel(reflectedX, row)) - dockAlpha) <= 22);
                QVERIFY(qAbs(qAlpha(continuous.pixel(col, reflectedY)) - dockAlpha) <= 22);
                largestDifference = qMax(largestDifference, qAlpha(circular.pixel(col, row)) - dockAlpha);
            }
        }
        QVERIFY2(largestDifference > 70, qPrintable(QString::number(largestDifference)));
    }

    void dockShelfBackdropScaleKeepsNativeOutput() {
        QtGlassFlowScene dock;
        dock.resize(320, 192);
        dock.setLiquidGlassSurface(LiquidGlassStyle::Surface::Dock);
        dock.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        dock.addGlassObject(QPointF(24, 40), QSizeF(272, 112));
        QImage backdrop(dock.size() * dock.devicePixelRatioF(), QImage::Format_RGB32);
        backdrop.fill(QColor(61, 90, 127));
        dock.setBackgroundImage(backdrop);
        dock.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dock));

        const qreal dpr = dock.devicePixelRatioF();
        const QSize nativeSize(qRound(dock.width() * dpr), qRound(dock.height() * dpr));
        const QSize dockBackdropSize(qRound(nativeSize.width() * 0.25), qRound(nativeSize.height() * 0.25));
        for (float quality : {0.6f, 1.5f}) {
            dock.setRenderScale(quality);
            QCOMPARE(dock.grabFramebuffer().size(), nativeSize);
            QVERIFY(dock.m_sceneFbo && dock.m_blurPingFbo);
            QCOMPARE(dock.m_sceneFbo->size(), dockBackdropSize);
            QCOMPARE(dock.m_blurPingFbo->size(), dockBackdropSize);
        }
        dock.setMaterialStyle(LiquidGlassStyle::Style::Ios18Blur);
        QCOMPARE(dock.grabFramebuffer().size(), nativeSize);
        QCOMPARE(dock.m_sceneFbo->size(), nativeSize * 1.5);
        dock.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        QCOMPARE(dock.grabFramebuffer().size(), nativeSize);
        QCOMPARE(dock.m_sceneFbo->size(), dockBackdropSize);
    }

    void dockShelfSamplesOutsideHostWithoutMovingItsContour() {
        LiquidGlassWidget dock;
        dock.setDesktopCaptureEnabled(false);
        dock.setDesktopLayerEnabled(false);
        dock.resize(240, 128);
        dock.setLiquidGlassSurface(LiquidGlassStyle::Surface::Dock);
        dock.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        dock.setBlurRadius(4.0f);
        dock.setBlurIterations(2);
        dock.setRefractionPower(0.0f);
        const int index = dock.m_glassObjectIndex;
        dock.setGlassObjectCornerRadius(index, 0);

        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        dock.move(screen->availableGeometry().center() - dock.rect().center());
        dock.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        dock.setGlassObjectGeometry(index, QPointF(24, 2), QSizeF(192, 92));

        const QRect frame = dock.frameGeometry();
        const QRect captureArea = dock.backdropCaptureArea();
        QVERIFY(captureArea.contains(frame));
        QVERIFY(captureArea.top() < frame.top());
        QVERIFY(screen->geometry().contains(captureArea));

        dock.setRefractionPower(LiquidGlassStyle::kRefractionPower);
        const auto refraction = LiquidGlassStyle::dockRefraction(92, LiquidGlassStyle::kRefractionPower, false);
        const auto darkRefraction = LiquidGlassStyle::dockRefraction(92, LiquidGlassStyle::kRefractionPower, true);
        QVERIFY(refraction.innerHeight > darkRefraction.innerHeight);
        QVERIFY(refraction.innerAmount < darkRefraction.innerAmount);
        QCOMPARE(refraction.outerAmount, darkRefraction.outerAmount);
        QCOMPARE(dock.backdropSamplingMargin(),
                 qCeil((qCeil(4.0f * 0.25f * 1.95f * 3.0f) * 2 + 1)
                              / (dock.devicePixelRatioF() * 0.25f) + refraction.outerAmount));
        const auto capped = LiquidGlassStyle::dockRefraction(400, LiquidGlassStyle::kRefractionPower, false);
        QCOMPARE(capped.innerHeight, 20.0f);
        QCOMPARE(capped.innerAmount, -60.0f);
        dock.setRefractionPower(0.0f);

        // Use unequal margins and put red strictly outside the native host.
        const QRect area = frame.adjusted(-12, -28, 24, 4);
        QImage source(area.size(), QImage::Format_RGB32);
        source.fill(QColor(0, 140, 0));
        QPainter painter(&source);
        painter.fillRect(QRect(0, 0, source.width(), 28), QColor(255, 0, 0));
        painter.end();

        dock.setCompositedBackdrop(source.copy(frame.translated(-area.topLeft())), frame);
        const QImage cropped = dock.grabFramebuffer();
        dock.setCompositedBackdrop(source, area);
        const QImage expanded = dock.grabFramebuffer();
        QVERIFY(!expanded.isNull());
        QCOMPARE(expanded.size(), cropped.size());
        const qreal dpr = dock.devicePixelRatioF();
        const QPoint edge(qRound(120 * dpr), qRound(4 * dpr));
        const QPoint center(qRound(120 * dpr), qRound(54 * dpr));
        QVERIFY(expanded.pixelColor(edge).red() > cropped.pixelColor(edge).red() + 12);
        QCOMPARE(expanded.pixelColor(center), cropped.pixelColor(center));
        for (int y = 0; y < expanded.height(); ++y)
            for (int x = 0; x < expanded.width(); ++x)
                QCOMPARE(qAlpha(expanded.pixel(x, y)), qAlpha(cropped.pixel(x, y)));

        QCOMPARE(dock.m_backgroundSourceRect, area.translated(-frame.topLeft()));
        QVERIFY(dock.m_sceneFbo->width() > qRound(cropped.width() * 0.25));
        QVERIFY(dock.m_sceneFbo->height() > qRound(cropped.height() * 0.25));

        dock.move(frame.left(), screen->geometry().bottom() - frame.height() + 1);
        QCOMPARE(dock.backdropCaptureArea().bottom(), screen->geometry().bottom());
    }

    void contextMenuMaterialKeepsFlatBackdropUniform() {
        QtGlassFlowScene surface;
        surface.resize(260, 240);
        surface.setLiquidGlassSurface(LiquidGlassStyle::Surface::ContextMenu);
        surface.setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        surface.setBlurRadius(LiquidGlassStyle::kMenuBlurRadius);
        surface.setBlurIterations(LiquidGlassStyle::kMenuBlurIterations);
        surface.setNoiseAmount(0);
        const int object = surface.addGlassObject(QPointF(16, 16), QSizeF(228, 208));
        surface.setGlassObjectCornerRadius(object, 16);
        QImage backdrop(surface.size() * surface.devicePixelRatioF(), QImage::Format_RGB32);
        backdrop.fill(QColor(42, 76, 83));
        surface.setBackgroundImage(backdrop);
        surface.show();
        QVERIFY(QTest::qWaitForWindowExposed(&surface));
        QColor previous;
        for (float quality : {.6f, 1.0f, 1.5f}) {
            surface.setRenderScale(quality);
            const QImage frame = surface.grabFramebuffer();
            QVERIFY(!frame.isNull());
            const QColor center = frame.pixelColor(frame.width() / 2, frame.height() / 2);
            QVERIFY(center.alpha() > 250);
            QVERIFY(center.blue() > center.red() + 20);
            for (qreal fraction : {.25, .5, .75}) {
                const QColor sample = frame.pixelColor(frame.width() / 2,
                    qRound(frame.height() * fraction));
                QVERIFY2(qAbs(sample.red() - center.red()) <= 2
                    && qAbs(sample.green() - center.green()) <= 2
                    && qAbs(sample.blue() - center.blue()) <= 2,
                    "A flat backdrop acquired a fixed vertical gradient");
            }
            if (previous.isValid()) {
                QVERIFY(qAbs(center.red() - previous.red()) <= 2);
                QVERIFY(qAbs(center.green() - previous.green()) <= 2);
                QVERIFY(qAbs(center.blue() - previous.blue()) <= 2);
            }
            previous = center;
        }
    }

    void contextMenuReferenceMaterial() {
        const QString path = qEnvironmentVariable("WIDGET_MENU_REFERENCE_BACKDROP");
        if (path.isEmpty())
            QSKIP("Set WIDGET_MENU_REFERENCE_BACKDROP to render the reference-sized menu surface");
        const QImage backdrop(path);
        QVERIFY(!backdrop.isNull());
        QtGlassFlowScene surface;
        const qreal dpr = surface.devicePixelRatioF();
        const QRect panel(64, 64, 248, 352);
        QVERIFY(backdrop.rect().contains(panel));
        surface.resize((QSizeF(backdrop.size()) / dpr).toSize());
        surface.setLiquidGlassSurface(LiquidGlassStyle::Surface::ContextMenu);
        surface.setBlurRadius(LiquidGlassStyle::kMenuBlurRadius);
        surface.setBlurIterations(LiquidGlassStyle::kMenuBlurIterations);
        surface.setRefractionPower(0.85f);
        surface.setNoiseAmount(0.0f);
        const int object = surface.addGlassObject(QPointF(panel.topLeft()) / dpr, QSizeF(panel.size()) / dpr);
        surface.setGlassObjectCornerRadius(object, 23.0f / dpr);
        surface.setBackgroundImage(backdrop);
        surface.show();
        QVERIFY(QTest::qWaitForWindowExposed(&surface));
        QVERIFY(surface.grabFramebuffer().save(QStringLiteral("artifacts/menu-reference-render.png")));
    }

    void menusStartAtPointerAndLiveRenderingDefaultsOn() {
        QVERIFY(AppSettings().value("appearance/liveBackdrop").toBool());
        DesktopWidget host(nullptr, DesktopWidget::CardKind::Battery, false, "pointer-menu", 0, false);
        QVERIFY(host.liveBackdropEnabled());
        host.move(QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(150, 100));
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        LiquidGlassMenu menu(host.font(), &host);
        menu.addGlassAction(QStringLiteral("编辑"), LiquidGlassMenu::Icon::Edit);
        const QPoint cursor = host.geometry().center();
        menu.popup(cursor);
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QCOMPARE(menu.pos() + QPoint(10, 10), cursor);
        QVERIFY(menu.geometry().intersects(host.geometry()));
        menu.hide();
        AppSettings().setValue("appearance/liveBackdrop", false);
        DesktopWidget staticHost(nullptr, DesktopWidget::CardKind::Battery, false, "saved-static", 0, false);
        QVERIFY(!staticHost.liveBackdropEnabled());
    }

    void trayMenuUsesGlassAndStaysLiveWhenCardsAreStatic() {
        if (!QSystemTrayIcon::isSystemTrayAvailable()) QSKIP("Requires the Windows tray");
        AppSettings().setValue("appearance/liveBackdrop", false);
        QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
        DesktopWidget owner(nullptr, DesktopWidget::CardKind::Battery, true, "tray-live-material", 0);
        QVERIFY(!owner.liveBackdropEnabled());
        DesktopWidget::initializeDesktopServices();
        QVERIFY(owner.m_trayIcon);
        QVERIFY(!owner.m_trayIcon->contextMenu()); // No native Windows menu path.
        auto* menu = dynamic_cast<LiquidGlassMenu*>(owner.m_trayIcon->property("glassContextMenu").value<QObject*>());
        QVERIFY(menu);
        ColorWindow background;
        background.color = QColor(24, 64, 180);
        background.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        background.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&background));
        const QPoint cursor = QCursor::pos();
        auto restoreCursor = qScopeGuard([cursor] { QCursor::setPos(cursor); });
        QCursor::setPos(background.geometry().center());
        QVERIFY(QMetaObject::invokeMethod(owner.m_trayIcon, "activated", Qt::DirectConnection,
            Q_ARG(QSystemTrayIcon::ActivationReason, QSystemTrayIcon::Context)));
        QCOMPARE(QApplication::activePopupWidget(), static_cast<QWidget*>(menu));
        auto* surface = menu->findChild<QtGlassFlowScene*>();
        QVERIFY(surface);
        QVERIFY(surface->glassPresentationOpacity() < 1); // Still fades with Qt menu effects disabled.
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTRY_VERIFY(surface->glassPresentationOpacity() > .99);
        const auto color = [&] {
            const QImage& image = surface->m_bgImage;
            return image.isNull() ? QColor() : image.pixelColor(image.width() / 2, image.height() / 2);
        };
        QTRY_VERIFY_WITH_TIMEOUT(color().blue() > color().red() + 80, 2500);
        background.color = QColor(190, 40, 30);
        background.update();
        QTRY_VERIFY_WITH_TIMEOUT(color().red() > color().blue() + 80, 2500);
        QVERIFY(menu->grab().save("artifacts/tray-glass-menu.png"));
        QTest::keyClick(menu, Qt::Key_Escape);
        QVERIFY(!menu->isVisible());
        QPointer<QWidget> closing;
        for (auto* w : QApplication::topLevelWidgets())
            if (w->objectName() == "glassMenuClosingFrame") closing = w;
        QVERIFY(closing);
        QTRY_VERIFY(!closing);
    }

    void settingsKeepCardContextMenusInteractiveAndFontChoicePersistent() {
        DesktopWidget owner(nullptr, DesktopWidget::CardKind::Battery, false, "nonmodal-settings", 0);
        owner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&owner));
        bool inspected = false;
        QTimer::singleShot(100, &owner, [&] {
            auto* dialog = dynamic_cast<SettingsDialog*>(activeTestDialog());
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            QCOMPARE(QApplication::activeModalWidget(), nullptr);
            QCOMPARE(dialog->windowModality(), Qt::NonModal);
#ifdef Q_OS_WIN
            QVERIFY(IsWindowEnabled(reinterpret_cast<HWND>(owner.winId())));
#endif
            auto* fontQuality = dialog->findChild<QComboBox*>("fontAntialiasing");
            QVERIFY(fontQuality);
            fontQuality->setCurrentIndex(fontQuality->findData(5));
            QCOMPARE(AppFonts::smoothing(), 5);
            QCOMPARE(AppSettings().value("appearance/fontSmoothing").toInt(), 5);
            const QPoint position = owner.rect().center();
            QContextMenuEvent request(QContextMenuEvent::Mouse, position, owner.mapToGlobal(position));
            bool menuWorked = false;
            QTimer::singleShot(100, &owner, [&] {
                auto* menu = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
                if (!menu) return;
                menuWorked = menu->isVisible();
                QTest::keyClick(menu, Qt::Key_Escape);
            });
            QTimer::singleShot(2000, dialog, [] {
                if (auto* popup = QApplication::activePopupWidget()) popup->close();
            });
            QApplication::sendEvent(&owner, &request);
            QVERIFY(menuWorked);
            QVERIFY(dialog->isVisible());
            // Repeated settings commands focus the same window instead of nesting.
            owner.showSettingsDialog();
            int settingsWindows = 0;
            for (auto* w : QApplication::topLevelWidgets())
                if (w->isVisible() && w->objectName() == "settingsDialog") ++settingsWindows;
            QCOMPARE(settingsWindows, 1);
            dialog->selectPage(SettingsDialog::Appearance);
            for (QWidget* parent = fontQuality->parentWidget(); parent; parent = parent->parentWidget()) {
                if (auto* scroll = qobject_cast<QScrollArea*>(parent)) {
                    scroll->ensureWidgetVisible(fontQuality, 20, 35);
                    break;
                }
            }
            QTest::qWait(SettingsAppearance::motion(dialog, SettingsAppearance::Motion::page()) + 50);
            QVERIFY(fontQuality->isVisibleTo(dialog));
            QVERIFY(dialog->rect().contains(fontQuality->mapTo(dialog, fontQuality->rect().center())));
            dialog->grab().save("artifacts/font-antialiasing-setting.png");
            inspected = true;
        });
        owner.showSettingsDialog();
        QVERIFY(inspected);
        DesktopWidget restored(nullptr, DesktopWidget::CardKind::Battery, false, "font-restored", 0);
        QCOMPARE(AppFonts::smoothing(), 5);
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(21);
        QList<QImage> masks;
        for (int quality : {2, 4, 5}) {
            DesktopWidget::setGlobalFontSmoothing(quality);
            DesktopWidget::applyFontSmoothing(font);
            const QImage mask = ClearTypeText::coverage(font, QStringLiteral("渲染 Aa 123"));
            QVERIFY(!mask.isNull());
            QCOMPARE(mask, ClearTypeText::coverage(font, QStringLiteral("渲染 Aa 123")));
            masks.append(mask);
        }
        QVERIFY(masks.at(0) != masks.at(1));
        QVERIFY(masks.at(1) != masks.at(2));
        DesktopWidget::setGlobalFontSmoothing(4);
    }

    void settingsSurviveCardRemovalWithoutStaleCallbacks() {
        QPointer<DesktopWidget> owner = new DesktopWidget(nullptr, DesktopWidget::CardKind::Clock, false, "settings-owner-removal");
        owner->show();
        QVERIFY(QTest::qWaitForWindowExposed(owner));
        bool inspectedAfterRemoval = false;
        QPointer<SettingsDialog> settings;
        QTimer::singleShot(80, qApp, [&] {
            settings = dynamic_cast<SettingsDialog*>(activeTestDialog());
            owner->removeFromDesktop();
            QTimer::singleShot(100, qApp, [&] {
                if (!settings) return;
                const auto close = qScopeGuard([&] { if (settings) settings->reject(); });
                QVERIFY(!owner);
                QVERIFY(settings->isVisible());
                auto* mouseThrough = settings->findChild<QCheckBox*>("mouseThrough");
                QVERIFY(mouseThrough);
                mouseThrough->setChecked(true);
                QVERIFY(AppSettings().value("interaction/mouseThrough").toBool());
                inspectedAfterRemoval = true;
            });
        });
        QTimer watchdog;
        watchdog.setSingleShot(true);
        connect(&watchdog, &QTimer::timeout, qApp, [&] { if (settings) settings->reject(); });
        watchdog.start(3000);
        DesktopWidget::showSettingsDialog();
        QVERIFY(inspectedAfterRemoval);
        QVERIFY(!owner);
        QVERIFY(!settings);
    }

    void settingsSidebarIsFilledWithBlurInBothAppearances() {
        ColorWindow source;
        source.color = QColor(20, 75, 190);
        source.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        source.show();
        QVERIFY(QTest::qWaitForWindowExposed(&source));
        DesktopWidget wallpaperSource(nullptr, DesktopWidget::CardKind::Battery, false, "sidebar-source", 0, true);
        SettingsDialog dialog(false);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        for (bool dark : {false, true}) {
            dialog.setDarkAppearance(dark);
            QTRY_VERIFY_WITH_TIMEOUT(dialog.property("settingsBackdropFrames").toULongLong() > 0, 2500);
            auto* blur = dialog.findChild<QWidget*>("settingsSidebarBlur");
            QVERIFY(blur);
            const auto capturedBlue = [&] {
                const auto pixels = blur->grab().toImage();
                const QColor sample = pixels.pixelColor(pixels.width()/2, pixels.height()*3/4);
                return qAbs(sample.red()-source.color.red()) < 15 && qAbs(sample.blue()-source.color.blue()) < 15;
            };
            QTRY_VERIFY_WITH_TIMEOUT(capturedBlue(), 4000);
            auto* sidebar = dialog.findChild<QWidget*>("settingsSidebar");
            QVERIFY(sidebar);
            const auto frame = dialog.grab().toImage();
            const qreal dpr = dialog.devicePixelRatioF();
            for (int y : {sidebar->height() - 20, sidebar->height() - 50}) {
                const QPoint point = sidebar->mapTo(&dialog, QPoint(sidebar->width()/2, y));
                const QColor pixel = frame.pixelColor(qRound(point.x()*dpr), qRound(point.y()*dpr));
                QVERIFY2(pixel.blue() > pixel.red() + 12, "Sidebar must show the blurred blue source across its full height");
            }
            QVERIFY(frame.save(QStringLiteral("artifacts/settings-sidebar-blur-%1.png").arg(dark)));
        }
        dialog.hide();
    }

    void galleryScaleChangeDuringMotionRestoresRendering_data() {
        QTest::addColumn<bool>("closing");
        QTest::newRow("opening") << false;
        QTest::newRow("closing") << true;
    }

    void galleryScaleChangeDuringMotionRestoresRendering() {
        QFETCH(bool, closing);
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", true);
        WidgetLibraryDialog gallery;
        gallery.prepareBackdrop();
        gallery.show();
        QVERIFY(gallery.m_renderTimer.isActive());
        QVERIFY(gallery.m_transitionFrame);
        if (closing) {
            QTRY_VERIFY(!gallery.m_renderTimer.isActive());
            QTRY_VERIFY(!gallery.m_transitionFrame);
            gallery.closeGallery();
            QVERIFY(gallery.m_renderTimer.isActive());
            QVERIFY(gallery.m_closing);
        }
        const auto previousSize = gallery.size();
        const auto previousRevision = gallery.frameRevision();
        AppSettings().setValue("appearance/scale", .7);
        gallery.updateScreenLayout();
        QVERIFY(gallery.size() != previousSize);
        QVERIFY(gallery.updatesEnabled());
        QVERIFY(!gallery.m_renderingSuspended);
        QVERIFY(!gallery.m_renderTimer.isActive());
        QVERIFY(!gallery.testAttribute(Qt::WA_TransparentForMouseEvents));
        if (closing) {
            QVERIFY(!gallery.isVisible());
            QVERIFY(!gallery.m_transitionFrame);
            QVERIFY(!gallery.m_liveBackdropTimer.isActive());
            QVERIFY(gallery.m_hiddenApplicationWindows.isEmpty());
            QVERIFY(!gallery.m_desktopPrepared);
        } else {
            QVERIFY(gallery.isVisible());
            QCOMPARE(gallery.windowOpacity(), 1.0);
            QTRY_VERIFY(gallery.frameRevision() > previousRevision);
            QTRY_VERIFY(!gallery.m_transitionFrame);
            QVERIFY(gallery.m_liveBackdropTimer.isActive());
            QVERIFY(gallery.screen()->availableGeometry().contains(gallery.geometry()));
        }
        gallery.hide();
    }

    void galleryIgnoresStaleDeactivateAndKeepsOwnedPopup() {
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        gallery.showGallery();
        QVERIFY(QTest::qWaitForWindowActive(&gallery));
        QTRY_VERIFY(!gallery.m_transitionFrame);
        QVERIFY(gallery.isVisible());
#ifdef Q_OS_WIN
        qInfo() << "gallery_active_fixture" << gallery.isActiveWindow()
                << "widget" << quintptr(gallery.internalWinId())
                << "native_foreground" << quintptr(GetForegroundWindow())
                << "native_owner" << quintptr(GetWindow(GetForegroundWindow(), GW_OWNER))
                << "qt_active" << QApplication::activeWindow();
#endif
        QVERIFY(!gallery.m_closing);
        QEvent stale(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&gallery, &stale);
        QCoreApplication::processEvents();
        QVERIFY2(!gallery.m_closing, "A stale deactivate dismissed the still-active gallery");
        QVERIFY(gallery.isVisible());
        LiquidGlassMenu popup(gallery.font(), &gallery);
        popup.addAction(QStringLiteral("保留当前组件库"));
        popup.popup(gallery.mapToGlobal(QPoint(70, 70)));
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        QEvent owned(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&gallery, &owned);
        QCoreApplication::processEvents();
        QVERIFY2(!gallery.m_closing, "An owned popup dismissed its gallery");
        QVERIFY(gallery.isVisible());
        popup.hide();
        gallery.showGallery();
        QVERIFY(QTest::qWaitForWindowActive(&gallery));
        QWidget outside(nullptr, Qt::Window | Qt::WindowStaysOnTopHint);
        outside.resize(180, 120);
        outside.show();
        outside.raise();
        outside.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&outside));
        QTRY_VERIFY(gallery.m_closing || !gallery.isVisible());
        QTRY_VERIFY(!gallery.isVisible());
        QVERIFY(!gallery.m_transitionFrame);
    }

    void gallerySlideFollowsNativeAddSheetTravelAndSpring() {
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        gallery.showGallery();
        QVERIFY(gallery.m_transitionFrame);
        QVERIFY(gallery.m_slideAnimation);
        gallery.m_renderTimer.stop();
        auto *slide = gallery.m_slideAnimation;
        const QRect rest = gallery.m_backdropRect;
        const QRect lowered = rest.translated(0, rest.height());
        QCOMPARE(slide->startValue().toRect(), lowered);
        QCOMPARE(slide->endValue().toRect(), rest);
        QCOMPARE(gallery.m_transitionFrame->windowOpacity(), 1.);
        QVERIFY(slide->duration() > 700 && slide->duration() < 900);

        slide->setCurrentTime(100);
        const qreal progress = (lowered.y() - gallery.m_transitionFrame->y()) / qreal(rest.height());
        QVERIFY(qAbs(progress - .46) < .025);

        qApp->setProperty("desktopReduceMotion", true);
        gallery.animateGallery(false);
        QTRY_VERIFY(!gallery.m_transitionFrame);
        QVERIFY(gallery.isVisible());
        qApp->setProperty("desktopReduceMotion", false);

        gallery.closeGallery();
        QVERIFY(gallery.m_transitionFrame);
        QCOMPARE(slide->startValue().toRect(), rest);
        QCOMPARE(slide->endValue().toRect(), lowered);
        QCOMPARE(gallery.m_transitionFrame->windowOpacity(), 1.);
        QTRY_VERIFY(!gallery.isVisible());
    }

    void galleryReopenDuringCloseReversesWithoutJumpOrStaleHide() {
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        DesktopWidget owner(nullptr, DesktopWidget::CardKind::Clock, false,
                            QStringLiteral("gallery-reopen-owner"), 0);
        owner.showWidgetLibrary();
        auto *gallery = owner.m_library;
        QVERIFY(gallery);
        QTRY_VERIFY(!gallery->m_transitionFrame);
        gallery->closeGallery();
        QVERIFY(gallery->m_closing);
        gallery->m_renderTimer.stop();
        gallery->m_slideAnimation->setCurrentTime(gallery->m_slideAnimation->duration() / 2);
        QPointer<QWidget> frame = gallery->m_transitionFrame;
        QVERIFY(frame);
        const auto geometry = frame->geometry();
        const auto opacity = frame->windowOpacity();
        const auto revision = gallery->frameRevision();
        owner.showWidgetLibrary();
        QVERIFY(!gallery->m_closing);
        QCOMPARE(gallery->m_transitionFrame, frame);
        QCOMPARE(frame->geometry(), geometry);
        QCOMPARE(frame->windowOpacity(), opacity);
        QCOMPARE(gallery->frameRevision(), revision);
        QVERIFY(gallery->m_renderTimer.isActive());
        QTRY_VERIFY(!gallery->m_renderTimer.isActive());
        QTRY_VERIFY(!frame);
        QVERIFY(gallery->isVisible());
        QVERIFY(gallery->updatesEnabled());
        QVERIFY(!gallery->m_renderingSuspended);
        QCOMPARE(gallery->windowOpacity(), 1.0);
        QTest::qWait(350);
        QVERIFY(gallery->isVisible());
        QVERIFY(!gallery->m_transitionFrame);
        gallery->hide();
    }

    void galleryCatalogRefreshWaitsForMotionAndCommitsLatestOnResume() {
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        const int originalCount = gallery.m_tiles.size();
        const QByteArray originalCatalog = gallery.m_customCatalogSnapshot;
        gallery.showGallery();
        QVERIFY(gallery.m_renderTimer.isActive());
        auto definition = CustomWidgets::makeTemplate();
        definition.name = QStringLiteral("动画期间的第一版");
        QString error;
        QVERIFY2(DesktopWidget::saveCustomDefinition(definition, &error), qPrintable(error));
        QCOMPARE(gallery.m_tiles.size(), originalCount);
        QCOMPARE(gallery.m_customCatalogSnapshot, originalCatalog);
        QVERIFY(gallery.m_customReloadPending);
        QVERIFY(!gallery.m_customRefreshTimer.isActive());
        definition.name = QStringLiteral("动画期间的末版");
        QVERIFY2(DesktopWidget::saveCustomDefinition(definition, &error), qPrintable(error));
        QCOMPARE(gallery.m_tiles.size(), originalCount);
        QTRY_VERIFY(!gallery.m_transitionFrame);
        QVERIFY(!gallery.m_customReloadPending);
        QCOMPARE(gallery.m_tiles.size(), originalCount + 1);
        QCOMPARE(gallery.m_tiles.last()->property("tileTitle").toString(), definition.name);
        gallery.closeGallery();
        QVERIFY(gallery.m_renderTimer.isActive());
        definition.name = QStringLiteral("关闭期间保存并在重开后显示");
        definition.variant = 2;
        QVERIFY2(DesktopWidget::saveCustomDefinition(definition, &error), qPrintable(error));
        QVERIFY(gallery.m_customReloadPending);
        gallery.hide();
        QVERIFY(!gallery.m_customRefreshTimer.isActive());
        QVERIFY(!gallery.m_renderTimer.isActive());
        gallery.showGallery();
        QVERIFY(!gallery.m_customReloadPending);
        QCOMPARE(gallery.m_tiles.size(), originalCount + 1);
        QCOMPARE(gallery.m_tiles.last()->property("tileTitle").toString(), definition.name);
        QCOMPARE(gallery.m_tiles.last()->property("tileVariant").toInt(), 2);
        QTRY_VERIFY(!gallery.m_transitionFrame);
        gallery.hide();
    }

    void galleryTransitionCoverStaysAboveSourceUntilFirstPaint() {
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        gallery.showGallery();
        QPointer<QWidget> frame = gallery.m_transitionFrame;
        QVERIFY(frame);
#ifdef Q_OS_WIN
        const auto coverIsAboveSource = [&] {
            if (!frame) return false;
            const HWND cover = reinterpret_cast<HWND>(frame->winId());
            for (HWND window = GetWindow(reinterpret_cast<HWND>(gallery.winId()), GW_HWNDPREV);
                 window; window = GetWindow(window, GW_HWNDPREV)) {
                if (window == cover) return true;
            }
            return false;
        };
        QVERIFY2(coverIsAboveSource(), "Moving raster is below its topmost source window");
#endif
        const auto revision = gallery.frameRevision();
        gallery.m_renderTimer.stop();
        gallery.finishGalleryAnimation();
        QVERIFY(frame);
#ifdef Q_OS_WIN
        QVERIFY2(coverIsAboveSource(), "Raster cannot cover the source before its restored first paint");
#endif
        QTRY_VERIFY(!frame);
        QVERIFY(gallery.frameRevision() > revision);
        gallery.closeGallery();
        frame = gallery.m_transitionFrame;
        QVERIFY(frame);
#ifdef Q_OS_WIN
        QVERIFY2(coverIsAboveSource(), "Closing raster is below its topmost source window");
#endif
        gallery.hide();
        QVERIFY(!frame);
    }

    void galleryRasterCacheRebuildsAfterChanges_data() {
        QTest::addColumn<int>("change");
        QTest::newRow("resize-and-restore") << 0;
        QTest::newRow("pixel-ratio-notification") << 1;
        QTest::newRow("obsolete-freeze") << 2;
    }

    void galleryRasterCacheRebuildsAfterChanges() {
        QFETCH(int, change);
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        gallery.showGallery();
        QTRY_VERIFY(!gallery.m_transitionFrame);
        QVERIFY(gallery.isVisible());
        gallery.closeGallery();
        gallery.m_renderTimer.stop();
        QPointer<QWidget> frame = gallery.m_transitionFrame;
        QVERIFY(frame);
        QTRY_VERIFY(!frame->updatesEnabled());
        class Paints final : public QObject {
        public:
            int count = 0;
            bool eventFilter(QObject *, QEvent *event) override {
                if (event->type() == QEvent::Paint) ++count;
                return false;
            }
        } paints;
        frame->installEventFilter(&paints);
        const QSize original = frame->size();
        if (change == 1) {
            QEvent changed(QEvent::DevicePixelRatioChange);
            QApplication::sendEvent(frame, &changed);
        } else {
            frame->resize(original + QSize(80, 40));
        }
        QVERIFY2(frame->updatesEnabled(), "A changed raster kept its stale frozen cache");
        if (change == 2) {
            frame->repaint(); // Queue a freeze for the intermediate size.
            const int beforeFinalSize = paints.count;
            frame->resize(original);
            QApplication::sendPostedEvents(frame, QEvent::MetaCall);
            if (paints.count == beforeFinalSize)
                QVERIFY2(frame->updatesEnabled(), "An obsolete freeze prevented the final size from painting");
            QTRY_VERIFY(paints.count > beforeFinalSize);
        } else {
            QTRY_VERIFY(paints.count > 0);
        }
        QTRY_VERIFY(!frame->updatesEnabled());
        if (change == 0) {
            const int beforeRestore = paints.count;
            frame->resize(original);
            QVERIFY(frame->updatesEnabled());
            QTRY_VERIFY(paints.count > beforeRestore);
            QTRY_VERIFY(!frame->updatesEnabled());
        }
#ifdef Q_OS_WIN
        RECT bounds{};
        QVERIFY(GetWindowRect(reinterpret_cast<HWND>(frame->winId()), &bounds));
        QVERIFY(qAbs(int(bounds.right-bounds.left)-qRound(frame->width()*frame->devicePixelRatioF())) <= 1);
        QVERIFY(qAbs(int(bounds.bottom-bounds.top)-qRound(frame->height()*frame->devicePixelRatioF())) <= 1);
#endif
        qInfo() << "gallery_raster_cache_change" << change << "paints" << paints.count
                << "size" << frame->size() << "cached" << !frame->updatesEnabled();
        gallery.hide();
        QVERIFY(!frame);
    }

    void galleryRasterResizeCompositionProbe() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows monitor composition");
#else
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen) screen = QGuiApplication::primaryScreen();
        ColorWindow background;
        background.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint |
            Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
        background.setAttribute(Qt::WA_ShowWithoutActivating);
        background.color = QColor(16, 208, 160);
        background.setGeometry(screen->geometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        WidgetLibraryDialog gallery;
        gallery.showGallery();
        QTRY_VERIFY(!gallery.m_transitionFrame);
        QVERIFY(gallery.isVisible());
        gallery.closeGallery();
        gallery.m_renderTimer.stop();
        QPointer<QWidget> frame = gallery.m_transitionFrame;
        QVERIFY(frame);
        QTRY_VERIFY(!frame->updatesEnabled());
        RECT before{};
        QVERIFY(GetWindowRect(reinterpret_cast<HWND>(frame->winId()), &before));
        const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(frame->winId()), MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(MONITORINFO)};
        QVERIFY(GetMonitorInfoW(monitor, &info));
        const int column = before.right + qRound(20 * frame->devicePixelRatioF());
        QVERIFY(column + 3 < info.rcMonitor.right);
        const QString capturePath = QDir::current().absoluteFilePath("artifacts/gallery-resize-composition-capture.json");
        QFile::remove(capturePath);
        QProcess observer;
        const auto stop = qScopeGuard([&] {
            if (observer.state() != QProcess::NotRunning) {
                observer.kill(); observer.waitForFinished(2000);
            }
        });
        observer.start(QCoreApplication::applicationFilePath(),
            {"--desktop-composition-probe", QString::number(quintptr(monitor)), QString::number(column),
             QString::number(info.rcMonitor.top), QString::number(info.rcMonitor.bottom-info.rcMonitor.top),
             "3000", capturePath});
        QVERIFY(observer.waitForStarted(2000));
        QByteArray ready;
        const auto isReady = [&] { ready += observer.readAllStandardOutput(); return ready.contains("COMPOSITION_READY"); };
        QTRY_VERIFY_WITH_TIMEOUT(isReady(), 4000);
        const auto stamp = [] {
            LARGE_INTEGER value{}, frequency{};
            QueryPerformanceCounter(&value); QueryPerformanceFrequency(&frequency);
            return qint64(value.QuadPart / frequency.QuadPart * 10000000 +
                          value.QuadPart % frequency.QuadPart * 10000000 / frequency.QuadPart);
        };
        QTest::qWait(350);
        const qint64 changedAt = stamp();
        const QSize enlarged = frame->size() + QSize(80, 40);
        frame->resize(enlarged);
        QTest::qWait(350);
        const qint64 controlAt = stamp();
        // Positive control uploads the same original image at the new size.
        // It must not be used to make the preceding production sample pass.
        frame->setUpdatesEnabled(true);
        frame->repaint();
        frame->setUpdatesEnabled(false);
        QTest::qWait(350);
        const qint64 finishedAt = stamp();
        QTRY_COMPARE_WITH_TIMEOUT(observer.state(), QProcess::NotRunning, 6000);
        QVERIFY2(observer.exitCode() == 0, observer.readAllStandardError().constData());
        QFile captured(capturePath);
        QVERIFY(captured.open(QIODevice::ReadOnly));
        const auto rows = QJsonDocument::fromJson(captured.readAll()).object().value("samples").toArray();
        const auto latestAt = [&](qint64 time) {
            QJsonObject latest;
            qint64 best = -1;
            for (const auto &value : rows) {
                const auto row = value.toObject();
                const qint64 when = row.value("qpc100ns").toString().toLongLong();
                if (when <= time && when > best) { best = when; latest = row; }
            }
            return latest;
        };
        const auto baseline = latestAt(changedAt - 10000);
        const auto resized = latestAt(controlAt - 10000);
        const auto control = latestAt(finishedAt - 10000);
        QVERIFY(!baseline.isEmpty()); QVERIFY(!resized.isEmpty()); QVERIFY(!control.isEmpty());
        const int baselineRows = baseline.value("nonBackgroundRows").toInt();
        const int resizedRows = resized.value("nonBackgroundRows").toInt();
        const int controlRows = control.value("nonBackgroundRows").toInt();
        RECT native{};
        QVERIFY(GetWindowRect(reinterpret_cast<HWND>(frame->winId()), &native));
        QSaveFile report("artifacts/gallery-resize-composition-verified.json");
        QVERIFY(report.open(QIODevice::WriteOnly));
        QVERIFY(report.write(QJsonDocument(QJsonObject{{"column", column},
            {"changedAt", QString::number(changedAt)}, {"positiveControlAt", QString::number(controlAt)},
            {"baselineRows", baselineRows}, {"resizedRows", resizedRows}, {"positiveControlRows", controlRows},
            {"enlargedLogicalSize", QJsonArray{enlarged.width(),enlarged.height()}},
            {"nativeSize", QJsonArray{int(native.right-native.left),int(native.bottom-native.top)}},
            {"pixelsSaved", false}}).toJson()) > 0);
        QVERIFY(report.commit());
        qInfo() << "gallery_resized_native_pixels" << "baseline" << baselineRows
                << "after_resize" << resizedRows << "positive_control" << controlRows;
        QVERIFY2(controlRows >= baselineRows + 64, "Positive redraw control was not visible to the observer");
        QVERIFY2(resizedRows >= baselineRows + 64, "The enlarged raster's new area stayed blank until a forced repaint");
        QVERIFY(qAbs(resizedRows-controlRows) <= 3);
        gallery.hide();
#endif
    }

    void galleryComposedMotionProbe() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture monitor composition");
#else
        AppSettings().setValue("appearance/scale", .4);
        AppSettings().setValue("appearance/liveBackdrop", false);
        const auto stamp = [] {
            LARGE_INTEGER value{}, frequency{};
            QueryPerformanceCounter(&value);
            QueryPerformanceFrequency(&frequency);
            return qint64(value.QuadPart / frequency.QuadPart * 10000000 +
                          value.QuadPart % frequency.QuadPart * 10000000 / frequency.QuadPart);
        };
        struct PulsePaint { qint64 time; int value; };
        class PulseBackground final : public ColorWindow {
        public:
            bool heartbeatEnabled = false;
            int pulse = 32;
            QRect pulseRect;
            QList<PulsePaint> pulsePaints;
            std::function<qint64()> clock;
            void paintEvent(QPaintEvent *event) override {
                ColorWindow::paintEvent(event);
                if (heartbeatEnabled && event->region().intersects(pulseRect)) {
                    QPainter painter(this);
                    painter.fillRect(pulseRect, QColor(pulse,pulse,pulse));
                    pulsePaints.append({clock(),pulse});
                }
            }
        } background;
        background.clock = stamp;
        background.pulsePaints.reserve(2048);

        background.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint |
            Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
        background.setAttribute(Qt::WA_ShowWithoutActivating);
        background.color = QColor(16, 208, 160);
        background.setGeometry(QGuiApplication::primaryScreen()->geometry());
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        background.repaint();
        WidgetLibraryDialog gallery;
        gallery.prepareBackdrop();
        const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(background.winId()), MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(MONITORINFO)};
        QVERIFY(GetMonitorInfoW(monitor, &info));
        const qreal dpr = background.devicePixelRatioF();
        const int logicalX = gallery.m_backdropRect.center().x();
        const int scanX = info.rcMonitor.left + qRound((logicalX - background.x()) * dpr);
        const bool heartbeat = qEnvironmentVariableIsSet("WIDGET_COMPOSITION_HEARTBEAT");
        background.heartbeatEnabled = heartbeat;
        background.pulseRect = QRect(logicalX-background.x()-3,4,6,4);
        const int heartbeatY = info.rcMonitor.top + qRound(6*dpr);
        const QString capturePath = QDir::current().absoluteFilePath("artifacts/gallery-composition-capture.json");
        QFile::remove(capturePath);
        QProcess observer;
        const auto stopObserver = qScopeGuard([&] {
            if (observer.state() != QProcess::NotRunning) {
                observer.kill();
                observer.waitForFinished(2000);
            }
        });
        observer.start(QCoreApplication::applicationFilePath(),
            {"--desktop-composition-probe", QString::number(quintptr(monitor)),
             QString::number(scanX), QString::number(info.rcMonitor.top),
             QString::number(info.rcMonitor.bottom - info.rcMonitor.top), "15000", capturePath,
             heartbeat ? QString::number(heartbeatY) : QString()});
        QVERIFY(observer.waitForStarted(2000));
        QByteArray readiness;
        const auto observerReady = [&] {
            readiness += observer.readAllStandardOutput();
            return readiness.contains("COMPOSITION_READY");
        };
        QTRY_VERIFY_WITH_TIMEOUT(observerReady(), 4000);
        QTest::qWait(150);
        QTimer heartbeatTimer;
        heartbeatTimer.setTimerType(Qt::PreciseTimer);
        heartbeatTimer.setInterval(qMax(1,qRound(500.0/background.screen()->refreshRate())));
        connect(&heartbeatTimer,&QTimer::timeout,&background,[&] {
            background.pulse = 32 + ((background.pulse-31) % 192);
            background.update(background.pulseRect);
        });
        if (heartbeat) heartbeatTimer.start();
        struct Tick { qint64 time; int top; qreal opacity; bool cachedPixels; };
        struct Phase { QString name; qint64 start; qint64 end; QList<Tick> ticks; };
        QList<Phase> phases;
        const auto record = [&](Phase &phase, QWidget *window, int offset) {
            RECT bounds{};
            if (GetWindowRect(reinterpret_cast<HWND>(window->winId()), &bounds))
                phase.ticks.append({stamp(), bounds.top + qRound(offset * dpr), window->windowOpacity(), !window->updatesEnabled()});
        };
        ColorWindow control;
        control.color = QColor(255, 0, 255);
        control.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint |
            Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        control.setAttribute(Qt::WA_ShowWithoutActivating);
        control.setAttribute(Qt::WA_StaticContents);
        control.setAutoFillBackground(true);
        auto colors = control.palette();
        colors.setColor(QPalette::Window, QColor(255, 0, 255));
        control.setPalette(colors);
        control.resize(48, 8);
        const int startY = gallery.m_backdropRect.top() + 32;
        const int finishY = gallery.m_backdropRect.bottom() - 20;
        for (int round = 0; round < 2; ++round) {
            control.move(logicalX - 24, startY);
            control.show();
            control.raise();
            QVERIFY(QTest::qWaitForWindowExposed(&control));
            control.repaint();
            control.setUpdatesEnabled(false);
            Phase phase{QString("control-%1").arg(round), stamp(), 0, {}};
            QElapsedTimer clock;
            clock.start();
            int next = 0;
            while (clock.elapsed() < 290) {
                if (clock.elapsed() >= next) {
                    control.move(logicalX - 24, startY + qRound((finishY - startY) * clock.elapsed() / 290.0));
                    record(phase, &control, 0);
                    next += qMax(1, qRound(500.0 / background.screen()->refreshRate()));
                }
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
                QThread::msleep(1);
            }
            phase.end = stamp();
            phases.append(std::move(phase));
            control.hide();
            control.setUpdatesEnabled(true);
            QTest::qWait(60);
        }
        const bool unmarked = !qEnvironmentVariableIsSet("WIDGET_COMPOSITION_MARKED");
        const auto markFrame = [&] {
            if (unmarked) return;
            auto *frame = gallery.m_transitionFrame.data();
            if (!frame) return;
            frame->setUpdatesEnabled(true);
            auto *marker = new ColorWindow;
            marker->setParent(frame);
            marker->setWindowFlags(Qt::Widget);
            marker->color = QColor(255, 0, 255);
            marker->setAttribute(Qt::WA_TransparentForMouseEvents);
            marker->setGeometry(frame->width() / 2 - 24, 32, 48, 8);
            marker->show();
            frame->repaint();
            if (frame->windowHandle() && frame->windowHandle()->isExposed())
                frame->setUpdatesEnabled(false);
        };
        for (int round = 0; round < 6; ++round) {
            gallery.showGallery();
            QVERIFY(gallery.m_transitionFrame);
            gallery.m_renderTimer.stop();
            markFrame();
            Phase opening{QString("opening-%1").arg(round), stamp(), 0, {}};
            gallery.animateGallery(false);
            auto connection = connect(gallery.m_slideAnimation, &QPropertyAnimation::valueChanged,
                &gallery, [&](const QVariant &) {
                    if (gallery.m_transitionFrame) record(opening, gallery.m_transitionFrame, 32);
                });
            while (gallery.m_renderTimer.isActive()) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
                QThread::msleep(1);
            }
            opening.end = stamp();
            disconnect(connection);
            phases.append(std::move(opening));
            QTRY_VERIFY(!gallery.m_transitionFrame);
            QVERIFY(gallery.isVisible());
            gallery.closeGallery();
            QVERIFY(gallery.m_transitionFrame);
            gallery.m_renderTimer.stop();
            markFrame();
            Phase closing{QString("closing-%1").arg(round), stamp(), 0, {}};
            gallery.animateGallery(true);
            connection = connect(gallery.m_slideAnimation, &QPropertyAnimation::valueChanged,
                &gallery, [&](const QVariant &) {
                    if (gallery.m_transitionFrame) record(closing, gallery.m_transitionFrame, 32);
                });
            while (gallery.m_renderTimer.isActive()) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
                QThread::msleep(1);
            }
            closing.end = stamp();
            disconnect(connection);
            phases.append(std::move(closing));
            QVERIFY(!gallery.isVisible());
            QTest::qWait(70);
        }
        QTRY_COMPARE_WITH_TIMEOUT(observer.state(), QProcess::NotRunning, 12000);
        QVERIFY2(observer.exitCode() == 0, observer.readAllStandardError().constData());
        QFile captured(capturePath);
        QVERIFY(captured.open(QIODevice::ReadOnly));
        const auto document = QJsonDocument::fromJson(captured.readAll());
        const auto samples = document.object().value("samples").toArray();
        int found = 0;
        for (const auto &sample : samples)
            if (sample.toObject().value("markerTop").toInt(-1) >= 0) ++found;
        QJsonArray serialized;
        for (const auto &phase : phases) {
            QJsonArray ticks;
            for (const auto &tick : phase.ticks)
                ticks.append(QJsonObject{{"qpc100ns", QString::number(tick.time)},
                    {"markerTop", tick.top}, {"opacity", tick.opacity}, {"cachedPixels", tick.cachedPixels}});
            serialized.append(QJsonObject{{"phase", phase.name},
                {"startQpc100ns", QString::number(phase.start)},
                {"endQpc100ns", QString::number(phase.end)}, {"ticks", ticks}});
        }
        heartbeatTimer.stop();
        QJsonArray pulsePaints;
        for (const auto &pulse : background.pulsePaints)
            pulsePaints.append(QJsonObject{{"qpc100ns",QString::number(pulse.time)},{"value",pulse.value}});
        QSaveFile trace("artifacts/gallery-composition-trace.json");
        QVERIFY(trace.open(QIODevice::WriteOnly));
        QVERIFY(trace.write(QJsonDocument(QJsonObject{{"displayHz", background.screen()->refreshRate()},
            {"dpr", dpr}, {"capture", capturePath}, {"controlledBackground", true},
            {"markerOnlyInTestRaster", !unmarked}, {"unmodifiedProductionRaster", unmarked},
            {"heartbeatEnabled", heartbeat}, {"heartbeatPaints", pulsePaints}, {"phases", serialized}}).toJson()) > 0);
        QVERIFY(trace.commit());
        qInfo() << "gallery_composed_motion_samples" << samples.size() << "marker_frames" << found;
        QVERIFY(samples.size() >= 20);
        QVERIFY2(found >= 20, "Compositor probe did not observe enough marker positions");
        if (unmarked) {
            int baseline = INT_MAX;
            for (const auto &value : samples)
                baseline = qMin(baseline, value.toObject().value("nonBackgroundRows").toInt());
            for (const auto &phase : phases) {
                if (phase.name.startsWith("control")) continue;
                const bool closing = phase.name.startsWith("closing");
                for (const auto &tick : phase.ticks)
                    if (tick.time - phase.start >= 700000)
                        QVERIFY2(tick.cachedPixels, "Raster content kept repainting after the first exposed frame");
                const qint64 begin = phase.start + (closing ? 40 : 70) * 10000;
                const qint64 end = phase.start + (closing ? 90 : 210) * 10000;
                int observed = 0, visible = 0;
                for (const auto &value : samples) {
                    const auto row = value.toObject();
                    const qint64 time = row.value("qpc100ns").toString().toLongLong();
                    if (time < begin || time > end) continue;
                    ++observed;
                    if (row.value("nonBackgroundRows").toInt() >= baseline + 64) ++visible;
                }
                qInfo() << "gallery_composed_raster_visibility" << phase.name
                        << "observed" << observed << "visible" << visible << "background_rows" << baseline;
                QVERIFY2(observed >= (closing ? 1 : 3), "Insufficient compositor samples for raster visibility");
                QVERIFY2(visible >= qCeil(observed * .8), "Gallery raster disappeared during visible motion");
                if (closing) {
                    int settledSamples = 0, residualRows = 0;
                    for (const auto &value : samples) {
                        const auto row = value.toObject();
                        const qint64 time = row.value("qpc100ns").toString().toLongLong();
                        if (time < phase.end || time > phase.end + 650000) continue;
                        ++settledSamples;
                        residualRows = qMax(residualRows,
                            row.value("nonBackgroundRows").toInt() - baseline);
                    }
                    qInfo() << "gallery_composed_closed_background" << phase.name
                            << "observed" << settledSamples << "residual_rows" << residualRows;
                    QVERIFY2(settledSamples >= 1, "No native sample after the gallery was hidden");
                    QCOMPARE(residualRows, 0);
                }
            }
        }
#endif
    }

    void gallerySlideUsesOneFrameAndMeetsDisplayCadence() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        WidgetLibraryDialog gallery;
        gallery.prepareBackdrop();
        gallery.show();
        QVERIFY(gallery.m_transitionFrame);
        QVERIFY(gallery.m_slideAnimation);
        const auto revision = gallery.frameRevision();
        const QRect sourceGeometry = gallery.geometry();
        QPointer<QWidget> frame = gallery.m_transitionFrame;
        int nativeCachedMoves = 0, nativeRedrawingMoves = 0;
#ifdef Q_OS_WIN
        class CachedMoves final : public QAbstractNativeEventFilter {
        public:
            QPointer<QWidget> frame;
            int &moves, &redrawing;
            CachedMoves(QWidget *target, int &all, int &redraw)
                : frame(target), moves(all), redrawing(redraw) {
                qApp->installNativeEventFilter(this);
            }
            ~CachedMoves() override { qApp->removeNativeEventFilter(this); }
            bool nativeEventFilter(const QByteArray &, void *event, qintptr *) override {
                const auto *message = static_cast<MSG *>(event);
                if (frame && message->hwnd == reinterpret_cast<HWND>(frame->internalWinId()) &&
                    message->message == WM_WINDOWPOSCHANGED && !frame->updatesEnabled()) {
                    const auto *position = reinterpret_cast<WINDOWPOS *>(message->lParam);
                    if (!(position->flags & SWP_NOMOVE)) {
                        ++moves;
                        if (!(position->flags & SWP_NOREDRAW)) ++redrawing;
                    }
                }
                return false;
            }
        } nativeMoves(frame, nativeCachedMoves, nativeRedrawingMoves);
#endif
        QList<double> ticks, timerTicks;
        QList<int> geometryTimes;
        QJsonArray timerSamples;
        QElapsedTimer elapsed;
        elapsed.start();
        const auto connection = connect(gallery.m_slideAnimation, &QPropertyAnimation::valueChanged,
            &gallery, [&](const QVariant&) {
                ticks.append(elapsed.nsecsElapsed() / 1e6);
                geometryTimes.append(gallery.m_slideAnimation->currentTime());
            });
        const auto timerConnection = connect(&gallery.m_renderTimer, &QTimer::timeout,
            &gallery, [&] {
                const double now = elapsed.nsecsElapsed() / 1e6;
                timerTicks.append(now);
                timerSamples.append(QJsonObject{{"elapsedMs", now},
                    {"animationMs", gallery.m_slideAnimation->currentTime()},
                    {"geometryLastMs", ticks.isEmpty() ? 0 : ticks.last()},
                    {"rasterY", frame ? frame->y() : -1}});
            });
        while (gallery.m_renderTimer.isActive() && elapsed.elapsed() < 1200) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
            QThread::msleep(1);
            QCOMPARE(gallery.geometry(), sourceGeometry);
            if (gallery.m_renderTimer.isActive())
                QCOMPARE(gallery.frameRevision(), revision);
        }
        disconnect(connection);
        disconnect(timerConnection);
        QTRY_VERIFY(!frame);
        QVERIFY(ticks.size() >= 12);
        const double budget = 1000.0 / qMax(1.0, gallery.screen()->refreshRate());
        const auto *slide = gallery.m_slideAnimation;
        const int travel = qAbs(slide->endValue().toRect().y() - slide->startValue().toRect().y());
        const QEasingCurve curve = slide->easingCurve();
        const auto positionAt = [&](double ms) {
            return travel * curve.valueForProgress(qMin(1., ms / slide->duration()));
        };
        QList<double> intervals;
        for (int i = 1; i < ticks.size(); ++i) {
            const int previous = geometryTimes[i - 1];
            // Integer window geometry can repeat as the spring begins or settles.
            if (positionAt(previous + budget) - positionAt(previous) >= 1.)
                intervals.append(ticks[i] - ticks[i - 1]);
        }
        QVERIFY(intervals.size() >= 12);
        std::sort(intervals.begin(), intervals.end());
        const double p95 = intervals.at(qMin(intervals.size() - 1, qsizetype(intervals.size() * .95)));
        qInfo() << "gallery_slide_display_hz" << gallery.screen()->refreshRate()
            << "updates" << ticks.size() << "median_ms" << intervals.at(intervals.size()/2)
            << "p95_ms" << p95 << "frame_budget_ms" << budget
            << "GL_restore_frames" << gallery.frameRevision() - revision;
        QList<double> timerIntervals;
        for (int i = 1; i < timerTicks.size(); ++i)
            timerIntervals.append(timerTicks[i] - timerTicks[i - 1]);
        std::sort(timerIntervals.begin(), timerIntervals.end());
        const double timerP95 = timerIntervals.isEmpty() ? 0 : timerIntervals.at(
            qMin(timerIntervals.size() - 1, qsizetype(timerIntervals.size() * .95)));
        qInfo() << "gallery_timer_diagnostic" << "ticks" << timerTicks.size()
                << "p95_ms" << timerP95 << "geometry_intervals_ms" << intervals;
        QFile cadenceFile("artifacts/gallery-cadence-diagnostic.json");
        QVERIFY(cadenceFile.open(QIODevice::WriteOnly));
        cadenceFile.write(QJsonDocument(QJsonObject{{"budgetMs", budget},
            {"geometryP95Ms", p95}, {"timerP95Ms", timerP95},
            {"samples", timerSamples}, {"nativeCachedMoves", nativeCachedMoves},
            {"nativeRedrawingMoves", nativeRedrawingMoves}}).toJson());
        cadenceFile.close();
        qInfo() << "gallery_native_cached_moves" << nativeCachedMoves
                << "redrawing_moves" << nativeRedrawingMoves;
#ifdef Q_OS_WIN
        QVERIFY(nativeCachedMoves >= 12);
        QCOMPARE(nativeRedrawingMoves, 0);
#endif
        QVERIFY2(timerP95 > 0 && timerP95 <= budget, "Gallery spring sampling misses the frame budget");
        QVERIFY2(p95 <= budget, "Gallery geometry updates miss the frame budget during visible motion");
        QElapsedTimer snapshotClock;
        snapshotClock.start();
        QVERIFY(gallery.grab().save("artifacts/gallery-depth.png"));
        const double snapshotMs = snapshotClock.nsecsElapsed() / 1e6;
        // Opening and diagnostic PNG encoding cannot consume the closing phase's budget.
        QElapsedTimer closingClock;
        closingClock.start();
        gallery.closeGallery();
        QVERIFY(gallery.m_transitionFrame);
        const auto closingRevision = gallery.frameRevision();
        const qreal opacity = gallery.windowOpacity();
        QCOMPARE(opacity, 0.0);
        while (gallery.isVisible() && closingClock.elapsed() < 2000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
            QThread::msleep(1);
            if (gallery.isVisible()) QCOMPARE(gallery.frameRevision(), closingRevision);
        }
        qInfo() << "gallery_closing_phase_ms" << closingClock.nsecsElapsed() / 1e6
                << "diagnostic_snapshot_ms" << snapshotMs;
        QVERIFY(!gallery.isVisible());
        QVERIFY(!gallery.m_transitionFrame);
        QCOMPARE(gallery.windowOpacity(), 0.0); // No hidden full-opacity reset.
    }

    void settingsAndPopupFadesIgnoreNativeMenuEffectSwitch() {
        qApp->setProperty("windowMotionDisabled", false);
        auto restore = qScopeGuard([] { qApp->setProperty("windowMotionDisabled", true); });
        QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
        SettingsDialog settings(false);
        settings.show();
        QVERIFY(settings.windowOpacity() < .1);
        QVERIFY(QTest::qWaitForWindowExposed(&settings));
        QTRY_VERIFY(settings.windowOpacity() > .99);
        settings.hide();
        QPointer<QWidget> closing;
        for (auto* w : QApplication::topLevelWidgets())
            if (w->objectName() == "windowClosingFrame") closing = w;
        QVERIFY(closing);
        QVERIFY(closing->grab().save("artifacts/settings-fade-out.png"));
        QTRY_VERIFY(!closing);
        QWidget popup(nullptr, Qt::Popup);
        popup.resize(240, 150);
        popup.show();
        QVERIFY(popup.windowOpacity() < .1);
        QTRY_VERIFY(popup.windowOpacity() > .99);
        popup.hide();
        closing = nullptr;
        for (auto* w : QApplication::topLevelWidgets())
            if (w->objectName() == "windowClosingFrame") closing = w;
        QVERIFY(closing);
        QTRY_VERIFY(!closing);
    }

    void standardMenusKeepEditingActionsAndBasePopupMaterial() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        QLineEdit input;
        input.setText(QStringLiteral("选择这段文字"));
        input.resize(300, 50);
        input.show();
        QVERIFY(QTest::qWaitForWindowExposed(&input));
        bool sawGlass = false;
        QTimer::singleShot(100, &input, [&] {
            auto* menu = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            sawGlass = true;
            // Select All is the final standard QLineEdit action.
            menu->actions().last()->trigger();
            menu->close();
        });
        QTimer::singleShot(1500, &input, [] { if (auto* popup = QApplication::activePopupWidget()) popup->close(); });
        QContextMenuEvent request(QContextMenuEvent::Mouse, QPoint(30, 20), input.mapToGlobal(QPoint(30, 20)));
        QApplication::sendEvent(&input, &request);
        QVERIFY(sawGlass);
        QCOMPARE(input.selectedText(), input.text());
        LiquidGlassMenu trayStyle(input.font(), &input);
        auto* checked = trayStyle.addAction(QStringLiteral("开机自启动"));
        checked->setCheckable(true);
        checked->setChecked(true);
        trayStyle.addAction(QStringLiteral("不可用"))->setEnabled(false);
        // QSystemTrayIcon and tool buttons enter through QMenu::popup directly.
        static_cast<QMenu*>(&trayStyle)->popup(input.mapToGlobal(QPoint(30, 20)));
        QVERIFY(QTest::qWaitForWindowExposed(&trayStyle));
        auto* surface = trayStyle.findChild<QtGlassFlowScene*>();
        QVERIFY(surface);
        QTRY_VERIFY(surface->frameRevision() > 0);
        QVERIFY(!surface->m_bgImage.isNull());
        trayStyle.hide();
    }

    void windowFadesSettleWhenMotionIsDisabled_data() {
        QTest::addColumn<int>("phase");
        QTest::addColumn<QByteArray>("preference");
        const QStringList phases{"opening", "closing", "hidden-reopen", "held-cover"};
        for (const QByteArray preference : {QByteArray("windowMotionDisabled"),
                                           QByteArray("desktopReduceMotion")})
            for (int phase = 0; phase < phases.size(); ++phase)
                QTest::newRow(qPrintable(QString::fromLatin1(preference) + '-' + phases[phase]))
                    << phase << preference;
    }

    void windowFadesSettleWhenMotionIsDisabled() {
        QFETCH(int, phase);
        QFETCH(QByteArray, preference);
        const auto oldDisabled = qApp->property("windowMotionDisabled");
        const auto oldReduced = qApp->property("desktopReduceMotion");
        auto restore = qScopeGuard([&] {
            qApp->setProperty("windowMotionDisabled", oldDisabled);
            qApp->setProperty("desktopReduceMotion", oldReduced);
        });
        qApp->setProperty("windowMotionDisabled", false);
        qApp->setProperty("desktopReduceMotion", false);
        const auto ghosts = [] {
            QList<QWidget*> result;
            for (auto *window : QApplication::topLevelWidgets())
                if (window->objectName() == "windowClosingFrame") result.append(window);
            return result;
        };
        QTRY_VERIFY(ghosts().isEmpty());
        QDialog dialog;
        dialog.resize(220, 120);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *fade = dialog.findChild<QPropertyAnimation*>("windowOpeningFade");
        QVERIFY(fade);
        QTRY_COMPARE(fade->state(), QAbstractAnimation::Running);
        fade->pause();
        fade->setCurrentTime(fade->duration() / 3);
        QVERIFY(dialog.windowOpacity() > .1 && dialog.windowOpacity() < .99);
        if (phase == 1) {
            fade->setCurrentTime(fade->duration());
            dialog.setWindowOpacity(1);
        }
        if (phase != 0) {
            dialog.hide();
            QVERIFY(!dialog.isVisible());
            QCOMPARE(ghosts().size(), 1);
        }
        if (phase == 2) QTRY_VERIFY(ghosts().isEmpty());
        if (phase == 3) dialog.show(); // hold cover until replacement's first paint
        qApp->setProperty(preference.constData(), true);
        // A synchronous preference change must settle without another fade or idle timeout.
        QVERIFY2(ghosts().isEmpty(), "Disabling motion left a fading or held snapshot visible");
        if (phase == 2) dialog.show();
        if (dialog.isVisible()) QCOMPARE(dialog.windowOpacity(), 1.0);
        QVERIFY(!dialog.findChild<QPropertyAnimation*>("windowOpeningFade"));
        dialog.show();
        QCOMPARE(dialog.windowOpacity(), 1.0);
        dialog.hide();
        QVERIFY(ghosts().isEmpty());
        qApp->setProperty(preference.constData(), false);
        dialog.show();
        QVERIFY(dialog.windowOpacity() < 1);
        QTRY_VERIFY(dialog.windowOpacity() > .99);
        dialog.hide();
        QTRY_VERIFY(ghosts().isEmpty());
    }

    void windowFadesKeepHideImmediateAndCancelOldGhosts() {
        qApp->setProperty("windowMotionDisabled", false);
        auto restore = qScopeGuard([] { qApp->setProperty("windowMotionDisabled", true); });
        QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
        QDialog dialog;
        dialog.resize(220, 120);
        dialog.show();
        QVERIFY(dialog.windowOpacity() < 1);
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QTRY_VERIFY(dialog.windowOpacity() > .99);
        const auto ghosts = [] {
            QList<QWidget*> result;
            for (auto* w : QApplication::topLevelWidgets())
                if (w->objectName() == QStringLiteral("windowClosingFrame")) result.append(w);
            return result;
        };
        dialog.hide();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(ghosts().size(), 1);
        QVERIFY(ghosts().first()->testAttribute(Qt::WA_TransparentForMouseEvents));
        QVERIFY(ghosts().first()->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        dialog.show();
        QTRY_COMPARE(ghosts().size(), 0);
        QTRY_VERIFY(dialog.windowOpacity() > .99);
        dialog.close();
        QVERIFY(!dialog.isVisible());
        QTRY_VERIFY(ghosts().isEmpty());
        WidgetLibraryDialog library;
        QElapsedTimer opening;
        opening.start();
        library.prepareBackdrop();
        const double preparedMs = opening.nsecsElapsed() / 1e6;
        const QRect target = library.m_backdropRect;
        QVERIFY(library.y() > target.bottom());
        library.show();
        const double shownMs = opening.nsecsElapsed() / 1e6;
        QVERIFY(library.m_slideAnimation);
        QVERIFY(library.m_renderTimer.isActive());
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTRY_COMPARE(library.m_slideAnimation->state(), QAbstractAnimation::Stopped);
        QTRY_VERIFY(library.windowOpacity() > .99);
        QCOMPARE(library.geometry(), target);
        qInfo() << "gallery_prepare_ms" << preparedMs << "gallery_show_ms" << shownMs
                << "gallery_ready_ms" << opening.nsecsElapsed() / 1e6;
        QVERIFY(library.grab().save("artifacts/gallery-no-imprints.png"));
        if (qEnvironmentVariableIsSet("WIDGET_PROFILE_GALLERY")) {
            const QFont font = AppFonts::displayFont(13, QFont::Normal);
            QTextLayout shaped(QStringLiteral("/ˌserənˈdɪpəti/"), font);
            shaped.beginLayout();
            shaped.createLine();
            shaped.endLayout();
            for (const auto& run : shaped.glyphRuns())
                qInfo() << "gallery_phonetic_face" << run.rawFont().familyName()
                        << run.rawFont().styleName() << run.rawFont().pixelSize() << run.glyphIndexes();
        }
        library.hide();
        QTRY_VERIFY(ghosts().isEmpty());
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Battery, false, "fade-card", 0, false);
        card.setDesktopLayerEnabled(false);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        QTRY_VERIFY(card.windowOpacity() > .99);
        QTRY_VERIFY(card.frameRevision() > 0);
        const QImage cardFrame = card.grab().toImage();
        QVERIFY(cardFrame.save("artifacts/widget-before-hide.png"));
        card.hide();
        QVERIFY(!card.isVisible());
        QCOMPARE(ghosts().size(), 1);
        const QImage closingFrame = ghosts().first()->grab().toImage();
        QVERIFY(closingFrame.save("artifacts/widget-closing-frame.png"));
        QCOMPARE(closingFrame.size(), cardFrame.size());
        // The fading image must retain actual widget content, including the GPU surface.
        const QPoint center(closingFrame.width() / 2, closingFrame.height() / 2);
        const QColor before = cardFrame.pixelColor(center), after = closingFrame.pixelColor(center);
        QVERIFY(qAbs(before.red() - after.red()) <= 2);
        QVERIFY(qAbs(before.green() - after.green()) <= 2);
        QVERIFY(qAbs(before.blue() - after.blue()) <= 2);
        QTRY_VERIFY(ghosts().isEmpty());
        auto* disposed = new QDialog;
        disposed->setAttribute(Qt::WA_DeleteOnClose);
        disposed->resize(160, 100);
        QPointer<QDialog> guarded(disposed);
        disposed->show();
        QTRY_VERIFY(disposed->windowOpacity() > .99);
        disposed->close();
        QTRY_VERIFY(!guarded);
        QTRY_VERIFY(ghosts().isEmpty());
        // Reopening then destroying before its first paint must release the held
        // cover too: no stopped animation can own a permanently visible ghost.
        auto* early = new QDialog;
        early->resize(160, 100);
        early->show();
        QTRY_VERIFY(early->windowOpacity() > .99);
        early->hide();
        QVERIFY(!ghosts().isEmpty());
        early->show();
        delete early;
        QTRY_VERIFY(ghosts().isEmpty());
        // Only the explicit app motion preference disables these effects.
        dialog.setProperty("settingsTheme", QVariantMap{{"motionSpeed", 0}});
        dialog.show();
        QCOMPARE(dialog.windowOpacity(), 1.0);
        dialog.hide();
        QVERIFY(ghosts().isEmpty());
    }

    void glassMenuAppearanceAndInput() {
        const bool profile = qEnvironmentVariableIsSet("WIDGET_PROFILE_MENU");
        if (profile) QVERIFY(RenderDiagnostics::initialize("artifacts/menu-profile"));
        const auto stopProfile = qScopeGuard([profile] { if (profile) RenderDiagnostics::shutdown(); });
        AppSettings().setValue("appearance/liveBackdrop", false);
        AppSettings().setValue("performance/renderScale", 1.5);
        DesktopWidget::setGlobalFontSmoothing(3);
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(16);
        DesktopWidget::applyFontSmoothing(font);
        ColorWindow backdrop;
        backdrop.color = QColor(36, 75, 125);
        backdrop.centerStripe = QColor(210, 143, 66);
        const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
        backdrop.setGeometry(QRect(available.center() - QPoint(220, 160), QSize(440, 320)));
        backdrop.show();
        backdrop.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&backdrop));
        QTest::qWait(100);
        const QPoint probe = backdrop.frameGeometry().topLeft() + QPoint(12, 12);
        QScreen* output = backdrop.screen();
        const auto outsideMenu = [&] {
            const QPoint local = probe - output->geometry().topLeft();
            return output->grabWindow(0, local.x(), local.y(), 3, 3).toImage();
        };
        const QImage beforeMenu = outsideMenu();
        QVERIFY(!beforeMenu.isNull());
        LiquidGlassMenu menu(font, &backdrop);
        QAction* add = menu.addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
        menu.addSeparator();
        QAction* search = menu.addGlassAction(QStringLiteral("搜索城市…"), LiquidGlassMenu::Icon::Search);
        menu.addSeparator();
        QAction* remove = menu.addGlassAction(QStringLiteral("删除此组件"), LiquidGlassMenu::Icon::Remove);
        remove->setEnabled(false);
        QSignalSpy triggered(&menu, &QMenu::triggered);
        QElapsedTimer firstFrame;
        firstFrame.start();
        menu.popup(backdrop.pos() + QPoint(90, 90));
        const double popupMs = firstFrame.nsecsElapsed() / 1e6;
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const double exposedMs = firstFrame.nsecsElapsed() / 1e6;
        auto* surface = menu.findChild<QtGlassFlowScene*>();
        QVERIFY(surface);
        QTRY_VERIFY(surface->frameRevision() > 0);
        qInfo() << "menu_first_frame_ms" << firstFrame.nsecsElapsed() / 1e6
                << "popup_sync_ms" << popupMs << "exposed_ms" << exposedMs;
        QCOMPARE(surface->glassOpacity(), 1.0f);
        QTRY_COMPARE(surface->glassPresentationOpacity(), 1.0f);
        QVERIFY(!menu.geometry().contains(probe));
        QCOMPARE(outsideMenu(), beforeMenu);
        QCOMPARE(surface->renderScale(), 1.5f);
        QVERIFY(NativeWindows::isGlassWindow(menu.winId()));
        QTest::keyClick(&menu, Qt::Key_Down);
        QCOMPARE(menu.activeAction(), add);
        QTest::keyClick(&menu, Qt::Key_Down);
        QCOMPARE(menu.activeAction(), search);
        QTest::qWait(50);
        QImage frame = surface->grabFramebuffer();
        QVERIFY(!frame.isNull());
        QVERIFY(frame.pixelColor(0, 0).alpha() < 10);
        QVERIFY(frame.pixelColor(frame.width() / 2, frame.height() / 2).alpha() > 245);
        QVERIFY(frame.save(QStringLiteral("artifacts/glass-menu.png")));
        QVERIFY(menu.grab().save(QStringLiteral("artifacts/glass-menu-window.png")));
        QTest::qWait(80);
        QVERIFY(output->grabWindow(0, menu.x() - output->geometry().x(),
            menu.y() - output->geometry().y(), menu.width(), menu.height())
            .save(QStringLiteral("artifacts/glass-menu-screen.png")));
        QTest::qWait(250);
        const quint64 idleRevision = surface->frameRevision();
        QTest::qWait(120);
        QCOMPARE(surface->frameRevision(), idleRevision);
        QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, menu.actionGeometry(remove).center());
        QCOMPARE(triggered.count(), 0);
        QVERIFY(menu.isVisible());
        menu.setActiveAction(search);
        QTest::keyClick(&menu, Qt::Key_Return);
        QCOMPARE(triggered.count(), 1);
        QCOMPARE(qvariant_cast<QAction*>(triggered.at(0).at(0)), search);
        QVERIFY(!menu.isVisible());
        QVERIFY(!NativeWindows::isGlassWindow(menu.winId()));
        const quint64 revision = surface->frameRevision();
        QTest::qWait(80);
        QCOMPARE(surface->frameRevision(), revision);

        menu.popup(available.bottomRight() - QPoint(1, 1));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QVERIFY2(available.contains(menu.geometry()), qPrintable(QStringLiteral("screen %1,%2 %3x%4 menu %5,%6 %7x%8")
            .arg(available.x()).arg(available.y()).arg(available.width()).arg(available.height())
            .arg(menu.x()).arg(menu.y()).arg(menu.width()).arg(menu.height())));
        QTest::keyClick(&menu, Qt::Key_Escape);
        QVERIFY(!menu.isVisible());
        QCOMPARE(triggered.count(), 1);

        menu.popup(backdrop.pos() + QPoint(90, 90));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, menu.actionGeometry(add).center());
        QCOMPARE(triggered.count(), 2);
        QCOMPARE(qvariant_cast<QAction*>(triggered.at(1).at(0)), add);
        QVERIFY(!menu.isVisible());
        menu.popup(backdrop.pos() + QPoint(90, 90));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, QPoint(-15, -15));
        QVERIFY(!menu.isVisible());
        QCOMPARE(triggered.count(), 2);
    }

    void reusedGlassMenusKeepBoundedResourcesAndModalOwnership() {
        QWidget host;
        host.resize(300, 180);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<LiquidGlassMenu> menu = LiquidGlassMenu::reusable(&host, "context");
        QVERIFY(menu);
        QPointer<QtGlassFlowScene> surface = menu->findChild<QtGlassFlowScene*>();
        QVERIFY(surface);
        QPointer<QOpenGLContext> context;
        for (int round = 0; round < 4; ++round) {
            auto* acquired = LiquidGlassMenu::reusable(&host, "context");
            QCOMPARE(acquired, menu.data());
            QVERIFY(menu->actions().isEmpty());
            menu->addAction(QStringLiteral("第 %1 轮").arg(round));
            menu->popup(host.mapToGlobal(QPoint(20, 30)));
            QVERIFY(QTest::qWaitForWindowExposed(menu));
            QTRY_VERIFY(surface->frameRevision() > 0);
            QVERIFY(!LiquidGlassMenu::reusable(&host, "context"));
            if (context) QCOMPARE(surface->context(), context.data());
            context = surface->context();
            const WId id = menu->winId();
            QVERIFY(NativeWindows::isGlassWindow(id));
            menu->hide();
            QVERIFY(!NativeWindows::isGlassWindow(id));
            QCOMPARE(host.findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly).size(), 1);
        }
        menu->popup(host.mapToGlobal(QPoint(20, 30)));
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        host.hide();
        QTRY_VERIFY(!menu->isVisible());
        QVERIFY(!NativeWindows::isGlassWindow(menu->winId()));
        host.show();
        // A user cannot select a freshly reopened window until native activation
        // has completed; exposure alone leaves its queued activation pending.
        QVERIFY(QTest::qWaitForWindowActive(&host));
        auto* borrowed = new QAction(QStringLiteral("保留外部动作"), &host);
        menu->addAction(borrowed);
        QCOMPARE(LiquidGlassMenu::reusable(&host, "context"), menu.data());
        QVERIFY(host.children().contains(borrowed));
        auto* accept = menu->addAction(QStringLiteral("选择"));
        bool hiddenWhileExecuting = false;
        connect(menu, &QMenu::aboutToHide, &host, [&] {
            hiddenWhileExecuting = LiquidGlassMenu::reusable(&host, "context") == nullptr;
        });
        QTimer::singleShot(30, &host, [menu, accept] {
            if (menu) { menu->setActiveAction(accept); QTest::keyClick(menu, Qt::Key_Return); }
        });
        QCOMPARE(menu->exec(host.mapToGlobal(QPoint(20, 30))), accept);
        QVERIFY(hiddenWhileExecuting);
        QCOMPARE(LiquidGlassMenu::reusable(&host, "context"), menu.data());
        QVERIFY(menu->actions().isEmpty());
        auto doomedOwner = std::make_unique<QWidget>();
        QPointer<LiquidGlassMenu> doomed = LiquidGlassMenu::reusable(doomedOwner.get(), "context");
        doomed->addAction(QStringLiteral("宿主关闭"));
        QPointer<QtGlassFlowScene> doomedSurface = doomed->findChild<QtGlassFlowScene*>();
        QTimer::singleShot(30, &host, [&] { doomedOwner.reset(); });
        QVERIFY(!doomed->exec(host.mapToGlobal(QPoint(20, 30))));
        QVERIFY(!doomed);
        QVERIFY(!doomedSurface);
    }

    void textEditingMenusReuseGraphicsAndSurviveOwnerClosing() {
        QWidget host;
        QVBoxLayout layout(&host);
        QLineEdit first(QStringLiteral("第一段文字")), second(QStringLiteral("第二段不同的文字"));
        layout.addWidget(&first); layout.addWidget(&second);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        host.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&host));
        QPointer<LiquidGlassMenu> previous;
        QPointer<QOpenGLContext> context;
        for (int round=0; round<4; ++round) {
            auto* line = round % 2 ? &second : &first;
            host.activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(&host));
            line->setFocus();
            QTRY_VERIFY2(line->hasFocus(), qPrintable(QString("Edit menu round %1: host active=%2 focus=%3")
                .arg(round).arg(host.isActiveWindow())
                .arg(QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "none")));
            line->deselect();
            bool inspected = false;
            QTimer closer;
            // Inspect the observable popup, not an assumed cold-open deadline.
            closer.setSingleShot(false);
            connect(&closer, &QTimer::timeout, &host, [&] {
                auto* menu = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
                if (!menu) return;
                closer.stop();
                if (previous) QCOMPARE(menu, previous.data());
                auto* surface = menu->findChild<QtGlassFlowScene*>();
                QTRY_VERIFY(surface->frameRevision() > 0);
                if (context) QCOMPARE(surface->context(), context.data());
                context = surface->context(); previous = menu;
                inspected = true;
                menu->actions().last()->trigger();
                menu->hide();
            });
            closer.start(25);
            QTimer watchdog;
            watchdog.setSingleShot(true);
            connect(&watchdog, &QTimer::timeout, &host, [] {
                if (auto* popup = QApplication::activePopupWidget()) popup->close();
            });
            watchdog.start(2000);
            QContextMenuEvent request(QContextMenuEvent::Mouse, QPoint(10, 10),
                                      line->mapToGlobal(QPoint(10, 10)));
            QApplication::sendEvent(line, &request);
            watchdog.stop();
            closer.stop();
            QVERIFY(inspected);
            QCOMPARE(line->selectedText(), line->text());
            QVERIFY(previous && previous->actions().isEmpty());
            QVERIFY(line->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly).isEmpty());
        }
        QCOMPARE(host.findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly).size(), 1);
        auto doomed = std::make_unique<QLineEdit>(QStringLiteral("关闭宿主"));
        doomed->show();
        QVERIFY(QTest::qWaitForWindowExposed(doomed.get()));
        doomed->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(doomed.get()));
        QPointer<QLineEdit> doomedGuard = doomed.get();
        QTimer::singleShot(30, &host, [&] { doomed.reset(); });
        QContextMenuEvent request(QContextMenuEvent::Mouse, QPoint(10, 10),
                                  doomed->mapToGlobal(QPoint(10, 10)));
        QApplication::sendEvent(doomed.get(), &request);
        QVERIFY(!doomedGuard);
    }

    void desktopSearchContextKeepsChosenResultAcrossRefresh() {
        QTemporaryDir roots;
        QVERIFY(roots.isValid());
        ShellPreferences::instance()->setValue("shell/search/directories", roots.path());
        ApplicationCatalog apps(nullptr, false);
        QStringList commands;
        SearchPanel panel(&apps, [&](const QString& command) { commands.append(command); });
        panel.open(false, QGuiApplication::primaryScreen());
        QTRY_VERIFY(!panel.m_fileIndexBusy);
        panel.setQuery(QStringLiteral("测试"));
        SearchPanel::Result chosen;
        chosen.name = QStringLiteral("已选操作"); chosen.id = "chosen"; chosen.kind = 2;
        panel.m_results = {chosen};
        panel.update();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        const auto resultRect = [&] {
            for (const auto& hit : panel.m_hits)
                if (hit.id == "result:0") return hit.rect;
            return QRectF{};
        };
        QTRY_VERIFY(!resultRect().isEmpty());
        QPointer<LiquidGlassMenu> previous;
        for (int round=0; round<2; ++round) {
            panel.m_results = {chosen};
            const QPoint point = resultRect().center().toPoint();
            QContextMenuEvent request(QContextMenuEvent::Mouse, point, panel.mapToGlobal(point));
            QApplication::sendEvent(&panel, &request);
            auto* menu = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
            QVERIFY(menu);
            if (previous) QCOMPARE(menu, previous.data());
            previous = menu;
            panel.m_results[0].id = "changed-after-opening";
            QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Return);
            QTRY_VERIFY(!panel.isVisible());
            QVERIFY(!menu->isVisible());
            QCOMPARE(commands.size(), round+1);
            QCOMPARE(commands.last(), QStringLiteral("chosen"));
            if (round == 0) {
                panel.open(false, QGuiApplication::primaryScreen());
                QTRY_VERIFY(!panel.m_fileIndexBusy);
                panel.setQuery(QStringLiteral("测试"));
                panel.m_results = {chosen}; panel.update();
                QVERIFY(QTest::qWaitForWindowExposed(&panel));
                QTRY_VERIFY(!resultRect().isEmpty());
            }
        }
    }

    void macChoiceMenusReuseGraphicsAcrossControlsAndRefreshItems() {
        MacDialog dialog;
        auto* layout = new QVBoxLayout(dialog.body());
        auto* first = new MacComboBox(dialog.body());
        auto* second = new MacComboBox(dialog.body());
        first->addItems({QStringLiteral("第一组 A"), QStringLiteral("第一组 B")});
        second->addItems({QStringLiteral("第二组 A"), QStringLiteral("第二组 B"), QStringLiteral("第二组 C")});
        layout->addWidget(first); layout->addWidget(second);
        dialog.resize(380, 190); dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QPointer<LiquidGlassMenu> previous;
        QPointer<QOpenGLContext> context;
        QSignalSpy firstSignals(first, &QComboBox::activated);
        QSignalSpy secondSignals(second, &QComboBox::activated);
        QList<double> elapsedMs;
        for (int round = 0; round < 4; ++round) {
            auto* combo = round % 2 ? second : first;
            const int choice = round % 2 ? 2 : 1;
            bool inspected = false;
            QElapsedTimer elapsed; elapsed.start();
            QTimer closer;
            closer.setSingleShot(true);
            connect(&closer, &QTimer::timeout, &dialog, [&] {
                auto* active = dynamic_cast<LiquidGlassMenu*>(QApplication::activePopupWidget());
                if (!active) return;
                QTRY_VERIFY(active->findChild<QtGlassFlowScene*>()->frameRevision() > 0);
                elapsedMs.append(elapsed.nsecsElapsed()/1e6);
                if (previous) QCOMPARE(active, previous.data());
                previous = active;
                auto* surface = active->findChild<QtGlassFlowScene*>();
                if (context) QCOMPARE(surface->context(), context.data());
                context = surface->context();
                QCOMPARE(active->actions().size(), combo->count());
                for (int i=0; i<combo->count(); ++i)
                    QCOMPARE(active->actions()[i]->text(), combo->itemText(i));
                active->setActiveAction(active->actions()[choice]);
                inspected = true;
                QTest::keyClick(active, Qt::Key_Return);
            });
            closer.start(20);
            QTimer watchdog;
            watchdog.setSingleShot(true);
            connect(&watchdog, &QTimer::timeout, &dialog, [] {
                if (auto* popup = QApplication::activePopupWidget()) popup->close();
            });
            watchdog.start(2000);
            combo->showPopup();
            watchdog.stop();
            QVERIFY(inspected);
            QCOMPARE(combo->currentIndex(), choice);
            QVERIFY(previous && previous->actions().isEmpty());
            first->setItemText(0, QStringLiteral("动态更新 %1").arg(round));
        }
        QCOMPARE(firstSignals.count(), 2);
        QCOMPARE(secondSignals.count(), 2);
        QCOMPARE(dialog.findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly).size(), 1);
        qInfo() << "real_choice_menu_open_ms" << elapsedMs;
        dialog.reject();
    }

    void menusAttachGlassBeforeNativeCreationAndReuseContext() {
        QWidget host;
        host.resize(240, 160);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        LiquidGlassMenu menu(QApplication::font(), &host);
        menu.addAction(QStringLiteral("测试菜单"));
        auto* surface = menu.findChild<QtGlassFlowScene*>();
        QVERIFY(surface);
        QVERIFY(!surface->context());
        QCOMPARE(surface->frameRevision(), quint64(0));
        const WId initialHandle = menu.winId();
        const QPoint position = host.mapToGlobal(QPoint(20, 20));
        menu.popup(position);
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTRY_VERIFY(surface->frameRevision() > 0);
        QCOMPARE(menu.winId(), initialHandle);
        QVERIFY(NativeWindows::isGlassWindow(initialHandle));
        QPointer<QOpenGLContext> context = surface->context();
        QVERIFY(context);
        menu.hide();
        QVERIFY(!NativeWindows::isGlassWindow(initialHandle));
        const auto revision = surface->frameRevision();
        QTest::qWait(100);
        QCOMPARE(surface->frameRevision(), revision);
        menu.popup(position);
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTRY_VERIFY(surface->frameRevision() > revision);
        QCOMPARE(surface->context(), context.data());
        QCOMPARE(menu.winId(), initialHandle);
        menu.hide();
        QVERIFY(!NativeWindows::isGlassWindow(initialHandle));
    }

    void contextMenuLatencyAfterGraphicsInitialization() {
        AppSettings().setValue("appearance/liveBackdrop", false);
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Clock, false,
                           QStringLiteral("menu-latency-clock"), 2);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        QTRY_VERIFY(card.frameRevision() > 0);
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(16);
        DesktopWidget::applyFontSmoothing(font);
        QList<double> samples;
        for (int i = 0; i < 7; ++i) {
            QElapsedTimer elapsed;
            elapsed.start();
            LiquidGlassMenu menu(font, &card);
            menu.addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
            menu.addSeparator();
            menu.addGlassAction(QStringLiteral("删除此组件"), LiquidGlassMenu::Icon::Remove);
            menu.popup(card.frameGeometry().bottomRight());
            QVERIFY(QTest::qWaitForWindowExposed(&menu));
            auto* surface = menu.findChild<QtGlassFlowScene*>();
            QVERIFY(surface);
            QTRY_VERIFY(surface->frameRevision() > 0);
            samples.append(elapsed.nsecsElapsed() / 1e6);
            QTest::keyClick(&menu, Qt::Key_Escape);
            QVERIFY(!menu.isVisible());
            QTest::qWait(30);
        }
        const double first = samples.first();
        std::sort(samples.begin(), samples.end());
        qInfo() << "menu_new_instance_first_frame first_ms" << first
                << "median_ms" << samples.at(samples.size() / 2)
                << "max_ms" << samples.last() << "samples_ms" << samples;
        LiquidGlassMenu reusedMenu(font);
        QList<double> reusedSamples;
        for (int i = 0; i < 7; ++i) {
            reusedMenu.clear();
            reusedMenu.setHostWidget(&card);
            reusedMenu.addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
            reusedMenu.addSeparator();
            reusedMenu.addGlassAction(QStringLiteral("删除此组件"), LiquidGlassMenu::Icon::Remove);
            auto* previousSurface = reusedMenu.findChild<QtGlassFlowScene*>();
            const quint64 revision = previousSurface ? previousSurface->frameRevision() : 0;
            QElapsedTimer elapsed;
            elapsed.start();
            reusedMenu.popup(card.frameGeometry().bottomRight());
            QVERIFY(QTest::qWaitForWindowExposed(&reusedMenu));
            auto* surface = reusedMenu.findChild<QtGlassFlowScene*>();
            QVERIFY(surface);
            QTRY_VERIFY(surface->frameRevision() > revision);
            reusedSamples.append(elapsed.nsecsElapsed() / 1e6);
            QTest::keyClick(&reusedMenu, Qt::Key_Escape);
            QVERIFY(!reusedMenu.isVisible());
            QTest::qWait(30);
        }
        const double reusedFirst = reusedSamples.takeFirst();
        std::sort(reusedSamples.begin(), reusedSamples.end());
        qInfo() << "menu_shared_first_frame initial_ms" << reusedFirst
                << "median_ms" << reusedSamples.at(reusedSamples.size() / 2)
                << "max_ms" << reusedSamples.last() << "samples_ms" << reusedSamples;
    }
    void glassMenuLiveBackdropAndLifetime() {
        AppSettings().setValue("performance/renderScale", 1.5);
        QFont font(DesktopWidget::pingFangFontFamily());
        font.setPixelSize(14);
        ColorWindow backdrop;
        const QPoint origin = QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(200, 150);
        backdrop.setGeometry(QRect(origin, QSize(400, 300)));
        backdrop.show();
        backdrop.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&backdrop));
        for (bool live : {false, true}) {
            AppSettings().setValue("appearance/liveBackdrop", live);
            backdrop.color = QColor(200, 30, 20);
            backdrop.raise();
            backdrop.activateWindow();
            backdrop.repaint();
            QTest::qWait(200);
            LiquidGlassMenu menu(font);
            menu.addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
            menu.addGlassAction(QStringLiteral("删除此组件"), LiquidGlassMenu::Icon::Remove);
            menu.popup(origin + QPoint(80, 80));
            QVERIFY(QTest::qWaitForWindowExposed(&menu));
            auto* surface = menu.findChild<QtGlassFlowScene*>();
            QVERIFY(surface);
            QTRY_VERIFY(!surface->m_bgImage.isNull());
            QTRY_VERIFY_WITH_TIMEOUT(surface->m_bgImage.pixelColor(surface->m_bgImage.rect().center()).red() > 170, 2000);
            backdrop.color = QColor(20, 30, 210);
            backdrop.repaint();
            // Card rendering preference no longer freezes command menus.
            QTRY_VERIFY_WITH_TIMEOUT(surface->m_bgImage.pixelColor(surface->m_bgImage.rect().center()).blue() > 180, 2500);
            QTest::qWait(200);
            QVERIFY(surface->m_bgImage.pixelColor(surface->m_bgImage.rect().center()).blue() > 180);
            menu.close();
            QVERIFY(!NativeWindows::isGlassWindow(menu.winId()));
        }
        // 工作线程仍在采样时销毁菜单，验证对象上下文和请求代次保护失效接收者。
        for (int i = 0; i < 4; ++i) {
            auto* menu = new LiquidGlassMenu(font);
            menu->addGlassAction(QStringLiteral("添加小组件…"), LiquidGlassMenu::Icon::Add);
            menu->popup(origin + QPoint(80, 80));
            QTest::qWait(25);
            const WId id = menu->winId();
            delete menu;
            QVERIFY(!NativeWindows::isGlassWindow(id));
        }
        QTest::qWait(150);
    }

    void contextMenuAddsWidgetsAndCancellationDoesNotOpenDialogs() {
        DesktopWidget lifetimeAnchor(nullptr, DesktopWidget::CardKind::Clock, false);
        QPointer<QtGlassFlowScene> sharedMenuSurface;
        AppSettings().setValue("appearance/scale", .4);
        for (auto kind : {DesktopWidget::CardKind::Clock, DesktopWidget::CardKind::Weather}) {
            DesktopWidget card(nullptr, kind, false, QStringLiteral("context-menu-test"), 0);
            card.setDesktopCaptureEnabled(false);
            card.show();
            QVERIFY(QTest::qWaitForWindowExposed(&card));
            bool unexpectedDialog = false;
            QTimer dialogGuard;
            dialogGuard.setInterval(20);
            connect(&dialogGuard, &QTimer::timeout, &card, [&]() {
                for (QDialog* dialog : card.findChildren<QDialog*>())
                    if (dialog->isVisible()) {
                        unexpectedDialog = true;
                        dialog->reject();
                    }
            });
            dialogGuard.start();
            for (bool selectAdd : {false, true}) {
                bool foundAdd = false;
                QTimer selection;
                selection.setSingleShot(false);
                connect(&selection, &QTimer::timeout, &card, [&]() {
                    for (QWidget* popup : QApplication::topLevelWidgets()) {
                        auto* menu = dynamic_cast<LiquidGlassMenu*>(popup);
                        if (!menu || !menu->isVisible()) continue;
                        selection.stop();
                        auto* surface = menu->findChild<QtGlassFlowScene*>();
                        QVERIFY(surface);
                        if (sharedMenuSurface) QCOMPARE(surface, sharedMenuSurface.data());
                        sharedMenuSurface = surface;
                        QAction* add = nullptr;
                        for (QAction* action : menu->actions())
                            if (action->text() == QStringLiteral("添加小组件…"))
                                add = action;
                        foundAdd = add != nullptr;
                        if (selectAdd && add) {
                            menu->setActiveAction(add);
                            QTest::keyClick(menu, Qt::Key_Return);
                        } else {
                            menu->close();
                        }
                        break;
                    }
                });
                selection.start(50);
                QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(20, 20),
                                        card.mapToGlobal(QPoint(20, 20)));
                QApplication::sendEvent(&card, &event);
                QVERIFY(foundAdd);
                QVERIFY(!unexpectedDialog);
                QCOMPARE(bool(card.m_library && card.m_library->isVisible()), selectAdd);
                QVERIFY(!NativeWindows::isTopmost(card.winId()));
            }
            card.m_library->hide();
        }
        DesktopWidget host(nullptr, DesktopWidget::CardKind::Clock, false,
                           QStringLiteral("menu-library-host"), 0);
        DesktopWidget guest(nullptr, DesktopWidget::CardKind::Weather, false,
                            QStringLiteral("menu-library-guest"), 0);
        guest.showWidgetLibrary();
        QVERIFY(host.m_library && host.m_library->isVisible());
        QCOMPARE(guest.m_library, host.m_library);
        auto* shared = host.m_library;
        guest.showWidgetLibrary();
        QCOMPARE(host.m_library, shared);
        host.m_library->hide();
    }

    void libraryCancelDoesNotDrop() {
        DesktopWidget::setGlobalFontSmoothing(3);
        WidgetLibraryDialog library;
        library.prepareBackdrop();
        QScreen* libraryScreen = QGuiApplication::screenAt(QCursor::pos());
        if (!libraryScreen)
            libraryScreen = QGuiApplication::primaryScreen();
        QVERIFY(libraryScreen);
        // 恢复原来的从工作区下方滑入，首次映射时不闪现完整面板。
        QVERIFY(!library.isVisible());
        QVERIFY(library.y() > libraryScreen->availableGeometry().bottom());
        library.show();
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTest::qWait(350);
        library.grab().save("artifacts/gallery.png");
        QSignalSpy drops(&library, &WidgetLibraryDialog::widgetDropped);
        QFrame* tile = library.findChild<QFrame*>("widgetTile");
        QVERIFY(tile);
        const QPoint outside = library.geometry().topLeft() - QPoint(20, 20);
        mouse(*tile, QEvent::MouseButtonPress, {30, 30}, tile->mapToGlobal(QPoint(30, 30)), Qt::LeftButton, Qt::LeftButton);
        mouse(*tile, QEvent::MouseMove, {-60, -60}, outside, Qt::NoButton, Qt::LeftButton);
        QTest::keyClick(tile, Qt::Key_Escape);
        mouse(*tile, QEvent::MouseButtonRelease, {-60, -60}, outside, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(drops.count(), 0);
        mouse(*tile, QEvent::MouseButtonPress, {30, 30}, tile->mapToGlobal(QPoint(30, 30)), Qt::LeftButton, Qt::LeftButton);
        mouse(*tile, QEvent::MouseMove, {-60, -60}, outside, Qt::NoButton, Qt::LeftButton);
        mouse(*tile, QEvent::MouseButtonRelease, {-60, -60}, outside, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(drops.count(), 1);
        library.resize(600, 440);
        QTest::qWait(50);
        auto* scroll = library.findChild<QScrollArea*>();
        QVERIFY(scroll);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        library.grab().save("artifacts/gallery-compact.png");
        library.hide();
        QTest::qWait(100);
        const quint64 revision = library.frameRevision();
        QTest::qWait(120);
        QCOMPARE(library.frameRevision(), revision);
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void libraryFollowsAppearanceScale() {
        AppSettings().setValue("appearance/scale", 0.7);
        WidgetLibraryDialog library;
        auto* tile = library.findChild<QFrame*>("widgetTile");
        auto* search = library.findChild<QLineEdit*>();
        auto* footer = library.findChild<QFrame*>("footer");
        QVERIFY(tile && search && footer);
        QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const auto expectedSize = [screen](qreal scale) {
            const qreal fitted = WidgetLibraryDialog::fittedScaleForArea(screen->availableGeometry(), scale);
            return QSize(qRound(1980 * fitted), qRound(1026 * fitted));
        };
        const QSize expected = expectedSize(.7);
        QCOMPARE(library.size(), expected);
        const QSize tileSize = tile->size();
        QCOMPARE(search->height(), library.scaled(36));
        QCOMPARE(tileSize.width(), library.scaled(145));
        const qreal interfaceScale = library.m_interfaceScale;
        for (qreal desktopScale : {.4, .7, 1.25, 2.0}) {
            AppSettings().setValue("appearance/scale", desktopScale);
            WidgetLibraryDialog other;
            QCOMPARE(other.size(), expectedSize(desktopScale));
            QCOMPARE(other.m_tiles.first()->width(), other.scaled(145));
            QCOMPARE(other.m_search->height(), other.scaled(36));
            QVERIFY(qAbs(other.m_footer->height() - qRound(other.height() * .119)) <= 1);
            QCOMPARE(other.m_doneButton->size(), QSize(other.scaled(101), other.scaled(36)));
            QVERIFY(other.m_interfaceScale <= desktopScale);
            if (desktopScale == .4) {
                QCOMPARE(other.size(), QSize(792, 410));
                QCOMPARE(other.m_search->height(), 22);
                QCOMPARE(other.m_tiles.first()->size(), QSize(87, 87));
            }
        }
        AppSettings().setValue("appearance/scale", .7);
        library.prepareBackdrop();
        library.show();
        QVERIFY(QTest::qWaitForWindowExposed(&library));
        QTest::qWait(400);
        QVERIFY(screen->availableGeometry().contains(library.geometry()));
        const QImage gallery = library.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(gallery.save("artifacts/gallery-unified-scale-70.png"));
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                QCOMPARE(qAlpha(gallery.pixel(x, y)), 0);
                QCOMPARE(qAlpha(gallery.pixel(gallery.width() - 1 - x, y)), 0);
                QCOMPARE(qAlpha(gallery.pixel(x, gallery.height() - 1 - y)), 0);
                QCOMPARE(qAlpha(gallery.pixel(gallery.width() - 1 - x, gallery.height() - 1 - y)), 0);
            }
        }
        library.hide();
        AppSettings().setValue("appearance/scale", .7);
        DesktopWidget owner(nullptr, DesktopWidget::CardKind::Clock, false,
                            QStringLiteral("scale-library-owner"), 0);
        owner.showWidgetLibrary();
        QVERIFY(owner.m_library);
        auto* shared = owner.m_library;
        QCOMPARE(shared->m_interfaceScale, interfaceScale);
        const QSize initialCardSize = owner.size();
        owner.applyScale(1.25);
        QVERIFY(owner.size() != initialCardSize);
        QCOMPARE(owner.m_library, shared);
        QCOMPARE(shared->size(), expectedSize(1.25));
        QCOMPARE(shared->m_interfaceScale,
                 WidgetLibraryDialog::fittedScaleForArea(screen->availableGeometry(), 1.25));
        owner.syncGroupSettings(.7, false, false, false, 1.25, 2);
        QCOMPARE(shared->m_blurRadius, LiquidGlassStyle::kBlurRadius);
        QCOMPARE(shared->glassOpacity(), 1.0f);
        QCOMPARE(shared->renderScale(), 1.25f);
        QCOMPARE(shared->m_tiles.first()->size(), tileSize);
        QTest::qWait(400);
        QCOMPARE(shared->size(), expected);
        auto* scroll = shared->findChild<QScrollArea*>();
        QVERIFY(scroll);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY(shared->grab().save("artifacts/gallery-unified-scale-updated.png"));
        shared->hide();
    }

    void libraryScaleFitsDifferentWorkAreas() {
        for (const QRect& area : {QRect(0, 0, 1280, 720), QRect(-1920, 0, 1920, 1080),
                                 QRect(0, 0, 3840, 2160), QRect(0, 0, 3440, 1440),
                                 QRect(0, 0, 800, 600), QRect(0, 0, 320, 240)}) {
            QSize previous;
            for (qreal requested : {.4, .7, 1.0, 1.25, 2.0}) {
                const qreal fitted = WidgetLibraryDialog::fittedScaleForArea(area, requested);
                const QSize size(qRound(1980 * fitted), qRound(1026 * fitted));
                QVERIFY(size.width() <= area.width() - 32);
                QVERIFY(size.height() <= area.height() - 32);
                QVERIFY(fitted <= requested);
                QVERIFY(size.width() >= previous.width());
                QVERIFY(size.height() >= previous.height());
                if (1980 * requested <= area.width() - 32
                    && 1026 * requested <= area.height() - 32) {
                    QCOMPARE(fitted, requested);
                    QCOMPARE(size, QSize(qRound(1980 * requested), qRound(1026 * requested)));
                }
                QVERIFY(qAbs(size.width() * 1026 - size.height() * 1980) <= 1590);
                previous = size;
            }
        }
    }

    void hiddenConfigurationRoundTrip() {
        AppSettings().setValue("appearance/scale", 0.4);
        const QPoint point = QGuiApplication::primaryScreen()->availableGeometry().center();
        auto* widget = DesktopWidget::addWidget(DesktopWidget::CardKind::Clock, point);
        QVERIFY(widget);
        const QPoint saved = widget->pos();
        widget->hide();
        widget->saveConfiguration();
        delete widget;
        const auto restored = DesktopWidget::restoreWidgets();
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first()->pos(), saved);
        QVERIFY(!restored.first()->isVisible());
        restored.first()->toggleWidgetVisibility();
        QVERIFY(restored.first()->isVisible());
        QCOMPARE(restored.first()->pos(), saved);
        restored.first()->toggleWidgetVisibility();
        QVERIFY(!restored.first()->isVisible());
        QCOMPARE(restored.first()->pos(), saved);
        qDeleteAll(restored);
    }

    void partiallyOffscreenSavedCardIsRestoredWithinScreen() {
        AppSettings().setValue("appearance/scale", 0.4);
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect area = screen->availableGeometry();
        const QJsonArray widgets{QJsonObject{
            {"id", "partially-offscreen"}, {"type", "clock"}, {"variant", 0},
            {"x", area.right() - 10}, {"y", area.bottom() - 10},
            {"visible", false}}};
        QFile file(AppSettings::filePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        root.insert("widgets", widgets);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(QJsonDocument(root).toJson());
        file.close();

        const auto restored = DesktopWidget::restoreWidgets();
        QCOMPARE(restored.size(), 1);
        QVERIFY(area.contains(restored.first()->geometry()));
        QVERIFY(!restored.first()->isVisible());
        qDeleteAll(restored);
    }

    void opacityAndContextRecreation() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.setRenderScale(1.5f);
        QCOMPARE(glass.renderScale(), 1.5f);
        glass.setRenderScale(2.0f);
        QCOMPARE(glass.renderScale(), 1.5f);
        glass.setRenderScale(1.25f);
        QImage background(200, 140, QImage::Format_RGB32);
        background.fill(QColor(160, 80, 30));
        glass.setBackgroundImage(background);
        glass.setGlassOpacity(0.5);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTRY_VERIFY(glass.isValid());
        QColor pixel = centerPixel(glass);
        QVERIFY2(qAbs(pixel.alpha() - 128) <= 3, qPrintable(QString::number(pixel.alpha())));
        glass.setMouseThroughEnabled(true);
        glass.setMouseThroughEnabled(false);
        QTest::qWait(50);
        QVERIFY(qAbs(centerPixel(glass).alpha() - 128) <= 3);
        glass.setGlassOpacity(1.0);
        // 重新指定原生父窗口可能销毁 GL 上下文。
        QWidget parent;
        parent.resize(300, 220);
        parent.show();
        glass.setParent(&parent);
        glass.move(20, 20);
        glass.show();
        QTest::qWait(100);
        QVERIFY(glass.isValid());
        QVERIFY(centerPixel(glass).red() > 130);
        glass.setParent(nullptr); // 栈上子对象必须比临时父窗口存活更久。
    }

    void gpuRoundedEdgeHasAnalyticAntialiasing() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.setRenderScale(1.5f);
        QImage background(400, 280, QImage::Format_RGB32);
        background.fill(QColor(180, 90, 35));
        glass.setBackgroundImage(background);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTRY_VERIFY_WITH_TIMEOUT(glass.frameRevision() > 0, 1000);
        const QImage frame = glass.grabFramebuffer().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!frame.isNull());
        int partialAlpha = 0;
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const int alpha = qAlpha(frame.pixel(x, y));
                partialAlpha += alpha > 0 && alpha < 255;
            }
        }
        QVERIFY2(partialAlpha > 0, "rounded GPU silhouette contains no antialiased coverage pixels");
    }

    void gaussianRadiusSoftensBackdrop() {
        TestGlass glass;
        glass.setFixedSize(384, 256);
        glass.setDesktopCaptureEnabled(false);
        glass.setGlassOpacity(1);
        QImage source(384, 256, QImage::Format_RGB32);
        source.fill(Qt::black);
        QPainter sourcePainter(&source);
        sourcePainter.fillRect(QRect(192, 0, 192, 256), Qt::white);
        sourcePainter.end();
        glass.setBackgroundImage(source);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        for (float quality : {.5f, 1.f, 1.5f}) {
            glass.setRenderScale(quality);
            int widths[3] = {};
            int index = 0;
            for (int strength : {0, 50, 100}) {
                glass.setBlurRadius(0.5f + strength / 100.0f * 9.5f);
                glass.setBlurIterations(1 + qRound(strength / 100.0f * 2.0f));
                glass.setRefractionPower(0); // 单独测量模糊，排除镜头折射干扰。
                QTest::qWait(60);
                const QImage frame = glass.grabFramebuffer();
                QVERIFY(frame.save(QStringLiteral("artifacts/material-blur-%1-%2.png")
                                       .arg(quality).arg(strength)));
                const int y = frame.height() / 2;
                for (int x = frame.width() / 4; x < frame.width() * 3 / 4; ++x) {
                    const int red = qRed(frame.pixel(x, y));
                    widths[index] += red > 30 && red < 220;
                }
                ++index;
            }
            qInfo() << "Material blur quality / transition widths" << quality
                    << widths[0] << widths[1] << widths[2];
            QVERIFY2(widths[1] > widths[0] + 8, "Default material has no measurable blur");
            QVERIFY2(widths[2] > widths[1] + 8, "Blur strength does not broaden the transition");
        }
    }

    void gpuHighQualityBlurHasNoSamplingLattice() {
        TestGlass glass;
        glass.setFixedSize(384, 256);
        glass.setDesktopCaptureEnabled(false);
        glass.setBlurRadius(8);
        glass.setBlurIterations(1);
        QImage source(384, 256, QImage::Format_RGB32);
        source.fill(QColor(20, 30, 50));
        QPainter painter(&source);
        painter.fillRect(QRect(180, 116, 24, 24), Qt::white);
        painter.end();
        glass.setBackgroundImage(source);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        for (const float quality : {.5f, .75f, 1.f, 1.25f, 1.5f}) {
            glass.setRenderScale(quality);
            glass.setBackgroundImage(source);
            QTest::qWait(60);
            const QImage frame = glass.grabFramebuffer();
            QVERIFY(frame.save(QStringLiteral("artifacts/gpu-blur-%1.png").arg(quality)));
            if (quality < 1.25f)
                continue;
            const int cy = frame.height() / 2;
            const int cx = frame.width() / 2;
            int largestRise = 0;
            for (int offset = 2; offset < qRound(75 * glass.devicePixelRatioF()); ++offset) {
                const int before = qRed(frame.pixel(cx + offset - 1, cy));
                const int after = qRed(frame.pixel(cx + offset, cy));
                largestRise = qMax(largestRise, after - before);
            }
            qInfo() << "Blur quality" << quality << "largest secondary peak rise" << largestRise;
            QVERIFY2(largestRise <= 1, "Highlight has repeated sampling peaks/grid lines");
        }
    }

    void supersampledWallpaperUsesSmoothInterpolation() {
        TestGlass glass;
        QScreen *screen = QGuiApplication::primaryScreen();
        glass.m_wallpaperScreenName = screen->name();
        glass.m_wallpaperCanvas = QImage(screen->size(), QImage::Format_RGB32);
        for (int y = 0; y < glass.m_wallpaperCanvas.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(glass.m_wallpaperCanvas.scanLine(y));
            for (int x = 0; x < glass.m_wallpaperCanvas.width(); ++x)
                row[x] = x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
        }
        glass.m_wallpaperRefreshClock.start();
        const QImage crop = glass.wallpaperBackdrop(
            QRect(screen->geometry().topLeft(), QSize(16, 16)), 2.25);
        int intermediate = 0;
        for (int y = 0; y < crop.height(); ++y)
            for (int x = 0; x < crop.width(); ++x) {
                const int red = qRed(crop.pixel(x, y));
                intermediate += red > 0 && red < 255;
            }
        QVERIFY2(intermediate > crop.width() * crop.height() / 2,
                 "Wallpaper enlargement produced nearest-neighbour pixel blocks");
    }

    void actualWeatherHighestQuality() {
        AppSettings().setValue("appearance/scale", .7);
        AppSettings().setValue("performance/renderScale", 1.5);
        DesktopWidget card(nullptr, DesktopWidget::CardKind::Weather, false,
                           QStringLiteral("weather-quality"), 1);
        card.setDesktopLayerEnabled(false);
        card.setDesktopCaptureEnabled(false);
        card.setAnimationEnabled(false);
        card.m_weatherLocation = QStringLiteral("长沙");
        card.m_weatherTemperature = QStringLiteral("28.4");
        card.m_weatherDescription = QStringLiteral("多云");
        card.m_weatherHigh = QStringLiteral("32");
        card.m_weatherLow = QStringLiteral("23");
        card.m_weatherCode = 1;
        card.m_weatherNight = true;
        for (int i = 0; i < 6; ++i)
            card.m_weatherHours.append({QString::number(11 + i * 3) + QStringLiteral("时"),
                QString::number(31 - i), 1});
        QImage backdrop(card.size() * card.devicePixelRatioF(), QImage::Format_RGB32);
        backdrop.fill(QColor(24, 37, 67));
        QPainter source(&backdrop);
        source.fillRect(QRect(90, backdrop.height() - 45, 24, 24), QColor(255, 226, 153));
        source.fillRect(QRect(backdrop.width() / 2, backdrop.height() - 80, 18, 60), Qt::white);
        source.end();
        card.setBackgroundImage(backdrop);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        int edgePixels[2] = {};
        for (int index = 0; index < 2; ++index) {
            const int level = index ? 3 : 0;
            DesktopWidget::setGlobalFontSmoothing(level);
            card.update();
            QTest::qWait(70);
            const QImage frame = card.grabFramebuffer();
            QVERIFY(frame.save(QStringLiteral("artifacts/actual-weather-aa-%1.png")
                               .arg(level)));
            // 按横向天气卡片的归一化温度区域测量数字边缘覆盖，排除高亮字形内部。
            for (int y = qRound(frame.height() * .24); y < qRound(frame.height() * .45); ++y)
                for (int x = qRound(frame.width() * .035); x < qRound(frame.width() * .37); ++x) {
                    const int red = qRed(frame.pixel(x, y));
                    edgePixels[index] += red > 100 && red < 220;
                }
        }
        qInfo() << "Actual weather digit edge coverage"
                << edgePixels[0] << edgePixels[1];
        QVERIFY2(edgePixels[1] > edgePixels[0] + 100,
                 "Highest AA did not smooth the actual 28.4 temperature");
        qInfo() << "Weather device scale" << card.devicePixelRatioF()
                << "quality" << card.renderScale();
        const QString referencePath = qEnvironmentVariable("WIDGET_GLASS_REFERENCE_FRAME");
        if (!referencePath.isEmpty()) {
            QImage comparison(referencePath);
            QVERIFY(!comparison.isNull());
            const QRect cardBounds(184, 208, 688, 328);
            card.m_widgetScale = 1.0 / card.devicePixelRatioF();
            card.setGlassRadius(LiquidGlassStyle::cardCornerRadius() * card.m_widgetScale);
            card.setFixedSize(QSize(qRound(cardBounds.width() / card.devicePixelRatioF()),
                qRound(cardBounds.height() / card.devicePixelRatioF())));
            card.m_weatherLocation = QStringLiteral("天心区");
            card.m_weatherTemperature = QStringLiteral("21");
            card.m_weatherDescription = QStringLiteral("晴朗无云");
            card.m_weatherHigh = QStringLiteral("30");
            card.m_weatherLow = QStringLiteral("19");
            card.m_weatherCode = 0;
            card.m_weatherHours.clear();
            for (int hour = 0; hour < 6; ++hour)
                card.m_weatherHours.append({QString::number(2 + hour) + QStringLiteral("时"),
                    QString::number(hour == 0 || hour == 5 ? 21 : 20), 0, hour < 5});
            card.setBackgroundImage(comparison.copy(cardBounds));
            DesktopWidget::setGlobalFontSmoothing(4);
            const QImage frame = card.grabFramebuffer();
            QPainter preview(&comparison);
            preview.drawImage(cardBounds, frame);
            preview.end();
            QVERIFY(comparison.save(QStringLiteral("artifacts/optical-glass-weather-reference.png")));
            PipelineProbe material;
            material.resize(card.size());
            material.addGlassObject(QPointF(), material.size());
            material.setGlassObjectCornerRadius(0, float(card.m_widgetScale * LiquidGlassStyle::cardCornerRadius()));
            material.setRenderScale(1.5f);
            material.setNoiseAmount(0);
            material.setBackgroundImage(QImage(referencePath).copy(cardBounds));
            material.show();
            QVERIFY(QTest::qWaitForWindowExposed(&material));
            QVERIFY(material.grabFramebuffer().save(QStringLiteral("artifacts/reference-material-only.png")));
            const QString galleryPath = qEnvironmentVariable("WIDGET_GLASS_GALLERY_FRAME");
            if (!galleryPath.isEmpty()) {
                material.hide();
                card.hide();
                AppSettings().setValue("appearance/scale", .4);
                AppSettings().setValue("appearance/liveBackdrop", false);
                WidgetLibraryDialog library;
                library.setDesktopCaptureEnabled(false);
                library.setRenderScale(1.5f);
                library.setNoiseAmount(0);
                library.show();
                QVERIFY(QTest::qWaitForWindowExposed(&library));
                QTest::qWait(350);
                library.selectCategory(0);
                library.m_initialBackdropPending = false;
                ++library.m_backdropGeneration;
                const QImage backdrop(galleryPath);
                QVERIFY(!backdrop.isNull());
                library.setBackgroundImage(backdrop);
                QTest::qWait(50);
                QVERIFY(library.grab().save(QStringLiteral("artifacts/reference-gallery-window.png")));
                library.activateWindow();
                QCoreApplication::processEvents();
                QCOMPARE(library.focusWidget(), library.m_search);
                for (bool dark : {false, true}) {
                    DesktopWidget::setGlobalDarkMode(dark);
                    for (int transparency : {0, 100}) {
                        library.setLiquidGlassTransparency(transparency / 100.0f);
                        QVERIFY(library.grab().save(QStringLiteral("artifacts/liquid-glass-gallery-%1-%2.png")
                            .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(transparency)));
                    }
                }
                library.hide();
            }
        }
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void highestTextAntialiasingWorksInOpenGL() {
        TextQualityGlass glass;
        glass.setFixedSize(480, 160);
        glass.setDesktopCaptureEnabled(false);
        glass.setGlassRenderingEnabled(false);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        int partial[2] = {};
        for (int index = 0; index < 2; ++index) {
            const int level = index ? 3 : 0;
            glass.quality = level;
            DesktopWidget::setGlobalFontSmoothing(level);
            glass.update();
            QTest::qWait(70);
            const QImage frame = glass.grabFramebuffer();
            QVERIFY(frame.save(QStringLiteral("artifacts/text-aa-%1.png").arg(level)));
            for (int y = 0; y < frame.height(); ++y)
                for (int x = 0; x < frame.width(); ++x) {
                    const int alpha = qAlpha(frame.pixel(x, y));
                    partial[index] += alpha > 0 && alpha < 255;
                }
        }
        qInfo() << "Native GL text partial coverage:" << partial[0] << partial[1];
        QVERIFY(partial[1] > partial[0] + 100);
        // 背景画质不能改变文字最终像素覆盖率。
        const QImage nativeText = glass.grabFramebuffer();
        glass.setRenderScale(.5f);
        QTest::qWait(60);
        QCOMPARE(glass.grabFramebuffer(), nativeText);
        DesktopWidget::setGlobalFontSmoothing(2);
    }

    void backgroundReusePreservesOrientation() {
        TestGlass glass;
        glass.setFixedSize(317, 189);
        glass.setDesktopCaptureEnabled(false);
        glass.setRenderScale(1.5f);
        QImage source(479, 287, QImage::Format_RGB32);
        for (int y = 0; y < source.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(source.scanLine(y));
            for (int x = 0; x < source.width(); ++x)
                row[x] = qRgb(x * 255 / source.width(), y * 255 / source.height(),
                              (x + y) % 256);
        }
        glass.setBackgroundImage(source);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage normal = glass.grabFramebuffer();
        QVERIFY(!glass.m_bgDirty);
        QVERIFY(!glass.m_blurCacheDirty);
        for (int i = 0; i < 100; ++i)
            glass.setBackgroundImage(source);
        QVERIFY2(!glass.m_bgDirty && !glass.m_blurCacheDirty,
                 "Identical image submissions invalidated upload/blur caches");
        const auto compareFrame = [&normal](const QImage &frame) {
            if (frame.size() != normal.size())
                return 256;
            int error = 0;
            for (int y = 0; y < frame.height(); ++y)
                for (int x = 0; x < frame.width(); ++x) {
                    const QRgb a = frame.pixel(x, y), b = normal.pixel(x, y);
                    error = qMax(error, qAbs(qRed(a) - qRed(b)));
                    error = qMax(error, qAbs(qGreen(a) - qGreen(b)));
                    error = qMax(error, qAbs(qBlue(a) - qBlue(b)));
                    error = qMax(error, qAbs(qAlpha(a) - qAlpha(b)));
                }
            return error;
        };
        glass.setBackgroundImageFlipped(source.flipped(Qt::Vertical));
        QVERIFY2(compareFrame(glass.grabFramebuffer()) <= 1,
                 "Direct GPU upload changed background orientation or coverage");
        glass.setBackgroundImage(source);
        QVERIFY2(compareFrame(glass.grabFramebuffer()) <= 1,
                 "Restoring the unflipped image changed the frame");
    }

    void renderDiagnosticsAreThreadSafeBoundedAndPreserveQtMessages() {
        QTemporaryDir logs;
        QVERIFY(logs.isValid());
        QVERIFY(RenderDiagnostics::initialize(logs.path()));
        const auto cleanup = qScopeGuard([]() { RenderDiagnostics::shutdown(); });
        QCOMPARE(RenderDiagnostics::logPath(), logs.filePath("render.log"));
        RenderDiagnostics::write("unicode", QStringLiteral("托盘渲染\nsecond line"));
        QTest::ignoreMessage(QtWarningMsg, "render diagnostic warning probe");
        qWarning("render diagnostic warning probe");
        QList<std::shared_ptr<std::thread>> writers;
        for (int thread = 0; thread < 4; ++thread)
            writers.append(std::make_shared<std::thread>([thread]() {
                for (int index = 0; index < 60; ++index)
                    RenderDiagnostics::write("concurrent", QString("writer=%1 item=%2").arg(thread).arg(index));
            }));
        for (const auto& writer : writers)
            writer->join();
        QFile current(RenderDiagnostics::logPath());
        QVERIFY(current.open(QIODevice::ReadOnly));
        const QByteArray records = current.readAll();
        current.close();
        QCOMPARE(records.count("[concurrent]"), 240);
        QVERIFY(records.contains(QStringLiteral("托盘渲染\\nsecond line").toUtf8()));
        QVERIFY(records.contains("render diagnostic warning probe"));
        for (int index = 0; index < 1000; ++index)
            RenderDiagnostics::write("throttled", "repeat", 10000);
        QVERIFY(current.open(QIODevice::ReadOnly));
        QCOMPARE(current.readAll().count("[throttled]"), 1);
        current.close();
        for (int index = 0; index < 2200; ++index)
            RenderDiagnostics::write("rotation", QString(4096, QLatin1Char('x')));
        RenderDiagnostics::shutdown();
        QVERIFY(!RenderDiagnostics::enabled());
        for (const QString& file : {QString("render.log"), QString("render.log.1"),
                                    QString("render.log.2"), QString("render.log.3")}) {
            const QFileInfo info(logs.filePath(file));
            QVERIFY(info.exists());
            QVERIFY(info.size() <= 2 * 1024 * 1024);
        }
        QVERIFY(!QFile::exists(logs.filePath("render.log.4")));
        // 日志初始化失败不能替换 QtTest 消息处理器。
        QFile blocked(logs.filePath("not-a-directory"));
        QVERIFY(blocked.open(QIODevice::WriteOnly));
        blocked.close();
        QVERIFY(!RenderDiagnostics::initialize(blocked.fileName()));
        QTest::ignoreMessage(QtWarningMsg, "message handler after failed log open");
        qWarning("message handler after failed log open");
    }

    void renderDiagnosticsRecordRendererErrorsAndHeartbeat() {
        QTemporaryDir logs;
        QVERIFY(RenderDiagnostics::initialize(logs.path()));
        const auto cleanup = qScopeGuard([]() { RenderDiagnostics::shutdown(); });
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.overlay = QColor(25, 220, 50);
        glass.setAnimationEnabled(true);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        glass.makeCurrent();
        glass.context()->functions()->glEnable(GLenum(0xffffffff));
        glass.reportGlErrors("diagnostic-probe");
        glass.doneCurrent();
        QTest::qWait(5200);
        QVERIFY(!glass.surfaceSnapshot().isNull());
        QFile current(RenderDiagnostics::logPath());
        QVERIFY(current.open(QIODevice::ReadOnly));
        const QByteArray records = current.readAll();
        current.close();
        QVERIFY(records.contains("[gl.context.create]"));
        QVERIFY(records.contains("renderer="));
        QVERIFY(records.contains("DPR="));
        QVERIFY(records.contains("[gl.fbo.create]"));
        QVERIFY(records.contains("diagnostic-probe"));
        QVERIFY(records.contains("code=0x500"));
        QVERIFY(records.contains("[render.heartbeat]"));
        QVERIFY(QFile::exists(logs.filePath("render.log")));
        QFile::remove("artifacts/render-diagnostics-sample.log");
        QVERIFY(QFile::copy(logs.filePath("render.log"), "artifacts/render-diagnostics-sample.log"));
    }

    void backgroundUploadHandlesPaddedRowsAndForeignState() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.setFixedSize(201, 141);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const int stride = 128 * 4;
        QByteArray storage(stride * 97, char(0x55));
        QImage padded(reinterpret_cast<uchar*>(storage.data()), 101, 97, stride,
                      QImage::Format_RGB32);
        for (int y = 0; y < padded.height(); ++y)
            for (int x = 0; x < padded.width(); ++x)
                padded.setPixel(x, y, qRgb(40 + x, 60 + y, (x + y) % 100));
        glass.setBackgroundImage(padded.copy());
        const QImage reference = glass.grabFramebuffer();
        glass.setBackgroundImage(padded);
        QCOMPARE(glass.grabFramebuffer(), reference);

        glass.makeCurrent();
        auto* gl = glass.context()->extraFunctions();
        gl->glActiveTexture(GL_TEXTURE1);
        gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
        gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 104);
        gl->glPixelStorei(GL_UNPACK_SKIP_PIXELS, 1);
        gl->glPixelStorei(GL_UNPACK_SKIP_ROWS, 1);
        // 直接测试纹理上传，防止 Qt 提前重置外部状态；填充内存保证错误读取也不会越界。
        glass.m_bgDirty = true;
        glass.loadBackgroundTexture();
        GLint value = 0;
        gl->glGetIntegerv(GL_UNPACK_ROW_LENGTH, &value);
        QCOMPARE(value, 104);
        gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        gl->glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        gl->glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        gl->glActiveTexture(GL_TEXTURE0);
        glass.doneCurrent();
        QCOMPARE(glass.grabFramebuffer(), reference);
    }

    void snapshotIgnoresForeignPixelPackBuffer() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.overlay = QColor(25, 220, 50);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage expected = glass.surfaceSnapshot();
        QVERIFY(!expected.isNull());
        glass.makeCurrent();
        auto* gl = glass.context()->extraFunctions();
        GLuint buffer = 0;
        gl->glGenBuffers(1, &buffer);
        gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
        gl->glBufferData(GL_PIXEL_PACK_BUFFER, 1024 * 1024, nullptr, GL_STREAM_READ);
        QOpenGLFramebufferObject foreignTarget(16, 16);
        foreignTarget.bind();
        glass.m_snapshotRevision = 0;
        const QImage actual = glass.surfaceSnapshot();
        GLint binding = 0, framebuffer = 0;
        gl->glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &binding);
        gl->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
        gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        gl->glDeleteBuffers(1, &buffer);
        while (gl->glGetError() != GL_NO_ERROR) {}
        glass.doneCurrent();
        QCOMPARE(GLuint(binding), buffer);
        QCOMPARE(GLuint(framebuffer), foreignTarget.handle());
        QCOMPARE(actual, expected);
    }

    void sceneRecoversForeignDrawState() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        QImage background(200, 140, QImage::Format_RGB32);
        background.fill(QColor(160, 80, 30));
        glass.setBackgroundImage(background);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage expected = glass.surfaceSnapshot();
        glass.makeCurrent();
        auto* gl = glass.context()->extraFunctions();
        gl->glClearColor(1, 0, 1, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        gl->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl->glEnable(GL_DEPTH_TEST);
        gl->glEnable(GL_STENCIL_TEST);
        gl->glStencilFunc(GL_NEVER, 0, 0xff);
        gl->glEnable(GL_SCISSOR_TEST);
        gl->glScissor(0, 0, 1, 1);
        gl->glActiveTexture(GL_TEXTURE1);
        gl->glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
        glass.m_blurCacheDirty = true;
        glass.paintGL();
        const QImage actual = glass.surfaceSnapshot();
        glass.doneCurrent();
        QCOMPARE(actual, expected);
    }

    void firstShowSeedsEveryGlassBackdrop() {
        const QPoint origin = QGuiApplication::primaryScreen()->availableGeometry().topLeft();
        std::vector<std::unique_ptr<TestGlass>> windows;
        for (float quality : {.6f, .8f, 1.f, 1.25f, 1.5f}) {
            auto glass = std::make_unique<TestGlass>();
            glass->setRenderScale(quality);
            glass->setLiveBackdropEnabled(true, false);
            glass->move(origin + QPoint(30 + int(windows.size()) * 205, 40));
            glass->show();
            // 不运行事件循环，模拟其他组件仍在初始化、异步捕获尚未返回的启动阶段。
            QVERIFY(!glass->m_bgImage.isNull());
            QCOMPARE(glass->m_bgImage.size(), QSize(qRound(glass->width() * glass->devicePixelRatioF() * quality),
                                                   qRound(glass->height() * glass->devicePixelRatioF() * quality)));
            windows.push_back(std::move(glass));
        }
        for (const auto& glass : windows) {
            QVERIFY(QTest::qWaitForWindowExposed(glass.get()));
            QTRY_VERIFY(glass->frameRevision() > 0);
            QVERIFY(glass->m_bgTexture != 0);
            QVERIFY(glass->m_sceneFbo && glass->m_sceneFbo->isValid());
            QVERIFY(glass->m_blurPingFbo && glass->m_blurPingFbo->isValid());
        }
    }

    void sceneRepairsMissingBlurTargetAndReusesValidTargets() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        QImage background(200, 140, QImage::Format_RGB32);
        for (int y = 0; y < background.height(); ++y)
            for (int x = 0; x < background.width(); ++x)
                background.setPixel(x, y, qRgb((x * 7 + y) % 256, (y * 3) % 256, (x + y * 5) % 256));
        glass.setBackgroundImage(background);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage expected = glass.grabFramebuffer();
        glass.makeCurrent();
        const GLuint sceneTexture = glass.m_sceneFbo->texture();
        const GLuint pingTexture = glass.m_blurPingFbo->texture();
        glass.m_blurCacheDirty = false;
        glass.createFBOs(glass.m_sceneFbo->width(), glass.m_sceneFbo->height());
        QVERIFY(!glass.m_blurCacheDirty);
        QCOMPARE(glass.m_sceneFbo->texture(), sceneTexture);
        QCOMPARE(glass.m_blurPingFbo->texture(), pingTexture);
        delete glass.m_blurPingFbo;
        glass.m_blurPingFbo = nullptr;
        glass.m_blurCacheDirty = true;
        glass.paintGL();
        QVERIFY(glass.m_blurPingFbo && glass.m_blurPingFbo->isValid());
        glass.doneCurrent();
        QCOMPARE(glass.grabFramebuffer(), expected);
    }

    void completeCaptureFramesAvoidFallbackAllocation() {
        DesktopCapture::Cache cache;
        QImage source(640, 400, QImage::Format_RGB32);
        source.fill(QColor(42, 78, 110));
        int fallbacks = 0;
        QList<double> durations;
        for (int i = 0; i < 58; ++i) {
            DesktopCapture::Frame frame;
            frame.image = source;
            frame.valid = QRegion(source.rect());
            frame.area = QRect(QPoint(100, 100), source.size());
            frame.scene = i + 1;
            frame.validated = true;
            QElapsedTimer timer;
            timer.start();
            const QImage result = cache.merge(std::move(frame), [&]() {
                ++fallbacks;
                QImage wallpaper(source.size(), QImage::Format_RGB32);
                wallpaper.fill(Qt::black);
                return wallpaper;
            });
            if (i >= 10) durations.append(timer.nsecsElapsed() / 1e6);
            QCOMPARE(result, source);
            QCOMPARE(result.cacheKey(), source.cacheKey());
        }
        std::sort(durations.begin(), durations.end());
        qInfo() << "Complete capture merge median_ms" << durations[durations.size() / 2]
                << "p95_ms" << durations[qFloor(durations.size() * .95)] << "fallbacks" << fallbacks;
        QCOMPARE(fallbacks, 0);
    }

    void duplicateNativeRegistrationDoesNotDiscardBackdrop() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        QTest::qWait(50);
        const quint64 generation = glass.m_captureGeneration;
        QEvent change(QEvent::WinIdChange);
        QApplication::sendEvent(&glass, &change);
        QTest::qWait(50);
        QCOMPARE(glass.m_captureGeneration, generation);
    }

    void captureFrameNotificationsArriveWithoutPollingAndRespectReceiverLifetime() {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows Graphics Capture");
#endif
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        ColorWindow background;
        background.setGeometry(QRect(area.center() - QPoint(320, 230), QSize(640, 460)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        TestGlass target;
        target.setDesktopCaptureEnabled(false);
        target.move(background.pos() + QPoint(180, 120));
        target.show();
        target.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        QTest::qWait(100);
        auto receiver = std::make_unique<QObject>();
        QObject idleReceiver;
        int notifications = 0, unrelated = 0, completions = 0;
        DesktopCapture::setFrameListener(receiver.get(), [&] { ++notifications; });
        DesktopCapture::setFrameListener(&idleReceiver, [&] { ++unrelated; });
        DesktopCapture::request(target.geometry(), target.devicePixelRatioF(), target.winId(),
            receiver.get(), [&](DesktopCapture::Frame) { ++completions; });
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(notifications > 0, 2000);
        QTest::qWait(70);
        const int initial = notifications;
        background.color = QColor(22, 170, 61);
        background.repaint();
        // No second capture request or polling timer is active for this receiver.
        QTRY_VERIFY_WITH_TIMEOUT(notifications > initial, 1000);
        QCOMPARE(unrelated, 0);
        DesktopCapture::setFrameListener(receiver.get(), {});
        const int removed = notifications;
        background.color = QColor(45, 75, 191);
        background.repaint();
        QTest::qWait(120);
        QCOMPARE(notifications, removed);
        DesktopCapture::setFrameListener(receiver.get(), [&] { ++notifications; });
        DesktopCapture::request(target.geometry(), target.devicePixelRatioF(), target.winId(),
            receiver.get(), [&](DesktopCapture::Frame) { ++completions; });
        QTRY_COMPARE_WITH_TIMEOUT(completions, 2, 2000);
        receiver.reset();
        const int destroyed = notifications;
        background.color = QColor(217, 37, 98);
        background.repaint();
        QTest::qWait(120);
        QCOMPARE(notifications, destroyed);
        QCOMPARE(unrelated, 0);
        DesktopCapture::setFrameListener(&idleReceiver, {});
    }

    void queuedBackdropRequestsCoalesceWithoutLosingCompletions() {
        ColorWindow background;
        background.setGeometry(QRect(QGuiApplication::primaryScreen()->availableGeometry().topLeft()
                                     + QPoint(30, 30), QSize(800, 600)));
        background.show();
        QVERIFY(QTest::qWaitForWindowExposed(&background));
        QTest::qWait(150);
        QObject receiver;
        int completed = 0, skipped = 0;
        bool lastValid = false;
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 100; ++i) {
            DesktopCapture::request(background.geometry(), background.devicePixelRatioF(), 0, &receiver,
                [&, i](DesktopCapture::Frame frame) {
                    ++completed;
                    if (frame.image.isNull()) ++skipped;
                    if (i == 99) lastValid = !frame.image.isNull();
                }, 0, true);
        }
        QTRY_COMPARE_WITH_TIMEOUT(completed, 100, 5000);
        QVERIFY(lastValid);
        QVERIFY(skipped > 0);
        qInfo() << "Coalesced capture requests" << skipped << "/100; completion_ms" << timer.elapsed();
    }

    void partialCaptureStillPreservesFallbackAndCoverage() {
        DesktopCapture::Cache cache;
        QImage source(80, 40, QImage::Format_RGB32);
        source.fill(Qt::red);
        QImage wallpaper(source.size(), source.format());
        wallpaper.fill(Qt::blue);
        int fallbacks = 0;
        const auto frame = [&](quint64 scene, const QRegion& valid) {
            DesktopCapture::Frame result;
            result.image = source;
            result.valid = valid;
            result.area = source.rect();
            result.scene = scene;
            result.validated = true;
            return result;
        };
        const auto fallback = [&]() { ++fallbacks; return wallpaper; };
        const QImage first = cache.merge(frame(1, QRegion(QRect(0, 0, 40, 40))), fallback);
        QCOMPARE(first.pixelColor(20, 20), QColor(Qt::red));
        QCOMPARE(first.pixelColor(60, 20), QColor(Qt::blue));
        const QImage protectedFrame = cache.merge(frame(1, QRegion(source.rect())), fallback);
        QCOMPARE(protectedFrame, first);
        QTest::qWait(130);
        QCOMPARE(cache.merge(frame(1, QRegion(source.rect())), fallback), source);
        QCOMPARE(fallbacks, 1);
        // 下层场景改变后，缺失像素必须重新由壁纸补齐，不能沿用旧的外部窗口。
        const QImage changed = cache.merge(frame(2, QRegion(QRect(40, 0, 40, 40))), fallback);
        QCOMPARE(changed.pixelColor(20, 20), QColor(Qt::blue));
        QCOMPARE(changed.pixelColor(60, 20), QColor(Qt::red));
        QCOMPARE(fallbacks, 2);
    }

    void popupRecompositionPreservesMultipleGlassWindows() {
        TestGlass left, right;
        const QPoint origin = QGuiApplication::primaryScreen()->availableGeometry().center();
        QList<QImage> expected;
        int index = 0;
        for (auto* glass : {&left, &right}) {
            glass->setDesktopCaptureEnabled(false);
            glass->move(origin + QPoint(index * 215 - 210, -70));
            glass->setRenderScale(index ? 1.25f : .6f);
            glass->overlay = index ? QColor(25, 220, 50) : QColor(220, 50, 25);
            QImage background(200, 140, QImage::Format_RGB32);
            background.fill(QColor(40, 60, 90));
            glass->setBackgroundImage(background);
            glass->show();
            QVERIFY(QTest::qWaitForWindowExposed(glass));
            expected.append(glass->grabFramebuffer());
            ++index;
        }
        QMenu popup;
        popup.addAction(QStringLiteral("Tray list composition regression"));
        popup.addAction(QStringLiteral("Second tray item"));
        for (int cycle = 0; cycle < 30; ++cycle) {
            popup.popup(origin + QPoint(cycle % 2 ? 20 : -120, -50));
            QTest::qWait(20);
            for (int i = 0; i < 2; ++i) {
                TestGlass* glass = i ? &right : &left;
                glass->setRenderingSuspended(true);
                // 故意污染废弃 FBO，验证菜单改变 DWM 层级时暂停卡片仍完整重绘。
                glass->makeCurrent();
                auto* gl = glass->context()->functions();
                gl->glClearColor(1, 0, 1, 1);
                gl->glClear(GL_COLOR_BUFFER_BIT);
                glass->doneCurrent();
                QCOMPARE(glass->grabFramebuffer(), expected.at(i));
                glass->setRenderingSuspended(false);
            }
            popup.hide();
            QTest::qWait(20);
        }
        QVERIFY(left.grabFramebuffer().save(QStringLiteral("artifacts/tray-popup-left.png")));
        QVERIFY(right.grabFramebuffer().save(QStringLiteral("artifacts/tray-popup-right.png")));
    }

    void suspendedSceneStillPaintsExposedFramebuffer() {
        TestGlass glass;
        glass.setDesktopCaptureEnabled(false);
        glass.overlay = QColor(25, 220, 50);
        QImage background(200, 140, QImage::Format_RGB32);
        background.fill(QColor(160, 80, 30));
        glass.setBackgroundImage(background);
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        const QImage expected = glass.grabFramebuffer();
        glass.setRenderingSuspended(true);
        // 模拟显示或重组前 FBO 内容失效，不依赖特定驱动的残留数据。
        glass.makeCurrent();
        auto* gl = glass.context()->functions();
        gl->glClearColor(1, 0, 1, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        glass.doneCurrent();
        QCOMPARE(glass.grabFramebuffer(), expected);
        QVERIFY(!glass.m_timer->isActive());
    }

    void coveredWidgetDoesNotCapture() {
        LiquidGlassWidget glass;
        glass.setLiveBackdropEnabled(true, false);
        glass.setAnimationEnabled(true);
        glass.move(QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(150, 100));
        glass.show();
        QVERIFY(QTest::qWaitForWindowExposed(&glass));
        ColorWindow cover;
        cover.setGeometry(glass.geometry().adjusted(-40, -40, 40, 40));
        cover.show();
        cover.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&cover));
        // 等待遮挡发生前排队的捕获完成，再记录暂停渲染基线。
        QTest::qWait(500);
        QVERIFY(!glass.m_frameListenerActive);
        const quint64 revision = glass.frameRevision();
        for (int i = 0; i < 5; ++i) {
            cover.color = QColor(20 + i * 20, 80, 180);
            cover.update();
            QTest::qWait(60);
        }
        QCOMPARE(glass.frameRevision(), revision);
        cover.hide();
        // Other applications can still cover the desktop layer. Promote only
        // this fixture so the recovery check has a genuinely visible target.
        glass.setDesktopLayerEnabled(false);
        NativeWindows::placeDragging(glass.winId());
        glass.captureDesktopBackdrop();
        QTRY_VERIFY(glass.m_frameListenerActive);
        QTRY_VERIFY(glass.frameRevision() > revision);
        glass.showMinimized();
        QTest::qWait(100);
        QVERIFY(!glass.m_frameListenerActive);
        QVERIFY(!glass.m_backdropTimer->isActive());
        QVERIFY(!glass.m_captureMonitorTimer->isActive());
        QVERIFY(!glass.m_timer->isActive());
        const quint64 minimizedRequests = glass.m_captureRequestsSubmitted;
        const quint64 minimizedRevision = glass.frameRevision();
        QTest::qWait(120);
        QCOMPARE(glass.frameRevision(), minimizedRevision);
        QCOMPARE(glass.m_captureRequestsSubmitted, minimizedRequests);
        glass.setLiveBackdropEnabled(false, false);
        glass.setLiveBackdropEnabled(true, false);
        QVERIFY(!glass.m_backdropTimer->isActive());
        glass.showNormal();
        QTRY_VERIFY(glass.m_frameListenerActive);
        glass.setDesktopCaptureEnabled(false);
        QVERIFY(!glass.m_frameListenerActive);
        QVERIFY(!glass.m_backdropTimer->isActive());
        glass.setDesktopCaptureEnabled(true);
        QTRY_VERIFY(glass.m_frameListenerActive);
        glass.hide();
        QVERIFY(!glass.m_frameListenerActive);
        QVERIFY(!glass.m_backdropTimer->isActive());
    }

    void cancellingCitySearchHandlesSynchronousFinished() {
        DesktopWidget weather(nullptr, DesktopWidget::CardKind::Weather, false);
        delete weather.m_weatherNetwork;
        auto* network = new PendingNetwork(&weather);
        weather.m_weatherNetwork = network;
        bool issued = false;
        QTimer::singleShot(0, &weather, [&]() {
            auto* dialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!dialog)
                return;
            if (auto* edit = dialog->findChild<QLineEdit*>()) {
                edit->setText(QStringLiteral("海淀"));
                QMetaObject::invokeMethod(edit, "returnPressed", Qt::DirectConnection);
                issued = bool(network->pending);
            }
            dialog->reject();
        });
        weather.searchWeatherCity();
        QVERIFY(issued);
        QTRY_VERIFY(network->pending.isNull());
    }

    void sharedSettingsCanSearchWeatherFromBatteryCard() {
        DesktopWidget battery(nullptr, DesktopWidget::CardKind::Battery, false);
        bool openedSearch = false;
        QTimer::singleShot(0, &battery, [&]() {
            auto* settingsDialog = qobject_cast<QDialog*>(activeTestDialog());
            if (!settingsDialog)
                return;
            QPushButton* searchButton = nullptr;
            for (QPushButton* button : settingsDialog->findChildren<QPushButton*>()) {
                if (button->text() == QStringLiteral("搜索区县…")) {
                    searchButton = button;
                    break;
                }
            }
            if (!searchButton) {
                settingsDialog->reject();
                return;
            }
            QTimer::singleShot(0, &battery, [&, settingsDialog]() {
                auto* searchDialog = qobject_cast<QDialog*>(activeTestDialog());
                openedSearch = searchDialog && searchDialog != settingsDialog
                    && searchDialog->windowTitle() == QStringLiteral("搜索城市或区县");
                if (searchDialog && searchDialog != settingsDialog)
                    searchDialog->reject();
                settingsDialog->reject();
            });
            searchButton->click();
        });
        battery.showSettingsDialog();
        QVERIFY(openedSearch);
    }

    void malformedNetworkRepliesAndDictionaryButton() {
        DesktopWidget dictionary(nullptr, DesktopWidget::CardKind::Dictionary, false);
        auto* empty = new FakeReply("[]", &dictionary);
        empty->setProperty("dictionarySerial", dictionary.m_dictionaryReplySerial);
        empty->setProperty("dictionaryWord", dictionary.m_dictionaryWord);
        dictionary.handleDictionaryReply(empty);
        QVERIFY(!dictionary.m_dictionaryDefinition.isEmpty());
        QVERIFY(dictionary.toolTip().contains(dictionary.m_dictionaryDefinition));
        QVERIFY(!dictionary.m_dictionaryDefinition.contains(QStringLiteral("读取在线")));
        const int serial = dictionary.m_dictionaryReplySerial;
        const auto buttonRegion = WidgetGeometry::dictionaryLayout(
            QRectF(0, 0, dictionary.width() / dictionary.m_widgetScale,
                   dictionary.height() / dictionary.m_widgetScale), dictionary.m_cardVariant).refresh;
        const QPoint button = (buttonRegion.center() * dictionary.m_widgetScale).toPoint();
        mouse(dictionary, QEvent::MouseButtonPress, button, dictionary.pos() + button, Qt::LeftButton, Qt::LeftButton);
        mouse(dictionary, QEvent::MouseButtonRelease, button, dictionary.pos() + button, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dictionary.m_dictionaryReplySerial, serial + 1);
        DesktopWidget weather(nullptr, DesktopWidget::CardKind::Weather, false);
        weather.m_weatherTemperature = "24";
        auto* invalid = new FakeReply("{\"current_condition\":[{}]}", &weather);
        invalid->setProperty("weatherSerial", weather.m_weatherReplySerial);
        weather.handleWeatherReply(invalid);
        QCOMPARE(weather.m_weatherTemperature, QString("24"));
        QVERIFY(weather.m_weatherDescription.contains(QStringLiteral("更新失败")));
    }
};

QTEST_MAIN_WRAPPER(WidgetRegression,
    qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    QTEST_MAIN_SETUP()
    if (QFileInfo(app.applicationFilePath()).fileName() == "macdows-launch-fixture.exe" &&
        !qEnvironmentVariableIsEmpty("MACDOWS_LAUNCH_FIXTURE_DIR"))
        return runDesktopLaunchFixture(app, qEnvironmentVariable("MACDOWS_LAUNCH_FIXTURE_DIR"));
    if (app.arguments().value(1) == "--desktop-theme-probe") {
        QFile output(app.arguments().value(2));
        if (!output.open(QIODevice::WriteOnly)) return 2;
        if (output.write(QJsonDocument(ShellAppearance::values()).toJson()) < 0) return 3;
        return 0;
    }
    if (app.arguments().value(1) == "--desktop-composition-probe")
        return runDesktopCompositionProbe(app.arguments());
    if (app.arguments().value(1) == "--desktop-native-fixture")
        return runDesktopNativeFixture(app, app.arguments().value(2));
)
#include "widget_regression.moc"
