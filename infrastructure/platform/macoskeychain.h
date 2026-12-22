#pragma once

#include "infrastructure/settings/profilesecrets.h"

class MacOSKeychain final : public SecretBackend
{
public:
    bool add(const QString &id, const QByteArray &data) override;
    std::optional<QByteArray> get(const QString &id) override;
    bool remove(const QString &id) override;
};
