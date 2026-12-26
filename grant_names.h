#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>

inline bool validName(const QString &name)
{
    static const QRegularExpression allowed(
        QStringLiteral("\\A[A-Za-z0-9_][A-Za-z0-9_. -]{0,127}\\z"));
    static const QRegularExpression reserved(
        QStringLiteral("\\A(?:CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])\\z"));
    return allowed.match(name).hasMatch() && !name.endsWith(u'.') && !name.endsWith(u' ')
        && !reserved.match(name.section(u'.', 0, 0).trimmed().toUpper()).hasMatch();
}

inline bool validExternalComponent(const QString &name)
{
    if (name.isEmpty() || name.endsWith(u'.') || name.endsWith(u' '))
        return false;
    static const QRegularExpression forbidden(QStringLiteral("[\\x00-\\x1f<>:\"/\\\\|?*]"));
    static const QRegularExpression reserved(
        QStringLiteral("\\A(?:CON|PRN|AUX|NUL|CONIN\\$|CONOUT\\$|COM[0-9¹²³]|LPT[0-9¹²³])\\z"));
    return !forbidden.match(name).hasMatch()
        && !reserved.match(name.section(u'.', 0, 0).trimmed().toUpper()).hasMatch();
}

inline bool validExternalFilename(const QString &name)
{
    return validExternalComponent(name)
        && !(name.startsWith(QStringLiteral(".fileexchange-"), Qt::CaseInsensitive)
             && name.endsWith(QStringLiteral(".tmp"), Qt::CaseInsensitive));
}

inline bool validExternalRelativePath(const QString &path)
{
    const auto components = path.split(u'/');
    for (const auto &component : components)
        if (!validExternalComponent(component))
            return false;
    return validExternalFilename(components.constLast());
}

// External entries use @ for a file and + for a directory.
inline bool externalGrant(const QString &entry)
{
    if (!entry.startsWith(u'@') && !entry.startsWith(u'+'))
        return false;
    const QString path = entry.mid(1);
    static const QRegularExpression drivePath(QStringLiteral("\\A[A-Za-z]:/[^:]+\\z"));
    return drivePath.match(path).hasMatch() && QDir::cleanPath(path) == path
        && !path.endsWith(u'/') && !path.contains(u'\\') && !path.contains(QChar(u'\0'))
        && !path.contains(u'*') && !path.contains(u'?');
}

inline QString externalAlias(const QString &entry)
{
    return QStringLiteral("shared/") + QString::fromLatin1(
        QCryptographicHash::hash(entry.toUtf8(), QCryptographicHash::Sha256).toHex());
}

inline bool externalWriteGrant(const QString &entry)
{
    return externalGrant(entry) && (entry.startsWith(u'+')
        || validExternalFilename(QFileInfo(entry.mid(1)).fileName()));
}
