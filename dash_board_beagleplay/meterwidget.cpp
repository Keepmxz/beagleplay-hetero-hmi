#include "meterwidget.h"
#include "config.h"
#include <QDebug>
#include <cmath>
#include <QPainterPath>
#include <QTime>
#include <QtMath>
#include <QRandomGenerator>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGraphicsDropShadowEffect>
#include <QPainter>
#include "config.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

MeterWidget::MeterWidget(MeterType type, QWidget *parent)
    : QWidget(parent), m_type(type)
{
    // 根据仪表类型设置参数
    if (m_type == SPEED) {
        m_maxValue = 240;
        m_redZoneStart = 180;
    } else { // RPM
        m_maxValue = 16000;
        m_redZoneStart = 12000;
    }

    // 设置窗口属性
    setMinimumSize(200, 200);
    setMaximumSize(500, 500);

    // 确保小部件背景为黑色
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setPalette(pal);
    setAutoFillBackground(true);

    // 加载龙图腾图片并预处理缩放
    QImage dragonImage(":/long_logo.png");
    if (dragonImage.isNull()) {
        // 如果图片加载失败，创建一个红色圆形占位
        dragonImage = QImage(DRAGON_IMAGE_MAX_SIZE, DRAGON_IMAGE_MAX_SIZE, QImage::Format_ARGB32);
        dragonImage.fill(Qt::transparent);
        QPainter p(&dragonImage);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(Qt::red);
        p.drawEllipse(10, 10, DRAGON_IMAGE_MAX_SIZE-20, DRAGON_IMAGE_MAX_SIZE-20);
        p.end();
    } else {
        // 如果图片很大，进行缩放预处理
        if (dragonImage.width() > DRAGON_IMAGE_MAX_SIZE || dragonImage.height() > DRAGON_IMAGE_MAX_SIZE) {
            dragonImage = dragonImage.scaled(DRAGON_IMAGE_MAX_SIZE, DRAGON_IMAGE_MAX_SIZE,
                                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }
    dragonPixmap = QPixmap::fromImage(dragonImage);

    // 创建发光效果
    dragonGlowEffect = new QGraphicsDropShadowEffect(this);
    dragonGlowEffect->setBlurRadius(20);
    dragonGlowEffect->setColor(QColor(255, 50, 50));
    dragonGlowEffect->setOffset(0, 0);

    // 初始化雨滴
    initRaindrops();

    // 龙图腾定时器
    connect(&dragonTimer, &QTimer::timeout, this, [=] {
        if (showDragon) {
            // 淡入效果
            dragonOpacity = qMin(1.0, dragonOpacity + 0.05);

            // 脉动缩放效果
            qreal time = QDateTime::currentMSecsSinceEpoch() / 1000.0;
            dragonScale = DRAGON_SCALE_MIN + (DRAGON_SCALE_MAX - DRAGON_SCALE_MIN) * (1.0 + sin(time * 3.0)) / 2.0;

            // 发光效果脉动
            dragonGlowEffect->setBlurRadius(15 + 10 * sin(time * 5.0));

            // 闪烁效果 (5Hz)
            blinkCounter++;
            if (blinkCounter >= 4) { // 50ms * 4 = 200ms (5Hz)
                blinkState = !blinkState;
                blinkCounter = 0;
            }

            // 添加粒子
            if (particles.size() < PARTICLE_MAX_COUNT &&
                QRandomGenerator::global()->bounded(100) < 30) {

                Particle p;
                p.position = QPointF(0, 0);
                qreal angle = QRandomGenerator::global()->generateDouble() * 2 * M_PI;

                // 使用宏定义的粒子速度范围
                qreal speed = PARTICLE_SPEED_MIN +
                              QRandomGenerator::global()->generateDouble() *
                                  (PARTICLE_SPEED_MAX - PARTICLE_SPEED_MIN);

                p.velocity = QPointF(speed * cos(angle), speed * sin(angle));

                // 红色到金色的渐变
                int r = 255;
                int g = QRandomGenerator::global()->bounded(50, 150);
                int b = QRandomGenerator::global()->bounded(0, 50);
                p.color = QColor(r, g, b, 200);

                // 使用宏定义的粒子大小范围
                p.size = PARTICLE_SIZE_MIN +
                         QRandomGenerator::global()->generateDouble() *
                             (PARTICLE_SIZE_MAX - PARTICLE_SIZE_MIN);

                p.life = PARTICLE_LIFE_MIN + QRandomGenerator::global()->bounded(PARTICLE_LIFE_MAX - PARTICLE_LIFE_MIN);
                particles.append(p);
            }
        } else {
            // 淡出效果
            dragonOpacity = qMax(0.0, dragonOpacity - 0.05);
            blinkState = false;
        }

        // 更新粒子
        for (int i = 0; i < particles.size(); ) {
            particles[i].position += particles[i].velocity;
            particles[i].life -= 1;

            if (particles[i].life <= 0) {
                particles.removeAt(i);
            } else {
                i++;
            }
        }

        update();
    });
    dragonTimer.start(50); // 20fps

    // 初始化效果状态
    m_rainEffectEnabled = true;
    m_dragonEffectEnabled = true;
}

MeterWidget::~MeterWidget()
{
    delete dragonGlowEffect;
}

void MeterWidget::setValue(int value)
{
    static int oldValue ;
    m_currentValue = qBound(0, value, m_maxValue);

    // 使用宏定义的阈值检查是否需要显示龙图腾
    bool shouldShow = (m_type == RPM && m_currentValue > DRAGON_RPM_THRESHOLD);
    // 值变化或龙图腾状态变化时更新反射
    if (oldValue != m_currentValue) {
        m_reflectionDirty = true;
    }
    if (shouldShow != showDragon) {
        showDragon = shouldShow;
        if (showDragon) {
            blinkState = true; // 初始显示时瞳孔亮起
            m_reflectionDirty = true; // 标记镜像需要更新
            blinkCounter = 0;
            dragonOpacity = 0; // 从0开始淡入
        }
    }
    oldValue = m_currentValue; // 保存旧值
    update();
}

void MeterWidget::startSimulation()
{
    if (m_simulating) return;

    m_simulating = true;
    m_simulationTimer = new QTimer(this);

    connect(m_simulationTimer, &QTimer::timeout, [=](){
        if(m_mark == 0) {
            m_currentValue += (m_type == SPEED) ? 2 : 100;
            if(m_currentValue >= m_maxValue) m_mark = 1;
        } else {
            m_currentValue -= (m_type == SPEED) ? 2 : 100;
            if(m_currentValue <= 0) m_mark = 0;
        }

        // 使用宏定义的阈值检查是否需要显示龙图腾
        bool shouldShow = (m_type == RPM && m_currentValue > DRAGON_RPM_THRESHOLD);
        if (shouldShow != showDragon) {
            showDragon = shouldShow;
            if (showDragon) {
                blinkState = true; // 初始显示时瞳孔亮起
                blinkCounter = 0;
            }
        }

        m_reflectionDirty = true;
        update();
    });

    m_simulationTimer->start((m_type == SPEED) ? 50 : 30);
}


void MeterWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    initCanvas(painter);

    // 移动到中心点
    painter.translate(width() / 2, height() / 2);

    // 计算半径（取宽高的最小值）
    int radius = qMin(width(), height()) / 2 - 15; // 增加边距防止裁剪

    // 计算水面镜像位置（用于雨滴停止检测）
    const int centerY = height() / 2;
    const int reflectionY = centerY + radius * 0.7;  // 与水面镜像位置一致
    const int waterLevel = reflectionY - centerY;    // 在中心坐标系中的位置

    // 更新雨滴位置（传入水面位置）
    updateRaindrops(radius, waterLevel);

    // 绘制表盘
    drawMeter(painter, radius);

    // 绘制水迹（在表盘之上）
    drawWaterTrails(painter, radius);

    // 绘制水面镜像效果
    drawWaterReflection(painter, radius);

    // 绘制涟漪效果（在水面镜像之上）
    drawRipples(painter);

    // 绘制雨滴（在最上层）
    if (m_rainEffectEnabled) {
        drawRaindrops(painter, radius);
    }

    // 绘制龙图腾（在雨滴之上）
    if (m_dragonEffectEnabled && dragonOpacity > 0.01) {
        drawDragonEffect(painter);
    }
}

void MeterWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_reflectionDirty = true; // 尺寸变化时标记镜像需要更新
    m_lastBufferSize = 0; // 重置缓冲区大小
    initRaindrops(); // 重新初始化雨滴
}

