#include "read_backend.h"
#include "../grant_names.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <vector>
#include <windows.h>

namespace {
constexpr DWORD MaxBytes = 1024 * 1024;

class FileHandle
{
public:
    explicit FileHandle(HANDLE handle) : handle_(handle) {}
    ~FileHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }
    FileHandle(const FileHandle &) = delete;
    FileHandle &operator=(const FileHandle &) = delete;
    HANDLE get() const { return handle_; }

private:
    HANDLE handle_;
};

QJsonObject failure(const char *status)
{
    return {{QStringLiteral("success"), false},
            {QStringLiteral("status"), QString::fromLatin1(status)}};
}

QJsonObject pathError(DWORD error)
{
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return failure("NOT_FOUND");
    return failure("IO_ERROR");
}

quint64 fileSize(const BY_HANDLE_FILE_INFORMATION &info)
{
    return (quint64(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

bool plainFile(HANDLE file, const BY_HANDLE_FILE_INFORMATION &info)
{
    return GetFileType(file) == FILE_TYPE_DISK && info.nNumberOfLinks == 1
        && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

QJsonObject listFiles(const QDir &directory, bool external = false)
{
    const auto pattern = QDir::toNativeSeparators(directory.filePath("*")).toStdWString();
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
    QStringList names;
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            return pathError(error);
    } else {
        do {
            const QString name = QString::fromWCharArray(entry.cFileName);
            if (!(external ? validExternalFilename(name) : validName(name))
                    || (entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                continue;
            const auto path = QDir::toNativeSeparators(directory.filePath(name)).toStdWString();
            const FileHandle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            BY_HANDLE_FILE_INFORMATION info{};
            if (file.get() != INVALID_HANDLE_VALUE
                    && GetFileInformationByHandle(file.get(), &info) && plainFile(file.get(), info))
                names.append(name);
        } while (FindNextFileW(search, &entry));
        const DWORD error = GetLastError();
        FindClose(search);
        if (error != ERROR_NO_MORE_FILES)
            return pathError(error);
    }
    std::sort(names.begin(), names.end());
    return {{QStringLiteral("success"), true},
            {QStringLiteral("status"), QStringLiteral("OK")},
            {QStringLiteral("files"), QJsonArray::fromStringList(names)},
            {QStringLiteral("count"), static_cast<int>(names.size())}};
}

QJsonObject inspect(const QDir &directory, const QString &name, bool includeBytes)
{
    const auto path = QDir::toNativeSeparators(directory.filePath(name)).toStdWString();
    const FileHandle file(CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE)
        return pathError(GetLastError());

    BY_HANDLE_FILE_INFORMATION before{};
    if (!GetFileInformationByHandle(file.get(), &before))
        return failure("IO_ERROR");
    if (!plainFile(file.get(), before))
        return failure("UNSAFE_FILE");
    if (fileSize(before) > MaxBytes)
        return failure("FILE_TOO_LARGE");

    QByteArray data(MaxBytes + 1, '\0');
    DWORD total = 0;
    while (total < MaxBytes + 1) {
        DWORD count = 0;
        if (!ReadFile(file.get(), data.data() + total, MaxBytes + 1 - total, &count, nullptr))
            return failure("IO_ERROR");
        if (count == 0)
            break;
        total += count;
    }
    if (total > MaxBytes)
        return failure("FILE_TOO_LARGE");
    BY_HANDLE_FILE_INFORMATION after{};
    if (!GetFileInformationByHandle(file.get(), &after))
        return failure("IO_ERROR");
    if (fileSize(before) != total || fileSize(after) != total
            || CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime) != 0)
        return failure("FILE_CHANGED");

    data.resize(total);
    QJsonObject result{
        {QStringLiteral("success"), true},
        {QStringLiteral("status"), QStringLiteral("OK")},
        {QStringLiteral("filename"), name},
        {QStringLiteral("size"), static_cast<int>(total)},
        {QStringLiteral("sha256"), QString::fromLatin1(
            QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())},
    };
    if (includeBytes) {
        result.insert(QStringLiteral("encoding"), QStringLiteral("base64"));
        result.insert(QStringLiteral("data_base64"), QString::fromLatin1(data.toBase64()));
    }
    return result;
}
using DirectoryHandles = std::vector<std::unique_ptr<FileHandle>>;

QJsonObject pinDirectory(const QString &absolutePath, DirectoryHandles &ancestors)
{
    const auto components = absolutePath.mid(3).split(u'/', Qt::KeepEmptyParts);
    QString path = absolutePath.left(3);
    for (const auto &part : components) {
        if (!part.isEmpty())
            path = QDir(path).filePath(part);
        const auto native = QDir::toNativeSeparators(path).toStdWString();
        const HANDLE handle = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return pathError(GetLastError());
        auto directory = std::make_unique<FileHandle>(handle);
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(directory->get(), &info)
                || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return failure("UNSAFE_DIRECTORY");
        ancestors.push_back(std::move(directory));
    }
    return {};
}

QJsonObject inspectExternal(const QString &path, const QString &alias, bool includeBytes)
{
    const QFileInfo target(path);
    DirectoryHandles ancestors;
    const auto error = pinDirectory(target.absolutePath(), ancestors);
    if (!error.isEmpty())
        return error;
    auto result = inspect(target.absoluteDir(), target.fileName(), includeBytes);
    if (result.value("success").toBool())
        result.insert("filename", alias);
    return result;
}

std::wstring nativePath(const QDir &directory, const QString &name)
{
    return QDir::toNativeSeparators(directory.filePath(name)).toStdWString();
}

bool ordinaryDirectory(const std::wstring &path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool appendRecord(HANDLE log, const QJsonObject &record)
{
    QByteArray line = QJsonDocument(record).toJson(QJsonDocument::Compact);
    line.append('\n');
    DWORD written = 0;
    return WriteFile(log, line.constData(), static_cast<DWORD>(line.size()), &written, nullptr)
        && written == static_cast<DWORD>(line.size()) && FlushFileBuffers(log);
}

struct Grant
{
    QStringList entries;
    QMap<QString, QString> external;

    QString externalPath(const QString &alias) const
    {
        const qsizetype slash = alias.indexOf(u'/', 7);
        if (slash < 0) {
            const auto entry = external.value(alias);
            return entry.startsWith(u'@') ? entry.mid(1) : QString{};
        }
        const auto entry = external.value(alias.left(slash));
        const auto filename = alias.mid(slash + 1);
        return entry.startsWith(u'+') && validExternalRelativePath(filename)
            ? QDir(entry.mid(1)).filePath(filename) : QString{};
    }

    bool permits(const QString &name = {}) const
    {
        return entries.contains(QStringLiteral("*"))
            || (name.isEmpty() ? (!entries.isEmpty() || !external.isEmpty()) : entries.contains(name));
    }
};

Grant readGrant(const QDir &folder, const QString &markerName, bool reading);

bool removeMarker(const QDir &folder, const QString &name)
{
    if (DeleteFileW(nativePath(folder, name).c_str()))
        return true;
    return GetLastError() == ERROR_FILE_NOT_FOUND;
}
} // namespace

ReadBackend::ReadBackend(const QString &folder)
    : folder_(folder), unlocked_(qgetenv("FILEEXCHANGE_LOCAL_UNLOCK") == "1")
{
    qunsetenv("FILEEXCHANGE_LOCAL_UNLOCK");
}

bool ReadBackend::resetMarkers() const
{
    if (!ordinaryDirectory(nativePath(folder_, QStringLiteral("."))))
        return false;
    const bool writeRemoved = removeMarker(folder_, QStringLiteral("write.grants.json"));
    const bool readRemoved = removeMarker(folder_, QStringLiteral("read.grants.json"));
    return readRemoved && writeRemoved;
}

bool ReadBackend::authorized() const
{
    return unlocked_ && recoveryFault_.isEmpty()
        && readGrant(folder_, QStringLiteral("read.grants.json"), true).permits();
}

QJsonObject ReadBackend::execute(const QString &operation, const QString &name)
{
    if (!recoveryFault_.isEmpty())
        return failure("RECOVERY_REQUIRED");
    const QDir directory(folder_.filePath(QStringLiteral("Exchange")));
    QJsonObject response;
    const bool listing = operation == QStringLiteral("list_files");
    const auto grant = readGrant(folder_, QStringLiteral("read.grants.json"), true);
    if (!unlocked_ || !grant.permits()) {
        response = failure("ACCESS_DENIED");
    } else if (!listing && name.startsWith(QStringLiteral("shared/"))) {
        const QString path = grant.externalPath(name);
        response = path.isEmpty()
            ? failure("ACCESS_DENIED") : inspectExternal(path, name, operation == QStringLiteral("read_file"));
        if (readGrant(folder_, QStringLiteral("read.grants.json"), true).externalPath(name) != path)
            response = failure("ACCESS_DENIED");
    } else {
        const auto path = nativePath(folder_, QStringLiteral("Exchange"));
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            response = pathError(GetLastError());
        else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            response = failure("UNSAFE_DIRECTORY");
        else if (listing)
            response = listFiles(directory);
        else if (!validName(name))
            response = failure("INVALID_FILENAME");
        else if (!grant.permits(name))
            response = failure("ACCESS_DENIED");
        else
            response = inspect(directory, name, operation == QStringLiteral("read_file"));

        const auto latest = readGrant(folder_, QStringLiteral("read.grants.json"), true);
        if (!latest.permits() || (!listing && !name.isEmpty() && grant.permits(name) && !latest.permits(name)))
            response = failure("ACCESS_DENIED");
        else if (listing && response.value("success").toBool()) {
            QJsonArray visible;
            const auto listedFiles = response.value("files").toArray();
            for (const auto &file : listedFiles) {
                if (grant.permits(file.toString()) && latest.permits(file.toString()))
                    visible.append(file);
            }
            QJsonArray external;
            QJsonArray folders;
            for (auto it = grant.external.cbegin(); it != grant.external.cend(); ++it) {
                if (latest.external.value(it.key()) != it.value())
                    continue;
                const QFileInfo selected(it.value().mid(1));
                if (it.value().startsWith(u'@')) {
                    visible.append(it.key());
                    external.append(QJsonObject{{"filename", it.key()}, {"display_name", selected.fileName()}});
                    continue;
                }
                const QDir selectedFolder(selected.absoluteFilePath());
                const auto prefix = it.key() + u'/';
                QStringList directories{QString{}};
                while (!directories.isEmpty()) {
                    const auto relative = directories.takeLast();
                    const QDir directory(relative.isEmpty() ? selectedFolder.absolutePath()
                                                           : selectedFolder.filePath(relative));
                    DirectoryHandles ancestors;
                    if (!pinDirectory(directory.absolutePath(), ancestors).isEmpty())
                        continue;
                    if (relative.isEmpty())
                        folders.append(QJsonObject{{"prefix", prefix}, {"display_name", selected.fileName()}});
                    const auto children = listFiles(directory, true).value("files").toArray();
                    for (const auto &child : children) {
                        const auto filename = child.toString();
                        const auto path = relative.isEmpty() ? filename : relative + u'/' + filename;
                        const auto alias = prefix + path;
                        visible.append(alias);
                        external.append(QJsonObject{{"filename", alias}, {"display_name", filename},
                                                   {"folder_name", selected.fileName()}, {"relative_path", path}});
                    }
                    const auto subfolders = directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot
                                                             | QDir::Hidden | QDir::System);
                    for (const auto &child : subfolders) {
                        if (validExternalComponent(child))
                            directories.append(relative.isEmpty() ? child : relative + u'/' + child);
                    }
                }
            }
            if (!grant.external.isEmpty()) {
                const auto current = readGrant(folder_, QStringLiteral("read.grants.json"), true);
                if (current.entries != latest.entries || current.external != latest.external)
                    response = failure("ACCESS_DENIED");
            }
            if (response.value("success").toBool()) {
                response.insert("files", visible);
                response.insert("count", static_cast<int>(visible.size()));
                if (!external.isEmpty())
                    response.insert("shared_files", external);
                if (!folders.isEmpty())
                    response.insert("shared_folders", folders);
            }
        }
    }
    if (logFault_ || !audit(operation, name, response)) {
        logFault_ = true;
        return failure("LOG_ERROR");
    }
    return response;
}

bool ReadBackend::audit(const QString &operation, const QString &name, const QJsonObject &response) const
{
    if (!ordinaryDirectory(nativePath(folder_, QStringLiteral("Logs"))))
        return false;
    QJsonObject record{
        {"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"operation", operation},
        {"filename", operation == QStringLiteral("list_files")
                     ? QJsonValue(QJsonValue::Null)
                     : QJsonValue(response.contains("destination_path") ? name : name.left(256))},
        {"status", response.value("status")},
    };
    for (const auto &key : {QStringLiteral("count"), QStringLiteral("size"), QStringLiteral("sha256"),
                            QStringLiteral("phase"), QStringLiteral("transaction_id"),
                            QStringLiteral("staging_name"), QStringLiteral("native_staging_identity"),
                            QStringLiteral("destination_path"), QStringLiteral("destination_directory_identity"),
                            QStringLiteral("committed"), QStringLiteral("cleanup_failed"), QStringLiteral("old_size"),
                            QStringLiteral("old_sha256"), QStringLiteral("expected_existing_sha256")}) {
        if (response.contains(key))
            record.insert(key, response.value(key));
    }
    const auto path = nativePath(folder_, QStringLiteral("Logs/transactions.jsonl"));
    const FileHandle log(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (log.get() == INVALID_HANDLE_VALUE
            || !GetFileInformationByHandle(log.get(), &info) || !plainFile(log.get(), info)
            || !SetFilePointerEx(log.get(), LARGE_INTEGER{}, nullptr, FILE_END))
        return false;
    return appendRecord(log.get(), record);
}

namespace {
QString stageIdentity(const BY_HANDLE_FILE_INFORMATION &info)
{
    const quint64 index = (quint64(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    const quint64 created = (quint64(info.ftCreationTime.dwHighDateTime) << 32)
        | info.ftCreationTime.dwLowDateTime;
    if (index == 0 || created == 0)
        return {};
    return QStringLiteral("%1%2%3").arg(info.dwVolumeSerialNumber, 8, 16, u'0')
        .arg(index, 16, 16, u'0').arg(created, 16, 16, u'0');
}

bool validStageName(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[.]fileexchange-[0-9a-f]{32}[.]tmp\\z"));
    return pattern.match(name).hasMatch();
}

QString reconcileStage(const QDir &exchange, const QString &name, const QString &identity)
{
    if (name.isEmpty())
        return QStringLiteral("UNTRACKED");
    const auto path = nativePath(exchange, name);
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return GetLastError() == ERROR_FILE_NOT_FOUND
            ? QStringLiteral("ABSENT") : QStringLiteral("MANUAL_REVIEW");
    if (identity.isEmpty())
        return QStringLiteral("MANUAL_REVIEW");
    {
        const FileHandle file(CreateFileW(path.c_str(), DELETE | FILE_READ_ATTRIBUTES,
            0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (file.get() == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.get(), &info)
                || !plainFile(file.get(), info) || stageIdentity(info) != identity)
            return QStringLiteral("MANUAL_REVIEW");
        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = TRUE;
        if (!SetFileInformationByHandle(file.get(), FileDispositionInfo, &disposition, sizeof(disposition)))
            return QStringLiteral("MANUAL_REVIEW");
    }
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND)
        return QStringLiteral("REMOVED");
    return QStringLiteral("MANUAL_REVIEW");
}

struct Transaction
{
    QString operation;
    QString filename;
    QString phase;
    QString stagingName;
    QString nativeStageIdentity;
    QString destinationPath;
    QString destinationDirectoryIdentity;
    QJsonObject intent;
    QJsonObject payload;
    bool cleanupFailed = false;
};

bool validPayload(const QJsonObject &record)
{
    static const QRegularExpression digest(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    const auto size = record.value("size");
    const auto length = size.toInteger(-1);
    return size.isDouble() && length >= 0 && length <= MaxBytes
        && digest.match(record.value("sha256").toString()).hasMatch();
}

bool follow(const QString &previous, const QString &phase, bool retry)
{
    if (previous.isEmpty())
        return phase == "prepare" || phase == "intent" || phase == "outcome";
    if (previous == "prepare")
        return phase == "staged" || phase == "outcome" || phase == "recovery";
    if (previous == "staged")
        return phase == "intent" || phase == "outcome" || phase == "recovery";
    if (previous == "intent")
        return phase == "outcome" || phase == "recovery";
    return (previous == "outcome" || previous == "recovery") && retry && phase == "cleanup";
}

bool acceptRecord(const QByteArray &line, QMap<QString, Transaction> &transactions)
{
    QJsonParseError parse{};
    const auto doc = QJsonDocument::fromJson(line, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const auto record = doc.object();
    if (!record.value("utc").isString() || !record.value("operation").isString()
            || !record.value("status").isString() || !record.contains("filename"))
        return false;
    const auto operation = record.value("operation").toString();
    if (!record.contains("transaction_id"))
        return !record.contains("phase") &&
            (operation == "list_files" || operation == "read_file" || operation == "file_info");

    static const QRegularExpression txPattern(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    const auto tx = record.value("transaction_id").toString();
    const auto name = record.value("filename").toString();
    const auto phase = record.value("phase").toString();
    if (!txPattern.match(tx).hasMatch() || !record.value("filename").isString()
            || (operation != "create_file" && operation != "replace_file"))
        return false;

    const auto destination = record.value("destination_path").toString();
    const auto directoryIdentity = record.value("destination_directory_identity").toString();
    if (record.contains("destination_path") || record.contains("destination_directory_identity")) {
        static const QRegularExpression token(QStringLiteral("\\A[0-9a-f]{40}\\z"));
        const QString grant = u'@' + destination;
        bool aliasMatches = externalAlias(grant) == name;
        const qsizetype slash = name.indexOf(u'/', 7);
        if (!aliasMatches && slash >= 0) {
            const auto relative = name.mid(slash + 1);
            if (validExternalRelativePath(relative) && destination.endsWith(u'/' + relative)) {
                const QString folderGrant = u'+' + destination.left(destination.size() - relative.size() - 1);
                aliasMatches = externalGrant(folderGrant) && externalAlias(folderGrant) == name.left(slash);
            }
        }
        if (!externalWriteGrant(grant) || !aliasMatches || !token.match(directoryIdentity).hasMatch())
            return false;
    }

    auto &entry = transactions[tx];
    if (!follow(entry.phase, phase, entry.cleanupFailed)
            || (!entry.phase.isEmpty() && (entry.operation != operation || entry.filename != name
                || entry.destinationPath != destination || entry.destinationDirectoryIdentity != directoryIdentity)))
        return false;
    if (phase == "prepare" || phase == "staged" || phase == "intent") {
        if ((destination.isEmpty() && !validName(name)) || !validPayload(record))
            return false;
        if (!entry.payload.isEmpty() && (entry.payload.value("size") != record.value("size")
                || entry.payload.value("sha256") != record.value("sha256")))
            return false;
        entry.payload = record;
    }
    if (phase == "prepare" && record.value("staging_name").toString() != ".fileexchange-" + tx + ".tmp")
        return false;
    if (phase == "prepare")
        entry.stagingName = record.value("staging_name").toString();
    if (record.contains("native_staging_identity")) {
        static const QRegularExpression token(QStringLiteral("\\A[0-9a-f]{40}\\z"));
        const auto identity = record.value("native_staging_identity").toString();
        if (phase != "staged" || !token.match(identity).hasMatch())
            return false;
        entry.nativeStageIdentity = identity;
    }
    entry.destinationPath = destination;
    entry.destinationDirectoryIdentity = directoryIdentity;
    entry.operation = operation;
    entry.filename = name;
    entry.phase = phase;
    entry.cleanupFailed = record.value("cleanup_failed").toBool();
    if (phase == "intent")
        entry.intent = record;
    return true;
}

Grant readGrant(const QDir &folder, const QString &name, bool reading)
{
    const auto path = nativePath(folder, name);
    const FileHandle marker(CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (marker.get() == INVALID_HANDLE_VALUE
            || !GetFileInformationByHandle(marker.get(), &info) || !plainFile(marker.get(), info))
        return {};
    const auto size = fileSize(info);
    if (size == 0 || size > MaxBytes)
        return {};
    QByteArray data(static_cast<qsizetype>(size), '\0');
    DWORD count = 0;
    if (!ReadFile(marker.get(), data.data(), static_cast<DWORD>(size), &count, nullptr) || count != size)
        return {};
    const auto document = QJsonDocument::fromJson(data);
    if (!document.isArray())
        return {};
    Grant grant;
    const auto grantEntries = document.array();
    for (const auto &entry : grantEntries) {
        const auto value = entry.toString();
        if (reading ? externalGrant(value) : externalWriteGrant(value))
            grant.external.insert(externalAlias(value), value);
        else if (value == QStringLiteral("*") || validName(value))
            grant.entries.append(value);
        else
            return {};
    }
    return grant;
}

bool validBase64(const QString &text)
{
    if (text.size() % 4 != 0)
        return false;
    const qsizetype padding = text.endsWith(QStringLiteral("==")) ? 2 : text.endsWith(u'=') ? 1 : 0;
    for (qsizetype i = 0; i < text.size() - padding; ++i) {
        const auto value = text.at(i).unicode();
        if (!((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z')
                || (value >= '0' && value <= '9') || value == '+' || value == '/'))
            return false;
    }
    return true;
}

bool writeStage(HANDLE file, const QByteArray &data)
{
    const DWORD size = static_cast<DWORD>(data.size());
    DWORD total = 0;
    while (total < size) {
        DWORD written = 0;
        if (!WriteFile(file, data.constData() + total, size - total, &written, nullptr) || written == 0)
            return false;
        total += written;
    }
    return FlushFileBuffers(file);
}

QString observe(const QDir &exchange, const QString &name, const Transaction &entry)
{
    const auto actual = inspect(exchange, name, false);
    if (!actual.value("success").toBool())
        return actual.value("status") == QStringLiteral("NOT_FOUND")
            ? QStringLiteral("MISSING") : QStringLiteral("UNREADABLE");
    const bool newMatch = actual.value("size") == entry.intent.value("size")
        && actual.value("sha256") == entry.intent.value("sha256");
    const bool oldMatch = actual.value("size") == entry.intent.value("old_size")
        && actual.value("sha256") == entry.intent.value("old_sha256");
    if (newMatch && oldMatch)
        return QStringLiteral("MATCHES_BOTH");
    if (newMatch)
        return QStringLiteral("MATCHES_NEW");
    if (oldMatch)
        return QStringLiteral("MATCHES_OLD");
    return QStringLiteral("DIFFERENT");
}
} // namespace

QJsonObject inspectRecovery(const QString &folder, bool reconcile)
{
    const QDir root(folder);
    const QDir exchange(root.filePath(QStringLiteral("Exchange")));
    if (!ordinaryDirectory(QDir::toNativeSeparators(root.absolutePath()).toStdWString())
            || !ordinaryDirectory(nativePath(root, QStringLiteral("Exchange")))
            || !ordinaryDirectory(nativePath(root, QStringLiteral("Logs"))))
        return failure("UNSAFE_DIRECTORY");

    const auto path = nativePath(root, QStringLiteral("Logs/transactions.jsonl"));
    const DWORD access = reconcile ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
    const FileHandle log(CreateFileW(path.c_str(), access, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (log.get() == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_NOT_FOUND)
        return failure("IO_ERROR");

    QMap<QString, Transaction> transactions;
    if (log.get() != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(log.get(), &info) || !plainFile(log.get(), info))
            return failure("UNSAFE_LOG");
        QByteArray line;
        char buffer[4096];
        for (;;) {
            DWORD size = 0;
            if (!ReadFile(log.get(), buffer, sizeof(buffer), &size, nullptr))
                return failure("IO_ERROR");
            if (size == 0)
                break;
            for (DWORD i = 0; i < size; ++i) {
                if (buffer[i] == '\n') {
                    if (!acceptRecord(line, transactions))
                        return failure("INVALID_LOG");
                    line.clear();
                } else {
                    if (line.size() >= 64 * 1024)
                        return failure("INVALID_LOG");
                    line.append(buffer[i]);
                }
            }
        }
        if (!line.isEmpty())
            return failure("TORN_LOG");
    }

    QJsonArray pending;
    QJsonArray recorded;
    for (auto it = transactions.cbegin(); it != transactions.cend(); ++it) {
        const auto &entry = it.value();
        if (entry.phase == "outcome" || entry.phase == "recovery" || entry.phase == "cleanup") {
            if (entry.cleanupFailed)
                pending.append(QJsonObject{{"transaction_id", it.key()}, {"phase", entry.phase},
                                           {"status", "CLEANUP_REVIEW"}});
            continue;
        }
        const bool attempted = entry.phase == "intent";
        QJsonObject item{{"transaction_id", it.key()}, {"phase", entry.phase},
                         {"filename", entry.filename},
                         {"status", attempted ? "COMMIT_UNKNOWN" : "INTERRUPTED_BEFORE_COMMIT"},
                         {"committed", attempted ? QJsonValue(QJsonValue::Null) : QJsonValue(false)}};
        QDir destinationDirectory = exchange;
        QString filename = entry.filename;
        DirectoryHandles ancestors;
        if (!entry.destinationPath.isEmpty()) {
            const QFileInfo destination(entry.destinationPath);
            destinationDirectory = destination.absoluteDir();
            filename = destination.fileName();
            BY_HANDLE_FILE_INFORMATION info{};
            if (!pinDirectory(destinationDirectory.absolutePath(), ancestors).isEmpty()
                    || !GetFileInformationByHandle(ancestors.back()->get(), &info)
                    || stageIdentity(info) != entry.destinationDirectoryIdentity) {
                item.insert("status", "DESTINATION_DIRECTORY_CHANGED");
                pending.append(item);
                continue;
            }
            item.insert("destination_path", entry.destinationPath);
            item.insert("destination_directory_identity", entry.destinationDirectoryIdentity);
        }
        if (attempted)
            item.insert(QStringLiteral("observation"), observe(destinationDirectory, filename, entry));
        if (reconcile) {
            const QString cleanup = reconcileStage(destinationDirectory, entry.stagingName, entry.nativeStageIdentity);
            if (cleanup == "ABSENT" || cleanup == "REMOVED") {
                QJsonObject record = item;
                record.insert(QStringLiteral("phase"), QStringLiteral("recovery"));
                record.insert(QStringLiteral("operation"), entry.operation);
                record.insert(QStringLiteral("utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                record.insert(QStringLiteral("cleanup"), cleanup);
                record.insert(QStringLiteral("cleanup_failed"), false);
                if (!appendRecord(log.get(), record)) {
                    auto response = failure("LOG_ERROR");
                    response.insert(QStringLiteral("recorded"), recorded);
                    return response;
                }
                recorded.append(record);
                continue;
            }
            item.insert(QStringLiteral("cleanup"), cleanup);
        }
        pending.append(item);
    }
    QJsonObject response{{"success", true}, {"status", "OK"}, {"pending", pending}};
    if (reconcile)
        response.insert(QStringLiteral("recorded"), recorded);
    return response;
}

void ReadBackend::recoverOnStartup()
{
    recoveryEnabled_ = true;
    const auto report = inspectRecovery(folder_.absolutePath(), true);
    if (!report.value("success").toBool()) {
        recoveryFault_ = report.value("status").toString();
        return;
    }

    pendingRecovery_ = static_cast<int>(report.value("pending").toArray().size());
    const QDir exchange(folder_.filePath(QStringLiteral("Exchange")));
    const auto pattern = nativePath(exchange, QStringLiteral(".fileexchange-*.tmp"));
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
    if (search != INVALID_HANDLE_VALUE) {
        FindClose(search);
        recoveryFault_ = QStringLiteral("MANUAL_REVIEW_REQUIRED");
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        recoveryFault_ = QStringLiteral("IO_ERROR");
    } else if (pendingRecovery_ != 0) {
        recoveryFault_ = QStringLiteral("MANUAL_REVIEW_REQUIRED");
    }
}

QJsonObject ReadBackend::recoveryStatus() const
{
    return {{"startup_recovery", recoveryEnabled_},
            {"recovery_fault", recoveryFault_.isEmpty()
                ? QJsonValue(QJsonValue::Null) : QJsonValue(recoveryFault_)},
            {"pending_recovery_count", pendingRecovery_}};
}

QJsonObject inspectStagingIdentity(const QString &folder, const QString &name)
{
    if (!validStageName(name))
        return failure("INVALID_STAGING_NAME");
    const QDir exchange(QDir(folder).filePath(QStringLiteral("Exchange")));
    if (!ordinaryDirectory(QDir::toNativeSeparators(exchange.absolutePath()).toStdWString()))
        return failure("UNSAFE_DIRECTORY");
    const auto path = nativePath(exchange, name);
    const FileHandle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE)
        return pathError(GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info) || !plainFile(file.get(), info))
        return failure("UNSAFE_FILE");
    const auto identity = stageIdentity(info);
    if (identity.isEmpty())
        return failure("UNSAFE_FILE");
    return {{"success", true}, {"status", "OK"}, {"native_staging_identity", identity}};
}

bool ReadBackend::writeGrantPermits(const QString &name) const
{
    const auto grant = readGrant(folder_, QStringLiteral("write.grants.json"), false);
    return name.startsWith(QStringLiteral("shared/"))
        ? !grant.externalPath(name).isEmpty() : grant.permits(name);
}

bool ReadBackend::writeAuthorized() const
{
    return unlocked_ && recoveryEnabled_ && !logFault_ && recoveryFault_.isEmpty()
        && writeGrantPermits({});
}

QJsonArray ReadBackend::writeFolders() const
{
    QJsonArray folders;
    if (!writeAuthorized())
        return folders;
    const auto grant = readGrant(folder_, QStringLiteral("write.grants.json"), false);
    for (auto it = grant.external.cbegin(); it != grant.external.cend(); ++it) {
        if (it.value().startsWith(u'+'))
            folders.append(QJsonObject{{"prefix", it.key() + u'/'},
                                       {"display_name", QFileInfo(it.value().mid(1)).fileName()}});
    }
    return folders;
}

QJsonObject ReadBackend::write(const QString &operation, const QString &name, const QString &encoded,
                              const QString &checksum, const QString &expectedOld)
{
    if (logFault_ || !recoveryEnabled_ || !recoveryFault_.isEmpty())
        return failure("RECOVERY_REQUIRED");

    const bool replace = operation == "replace_file";
    QString tx = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tx.remove(u'-');
    QJsonObject record{{"transaction_id", tx}, {"committed", false}};
    QJsonObject response;
    QString stage;
    QString identity;
    QDir directory(folder_.filePath(QStringLiteral("Exchange")));
    QString filename = name;
    DirectoryHandles ancestors;
    const bool external = name.startsWith(QStringLiteral("shared/"));
    static const QRegularExpression checksumPattern(QStringLiteral("\\A[0-9a-fA-F]{64}\\z"));
    if (!unlocked_ || (!authorized() && !writeGrantPermits({})))
        response = failure("ACCESS_DENIED");
    else if (!writeGrantPermits(name))
        response = failure("WRITE_ACCESS_DENIED");
    else if (!external && !validName(name))
        response = failure("INVALID_FILENAME");
    else if (!checksumPattern.match(checksum).hasMatch()
             || (replace && !checksumPattern.match(expectedOld).hasMatch()))
        response = failure("INVALID_CHECKSUM");
    else if (encoded.size() > 4 * ((MaxBytes + 2) / 3))
        response = failure("FILE_TOO_LARGE");
    else {
        const bool validEncoding = validBase64(encoded);
        const auto data = validEncoding ? QByteArray::fromBase64(encoded.toLatin1()) : QByteArray{};
        const auto digest = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        if (!validEncoding)
            response = failure("INVALID_BASE64");
        else if (data.size() > MaxBytes)
            response = failure("FILE_TOO_LARGE");
        else if (digest != checksum.toLower())
            response = failure("CHECKSUM_MISMATCH");
        else {
            record.insert(QStringLiteral("size"), static_cast<int>(data.size()));
            record.insert(QStringLiteral("sha256"), digest);
            if (replace)
                record.insert(QStringLiteral("expected_existing_sha256"), expectedOld.toLower());
            if (external) {
                const auto grant = readGrant(folder_, QStringLiteral("write.grants.json"), false);
                const auto path = grant.externalPath(name);
                if (path.isEmpty()) {
                    response = failure("WRITE_ACCESS_DENIED");
                } else {
                    const QFileInfo target(path);
                    directory = target.absoluteDir();
                    filename = target.fileName();
                    response = pinDirectory(directory.absolutePath(), ancestors);
                    if (response.isEmpty()) {
                        BY_HANDLE_FILE_INFORMATION directoryInfo{};
                        QString directoryIdentity;
                        if (GetFileInformationByHandle(ancestors.back()->get(), &directoryInfo))
                            directoryIdentity = stageIdentity(directoryInfo);
                        const auto fixturePath = nativePath(folder_, QStringLiteral("."));
                        const FileHandle fixture(CreateFileW(fixturePath.c_str(), FILE_READ_ATTRIBUTES,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
                        BY_HANDLE_FILE_INFORMATION fixtureInfo{};
                        QString fixtureIdentity;
                        if (fixture.get() != INVALID_HANDLE_VALUE
                                && GetFileInformationByHandle(fixture.get(), &fixtureInfo))
                            fixtureIdentity = stageIdentity(fixtureInfo);
                        bool insideFixture = false;
                        for (const auto &ancestor : ancestors) {
                            BY_HANDLE_FILE_INFORMATION info{};
                            if (!GetFileInformationByHandle(ancestor->get(), &info)
                                    || stageIdentity(info) == fixtureIdentity)
                                insideFixture = true;
                        }
                        if (directoryIdentity.isEmpty() || fixtureIdentity.isEmpty()) {
                            response = failure("UNSAFE_DIRECTORY");
                        } else if (insideFixture) {
                            response = failure("WRITE_ACCESS_DENIED");
                        } else {
                            record.insert("destination_path", path);
                            record.insert("destination_directory_identity", directoryIdentity);
                        }
                    }
                }
            }
            if (response.isEmpty())
                response = writeStaged(operation, name, directory, filename, data, record, stage, identity);
        }
    }

    if (!stage.isEmpty()) {
        const auto cleanup = reconcileStage(directory, stage, identity);
        if (cleanup != "REMOVED" && cleanup != "ABSENT") {
            record.insert(QStringLiteral("cleanup_failed"), true);
            recoveryFault_ = QStringLiteral("MANUAL_REVIEW_REQUIRED");
        }
    }
    record.remove(QStringLiteral("native_staging_identity"));
    record.insert(QStringLiteral("status"), response.value("status"));
    record.insert(QStringLiteral("phase"), QStringLiteral("outcome"));
    const bool committed = record.value("committed").toBool();
    if (logFault_ || !audit(operation, name, record)) {
        logFault_ = true;
        response = failure(committed ? "COMMITTED_UNVERIFIED" : "LOG_ERROR");
    }
    if (replace && record.contains("expected_existing_sha256"))
        response.insert(QStringLiteral("expected_existing_sha256"), record.value("expected_existing_sha256"));
    if (record.contains("old_sha256")) {
        response.insert(QStringLiteral("old_sha256"), record.value("old_sha256"));
        response.insert(QStringLiteral("old_size"), record.value("old_size"));
    }
    response.insert(QStringLiteral("transaction_id"), tx);
    response.insert(QStringLiteral("committed"), committed);
    response.insert(QStringLiteral("phase"), QStringLiteral("outcome"));
    return response;
}

QJsonObject ReadBackend::writeStaged(const QString &operation, const QString &name, const QDir &exchange,
                                    const QString &filename, const QByteArray &data,
                                    QJsonObject &record, QString &stage, QString &identity)
{
    const auto directoryPath = QDir::toNativeSeparators(exchange.absolutePath()).toStdWString();
    if (!ordinaryDirectory(directoryPath))
        return failure("UNSAFE_DIRECTORY");
    const FileHandle pinned(CreateFileW(directoryPath.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    BY_HANDLE_FILE_INFORMATION directoryInfo{};
    if (pinned.get() == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pinned.get(), &directoryInfo)
            || !(directoryInfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            || (directoryInfo.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return failure("UNSAFE_DIRECTORY");
    const auto destination = nativePath(exchange, filename);
    const bool replace = operation == "replace_file";
    if (replace) {
        const auto existing = inspect(exchange, filename, false);
        if (!existing.value("success").toBool())
            return existing;
        record.insert(QStringLiteral("old_size"), existing.value("size"));
        record.insert(QStringLiteral("old_sha256"), existing.value("sha256"));
        if (record.value("old_sha256") != record.value("expected_existing_sha256"))
            return failure("FILE_CHANGED");
    } else if (GetFileAttributesW(destination.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return failure("FILE_ALREADY_EXISTS");
    }
    const auto stagingName = QStringLiteral(".fileexchange-") + record.value("transaction_id").toString() + ".tmp";
    const auto source = nativePath(exchange, stagingName);
    record.insert(QStringLiteral("staging_name"), stagingName);
    record.insert(QStringLiteral("status"), QStringLiteral("PENDING"));
    record.insert(QStringLiteral("phase"), QStringLiteral("prepare"));
    if (!audit(operation, name, record)) {
        logFault_ = true;
        return failure("LOG_ERROR");
    }
    {
        const FileHandle file(CreateFileW(source.c_str(), GENERIC_READ | GENERIC_WRITE,
            0, nullptr, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (file.get() == INVALID_HANDLE_VALUE)
            return failure("WRITE_FAILED");
        stage = stagingName;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file.get(), &info) || !plainFile(file.get(), info))
            return failure("UNSAFE_FILE");
        identity = stageIdentity(info);
        if (identity.isEmpty())
            return failure("UNSAFE_FILE");
        record.insert(QStringLiteral("phase"), QStringLiteral("staged"));
        record.insert(QStringLiteral("native_staging_identity"), identity);
        if (!audit(operation, name, record)) {
            logFault_ = true;
            return failure("LOG_ERROR");
        }
        if (!writeStage(file.get(), data))
            return failure("WRITE_FAILED");
    }

    const auto prepared = inspect(exchange, stagingName, true);
    if (prepared.value("data_base64").toString().toLatin1() != data.toBase64()
            || !prepared.value("success").toBool())
        return failure("STAGING_CHANGED");
    record.remove(QStringLiteral("native_staging_identity"));
    record.insert(QStringLiteral("phase"), QStringLiteral("intent"));
    if (!audit(operation, name, record)) {
        logFault_ = true;
        return failure("LOG_ERROR");
    }

    const FileHandle staged(CreateFileW(source.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (staged.get() == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(staged.get(), &info)
            || !plainFile(staged.get(), info) || stageIdentity(info) != identity)
        return failure("STAGING_CHANGED");
    if (!unlocked_ || (!authorized() && !writeGrantPermits({})))
        return failure("ACCESS_DENIED");
    if (!writeGrantPermits(name))
        return failure("WRITE_ACCESS_DENIED");
    if (replace) {
        const auto current = inspect(exchange, filename, false);
        if (!current.value("success").toBool())
            return current;
        if (current.value("sha256") != record.value("expected_existing_sha256"))
            return failure("FILE_CHANGED");
        if (!unlocked_ || (!authorized() && !writeGrantPermits({})))
            return failure("ACCESS_DENIED");
        if (!writeGrantPermits(name))
            return failure("WRITE_ACCESS_DENIED");
    }
    if (!MoveFileExW(source.c_str(), destination.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)) {
        const DWORD err = GetLastError();
        return failure(!replace && (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS)
                       ? "FILE_ALREADY_EXISTS" : "WRITE_FAILED");
    }

    record.insert(QStringLiteral("committed"), true);
    stage.clear();
    auto result = inspect(exchange, filename, true);
    if (!result.value("success").toBool()
            || result.value("data_base64").toString().toLatin1() != data.toBase64())
        return failure("COMMITTED_UNVERIFIED");
    result.insert(QStringLiteral("filename"), name);
    result.remove(QStringLiteral("encoding"));
    result.remove(QStringLiteral("data_base64"));
    return result;
}
