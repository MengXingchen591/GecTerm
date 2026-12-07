#pragma once
// 右侧代码速查侧边栏：卡片式列表，每张卡 = 代码 + 解释
// 数据存 exe 旁 code_snippets.json，支持添加/编辑/删除/复制
// 两路过滤：① 搜索框（手敲关键词）② 终端输入联想（setFilter）
#include <QWidget>
#include <QVector>

class QVBoxLayout;
class QLabel;
class QLineEdit;

struct CodeEntry {
    QString title;   // 与 code 相同（历史字段：供去重/兼容老数据，UI 不再单独展示）
    QString desc;    // 白话解释
    QString code;    // 命令/代码本体：卡片显示 + 复制都用它
};

class CodeSidePanel : public QWidget
{
    Q_OBJECT
public:
    explicit CodeSidePanel(QWidget *parent = nullptr);
    void setFilter(const QString &word);   // 跟随终端输入联想过滤（空=显示全部）

signals:
    void focusTerminalRequested();         // 搜索框按 Esc/回车后，把焦点还给终端

private slots:
    void addEntry();
    void editEntry();
    void deleteEntry();
    void copyCode();

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void loadFromFile();
    void saveToFile();
    void seedDefaults();
    void rebuildCards();                  // 按当前过滤词重建卡片列表
    void applySelection();                // 高亮当前选中卡片
    bool editDialog(CodeEntry &entry, bool isNew);
    QString effectiveFilter() const;      // 搜索框优先，其次终端联想词

    QVector<CodeEntry> m_entries;
    QVector<int> m_visibleIdx;            // 可见卡片 → m_entries 原索引
    QString m_linkFilter;                 // 终端输入联想词
    QString m_searchText;                 // 搜索框里的词
    int m_selected = -1;                  // 当前选中条目（m_entries 索引）
    int m_seedVer = 0;                    // 已写入的预置模板版本
    QVBoxLayout *m_cardsLay = nullptr;    // 卡片容器布局
    QLabel *m_titleLabel = nullptr;
    QLineEdit *m_searchEdit = nullptr;
};