void MeterWidget::initCanvas(QPainter &painter)
{
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // 使用纯黑色背景
    painter.fillRect(rect(), Qt::black);
}

void MeterWidget::drawMeter(QPainter &painter, int radius)
{
    // 外圈
    painter.setPen(QPen(Qt::white, 3));
    painter.drawEllipse(QPoint(0,0), radius / 5, radius / 5);

    // 刻度
    drawScale(painter, radius);

    // 指针
    float angle = m_startAngle + static_cast<float>(m_currentValue) / m_maxValue * m_angleRange;
    drawPointer(painter, static_cast<int>(radius * 0.8), angle);

    // 扇形
    drawSpeedPie(painter, radius);

    // 渐变内圈
    drawEllipseInnerShine(painter, radius / 3);

    // 黑色内圈
    drawEllipseInnerBlack(painter, radius / 4);

    // 数值显示
    drawValueDisplay(painter);

    // 红区警示
    drawRedZone(painter, radius);

    // 外圈光晕
    drawEllipseOutterShine(painter, static_cast<int>(radius + radius / 20.0));
}

void MeterWidget::drawScale(QPainter &painter, int radius)
{
    painter.save();
    painter.setPen(QPen(Qt::white, 3));
    painter.rotate(m_startAngle); // 旋转坐标轴

    int mainDivisions = (m_type == SPEED) ? 12 : 16; // 速度表12个主刻度，转速表16个
    int subDivisions = 5; // 每个主刻度4个子刻度
    float angleStep = m_angleRange / static_cast<float>(mainDivisions * subDivisions);

    for(int i = 0; i <= mainDivisions * subDivisions; i++) {
        bool isRedZone = false;

        if(i % subDivisions == 0) {
            // 主刻度
            if(m_type == RPM) {
                isRedZone = (i >= 12 * subDivisions); // 转速表12000转以上红区
            } else {
                isRedZone = (i >= 9 * subDivisions); // 速度表180km/h以上红区
            }

            painter.setPen(QPen(isRedZone ? Qt::red : Qt::white, 5));
            painter.drawLine(radius - 25, 0, radius - 5, 0);

            // 刻度标签
            if(i <= mainDivisions * subDivisions) {
                painter.save();
                painter.translate(radius - 45, 0);
                painter.rotate(-m_startAngle - i * angleStep);

                int value = (m_type == SPEED) ?
                                (i / subDivisions) * 20 :
                                (i / subDivisions) * 1000;

                painter.drawText(-25, -25, 50, 50, Qt::AlignCenter, QString::number(value));
                painter.restore();
            }
        } else {
            // 子刻度
            painter.setPen(QPen(Qt::white, 2));
            painter.drawLine(radius - 15, 0, radius - 5, 0);
        }
        painter.rotate(angleStep);
    }
    painter.restore();
}

