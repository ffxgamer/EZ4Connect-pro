#include "infrastructure/settings/profilesecrets.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QHash>

class MemoryStore final : public SecretBackend
{
public:
    QHash<QString, QByteArray> items;
    bool denied = false;
    bool corrupt = false;
    bool add(const QString &id, const QByteArray &data) override
    {
        if (denied) return false;
        items.insert(id, data);
        return true;
    }
    std::optional<QByteArray> get(const QString &id) override
    {
        if (denied || !items.contains(id)) return std::nullopt;
        return corrupt ? QByteArray("broken") : items[id];
    }
    bool remove(const QString &id) override { return items.remove(id) == 1; }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    MemoryStore store;
    QSettings profile(dir.filePath("old.ini"), QSettings::IniFormat);
    const ProfileSecrets input{"alice", "password", "TOTP", "certificate"};
    if (!input.save(profile, "example.invalid", 443)) return 1;
    profile.sync();
    ProfileSecrets::configure(&store, dir.path());
    auto old = ProfileSecrets::read(profile);
    if (!old || old->password != input.password) return 1;
    store.corrupt = true;
    if (old->save(profile, "example.invalid", 443) || !store.items.isEmpty()
        || !profile.contains("Credential/Password")) return 1;
    store.corrupt = false;
    if (!old->save(profile, "example.invalid", 443) || store.items.size() != 1
        || profile.contains("Credential/Password") || profile.contains("Credential/Username")
        || profile.contains("Credential/TOTPSecret") || profile.contains("Credential/CertPassword"))
        return 1;
    const auto id = profile.value(ProfileSecrets::reference);
    if (!old->save(profile, "example.invalid", 443) || profile.value(ProfileSecrets::reference) != id
        || store.items.size() != 1) return 1;
    store.denied = true;
    if (ProfileSecrets::read(profile) || old->save(profile, "new.invalid", 443)
        || profile.value(ProfileSecrets::reference) != id) return 1;
    store.denied = false;
    if (!QFile::rename(profile.fileName(), dir.filePath("renamed.ini"))) return 1;
    QSettings renamed(dir.filePath("renamed.ini"), QSettings::IniFormat);
    auto restored = ProfileSecrets::read(renamed);
    if (!restored || restored->username != input.username || restored->password != input.password
        || restored->totp != input.totp || restored->certPassword != input.certPassword) return 1;
    renamed.setValue("ZJUConnect/ServerAddress", "different.invalid");
    if (ProfileSecrets::read(renamed)) return 1;
    if (!ProfileSecrets{}.save(renamed, "different.invalid", 443) || !store.items.isEmpty()) return 1;
    return 0;
}
