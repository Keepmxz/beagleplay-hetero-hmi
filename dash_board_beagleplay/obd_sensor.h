#ifndef OBD_SENSOR_H
#define OBD_SENSOR_H

#include "sensor_interface.h"

/**
 * @class OBDSensor
 * @brief OBD设备的单个传感器通道
 */
class OBDSensor : public SensorInterface {
    Q_OBJECT
public:
    // 传感器类型枚举
    enum SensorType {
        RPM,              //< 发动机转速
        SPEED,            //< 车速
        COOLANT_TEMP,     //< 冷却液温度
        CONTROL_VOLTAGE,  //< 控制模块电压
        MAP,              //< 进气歧管绝对压力
        ENGINE_FUEL_RATE, //< 发动机燃油流量
        DISTANCE          //< 行驶距离
    };

    OBDSensor(SensorType type, const QString& name, QObject* parent = nullptr);

    bool start() override { return true; }
    void stop() override {}

    void setValue(const QVariant& value);

    SensorType type() const { return m_type; }

private:
    SensorType m_type; ///< 传感器类型
};

#endif // OBD_SENSOR_H
