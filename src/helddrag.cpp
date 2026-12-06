#include "helddrag.h"

#include <QCoreApplication>
#include <QDragMoveEvent>
#include <QGuiApplication>
#include <QHash>
#include <QMetaObject>
#include <QMimeData>
#include <QPointF>

// One event filter per window, shared by every HeldDrag watching it so a
// split view or multi-column view doesn't install duplicate filters.
class HeldDrag::WindowDrag : public QObject {
public:
    static WindowDrag *acquire(QQuickWindow *window) {
        if (!window)
            return nullptr;
        auto &map = registry();
        WindowDrag *drag = map.value(window);
        if (!drag) {
            drag = new WindowDrag(window);
            map.insert(window, drag);
            QObject::connect(window, &QObject::destroyed, drag, [drag, window]() {
                registry().remove(window);
                drag->m_window = nullptr;
                delete drag;
            });
        }
        ++drag->m_refs;
        return drag;
    }

    void release() {
        if (--m_refs > 0)
            return;
        if (m_window) {
            registry().remove(m_window);
            m_window->removeEventFilter(this);
            m_window = nullptr;
        }
        delete this;
    }

    bool active() const { return m_window && m_data && !m_saying; }
    QPointF position() const { return m_position; }

    void replay() {
        if (!active())
            return;
        QQuickWindow *window = m_window;
        QPointer<WindowDrag> guard(this);
        m_saying = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        QDragMoveEvent move(m_position, m_actions, m_data, m_buttons,
                            QGuiApplication::keyboardModifiers());
#else
        QDragMoveEvent move(m_position.toPoint(), m_actions, m_data, m_buttons,
                            QGuiApplication::keyboardModifiers());
#endif
        QCoreApplication::sendEvent(window, &move);
        if (guard)
            m_saying = false;
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (m_saying)
            return false;
        switch (event->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove: {
            const auto *drag = static_cast<QDragMoveEvent *>(event);
            m_data = drag->mimeData();
            m_position = drag->position();
            m_actions = drag->possibleActions();
            m_buttons = drag->buttons();
            break;
        }
        case QEvent::DragLeave:
        case QEvent::Drop:
            m_data.clear();
            break;
        default:
            break;
        }
        return false;
    }

private:
    explicit WindowDrag(QQuickWindow *window) : m_window(window) {
        m_window->installEventFilter(this);
    }

    static QHash<QQuickWindow *, WindowDrag *> &registry() {
        static QHash<QQuickWindow *, WindowDrag *> map;
        return map;
    }

    QQuickWindow *m_window = nullptr;
    int m_refs = 0;
    // The drag over the window, as last heard of.
    QPointer<const QMimeData> m_data;
    QPointF m_position;
    Qt::DropActions m_actions = Qt::IgnoreAction;
    Qt::MouseButtons m_buttons = Qt::NoButton;
    bool m_saying = false;
};

HeldDrag::HeldDrag(QObject *parent) : QObject(parent) {}

HeldDrag::~HeldDrag() {
    if (m_item)
        disconnect(m_item, &QQuickItem::windowChanged, this, &HeldDrag::watch);
    if (m_tracker)
        m_tracker->release();
}

void HeldDrag::setItem(QQuickItem *item) {
    if (item == m_item)
        return;
    if (m_item)
        disconnect(m_item, &QQuickItem::windowChanged, this, &HeldDrag::watch);
    m_item = item;
    if (m_item)
        connect(m_item, &QQuickItem::windowChanged, this, &HeldDrag::watch);
    watch(m_item ? m_item->window() : nullptr);
    emit itemChanged();
}

void HeldDrag::setView(QQuickItem *view) {
    if (view == m_view)
        return;
    m_view = view;
    emit viewChanged();
}

void HeldDrag::watch(QQuickWindow *window) {
    if (window == m_window)
        return;
    if (m_tracker) {
        m_tracker->release();
        m_tracker = nullptr;
    }
    m_window = window;
    m_tracker = WindowDrag::acquire(m_window);
}

bool HeldDrag::canReplay() const {
    return m_item && m_item->isEnabled() && m_item->isVisible()
        && m_window && m_tracker && m_tracker->active();
}

void HeldDrag::schedule(bool anywhere) {
    if (!canReplay())
        return;
    m_pendingAnywhere = m_pendingAnywhere || anywhere;
    if (m_pending)
        return;
    m_pending = true;
    QMetaObject::invokeMethod(this, [this]() {
        const bool anywhere = m_pendingAnywhere;
        m_pending = false;
        m_pendingAnywhere = false;
        again(anywhere);
    }, Qt::QueuedConnection);
}

void HeldDrag::again(bool anywhere) {
    if (!canReplay())
        return;
    // Check geometric bounds rather than QQuickItem::contains(), which consults
    // containmentMask (FolderDrop's mask excludes subfolders, yet a subfolder
    // appearing under the held drag still needs the replayed move to hear it).
    const bool over = m_item->boundingRect().contains(m_item->mapFromScene(m_tracker->position()));
    if (!over && !anywhere)
        return;
    if (over && m_view && m_view->metaObject()->indexOfMethod("forceLayout()") >= 0) {
        QPointer<HeldDrag> guard(this);
        QMetaObject::invokeMethod(m_view, "forceLayout");
        if (!guard || !canReplay())
            return;
    }
    m_tracker->replay();
}
