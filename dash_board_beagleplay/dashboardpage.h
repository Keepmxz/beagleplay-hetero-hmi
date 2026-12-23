#ifndef DASHBOARDPAGE_H
#define DASHBOARDPAGE_H

#include "pagewidget.h"
#include "meterwidget.h"

class DashboardPage : public PageWidget
{
public:
    DashboardPage(QWidget *parent = nullptr);

    MeterWidget *speedMeter;
    MeterWidget *rpmMeter;
};

#endif // DASHBOARDPAGE_H
