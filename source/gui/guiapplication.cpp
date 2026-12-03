#include "guiapplication.h"
#include "graydrstyle.h"
#include "mainthreadprofiler.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QHash>
#include <QPixmapCache>
#include <QSettings>
#include <QStyleFactory>
#include <QThread>

#include <algorithm>
#include <utility>
#include <vector>
#include <QWidget>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#endif

#ifdef Q_OS_WIN
namespace {
void enableDarkTitleBar(QWidget* window) {
    const BOOL enabled = TRUE;
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    const DWORD immersiveDarkMode = 20;
    const DWORD immersiveDarkModeBefore20H1 = 19;

    if(FAILED(DwmSetWindowAttribute(handle, immersiveDarkMode,
                                    &enabled, sizeof(enabled)))) {
        DwmSetWindowAttribute(handle, immersiveDarkModeBefore20H1,
                              &enabled, sizeof(enabled));
    }
}
}
#endif

GuiApplication::GuiApplication(int &argc, char **argv) : QApplication(argc, argv) {
    // Room for the cached ornate chrome pixmaps of six simultaneous
    // sessions plus the shared 4MB source image (see ornateframecache.h);
    // the 10MB default limit would thrash under multi-session use.
    QPixmapCache::setCacheLimit(32 * 1024);
    QApplication::setStyle(new GrayDrStyle(QStyleFactory::create("Fusion")));
    QApplication::setStyleSheet(QStringLiteral(
        "QMainWindow {"
        "  background: #030608;"
        "}"
        "QMenuBar {"
        "  background-color: #080d10;"
        "  background-image: url(:/window/images/graydr_dark_texture.png);"
        "  background-repeat: repeat-xy;"
        "  color: #e5f2f8;"
        "  border: 1px solid #071116;"
        "  border-top-color: #3f7892;"
        "  border-left-color: #214b60;"
        "  border-bottom: 2px solid #061c28;"
        "  font-family: 'Segoe UI';"
        "  font-size: 9pt;"
        "  font-weight: 700;"
        "}"
        "QMenuBar::item {"
        "  background: transparent;"
        "  padding: 4px 10px;"
        "}"
        "QMenuBar::item:selected, QMenuBar::item:pressed {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,"
        "                              stop: 0 #315d73, stop: 1 #102b3a);"
        "  color: #ffffff;"
        "}"
        "QMenu {"
        "  background-color: #0b1014;"
        "  background-image: url(:/window/images/graydr_dark_texture.png);"
        "  background-repeat: repeat-xy;"
        "  color: #dedede;"
        "  border: 2px solid #193c50;"
        "  font-family: 'Segoe UI';"
        "  font-size: 9pt;"
        "  font-weight: 400;"
        "}"
        "QMenu::item {"
        "  padding: 5px 24px 5px 9px;"
        "}"
        "QMenu::item:selected {"
        "  background: #274f67;"
        "}"
        "QMenu::item:disabled {"
        "  color: #777a80;"
        "}"
        "QMenu::separator {"
        "  height: 1px;"
        "  background: #3a454c;"
        "  margin: 4px 7px;"
        "}"
        "QDockWidget {"
        "  titlebar-normal-icon: url(:/images/minus.png);"
        "  titlebar-close-icon: url(:/images/close.png);"
        "  border: 8px solid transparent;"
        "  border-image: url(:/window/images/graydr_ornate_frame.png) 138 138 138 138 stretch stretch;"
        "}"
        "QDockWidget::close-button, QDockWidget::float-button {"
        "  background: #09141b;"
        "  border: 1px solid #4d87a6;"
        "  border-radius: 6px;"
        "  padding: 1px;"
        "  width: 12px;"
        "  height: 12px;"
        "}"
        "QDockWidget::close-button:hover, QDockWidget::float-button:hover {"
        "  background: #2b607d;"
        "  border-color: #80c8ee;"
        "}"
        "QScrollBar:vertical {"
        "  background: #070d11;"
        "  width: 12px;"
        "  margin: 0;"
        "}"
        "QScrollBar::handle:vertical {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #18384a, stop: 0.5 #4f88a7, stop: 1 #102b3a);"
        "  min-height: 28px;"
        "  border-radius: 5px;"
        "  margin: 2px;"
        "}"
        "QScrollBar::handle:vertical:hover {"
        "  background: #65b7e5;"
        "}"
        "QScrollBar:horizontal {"
        "  background: #070d11;"
        "  height: 12px;"
        "  margin: 0;"
        "}"
        "QScrollBar::handle:horizontal {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,"
        "                              stop: 0 #18384a, stop: 0.5 #4f88a7, stop: 1 #102b3a);"
        "  min-width: 28px;"
        "  border-radius: 5px;"
        "  margin: 2px;"
        "}"
        "QScrollBar::handle:horizontal:hover {"
        "  background: #65b7e5;"
        "}"
        "QScrollBar::add-line, QScrollBar::sub-line {"
        "  width: 0;"
        "  height: 0;"
        "  border: 0;"
        "}"
        "QScrollBar::add-page, QScrollBar::sub-page {"
        "  background: transparent;"
        "}"
        "QSplitter::handle:horizontal, QMainWindow::separator:horizontal {"
        "  width: 10px;"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #020609, stop: 0.22 #0a1c27,"
        "                              stop: 0.44 #1b4a63, stop: 0.49 #4685a5,"
        "                              stop: 0.51 #5597b8, stop: 0.56 #1b4a63,"
        "                              stop: 0.78 #091923, stop: 1 #020609);"
        "  border-left: 1px solid #2c6684;"
        "  border-right: 1px solid #020609;"
        "}"
        "QSplitter::handle:vertical, QMainWindow::separator:vertical {"
        "  height: 10px;"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,"
        "                              stop: 0 #020609, stop: 0.22 #0a1c27,"
        "                              stop: 0.44 #1b4a63, stop: 0.49 #4685a5,"
        "                              stop: 0.51 #5597b8, stop: 0.56 #1b4a63,"
        "                              stop: 0.78 #091923, stop: 1 #020609);"
        "  border-top: 1px solid #5597b8;"
        "  border-bottom: 1px solid #020609;"
        "}"
        "QSplitter::handle:horizontal:hover, QMainWindow::separator:horizontal:hover {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #071119, stop: 0.25 #173f56,"
        "                              stop: 0.5 #5597b8, stop: 0.75 #15394e, stop: 1 #050d12);"
        "}"
        "QSplitter::handle:vertical:hover, QMainWindow::separator:vertical:hover {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,"
        "                              stop: 0 #03090d, stop: 0.22 #102b3b,"
        "                              stop: 0.44 #245b77, stop: 0.49 #5597b8,"
        "                              stop: 0.51 #65a8c8, stop: 0.56 #245b77,"
        "                              stop: 0.78 #0d2431, stop: 1 #03090d);"
        "}"
        "QWidget#graydrMainFrame {"
        "  background: #050a0d;"
        "  border: 10px solid transparent;"
        "  border-image: url(:/window/images/graydr_ornate_frame.png) 138 138 138 138 stretch stretch;"
        "}"
        "QPlainTextEdit, QTextEdit, QTableWidget {"
        "  border: 1px solid #07131a;"
        "  border-top-color: #285f79;"
        "  border-left-color: #183f54;"
        "  border-right-color: #050c11;"
        "  border-bottom-color: #06141c;"
        "}"
        "QPlainTextEdit:focus, QTextEdit:focus, QTableWidget:focus {"
        "  border-top-color: #67bce5;"
        "  border-left-color: #438bad;"
        "  border-right-color: #12374b;"
        "  border-bottom-color: #0b2736;"
        "}"
        "QAbstractScrollArea::corner {"
        "  background: #070d11;"
        "}"
    ));
}

