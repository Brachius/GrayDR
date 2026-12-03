#ifndef ENGINELABWINDOW_H
#define ENGINELABWINDOW_H

#include <QMainWindow>

class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace GrayEngine {
class RuntimeAdapter;
class RuntimeCoordinator;
}

class EngineLabWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit EngineLabWindow(QWidget* parent = nullptr);

private slots:
    void addCharacter();
    void openCharacter();
    void closeCharacter();
    void sendCommand();
    void runScript();
    void stopScript();

private:
    QString characterId() const;
    void append(QString text);

    GrayEngine::RuntimeCoordinator* coordinator_ = nullptr;
    GrayEngine::RuntimeAdapter* adapter_ = nullptr;
    QLineEdit* characterEdit_ = nullptr;
    QLineEdit* hostEdit_ = nullptr;
    QSpinBox* portEdit_ = nullptr;
    QLineEdit* commandEdit_ = nullptr;
    QLineEdit* scriptEdit_ = nullptr;
    QPlainTextEdit* output_ = nullptr;
};

#endif // ENGINELABWINDOW_H
