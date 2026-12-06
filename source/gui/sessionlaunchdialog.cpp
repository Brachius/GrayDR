#include "sessionlaunchdialog.h"

#include "clientsettings.h"
#include "lablink.h"
#include "mainwindow.h"
#include "session.h"
#include "../engine/sessionauthenticator.h"

#include <algorithm>

#include <QComboBox>
#include <QCheckBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

enum Column {
    ColCheck = 0,
    ColCharacter,
    ColAccount,
    ColServer,
    ColOrder,
    ColLaunch,
    ColRemove,
    ColCount
};

QComboBox* serverCombo(QWidget* parent, const QString& current) {
    QComboBox* combo = new QComboBox(parent);
    combo->addItem(QObject::tr("Prime"), "DR");
    combo->addItem(QObject::tr("Test"), "DRT");
    combo->addItem(QObject::tr("Fallen"), "DRF");
    const int index = combo->findData(current);
    combo->setCurrentIndex(index >= 0 ? index : 0);
    return combo;
}

SessionLaunchDialog* instance_ = nullptr;

} // namespace

void SessionLaunchDialog::showInstance() {
    if (!instance_) {
        instance_ = new SessionLaunchDialog();
    }
    instance_->reload();
    instance_->show();
    instance_->raise();
    instance_->activateWindow();
}

SessionLaunchDialog* SessionLaunchDialog::instance() {
    return instance_;
}

