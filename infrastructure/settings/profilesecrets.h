#pragma once

#include <QSettings>
#include <optional>

class SecretBackend
{
public:
    virtual ~SecretBackend() = default;
    virtual bool add(const QString &id, const QByteArray &data) = 0;
    virtual std::optional<QByteArray> get(const QString &id) = 0;
    virtual bool remove(const QString &id) = 0;
};

struct ProfileSecrets
{
    QString username, password, totp, certPassword;

    static constexpr auto reference = "Credential/KeychainId";
    static void configure(SecretBackend *store, const QString &profileDirectory);
    static bool managed(const QSettings &settings);
    static std::optional<ProfileSecrets> read(const QSettings &settings);
    static bool forget(const QString &id);
    bool save(QSettings &settings, const QString &server, int port) const;
};
