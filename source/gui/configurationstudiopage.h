#ifndef CONFIGURATIONSTUDIOPAGE_H
#define CONFIGURATIONSTUDIOPAGE_H

#include <QJsonObject>

#include <functional>

class QString;
class QWidget;

// Small frontend-only contract used by structured Configuration Studio pages
// such as Gear and Master Train. It lets the Studio provide one Save Changes
// button and one unsaved-change prompt without coupling the generic scalar
// editor to either page's implementation.
class ConfigurationStudioPage {
public:
    virtual ~ConfigurationStudioPage() = default;
    virtual QWidget *widget() = 0;
    virtual bool isDirty() const = 0;
    virtual bool saveChanges(QString *error) = 0;
    virtual void reloadFromConfiguration() = 0;
    virtual void setChangeHandler(std::function<void()> handler) = 0;
    // Write this page's PENDING (unsaved) state into a character document
    // the way saveChanges would, without saving: the Studio's Save check
    // runs the configuration checks over the result. False = the page's
    // state cannot be collected (error names why).
    virtual bool applyPendingTo(QJsonObject *characterRoot, QString *error) {
        Q_UNUSED(characterRoot);
        Q_UNUSED(error);
        return true;
    }
};

#endif // CONFIGURATIONSTUDIOPAGE_H
