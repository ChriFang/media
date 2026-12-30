#pragma once

#include <QSlider>

class QMouseEvent;

// A horizontal slider that jumps straight to the clicked position instead of
// paging towards it, which is what users expect from a media seek bar.
class SeekSlider : public QSlider
{
    Q_OBJECT

public:
    explicit SeekSlider(QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int valueFromPosition(const QPointF &position) const;
};
