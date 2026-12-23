#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QPoint>
#include "dashboardpage.h"
#include "sensorpage.h"
#include "ethercatpage.h"
#include "ethercatcontroller.h"
#include "rpmsgreader.h"
#include "sensor_manager.h"
#include "config.h"

class QStackedWidget;
class QTimer;
class QKeyEvent;
class QEvent;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    DashboardPage *dashboardPage = nullptr;
    SensorPage *sensorPage = nullptr;
    EthercatPage *ethercatPage = nullptr;

protected:
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void updateSensorValues(const QString &name, const QVariant &value);
    void switchToPage(int index);

private:
    void setupPages();
    void setupSensors();
    void startSimulation();
    static bool appArgumentsContains(const QString &arg);

    QStackedWidget *m_stack = nullptr;
    RpmsgReader *m_rpmsgReader = nullptr;
    EthercatController *m_ethercat = nullptr;
    QTimer *m_autoSwitchTimer = nullptr;
    QPoint m_pressPos;
    bool m_pressOnWidget = false;
    qint64 m_lastWheelTime = 0;
    SensorManager &sensorManager;
};

#endif // MAINWINDOW_H
