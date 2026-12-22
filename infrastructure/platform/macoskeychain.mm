#include "macoskeychain.h"
#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace
{
NSMutableDictionary *query(const QString &key)
{
    return [NSMutableDictionary dictionaryWithDictionary:@{
        (id)kSecClass: (id)kSecClassGenericPassword,
        (id)kSecAttrService: @"com.github.ffxgamer.EZ4Connect-pro.vpn",
        (id)kSecAttrAccount: key.toNSString()
    }];
}
}

bool MacOSKeychain::add(const QString &key, const QByteArray &data)
{
    @autoreleasepool {
        NSMutableDictionary *item = query(key);
        item[(id)kSecValueData] = [NSData dataWithBytes:data.constData() length:data.size()];
        return SecItemAdd((CFDictionaryRef)item, nullptr) == errSecSuccess;
    }
}

std::optional<QByteArray> MacOSKeychain::get(const QString &key)
{
    @autoreleasepool {
        NSMutableDictionary *item = query(key);
        item[(id)kSecReturnData] = @YES;
        item[(id)kSecMatchLimit] = (id)kSecMatchLimitOne;
        CFTypeRef result = nullptr;
        if (SecItemCopyMatching((CFDictionaryRef)item, &result) != errSecSuccess || !result)
            return std::nullopt;
        const auto data = (CFDataRef)result;
        QByteArray bytes(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), CFDataGetLength(data));
        CFRelease(result);
        return bytes;
    }
}

bool MacOSKeychain::remove(const QString &key)
{
    @autoreleasepool {
        const OSStatus status = SecItemDelete((CFDictionaryRef)query(key));
        return status == errSecSuccess || status == errSecItemNotFound;
    }
}
