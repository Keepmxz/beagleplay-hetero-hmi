#ifndef RPMSGREADER_H
#define RPMSGREADER_H

#include <QObject>
#include <QFile>
#include <QTimer>
#include <QMap>
#include <QString>

struct SensorChannel {
    double value = 0.0;
    QString unit;
};

struct SensorDevice {
    QString name;
    QString addr;
    QMap<QString, SensorChannel> channels;
};

class RpmsgReader : public QObject
{
    Q_OBJECT

public:
    explicit RpmsgReader(QObject *parent = nullptr,
                         const QString &device = QStringLiteral("/dev/ttyRPMSG0"),
                         bool simulation = false);
    ~RpmsgReader() override;

    void start();
    void stop();
    bool isSimulation() const { return m_simulation; }

signals:
    void devicesUpdated(const QMap<QString, SensorDevice> &devices);
    void lineReceived(const QString &line);
    void statusChanged(const QString &status);

private slots:
    void pollDevice();
    void generateSimulation();

private:
    void processLine(const QString &line);
    bool openDevice();

    QString m_devicePath;
    bool m_simulation;
    bool m_running = false;
    QFile m_file;
    QTimer m_pollTimer;
    QTimer m_simTimer;
    QString m_buffer;
    QMap<QString, SensorDevice> m_devices;
};

#endif // RPMSGREADER_H
