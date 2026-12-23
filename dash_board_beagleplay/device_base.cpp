#include "device_base.h"

DeviceBase::DeviceBase(const QString &devicePath, QObject *parent)
    : QObject(parent), m_devicePath(devicePath)
{
}

DeviceBase::~DeviceBase() {
    // 停止设备
    stop();

    // 清理所有传感器
    for (auto sensor : m_sensors) {
        delete sensor;
    }
    m_sensors.clear();
}

// 添加 stop() 的默认实现
void DeviceBase::stop() {
    // 基类提供空实现，派生类可以重写
    // 这里不需要做任何操作
}