void MeterWidget::drawPointer(QPainter &painter, int radius, float angle)
{
    painter.save();
    painter.rotate(angle);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);

    QPointF pointer[4] = {
        QPointF(0, 8),
        QPointF(radius - 15, 3),
        QPointF(radius - 5, 0),
        QPointF(radius - 15, -3)
    };
    painter.drawPolygon(pointer, 4);
    painter.restore();
}

void MeterWidget::drawValueDisplay(QPainter &painter)
{
    painter.setPen(Qt::white);

    QFont valueFont("Arial", 28, QFont::Bold);
    painter.setFont(valueFont);
    painter.drawText(QRect(-60, -60, 120, 70), Qt::AlignCenter, QString::number(m_currentValue));

    QString unit = (m_type == SPEED) ? "km/h" : "RPM";
    QFont unitFont("Arial", 18, QFont::Bold);
    painter.setFont(unitFont);
    painter.drawText(QRect(-60, -60, 120, 160), Qt::AlignCenter, unit);
}

void MeterWidget::drawRedZone(QPainter &painter, int radius)
{
    if(m_currentValue > m_redZoneStart) {
        float redStartAngle = m_startAngle + static_cast<float>(m_redZoneStart) / m_maxValue * m_angleRange;
        float redSpanAngle = static_cast<float>(m_currentValue - m_redZoneStart) / m_maxValue * m_angleRange;

        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 0, 0, 80));
        painter.drawPie(QRect(-radius, -radius, radius*2, radius*2),
                        static_cast<int>((360 - redStartAngle) * 16),
                        static_cast<int>(-redSpanAngle * 16));
    }
}

void MeterWidget::drawSpeedPie(QPainter &painter, int radius)
{
    // 计算当前值对应的角度
    float currentAngle = m_startAngle + static_cast<float>(m_currentValue) / m_maxValue * m_angleRange;
    float spanAngle = currentAngle - m_startAngle;

    // 绘制扇形
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(255, 0, 0, 66));
    painter.drawPie(QRect(-radius, -radius, radius*2, radius*2),
                    static_cast<int>((360 - m_startAngle) * 16),
                    static_cast<int>(-spanAngle * 16));
}

