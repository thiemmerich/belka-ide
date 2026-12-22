#pragma once

#include <QWidget>

#include <memory>

namespace belka::app {

class ToolRail : public QWidget {
    Q_OBJECT

public:
    enum class Tool { Console = 0, Git = 1, Activity = 2, Board = 3, Settings = 4, PullRequests = 5, Issues = 6 };

    explicit ToolRail(QWidget* parent = nullptr);
    ~ToolRail() override;

    void setCurrent(Tool tool);
    Tool current() const;
    void setBadge(Tool tool, int count, const QColor& color);
    void setDot(Tool tool, bool visible, const QColor& color);

signals:
    void toolSelected(belka::app::ToolRail::Tool tool);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

}
