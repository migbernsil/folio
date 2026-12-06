#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

typedef struct _GVolumeMonitor GVolumeMonitor;

// Other machines' folders mounted through GVfs, by whichever app mounted
// them (Folio, Nautilus, `gio mount`), followed through GIO's volume
// monitor as they come and go, and let go of from here: unmounted, with the
// password kept for them forgotten.
class RemoteMounts : public QObject {
    Q_OBJECT

public:
    explicit RemoteMounts(QObject *parent = nullptr);
    ~RemoteMounts() override;

    struct Found {
        // The mount's own folder, and the folder the address itself opens
        // inside it.
        QString root;
        QString folder;
    };
    // Where each of `addresses` is mounted; those that aren't are left out.
    QHash<QString, Found> find(const QStringList &addresses) const;

    // Unmounts `address`'s mount, if it's mounted; and, when `forget`,
    // forgets the passwords kept for its server, in the keyring or for this
    // session, whether it was mounted or not. `failed` says why when the
    // mount wouldn't let go.
    void disconnect(const QString &address, bool forget = false);
    // Whether `address` lies on the mount whose top is `rootUri`: the same
    // kind of server, host and port, under its top. The user isn't
    // compared: an address kept without one is still on the mount made
    // after signing in as someone, whose top GVfs may name with the user.
    static bool covers(const QString &rootUri, const QString &address);
    // Forgets the passwords GVfs keeps for `address`'s server and protocol.
    static void forgetPassword(const QString &address);

signals:
    void changed();
    // The mount `name` wouldn't let go, for `error` (busy, say).
    void failed(const QString &name, const QString &error);

private:
    friend struct RemoteMountsCallbacks;
    GVolumeMonitor *m_monitor = nullptr;
};
