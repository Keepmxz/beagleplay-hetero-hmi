#include "dashboardpage.h"
#include <QGridLayout>
#include <QPalette> // 添加头文件

DashboardPage::DashboardPage(QWidget *parent)
    : PageWidget("", parent)
{
    // ==== 新增：强制纯黑背景 ====
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);
    // ==========================

    QGridLayout *mainLayout = new QGridLayout(this);
    mainLayout->setContentsMargins(20, 50, 20, 20);
    mainLayout->setSpacing(20);

    // 创建速度仪表
    speedMeter = new MeterWidget(MeterWidget::SPEED);
    // ==== 确保速度表也是纯黑背景 ====
    speedMeter->setAutoFillBackground(true);
    speedMeter->setPalette(pal);
    // =============================

    // 创建转速仪表
    rpmMeter = new MeterWidget(MeterWidget::RPM);
    // ==== 确保转速表也是纯黑背景 ====
    rpmMeter->setAutoFillBackground(true);
    rpmMeter->setPalette(pal);
    // =============================

    // 添加到布局
    mainLayout->addWidget(speedMeter, 0, 0);
    mainLayout->addWidget(rpmMeter, 0, 1);

    // 设置列拉伸因子
    mainLayout->setColumnStretch(0, 1);
    mainLayout->setColumnStretch(1, 1);
}
