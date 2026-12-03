#include "boardsettings.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

namespace accountboard {

BoardSettings::BoardSettings(const QString& iniPath) : path_(iniPath) {
    load();
}

bool BoardSettings::isHidden(const QString& character) const {
    return hidden_.contains(character, Qt::CaseInsensitive);
}

void BoardSettings::setHidden(const QString& character, bool hidden) {
    const bool already = isHidden(character);
    if (hidden == already)
        return;
    if (hidden) {
        hidden_ << character;
    } else {
        for (int index = hidden_.size() - 1; index >= 0; --index) {
            if (hidden_.at(index).compare(character, Qt::CaseInsensitive) == 0)
                hidden_.removeAt(index);
        }
    }
    hidden_.sort(Qt::CaseInsensitive);
    save();
}

void BoardSettings::setAutoUpdate(bool enabled, int seconds) {
    seconds = qBound(1, seconds, 24 * 3600);
    if (enabled == autoUpdate_ && seconds == autoUpdateSeconds_)
        return;
    autoUpdate_ = enabled;
    autoUpdateSeconds_ = seconds;
    save();
}

QString BoardSettings::noticesKey(const QString& character) {
    return character.toCaseFolded();
}

int BoardSettings::addNotices(const QString& character, const QList<Notice>& notices) {
    if (notices.isEmpty())
        return 0;
    CharacterNotices& kept = notices_[noticesKey(character)];
    int added = 0;
    for (const Notice& notice : notices) {
        bool seen = false;
        for (const NoticeEntry& entry : kept.entries) {
            if (entry.notice.at == notice.at && entry.notice.text == notice.text) {
                seen = true;
                break;
            }
        }
        if (seen)
            continue;
        NoticeEntry entry;
        entry.id = nextNoticeId_++;
        entry.notice = notice;
        kept.entries << entry;
        ++added;
    }
    while (kept.entries.size() > kMaxNoticesPerCharacter) {
        kept.entries.removeFirst();
        ++kept.dropped;
    }
    if (added > 0)
        save();
    return added;
}

QList<NoticeEntry> BoardSettings::notices(const QString& character) const {
    return notices_.value(noticesKey(character)).entries;
}

int BoardSettings::unreadCount(const QString& character) const {
    int count = 0;
    for (const NoticeEntry& entry : notices_.value(noticesKey(character)).entries) {
        if (!entry.read)
            ++count;
    }
    return count;
}

int BoardSettings::droppedCount(const QString& character) const {
    return notices_.value(noticesKey(character)).dropped;
}

void BoardSettings::markRead(const QString& character) {
    const QString key = noticesKey(character);
    if (!notices_.contains(key))
        return;
    bool changed = false;
    for (NoticeEntry& entry : notices_[key].entries) {
        if (!entry.read) {
            entry.read = true;
            changed = true;
        }
    }
    if (changed)
        save();
}

void BoardSettings::removeNotice(const QString& character, qint64 id) {
    const QString key = noticesKey(character);
    if (!notices_.contains(key))
        return;
    QList<NoticeEntry>& entries = notices_[key].entries;
    for (int index = 0; index < entries.size(); ++index) {
        if (entries.at(index).id == id) {
            entries.removeAt(index);
            save();
            return;
        }
    }
}

void BoardSettings::clearNotices(const QString& character) {
    const QString key = noticesKey(character);
    if (!notices_.contains(key))
        return;
    notices_.remove(key);
    save();
}

void BoardSettings::clearAllNotices() {
    if (notices_.isEmpty())
        return;
    notices_.clear();
    save();
}

void BoardSettings::load() {
    hidden_.clear();
    notices_.clear();
    nextNoticeId_ = 1;
    if (path_.isEmpty() || !QFileInfo::exists(path_))
        return;
    QSettings settings(path_, QSettings::IniFormat);
    hidden_ = settings.value(QStringLiteral("board/hidden_characters")).toStringList();
    hidden_.removeAll(QString());
    hidden_.sort(Qt::CaseInsensitive);
    autoUpdate_ = settings.value(QStringLiteral("board/auto_update"), false).toBool();
    autoUpdateSeconds_ = qBound(1, settings.value(QStringLiteral("board/auto_update_seconds"), 30).toInt(),
                                24 * 3600);

    // notifications/<character> = one JSON text per character.
    settings.beginGroup(QStringLiteral("notifications"));
    for (const QString& key : settings.childKeys()) {
        const QJsonDocument document = QJsonDocument::fromJson(settings.value(key).toString().toUtf8());
        if (!document.isObject())
            continue;
        const QJsonObject object = document.object();
        CharacterNotices kept;
        kept.dropped = object.value(QStringLiteral("dropped")).toInt();
        const QJsonArray entries = object.value(QStringLiteral("entries")).toArray();
        for (const QJsonValue& value : entries) {
            const QJsonObject item = value.toObject();
            NoticeEntry entry;
            entry.id = nextNoticeId_++;
            entry.notice.at = QDateTime::fromString(item.value(QStringLiteral("at")).toString(),
                                                    Qt::ISODateWithMs);
            entry.notice.level = item.value(QStringLiteral("level")).toString();
            entry.notice.activity = item.value(QStringLiteral("activity")).toString();
            entry.notice.text = item.value(QStringLiteral("text")).toString();
            entry.read = item.value(QStringLiteral("read")).toBool();
            if (entry.notice.text.isEmpty())
                continue;
            kept.entries << entry;
        }
        notices_.insert(key.toCaseFolded(), kept);
    }
    settings.endGroup();
}

void BoardSettings::save() const {
    if (path_.isEmpty())
        return;
    QDir().mkpath(QFileInfo(path_).absolutePath());
    QSettings settings(path_, QSettings::IniFormat);
    settings.setValue(QStringLiteral("board/hidden_characters"), hidden_);
    settings.setValue(QStringLiteral("board/auto_update"), autoUpdate_);
    settings.setValue(QStringLiteral("board/auto_update_seconds"), autoUpdateSeconds_);
    settings.remove(QStringLiteral("notifications"));
    settings.beginGroup(QStringLiteral("notifications"));
    for (auto kept = notices_.constBegin(); kept != notices_.constEnd(); ++kept) {
        QJsonArray entries;
        for (const NoticeEntry& entry : kept->entries) {
            QJsonObject item;
            item.insert(QStringLiteral("at"), entry.notice.at.toString(Qt::ISODateWithMs));
            item.insert(QStringLiteral("level"), entry.notice.level);
            item.insert(QStringLiteral("activity"), entry.notice.activity);
            item.insert(QStringLiteral("text"), entry.notice.text);
            item.insert(QStringLiteral("read"), entry.read);
            entries.append(item);
        }
        QJsonObject object;
        object.insert(QStringLiteral("dropped"), kept->dropped);
        object.insert(QStringLiteral("entries"), entries);
        settings.setValue(kept.key(), QString::fromUtf8(
            QJsonDocument(object).toJson(QJsonDocument::Compact)));
    }
    settings.endGroup();
    settings.sync();
}

}  // namespace accountboard
