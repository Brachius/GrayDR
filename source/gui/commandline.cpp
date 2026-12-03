#include "commandline.h"

#include <QScrollBar>
#include <QPainter>
#include <QPixmap>

#include "mainwindow.h"
#include "roundtimedisplay.h"
#include "keyboardfilter.h"
#include "copysource.h"
#include "wordcompleter.h"
#include "genieutils.h"
#include "generalsettings.h"
#include "windowfacade.h"
#include "session.h"
#include "ornateframecache.h"

namespace {
const int MAX_HISTORY_SIZE = 50;

void drawOrnateFrame(QPainter* painter, const QRect& rect, int destinationSlice) {
    const QPixmap frame(QStringLiteral(":/window/images/graydr_ornate_frame.png"));
    if(frame.isNull() || rect.width() < 4 || rect.height() < 4) {
        return;
    }

    const int sourceSlice = qMin(138, qMin(frame.width(), frame.height()) / 3);
    const int slice = qMin(destinationSlice, qMin(rect.width(), rect.height()) / 2);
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
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.bottom() - slice + 1,
                              slice, slice), frame,
                        QRect(frame.width() - sourceSlice, frame.height() - sourceSlice,
                              sourceSlice, sourceSlice));

    if(middleWidth > 0) {
        painter->drawPixmap(QRect(rect.left() + slice, rect.top(), middleWidth, slice), frame,
                            QRect(sourceSlice, 0, sourceMiddleWidth, sourceSlice));
        painter->drawPixmap(QRect(rect.left() + slice, rect.bottom() - slice + 1,
                                  middleWidth, slice), frame,
                            QRect(sourceSlice, frame.height() - sourceSlice,
                                  sourceMiddleWidth, sourceSlice));
    }
    if(middleHeight > 0) {
        painter->drawPixmap(QRect(rect.left(), rect.top() + slice, slice, middleHeight), frame,
                            QRect(0, sourceSlice, sourceSlice, sourceMiddleHeight));
        painter->drawPixmap(QRect(rect.right() - slice + 1, rect.top() + slice,
                                  slice, middleHeight), frame,
                            QRect(frame.width() - sourceSlice, sourceSlice,
                                  sourceSlice, sourceMiddleHeight));
    }
}
}

CommandLine::CommandLine(QWidget *parent) : QLineEdit(parent) {
    mainWindow = (MainWindow*)parent;
    roundtimeDisplay = new RoundTimeDisplay(parent);
    windowFacade = mainWindow->getWindowFacade();
    wordCompleter = new WordCompleter(this);
    keyboardFilter = new KeyboardFilter(this);
    settings = GeneralSettings::getInstance();

    genieUtils = new GenieUtils(mainWindow);

    historyCounter = -1;

    this->setFrame(false);
    this->setFixedHeight(34);
    this->setTextMargins(6, 7, 6, 7);

    QWidget* roundTimeMeter = roundtimeDisplay->roundTimeWidget();
    QWidget* castTimeMeter = roundtimeDisplay->castTimeWidget();
    roundTimeMeter->setParent(this);
    castTimeMeter->setParent(this);
    roundTimeMeter->setGeometry(6, 3, qMax(0, width() - 12),
                                roundTimeMeter->height());
    castTimeMeter->setGeometry(6, height() - castTimeMeter->height() - 3,
                               qMax(0, width() - 12),
                               castTimeMeter->height());
    roundTimeMeter->show();
    castTimeMeter->show();

    connect(this, SIGNAL(returnPressed()), this, SLOT(sendCommand()));
    connect(this, SIGNAL(textEdited(const QString&)), this, SLOT(resetCompleter(const QString&)));
    connect(mainWindow, SIGNAL(profileChanged()), this, SLOT(reloadSettings()));
    connect(mainWindow, SIGNAL(profileChanged()), keyboardFilter, SLOT(reloadSettings()));

    this->setAutoFillBackground(true);
    this->loadSettings();

    this->installEventFilter(keyboardFilter);
    connect(this, &QLineEdit::selectionChanged, this, [this]() {
        if (hasSelectedText())
            CopySource::note(this, [this]() { copy(); });
        else
            CopySource::forget(this);
    });
}

void CommandLine::reloadSettings() {
    settings = GeneralSettings::getInstance();
    this->loadSettings();
}

void CommandLine::loadSettings() {
    QFont font = settings->cmdFont();
    font.setStyleStrategy(QFont::PreferAntialias);
    this->setFont(font);
    this->setMinimumWidth(fontMetrics().averageCharWidth() * 50);

    QPalette p = this->palette();

    fontColor = settings->cmdFontColor();
    p.setColor(QPalette::Text, fontColor);

    backgroundColor = settings->cmdBackground();
    p.setColor(QPalette::Base, backgroundColor);

    this->setPalette(p);
    this->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: %1; color: %2; border: 0; padding: 0; }"
    ).arg(backgroundColor.name(QColor::HexRgb),
          fontColor.name(QColor::HexRgb)));
    this->setProperty("graydrCommandBackground", QBrush(backgroundColor));
}

