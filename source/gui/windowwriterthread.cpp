#include "windowwriterthread.h"
#include "text/highlight/highlighter.h"
#include "text/alter/alter.h"
#include "mainwindow.h"
#include "windowinterface.h"
#include "globaldefines.h"
#include "genericwindow.h"
#include <QRegularExpression>
#include <QTextDocument>

#include <utility>

namespace {
QString styleLinks(QString text) {
    static const QRegularExpression openAnchor(
                QStringLiteral("<a\\b[^>]*>"),
                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeAnchor(
                QStringLiteral("</a\\s*>"),
                QRegularExpression::CaseInsensitiveOption);
    text.replace(openAnchor, QStringLiteral("<span class=\"link\">"));
    text.replace(closeAnchor, QStringLiteral("</span>"));
    return text;
}

QString renderedPlainText(const QString& html) {
    QTextDocument document;
    document.setHtml(html);
    return document.toPlainText();
}
}

WindowWriterThread::WindowWriterThread(QObject *parent, WindowInterface* window) {
    mainWindow = (MainWindow*)parent;
    this->textEdit = dynamic_cast<QPlainTextEdit*>(window);
    this->window = window;

    highlighter = new Highlighter(parent);
    alter = new Alter();
    connect(this, &WindowWriterThread::finished, alter, &QObject::deleteLater);

    GenericWindow* genericWindow = dynamic_cast<GenericWindow*>(window);
    if(genericWindow != NULL) {
        connect(this, SIGNAL(writeStream(const QString&)), genericWindow, SLOT(appendHtmlStream(const QString&)));
    }

    connect(this, SIGNAL(writeText(const QString&)), this->textEdit, SLOT(appendHtml(const QString&)));
    connect(this, SIGNAL(clearText()), this->textEdit, SLOT(clear()));
}

void WindowWriterThread::updateSettings() {   
    highlighter->reloadSettings();
    alter->reloadSettings();
}

void WindowWriterThread::addText(QString text, bool publishVisibleText) {
    Parent::addData({std::move(text), publishVisibleText});
}

void WindowWriterThread::setVisibleTextPublicationEnabled(bool enabled) {
    visibleTextPublicationEnabled_.store(enabled, std::memory_order_relaxed);
}

QString WindowWriterThread::process(QString text, QString win) {
    return styleLinks(
                highlighter->highlight(
                    alter->addLink(alter->substitute(text, win), win)));
}

void WindowWriterThread::onProcess(const WindowWriteRequest& request) {
    const QString& data = request.text;
    if(alter->ignore(data, window->getObjectName())) return;
    QString visibleHtml;
    if(window->stream()) {
        if(data.startsWith("{clear}")) {
            emit clearText();
        } else {
            visibleHtml = this->process(data, window->getObjectName());
            emit writeStream(visibleHtml);
        }
    } else if(window->append()) {
        // Lich-parity spacing (user directive 2026-08-19): the live
        // Lich window never shows two blank lines in a row. Collapse
        // consecutive blank appends regardless of which producer
        // (game text, echo, prompt spacing) emitted them.
        //
        // Markup residue is not a line (user directive 2026-08-26): a
        // line whose tag-stripped content is pure whitespace (e.g. the
        // empty <span class="bold"></span> pairs left by pushBold/
        // popBold at the head of every combat chunk) renders as a blank
        // line no frontend shows — paint nothing at all. Only literally
        // blank appends are game-intended spacing and keep the collapse
        // behavior above.
        static const QRegularExpression anyTag(QStringLiteral("<[^>]*>"));
        const bool blankAppend = data.trimmed().isEmpty();
        if(!blankAppend) {
            QString plain = data;
            plain.remove(anyTag);
            if(plain.trimmed().isEmpty()) return;
        }
        if(blankAppend && lastAppendWasBlank_) return;
        lastAppendWasBlank_ = blankAppend;
        visibleHtml = this->process(data, window->getObjectName());
        setText(visibleHtml);
    } else {
        QString text = "";
        QList<QString> lines = data.split('\n');
        int size = lines.size() - 1;
        for(int i = 0; i < size; ++i) {
            text += this->process(lines.at(i), window->getObjectName());

            if(i < size - 1) {
                text += "\n";
            }
        }
        emit clearText();
        visibleHtml = text;
        setText(text);
    }
    if (request.publishVisibleText && !visibleHtml.isEmpty()
        && visibleTextPublicationEnabled_.load(std::memory_order_relaxed)) {
        emit visiblePlainText(renderedPlainText(visibleHtml));
    }
}

void WindowWriterThread::setText(QString text) {
    emit writeText("<span class=\"body\">"
                   + (text.isEmpty() ? "&nbsp;" : text) +
                   "</span>");
}
