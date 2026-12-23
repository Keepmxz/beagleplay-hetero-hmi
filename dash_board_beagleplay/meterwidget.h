#ifndef METERWIDGET_H
#define METERWIDGET_H

#include <QWidget>
#include <QPainter>
#include <QTimer>
#include <QVector>
#include <QVector2D>
#include <QImage>
#include <QDateTime>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QPixmap>
#include <QGraphicsEffect>
#include "config.h"  // 包含配置文件

class MeterWidget : public QWidget
{
    Q_OBJECT
public:
    enum MeterType { SPEED, RPM };
    explicit MeterWidget(MeterType type, QWidget *parent = nullptr);
    ~MeterWidget();

    void setValue(int value);
    void startSimulation();
    void setRainEffectEnabled(bool enabled);
    void setDragonEffectEnabled(bool enabled);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // 原有函数
    void initCanvas(QPainter &painter);
    void drawMeter(QPainter &painter, int radius);
    void drawScale(QPainter &painter, int radius);
    void drawPointer(QPainter &painter, int radius, float angle);
    void drawValueDisplay(QPainter &painter);
    void drawRedZone(QPainter &painter, int radius);
    void drawSpeedPie(QPainter &painter, int radius);
    void drawEllipseInnerShine(QPainter &painter, int radius);
    void drawEllipseInnerBlack(QPainter &painter, int radius);
    void drawEllipseOutterShine(QPainter &painter, int radius);
    void drawWaterReflection(QPainter &painter, int radius);
    void initRaindrops();
    void updateRaindrops(int radius, int waterLevel);
    void createSplashEffect(const QPointF& position, qreal size);
    void drawRaindrops(QPainter &painter, int radius);
    void drawWaterTrails(QPainter &painter, int radius);
    void drawRipples(QPainter &painter);

    // 龙图腾绘制函数
    void drawDragonEffect(QPainter &painter);

    MeterType m_type;
    int m_maxValue = 0;
    int m_redZoneStart = 0;
    int m_currentValue = 0;
    bool m_simulating = false;
    int m_mark = 0;
    QTimer *m_simulationTimer = nullptr;

    const float m_startAngle = 150.0f; // 起始角度
    const float m_angleRange = 240.0f; // 角度范围

    // 雨滴效果相关
    const int MAX_RAINDROPS = 30;
    const int RAINDROP_RESET_DELAY = 60; // 重置延迟（帧数）
    const int RAINDROP_SPAWN_CHANCE = 20; // 每帧生成概率（百分比）
    struct Raindrop {
        QPointF position;
        QVector2D velocity;
        qreal size = 0;
        int alpha = 0;
        int trailLength = 0;
        bool active = true;
        int splashTimer = 0;
        int inactiveTimer = 0; // 新增：不活跃计时器
    };
    // 重置雨滴的函数声明
    void resetRaindrop(Raindrop &drop);

    struct WaterTrail {
        QPointF position;
        qreal size = 0;
        int alpha = 0;
        int life = 0;
    };

    struct RippleEffect {
        QPointF center;
        qreal radius = 0;
        qreal maxRadius = 0;
        int alpha = 0;
        int life = 0;
    };

    QVector<Raindrop> m_raindrops;
    QVector<WaterTrail> m_waterTrails;
    QVector<RippleEffect> m_ripples;

    // 水面镜像
    QImage m_reflectionBuffer;
    bool m_reflectionDirty = true;
    int m_lastBufferSize = 0;

    // 龙图腾相关
    bool showDragon = false;      // 是否显示龙图腾
    qreal dragonOpacity = 0.0;    // 透明度 (0.0-1.0)
    qreal dragonScale = 1.0;      // 缩放因子
    QTimer dragonTimer;           // 龙图腾动画定时器
    QPixmap dragonPixmap;         // 龙图腾图片
    QGraphicsDropShadowEffect* dragonGlowEffect; // 发光效果
    bool blinkState = false;      // 闪烁状态
    int blinkCounter = 0;         // 闪烁计数器

    // 粒子效果
    struct Particle {
        QPointF position;
        QPointF velocity;
        QColor color;
        qreal size;
        qreal life;
    };
    QVector<Particle> particles;


    bool m_rainEffectEnabled;
    bool m_dragonEffectEnabled;
};

#endif // METERWIDGET_H
