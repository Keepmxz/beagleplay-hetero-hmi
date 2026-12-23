#ifndef DEVICE_BASE_H
#define DEVICE_BASE_H

#include <QObject>
#include <QList>
#include "sensor_interface.h"

/**
 * @class DeviceBase
 * @brief 设备基类，所有物理设备都应继承此类
 *
 * 负责管理物理设备的生命周期和该设备提供的所有传感器
 */
class DeviceBase : public QObject {
    Q_OBJECT
public:
    /**
     * @brief 构造函数
     * @param devicePath 设备在系统中的路径 (如 "/dev/mpu6050")
     * @param parent 父对象
     */
    explicit DeviceBase(const QString &devicePath, QObject *parent = nullptr);

    virtual ~DeviceBase();

    /**
     * @brief 启动设备
     * @return 是否成功启动
     */
    virtual bool start() = 0;

    /**
     * @brief 停止设备
     */
    virtual void stop() = 0;

    /**
     * @brief 获取设备路径
     * @return 设备路径
     */
    const QString& devicePath() const { return m_devicePath; }

    /**
     * @brief 获取设备包含的所有传感器
     * @return 传感器列表
     */
    const QList<SensorInterface*>& sensors() const { return m_sensors; }

protected:
    QString m_devicePath; ///< 设备在文件系统中的路径
    QList<SensorInterface*> m_sensors; ///< 该设备提供的传感器列表
};

#endif // DEVICE_BASE_H
