#pragma once

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>

class ReadBackend
{
public:
    explicit ReadBackend(const QString &folder);
    bool resetMarkers() const;
    bool authorized() const;
    bool writeAuthorized() const;
    QJsonArray writeFolders() const;
    QJsonObject write(const QString &operation, const QString &name, const QString &encoded,
                      const QString &checksum, const QString &expectedOld = {});
    void recoverOnStartup();
    QJsonObject recoveryStatus() const;
    QJsonObject execute(const QString &operation, const QString &name);

private:
    QJsonObject writeStaged(const QString &operation, const QString &name, const QDir &directory,
                            const QString &filename, const QByteArray &data,
                            QJsonObject &record, QString &stage, QString &identity);
    bool writeGrantPermits(const QString &name) const;
    bool audit(const QString &operation, const QString &name, const QJsonObject &result) const;
    QDir folder_;
    bool unlocked_;
    bool logFault_ = false;
    bool recoveryEnabled_ = false;
    QString recoveryFault_;
    int pendingRecovery_ = 0;
};

// Inspect a stopped fixture, optionally appending recovery records.
QJsonObject inspectRecovery(const QString &folder, bool reconcile = false);

QJsonObject inspectStagingIdentity(const QString &folder, const QString &name);