void CommandLine::setCmdFont(QFont font) {
    font.setStyleStrategy(QFont::PreferAntialias);
    this->setFont(font);
    this->setMinimumWidth(fontMetrics().averageCharWidth() * 50);
}

void CommandLine::setCmdFontColor(QColor color) {
    fontColor = color;
    QPalette p = this->palette();
    p.setColor(QPalette::Text, color);
    this->setPalette(p);
    this->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: %1; color: %2; border: 0; padding: 0; }"
    ).arg(backgroundColor.name(QColor::HexRgb),
          fontColor.name(QColor::HexRgb)));
}

void CommandLine::setCmdBgColor(QColor color) {
    this->backgroundColor = color;
    QPalette p = this->palette();
    p.setColor(QPalette::Base, color);
    this->setPalette(p);
    this->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: %1; color: %2; border: 0; padding: 0; }"
    ).arg(backgroundColor.name(QColor::HexRgb),
          fontColor.name(QColor::HexRgb)));
    this->setProperty("graydrCommandBackground", QBrush(color));
    this->update();
}

RoundTimeDisplay* CommandLine::getRoundtimeDisplay() {
    return roundtimeDisplay;
}

void CommandLine::historyBack() {
    if(history.size() > 0) {
        historyCounter++;
        if(historyCounter >= history.size()) {
            historyCounter = history.size() - 1;
        }
        this->setText(history.at(historyCounter));
    }
}

void CommandLine::historyForward() {
    if(history.size() > 0) {
        historyCounter--;
        if(historyCounter < 0) {
            historyCounter = -1;
            this->clear();
        } else {
            this->setText(history.at(historyCounter));
        }
    }
}

void CommandLine::resizeEvent(QResizeEvent *event) {
    QWidget* roundTimeMeter = roundtimeDisplay->roundTimeWidget();
    QWidget* castTimeMeter = roundtimeDisplay->castTimeWidget();
    roundTimeMeter->setGeometry(6, 3, qMax(0, width() - 12),
                                roundTimeMeter->height());
    castTimeMeter->setGeometry(6, height() - castTimeMeter->height() - 3,
                               qMax(0, width() - 12),
                               castTimeMeter->height());
    roundtimeDisplay->repaint();
    QLineEdit::resizeEvent(event);
}

void CommandLine::paintEvent(QPaintEvent* event) {
    QLineEdit::paintEvent(event);

    QPainter painter(this);
    const QColor outerBorder = QColor("#02070a");
    const QColor innerBorder = hasFocus() ? QColor("#4f99bd") : QColor("#25546d");
    const QColor topHighlight = hasFocus() ? QColor("#76caf0") : QColor("#4b91b2");
    const QColor leftHighlight = hasFocus() ? QColor("#4389aa") : QColor("#2c6079");

    painter.setPen(outerBorder);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));

    painter.setPen(innerBorder);
    painter.drawRect(rect().adjusted(1, 1, -2, -2));

    painter.setPen(topHighlight);
    painter.drawLine(1, 1, width() - 2, 1);
    painter.setPen(leftHighlight);
    painter.drawLine(1, 2, 1, height() - 2);

    drawCachedOrnateChrome(&painter, rect().adjusted(0, 0, -1, -1),
                           QStringLiteral("cmdline"),
                           [](QPainter* p, const QRect& r) {
        drawOrnateFrame(p, r, 9);
    });
}

void CommandLine::focus() {
    this->setFocus();
}

void CommandLine::clearRt() {
    QPalette pal = this->palette();
    pal.setBrush(QPalette::Base, backgroundColor);
    this->setPalette(pal);
    this->setProperty("graydrCommandBackground", QBrush(backgroundColor));
    this->update();
}

void CommandLine::insertRt(QPixmap segmentDisplay, QPixmap numericDisplay) {
    QPalette pal = this->palette();

    QPixmap collage(this->width(), this->height());
    collage.fill(backgroundColor);

    QPainter painter(&collage);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

    painter.drawPixmap(QRectF(0, 0, segmentDisplay.width(), segmentDisplay.height()), segmentDisplay,
                       QRectF(0, 0, segmentDisplay.width(), segmentDisplay.height()));

    painter.drawPixmap(QRectF(this->width() - 40, 0, numericDisplay.width(), numericDisplay.height()), numericDisplay,
                       QRectF(0, 0, numericDisplay.width(), numericDisplay.height()));

    pal.setBrush(QPalette::Base, QBrush(collage));
    this->setPalette(pal);
    this->setProperty("graydrCommandBackground", QBrush(collage));
    this->update();
}

