#ifndef ISSUE_REPORTER_H
#define ISSUE_REPORTER_H

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <functional>

class QNetworkAccessManager;

/**
 * @brief The [issues] section of servatrice.ini.
 *
 * The token is a secret: nothing here logs it, formats it into a message, or exposes it other than
 * through IssueReporter::buildRequest()'s Authorization header.
 */
struct IssueReportConfig
{
    bool enabled = false;
    QString repo;  ///< "owner/name"
    QString token; ///< fine-grained token with Issues read/write on the repo
    QStringList labels;
    int maxTitleLength = 200;
    int maxBodyLength = 20000;
    QString apiBase = QStringLiteral("https://api.github.com");

    /// Label added to every issue when `labels` is not empty.
    static QString filedFromClientLabel()
    {
        return QStringLiteral("filed-from-client");
    }

    /// True when filing can be attempted: enabled, a token, and a well-formed "owner/name".
    [[nodiscard]] bool isConfigured() const;

    using Getter = std::function<QVariant(const QString &key, const QVariant &defaultValue)>;
    /// Reads issues/* through @p get (the settings cache's value()).
    static IssueReportConfig fromSettings(const Getter &get);
};

/// What the client sent plus what the server knows about it.
struct IssueReportInput
{
    QString title;
    QString body;
    QString userName;
    QString serverName;
    QString gameContext; ///< preformatted block, empty when there is none
};

/// A request ready to send; the token is only inside authorization.
struct IssueRequest
{
    QUrl url;
    QByteArray json;
    QByteArray authorization;
};

struct IssueOutcome
{
    enum class Status
    {
        Filed,
        NotConfigured,
        Invalid,
        Failed
    };
    Status status = Status::Failed;
    QString url;
    int number = 0;
    QString message;
};

/**
 * @brief Files bug reports as GitHub issues through the REST API.
 *
 * submit() is thread safe: validation runs on the calling thread, and the
 * HTTP call runs in the reporter's own thread through the transport, so it never blocks a socket thread.
 */
class IssueReporter : public QObject
{
    Q_OBJECT
public:
    using Reply = std::function<void(int httpStatus, const QByteArray &body)>;
    /// Sends @p request and calls @p reply once; httpStatus 0 means the request never got an answer.
    using Transport = std::function<void(const IssueRequest &request, Reply reply)>;

    explicit IssueReporter(IssueReportConfig config, Transport transport = {}, QObject *parent = nullptr);

    [[nodiscard]] const IssueReportConfig &config() const
    {
        return cfg;
    }

    /**
     * @brief Files one report. @p done is called exactly once, possibly before submit() returns (for a
     *        refusal) and possibly on another thread (after the HTTP call).
     */
    void submit(const IssueReportInput &input, std::function<void(const IssueOutcome &)> done);

    /// Config and length checks. Filed means "go ahead". There is no limit on how many reports a user files.
    [[nodiscard]] IssueOutcome check(const IssueReportInput &input) const;

    /// The request for a checked report: title, body with the reporter footer and game context, labels.
    static IssueRequest buildRequest(const IssueReportConfig &config, const IssueReportInput &input);
    /// Maps GitHub's answer to an outcome. Never echoes the response body.
    static IssueOutcome parseReply(int httpStatus, const QByteArray &body);
    /// The body GitHub receives: client text, game context, then "Reported by" footer.
    static QString composeBody(const IssueReportInput &input);

private:
    void send(const IssueRequest &request, std::function<void(const IssueOutcome &)> done);
    void sendWithNetwork(const IssueRequest &request, Reply reply);

    IssueReportConfig cfg;
    Transport transport;
    QNetworkAccessManager *manager = nullptr;
};

#endif
