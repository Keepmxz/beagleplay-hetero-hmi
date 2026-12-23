#include "sensorpage.h"

#include <QGridLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QFont>
#include <QColor>

SensorPage::SensorPage(QWidget *parent)
    : QWidget(parent)
{
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 15, 20, 15);
    root->setSpacing(10);

    // 标题行
    QLabel *title = new QLabel(QStringLiteral("M4 传感器数据  /  /dev/ttyRPMSG0"), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(20);
    titleFont.setBold(true);
    title->setFont(titleFont);
    title->setStyleSheet(QStringLiteral("color: #00d0ff;"));
    root->addWidget(title, 0, Qt::AlignLeft);

    m_statusLabel = new QLabel(QStringLiteral("等待数据..."), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #888888;"));
    root->addWidget(m_statusLabel, 0, Qt::AlignLeft);

    // 传感器卡片网格
    m_grid = new QGridLayout();
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(14);
    m_grid->setColumnStretch(0, 1);
    m_grid->setColumnStretch(1, 1);
    root->addLayout(m_grid, 1);

    // 底部原始行显示
    m_rawLabel = new QLabel(QStringLiteral(""), this);
    m_rawLabel->setStyleSheet(QStringLiteral("color: #666666;"));
    m_rawLabel->setWordWrap(true);
    root->addWidget(m_rawLabel);

    // 预建 4 个常见传感器卡片，布局稳定
    ensureCard(QStringLiteral("bmp280"), QStringLiteral("0x76"));
    ensureCard(QStringLiteral("sht30"), QStringLiteral("0x44"));
    ensureCard(QStringLiteral("opt3001"), QStringLiteral("0x45"));
    ensureCard(QStringLiteral("hdc1080"), QStringLiteral("0x40"));
}

QWidget *SensorPage::createSensorCard(const QString &name, const QString &addr)
{
    QWidget *card = new QWidget(this);
    card->setAutoFillBackground(true);
    QPalette pal = card->palette();
    pal.setColor(QPalette::Window, QColor(18, 22, 32));
    card->setPalette(pal);
    card->setStyleSheet(QStringLiteral(
        "QWidget { border: 1px solid #2a3a4a; border-radius: 10px; }"));

    QVBoxLayout *layout = new QVBoxLayout(card);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(6);

    QLabel *head = new QLabel(QString::fromLatin1("%1 (%2)")
                                  .arg(name.toUpper(), addr), card);
    QFont headFont = head->font();
    headFont.setPointSize(15);
    headFont.setBold(true);
    head->setFont(headFont);
    head->setStyleSheet(QStringLiteral("color: #ffc040; border: none;"));
    layout->addWidget(head);

    return card;
}

void SensorPage::ensureCard(const QString &name, const QString &addr)
{
    const QString key = name + QLatin1Char('@') + addr;
    if (m_cards.contains(key)) return;

    QWidget *card = createSensorCard(name, addr);
    QVBoxLayout *layout = qobject_cast<QVBoxLayout *>(card->layout());

    Card entry;
    entry.widget = card;

    // 为每个已知通道建立标签
    struct ChannelDef { const char *key; const char *label; };
    static const ChannelDef defs[] = {
        {"temp",  "温度"},
        {"press", "气压"},
        {"hum",   "湿度"},
        {"light", "光照"},
    };

    for (const auto &def : defs) {
        QLabel *valueLabel = new QLabel(QStringLiteral("--"), card);
        QFont f = valueLabel->font();
        f.setPointSize(14);
        valueLabel->setFont(f);
        valueLabel->setStyleSheet(QStringLiteral("color: #e0e0e0; border: none;"));
        layout->addWidget(valueLabel);
        entry.valueLabels.insert(QString::fromLatin1(def.key), valueLabel);
    }

    m_grid->addWidget(card, m_cardCount / 2, m_cardCount % 2);
    m_cardCount++;
    m_cards.insert(key, entry);
}

void SensorPage::updateDevices(const QMap<QString, SensorDevice> &devices)
{
    for (auto it = devices.constBegin(); it != devices.constEnd(); ++it) {
        const SensorDevice &dev = it.value();
        ensureCard(dev.name, dev.addr);

        const QString key = dev.name + QLatin1Char('@') + dev.addr;
        Card &card = m_cards[key];

        struct ChannelDef { const char *key; const char *label; };
        static const ChannelDef defs[] = {
            {"temp",  "温度"},
            {"press", "气压"},
            {"hum",   "湿度"},
            {"light", "光照"},
        };

        for (const auto &def : defs) {
            QLabel *label = card.valueLabels.value(QString::fromLatin1(def.key), nullptr);
            if (!label) continue;

            const QString chKey = QString::fromLatin1(def.key);
            if (dev.channels.contains(chKey)) {
                const SensorChannel &ch = dev.channels.value(chKey);
                label->setText(QString::fromLatin1("%1: %2 %3")
                                   .arg(QString::fromUtf8(def.label))
                                   .arg(ch.value, 0, 'f', 2)
                                   .arg(ch.unit));
            } else {
                label->setText(QStringLiteral("%1: --").arg(QString::fromUtf8(def.label)));
            }
        }
    }
}

void SensorPage::setStatus(const QString &status)
{
    m_statusLabel->setText(status);
}

void SensorPage::setRawLine(const QString &line)
{
    m_rawLabel->setText(line);
}
