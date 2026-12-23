#include "ethercatpage.h"

#include <QGridLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QPalette>
#include <QFont>
#include <QColor>

EthercatPage::EthercatPage(EthercatController *controller, QWidget *parent)
    : QWidget(parent),
      m_controller(controller)
{
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 15, 20, 15);
    root->setSpacing(10);

    QLabel *title = new QLabel(QStringLiteral("EtherCAT 从站 IO 控制（2DO / 2DI）"), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(20);
    titleFont.setBold(true);
    title->setFont(titleFont);
    title->setStyleSheet(QStringLiteral("color: #00d0ff;"));
    root->addWidget(title, 0, Qt::AlignLeft);

    m_statusLabel = new QLabel(QStringLiteral("等待连接..."), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #888888;"));
    root->addWidget(m_statusLabel, 0, Qt::AlignLeft);

    m_slaveLabel = new QLabel(QStringLiteral(""), this);
    m_slaveLabel->setStyleSheet(QStringLiteral("color: #ffc040;"));
    root->addWidget(m_slaveLabel, 0, Qt::AlignLeft);

    // ==== 数字输出 DO ====
    QLabel *doTitle = new QLabel(QStringLiteral("数字输出 DO（0x7000:1 / :2，点击开关）"), this);
    doTitle->setStyleSheet(QStringLiteral("color: #aaaaaa;"));
    root->addWidget(doTitle, 0, Qt::AlignLeft);

    QGridLayout *doGrid = new QGridLayout();
    doGrid->setSpacing(8);
    for (int i = 0; i < EthercatController::DO_COUNT; ++i) {
        QPushButton *btn = new QPushButton(QStringLiteral("DO%1  OFF").arg(i + 1), this);
        btn->setCheckable(true);
        btn->setMinimumHeight(44);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { border: 1px solid #2a3a4a; border-radius: 6px;"
            " background: #14161c; color: #666666; font-size: 14px; }"
            "QPushButton:checked { background: #1e7a3a; color: #ffffff;"
            " border: 1px solid #35d06a; }"));
        doGrid->addWidget(btn, i / 4, i % 4);
        m_doButtons.append(btn);

        connect(btn, &QPushButton::toggled, this, [this, i](bool on) {
            if (m_controller) m_controller->setDo(i, on);
            m_doButtons[i]->setText(QStringLiteral("DO%1  %2").arg(i + 1)
                                        .arg(on ? QStringLiteral("ON") : QStringLiteral("OFF")));
        });
    }
    root->addLayout(doGrid);

    // ==== 数字输入 DI ====
    QLabel *diTitle = new QLabel(QStringLiteral("数字输入 DI（0x6000:1 / :2，实时状态）"), this);
    diTitle->setStyleSheet(QStringLiteral("color: #aaaaaa;"));
    root->addWidget(diTitle, 0, Qt::AlignLeft);

    QGridLayout *diGrid = new QGridLayout();
    diGrid->setSpacing(8);
    for (int i = 0; i < EthercatController::DI_COUNT; ++i) {
        QLabel *lbl = new QLabel(QStringLiteral("● DI%1  OFF").arg(i + 1), this);
        lbl->setMinimumHeight(40);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral(
            "border: 1px solid #2a3a4a; border-radius: 6px;"
            " background: #14161c; color: #666666; font-size: 14px;"));
        diGrid->addWidget(lbl, i / 4, i % 4);
        m_diLabels.append(lbl);
    }
    root->addLayout(diGrid);

    root->addStretch(1);

    m_rawLabel = new QLabel(QStringLiteral(""), this);
    m_rawLabel->setStyleSheet(QStringLiteral("color: #666666;"));
    root->addWidget(m_rawLabel);

    // 连接控制器信号
    if (m_controller) {
        connect(m_controller, &EthercatController::doUpdated, this, &EthercatPage::onDoUpdated);
        connect(m_controller, &EthercatController::diUpdated, this, &EthercatPage::onDiUpdated);
        connect(m_controller, &EthercatController::statusChanged, this, &EthercatPage::onStatusChanged);
        connect(m_controller, &EthercatController::slaveInfoChanged, this, &EthercatPage::onSlaveInfoChanged);
        connect(m_controller, &EthercatController::rawLine, this, &EthercatPage::onRawLine);
    }
}

void EthercatPage::onDoUpdated(int index, bool on)
{
    if (index < 0 || index >= m_doButtons.size()) return;
    QPushButton *btn = m_doButtons[index];
    btn->blockSignals(true);
    btn->setChecked(on);
    btn->setText(QStringLiteral("DO%1  %2").arg(index + 1)
                     .arg(on ? QStringLiteral("ON") : QStringLiteral("OFF")));
    btn->blockSignals(false);
}

void EthercatPage::onDiUpdated(int index, bool on)
{
    if (index < 0 || index >= m_diLabels.size()) return;
    QLabel *lbl = m_diLabels[index];
    lbl->setText(QStringLiteral("● DI%1  %2").arg(index + 1)
                     .arg(on ? QStringLiteral("ON") : QStringLiteral("OFF")));
    if (on) {
        lbl->setStyleSheet(QStringLiteral(
            "border: 1px solid #35d06a; border-radius: 6px;"
            " background: #1e7a3a; color: #ffffff; font-size: 14px;"));
    } else {
        lbl->setStyleSheet(QStringLiteral(
            "border: 1px solid #2a3a4a; border-radius: 6px;"
            " background: #14161c; color: #666666; font-size: 14px;"));
    }
}

void EthercatPage::onStatusChanged(const QString &status)
{
    m_statusLabel->setText(status);
}

void EthercatPage::onSlaveInfoChanged(const QString &info)
{
    m_slaveLabel->setText(info);
}

void EthercatPage::onRawLine(const QString &line)
{
    m_rawLabel->setText(line);
}
