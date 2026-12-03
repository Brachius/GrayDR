#ifndef GEARRULES_H
#define GEARRULES_H

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>

// Reads one "- item" list from game-data/gear-rules.yaml. The file is
// simple enough that a line scanner is safer than dragging the full
// YAML machinery into the GUI. Shared by the Gear page (autodetect
// noun rules) and the Configuration Studio (crafting-belt discipline
// noun lists).
inline QStringList gearRuleList(const QString& key) {
    const QString path = QDir(QCoreApplication::applicationDirPath())
                             .filePath(QStringLiteral("game-data/gear-rules.yaml"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};

    QStringList values;
    bool inKey = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine());
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('#')) || trimmed.isEmpty()) continue;
        if (!line.startsWith(QLatin1Char(' ')) &&
            !trimmed.startsWith(QLatin1Char('-'))) {
            inKey = trimmed.startsWith(key + QLatin1Char(':'));
            continue;
        }
        if (inKey && trimmed.startsWith(QStringLiteral("- "))) {
            values.append(trimmed.mid(2).trimmed());
        }
    }
    return values;
}

#endif // GEARRULES_H
