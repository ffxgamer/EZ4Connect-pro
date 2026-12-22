#include "profilesecrets.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace
{
SecretBackend *backend = nullptr;
QString root;
const QStringList keys{"Credential/Username", "Credential/Password", "Credential/TOTPSecret",
                       "Credential/CertPassword"};

bool validId(const QString &id)
{
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}
}

void ProfileSecrets::configure(SecretBackend *store, const QString &profileDirectory)
{
    backend = store;
    root = QDir(profileDirectory).absolutePath();
}

bool ProfileSecrets::managed(const QSettings &settings)
{
    const QFileInfo file(settings.fileName());
    return backend && !file.isSymLink() && file.absolutePath() == root;
}

std::optional<ProfileSecrets> ProfileSecrets::read(const QSettings &settings)
{
    const auto id = settings.value(reference).toString();
    if (id.isEmpty())
        return ProfileSecrets{settings.value(keys[0]).toString(),
            QString::fromUtf8(QByteArray::fromBase64(settings.value(keys[1]).toByteArray())),
            settings.value(keys[2]).toString(),
            QString::fromUtf8(QByteArray::fromBase64(settings.value(keys[3]).toByteArray()))};

    if (!managed(settings) || !validId(id)) return std::nullopt;
    const auto data = backend->get(id);
    if (!data) return std::nullopt;
    const auto record = QJsonDocument::fromJson(*data).object();
    if (record.value("server").toString() != settings.value("ZJUConnect/ServerAddress").toString()
        || record.value("port").toInt() != settings.value("ZJUConnect/ServerPort").toInt())
        return std::nullopt;
    for (const auto &key : keys)
        if (!record.value(key).isString()) return std::nullopt;
    return ProfileSecrets{record[keys[0]].toString(), record[keys[1]].toString(),
                          record[keys[2]].toString(), record[keys[3]].toString()};
}

bool ProfileSecrets::forget(const QString &id)
{
    if (id.isEmpty()) return true;
    if (backend && validId(id) && backend->remove(id)) return true;
    qWarning("无法从钥匙串删除旧的 VPN 凭据");
    return false;
}

bool ProfileSecrets::save(QSettings &settings, const QString &server, int port) const
{
    const QString previous = settings.value(reference).toString();
    if (!managed(settings))
    {
        if (!previous.isEmpty()) return false;
        settings.setValue(keys[0], username);
        settings.setValue(keys[1], QString::fromLatin1(password.toUtf8().toBase64()));
        settings.setValue(keys[2], totp);
        settings.setValue(keys[3], QString::fromLatin1(certPassword.toUtf8().toBase64()));
        settings.sync();
        return settings.status() == QSettings::NoError;
    }
    if (!settings.isWritable() || settings.status() != QSettings::NoError) return false;

    std::optional<QByteArray> oldData;
    if (!previous.isEmpty())
    {
        if (!validId(previous)) return false;
        oldData = backend->get(previous);
        if (!oldData) return false;
    }

    // Never overwrite a working item until the new one has survived a round trip.
    QString id;
    if (!username.isEmpty() || !password.isEmpty() || !totp.isEmpty() || !certPassword.isEmpty())
    {
        const QJsonObject record{{"server", server}, {"port", port}, {keys[0], username},
                                 {keys[1], password}, {keys[2], totp}, {keys[3], certPassword}};
        const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
        if (oldData == bytes)
            id = previous;
        else
        {
            id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!backend->add(id, bytes)) return false;
            if (backend->get(id) != bytes)
            {
                forget(id);
                return false;
            }
        }
    }

    // Persist the reference and its endpoint together. Keep the old item on I/O failure.
    settings.setValue("ZJUConnect/ServerAddress", server);
    settings.setValue("ZJUConnect/ServerPort", port);
    if (id.isEmpty()) settings.remove(reference);
    else settings.setValue(reference, id);
    for (const auto &key : keys) settings.remove(key);
    settings.sync();
    if (settings.status() != QSettings::NoError) return false;
    if (previous != id) forget(previous);
    return true;
}