void MeterWidget::drawEllipseInnerShine(QPainter &painter, int radius)
{
    QRadialGradient radialGradient(0, 0, radius);
    radialGradient.setColorAt(0, QColor(255, 0, 0, 200));
    radialGradient.setColorAt(1, QColor(0, 0, 0, 100));
    painter.setBrush(radialGradient);
    painter.drawEllipse(QPoint(0, 0), radius, radius);
}

void MeterWidget::drawEllipseInnerBlack(QPainter &painter, int radius)
{
    painter.setBrush(Qt::black);
    painter.drawEllipse(QPoint(0, 0), radius, radius);
}

void MeterWidget::drawEllipseOutterShine(QPainter &painter, int radius)
{
    QRect rentangle(-radius, -radius, radius*2, radius*2);
    painter.setPen(Qt::NoPen);

    QRadialGradient radiaGradient(0, 0, radius);
    radiaGradient.setColorAt(1, QColor(255, 0, 0, 200));
    radiaGradient.setColorAt(0.97, QColor(255, 0, 0, 120));
    radiaGradient.setColorAt(0.9, QColor(255, 0, 0, 0));
    radiaGradient.setColorAt(0, QColor(255, 0, 0, 0));

    painter.setBrush(radiaGradient);
    float angle = 4.0f;
    painter.drawPie(rentangle, (360 - 150) * 16, static_cast<int>(-angle * 61 * 16));
}

