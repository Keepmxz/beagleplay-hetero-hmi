#include "obd_device.h"
#include "obd_sensor.h"
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <net/if.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <QDebug>
#include <QElapsedTimer>
#include <QProcess>
#include <cstring>
#include <cerrno>
#include <linux/sockios.h> // 添加 SIOCSIFFLAGS 等定义
#include <linux/can.h>
// OBD常量定义
const uint16_t ODB_STA_ID = 0x07DF;          ///< OBD请求ID
const uint16_t OBD_RESPONSE_FRAME = 0x7E8;   ///< OBD响应ID
const uint8_t OBD_CURRENT_DATA = 0x01;      ///< 当前数据模式

// PID列表
const uint8_t PID_RPM = 0x0C;                     ///< 发动机转速
const uint8_t PID_SPEED = 0x0D;                   ///< 车速
const uint8_t PID_DISTANCE = 0x31;                ///< 行驶距离
const uint8_t PID_CONTROL_MODULE_VOLTAGE = 0x42;  ///< 控制模块电压
const uint8_t PID_ENGINE_FUEL_RATE = 0x5E;        ///< 发动机燃油流量
const uint8_t PID_EVAP_SYS_VAPOR_PRESSURE = 0x32; ///< 燃油蒸汽压力
const uint8_t PID_COOLANT_TEMP = 0x05;            ///< 冷却液温度

// OBD设备工作线程
class OBDDevice::Worker : public QThread {
public:
    Worker(OBDDevice *device, const QString &ifname, int bitrate);
    void run() override;
    void stop();

private:
    bool setupCanInterface(); ///< 设置CAN接口
    void sendObdRequest(uint8_t pid); ///< 发送OBD请求
    void parseObdResponse(struct can_frame *frame); ///< 解析OBD响应
    void updateSensorValue(uint8_t pid, const QVariant& value); ///< 更新传感器值

    OBDDevice *m_device; ///< 所属设备
    QString m_ifname; ///< CAN接口名称
    int m_bitrate;   ///< CAN总线比特率
    int m_canSocket = -1; ///< CAN套接字
    bool m_running = false; ///< 运行标志
    QMutex m_mutex; ///< 线程同步互斥锁
};

OBDDevice::OBDDevice(const QString &ifname, int bitrate, QObject *parent)
    : DeviceBase(ifname, parent), m_ifname(ifname), m_bitrate(bitrate)
{
    // 使用正确的枚举类型和作用域: OBDSensor::SensorType
    m_sensors.append(new OBDSensor(OBDSensor::RPM, "OBD/RPM", this));
    m_sensors.append(new OBDSensor(OBDSensor::SPEED, "OBD/Speed", this));
    m_sensors.append(new OBDSensor(OBDSensor::COOLANT_TEMP, "OBD/CoolantTemp", this));
    m_sensors.append(new OBDSensor(OBDSensor::CONTROL_VOLTAGE, "OBD/ControlVoltage", this));
    m_sensors.append(new OBDSensor(OBDSensor::MAP, "OBD/MAP", this));
    m_sensors.append(new OBDSensor(OBDSensor::ENGINE_FUEL_RATE, "OBD/EngineFuelRate", this));
    m_sensors.append(new OBDSensor(OBDSensor::DISTANCE, "OBD/Distance", this));
}

OBDDevice::~OBDDevice() {
    stop();
}

bool OBDDevice::start() {
    if (m_worker) return true;

    // 创建工作线程
    m_worker = new Worker(this, m_ifname, m_bitrate);
    m_worker->start();
    return true;
}

void OBDDevice::stop() {
    if (m_worker) {
        m_worker->stop();
        if (m_worker->isRunning()) {
            m_worker->wait();
        }
        delete m_worker;
        m_worker = nullptr;
    }
}

// Worker实现
OBDDevice::Worker::Worker(OBDDevice *device, const QString &ifname, int bitrate)
    : m_device(device), m_ifname(ifname), m_bitrate(bitrate) {}

void OBDDevice::Worker::run() {
    qDebug() << "OBD工作线程启动，接口:" << m_ifname << "比特率:" << m_bitrate;

    if (!setupCanInterface()) {
        qWarning() << "无法设置CAN接口";
        return;
    }

    m_running = true;
    QElapsedTimer timer;
    timer.start();

    QVector<uint8_t> pids = {
        PID_RPM, PID_SPEED, PID_COOLANT_TEMP,
        PID_CONTROL_MODULE_VOLTAGE, PID_ENGINE_FUEL_RATE
    };
    int pidIndex = 0;

    while (m_running) {
        // 每20ms发送一个PID请求
        if (timer.elapsed() >= 20) {
            sendObdRequest(pids[pidIndex]);
            pidIndex = (pidIndex + 1) % pids.size();
            timer.restart();
        }

        // 设置5ms超时
        struct timeval timeout = {0, 5000};
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(m_canSocket, &read_fds);

        if (select(m_canSocket + 1, &read_fds, NULL, NULL, &timeout) > 0) {
            struct can_frame frame;
            ssize_t bytesRead = read(m_canSocket, &frame, sizeof(frame));
            if (bytesRead > 0) {
                parseObdResponse(&frame);
            } else if (bytesRead == 0) {
                qDebug() << "CAN连接关闭";
                break;
            } else {
                // 忽略非阻塞读取的错误
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    qWarning() << "CAN读取错误:" << strerror(errno);
                }
            }
        }

        // 短暂休眠减少CPU占用
        QThread::usleep(1000);
    }

    // 清理资源
    if (m_canSocket >= 0) {
        close(m_canSocket);
        m_canSocket = -1;
    }

    qDebug() << "OBD工作线程退出";
}

