#ifndef ACCOUNT_BOARD_BOARDSETTINGS_H
#define ACCOUNT_BOARD_BOARDSETTINGS_H

#include "logsnapshot.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace accountboard {

// A kept notice (2026-09-29): the notice plus a number to delete it by and
// whether its character's window has shown it yet.
struct NoticeEntry {
    qint64 id = 0;
    Notice notice;
    bool read = false;
};

// Newest kept per character; older ones are dropped and counted.
const int kMaxNoticesPerCharacter = 500;

// The board's own little settings file (ini). Lives beside the profile so
// it outlives packages. Holds the hidden-character list, the auto-update
// choice, and every character's kept notices.
class BoardSettings {
public:
    explicit BoardSettings(const QString& iniPath);

    QString path() const { return path_; }
    QStringList hiddenCharacters() const { return hidden_; }
    bool isHidden(const QString& character) const;
    void setHidden(const QString& character, bool hidden);

    bool autoUpdate() const { return autoUpdate_; }
    int autoUpdateSeconds() const { return autoUpdateSeconds_; }
    void setAutoUpdate(bool enabled, int seconds);

    // Notices. addNotices keeps each new one once (a board restart reads
    // the same log lines again) and returns how many were new.
    int addNotices(const QString& character, const QList<Notice>& notices);
    QList<NoticeEntry> notices(const QString& character) const;
    int unreadCount(const QString& character) const;
    int droppedCount(const QString& character) const;
    void markRead(const QString& character);
    void removeNotice(const QString& character, qint64 id);
    void clearNotices(const QString& character);
    void clearAllNotices();

private:
    struct CharacterNotices {
        QList<NoticeEntry> entries;
        int dropped = 0;
    };
    void load();
    void save() const;
    static QString noticesKey(const QString& character);

    QString path_;
    QStringList hidden_;
    bool autoUpdate_ = false;
    int autoUpdateSeconds_ = 30;
    QHash<QString, CharacterNotices> notices_;  // key: character, case folded
    qint64 nextNoticeId_ = 1;
};

}  // namespace accountboard

#endif
