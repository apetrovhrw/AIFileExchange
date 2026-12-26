#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>

#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <bcrypt.h>

namespace {
constexpr ULONG Iterations = 600000;
constexpr qsizetype MaxPassword = 16384;

bool derive(QByteArray &password, QByteArray &saltBytes, QByteArray &derived)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
                                    BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0)
        return false;
    const auto status = BCryptDeriveKeyPBKDF2(algorithm,
        reinterpret_cast<PUCHAR>(password.data()), static_cast<ULONG>(password.size()),
        reinterpret_cast<PUCHAR>(saltBytes.data()), static_cast<ULONG>(saltBytes.size()),
        Iterations, reinterpret_cast<PUCHAR>(derived.data()), static_cast<ULONG>(derived.size()), 0);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return status >= 0;
}

int setup(const QString &folder, QByteArray &password)
{
    QByteArray salt(16, '\0');
    QByteArray verifier(32, '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(salt.data()),
                        static_cast<ULONG>(salt.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0
            || !derive(password, salt, verifier))
        return 5;
    const QJsonObject configuration{{"format", 1},
        {"salt", QString::fromLatin1(salt.toBase64())},
        {"verifier", QString::fromLatin1(verifier.toBase64())}};
    SecureZeroMemory(verifier.data(), static_cast<SIZE_T>(verifier.size()));
    const QByteArray bytes = QJsonDocument(configuration).toJson(QJsonDocument::Compact);
    QFile file(QDir(folder).filePath(QStringLiteral("local_unlock.json")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return file.exists() ? 9 : 5;
    const bool written = file.write(bytes) == bytes.size() && file.flush();
    file.close();
    return written ? 0 : 5;
}

int verify(const QString &folder, QByteArray &password)
{
    QFile config(QDir(folder).filePath(QStringLiteral("local_unlock.json")));
    if (!config.exists())
        return 4;
    if (!config.open(QIODevice::ReadOnly) || config.size() > 4096)
        return 5;
    const auto settings = QJsonDocument::fromJson(config.read(4097)).object();
    if (settings.value("format").toInt(-1) != 1)
        return 5;
    const auto salt = QByteArray::fromBase64Encoding(settings.value("salt").toString().toLatin1(),
                                                     QByteArray::AbortOnBase64DecodingErrors);
    const auto expected = QByteArray::fromBase64Encoding(settings.value("verifier").toString().toLatin1(),
                                                         QByteArray::AbortOnBase64DecodingErrors);
    if (!salt || !expected || salt.decoded.size() != 16 || expected.decoded.size() != 32)
        return 5;

    auto saltBytes = salt.decoded;
    QByteArray derived(32, '\0');
    if (!derive(password, saltBytes, derived))
        return 5;
    unsigned int difference = 0;
    for (qsizetype i = 0; i < derived.size(); ++i)
        difference |= static_cast<unsigned char>(derived.at(i) ^ expected.decoded.at(i));
    SecureZeroMemory(derived.data(), static_cast<SIZE_T>(derived.size()));
    return difference == 0 ? 0 : 3;
}

bool ownProcessTree()
{
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr)
        return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
            || !AssignProcessToJobObject(job, GetCurrentProcess())) {
        CloseHandle(job);
        return false;
    }
    // Keep this noninheritable handle until process exit so Stop terminates the tree.
    return true;
}
} // namespace

int main(int argc, char **argv)
{
    const QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    const bool verifyOnly = args.size() == 3 && args[1] == "--verify-only";
    const bool setupOnly = args.size() == 3 && args[1] == "--setup";
    if (!verifyOnly && !setupOnly && args.size() != 4)
        return 2;
    const QString folder = verifyOnly || setupOnly ? args[2] : args[1];
    if (!QDir::isAbsolutePath(folder) || _setmode(_fileno(stdin), _O_BINARY) == -1)
        return 2;
    QByteArray password(MaxPassword + 1, '\0');
    const auto size = std::fread(password.data(), 1, password.size(), stdin);
    const bool validInput = !std::ferror(stdin) && size != 0 && size <= MaxPassword;
    password.resize(size);
    const int verification = validInput ? (setupOnly ? setup(folder, password) : verify(folder, password)) : 3;
    SecureZeroMemory(password.data(), static_cast<SIZE_T>(password.size()));
    password.clear();
    if (verification != 0 || verifyOnly || setupOnly)
        return verification;

    const QFileInfo tunnel(args[2]);
    if (!tunnel.isAbsolute() || !tunnel.isFile() || args[3].isEmpty())
        return 7;
    if (!ownProcessTree())
        return 6;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("FILEEXCHANGE_LOCAL_UNLOCK"), QStringLiteral("1"));
    QProcess process;
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(tunnel.absolutePath());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(tunnel.absoluteFilePath(), {QStringLiteral("run"), QStringLiteral("--profile"), args[3]});
    if (!process.waitForStarted())
        return 7;
    if (!process.waitForFinished(-1) && process.state() != QProcess::NotRunning)
        return 8;
    if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0)
        return 0;
    std::fprintf(stderr, "tunnel-client exited with code %d\n", process.exitCode());
    return 8;
}
