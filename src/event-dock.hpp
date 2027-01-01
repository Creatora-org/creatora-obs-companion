#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QTabWidget>
#include <functional>

class QTextBrowser;

class EventDock final : public QTabWidget {
public:
    using Store = std::function<bool(const QJsonObject &)>;
    EventDock(QWidget *parent, Store store);
    void configure(const QJsonObject &options);
    void setPlaceholderText(const QString &text);
    void append(const QString &platform, const QString &type, const QString &time,
                const QString &text, const QString &id);
private:
    struct Event {
        QString platform, type, html, id;
    };
    Store store_;
    QJsonObject options_;
    QList<QTextBrowser *> feeds_;
    QList<Event> history_;
    void createTab();
    void settings();
    void applyFont();
    void addCustom(const QJsonObject &tab);
    void removeCustom(QWidget *page);
    void showEvent(int index, const Event &event);
    bool save(const QJsonArray &tabs);
};