void MeterWidget::drawWaterReflection(QPainter &painter, int radius)
{
    // 如果半径太小，不绘制镜像
    if (radius < 30) {
        return;
    }

    // 计算镜像位置（更靠近仪表）
    const int reflectionY = radius - 100; // 减少到5像素间距
    const int maxReflectionHeight = height() / 2 - reflectionY - 5; // 确保不超过窗口底部

    // 如果空间不足，不绘制镜像
    if (maxReflectionHeight <= 10) {
        return;
    }

    // 计算镜像高度（动态适应可用空间）
    const int reflectionHeight = qMin(static_cast<int>(radius * 0.4), maxReflectionHeight);

    // 检查是否需要更新镜像缓冲区
    const int bufferSize = radius * 2;
    if (m_reflectionDirty || bufferSize != m_lastBufferSize) {
        // 创建镜像缓冲区
        m_reflectionBuffer = QImage(bufferSize, bufferSize, QImage::Format_ARGB32_Premultiplied);
        m_reflectionBuffer.fill(Qt::transparent);

        // 在缓冲区上绘制仪表
        QPainter bufferPainter(&m_reflectionBuffer);
        bufferPainter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        bufferPainter.translate(bufferSize / 2, bufferSize / 2);

        // 仅绘制需要镜像的部分
        drawEllipseOutterShine(bufferPainter, static_cast<int>(radius + radius / 20.0));
        drawSpeedPie(bufferPainter, radius);
        drawRedZone(bufferPainter, radius);
        drawScale(bufferPainter, radius);
        drawPointer(bufferPainter, static_cast<int>(radius * 0.8),
                    m_startAngle + static_cast<float>(m_currentValue) / m_maxValue * m_angleRange);

        bufferPainter.end();

        // 垂直翻转图像
        m_reflectionBuffer = m_reflectionBuffer.mirrored(false, true);

        // 添加渐变透明效果
        QLinearGradient alphaGradient(0, 0, 0, m_reflectionBuffer.height());
        alphaGradient.setColorAt(0.0, QColor(0, 0, 0, 180));
        alphaGradient.setColorAt(0.3, QColor(0, 0, 0, 120));
        alphaGradient.setColorAt(1.0, Qt::transparent);

        QPainter maskPainter(&m_reflectionBuffer);
        maskPainter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        maskPainter.fillRect(m_reflectionBuffer.rect(), alphaGradient);
        maskPainter.end();

        m_reflectionDirty = false;
        m_lastBufferSize = bufferSize;
    }

    // 绘制水面镜像效果
    if (!m_reflectionBuffer.isNull()) {
        painter.save();

        // 计算缩放比例
        qreal scale = static_cast<qreal>(reflectionHeight) / m_reflectionBuffer.height();

        // 绘制镜像（带缩放）
        painter.translate(0, reflectionY);
        painter.scale(1.0, scale);
        painter.drawImage(-radius, 0, m_reflectionBuffer);


        // 添加水光效果
        QLinearGradient waterGlow(0, 0, 0, reflectionHeight);
        waterGlow.setColorAt(0.0, QColor(100, 150, 255, 30));
        waterGlow.setColorAt(0.5, QColor(100, 150, 255, 10));
        waterGlow.setColorAt(1.0, Qt::transparent);

        painter.setPen(Qt::NoPen);
        painter.setBrush(waterGlow);
        painter.drawRect(-radius, 0, radius * 2, reflectionHeight);

        painter.restore();
    }
}
#if 0
void MeterWidget::initRaindrops()
{
    m_raindrops.clear();
    m_waterTrails.clear();
    m_ripples.clear();

    // 创建雨滴（全屏范围）
    for (int i = 0; i < 13; ++i) {
        Raindrop drop;
        drop.position = QPointF(
            QRandomGenerator::global()->bounded(-width(), width()),  // X: -width 到 width
            QRandomGenerator::global()->bounded(-height(), 0)        // Y: -height 到 0（从顶部开始）
            );

        // 倾斜60度 (π/3弧度) 的速度向量
        qreal angle = M_PI / 3.0; // 60度
        qreal speed = RAINDROP_SPEED_MIN +
                      QRandomGenerator::global()->generateDouble() *
                          (RAINDROP_SPEED_MAX - RAINDROP_SPEED_MIN);

        drop.velocity = QVector2D(
            speed * sin(angle),  // X方向速度
            speed * cos(angle)   // Y方向速度
            );

        drop.size = RAINDROP_SIZE_MIN +
                    QRandomGenerator::global()->generateDouble() *
                        (RAINDROP_SIZE_MAX - RAINDROP_SIZE_MIN);

        drop.alpha = QRandomGenerator::global()->bounded(180, 250);  // 透明度 (180 到 250)
        drop.trailLength = QRandomGenerator::global()->bounded(5, 15); // 轨迹长度 (5 到 15)
        drop.active = true;
        drop.splashTimer = 0;
        m_raindrops.append(drop);
    }
}
#else
void MeterWidget::initRaindrops()
{
    m_raindrops.clear();
    m_waterTrails.clear();
    m_ripples.clear();

    // 创建初始雨滴
    for (int i = 0; i < 13; ++i) {
        Raindrop drop;
        resetRaindrop(drop);
        m_raindrops.append(drop);
    }
}
#endif
void MeterWidget::resetRaindrop(Raindrop &drop)
{
    // 使用整数范围避免重载歧义
    int rangeX = static_cast<int>(width() * 1.6);
    int rangeY = static_cast<int>(height() * 1.0);
    // 生成随机位置
    qreal x = static_cast<qreal>(QRandomGenerator::global()->bounded(rangeX)) - width() * 0.8;
    qreal y = static_cast<qreal>(QRandomGenerator::global()->bounded(rangeY)) - height() * 1.5;

    drop.position = QPointF(x, y);

    // 倾斜60度 (π/3弧度) 的速度向量
    qreal angle = M_PI / 9; // 60度
    qreal speed = RAINDROP_SPEED_MIN +
                  QRandomGenerator::global()->generateDouble() *
                      (RAINDROP_SPEED_MAX - RAINDROP_SPEED_MIN);

    drop.velocity = QVector2D(
        speed * sin(angle),  // X方向速度
        speed * cos(angle)   // Y方向速度
        );

    drop.size = RAINDROP_SIZE_MIN +
                QRandomGenerator::global()->generateDouble() *
                    (RAINDROP_SIZE_MAX - RAINDROP_SIZE_MIN);

    drop.alpha = QRandomGenerator::global()->bounded(180, 250);  // 透明度 (180 到 250)
    drop.trailLength = QRandomGenerator::global()->bounded(5, 15); // 轨迹长度 (5 到 15)
    drop.active = true;
    drop.splashTimer = 0;
    drop.inactiveTimer = 0;
}
#if 0
void MeterWidget::updateRaindrops(int radius, int waterLevel)
{
    for (Raindrop &drop : m_raindrops) {
        if (!drop.active) continue;

        // 保存旧位置用于轨迹
        QPointF oldPos = drop.position;

        // 更新雨滴位置
        drop.position += drop.velocity.toPointF();

        // 检查雨滴是否落在水面镜像上
        if (drop.position.y() >= waterLevel) {
            // 雨滴接触水面，停止运动
            drop.position.setY(waterLevel);
            drop.active = false;

            // 创建涟漪效果
            RippleEffect ripple;
            ripple.center = drop.position;
            ripple.radius = drop.size * 2;
            ripple.maxRadius = drop.size * 8;
            ripple.alpha = 180;
            ripple.life = 30;
            m_ripples.append(ripple);

            // 创建水迹效果
            createSplashEffect(drop.position, drop.size * 1.5);
        }
        // 如果雨滴移出屏幕底部，重置位置
        else if (drop.position.y() > height()) {
            drop.position = QPointF(
                QRandomGenerator::global()->bounded(-width(), width()),
                QRandomGenerator::global()->bounded(-100 - height(), -height())  // 从顶部重新开始
                );
            drop.velocity = QVector2D(
                drop.velocity.x(),  // 保持原有X方向速度
                RAINDROP_SPEED_MIN +
                    QRandomGenerator::global()->generateDouble() *
                        (RAINDROP_SPEED_MAX - RAINDROP_SPEED_MIN)  // 重置Y方向速度
                );
            drop.splashTimer = 0;
            drop.active = true;
        }

        // 检查雨滴是否落在仪表上
        QPointF center(0, 0);
        qreal distance = QLineF(center, drop.position).length();
        if (distance < radius * 1.1) { // 在仪表范围内
            // 增加雨滴下落速度（模拟重力加速度）
            drop.velocity.setY(drop.velocity.y() + 0.1);

            // 增加水迹效果计时器
            if (drop.splashTimer < 5) {
                drop.splashTimer++;

                // 随机创建水迹
                if (QRandomGenerator::global()->bounded(10) == 0) {
                    createSplashEffect(drop.position, drop.size * 1.5);
                }
            }
        }
    }

    // 更新水迹效果
    for (int i = 0; i < m_waterTrails.size(); ) {
        WaterTrail &trail = m_waterTrails[i];
        trail.life--;
        trail.alpha -= 1.5;
        trail.size += 0.1;

        if (trail.life <= 0 || trail.alpha <= 0) {
            m_waterTrails.removeAt(i);
        } else {
            i++;
        }
    }

    // 更新涟漪效果
    for (int i = 0; i < m_ripples.size(); ) {
        RippleEffect &ripple = m_ripples[i];
        ripple.radius += 0.8;
        ripple.alpha -= 4;

        if (ripple.radius > ripple.maxRadius || ripple.alpha <= 0) {
            m_ripples.removeAt(i);
        } else {
            i++;
        }
    }
}
#else
void MeterWidget::updateRaindrops(int radius, int waterLevel)
{
    // 生成新雨滴（控制最大数量）
    if (m_raindrops.size() < MAX_RAINDROPS &&
        QRandomGenerator::global()->bounded(100) < RAINDROP_SPAWN_CHANCE) {
        Raindrop newDrop;
        resetRaindrop(newDrop);
        m_raindrops.append(newDrop);
    }

    for (int i = 0; i < m_raindrops.size(); i++) {
        Raindrop &drop = m_raindrops[i];

        if (!drop.active) {
            // 不活跃的雨滴：减少计时器，计时器结束后重置
            drop.inactiveTimer--;
            if (drop.inactiveTimer <= 0) {
                resetRaindrop(drop);
            }
            continue;
        }

        // 保存旧位置用于轨迹
        QPointF oldPos = drop.position;

        // 更新雨滴位置
        drop.position += drop.velocity.toPointF();

        // 检查雨滴是否落在水面镜像上
        if (drop.position.y() >= waterLevel) {
            // 雨滴接触水面，停止运动
            drop.position.setY(waterLevel);
            drop.active = false;
            drop.inactiveTimer = RAINDROP_RESET_DELAY; // 设置重置延迟

            // 创建涟漪效果
            RippleEffect ripple;
            ripple.center = drop.position;
            ripple.radius = drop.size * 2;
            ripple.maxRadius = drop.size * 8;
            ripple.alpha = 180;
            ripple.life = 30;
            m_ripples.append(ripple);

            // 创建水迹效果
            createSplashEffect(drop.position, drop.size * 1.5);
        }
        // 检查雨滴是否移出屏幕
        else if (drop.position.y() > height() * 1.5 ||
                 drop.position.x() < -width() * 1.5 ||
                 drop.position.x() > width() * 1.5) {
            // 移出屏幕，立即重置
            resetRaindrop(drop);
        }

        // 检查雨滴是否落在仪表上
        QPointF center(0, 0);
        qreal distance = QLineF(center, drop.position).length();
        if (distance < radius * 1.1) { // 在仪表范围内
            // 增加雨滴下落速度（模拟重力加速度）
            drop.velocity.setY(drop.velocity.y() + 0.1);

            // 增加水迹效果计时器
            if (drop.splashTimer < 5) {
                drop.splashTimer++;

                // 随机创建水迹
                if (QRandomGenerator::global()->bounded(10) == 0) {
                    createSplashEffect(drop.position, drop.size * 1.5);
                }
            }
        }
    }

    // 更新水迹效果
    for (int i = 0; i < m_waterTrails.size(); ) {
        WaterTrail &trail = m_waterTrails[i];
        trail.life--;
        trail.alpha -= 1.5;
        trail.size += 0.1;

        if (trail.life <= 0 || trail.alpha <= 0) {
            m_waterTrails.removeAt(i);
        } else {
            i++;
        }
    }

    // 更新涟漪效果
    for (int i = 0; i < m_ripples.size(); ) {
        RippleEffect &ripple = m_ripples[i];
        ripple.radius += 0.8;
        ripple.alpha -= 4;

        if (ripple.radius > ripple.maxRadius || ripple.alpha <= 0) {
            m_ripples.removeAt(i);
        } else {
            i++;
        }
    }
}
#endif
void MeterWidget::createSplashEffect(const QPointF& position, qreal size)
{
    WaterTrail trail;
    trail.position = position;
    trail.size = size;
    trail.alpha = 220;  // 初始透明度
    trail.life = 30;    // 生命周期
    m_waterTrails.append(trail);
}