namespace {

// Main-thread diagnostic profiler (user directive 2026-08-26: "make
// something that will diagnose it"). Times every top-level event the GUI
// thread dispatches, attributes the cost to the receiving component, and
// writes a rolling report plus instant callouts for single stalls. The
// per-event overhead is two QueryPerformanceCounter reads and one hash
// update — negligible against the work being measured.
struct ProfileBucket {
    qint64 totalNs = 0;
    qint64 maxNs = 0;
    int count = 0;
};

class MainThreadProfile {
public:
    MainThreadProfile() {
        const QString directory =
            QStringLiteral("D:/GrayDR logs/debug/gui-perf");
        QDir().mkpath(directory);
        file_.setFileName(directory + QStringLiteral("/perf-")
            + QDateTime::currentDateTime()
                  .toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"))
            + QStringLiteral(".log"));
        file_.open(QIODevice::WriteOnly | QIODevice::Append
                   | QIODevice::Text);
        window_.start();
    }

    void record(const char* className, const QString& objectName,
                int eventType, qint64 ns) {
        QByteArray key = QByteArray(className);
        if (!objectName.isEmpty())
            key += '(' + objectName.toUtf8() + ')';
        key += '/' + QByteArray::number(eventType);
        ProfileBucket& bucket = buckets_[key];
        bucket.totalNs += ns;
        bucket.count += 1;
        if (ns > bucket.maxNs) bucket.maxNs = ns;
        if (ns >= qint64(25) * 1000 * 1000) {
            write(QStringLiteral("[%1] SLOW %2ms receiver=%3 object=%4 "
                                 "event=%5\n")
                .arg(QDateTime::currentDateTime()
                         .toString(QStringLiteral("HH:mm:ss.zzz")))
                .arg(ns / 1000000)
                .arg(QString::fromLatin1(className), objectName)
                .arg(eventType));
        }
        if (window_.elapsed() >= 5000) dump();
    }

private:
    void dump() {
        const qint64 windowMs = window_.elapsed();
        typedef std::pair<QByteArray, ProfileBucket> Row;
        std::vector<Row> rows;
        rows.reserve(buckets_.size());
        for (QHash<QByteArray, ProfileBucket>::const_iterator it =
                 buckets_.constBegin(); it != buckets_.constEnd(); ++it) {
            rows.push_back(Row(it.key(), it.value()));
        }
        std::sort(rows.begin(), rows.end(),
                  [](const Row& left, const Row& right) {
            return left.second.totalNs > right.second.totalNs;
        });
        qint64 busyNs = 0;
        for (const auto& row : rows) busyNs += row.second.totalNs;
        QString report = QStringLiteral("[%1] window=%2ms busy=%3%\n")
            .arg(QDateTime::currentDateTime()
                     .toString(QStringLiteral("HH:mm:ss")))
            .arg(windowMs)
            .arg(windowMs > 0
                 ? QString::number((busyNs / 10000) / double(windowMs), 'f', 1)
                 : QStringLiteral("0"));
        const size_t limit = std::min<size_t>(rows.size(), 12);
        for (size_t index = 0; index < limit; ++index) {
            const ProfileBucket& bucket = rows[index].second;
            report += QStringLiteral("  %1 total=%2ms n=%3 max=%4ms\n")
                .arg(QString::fromLatin1(rows[index].first))
                .arg(bucket.totalNs / 1000000)
                .arg(bucket.count)
                .arg(bucket.maxNs / 1000000);
        }
        write(report);
        buckets_.clear();
        window_.restart();
    }

