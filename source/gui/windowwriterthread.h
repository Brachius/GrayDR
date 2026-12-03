#ifndef WINDOWWRITERTHREAD_H
#define WINDOWWRITERTHREAD_H

#include <QString>
#include <QPlainTextEdit>

#include <atomic>

#include "workqueuethread.h"

class Highlighter;
class Alter;
class WindowInterface;
class MainWindow;
class WindowInterface;

struct WindowWriteRequest {
    QString text;
    bool publishVisibleText = false;
};

class WindowWriterThread : public WorkQueueThread<WindowWriteRequest> {
    Q_OBJECT
    using Parent = WorkQueueThread<WindowWriteRequest>;
public:
    WindowWriterThread(QObject *parent, WindowInterface* window);
    ~WindowWriterThread() = default;
    void setVisibleTextPublicationEnabled(bool enabled);
protected:
    void onProcess(const WindowWriteRequest& data) override;

private:
    QPlainTextEdit* textEdit;

    Highlighter* highlighter;
    Alter* alter;

    MainWindow* mainWindow;
    QRegExp rxRemoveTags;
    WindowInterface *window;

    QString process(QString text, QString win);

    void setText(QString);

    bool exit;
    std::atomic_bool visibleTextPublicationEnabled_{false};
    // Lich-parity spacing: collapse consecutive blank appends.
    bool lastAppendWasBlank_ = false;

public slots:
    void addText(QString text, bool publishVisibleText = false);
    void updateSettings();

signals:
    void writeStream(const QString&);
    void writeText(const QString&);
    void clearText();
    // Emitted after ignored/altered/highlighted content has become the exact
    // plain text queued for the main window.
    void visiblePlainText(const QString&);

};

#endif // WINDOWWRITERTHREAD_H