void MeterWidget::drawRaindrops(QPainter &painter, int radius)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);

    for (const Raindrop &drop : m_raindrops) {
        if (!drop.active) continue;

        // 计算雨滴当前位置
        QPointF currentPos = drop.position;

        // 设置雨滴颜色（白色透明带高光）
        QColor dropColor(255, 255, 255, static_cast<int>(drop.alpha));
        QColor highlightColor(255, 255, 255, static_cast<int>(drop.alpha * 0.8));

        // 绘制雨滴轨迹
        QPointF startPos = currentPos - drop.velocity.toPointF() * drop.trailLength;
        QLinearGradient trailGrad(startPos, currentPos);
        trailGrad.setColorAt(0.0, QColor(255, 255, 255, 50));
        trailGrad.setColorAt(1.0, dropColor);

        painter.setPen(QPen(trailGrad, 1.0));
        painter.drawLine(startPos, currentPos);

        // 绘制雨滴主体（椭圆形状）
        painter.setPen(Qt::NoPen);

        // 雨滴主体（白色透明）
        QRadialGradient dropGrad(currentPos, drop.size);
        dropGrad.setColorAt(0.0, highlightColor);
        dropGrad.setColorAt(0.7, dropColor);
        dropGrad.setColorAt(1.0, QColor(255, 255, 255, 0));

        painter.setBrush(dropGrad);
        painter.drawEllipse(currentPos, drop.size, drop.size * 1.5);

        // 绘制高光（顶部小圆）
        painter.setBrush(highlightColor);
        painter.drawEllipse(currentPos - QPointF(0, drop.size * 0.3),
                            drop.size * 0.4, drop.size * 0.4);
    }

    painter.restore();
}

