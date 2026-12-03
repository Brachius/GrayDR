#include "highlighter.h"

#include <algorithm>
#include <iterator>

#include "text/highlight/highlightalign.h"
#include "text/highlight/highlightsettings.h"
#include "mainwindow.h"
#include "textutils.h"
#include "timerbar.h"
#include "globaldefines.h"

Highlighter::Highlighter(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    reloadSettings();
    connect(this, SIGNAL(setTimer(int)), mainWindow->getTimerBar(), SLOT(setTimer(int)));    
}

void Highlighter::reloadSettings() {
    highlightSettings = HighlightSettings::getInstance();
    auto highlights = highlightSettings->getTextHighlights();
    highlightList.clear();
    std::transform(highlights.begin(), highlights.end(), std::back_inserter(highlightList), &Highlighter::createEntryFromHighlight);
}

Highlighter::Entry Highlighter::createEntryFromHighlight(const HighlightSettingsEntry &highlight) {
    auto htmlValue = highlight.value;
    TextUtils::plainToHtml(htmlValue);
    QRegExp re;
    // 0 - entire row; 1 - partial words; 2 - starting with; 3 - match groups; 4
    // - case insensitive
    const QString htmlGuard = "(?=[^>]*(<|$))";
    // Whole-word mode: a boundary only on an end that is a word character.
    // "\b" after punctuation demands a letter next, so a rule such as
    // "Current activity:" could never match before a space (user
    // 2026-09-08: no frontend behaves that way). Same rule the literal
    // fallback below already used.
    const bool startsWithWord = !htmlValue.isEmpty()
            && (htmlValue.at(0).isLetterOrNumber() || htmlValue.at(0) == '_');
    const bool endsWithWord = !htmlValue.isEmpty()
            && (htmlValue.at(htmlValue.length() - 1).isLetterOrNumber()
                || htmlValue.at(htmlValue.length() - 1) == '_');
    // A rule is a plain phrase unless "Regular expression" (option 3) is
    // on. Every rule used to be compiled as a regex, so "[DRPrime]" painted
    // every D, R, P, r, i, m and e in the window (user 2026-09-15).
    const bool regex = highlight.options.at(3);
    const QString pattern = regex ? htmlValue : QRegExp::escape(htmlValue);
    if (highlight.options.at(1)) {
        // do not match inside tags
        re.setPattern(pattern % htmlGuard);
    } else {
        // do not match inside tags
        re.setPattern((startsWithWord ? "\\b" : "") % pattern
                      % (endsWithWord ? "\\b" : "") % htmlGuard);
    }

    // A regular-expression rule such as "*" can be invalid or produce a
    // zero-length expression.  The old match loop
    // then kept inserting spans without advancing and froze the client.  If a
    // rule is invalid or can match an empty string, safely treat it literally.
    const int probeIndex = re.indexIn(QStringLiteral("highlight-probe"));
    if(!re.isValid() || (probeIndex != -1 && re.matchedLength() == 0)) {
        const QString literal = QRegExp::escape(htmlValue);
        if(highlight.options.at(1)) {
            re.setPattern(literal % htmlGuard);
        } else {
            re.setPattern((startsWithWord ? "\\b" : "") % literal
                          % (endsWithWord ? "\\b" : "") % htmlGuard);
        }
    }
    re.setCaseSensitivity(highlight.options.at(4) ? Qt::CaseInsensitive : Qt::CaseSensitive);

    QString endTag = "</span>";
    QString startTag;
    if (highlight.bgColor.isValid()) {
        startTag = "<span style=\"color:" % highlight.color.name() % ";background:"
                % highlight.bgColor.name() % ";\">";
    } else {
        startTag = "<span style=\"color:" % highlight.color.name() % ";\">";
    }
    Entry entry {highlight, htmlValue, startTag, endTag, re};
    return entry;
}

QString Highlighter::highlight(QString text) {
    if(!text.isEmpty()) {
        for(size_t i = 0; i < highlightList.size(); ++i) {
            // copy regexp since it is mutable
            auto rx = highlightList[i].re;
            
            int index = rx.indexIn(text);
            if(index != -1) {
                int count = rx.captureCount();
                if(count == 0 || !highlightList[i].entry.options.at(3)) {
                    int pos = index;
                    while ((pos = rx.indexIn(text, pos)) != -1) {
                        const int matchLength = rx.cap(0).length();
                        if(matchLength <= 0) {
                            // Never allow a malformed rule to stall this loop.
                            ++pos;
                            continue;
                        }
                        pos += this->highlightText(highlightList[i], text, pos, matchLength);
                        if(highlightList[i].entry.options.at(0)) break;
                    }
                } else {
                    int inserted = 0;
                    for(int j = 1; j < count + 1; j++) {
                        const int matchLength = rx.cap(j).length();
                        if(rx.pos(j) < 0 || matchLength <= 0) continue;
                        inserted += this->highlightText(highlightList[i], text,
                                                        rx.pos(j) + inserted, matchLength);
                    }
                }
                this->highlightTimer(highlightList[i].entry);
            }
        }
    }
    return text;
}

int Highlighter::highlightText(const Entry& entry, QString &text, int indexStart, int matchLength) {
    int startTagLength = entry.startTag.length();
    int indexEnd = indexStart + matchLength;
    //entire row
    if(entry.entry.options.at(0) && !entry.entry.options.at(3)) {
        indexEnd = text.length();
        // starting with
        if(!entry.entry.options.at(2)) {
            indexStart = 0;
        }
    }
    // Never open the span inside an element and close it outside (or the
    // reverse): see highlightalign.h for the live failure this caused.
    HighlightAlign::alignToElements(text, indexStart, indexEnd);
    text.insert(indexStart, entry.startTag);
    text.insert(indexEnd + startTagLength, entry.endTag);
    return startTagLength + entry.endTag.length();
}

void Highlighter::highlightTimer(const HighlightSettingsEntry& entry) {
    if(entry.timer) {
        if (entry.timerAction == "Ignore") {
            if(!mainWindow->getTimerBar()->isActive()){
                emit setTimer(entry.timerValue);
            }
        } else {
            emit setTimer(entry.timerValue);
        }
    }
}

Qt::CaseSensitivity Highlighter::matchCase(bool value) {
    Qt::CaseSensitivity matchCase = Qt::CaseSensitive;
    if(value){
        matchCase = Qt::CaseInsensitive;
    }
    return matchCase;
}

Highlighter::~Highlighter() {
}
