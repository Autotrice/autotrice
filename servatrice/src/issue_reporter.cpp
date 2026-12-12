#include "issue_reporter.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QThread>

namespace
{
const QRegularExpression &repoPattern()
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$"));
    return pattern;
}

IssueOutcome refusal(IssueOutcome::Status status, const QString &message)
{
    IssueOutcome outcome;
    outcome.status = status;
    outcome.message = message;
    return outcome;
}

/// Reporter names go inside backticks in the footer, so keep them from closing the span.
QString plainName(QString name)
{
    name.remove(QLatin1Char('`'));
    name.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return name.trimmed();
}

/// Stops "@name" in free text from notifying anyone.
QString defuseMentions(const QString &text)
{
    static const QRegularExpression mention(QStringLiteral("@(?=[A-Za-z0-9_])"));
    QString result = text;
    result.replace(mention, QStringLiteral("@\u200b"));
    return result;
}
} // namespace

bool IssueReportConfig::isConfigured() const
{
    const QString trimmedToken = token.trimmed();
    if (!enabled || trimmedToken.isEmpty() || trimmedToken.contains(QLatin1Char('\r')) ||
        trimmedToken.contains(QLatin1Char('\n'))) {
        return false;
    }
    if (!repoPattern().match(repo).hasMatch()) {
        return false;
    }
    const QString owner = repo.section(QLatin1Char('/'), 0, 0);
    const QString name = repo.section(QLatin1Char('/'), 1, 1);
    if (owner == QLatin1String(".") || owner == QLatin1String("..") || name == QLatin1String(".") ||
        name == QLatin1String("..")) {
        return false;
    }
    const QUrl baseUrl(apiBase);
    const QString scheme = baseUrl.scheme().toLower();
    if (!baseUrl.isValid() || baseUrl.host().isEmpty() ||
        (scheme != QLatin1String("https") && scheme != QLatin1String("http"))) {
        return false;
    }
    return true;
}

IssueReportConfig IssueReportConfig::fromSettings(const Getter &get)
{
    IssueReportConfig config;
    config.enabled = get(QStringLiteral("issues/enabled"), false).toBool();
    config.repo = get(QStringLiteral("issues/repo"), QString()).toString().trimmed();
    config.token = get(QStringLiteral("issues/token"), QString()).toString().trimmed();
    const QStringList configured = get(QStringLiteral("issues/labels"), QString()).toString().split(',');
    for (const QString &label : configured) {
        const QString trimmed = label.trimmed();
        if (!trimmed.isEmpty() && !config.labels.contains(trimmed)) {
            config.labels.append(trimmed);
        }
    }
    config.maxTitleLength = qBound(1, get(QStringLiteral("issues/max_title_length"), 200).toInt(), 256);
    config.maxBodyLength = qBound(1, get(QStringLiteral("issues/max_body_length"), 20000).toInt(), 60000);
    const QString base = get(QStringLiteral("issues/api_base"), QString()).toString().trimmed();
    if (!base.isEmpty()) {
        config.apiBase = base;
    }
    return config;
}

IssueReporter::IssueReporter(IssueReportConfig config, Transport customTransport, QObject *parent)
    : QObject(parent), cfg(std::move(config)), transport(std::move(customTransport))
{
}

IssueOutcome IssueReporter::check(const IssueReportInput &input) const
{
    if (!cfg.isConfigured()) {
        return refusal(IssueOutcome::Status::NotConfigured, QStringLiteral("Issue filing is not configured on this server."));
    }
    const QString title = input.title.trimmed();
    if (title.isEmpty()) {
        return refusal(IssueOutcome::Status::Invalid, QStringLiteral("The title is empty."));
    }
    if (title.size() > cfg.maxTitleLength) {
        return refusal(IssueOutcome::Status::Invalid,
                       QStringLiteral("The title is longer than %1 characters.").arg(cfg.maxTitleLength));
    }
    if (input.body.size() > cfg.maxBodyLength) {
        return refusal(IssueOutcome::Status::Invalid,
                       QStringLiteral("The report is longer than %1 characters.").arg(cfg.maxBodyLength));
    }
    IssueOutcome ok;
    ok.status = IssueOutcome::Status::Filed;
    return ok;
}

