#include "read_backend.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <cstdio>
#include <memory>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
constexpr qsizetype MaxLine = 64 * 1024;
constexpr auto ProtocolVersion = "2025-11-25";

QJsonObject result(const QJsonValue &id, const QJsonObject &body)
{
    return {{"jsonrpc", "2.0"}, {"id", id}, {"result", body}};
}

QJsonObject error(const QJsonValue &id, int code, const QString &message)
{
    return {{"jsonrpc", "2.0"}, {"id", id},
            {"error", QJsonObject{{"code", code}, {"message", message}}}};
}

QJsonObject schema(const QJsonObject &properties, const QJsonArray &required)
{
    return {{"type", "object"}, {"properties", properties},
            {"required", required}, {"additionalProperties", false}};
}

QJsonArray tools(bool files, bool allowCreate, bool allowReplace)
{
    QJsonArray list{
        QJsonObject{{"name", "server_info"},
                    {"description", "Identify this local native MCP probe."},
                    {"inputSchema", schema({}, {})}},
        QJsonObject{{"name", "echo"},
                    {"description", "Return the provided string."},
                    {"inputSchema", schema({{"text", QJsonObject{{"type", "string"}}}}, {"text"})}},
    };
    if (files) {
        const auto fileSchema = schema({{"filename", QJsonObject{{"type", "string"}}}}, {"filename"});
        list.append(QJsonObject{{"name", "list_files"}, {"inputSchema", schema({}, {})}});
        list.append(QJsonObject{{"name", "file_info"}, {"inputSchema", fileSchema}});
        list.append(QJsonObject{{"name", "read_file"}, {"inputSchema", fileSchema}});
    }
    if (allowCreate) {
        const QJsonObject stringType{{"type", "string"}};
        list.append(QJsonObject{{"name", "create_file"},
            {"description", "Create a new fixture file without overwriting."},
            {"inputSchema", schema({{"filename", stringType}, {"data_base64", stringType},
                                    {"sha256", stringType}}, {"filename", "data_base64", "sha256"})}});
    }
    if (allowReplace) {
        const QJsonObject stringType{{"type", "string"}};
        list.append(QJsonObject{{"name", "replace_file"},
            {"description", "Replace an existing fixture file only if its SHA-256 matches."},
            {"inputSchema", schema({{"filename", stringType}, {"data_base64", stringType},
                                    {"sha256", stringType}, {"expected_existing_sha256", stringType}},
                                   {"filename", "data_base64", "sha256", "expected_existing_sha256"})}});
    }
    return list;
}

class Session
{
public:
    Session(bool diagnostic, ReadBackend *backend, bool allowCreate, bool allowReplace)
        : diagnostic_(diagnostic), backend_(backend), allowCreate_(allowCreate), allowReplace_(allowReplace) {}

    QJsonObject dispatch(const QJsonDocument &document)
    {
        if (!document.isObject())
            return error(QJsonValue::Null, -32600, QStringLiteral("Invalid request"));
        const auto request = document.object();
        const auto id = request.value("id");
        const auto method = request.value("method");
        if (request.value("jsonrpc") != QStringLiteral("2.0") || !method.isString()
                || (!id.isUndefined() && !id.isString() && !id.isDouble()))
            return error(QJsonValue::Null, -32600, QStringLiteral("Invalid request"));

        if (id.isUndefined()) {
            if (state_ == State::Negotiated && method == QStringLiteral("notifications/initialized"))
                state_ = State::Ready;
            return {};
        }
        if (method == QStringLiteral("ping"))
            return result(id, {});
        const auto params = request.value("params");
        if (!params.isUndefined() && !params.isObject())
            return error(id, -32602, QStringLiteral("Invalid params"));
        if (method == QStringLiteral("initialize")) {
            if (state_ != State::New)
                return error(id, -32600, QStringLiteral("Session already initialized"));
            const auto input = params.toObject();
            if (!input.value("protocolVersion").isString()
                    || !input.value("capabilities").isObject()
                    || !input.value("clientInfo").isObject())
                return error(id, -32602, QStringLiteral("Invalid initialize params"));
            state_ = State::Negotiated;
            return result(id, {{"protocolVersion", ProtocolVersion},
                               {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                               {"serverInfo", QJsonObject{{"name", "FileExchangeServer"},
                                                          {"version", "0.3.1"}}}});
        }
        if (state_ != State::Ready && !diagnostic_)
            return error(id, -32000, QStringLiteral("Session is not initialized"));
        if (method == QStringLiteral("tools/list"))
            return result(id, {{"tools", tools(backend_ != nullptr, allowCreate_, allowReplace_)}});
        if (method == QStringLiteral("tools/call"))
            return call(id, params.toObject());
        return error(id, -32601, QStringLiteral("Method not found"));
    }

private:
    enum class State { New, Negotiated, Ready };

    QJsonObject call(const QJsonValue &id, const QJsonObject &params)
    {
        const auto name = params.value("name");
        const auto args = params.value("arguments");
        if (!name.isString() || (!args.isUndefined() && !args.isObject()))
            return error(id, -32602, QStringLiteral("Invalid tool call"));
        const auto input = args.toObject();
        QJsonObject output;
        if (name == QStringLiteral("server_info") && input.isEmpty()) {
            output = {{"name", "FileExchangeServer"}, {"version", "0.3.1"},
                      {"implementation", "Qt/C++"}, {"file_access", backend_ && backend_->authorized()}, {"write_access", allowCreate_ && backend_ && backend_->writeAuthorized()}};
            if (backend_) {
                if (allowCreate_) {
                    const auto folders = backend_->writeFolders();
                    if (!folders.isEmpty())
                        output.insert(QStringLiteral("write_folders"), folders);
                }
                const auto recovery = backend_->recoveryStatus();
                for (auto it = recovery.constBegin(); it != recovery.constEnd(); ++it)
                    output.insert(it.key(), it.value());
            }
            if (diagnostic_) {
                QString handshake = QStringLiteral("no_initialize");
                if (state_ == State::Negotiated)
                    handshake = QStringLiteral("initialize_only");
                else if (state_ == State::Ready)
                    handshake = QStringLiteral("initialized");
                output.insert(QStringLiteral("stdio_session"), handshake);
            }
        } else if (name == QStringLiteral("echo") && input.size() == 1 && input.value("text").isString()) {
            output = {{"text", input.value("text")}};
        } else if (backend_ && name == QStringLiteral("list_files") && input.isEmpty()) {
            output = backend_->execute(name.toString(), {});
        } else if (backend_ && (name == QStringLiteral("file_info") || name == QStringLiteral("read_file"))
                   && input.size() == 1 && input.value("filename").isString()) {
            output = backend_->execute(name.toString(), input.value("filename").toString());
        } else if (backend_ && (name == QStringLiteral("create_file") || name == QStringLiteral("replace_file"))) {
            const bool replace = name == QStringLiteral("replace_file");
            const auto expectedOld = input.value("expected_existing_sha256");
            if ((replace ? !allowReplace_ : !allowCreate_)
                    || input.size() != (replace ? 4 : 3) || !input.value("filename").isString()
                    || !input.value("data_base64").isString() || !input.value("sha256").isString()
                    || (replace && !expectedOld.isString()))
                return error(id, -32602, QStringLiteral("Unknown tool or invalid arguments"));
            output = backend_->write(name.toString(), input.value("filename").toString(),
                                     input.value("data_base64").toString(), input.value("sha256").toString(),
                                     expectedOld.toString());
        } else {
            return error(id, -32602, QStringLiteral("Unknown tool or invalid arguments"));
        }
        const auto serialized = QJsonDocument(output).toJson(QJsonDocument::Compact);
        return result(id, {{"content", QJsonArray{QJsonObject{{"type", "text"},
                                {"text", QString::fromUtf8(serialized)}}}},
                           {"structuredContent", output}});
    }

    const bool diagnostic_;
    ReadBackend *backend_;
    const bool allowCreate_;
    const bool allowReplace_;
    State state_ = State::New;
};

bool send(const QJsonObject &response)
{
    if (response.isEmpty())
        return true;
    QByteArray line = QJsonDocument(response).toJson(QJsonDocument::Compact);
    line.append('\n');
    return std::fwrite(line.constData(), 1, line.size(), stdout) == static_cast<size_t>(line.size())
        && std::fflush(stdout) == 0;
}
} // namespace

