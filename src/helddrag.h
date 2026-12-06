#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>

// A drag held still over a window says nothing more until it moves, so what
// comes under it meanwhile (the folder that sprang open in place of the one
// it was held over) never hears it arrive, and a drop there is lost. This
// remembers where the drag is held over `item`'s window, to say so again
// once what's under it has changed.
class HeldDrag : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *item READ item WRITE setItem NOTIFY itemChanged)
    Q_PROPERTY(QQuickItem *view READ view WRITE setView NOTIFY viewChanged)

public:
    explicit HeldDrag(QObject *parent = nullptr);
    ~HeldDrag() override;

    QQuickItem *item() const { return m_item; }
    void setItem(QQuickItem *item);
    QQuickItem *view() const { return m_view; }
    void setView(QQuickItem *view);
    // Queues a single replay on the next turn (cancelled if this is destroyed).
    // By default only replays while the drag sits over `item`; pass `anywhere`
    // after navigation that may have moved `item` or another column out from
    // under a still pointer.
    Q_INVOKABLE void schedule(bool anywhere = false);
    // Tells the window the drag is where it was, for what's under it now.
    Q_INVOKABLE void again(bool anywhere = false);

signals:
    void itemChanged();
    void viewChanged();

private:
    class WindowDrag;

    void watch(QQuickWindow *window);
    bool canReplay() const;

    QPointer<QQuickItem> m_item;
    QPointer<QQuickItem> m_view;
    QPointer<QQuickWindow> m_window;
    QPointer<WindowDrag> m_tracker;
    bool m_pending = false;
    bool m_pendingAnywhere = false;
};
