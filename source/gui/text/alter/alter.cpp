#include "alter.h"

#include "text/alter/substitutionsettings.h"
#include "text/alter/ignoresettings.h"
#include "globaldefines.h"

Alter::Alter(QObject *parent) : QObject(parent) {
    ignoreSettings = IgnoreSettings::getInstance();

    ignoreList = ignoreSettings->getIgnores();
    ignoreEnabled = ignoreSettings->getEnabled();

    substituteSettings = SubstitutionSettings::getInstance();
    subsList = substituteSettings->getSubstitutions();

}

void Alter::reloadSettings() {
    ignoreSettings->reInit(); 
    ignoreList = ignoreSettings->getIgnores();

    substituteSettings->reInit();
    subsList = substituteSettings->getSubstitutions();
    ignoreEnabled = ignoreSettings->getEnabled();

}

QString Alter::substitute(QString text, QString window) {
    if(!text.isEmpty()) {        
        for(AlterSettingsEntry entry : subsList) {
            if(!entry.enabled || entry.pattern.isEmpty()) continue;
            if(!entry.targetList.empty() && !entry.targetList.contains(window)) continue;
            text.replace(QRegularExpression(entry.pattern + "(?=[^>]*(<|$))"), entry.value);
        }
    }
    return text;
}

bool Alter::ignore(QString text, QString window) {
    if(!ignoreEnabled) return false;
    for(AlterSettingsEntry entry : ignoreList) {
        if(!entry.enabled || entry.pattern.isEmpty()) continue;
        if(!entry.targetList.empty() && !entry.targetList.contains(window)) continue;
        if (QRegularExpression(entry.pattern + "(?=[^>]*(<|$))").match(text).hasMatch()) {
           return true;
        }
    }
    return false;
}

QString Alter::addLink(QString text, QString window) {
    Q_UNUSED(window)
    return text;
}

Alter::~Alter() {
}