SessionLaunchDialog::SessionLaunchDialog() : QDialog(nullptr) {
    setWindowTitle(tr("GrayDR Sessions"));

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(
        tr("Checked sessions log in with Launch All, top to bottom; the "
           "arrows set that order. Each row can also launch on its own. "
           "Server is per account."),
        this));

    table_ = new QTableWidget(0, ColCount, this);
    table_->setHorizontalHeaderLabels(
        QStringList() << QString() << tr("Character") << tr("Account")
                      << tr("Server") << tr("Order") << QString() << QString());
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(ColCheck,
                                                     QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(ColCharacter,
                                                     QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(ColAccount,
                                                     QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(ColServer,
                                                     QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(ColOrder,
                                                     QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(ColLaunch,
                                                     QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(ColRemove,
                                                     QHeaderView::ResizeToContents);
    layout->addWidget(table_, 1);

    QHBoxLayout* buttonRow = new QHBoxLayout();
    QPushButton* add = new QPushButton(tr("Add Account..."), this);
    QPushButton* launchAllButton = new QPushButton(tr("Launch All"), this);
    QPushButton* close = new QPushButton(tr("Close"), this);
    launchAllButton->setDefault(true);
    buttonRow->addWidget(add);
    buttonRow->addStretch(1);
    buttonRow->addWidget(launchAllButton);
    buttonRow->addWidget(close);
    layout->addLayout(buttonRow);

    connect(add, &QPushButton::clicked, this, &SessionLaunchDialog::addAccount);
    connect(launchAllButton, &QPushButton::clicked, this,
            &SessionLaunchDialog::launchAll);
    connect(close, &QPushButton::clicked, this, &SessionLaunchDialog::close);

    resize(760, 480);
    reload();

    // Remote-lab port: opt-in via environment (the lab launcher sets
    // it); sessions stay fully visible windows either way.
    bool portParsed = false;
    const int labPort =
        qEnvironmentVariableIntValue("GRAYDR_LAB_PORT", &portParsed);
    if (portParsed && labPort > 0 && labPort <= 65535) {
        LabLink* link = new LabLink(this, static_cast<quint16>(labPort),
                                    this);
        QString error;
        if (!link->start(&error)) {
            qWarning().noquote()
                << QStringLiteral("LabLink could not listen on %1: %2")
                       .arg(labPort).arg(error);
        }
    }
}

QStringList SessionLaunchDialog::savedCharacterIds() const {
    QStringList ids;
    for (const SessionProfile& profile : SessionProfileStore::load()) {
        ids.append(profile.id);
    }
    return ids;
}

bool SessionLaunchDialog::characterRunning(const QString& id) const {
    return isRunning(id);
}

void SessionLaunchDialog::launchCharacter(const QString& id) {
    enqueueLaunch(QStringList() << id);
}

MainWindow* SessionLaunchDialog::windowForCharacter(const QString& id) const {
    return windows_.contains(id) ? windows_.value(id).data() : nullptr;
}

bool SessionLaunchDialog::isRunning(const QString& id) const {
    return windows_.contains(id) && !windows_.value(id).isNull();
}

SessionProfile SessionLaunchDialog::profileById(const QString& id,
                                                bool* found) const {
    const QList<SessionProfile> profiles = SessionProfileStore::load();
    for (const SessionProfile& profile : profiles) {
        if (profile.id == id) {
            if (found) *found = true;
            return profile;
        }
    }
    if (found) *found = false;
    return SessionProfile();
}

void SessionLaunchDialog::reload() {
    table_->setRowCount(0);
    ClientSettings* settings = ClientSettings::getInstance();

    // Saved order first (the arrows), then anything new by name.
    QList<SessionProfile> profiles = SessionProfileStore::load();
    const QStringList order = savedOrder();
    std::sort(profiles.begin(), profiles.end(),
              [&order](const SessionProfile& a, const SessionProfile& b) {
        const int positionA = order.indexOf(a.id);
        const int positionB = order.indexOf(b.id);
        if (positionA >= 0 && positionB >= 0) return positionA < positionB;
        if (positionA >= 0) return true;
        if (positionB >= 0) return false;
        return a.character.toLower() < b.character.toLower();
    });
    const int total = profiles.size();

    for (const SessionProfile& profile : profiles) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        const bool running = isRunning(profile.id);

        QCheckBox* check = new QCheckBox(table_);
        check->setChecked(settings->getParameter(
            "SessionLauncher/checked-" + profile.id, true).toBool());
        check->setEnabled(!running);
        connect(check, &QCheckBox::toggled, this,
                [this]() { persistRowState(); });
        QWidget* checkHolder = new QWidget(table_);
        QHBoxLayout* checkLayout = new QHBoxLayout(checkHolder);
        checkLayout->setContentsMargins(6, 0, 0, 0);
        checkLayout->addWidget(check);
        checkLayout->addStretch(1);
        table_->setCellWidget(row, ColCheck, checkHolder);

        QTableWidgetItem* character = new QTableWidgetItem(
            profile.character.isEmpty() ? profile.id : profile.character);
        character->setData(Qt::UserRole, profile.id);
        table_->setItem(row, ColCharacter, character);
        table_->setItem(row, ColAccount, new QTableWidgetItem(profile.user));

        QComboBox* server = serverCombo(table_, profile.server);
        server->setEnabled(!running);
        connect(server, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this]() { persistRowState(); });
        table_->setCellWidget(row, ColServer, server);

        QWidget* orderHolder = new QWidget(table_);
        QHBoxLayout* orderLayout = new QHBoxLayout(orderHolder);
        orderLayout->setContentsMargins(2, 0, 2, 0);
        orderLayout->setSpacing(2);
        QToolButton* up = new QToolButton(orderHolder);
        up->setArrowType(Qt::UpArrow);
        up->setToolTip(tr("Log in earlier"));
        up->setEnabled(row > 0);
        connect(up, &QToolButton::clicked, this,
                [this, row]() { moveRow(row, -1); });
        QToolButton* down = new QToolButton(orderHolder);
        down->setArrowType(Qt::DownArrow);
        down->setToolTip(tr("Log in later"));
        down->setEnabled(row < total - 1);
        connect(down, &QToolButton::clicked, this,
                [this, row]() { moveRow(row, 1); });
        orderLayout->addWidget(up);
        orderLayout->addWidget(down);
        table_->setCellWidget(row, ColOrder, orderHolder);

        QPushButton* launch = new QPushButton(
            running ? tr("Running") : tr("Launch"), table_);
        launch->setEnabled(!running);
        connect(launch, &QPushButton::clicked, this,
                [this, row]() { launchRow(row); });
        table_->setCellWidget(row, ColLaunch, launch);

        QPushButton* remove = new QPushButton(tr("Remove"), table_);
        remove->setEnabled(!running);
        connect(remove, &QPushButton::clicked, this,
                [this, row]() { removeRow(row); });
        table_->setCellWidget(row, ColRemove, remove);
    }
    // The fit-to-contents columns were measured when each row was inserted,
    // before its buttons existed, and nothing measures again until the
    // window is resized: adding the first character left Server, Order,
    // Launch and Remove cut off ("La", "Rer"; Brachius 2026-12-05). Re-measure
    // now that every row's buttons are in place (QHeaderView's own
    // per-column recompute, a protected slot).
    QMetaObject::invokeMethod(table_->horizontalHeader(), "resizeSections");
}

QStringList SessionLaunchDialog::savedOrder() const {
    return ClientSettings::getInstance()
        ->getParameter("SessionLauncher/order", QStringList())
        .toStringList();
}

void SessionLaunchDialog::moveRow(int row, int delta) {
    const int other = row + delta;
    if (row < 0 || other < 0 || row >= table_->rowCount()
            || other >= table_->rowCount()) return;
    persistRowState();
    QStringList ids;
    for (int index = 0; index < table_->rowCount(); ++index)
        ids.append(rowId(index));
    std::swap(ids[row], ids[other]);
    ClientSettings* settings = ClientSettings::getInstance();
    settings->setParameter("SessionLauncher/order", ids);
    settings->flush();
    reload();
}

QString SessionLaunchDialog::rowId(int row) const {
    QTableWidgetItem* item = table_->item(row, ColCharacter);
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void SessionLaunchDialog::persistRowState() {
    ClientSettings* settings = ClientSettings::getInstance();
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString id = rowId(row);
        if (id.isEmpty()) continue;

        QWidget* holder = table_->cellWidget(row, ColCheck);
        QCheckBox* check =
            holder ? holder->findChild<QCheckBox*>() : nullptr;
        if (check && check->isEnabled()) {
            settings->setParameter("SessionLauncher/checked-" + id,
                                   check->isChecked());
        }

        QComboBox* server =
            qobject_cast<QComboBox*>(table_->cellWidget(row, ColServer));
        if (server && server->isEnabled()) {
            bool found = false;
            SessionProfile profile = profileById(id, &found);
            if (found &&
                profile.server != server->currentData().toString()) {
                profile.server = server->currentData().toString();
                SessionProfileStore::save(profile);
            }
        }
    }
    settings->flush();
}

void SessionLaunchDialog::launchRow(int row) {
    persistRowState();
    const QString id = rowId(row);
    if (id.isEmpty() || isRunning(id)) return;
    enqueueLaunch(QStringList() << id);
}

void SessionLaunchDialog::launchAll() {
    persistRowState();
    QStringList ids;
    for (int row = 0; row < table_->rowCount(); ++row) {
        QWidget* holder = table_->cellWidget(row, ColCheck);
        QCheckBox* check =
            holder ? holder->findChild<QCheckBox*>() : nullptr;
        if (check && check->isEnabled() && check->isChecked()) {
            ids.append(rowId(row));
        }
    }
    if (ids.isEmpty()) return;
    enqueueLaunch(ids);
}

bool SessionLaunchDialog::pendingContains(const QString& id) const {
    for (const PendingLaunch& pending : pendingLaunches_)
        if (pending.id == id) return true;
    return false;
}

void SessionLaunchDialog::enqueueLaunch(const QStringList& ids) {
    for (const QString& id : ids) {
        if (!pendingContains(id) && !isRunning(id)) {
            PendingLaunch pending;
            pending.id = id;
            pendingLaunches_.append(pending);
        }
    }
    launchNext();
}

bool SessionLaunchDialog::reconnect(MainWindow* window, QString* error) {
    if (window == nullptr || window->getCharacterKey().isEmpty()) {
        if (error) *error = tr("this window has no saved character session");
        return false;
    }
    const QString key = window->getCharacterKey();
    QString id;
    for (const SessionProfile& profile : SessionProfileStore::load()) {
        if (profile.id == key
                || profile.character.compare(key, Qt::CaseInsensitive) == 0) {
            id = profile.id;
            break;
        }
    }
    if (id.isEmpty()) {
        if (error)
            *error = tr("no saved session for %1 in the Sessions window").arg(key);
        return false;
    }
    if (pendingContains(id) || authenticatingId_ == id) {
        if (error) *error = tr("a login for %1 is already in progress").arg(key);
        return false;
    }
    PendingLaunch pending;
    pending.id = id;
    pending.target = window;
    pending.reconnect = true;
    pendingLaunches_.append(pending);
    launchNext();
    return true;
}

// Sessions authenticate one at a time: eaccess logins are quick, and a
// serial queue keeps failures attributable to the right account.
void SessionLaunchDialog::launchNext() {
    if (authenticating_ || pendingLaunches_.isEmpty()) return;

    const PendingLaunch pending = pendingLaunches_.takeFirst();
    const QString id = pending.id;
    bool found = false;
    const SessionProfile profile = profileById(id, &found);
    if (!found || (pending.reconnect && pending.target.isNull())) {
        launchNext();
        return;
    }

    authenticating_ = true;
    authenticatingId_ = id;
    setWindowTitle(tr("GrayDR Sessions - logging in %1...")
                       .arg(profile.character));

    authenticator_ = new GrayEngine::SessionAuthenticator(this);
    connect(authenticator_, &GrayEngine::SessionAuthenticator::sessionReady,
            this, [this, profile, pending](QString gameHost, quint16 gamePort,
                                           QString sessionKey) {
        authenticator_->deleteLater();
        authenticator_ = nullptr;

        if (pending.reconnect) {
            // Same window, same login path: the window's Session
            // reconnects its existing transport with the fresh key.
            if (MainWindow* window = pending.target.data())
                window->openConnection(gameHost, QString::number(gamePort),
                                       sessionKey);
        } else {
            MainWindow* window = new MainWindow(nullptr, profile.character);
            window->setAttribute(Qt::WA_DeleteOnClose);
            windows_.insert(profile.id, window);
            // Drop the entry BEFORE reloading: during destroyed() the
            // QPointer can still read non-null, and a reload at that moment
            // would rebuild the row as "Running" forever.
            const QString windowId = profile.id;
            connect(window, &QObject::destroyed, this, [this, windowId]() {
                windows_.remove(windowId);
                reload();
            });
            window->show();
            window->openConnection(gameHost, QString::number(gamePort),
                                   sessionKey);
        }

        authenticating_ = false;
        authenticatingId_.clear();
        setWindowTitle(tr("GrayDR Sessions"));
        // The launcher stays open until the user closes it (their
        // explicit preference) — it doubles as the session overview.
        reload();
        launchNext();
    });
    connect(authenticator_, &GrayEngine::SessionAuthenticator::failed, this,
            [this, profile, pending](QString message) {
        authenticator_->deleteLater();
        authenticator_ = nullptr;
        authenticating_ = false;
        authenticatingId_.clear();
        setWindowTitle(tr("GrayDR Sessions"));
        if (pending.reconnect) {
            // The reconnecting window reports the failure itself and
            // schedules the next attempt; no modal box.
            if (MainWindow* window = pending.target.data())
                if (window->getSession() != nullptr)
                    window->getSession()->reconnectAttemptFailed(message);
        } else {
            show();
            QMessageBox::warning(
                this, tr("Login failed"),
                tr("%1: %2").arg(profile.character, message));
        }
        reload();
        launchNext();
    });

    // Per-account server: Prime respects the profile's own game code;
    // Test/Fallen override it outright.
    const QString gameCode =
        (profile.server != "DR" && !profile.server.isEmpty())
            ? profile.server
            : profile.game;
    authenticator_->start(profile.authHost, profile.authPort, profile.user,
                          profile.password, gameCode, profile.character);
}

void SessionLaunchDialog::removeRow(int row) {
    const QString id = rowId(row);
    if (id.isEmpty()) return;
    const QString name = table_->item(row, ColCharacter)->text();
    if (QMessageBox::question(
            this, tr("Remove session"),
            tr("Remove %1 and its saved credentials?").arg(name)) !=
        QMessageBox::Yes) {
        return;
    }
    SessionProfileStore::remove(id);
    reload();
}

void SessionLaunchDialog::addAccount() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add Account"));
    QFormLayout* form = new QFormLayout(&dialog);
    QLineEdit* user = new QLineEdit(&dialog);
    QLineEdit* password = new QLineEdit(&dialog);
    password->setEchoMode(QLineEdit::Password);
    QLineEdit* character = new QLineEdit(&dialog);
    character->setPlaceholderText(
        tr("Character name (add the same account again for a second "
           "character)"));
    QComboBox* server = serverCombo(&dialog, "DR");
    form->addRow(tr("Account"), user);
    form->addRow(tr("Password"), password);
    form->addRow(tr("Character"), character);
    form->addRow(tr("Server"), server);
    QDialogButtonBox* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);

    if (dialog.exec() != QDialog::Accepted) return;
    if (user->text().trimmed().isEmpty() ||
        password->text().isEmpty() ||
        character->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Add Account"),
                             tr("Account, password, and character are all "
                                "required."));
        return;
    }

    SessionProfile profile;
    profile.id = character->text().trimmed();
    profile.user = user->text().trimmed();
    profile.password = password->text();
    profile.character = character->text().trimmed();
    profile.server = server->currentData().toString();
    SessionProfileStore::save(profile);
    reload();
}
