#include "keyring.h"

#include <QLibrary>
#include <QPointer>
#include <memory>
#include <type_traits>

// GIO's headers use `signals` as a struct member, which Qt defines as a
// keyword.
#undef signals
#include <gio/gio.h>
#define signals Q_SIGNALS

namespace {

// libsecret's calls Folio makes, resolved once; all of them or none.
struct Secrets {
    using Clear = void (*)(const void *schema, GHashTable *attributes, GCancellable *, GAsyncReadyCallback, gpointer);
    using ClearFinish = gboolean (*)(GAsyncResult *, GError **);
    using Lookup = void (*)(const void *schema, GHashTable *attributes, GCancellable *, GAsyncReadyCallback, gpointer);
    using LookupFinish = gchar *(*)(GAsyncResult *, GError **);
    using Free = void (*)(gchar *);
    using Store = void (*)(const void *schema, GHashTable *attributes, const gchar *collection, const gchar *label,
                           const gchar *password, GCancellable *, GAsyncReadyCallback, gpointer);
    using StoreFinish = gboolean (*)(GAsyncResult *, GError **);

    const void *const *networkSchema = nullptr;
    Clear clear = nullptr;
    ClearFinish clearFinish = nullptr;
    Lookup lookup = nullptr;
    LookupFinish lookupFinish = nullptr;
    Free free = nullptr;
    Store store = nullptr;
    StoreFinish storeFinish = nullptr;

    bool loaded() const { return clear; }

    static const Secrets &get() {
        static const Secrets secrets = [] {
            Secrets found;
            QLibrary library(QStringLiteral("secret-1"), 0);
            if (!library.load())
                return found;
            const auto resolve = [&library](auto &into, const char *name) {
                into = reinterpret_cast<std::remove_reference_t<decltype(into)>>(library.resolve(name));
                return into != nullptr;
            };
            // Kept loaded for the rest of the run, as its calls finish later.
            if (!resolve(found.networkSchema, "SECRET_SCHEMA_COMPAT_NETWORK") || !*found.networkSchema
                || !resolve(found.clear, "secret_password_clearv")
                || !resolve(found.clearFinish, "secret_password_clear_finish")
                || !resolve(found.lookup, "secret_password_lookupv")
                || !resolve(found.lookupFinish, "secret_password_lookup_finish")
                || !resolve(found.free, "secret_password_free") || !resolve(found.store, "secret_password_storev")
                || !resolve(found.storeFinish, "secret_password_store_finish"))
                found = {};
            return found;
        }();
        return secrets;
    }
};

// The account's attributes as GVfs sets them: none left empty, as GVfs
// leaves out the ones it hasn't (a domain, often), and one kept with fewer
// is still found by more.
GHashTable *attributesOf(const QString &server, const QString &protocol, const QString &user = {},
                         const QString &domain = {}) {
    GHashTable *attributes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    const auto add = [attributes](const char *name, const QString &value) {
        if (!value.isEmpty())
            g_hash_table_insert(attributes, g_strdup(name), g_strdup(value.toUtf8().constData()));
    };
    add("server", server);
    add("protocol", protocol);
    add("user", user);
    add("domain", domain);
    return attributes;
}

// What a call carries to its answer: the attributes it was given, released
// then, and who's waiting.
struct Pending {
    GHashTable *attributes;
    QPointer<QObject> context;
    std::function<void(const QString &)> then;
    ~Pending() { g_hash_table_unref(attributes); }
};

void found(GObject *, GAsyncResult *result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending *>(data));
    const Secrets &secrets = Secrets::get();
    GError *error = nullptr;
    gchar *password = secrets.lookupFinish(result, &error);
    // A keyring that wouldn't answer is the same as one with nothing kept:
    // the password is asked for.
    if (error)
        g_error_free(error);
    const QString answer = password ? QString::fromUtf8(password) : QString();
    if (password)
        secrets.free(password);
    if (pending->context && pending->then)
        pending->then(answer);
}

void stored(GObject *, GAsyncResult *result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending *>(data));
    GError *error = nullptr;
    // Not kept is asked for next time, as it was before.
    Secrets::get().storeFinish(result, &error);
    if (error)
        g_error_free(error);
}

void cleared(GObject *, GAsyncResult *result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending *>(data));
    GError *error = nullptr;
    // Nothing kept is no error.
    Secrets::get().clearFinish(result, &error);
    QString why;
    if (error) {
        why = QString::fromUtf8(error->message);
        g_error_free(error);
    }
    if (pending->context && pending->then)
        pending->then(why);
}

} // namespace

namespace Keyring {

void lookup(const Account &account, QObject *context, std::function<void(const QString &)> then) {
    const Secrets &secrets = Secrets::get();
    if (!secrets.loaded() || account.server.isEmpty() || account.user.isEmpty()) {
        if (then)
            then({});
        return;
    }
    auto *pending = new Pending{attributesOf(account.server, account.protocol, account.user, account.domain),
                                QPointer<QObject>(context), std::move(then)};
    secrets.lookup(*secrets.networkSchema, pending->attributes, nullptr, found, pending);
}

void keepForSession(const Account &account, const QString &password) {
    const Secrets &secrets = Secrets::get();
    if (!secrets.loaded() || account.server.isEmpty() || account.user.isEmpty() || password.isEmpty())
        return;
    auto *pending = new Pending{attributesOf(account.server, account.protocol, account.user, account.domain), {}, {}};
    const QByteArray label = QStringLiteral("%1://%2@%3/").arg(account.protocol, account.user, account.server).toUtf8();
    // libsecret's own name for the collection that lasts the session.
    secrets.store(*secrets.networkSchema, pending->attributes, "session", label.constData(),
                  password.toUtf8().constData(), nullptr, stored, pending);
}

void forget(const QString &server, const QString &protocol, QObject *context,
            std::function<void(const QString &)> then) {
    const Secrets &secrets = Secrets::get();
    if (!secrets.loaded() || server.isEmpty()) {
        if (then)
            then({});
        return;
    }
    auto *pending = new Pending{attributesOf(server, protocol), QPointer<QObject>(context), std::move(then)};
    secrets.clear(*secrets.networkSchema, pending->attributes, nullptr, cleared, pending);
}

} // namespace Keyring
