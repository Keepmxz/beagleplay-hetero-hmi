#ifndef PAGEWIDGET_H
#define PAGEWIDGET_H

#include <QWidget>

class PageWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PageWidget(const QString& title, QWidget *parent = nullptr);

    // 页面激活/停用时调用
    virtual void onPageActivated() {}
    virtual void onPageDeactivated() {}

    QString title() const { return m_title; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
};

#endif // PAGEWIDGET_H
