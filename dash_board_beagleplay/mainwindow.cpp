#include "mainwindow.h"

#include <QApplication>
#include <QAbstractButton>
#include <QCoreApplication>
#include <QSlider>
#include <QDebug>
#include <QEvent>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPalette>
#include <QSettings>
#include <QStackedWidget>
#include <QTimer>
#include <QWheelEvent>
#include <QDateTime>

#ifdef USE_REAL_OBD
#include "obd_device.h"
#endif

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      sensorManager(SensorManager::instance())
{
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, Qt::black);
    setPalette(palette);
    setAutoFillBackground(true);

    setupPages();
    setupSensors();

    connect(&sensorManager, &SensorManager::sensorValueChanged,
            this, &MainWindow::updateSensorValues);
}

MainWindow::~MainWindow()
{
    const auto sensors = sensorManager.sensors();
    for (auto sensor : sensors) {
        sensor->stop();
        sensorManager.unregisterSensor(sensor);
    }
}

void MainWindow::setupPages()
{
    dashboardPage = new DashboardPage(this);
    sensorPage = new SensorPage(this);

    // EtherCAT：通过 ethercat 命令行控制从站 2DI/2DO
    int ecSlave = 0;
    QString ecDoIndex = QStringLiteral("0x7000");
    QString ecDiIndex = QStringLiteral("0x6000");
    bool ecSim = false;
    bool ecUseSudo = false;
    int ecPollMs = 50;
    if (QFile::exists(QCoreApplication::applicationDirPath() + "/config.ini")) {
        QSettings settings(QCoreApplication::applicationDirPath() + "/config.ini",
                           QSettings::IniFormat);
        ecSlave = settings.value("EtherCAT/slave", ecSlave).toInt();
        ecDoIndex = settings.value("EtherCAT/do_index", ecDoIndex).toString();
        ecDiIndex = settings.value("EtherCAT/di_index", ecDiIndex).toString();
        ecSim = settings.value("EtherCAT/simulation", false).toBool();
        ecUseSudo = settings.value("EtherCAT/use_sudo", false).toBool();
        ecPollMs = settings.value("EtherCAT/poll_ms", ecPollMs).toInt();
    }
    if (appArgumentsContains(QStringLiteral("--ethercat-sim"))) {
        ecSim = true;
    }
    m_ethercat = new EthercatController(this, ecSlave, ecDoIndex, ecDiIndex,
                                        ecSim, ecUseSudo);
    m_ethercat->setPollInterval(ecPollMs);
    ethercatPage = new EthercatPage(m_ethercat, this);

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(dashboardPage);  // 第 0 页：仪表盘
    m_stack->addWidget(sensorPage);     // 第 1 页：M4 传感器
    m_stack->addWidget(ethercatPage);   // 第 2 页：EtherCAT 从站 IO
    setCentralWidget(m_stack);
    switchToPage(0);

    // 捕获整个窗口的鼠标点击/拖动/滚轮，用于切换页面
    qApp->installEventFilter(this);

    // 读取 M4 通过 /dev/ttyRPMSG0 发来的传感器数据
    QString rpmsgPath = QStringLiteral("/dev/ttyRPMSG0");
    bool rpmsgSim = false;
    if (QFile::exists(QCoreApplication::applicationDirPath() + "/config.ini")) {
        QSettings settings(QCoreApplication::applicationDirPath() + "/config.ini",
                           QSettings::IniFormat);
        rpmsgPath = settings.value("RPMSG/device", rpmsgPath).toString();
        rpmsgSim = settings.value("RPMSG/simulation", false).toBool();
    }
    if (appArgumentsContains(QStringLiteral("--rpmsg-sim"))) {
        rpmsgSim = true;
    }
    m_rpmsgReader = new RpmsgReader(this, rpmsgPath, rpmsgSim);
    connect(m_rpmsgReader, &RpmsgReader::devicesUpdated,
            sensorPage, &SensorPage::updateDevices);
    connect(m_rpmsgReader, &RpmsgReader::statusChanged,
            sensorPage, &SensorPage::setStatus);
    connect(m_rpmsgReader, &RpmsgReader::lineReceived,
            sensorPage, &SensorPage::setRawLine);
    m_rpmsgReader->start();

    m_ethercat->start();

    // 可选：按 --autoswitch 自动轮播所有页面（单位毫秒）
    int autoMs = 0;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 0; i < args.size(); ++i) {
        if (args[i] == QStringLiteral("--autoswitch") && i + 1 < args.size()) {
            autoMs = args[i + 1].toInt();
        }
    }
    if (autoMs > 0) {
        m_autoSwitchTimer = new QTimer(this);
        connect(m_autoSwitchTimer, &QTimer::timeout, this, [this]() {
            switchToPage((m_stack->currentIndex() + 1) % m_stack->count());
        });
        m_autoSwitchTimer->start(autoMs);
    }
}