    void write(const QString& text) {
        if (!file_.isOpen()) return;
        file_.write(text.toUtf8());
        file_.flush();
    }

    QHash<QByteArray, ProfileBucket> buckets_;
    QElapsedTimer window_;
    QFile file_;
};

MainThreadProfile& mainThreadProfile() {
    static MainThreadProfile profile;
    return profile;
}

int mainThreadNotifyDepth = 0;

QString profilerSettingsPath() {
    return QStringLiteral("D:/GrayDR logs/debug/gui-perf/profiler.ini");
}

// -1 unknown, 0 off, 1 on. Only ever touched on the GUI thread (menu
// toggles and notify() both run there).
int mainThreadProfilerState = -1;

} // namespace

bool mainThreadProfilerEnabled() {
    if (mainThreadProfilerState < 0) {
        QSettings stored(profilerSettingsPath(), QSettings::IniFormat);
        // Defaults ON while the 2026-08-26 lag regression is under
        // diagnosis; untick Options -> Main-Thread Profiler Log to stop
        // recording, and the choice sticks across launches and packages.
        // Developer machine only: with no "D:/GrayDR logs" folder (a
        // player's PC) it defaults OFF and never creates that folder.
        const bool developerMachine =
            QDir(QStringLiteral("D:/GrayDR logs")).exists();
        mainThreadProfilerState =
            stored.value(QStringLiteral("enabled"), developerMachine).toBool()
                ? 1 : 0;
    }
    return mainThreadProfilerState == 1;
}

void setMainThreadProfilerEnabled(bool enabled) {
    mainThreadProfilerState = enabled ? 1 : 0;
    QSettings stored(profilerSettingsPath(), QSettings::IniFormat);
    stored.setValue(QStringLiteral("enabled"), enabled);
}

bool GuiApplication::notify(QObject* receiver, QEvent* event) {
    const bool onGuiThread = QThread::currentThread() == this->thread();
    const bool timed = onGuiThread && mainThreadNotifyDepth == 0
        && mainThreadProfilerEnabled();
    const char* className = nullptr;
    QString objectName;
    int eventType = 0;
    QElapsedTimer stopwatch;
    if (timed) {
        // Captured BEFORE dispatch: the receiver may be deleted while
        // handling the event. The metaobject lives in static storage, so
        // its class-name pointer stays valid.
        className = receiver->metaObject()->className();
        objectName = receiver->objectName();
        eventType = int(event->type());
        stopwatch.start();
    }
    if (onGuiThread) ++mainThreadNotifyDepth;
    try {
        const bool handled = QApplication::notify(receiver, event);
        if (onGuiThread) --mainThreadNotifyDepth;
        if (timed)
            mainThreadProfile().record(className, objectName, eventType,
                                       stopwatch.nsecsElapsed());
#ifdef Q_OS_WIN
        if(event->type() == QEvent::Show) {
            QWidget* widget = qobject_cast<QWidget*>(receiver);
            if(widget && widget->isWindow()) {
                enableDarkTitleBar(widget);
            }
        }
#endif
        return handled;
    } catch (std::exception &e) {
        QString errorMsg = QString("Error %1 sending event %2 to object %3 (%4)")
                .arg(e.what(), typeid(*event).name(), qPrintable(receiver->objectName()), typeid(*receiver).name());

        qFatal(errorMsg.toLocal8Bit().data());
    } catch (...) {
        QString errorMsg = QString("Error <unknown> sending event %1 to object %2 (%3)")
                .arg(typeid(*event).name(), qPrintable(receiver->objectName()), typeid(*receiver).name());

        qFatal(errorMsg.toLocal8Bit().data());
    }
    return false;
}
