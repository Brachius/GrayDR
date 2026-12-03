#include "gridwriterthread.h"
#include "mainwindow.h"
#include "text/alter/alter.h"
#include "text/highlight/highlighter.h"
#include <QRegularExpression>

namespace {
QString styleLinks(QString text) {
    static const QRegularExpression openAnchor(
                QStringLiteral("<a\\b[^>]*>"),
                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeAnchor(
                QStringLiteral("</a\\s*>"),
                QRegularExpression::CaseInsensitiveOption);
    text.replace(openAnchor, QStringLiteral("<span class=\"link\">"));
    text.replace(closeAnchor, QStringLiteral("</span>"));
    return text;
}
}

GridWriterThread::GridWriterThread(QObject *parent, const QString &windowName) {
    mainWindow = (MainWindow*)parent;
    highlighter = new Highlighter(parent);
    alter = new Alter();
    connect(this, &GridWriterThread::finished, alter, &QObject::deleteLater);
    this->windowName = windowName;
}

void GridWriterThread::updateSettings() {
    highlighter->reloadSettings();
    alter->reloadSettings();
}

void GridWriterThread::addItem(QString name, QString text) {
    Parent::addData({name, text});
}

QString GridWriterThread::process(QString text, QString win) {
    const bool expGain = text.startsWith(QChar(0xE000));
    if(expGain) {
        text.remove(0, 1);
    }

    QString processed = styleLinks(
                highlighter->highlight(
                    alter->addLink(alter->substitute(text, win), win)));
    if(expGain) {
        processed.prepend(QChar(0xE000));
    }
    return processed;
}

void GridWriterThread::onProcess(const GridEntry& gridEntry) {
    if(alter->ignore(gridEntry.text, windowName)) return;

    if(gridEntry.text.isEmpty()) {
        highlightedItems.remove(gridEntry.name);
    } else {
        highlightedItems.insert(gridEntry.name, this->process(gridEntry.text, windowName));
    }
    emit writeGrid(highlightedItems);
}
