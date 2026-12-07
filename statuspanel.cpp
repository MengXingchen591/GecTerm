#include "statuspanel.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

StatusPanel::StatusPanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("statusPanel"));
    setFixedWidth(300);   // 与代码速查同宽，右侧栏整齐

    auto *title = new QLabel(QStringLiteral("🔧 板子状态"));
    title->setStyleSheet(QStringLiteral(
        "font-weight:bold; color:#00E4B4; background:transparent;"));

    static const char *names[6] = { "连接", "内存", "磁盘 /", "负载", "进程", "运行时间" };
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);
    for (int i = 0; i < 6; ++i) {
        auto *n = new QLabel(QString::fromUtf8(names[i]));
        n->setStyleSheet(QStringLiteral("color:#a8a8b2; background:transparent;"));
        m_values[i] = new QLabel(QStringLiteral("—"));
        m_values[i]->setStyleSheet(QStringLiteral("color:#e8e8e8; background:transparent;"));
        m_values[i]->setWordWrap(true);
        m_values[i]->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(n, i, 0, Qt::AlignTop);
        grid->addWidget(m_values[i], i, 1);
    }
    grid->setColumnStretch(1, 1);

    m_refreshBtn = new QPushButton(QStringLiteral("刷新状态"));
    m_refreshBtn->setToolTip(QStringLiteral("读取板子内存/磁盘/负载（会短暂占用串口，约 0.5 秒）"));
    m_autoChk = new QCheckBox(QStringLiteral("自动(10s)"));
    m_autoChk->setToolTip(QStringLiteral("每 10 秒自动刷新一次（默认关，避免和你敲命令抢串口）"));

    m_hint = new QLabel(QStringLiteral("点“刷新状态”读取板子信息"));
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color:#8a8a94; font-size:11px; background:transparent;"));

    auto *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->addWidget(m_refreshBtn);
    btnRow->addWidget(m_autoChk);
    btnRow->addStretch();

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(8);
    lay->addWidget(title);
    lay->addLayout(grid);
    lay->addLayout(btnRow);
    lay->addWidget(m_hint);
    lay->addStretch(1);

    setStyleSheet(QStringLiteral(
        "#statusPanel { background: rgba(24,25,31,165);"
        "  border:1px solid rgba(255,255,255,26); border-radius:10px; }"
        "QPushButton { background: rgba(255,255,255,20); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,30); border-radius:6px; padding:4px 10px; }"
        "QPushButton:hover { background: rgba(255,255,255,38); }"
        "QPushButton:disabled { color:#777; }"
        "QCheckBox { color:#d6d6d6; background:transparent; }"));

    connect(m_refreshBtn, &QPushButton::clicked, this, &StatusPanel::refreshRequested);
    connect(m_autoChk, &QCheckBox::toggled, this, &StatusPanel::autoRefreshChanged);

    setConnected(false);
}

void StatusPanel::setLine(int row, const QString &value)
{
    if (row >= 0 && row < 6 && m_values[row])
        m_values[row]->setText(value);
}

void StatusPanel::setHint(const QString &hint)
{
    m_hint->setText(hint);
}

void StatusPanel::setConnected(bool on)
{
    m_refreshBtn->setEnabled(on);
    if (!on && m_autoChk->isChecked())
        m_autoChk->setChecked(false);   // 断开时自动取消勾选（会触发 autoRefreshChanged(false)）
}
