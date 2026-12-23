#ifndef OBD_DEVICE_H
#define OBD_DEVICE_H

#include "device_base.h"
#include <QThread>
#include <QMutex>

/**
 * @class OBDDevice
 * @brief OBD-II车辆诊断接口设备
 *
 * 通过CAN总线与车辆ECU通信，获取车辆数据
 */
class OBDDevice : public DeviceBase {
    Q_OBJECT
public:
    /**
     * @brief 构造函数
     * @param ifname CAN接口名称 (如 "can0")
     * @param bitrate CAN总线比特率 (如 500000)
     * @param parent 父对象
     */
    explicit OBDDevice(const QString &ifname, int bitrate, QObject *parent = nullptr);
    ~OBDDevice();

    bool start() override;
    void stop() override;

private:
    class Worker; // 前置声明工作线程类
    Worker* m_worker = nullptr; ///< 工作线程
    QString m_ifname; ///< CAN接口名称
    int m_bitrate;    ///< CAN总线比特率
    bool setCanBitrate(const QString& ifname, int bitrate); // 添加这行
};

#endif // OBD_DEVICE_H
