#include "ethercatcontroller.h"

#include <QDebug>
#include <QTimer>
#include <QRegularExpression>

EthercatController::EthercatController(QObject *parent,
                                       int slave,
                                       const QString &doIndex,
                                       const QString &diIndex,
                                       bool simulation,
                                       bool useSudo)
    : QObject(parent),
      m_slave(slave),
      m_doIndex(doIndex),
      m_diIndex(diIndex),
      m_simulation(simulation),
      m_useSudo(useSudo),
      m_do(DO_COUNT, false),
      m_di(DI_COUNT, false)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(50);   // 真实 DI 轮询周期 50ms
    connect(m_pollTimer, &QTimer::timeout, this, &EthercatController::pollInputs);

    m_simTimer = new QTimer(this);
    m_simTimer->setInterval(500);
    connect(m_simTimer, &QTimer::timeout, this, &EthercatController::simulateTick);
}

EthercatController::~EthercatController()
{
    stop();
}

void EthercatController::start()
{
    if (m_running) return;
    m_running = true;

    if (m_simulation) {
        emit statusChanged(QStringLiteral("模拟模式（未调用 ethercat 命令）"));
        emit slaveInfoChanged(QStringLiteral("模拟从站 : 2DI / 2DO"));
        m_simTimer->start();
        return;
    }

    if (!checkMaster()) {
        m_simulation = true;
        emit statusChanged(QStringLiteral("ethercat 主站不可用，已切换模拟模式"));
        emit slaveInfoChanged(QStringLiteral("模拟从站 : 2DI / 2DO"));
        m_simTimer->start();
        return;
    }

    emit statusChanged(QStringLiteral("已连接 EtherCAT 主站"));
    emit slaveInfoChanged(QStringLiteral("从站 %1 : DO=%2 / DI=%3")
                              .arg(m_slave).arg(m_doIndex, m_diIndex));

    // 初始化：两路 DO 全部关闭
    setDo(0, false);
    setDo(1, false);

    m_pollTimer->start();
}

void EthercatController::stop()
{
    m_running = false;
    m_pollTimer->stop();
    m_simTimer->stop();
}

void EthercatController::setPollInterval(int ms)
{
    if (ms < 50) ms = 50;
    m_pollTimer->setInterval(ms);
    qDebug() << "EtherCAT DI 轮询周期:" << ms << "ms";
}

bool EthercatController::checkMaster()
{
    const QString out = runCommand({QStringLiteral("slaves")}, 3000);
    if (out.isEmpty() || out.contains(QStringLiteral("No slave found"), Qt::CaseInsensitive)) {
        return false;
    }
    emit rawLine(out.trimmed().left(200));
    return true;
}

QString EthercatController::buildEthercatArgs(const QString &op, const QString &index,
                                              int subindex, const QString &value)
{
    // 对应命令：
    //   ethercat download --type uint16 -p0 0x7000 1 0xFFFF
    //   ethercat upload   --type uint16 -p0 0x6000 1
    QStringList args;
    args << op
         << QStringLiteral("--type") << QStringLiteral("uint16")
         << QStringLiteral("-p%1").arg(m_slave)
         << index
         << QString::number(subindex);
    if (!value.isEmpty()) {
        args << value;
    }
    return args.join(QLatin1Char(' '));
}

QString EthercatController::runCommand(const QStringList &args, int timeoutMs)
{
    QProcess proc;
    QStringList fullArgs = args;

    QString program = QStringLiteral("ethercat");
    if (m_useSudo) {
        fullArgs.prepend(program);
        program = QStringLiteral("sudo");
        fullArgs.prepend(QStringLiteral("-n"));
    }

    proc.start(program, fullArgs);
    if (!proc.waitForStarted(timeoutMs)) {
        qWarning() << "无法启动命令:" << program << fullArgs;
        return QString();
    }
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished();
        return QString();
    }

    const QString out = QString::fromUtf8(proc.readAllStandardOutput());
    const QString err = QString::fromUtf8(proc.readAllStandardError());
    if (proc.exitCode() != 0) {
        qWarning() << "ethercat 命令失败:" << fullArgs << err.trimmed();
        emit rawLine(QStringLiteral("ERR: ") + err.trimmed().left(120));
        return QString();
    }
    return out;
}

void EthercatController::setDo(int index, bool on)
{
    if (index < 0 || index >= DO_COUNT) return;

    m_do[index] = on;
    emit doUpdated(index, on);

    // subindex 1 -> DO1, subindex 2 -> DO2；ON=0xFFFF，OFF=0x0000
    const QString value = on ? QStringLiteral("0xFFFF") : QStringLiteral("0x0000");
    emit rawLine(buildEthercatArgs(QStringLiteral("download"), m_doIndex, index + 1, value));

    if (m_simulation) {
        if (index < DI_COUNT && m_di[index] != on) {
            m_di[index] = on;
            emit diUpdated(index, on);
        }
        return;
    }

    QStringList args;
    args << QStringLiteral("download")
         << QStringLiteral("--type") << QStringLiteral("uint16")
         << QStringLiteral("-p%1").arg(m_slave)
         << m_doIndex
         << QString::number(index + 1)
         << value;
    runCommand(args);
}

bool EthercatController::doState(int index) const
{
    if (index < 0 || index >= DO_COUNT) return false;
    return m_do[index];
}

bool EthercatController::diState(int index) const
{
    if (index < 0 || index >= DI_COUNT) return false;
    return m_di[index];
}

void EthercatController::pollInputs()
{
    if (m_simulation || !m_running) return;

    for (int i = 0; i < DI_COUNT; ++i) {
        QStringList args;
        args << QStringLiteral("upload")
             << QStringLiteral("--type") << QStringLiteral("uint16")
             << QStringLiteral("-p%1").arg(m_slave)
             << m_diIndex
             << QString::number(i + 1);

        const QString out = runCommand(args, 1000);
        if (out.isEmpty()) continue;

        // 解析输出中的十六进制值，例如 "0x6000:1 uint16 0x0001"
        static const QRegularExpression re(QStringLiteral("0x([0-9a-fA-F]+)"));
        auto it = re.globalMatch(out);
        QString lastHex;
        while (it.hasNext()) {
            lastHex = it.next().captured(1);
        }
        if (lastHex.isEmpty()) continue;

        bool ok = false;
        const ushort raw = static_cast<ushort>(lastHex.toUShort(&ok, 16));
        if (!ok) continue;

        const bool state = (raw != 0);
        if (m_di[i] != state) {
            m_di[i] = state;
            emit diUpdated(i, state);
        }
    }
}

void EthercatController::simulateTick()
{
    m_tick++;
    if (m_tick % 2 == 0) {
        const int ch = m_tick % DI_COUNT;
        const bool v = !m_di[ch];
        m_di[ch] = v;
        emit diUpdated(ch, v);
    }
}
