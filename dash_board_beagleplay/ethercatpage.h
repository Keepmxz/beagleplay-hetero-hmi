#ifndef ETHERCATPAGE_H
#define ETHERCATPAGE_H

#include <QWidget>
#include <QVector>
#include "ethercatcontroller.h"

class QLabel;
class QPushButton;
class QGridLayout;

class EthercatPage : public QWidget
{
    Q_OBJECT

public:
    explicit EthercatPage(EthercatController *controller, QWidget *parent = nullptr);

public slots:
    void onDoUpdated(int index, bool on);
    void onDiUpdated(int index, bool on);
    void onStatusChanged(const QString &status);
    void onSlaveInfoChanged(const QString &info);
    void onRawLine(const QString &line);

private:
    EthercatController *m_controller = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_slaveLabel = nullptr;
    QLabel *m_rawLabel = nullptr;
    QVector<QPushButton *> m_doButtons;
    QVector<QLabel *> m_diLabels;
};

#endif // ETHERCATPAGE_H
