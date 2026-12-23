#include "obd_sensor.h"

OBDSensor::OBDSensor(SensorType type, const QString& name, QObject* parent)
    : SensorInterface(name, parent), m_type(type) {}

void OBDSensor::setValue(const QVariant& value) {
    SensorInterface::setValue(value);
}