bool MainWindow::appArgumentsContains(const QString &arg)
{
    return QCoreApplication::arguments().contains(arg);
}

void MainWindow::switchToPage(int index)
{
    if (!m_stack || index < 0 || index >= m_stack->count()) return;
    m_stack->setCurrentIndex(index);
    qDebug() << "切换到页面:" << index;
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_1:
        switchToPage(0);
        event->accept();
        return;
    case Qt::Key_Right:
    case Qt::Key_2:
        switchToPage(1);
        event->accept();
        return;
    case Qt::Key_3:
        switchToPage(2);
        event->accept();
        return;
    case Qt::Key_Tab:
        switchToPage((m_stack->currentIndex() + 1) % m_stack->count());
        event->accept();
        return;
    default:
        QMainWindow::keyPressEvent(event);
        return;
    }
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    // 只在主窗口区域处理手势，避免其它窗口/控件干扰
    const bool interactive = obj && obj->isWidgetType() &&
        (qobject_cast<QAbstractButton *>(obj) || qobject_cast<QSlider *>(obj));

    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            m_pressPos = me->globalPos();
            m_pressOnWidget = interactive;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const QPoint delta = me->globalPos() - m_pressPos;
            // 只有 press 和 release 都不在交互控件上才翻页，避免点 DO 误触
            if (!m_pressOnWidget && !interactive &&
                qAbs(delta.x()) >= 60 && qAbs(delta.x()) > qAbs(delta.y())) {
                int dir = (delta.x() < 0) ? 1 : -1;
                switchToPage((m_stack->currentIndex() + dir + m_stack->count()) % m_stack->count());
            }
            // 已去掉单击翻页：单击不会切页，避免误触
        }
        m_pressOnWidget = false;
        break;
    }
    case QEvent::Wheel: {
        // 鼠标在交互控件上时滚轮不翻页
        if (!interactive) {
            QWheelEvent *we = static_cast<QWheelEvent *>(event);
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (now - m_lastWheelTime > 400 && we->angleDelta().y() != 0) {
                m_lastWheelTime = now;
                int dir = (we->angleDelta().y() < 0) ? 1 : -1;
                switchToPage((m_stack->currentIndex() + dir + m_stack->count()) % m_stack->count());
            }
        }
        break;
    }
    default:
        break;
    }
    return QMainWindow::eventFilter(obj, event);
}

void MainWindow::setupSensors()
{
#ifdef USE_REAL_OBD
    qDebug() << "使用真实 OBD 数据";

    QString canInterface = QStringLiteral("can0");
    int bitrate = 500000;

    const QString configPath = QCoreApplication::applicationDirPath() + "/config.ini";
    if (QFile::exists(configPath)) {
        QSettings settings(configPath, QSettings::IniFormat);
        canInterface = settings.value("CAN/interface", canInterface).toString();
        bitrate = settings.value("CAN/bitrate", bitrate).toInt();
    } else {
        qWarning() << "配置文件不存在，使用默认配置:"
                   << "接口=" << canInterface
                   << "比特率=" << bitrate;
    }

    qDebug() << "使用 CAN 接口:" << canInterface << "比特率:" << bitrate;

    auto *obdDeviceObj = new OBDDevice(canInterface, bitrate, this);
    if (obdDeviceObj->start()) {
        for (auto sensor : obdDeviceObj->sensors()) {
            sensorManager.registerSensor(sensor);
        }
    } else {
        qWarning() << "无法启动 OBD 设备";
    }
#else
    qDebug() << "使用模拟仪表数据（BeaglePlay 当前版本）";
    startSimulation();
#endif
}

void MainWindow::startSimulation()
{
#ifdef USE_METER_SIMULATION
    if (dashboardPage && dashboardPage->rpmMeter && dashboardPage->speedMeter) {
        dashboardPage->rpmMeter->startSimulation();
        dashboardPage->speedMeter->startSimulation();
    }
#endif
}

void MainWindow::updateSensorValues(const QString &name, const QVariant &value)
{
    if (name == "OBD/Speed" && dashboardPage && dashboardPage->speedMeter) {
        dashboardPage->speedMeter->setValue(value.toInt());
    } else if (name == "OBD/RPM" && dashboardPage && dashboardPage->rpmMeter) {
        dashboardPage->rpmMeter->setValue(value.toInt());
    }
}
