#pragma once

#include <QVideoWidget>

class QMouseEvent;

// QVideoWidget's own double-click handler toggles its full-screen mode. The
// player needs to keep its controls visible, so it handles double-clicks at
// the window level instead.
class VideoWidget : public QVideoWidget
{
    Q_OBJECT

public:
    explicit VideoWidget(QWidget *parent = nullptr);

signals:
    void doubleClicked();

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override;
};