void MeterWidget::drawWaterTrails(QPainter &painter, int radius)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);

    for (const WaterTrail &trail : m_waterTrails) {
        // 设置水迹颜色（白色透明）
        QColor trailColor(255, 255, 255, static_cast<int>(trail.alpha));

        // 绘制水迹（不规则形状）
        QPainterPath path;

        // 主水滴
        path.addEllipse(trail.position, trail.size, trail.size * 0.6);

        // 飞溅效果
        for (int i = 0; i < 3; i++) {
            qreal angle = QRandomGenerator::global()->bounded(360.0) * M_PI / 180.0;
            qreal distance = trail.size * 0.5 + QRandomGenerator::global()->bounded(trail.size * 0.5);
            QPointF splashPos = trail.position + QPointF(
                                    cos(angle) * distance,
                                    sin(angle) * distance
                                    );
            path.addEllipse(splashPos, trail.size * 0.3, trail.size * 0.2);
        }

        // 绘制水迹
        painter.setPen(Qt::NoPen);
        painter.setBrush(trailColor);
        painter.drawPath(path);
    }

    painter.restore();
}

void MeterWidget::drawRipples(QPainter &painter)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);

    for (const RippleEffect &ripple : m_ripples) {
        // 设置涟漪颜色（白色透明）
        QColor rippleColor(255, 255, 255, static_cast<int>(ripple.alpha));

        // 绘制涟漪（多个同心圆）
        painter.setPen(QPen(rippleColor, 1.0));
        painter.setBrush(Qt::NoBrush);

        // 主涟漪
        painter.drawEllipse(ripple.center, ripple.radius, ripple.radius);

        // 次涟漪（稍小）
        if (ripple.radius > 5) {
            painter.drawEllipse(ripple.center, ripple.radius - 3, ripple.radius - 3);
        }
    }

    painter.restore();
}