int main(int argc, char **argv)
{
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1)
        return 1;
#endif
    const QCoreApplication application(argc, argv);
    auto options = application.arguments().mid(1);
    if (options.size() == 3 && options[0] == "--staging-identity") {
        if (!QDir::isAbsolutePath(options[1]))
            return 2;
        return send(inspectStagingIdentity(QDir::cleanPath(options[1]), options[2])) ? 0 : 1;
    }
    const bool reconcile = options.size() == 2 && options[0] == "--reconcile-fixture";
    if (options.size() == 2 && (options[0] == "--inspect-recovery" || reconcile)) {
        if (!QDir::isAbsolutePath(options[1]))
            return 2;
        return send(inspectRecovery(QDir::cleanPath(options[1]), reconcile)) ? 0 : 1;
    }
    const bool diagnostic = !options.isEmpty() && options.first() == "--tunnel-diagnostic";
    if (diagnostic)
        options.removeFirst();
    const bool allowReplace = options.size() == 4 && options.last() == "--enable-writes";
    const bool allowCreate = allowReplace || (options.size() == 4 && options.last() == "--enable-create");
    if (allowCreate)
        options.removeLast();
    const bool startupRecovery = options.size() == 3 && options.last() == "--recover-on-startup";
    if (startupRecovery)
        options.removeLast();
    if (allowCreate && !startupRecovery)
        return 2;
    std::unique_ptr<ReadBackend> backend;
    if (!options.isEmpty()) {
        if (options.size() != 2 || options[0] != "--read-fixture" || !QDir::isAbsolutePath(options[1]))
            return 2;
        backend = std::make_unique<ReadBackend>(QDir::cleanPath(options[1]));
        if (!backend->resetMarkers()) {
            std::fputs("Could not reset fixture authorization markers.\n", stderr);
            return 2;
        }
        if (startupRecovery)
            backend->recoverOnStartup();
    }
    Session session(diagnostic, backend.get(), allowCreate, allowReplace);
    const qsizetype frameLimit = allowCreate ? 2 * 1024 * 1024 : MaxLine;
    QByteArray line;
    bool oversized = false;
    for (int byte = std::fgetc(stdin); byte != EOF; byte = std::fgetc(stdin)) {
        if (byte != '\n') {
            if (line.size() < frameLimit)
                line.append(static_cast<char>(byte));
            else
                oversized = true;
            continue;
        }
        QJsonParseError parse{};
        QJsonObject response;
        if (oversized) {
            response = error(QJsonValue::Null, -32600, QStringLiteral("Frame too large"));
        } else {
            const auto message = QJsonDocument::fromJson(line, &parse);
            response = parse.error == QJsonParseError::NoError
                ? session.dispatch(message)
                : error(QJsonValue::Null, -32700, QStringLiteral("Parse error"));
        }
        if (!send(response))
            return 1;
        line.clear();
        oversized = false;
    }
    return std::ferror(stdin) ? 1 : 0;
}
