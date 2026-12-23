#ifndef ETHERCATCONTROLLER_H
#define ETHERCATCONTROLLER_H

#include <QObject>
#include <QVector>
#include <QString>
#include <QProcess>

class QTimer;

class EthercatController : public QObject
{
    Q_OBJECT

public:
    static constexpr int DO_COUNT = 2;
    static constexpr int DI_COUNT = 2;

    explicit EthercatController(QObject *parent = nullptr,
                                int slave = 0,
                                const QString &doIndex = QStringLiteral("0x7000"),
                                const QString &diIndex = QStringLiteral("0x6000"),
                                bool simulation = false,
                                bool useSudo = false);
    ~EthercatController() override;

    void start();
    void stop();
    void setPollInterval(int ms);   // 设置 DI 轮询周期，最小 50ms
    void setDo(int index, bool on);
    bool doState(int index) const;
    bool diState(int index) const;
    bool isSimulation() const { return m_simulation; }

signals:
    void doUpdated(int index, bool on);
    void diUpdated(int index, bool on);
    void slaveInfoChanged(const QString &info);
    void statusChanged(const QString &status);
    void rawLine(const QString &line);

private slots:
    void pollInputs();
    void simulateTick();

private:
    bool checkMaster();
    QString runCommand(const QStringList &args, int timeoutMs = 2000);
    QString buildEthercatArgs(const QString &op, const QString &index,
                              int subindex, const QString &value = QString());

    int m_slave;
    QString m_doIndex;
    QString m_diIndex;
    bool m_simulation;
    bool m_useSudo;
    bool m_running = false;
    QVector<bool> m_do;
    QVector<bool> m_di;
    QTimer *m_pollTimer = nullptr;
    QTimer *m_simTimer = nullptr;
    int m_tick = 0;
};

#endif // ETHERCATCONTROLLER_H
