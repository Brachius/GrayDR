#ifndef HIGHLIGHTER_H
#define HIGHLIGHTER_H

#include <QObject>
#include <QRegExp>
#include <vector>

#include "text/highlight/highlightsettingsentry.h"

class HighlightSettings;
class MainWindow;

class Highlighter : public QObject {
    Q_OBJECT
public:
    struct Entry {
        HighlightSettingsEntry entry;
        QString htmlValue;
        QString startTag;
        QString endTag;
        QRegExp re;
    };
public:
    explicit Highlighter(QObject *parent = 0);
    ~Highlighter();

    QString highlight(QString);
    void reloadSettings();

private:
    HighlightSettings* highlightSettings;
    MainWindow* mainWindow;  

    QRegExp rx;

    int highlightText(const Entry&, QString&, int, int);
    void highlightTimer(const HighlightSettingsEntry&);

    static Entry createEntryFromHighlight(const HighlightSettingsEntry& highlight);
    
    Qt::CaseSensitivity matchCase(bool);

    std::vector<Entry> highlightList;

signals:
    void setTimer(int);
    void updateSettings();
    
public slots:

};

#endif // HIGHLIGHTER_H
