#include "pagewidget.h"
#include <QPainter>
#include <QLinearGradient>

PageWidget::PageWidget(const QString& title, QWidget *parent)
    : QWidget(parent), m_title(title)
{
    // ==== 修改：使用深色渐变背景，但允许子类覆盖 ====
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setBrush(QPalette::Window, QColor(20, 20, 30)); // 深蓝黑色
    setPalette(pal);
}

void PageWidget::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);

    // 绘制标题
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(180, 180, 220));
    QFont font = painter.font();
    font.setPointSize(14);
    font.setBold(true);
    painter.setFont(font);
    painter.drawText(20, 40, m_title);

    // 绘制底部装饰线
    QLinearGradient grad(0, height() - 2, width(), height() - 2);
    grad.setColorAt(0.0, QColor(100, 150, 255, 0));
    grad.setColorAt(0.3, QColor(100, 150, 255, 150));
    grad.setColorAt(0.7, QColor(100, 150, 255, 150));
    grad.setColorAt(1.0, QColor(100, 150, 255, 0));

    painter.setPen(Qt::NoPen);
    painter.setBrush(grad);
    painter.drawRect(0, height() - 2, width(), 2);
}
