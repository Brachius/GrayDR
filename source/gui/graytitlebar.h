#ifndef GRAYTITLEBAR_H
#define GRAYTITLEBAR_H

#include <QWidget>

class QLabel;
class QMainWindow;
class QMenuBar;
class QPaintEvent;
class QResizeEvent;
class QToolButton;

class GrayTitleBar : public QWidget {
public:
    explicit GrayTitleBar(QMainWindow* window, QMenuBar* menuBar);

    bool isDragRegion(const QPoint& globalPosition) const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QMainWindow* window;
    QLabel* titleLabel;
    QToolButton* maximizeButton;

    QToolButton* createButton(const QString& text, const QString& toolTip);
    QString displayTitle(const QString& sourceTitle) const;
    void positionTitle();
    void updateWindowState();
};

#endif // GRAYTITLEBAR_H
