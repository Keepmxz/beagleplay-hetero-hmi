#ifndef SENSOR_INTERFACE_H
#define SENSOR_INTERFACE_H

#include <QObject>
#include <QVariant>

class SensorInterface : public QObject {
    Q_OBJECT
public:
    explicit SensorInterface(const QString &name, QObject *parent = nullptr)
        : QObject(parent), m_name(name) {}

    virtual ~SensorInterface() {}

    // 启动传感器
    virtual bool start() = 0;

    // 停止传感器
    virtual void stop() = 0;

    // 获取传感器名称
    QString name() const { return m_name; }

    // 获取当前值
    QVariant value() const { return m_value; }

signals:
    // 数据更新信号
    void valueChanged(const QVariant &value);

protected:
    void setValue(const QVariant &value) {
        if (m_value != value) {
            m_value = value;
            emit valueChanged(value);
        }
    }

private:
    QString m_name;
    QVariant m_value;
};

#endif // SENSOR_INTERFACE_H
