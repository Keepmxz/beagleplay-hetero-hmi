#include "rpmsgreader.h"

#include <QRegularExpression>
#include <QRandomGenerator>
#include <QDebug>

#if defined(Q_OS_LINUX)
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#endif

RpmsgReader::RpmsgReader(QObject *parent, const QString &device, bool simulation)
    : QObject(parent),
      m_devicePath(device),
      m_simulation(simulation)
{
    m_pollTimer.setInterval(100);
    connect(&m_pollTimer, &QTimer::timeout, this, &RpmsgReader::pollDevice);

    m_simTimer.setInterval(1000);
    connect(&m_simTimer, &QTimer::timeout, this, &RpmsgReader::generateSimulation);
}

RpmsgReader::~RpmsgReader()
{
    stop();
}

bool RpmsgReader::openDevice()
{
#if defined(Q_OS_LINUX)
    int fd = ::open(m_devicePath.toUtf8().constData(), O_RDONLY | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        qWarning() << "无法打开 RPMSG 设备:" << m_devicePath;
        return false;
    }

    // 设置为原始模式，避免终端对数据做行缓冲/回显处理
    struct termios tio;
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        tcsetattr(fd, TCSANOW, &tio);
    }

    if (!m_file.open(fd, QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        ::close(fd);
        return false;
    }
#else
    m_file.setFileName(m_devicePath);
    if (!m_file.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        qWarning() << "无法打开 RPMSG 设备:" << m_devicePath;
        return false;
    }
#endif

    qDebug() << "已打开 RPMSG 设备:" << m_devicePath;
    return true;
}

void RpmsgReader::start()
{
    if (m_running) return;
    m_running = true;

    if (m_simulation) {
        emit statusChanged(QStringLiteral("模拟模式（未读取 /dev/ttyRPMSG0）"));
        m_simTimer.start();
        generateSimulation();
        return;
    }

    if (openDevice()) {
        emit statusChanged(QStringLiteral("已连接") + m_devicePath);
        m_pollTimer.start();
    } else {
        // 设备打不开时自动降级为模拟模式，方便无 M4 时也能查看界面
        m_simulation = true;
        emit statusChanged(QStringLiteral("RPMSG 不可用，已切换模拟模式"));
        m_simTimer.start();
        generateSimulation();
    }
}

void RpmsgReader::stop()
{
    m_running = false;
    m_pollTimer.stop();
    m_simTimer.stop();
    if (m_file.isOpen()) {
        m_file.close();
    }
}

void RpmsgReader::pollDevice()
{
    if (!m_file.isOpen()) return;

    QByteArray data = m_file.readAll();
    if (data.isEmpty()) return;

    m_buffer.append(QString::fromUtf8(data));

    int newlinePos;
    while ((newlinePos = m_buffer.indexOf(QLatin1Char('\n'))) >= 0) {
        QString line = m_buffer.left(newlinePos).trimmed();
        m_buffer.remove(0, newlinePos + 1);
        if (!line.isEmpty()) {
            emit lineReceived(line);
            processLine(line);
        }
    }

    // 防止异常长行导致缓冲区无限增长
    if (m_buffer.length() > 4096) {
        m_buffer.clear();
    }
}

void RpmsgReader::processLine(const QString &line)
{
    // 格式：SENSOR bmp280(0x76): temp=27.08 C press=102.11 kPa
    static const QRegularExpression header(
        QStringLiteral("^SENSOR\\s+([A-Za-z0-9_]+)\\((0x[0-9a-fA-F]+)\\)\\s*:\\s*(.*)$"));
    QRegularExpressionMatch headerMatch = header.match(line);
    if (!headerMatch.hasMatch()) return;

    const QString name = headerMatch.captured(1).toLower();
    const QString addr = headerMatch.captured(2).toLower();
    const QString body = headerMatch.captured(3);

    static const QRegularExpression field(
        QStringLiteral("([A-Za-z_][A-Za-z0-9_]*)\\s*=\\s*(-?[0-9]+(?:\\.[0-9]+)?)\\s*([A-Za-z%/]*[A-Za-z]?)"));

    const QString key = name + QLatin1Char('@') + addr;
    SensorDevice &dev = m_devices[key];
    dev.name = name;
    dev.addr = addr;

    QRegularExpressionMatchIterator it = field.globalMatch(body);
    bool hasField = false;
    while (it.hasNext()) {
        QRegularExpressionMatch m = it.next();
        const QString channel = m.captured(1).toLower();
        const double value = m.captured(2).toDouble();
        const QString unit = m.captured(3);
        dev.channels[channel] = SensorChannel{value, unit};
        hasField = true;
    }

    if (hasField) {
        emit devicesUpdated(m_devices);
    }
}

void RpmsgReader::generateSimulation()
{
    auto rand = QRandomGenerator::global();
    const double temp = 26.5 + rand->generateDouble() * 1.0;
    const double press = 101.5 + rand->generateDouble() * 1.0;
    const double hum = 33.0 + rand->generateDouble() * 5.0;
    const double light = rand->generateDouble() * 2.0;

    const QStringList lines = {
        QStringLiteral("SENSOR bmp280(0x76): temp=%1 C press=%2 kPa")
            .arg(temp, 0, 'f', 2).arg(press, 0, 'f', 2),
        QStringLiteral("SENSOR sht30(0x44): temp=%1 C hum=%2 %RH")
            .arg(temp - 0.4, 0, 'f', 2).arg(hum, 0, 'f', 2),
        QStringLiteral("SENSOR opt3001(0x45): light=%1 lux")
            .arg(light, 0, 'f', 2),
        QStringLiteral("SENSOR hdc1080(0x40): temp=%1 C hum=%2 %RH")
            .arg(temp - 0.5, 0, 'f', 2).arg(hum + 2.5, 0, 'f', 2),
    };

    for (const QString &line : lines) {
        processLine(line);
    }
}