void OBDDevice::Worker::stop() {
    QMutexLocker locker(&m_mutex);
    m_running = false;
}



bool OBDDevice::Worker::setupCanInterface() {
    qDebug() << "设置CAN接口:" << m_ifname << "比特率:" << m_bitrate;

    // 使用系统命令设置CAN接口
    // 1. 关闭接口（确保状态干净）
    QProcess::execute("ip", {"link", "set", m_ifname, "down"});

    // 2. 设置比特率
    QProcess setBitrate;
    setBitrate.start("ip", {"link", "set", m_ifname, "type", "can", "bitrate", QString::number(m_bitrate)});
    setBitrate.waitForFinished(3000);
    if (setBitrate.exitCode() != 0) {
        qWarning() << "设置比特率失败:" << setBitrate.readAllStandardError();
        return false;
    }

    // 3. 启用接口
    QProcess enableIface;
    enableIface.start("ip", {"link", "set", m_ifname, "up"});
    enableIface.waitForFinished(3000);
    if (enableIface.exitCode() != 0) {
        qWarning() << "启用接口失败:" << enableIface.readAllStandardError();
        return false;
    }

    // 4. 验证接口状态
    QProcess checkIface;
    checkIface.start("ip", {"-details", "link", "show", m_ifname});
    checkIface.waitForFinished(1000);
    if (checkIface.exitCode() != 0) {
        qCritical() << "CAN接口" << m_ifname << "不存在";
        return false;
    } else {
        qDebug() << "CAN接口状态:" << checkIface.readAllStandardOutput();
    }

    // 5. 创建控制socket用于获取接口索引
    int controlSocket = socket(PF_INET, SOCK_DGRAM, 0);
    if (controlSocket < 0) {
        qWarning() << "创建控制socket失败:" << strerror(errno);
        return false;
    }

    // 6. 获取接口索引
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, m_ifname.toUtf8().constData(), IFNAMSIZ - 1);
    ifr.ifr_name[IFNAMSIZ - 1] = '\0'; // 确保以null结尾

    if (ioctl(controlSocket, SIOCGIFINDEX, &ifr) < 0) {
        qWarning() << "获取接口索引失败:" << strerror(errno);
        close(controlSocket);
        return false;
    }

    int ifindex = ifr.ifr_ifindex;
    qDebug() << "接口" << m_ifname << "的索引:" << ifindex;

    close(controlSocket);

    // 7. 创建并绑定数据socket
    m_canSocket = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (m_canSocket < 0) {
        qWarning() << "创建CAN套接字失败:" << strerror(errno);
        return false;
    }

    // 设置重用地址选项
    int reuse = 1;
    if (setsockopt(m_canSocket, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        qWarning() << "设置SO_REUSEADDR失败:" << strerror(errno);
    }

    struct sockaddr_can addr;
    memset(&addr, 0, sizeof(addr));
    addr.can_family = AF_CAN;
    addr.can_ifindex = ifindex;

    // 绑定前短暂延时，确保接口完全就绪
    QThread::msleep(50);

    if (bind(m_canSocket, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        qWarning() << "绑定CAN套接字失败:" << strerror(errno);
        close(m_canSocket);
        m_canSocket = -1;
        return false;
    }

    // 8. 设置非阻塞模式
    int flags = fcntl(m_canSocket, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(m_canSocket, F_SETFL, flags | O_NONBLOCK);
    } else {
        qWarning() << "获取socket标志失败:" << strerror(errno);
    }

    // 9. 设置CAN过滤器
    struct can_filter rfilter[1];
    rfilter[0].can_id = OBD_RESPONSE_FRAME;
    rfilter[0].can_mask = (CAN_EFF_FLAG | CAN_RTR_FLAG | CAN_SFF_MASK);
    if (setsockopt(m_canSocket, SOL_CAN_RAW, CAN_RAW_FILTER, &rfilter, sizeof(rfilter)) < 0) {
        qWarning() << "设置CAN过滤器失败:" << strerror(errno);
        // 不是致命错误，继续执行
    }

    qDebug() << "成功设置并连接到" << m_ifname << "接口，比特率:" << m_bitrate;
    return true;
}

void OBDDevice::Worker::sendObdRequest(uint8_t pid) {
    struct can_frame frame;
    memset(&frame, 0, sizeof(frame));

    frame.can_id = ODB_STA_ID;
    frame.can_dlc = 8;
    frame.data[0] = 0x02; // 数据长度
    frame.data[1] = OBD_CURRENT_DATA;
    frame.data[2] = pid; // 请求的PID

    ssize_t sent = write(m_canSocket, &frame, sizeof(frame));
    if (sent != sizeof(frame)) {
        if (sent < 0) {
            qWarning() << "发送OBD请求失败:" << strerror(errno);

            // 尝试重新初始化接口
            if (errno == ENETDOWN) {
                qWarning() << "CAN接口已关闭，尝试重新初始化";
                close(m_canSocket);
                m_canSocket = -1;
                if (!setupCanInterface()) {
                    qCritical() << "无法重新初始化CAN接口";
                    m_running = false;
                }
            }
        } else {
            qWarning() << "部分数据发送:" << sent << "/" << sizeof(frame);
        }
    }
}

void OBDDevice::Worker::parseObdResponse(struct can_frame *frame) {
    // 检查帧ID和数据长度
    if (frame->can_id != OBD_RESPONSE_FRAME || frame->can_dlc < 3) {
        return;
    }

    // 检查响应模式
    if (frame->data[1] != (OBD_CURRENT_DATA + 0x40)) {
        return;
    }

    uint8_t pid = frame->data[2];
    QVariant value;

    // 根据PID解析数据
    switch (pid) {
    case PID_RPM: // 发动机转速
        if (frame->can_dlc >= 5) {
            uint16_t raw = (frame->data[3] << 8) | frame->data[4];
            value = raw / 4.0;
        }
        break;
    case PID_SPEED: // 车速
        if (frame->can_dlc >= 4) {
            value = frame->data[3];
        }
        break;
    case PID_COOLANT_TEMP: // 冷却液温度
        if (frame->can_dlc >= 4) {
            value = frame->data[3] - 40; // 转换为实际温度
        }
        break;
    case PID_CONTROL_MODULE_VOLTAGE: // 控制模块电压
        if (frame->can_dlc >= 5) {
            double voltage = (frame->data[3] * 256 + frame->data[4]) / 1000.0;
            value = voltage;
        }
        break;
    case PID_ENGINE_FUEL_RATE: // 发动机燃油流量
        if (frame->can_dlc >= 5) {
            value = (frame->data[3] * 256 + frame->data[4]) * 0.05;
        }
        break;
    case PID_DISTANCE: // 行驶距离
        if (frame->can_dlc >= 5) {
            value = (frame->data[3] * 256 + frame->data[4]);
        }
        break;
    case PID_EVAP_SYS_VAPOR_PRESSURE: // 燃油蒸汽压力
        if (frame->can_dlc >= 5) {
            int pressure = (frame->data[3] * 256 + frame->data[4]) / 4;
            value = pressure;
        }
        break;
    default:
        // 未知PID
        return;
    }

    if (value.isValid()) {
        updateSensorValue(pid, value);
    }
}

void OBDDevice::Worker::updateSensorValue(uint8_t pid, const QVariant& value) {
    // 使用正确的枚举类型: OBDSensor::SensorType
    OBDSensor::SensorType type;

    // 将PID映射到传感器类型
    switch (pid) {
    case PID_RPM:
        type = OBDSensor::RPM;
        break;
    case PID_SPEED:
        type = OBDSensor::SPEED;
        break;
    case PID_COOLANT_TEMP:
        type = OBDSensor::COOLANT_TEMP;
        break;
    case PID_CONTROL_MODULE_VOLTAGE:
        type = OBDSensor::CONTROL_VOLTAGE;
        break;
    case PID_ENGINE_FUEL_RATE:
        type = OBDSensor::ENGINE_FUEL_RATE;
        break;
    case PID_DISTANCE:
        type = OBDSensor::DISTANCE;
        break;
    default:
        return; // 未知PID
    }

    // 更新对应类型的传感器
    for (auto sensor : m_device->sensors()) {
        OBDSensor* obdSensor = qobject_cast<OBDSensor*>(sensor);
        if (obdSensor && obdSensor->type() == type) {
            obdSensor->setValue(value);
        }
    }
}
bool OBDDevice::setCanBitrate(const QString& ifname, int bitrate) {
    QProcess process;
    QStringList args;
    args << "link" << "set" << ifname << "type" << "can" << "bitrate" << QString::number(bitrate);

    process.start("ip", args);

    if (!process.waitForFinished(3000)) {
        qWarning() << "设置比特率超时";
        return false;
    }

    if (process.exitCode() != 0) {
        qWarning() << "设置比特率失败:" << process.readAllStandardError();
        return false;
    }

    return true;
}
