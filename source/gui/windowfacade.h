#ifndef WindowFacade_H
#define WindowFacade_H

#include <QDockWidget>
#include <QGraphicsPixmapItem>
#include <QGraphicsProxyWidget>
#include <QPlainTextEdit>

class MainWindow;
class GameWindow;
class GenericWindowFactory;
class NavigationDisplay;
class GameDataContainer;
class ClientSettings;
class GeneralSettings;
class Highlighter;
class HighlightSettings;
class WindowWriterThread;

class RoomWindow;
class ThoughtsWindow;
class ExpWindow;
class ConversationsWindow;
class SpellWindow;
class ActiveScriptsWindow;

typedef QList<QString> DirectionsList;
typedef QMap<QString, QString> GridItems;

class WindowFacade : public QObject {
    Q_OBJECT

public:
    WindowFacade(QObject *parent = 0);
    ~WindowFacade();

    void loadWindows();
    QPlainTextEdit* getGameWindow();
    void updateWindowStyle();
    QString getStyle();
    void initWindowWriters();
    void initLoggers();
    void updateWindowColors();
    void setGameWindowFont(QFont);
    void setGameWindowFontColor(QColor);    
    void setGameWindowBackground(QColor color);
    // Shared dock defaults (Appearance dialog). Setting one changes the
    // live default and fires dockAppearanceChanged; every dock re-resolves
    // through DockAppearance, so windows with their own saved colors/font
    // keep them (user request 2026-09-08). The dialog previews before it
    // saves, which is why the defaults live here and not only in settings.
    void setDockFontColor(QColor);
    void setDockBackground(QColor);
    void setDockFont(QFont font);
    QColor dockFontColorDefault() const { return dockFontColor_; }
    QColor dockBackgroundDefault() const { return dockBackground_; }
    QFont dockFontDefault() const { return dockFont_; }
    void copyDock();
    void saveArrivals();
    void reloadWindowSettings();
    void setVisibleTextPublicationEnabled(bool enabled);
    // A typed command paints straight into the game window (onto the
    // prompt line), bypassing the writer thread that feeds the session
    // log. This hands the logger the same line the window shows
    // (">boost exp"), so the normal log matches the story window
    // (Brachius 2026-09-27: typed commands were missing since day one).
    void publishTypedEcho(const QString& text);

    QList<QDockWidget*> getDockWindows();
    RoomWindow* getRoomWindow();
    ThoughtsWindow* getThoughtsWindow();
    ExpWindow* getExpWindow();
    ConversationsWindow* getConversationsWindow();
    SpellWindow* getSpellWindow();
    ActiveScriptsWindow* getActiveScriptsWindow();
    
    QStringList getWindowNames();

    bool writePrompt;

    static QStringList staticWindows;

public slots:
    void writeGameText(QByteArray, bool);
    void writeGameWindow(QByteArray);
    void registerStreamWindow(QString id, QString title);
    void removeStreamWindow(QString id);
    void writeStreamWindow(QString id, QString text);
    void clearStreamWindow(QString id);
    QList<QString> getStreamWindowNames();

    void reloadSettings();

    void lockWindows();
    void unlockWindows();

private slots:

private:
    GenericWindowFactory* genericWindowFactory;

    MainWindow* mainWindow;
    QPlainTextEdit* gameWindow;
    GameDataContainer* gameDataContainer;
    ClientSettings* clientSettings;
    Highlighter* highlighter;
    HighlightSettings* settings;
    GeneralSettings* generalSettings;

    RoomWindow* roomWindow;
    ThoughtsWindow* thoughtsWindow;
    ExpWindow* expWindow;
    ConversationsWindow* conversationsWindow;
    SpellWindow* spellWindow;
    ActiveScriptsWindow* activeScriptsWindow;

    QList<QDockWidget*> dockWindows;
    QHash<QString, QDockWidget*> streamWindows;

    QRegExp rxRemoveTags;

    WindowWriterThread* mainWriter;
    QHash<QString, WindowWriterThread*> streamWriters;
    bool visibleTextPublicationEnabled_ = false;

    QString style;

    QColor dockFontColor_;
    QColor dockBackground_;
    QFont dockFont_;

    QString textColor(QString, QString);
    QString bgColor(QString);
    void setVisibilityIndicator(QDockWidget*, bool, QString);

signals:
    void updateWindowSettings();
    // A shared dock default (font/text color/background) moved.
    void dockAppearanceChanged();
    void visibleTextWritten(QString text);
};

#endif // WindowFacade_H
