#ifndef GRAYENGINE_WEAPONSKILLDETECTOR_H
#define GRAYENGINE_WEAPONSKILLDETECTOR_H

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>

namespace GrayEngine {

class EngineSession;

// Deliberately minimal (user directive 2026-08-29): rare, run about
// once per character, and the user fixes their gear and reruns rather
// than the detector defending against missing weapons. Per weapon:
//   get my <name> / appraise my <name> quick (RT ~3s) /
//   [swap my <name> / appraise again when flagged swappable] /
//   stow my <name>
// The appraisal's "trains the X [and Y] skill(s)." line names the
// skill(s); weaponskillparse.h canonicalizes them to the
// Lich-convention weapon_training keys.
class WeaponSkillDetector : public QObject {
    Q_OBJECT

public:
    struct Weapon {
        QString name;      // "adjective noun" exactly as Gear records it
        bool swappable = false;
    };

    explicit WeaponSkillDetector(EngineSession *session,
                                 QObject *parent = nullptr);

    bool start(const QList<Weapon> &weapons, QString *error);
    // Cross-thread entry point: the detector lives on its session's
    // thread; callers on other threads queue this and listen for
    // failed() instead of the synchronous error.
    Q_INVOKABLE void startAsync(const QList<Weapon> &weapons);
    bool isRunning() const { return running_.load(); }

signals:
    // skill (canonical) -> weapon name. First weapon found for a skill
    // wins; Offhand Weapon mirrors Small Edged.
    void finished(QMap<QString, QString> training, QStringList notes);
    void failed(QString error);
    void progress(QString message);

private slots:
    void onTransactionFinished(qint64 transactionId);

private:
    struct Step {
        QString command;
        bool appraisal = false;   // parse the trains line, pause out the RT
        int weaponIndex = -1;
    };

    void submitNextStep();

    EngineSession *session_ = nullptr;
    std::atomic<bool> running_{false};
    int stepIndex_ = -1;
    qint64 transactionId_ = 0;
    QList<Weapon> weapons_;
    QList<Step> steps_;
    QMap<QString, QString> training_;
    QStringList notes_;
};

} // namespace GrayEngine

#endif
