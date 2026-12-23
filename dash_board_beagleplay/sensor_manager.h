#ifndef SENSOR_MANAGER_H
#define SENSOR_MANAGER_H

#include "sensor_interface.h"
#include <QObject>
#include <QMap>
#include <QMutex>

class SensorManager : public QObject {
    Q_OBJECT
public:
    static SensorManager& instance();

    // 注册传感器
    void registerSensor(SensorInterface* sensor);

    // 取消注册传感器
    void unregisterSensor(SensorInterface* sensor);

    // 获取传感器值
    QVariant sensorValue(const QString& name) const;

    // 获取所有传感器名称
    QStringList sensorNames() const;

    // 获取所有传感器
    QList<SensorInterface*> sensors() const {
        QMutexLocker locker(&m_mutex);
        return m_sensors.values();
    }

signals:
    void sensorValueChanged(const QString& name, const QVariant& value);

private:
    explicit SensorManager(QObject *parent = nullptr);
    ~SensorManager();

    QMap<QString, SensorInterface*> m_sensors;
    mutable QMutex m_mutex;
};

#endif // SENSOR_MANAGER_H
