#include "enginelabwindow.h"

#include "../engine/runtimeadapter.h"
#include "../engine/runtimecoordinator.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWidget>

EngineLabWindow::EngineLabWindow(QWidget* parent)
    : QMainWindow(parent) {
    setWindowTitle("GrayDR EngineLab");
    resize(960, 640);

    coordinator_ = new GrayEngine::RuntimeCoordinator(this);
    adapter_ = new GrayEngine::RuntimeAdapter(coordinator_, this);

    auto* central = new QWidget(this);
    central->setObjectName("engineLabCentral");
    central->setStyleSheet(QStringLiteral(
        "#engineLabCentral { background: #f1f1f1; color: #202020; }"
        "#engineLabCentral QLabel { color: #202020; background: transparent; }"
        "#engineLabCentral QLineEdit, #engineLabCentral QSpinBox {"
        "  background: #ffffff; color: #202020; border: 1px solid #a8a8a8;"
        "  border-radius: 2px; padding: 3px 5px; }"
        "#engineLabCentral QPlainTextEdit {"
        "  background: #ffffff; color: #202020; border: 1px solid #a8a8a8; }"
        "#engineLabCentral QPushButton {"
        "  background: #e3e3e3; color: #202020; border: 1px solid #9b9b9b;"
        "  border-radius: 2px; padding: 4px 12px; }"
        "#engineLabCentral QPushButton:hover { background: #d5e8f6; }"
        "#engineLabCentral QPushButton:pressed { background: #c2d8e8; }"));
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    auto* connectionForm = new QFormLayout();
    connectionForm->setHorizontalSpacing(10);
    connectionForm->setVerticalSpacing(6);

    characterEdit_ = new QLineEdit("character-1", central);
    hostEdit_ = new QLineEdit("127.0.0.1", central);
    portEdit_ = new QSpinBox(central);
    portEdit_->setRange(1, 65535);
    portEdit_->setValue(7900);
    connectionForm->addRow("Character ID", characterEdit_);
    connectionForm->addRow("Host", hostEdit_);
    connectionForm->addRow("Port", portEdit_);

    auto* connectionButtons = new QHBoxLayout();
    auto* addButton = new QPushButton("Add", central);
    auto* openButton = new QPushButton("Open", central);
    auto* closeButton = new QPushButton("Close", central);
    connectionButtons->addWidget(addButton);
    connectionButtons->addWidget(openButton);
    connectionButtons->addWidget(closeButton);
    connectionForm->addRow(connectionButtons);
    layout->addLayout(connectionForm);

    auto* commandRow = new QHBoxLayout();
    commandEdit_ = new QLineEdit(central);
    commandEdit_->setPlaceholderText("Game command");
    auto* sendButton = new QPushButton("Send", central);
    commandRow->addWidget(commandEdit_);
    commandRow->addWidget(sendButton);
    layout->addLayout(commandRow);

    auto* scriptRow = new QHBoxLayout();
    scriptEdit_ = new QLineEdit(central);
    scriptEdit_->setPlaceholderText("Lua script path");
    auto* runButton = new QPushButton("Run Lua", central);
    auto* stopButton = new QPushButton("Stop Lua", central);
    scriptRow->addWidget(scriptEdit_);
    scriptRow->addWidget(runButton);
    scriptRow->addWidget(stopButton);
    layout->addLayout(scriptRow);

    output_ = new QPlainTextEdit(central);
    output_->setReadOnly(true);
    layout->addWidget(output_, 1);
    setCentralWidget(central);

    connect(addButton, &QPushButton::clicked, this, &EngineLabWindow::addCharacter);
    connect(openButton, &QPushButton::clicked, this, &EngineLabWindow::openCharacter);
    connect(closeButton, &QPushButton::clicked, this, &EngineLabWindow::closeCharacter);
    connect(sendButton, &QPushButton::clicked, this, &EngineLabWindow::sendCommand);
    connect(commandEdit_, &QLineEdit::returnPressed, this, &EngineLabWindow::sendCommand);
    connect(runButton, &QPushButton::clicked, this, &EngineLabWindow::runScript);
    connect(stopButton, &QPushButton::clicked, this, &EngineLabWindow::stopScript);

    connect(adapter_, &GrayEngine::RuntimeAdapter::rawText, this,
            [this](QString id, QByteArray text, bool prompt) {
                append(QString("[%1]%2 %3").arg(id, prompt ? " <prompt>" : "",
                                                   QString::fromUtf8(text)));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::vitalChanged, this,
            [this](QString id, QString vital, QString value) {
                append(QString("[%1] vital %2=%3").arg(id, vital, value));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::roundtimeChanged, this,
            [this](QString id, int milliseconds) {
                append(QString("[%1] roundtime %2 ms").arg(id).arg(milliseconds));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::roomChanged, this,
            [this](QString id, QString title) {
                append(QString("[%1] room %2").arg(id, title));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::statusChanged, this,
            [this](QString id, QString status, QString value) {
                append(QString("[%1] status %2=%3").arg(id, status, value));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::combatChanged, this,
            [this](QString id, QString text) {
                append(QString("[%1] combat %2").arg(id, text));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::inventoryChanged, this,
            [this](QString id, QStringList items) {
                append(QString("[%1] inventory lines=%2").arg(id).arg(items.size()));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::containerChanged, this,
            [this](QString id, QStringList items) {
                append(QString("[%1] container lines=%2").arg(id).arg(items.size()));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::commandSent, this,
            [this](QString id, QString text) {
                append(QString("[%1] >> %2").arg(id, text));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::characterConnected, this,
            [this](QString id) { append(QString("[%1] connected").arg(id)); });
    connect(adapter_, &GrayEngine::RuntimeAdapter::characterDisconnected, this,
            [this](QString id) { append(QString("[%1] disconnected").arg(id)); });
    connect(adapter_, &GrayEngine::RuntimeAdapter::scriptStarted, this,
            [this](QString id, QString path) {
                append(QString("[%1] script started: %2").arg(id, path));
            });
    connect(adapter_, &GrayEngine::RuntimeAdapter::scriptStopped, this,
            [this](QString id) { append(QString("[%1] script stopped").arg(id)); });
    connect(adapter_, &GrayEngine::RuntimeAdapter::scriptError, this,
            [this](QString id, QString error) {
                append(QString("[%1] script error: %2").arg(id, error));
            });
}

void EngineLabWindow::addCharacter() {
    const QString id = characterId();
    if (id.isEmpty()) {
        return;
    }

    if (adapter_->addCharacter(id) != nullptr) {
        append(QString("[%1] runtime ready").arg(id));
    }
}

void EngineLabWindow::openCharacter() {
    const QString id = characterId();
    addCharacter();
    adapter_->openCharacter(id, hostEdit_->text().trimmed(), static_cast<quint16>(portEdit_->value()));
    append(QString("[%1] opening %2:%3").arg(id, hostEdit_->text()).arg(portEdit_->value()));
}

void EngineLabWindow::closeCharacter() {
    const QString id = characterId();
    adapter_->closeCharacter(id);
}

void EngineLabWindow::sendCommand() {
    const QString id = characterId();
    const QString command = commandEdit_->text().trimmed();
    if (command.isEmpty()) {
        return;
    }

    if (!adapter_->submitCommand(id, command)) {
        append(QString("[%1] unknown character").arg(id));
        return;
    }
    commandEdit_->clear();
}

void EngineLabWindow::runScript() {
    const QString id = characterId();
    QString error;
    if (!adapter_->runScript(id, scriptEdit_->text().trimmed(), &error)) {
        append(QString("[%1] script error: %2").arg(id, error));
    }
}

void EngineLabWindow::stopScript() {
    adapter_->stopScript(characterId());
}

QString EngineLabWindow::characterId() const {
    return characterEdit_->text().trimmed();
}

void EngineLabWindow::append(QString text) {
    output_->appendPlainText(text);
}
