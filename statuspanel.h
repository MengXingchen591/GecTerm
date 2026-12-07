#pragma once
// 上半区「板子状态」面板：显示开发板的内存/磁盘/负载/进程/运行时间
// 数据由 MainWindow 通过串口静默采集后喂进来（不污染终端）
#include <QWidget>

class QLabel;
class QPushButton;
class QCheckBox;

class StatusPanel : public QWidget
{
    Q_OBJECT
public:
    explicit StatusPanel(QWidget *parent = nullptr);

    // row: 0=连接 1=内存 2=磁盘 3=负载 4=进程 5=运行时间
    void setLine(int row, const QString &value);
    void setHint(const QString &hint);
    void setConnected(bool on);          // 未连接时禁用刷新、取消自动

signals:
    void refreshRequested();             // 点了“刷新状态”
    void autoRefreshChanged(bool on);    // 勾/取消“自动(10s)”

private:
    QLabel *m_values[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    QLabel *m_hint = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QCheckBox *m_autoChk = nullptr;
};