QString IssueReporter::composeBody(const IssueReportInput &input)
{
    QString body = defuseMentions(input.body.trimmed());
    if (!input.gameContext.trimmed().isEmpty()) {
        if (!body.isEmpty()) {
            body += QStringLiteral("\n\n");
        }
        body += QStringLiteral("## Game context (from the server)\n\n") + input.gameContext.trimmed();
    }
    if (!body.isEmpty()) {
        body += QStringLiteral("\n\n");
    }
    body += QStringLiteral("---\nReported by `%1` on `%2`")
                .arg(plainName(input.userName), plainName(input.serverName));
    return body;
}

IssueRequest IssueReporter::buildRequest(const IssueReportConfig &config, const IssueReportInput &input)
{
    QJsonObject object;
    object.insert(QStringLiteral("title"), input.title.simplified());
    object.insert(QStringLiteral("body"), composeBody(input));
    if (!config.labels.isEmpty()) {
        QJsonArray labels;
        for (const QString &label : config.labels) {
            labels.append(label);
        }
        if (!config.labels.contains(IssueReportConfig::filedFromClientLabel())) {
            labels.append(IssueReportConfig::filedFromClientLabel());
        }
        object.insert(QStringLiteral("labels"), labels);
    }

    IssueRequest request;
    QString base = config.apiBase;
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    request.url = QUrl(QStringLiteral("%1/repos/%2/issues").arg(base, config.repo));
    request.json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    request.authorization = "Bearer " + config.token.toUtf8();
    return request;
}

IssueOutcome IssueReporter::parseReply(int httpStatus, const QByteArray &body)
{
    if (httpStatus == 201) {
        const QJsonObject object = QJsonDocument::fromJson(body).object();
        const QString url = object.value(QStringLiteral("html_url")).toString();
        const int number = object.value(QStringLiteral("number")).toInt();
        if (!url.isEmpty() && number > 0) {
            IssueOutcome outcome;
            outcome.status = IssueOutcome::Status::Filed;
            outcome.url = url;
            outcome.number = number;
            return outcome;
        }
        return refusal(IssueOutcome::Status::Failed, QStringLiteral("GitHub answered without an issue link."));
    }
    if (httpStatus <= 0) {
        return refusal(IssueOutcome::Status::Failed, QStringLiteral("Could not reach GitHub."));
    }
    return refusal(IssueOutcome::Status::Failed, QStringLiteral("GitHub refused the report (HTTP %1).").arg(httpStatus));
}

void IssueReporter::submit(const IssueReportInput &input, std::function<void(const IssueOutcome &)> done)
{
    const IssueOutcome checked = check(input);
    if (checked.status != IssueOutcome::Status::Filed) {
        done(checked);
        return;
    }
    const IssueRequest request = buildRequest(cfg, input);
    if (QThread::currentThread() == thread()) {
        send(request, std::move(done));
    } else {
        QMetaObject::invokeMethod(
            this, [this, request, done = std::move(done)]() mutable { send(request, std::move(done)); },
            Qt::QueuedConnection);
    }
}

void IssueReporter::send(const IssueRequest &request, std::function<void(const IssueOutcome &)> done)
{
    auto reply = [done = std::move(done)](int httpStatus, const QByteArray &body) {
        done(parseReply(httpStatus, body));
    };
    if (transport) {
        transport(request, std::move(reply));
    } else {
        sendWithNetwork(request, std::move(reply));
    }
}

void IssueReporter::sendWithNetwork(const IssueRequest &request, Reply reply)
{
    if (!manager) {
        manager = new QNetworkAccessManager(this);
    }
    QNetworkRequest networkRequest(request.url);
    networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    networkRequest.setRawHeader("Accept", "application/vnd.github+json");
    networkRequest.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    networkRequest.setRawHeader("User-Agent", "servatrice-issue-reporter");
    networkRequest.setRawHeader("Authorization", request.authorization);
    networkRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    networkRequest.setTransferTimeout(15000);

    QNetworkReply *networkReply = manager->post(networkRequest, request.json);
    connect(networkReply, &QNetworkReply::finished, networkReply, [networkReply, reply = std::move(reply)]() {
        const int status = networkReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = networkReply->read(1024 * 1024);
        networkReply->deleteLater();
        reply(status, body);
    });
}