void CommandLine::addHistory() {
    QString text = this->text();
    if(text.startsWith("{") && text.endsWith("}")) return;

    if(history.isEmpty()) {
        history.prepend(text);
    } else {
        if(history.first() != text){
            if(history.size() >= MAX_HISTORY_SIZE) {
                history.remove(history.size() - 1);
            }
            history.prepend(text);
        }
    }
    historyCounter = -1;
}

void CommandLine::clearCommand() {
    this->clear();
}

void CommandLine::doCopy() {
    // The window highlighted most recently wins, exactly as right-click
    // Copy would; the fixed order below is only the fallback.
    if (CopySource::copyCurrent())
        return;
    if(this->hasSelectedText()) {
        this->copy();
    } else {
        QTextCursor mainCursor = windowFacade->getGameWindow()->textCursor();
        if(mainCursor.hasSelection()) {
            windowFacade->getGameWindow()->copy();
        } else {
            windowFacade->copyDock();
        }
    }
}

void CommandLine::windowControl(int key) {
    QPlainTextEdit* gameWindow = mainWindow->getWindowFacade()->getGameWindow();
    QScrollBar* scrollBar = gameWindow->verticalScrollBar();
    switch(key) {
        case Qt::Key_End:
            scrollBar->setValue(scrollBar->maximum());
        break;
        case Qt::Key_Home:
            scrollBar->setValue(0);
        break;
        case Qt::Key_PageUp:
            scrollBar->setValue(scrollBar->value() - scrollBar->pageStep());
        break;
        case Qt::Key_PageDown:
            scrollBar->setValue(scrollBar->value() + scrollBar->pageStep());
        break;
    }
}

void CommandLine::writeCommand(QString text, QString style) {
    if(this->filterCommand(text)) return;    
    this->write(text, style);
}

void CommandLine::write(QString text, QString style) {
    mainWindow->getSession()->submitCommand(text, style == QStringLiteral("script"));
    QTextCursor cursor(windowFacade->getGameWindow()->textCursor());
    cursor.movePosition(QTextCursor::End);
    cursor.movePosition(QTextCursor::PreviousCharacter);
    cursor.select(QTextCursor::WordUnderCursor);

    QString html = "<span class=\"" + style + "\">" + text + "</span>";

    if(cursor.selectedText() == ">") {
        cursor.movePosition(QTextCursor::PreviousRow);
        cursor.movePosition(QTextCursor::EndOfLine);
        cursor.insertHtml(html);
    } else {
        windowFacade->getGameWindow()->appendHtml(html);
    }
    // The direct paint above never reaches the writer thread, so the
    // session log never saw typed commands (Brachius "boost exp",
    // 2026-09-22). Hand the logger the line the window shows.
    windowFacade->publishTypedEcho(text);
}

void CommandLine::completeCommand() {
    if(!this->text().isEmpty()) {
        this->setText(wordCompleter->complete(this->text()));
    }
}

void CommandLine::resetCompleter(const QString&) {
   wordCompleter->match = true;
}

void CommandLine::moveCursor(int pos) {
    this->setCursorPosition(pos);
}

void CommandLine::sendCommand() {
    if (this->text().isEmpty()){
        this->writeCommand("");
    } else {
        /* add command to history */
        this->addHistory();
        /* write command to tcp socket and game window */
        this->writeCommand(this->text());
        this->clear();
    }
}

bool CommandLine::filterCommand(QString text) {
    if(text.startsWith("#")) {
        if(text.startsWith("#profile")) {
            mainWindow->updateProfileSettings(text.mid(8).trimmed(), "L");
        } else if(text.startsWith("#highlight")) {
            genieUtils->importHighlights(text);
        } else if(text.startsWith("#saveLayout")) {
            mainWindow->saveLayout();
        } else if(text.startsWith("#restoreLayout")) {
            mainWindow->restoreLayout(text.mid(14).trimmed());
        }
        this->clear();
        return true;
    } else if(text.startsWith("{") && text.endsWith("}")) {
        if(text.startsWith("{RepeatLast}")) {
            if(history.size() > 0) {
               this->write(history.first());
            }
        } else if(text.startsWith("{RepeatSecondToLast}")) {
            if(history.size() > 1) {
               this->write(history.begin()[1]);
            }
        } else if(text.startsWith("{ReturnOrRepeatLast}")) {
            if(this->text().isEmpty() && history.size() > 0) {
                this->write(history.first());
            } else {
                this->addHistory();
                this->write(this->text());
                return true;
            }
        } else if(text.startsWith("{ToggleDistractionFreeMode}")) {
            mainWindow->toggleDistractionFreeMode();
        }
        this->clear();
        return true;
    }
    return false;
}

CommandLine::~CommandLine() {
    delete roundtimeDisplay;
    delete keyboardFilter;
}
