#include "roundtimedisplay.h"

#include "mainwindow.h"
#include "gamedatacontainer.h"
#include "globaldefines.h"
#include "generalsettings.h"
#include "commandline.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPixmap>
#include <QWidget>

namespace {
int adjustedTimerDuration(int milliseconds) {
    // StormFront timer endpoints have whole-second precision. Account for
    // the fraction of the current second that has already elapsed without
    // discarding an entire visible countdown step.
    const int elapsedThisSecond =
            int(QDateTime::currentMSecsSinceEpoch() % 1000);
    return qMax(0, milliseconds - elapsedThisSecond);
}

int nextTimerStep(int remainingMilliseconds) {
    const int partialSecond = remainingMilliseconds % 1000;
    return partialSecond == 0 ? 1000 : partialSecond;
}

void drawEtchedFrame(QPainter* painter, const QRect& rect) {
    const QPixmap frame(QStringLiteral(":/window/images/graydr_ornate_frame.png"));
    if(frame.isNull() || rect.width() < 8 || rect.height() < 8) {
        return;
    }

    const int sourceSlice = qMin(138, qMin(frame.width(), frame.height()) / 3);
    const int slice = qMin(10, qMin(rect.width(), rect.height()) / 2);
    const int sourceMiddleWidth = frame.width() - (sourceSlice * 2);
    const int sourceMiddleHeight = frame.height() - (sourceSlice * 2);
    const int middleWidth = rect.width() - (slice * 2);
    const int middleHeight = rect.height() - (slice * 2);

    painter->drawPixmap(QRect(rect.left(), rect.top(), slice, slice), frame,
                        QRect(0, 0, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.top(), slice, slice), frame,
                        QRect(frame.width() - sourceSlice, 0, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.left(), rect.bottom() - slice + 1, slice, slice), frame,
                        QRect(0, frame.height() - sourceSlice, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.right() - slice + 1,
                              rect.bottom() - slice + 1, slice, slice), frame,
                        QRect(frame.width() - sourceSlice,
                              frame.height() - sourceSlice, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.left() + slice, rect.top(), middleWidth, slice), frame,
                        QRect(sourceSlice, 0, sourceMiddleWidth, sourceSlice));
    painter->drawPixmap(QRect(rect.left() + slice, rect.bottom() - slice + 1,
                              middleWidth, slice), frame,
                        QRect(sourceSlice, frame.height() - sourceSlice,
                              sourceMiddleWidth, sourceSlice));
    painter->drawPixmap(QRect(rect.left(), rect.top() + slice, slice, middleHeight), frame,
                        QRect(0, sourceSlice, sourceSlice, sourceMiddleHeight));
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.top() + slice,
                              slice, middleHeight), frame,
                        QRect(frame.width() - sourceSlice, sourceSlice,
                              sourceSlice, sourceMiddleHeight));
}
}

class OrnateTimerMeter : public QWidget {
public:
    OrnateTimerMeter(const QColor& color, QWidget* parent = 0)
        : QWidget(parent), color(color), remainingMs(0) {
        setFixedHeight(7);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    void setTiming(int remaining) {
        remainingMs = qMax(0, remaining);
        update();
    }

    void setMeterColor(const QColor& value) {
        color = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event)

        QPainter painter(this);
        const int seconds = qMax(0, qCeil(remainingMs / 1000.0));
        if(seconds == 0) return;

        int gap = 2;
        int segmentWidth = 10;
        const int preferredWidth = seconds * segmentWidth +
                                   (seconds - 1) * gap;
        if(preferredWidth > width()) {
            gap = width() >= seconds * 3 ? 1 : 0;
            segmentWidth = qMax(1,
                (width() - ((seconds - 1) * gap)) / seconds);
        }

        QColor muted = color.toHsl();
        muted.setHsl(muted.hslHue(),
                     qRound(muted.hslSaturation() * 0.42),
                     qMin(92, qRound(muted.lightness() * 0.52)));

        for(int i = 0; i < seconds; ++i) {
            const QRect segment(i * (segmentWidth + gap), 0,
                                segmentWidth, height());
            QLinearGradient fill(segment.topLeft(), segment.bottomLeft());
            fill.setColorAt(0.0, muted.lighter(128));
            fill.setColorAt(0.42, muted);
            fill.setColorAt(1.0, muted.darker(155));
            painter.setPen(QColor(34, 75, 94));
            painter.setBrush(fill);
            painter.drawRect(segment.adjusted(0, 0, -1, -1));
        }
    }

private:
    QColor color;
    int remainingMs;
};

