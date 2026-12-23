#ifndef SENSORPAGE_H
#define SENSORPAGE_H

#include <QWidget>
#include <QMap>
#include <QString>
#include "rpmsgreader.h"

class QLabel;
class QGridLayout;

class SensorPage : public QWidget
{
    Q_OBJECT

public:
    explicit SensorPage(QWidget *parent = nullptr);

public slots:
    void updateDevices(const QMap<QString, SensorDevice> &devices);
    void setStatus(const QString &status);
    void setRawLine(const QString &line);

private:
    QWidget *createSensorCard(const QString &name, const QString &addr);
    void ensureCard(const QString &name, const QString &addr);

    QGridLayout *m_grid = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_rawLabel = nullptr;

    struct Card {
        QWidget *widget = nullptr;
        QMap<QString, QLabel *> valueLabels;
    };
    QMap<QString, Card> m_cards;
    int m_cardCount = 0;
};

#endif // SENSORPAGE_H
