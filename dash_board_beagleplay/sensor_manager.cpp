#include "sensor_manager.h"
#include <QDebug>

SensorManager& SensorManager::instance() {
    static SensorManager instance;
    return instance;
}

SensorManager::SensorManager(QObject *parent) : QObject(parent) {}

SensorManager::~SensorManager() {
    QMutexLocker locker(&m_mutex);
    for (auto sensor : m_sensors) {
        sensor->stop();
        delete sensor;
    }
    m_sensors.clear();
}

void SensorManager::registerSensor(SensorInterface* sensor) {
    if (!sensor) return;

    QMutexLocker locker(&m_mutex);

    if (m_sensors.contains(sensor->name())) {
        qWarning() << "Sensor already registered:" << sensor->name();
        return;
    }

    connect(sensor, &SensorInterface::valueChanged,
            this, [this, sensor](const QVariant& value) {
                emit sensorValueChanged(sensor->name(), value);
            });

    m_sensors.insert(sensor->name(), sensor);

    // 启动传感器
    if (!sensor->start()) {
        qWarning() << "Failed to start sensor:" << sensor->name();
    }
}

void SensorManager::unregisterSensor(SensorInterface* sensor) {
    if (!sensor) return;

    QMutexLocker locker(&m_mutex);

    if (m_sensors.remove(sensor->name()) > 0) {
        sensor->stop();
        disconnect(sensor, nullptr, this, nullptr);
    }
}

QVariant SensorManager::sensorValue(const QString& name) const {
    QMutexLocker locker(&m_mutex);
    if (m_sensors.contains(name)) {
        return m_sensors[name]->value();
    }
    return QVariant();
}

QStringList SensorManager::sensorNames() const {
    QMutexLocker locker(&m_mutex);
    return m_sensors.keys();
}