void MeterWidget::drawDragonEffect(QPainter &painter)
{
    painter.save();

    // 设置透明度
    painter.setOpacity(dragonOpacity);

    // 获取中心点
    QPointF center(0, 0);

    // 绘制粒子效果
    painter.setPen(Qt::NoPen);
    for (const Particle &p : particles) {
        qreal alpha = p.life / 50.0 * 200; // 根据生命周期计算透明度
        QColor color = p.color;
        color.setAlpha(alpha * dragonOpacity);

        QRadialGradient grad(p.position, p.size);
        grad.setColorAt(0.0, color);
        grad.setColorAt(1.0, Qt::transparent);

        painter.setBrush(grad);
        painter.drawEllipse(p.position, p.size, p.size);
    }

    // 绘制发光背景（脉动效果）
    // QRadialGradient haloGrad(center, width()/3);
    // haloGrad.setColorAt(0.0, QColor(255, 50, 50, static_cast<int>(dragonOpacity * 200 * (0.8 + 0.2 * sin(QDateTime::currentMSecsSinceEpoch() / 200.0)))));
    // haloGrad.setColorAt(0.7, QColor(180, 10, 10, static_cast<int>(dragonOpacity * 150)));
    // haloGrad.setColorAt(1.0, QColor(120, 0, 0, 0));
    // painter.setPen(Qt::NoPen);
    // painter.setBrush(haloGrad);
    // painter.drawEllipse(center, width()/4, width()/4);

    // 计算仪表盘半径
    int radius = qMin(width(), height()) / 2 - 15;

    // 计算龙图腾尺寸（基于仪表盘半径和比例系数）
    qreal dragonSize = radius * DRAGON_SIZE_RATIO;

    // 计算图片尺寸（保持宽高比）
    qreal aspectRatio = static_cast<qreal>(dragonPixmap.width()) / dragonPixmap.height();
    qreal scaledWidth, scaledHeight;

    if (aspectRatio > 1.0) {
        // 宽大于高
        scaledWidth = dragonSize;
        scaledHeight = scaledWidth / aspectRatio;
    } else {
        // 高大于宽
        scaledHeight = dragonSize;
        scaledWidth = scaledHeight * aspectRatio;
    }

    // 应用缩放因子
    scaledWidth *= dragonScale;
    scaledHeight *= dragonScale;

    // 创建目标矩形（居中）
    QRectF targetRect(-scaledWidth/2, -scaledHeight/2, scaledWidth, scaledHeight);

    // 绘制龙图腾图片
    painter.drawPixmap(targetRect, dragonPixmap, dragonPixmap.rect());

    // 如果处于闪烁状态，绘制高光效果
    if (blinkState) {
        painter.setPen(Qt::NoPen);
        QRadialGradient highlightGrad(center, scaledWidth/2);
        highlightGrad.setColorAt(0.0, QColor(255, 255, 255, 150));
        highlightGrad.setColorAt(1.0, Qt::transparent);
        painter.setBrush(highlightGrad);
        painter.drawEllipse(targetRect);
    }

    painter.restore();
}


void MeterWidget::setRainEffectEnabled(bool enabled)
{
    m_rainEffectEnabled = enabled;
    if (!enabled) {
        // 清除所有雨滴效果
        m_raindrops.clear();
        m_waterTrails.clear();
        m_ripples.clear();
    }
    update();
}

void MeterWidget::setDragonEffectEnabled(bool enabled)
{
    m_dragonEffectEnabled = enabled;
    if (!enabled) {
        showDragon = false;
        dragonOpacity = 0.0;
    }
    update();
}