const int RoundTimeDisplay::RT_INTERVAL_MS;

RoundTimeDisplay::RoundTimeDisplay(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    // Per-window session data (see roomwindow.cpp) — not the singleton.
    data = mainWindow->getGameDataContainer();
    settings = GeneralSettings::getInstance();

    timer = new QTimer;
    timer->setObjectName(QStringLiteral("roundtime-step"));
    timer->setSingleShot(true);
    timer->setTimerType(Qt::PreciseTimer);

    roundTimeMeter = 0;
    castTimeMeter = 0;

    this->loadSettings();

    roundTime = 0;
    castTime = 0;
    roundTimeDeadline = 0;
    castTimeDeadline = 0;

    roundTimeMeter = new OrnateTimerMeter(rtColor);
    castTimeMeter = new OrnateTimerMeter(ctColor);

    connect(timer, SIGNAL(timeout()), this, SLOT(intervalEvent()));
    connect(mainWindow, SIGNAL(profileChanged()), this, SLOT(reloadSettings()));
    connect(this, SIGNAL(callPaint(int, int)), this, SLOT(paint(int, int)));    
}

void RoundTimeDisplay::loadSettings() {
    rtColor = settings->cmdRtColor();
    ctColor = settings->cmdCtColor();
    if(roundTimeMeter) {
        roundTimeMeter->setMeterColor(rtColor);
    }
    if(castTimeMeter) {
        castTimeMeter->setMeterColor(ctColor);
    }
}

void RoundTimeDisplay::reloadSettings() {
    settings = GeneralSettings::getInstance();
    this->loadSettings();
}

void RoundTimeDisplay::initTimer() {
    int nextInterval = RT_INTERVAL_MS;
    bool hasActiveTimer = false;

    if(roundTime > 0) {
        nextInterval = qMin(nextInterval, nextTimerStep(roundTime));
        hasActiveTimer = true;
    }
    if(castTime > 0) {
        nextInterval = qMin(nextInterval, nextTimerStep(castTime));
        hasActiveTimer = true;
    }

    if(!hasActiveTimer) {
        timer->stop();
        return;
    }

    if(timer->isActive() && timer->remainingTime() > 0) {
        nextInterval = qMin(nextInterval, timer->remainingTime());
    }
    timer->start(qMax(1, nextInterval));
}

void RoundTimeDisplay::setTimer(int ms) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    roundTime = qMax(0, ms);
    roundTimeDeadline = roundTime > 0 ? now + roundTime : 0;
    data->setRt(toSeconds(roundTime));

    this->initTimer();
    emit callPaint(roundTime, this->castTime);
}

void RoundTimeDisplay::setCastTimer(int ms) {
    castTime = adjustedTimerDuration(ms);
    castTimeDeadline = QDateTime::currentMSecsSinceEpoch() + castTime;
    data->setCt(toSeconds(castTime));

    this->initTimer();
    emit callPaint(this->roundTime, castTime);
}

void RoundTimeDisplay::intervalEvent() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    roundTime = roundTimeDeadline > now ? int(roundTimeDeadline - now) : 0;
    castTime = castTimeDeadline > now ? int(castTimeDeadline - now) : 0;

    data->setRt(toSeconds(roundTime));
    data->setCt(toSeconds(castTime));

    emit callPaint(roundTime, castTime);
    this->initTimer();
}

void RoundTimeDisplay::repaint() {
    emit callPaint(roundTime, castTime);
}

void RoundTimeDisplay::paint(int rt, int ct) {
    CommandLine* cmd = mainWindow->getCommandLine();
    cmd->clearRt();
    roundTimeMeter->setTiming(rt);
    castTimeMeter->setTiming(ct);
}

QWidget* RoundTimeDisplay::roundTimeWidget() const {
    return roundTimeMeter;
}

QWidget* RoundTimeDisplay::castTimeWidget() const {
    return castTimeMeter;
}

int RoundTimeDisplay::toSeconds(int ms) {
    return ceil((double)ms / 1000);
}

void RoundTimeDisplay::setRtColor(QColor color) {
    this->rtColor = color;
    roundTimeMeter->setMeterColor(color);
}

void RoundTimeDisplay::setCtColor(QColor color) {
    this->ctColor = color;
    castTimeMeter->setMeterColor(color);
}

RoundTimeDisplay::~RoundTimeDisplay() {
    delete timer;
}
