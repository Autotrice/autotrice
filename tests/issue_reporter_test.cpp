/** @file issue_reporter_test.cpp
 *  @brief Tests for filing client bug reports as GitHub issues: config, limits, request, replies. No network.
 *  @ingroup Tests
 */
#include "issue_reporter.h"

#include "gtest/gtest.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

namespace
{
IssueReportConfig configured()
{
    IssueReportConfig config;
    config.enabled = true;
    config.repo = "owner/name";
    config.token = "ghp_secret_token";
    return config;
}

IssueReportInput sample()
{
    IssueReportInput input;
    input.title = "Card does nothing";
    input.body = "It never resolved. cc @someone";
    input.userName = "alice";
    input.serverName = "Test Server";
    return input;
}

/// A transport that records requests and answers with a canned reply.
struct FakeGithub
{
    int calls = 0;
    IssueRequest last;
    int status = 201;
    QByteArray body = R"({"html_url":"https://github.com/owner/name/issues/7","number":7})";

    IssueReporter::Transport transport()
    {
        return [this](const IssueRequest &request, IssueReporter::Reply reply) {
            ++calls;
            last = request;
            reply(status, body);
        };
    }
};

IssueOutcome submitAndWait(IssueReporter &reporter, const IssueReportInput &input)
{
    IssueOutcome result;
    bool called = false;
    reporter.submit(input, [&](const IssueOutcome &outcome) {
        result = outcome;
        called = true;
    });
    EXPECT_TRUE(called);
    return result;
}
} // namespace

TEST(IssueReporterConfigTest, DefaultsAreOffAndUnconfigured)
{
    const IssueReportConfig config = IssueReportConfig::fromSettings(
        [](const QString &, const QVariant &fallback) { return fallback; });
    EXPECT_FALSE(config.enabled);
    EXPECT_FALSE(config.isConfigured());
    EXPECT_TRUE(config.labels.isEmpty());
}

TEST(IssueReporterConfigTest, ReadsTheIssuesSection)
{
    QMap<QString, QVariant> ini{{"issues/enabled", true},
                                {"issues/repo", " owner/name "},
                                {"issues/token", "tok"},
                                {"issues/labels", "bug, ,from-game,bug"},
                                {"issues/max_title_length", 50},
                                {"issues/max_body_length", 100}};
    const IssueReportConfig config = IssueReportConfig::fromSettings(
        [&](const QString &key, const QVariant &fallback) { return ini.value(key, fallback); });
    EXPECT_TRUE(config.isConfigured());
    EXPECT_EQ(config.repo, "owner/name");
    EXPECT_EQ(config.labels, (QStringList{"bug", "from-game"}));
    EXPECT_EQ(config.maxTitleLength, 50);
    EXPECT_EQ(config.maxBodyLength, 100);
}

TEST(IssueReporterConfigTest, NeedsEnabledTokenAndWellFormedRepo)
{
    IssueReportConfig config = configured();
    EXPECT_TRUE(config.isConfigured());
    config.enabled = false;
    EXPECT_FALSE(config.isConfigured());
    config = configured();
    config.token = "  ";
    EXPECT_FALSE(config.isConfigured());
    config = configured();
    config.repo = "not-a-repo";
    EXPECT_FALSE(config.isConfigured());
    config.repo = "owner/name/extra";
    EXPECT_FALSE(config.isConfigured());
    config.repo = "../..";
    EXPECT_FALSE(config.isConfigured());
    config = configured();
    config.token = "tok\r\nX-Injected: 1";
    EXPECT_FALSE(config.isConfigured());
    config = configured();
    config.apiBase = "file:///etc/passwd";
    EXPECT_FALSE(config.isConfigured());
}

TEST(IssueReporterTest, NotConfiguredAnswersWithoutCallingGithub)
{
    FakeGithub github;
    IssueReportConfig config = configured();
    config.token.clear();
    IssueReporter reporter(config, github.transport());
    const IssueOutcome outcome = submitAndWait(reporter, sample());
    EXPECT_EQ(outcome.status, IssueOutcome::Status::NotConfigured);
    EXPECT_EQ(github.calls, 0);
}

TEST(IssueReporterTest, FilesAnIssueAndReturnsItsLink)
{
    FakeGithub github;
    IssueReporter reporter(configured(), github.transport());
    const IssueOutcome outcome = submitAndWait(reporter, sample());
    ASSERT_EQ(outcome.status, IssueOutcome::Status::Filed);
    EXPECT_EQ(outcome.number, 7);
    EXPECT_EQ(outcome.url, "https://github.com/owner/name/issues/7");
    EXPECT_EQ(github.calls, 1);
}

TEST(IssueReporterTest, RequestTargetsTheRepoAndAppendsReporter)
{
    IssueReportInput input = sample();
    input.gameContext = "- Game id: 4";
    const IssueRequest request = IssueReporter::buildRequest(configured(), input);
    EXPECT_EQ(request.url.toString(), "https://api.github.com/repos/owner/name/issues");
    EXPECT_EQ(request.authorization, "Bearer ghp_secret_token");

    const QJsonObject json = QJsonDocument::fromJson(request.json).object();
    EXPECT_EQ(json.value("title").toString(), "Card does nothing");
    const QString body = json.value("body").toString();
    EXPECT_TRUE(body.contains("It never resolved."));
    EXPECT_TRUE(body.contains("- Game id: 4"));
    EXPECT_TRUE(body.endsWith("Reported by `alice` on `Test Server`"));
    EXPECT_FALSE(json.contains("labels"));
}

TEST(IssueReporterTest, TokenIsOnlyInTheAuthorizationHeader)
{
    const IssueRequest request = IssueReporter::buildRequest(configured(), sample());
    EXPECT_FALSE(request.json.contains("ghp_secret_token"));
    EXPECT_FALSE(request.url.toString().contains("ghp_secret_token"));
}

TEST(IssueReporterTest, MentionsInTheBodyDoNotNotify)
{
    const QString body = IssueReporter::composeBody(sample());
    EXPECT_FALSE(body.contains("@someone"));
    EXPECT_TRUE(body.contains(QString("@\u200bsomeone")));
}

TEST(IssueReporterTest, ReporterNameCannotBreakTheFooter)
{
    IssueReportInput input = sample();
    input.userName = "evil`\nname";
    const QString body = IssueReporter::composeBody(input);
    EXPECT_TRUE(body.endsWith("Reported by `evil name` on `Test Server`"));
}

TEST(IssueReporterTest, ConfiguredLabelsAlwaysIncludeFiledFromClient)
{
    IssueReportConfig config = configured();
    config.labels = {"bug"};
    QJsonObject json = QJsonDocument::fromJson(IssueReporter::buildRequest(config, sample()).json).object();
    EXPECT_EQ(json.value("labels").toArray().size(), 2);
    EXPECT_EQ(json.value("labels").toArray().at(1).toString(), "filed-from-client");

    config.labels = {"filed-from-client"};
    json = QJsonDocument::fromJson(IssueReporter::buildRequest(config, sample()).json).object();
    EXPECT_EQ(json.value("labels").toArray().size(), 1);
}

TEST(IssueReporterTest, TitleAndBodyCaps)
{
    FakeGithub github;
    IssueReportConfig config = configured();
    config.maxTitleLength = 10;
    config.maxBodyLength = 20;
    IssueReporter reporter(config, github.transport());

    IssueReportInput input = sample();
    input.title = "   ";
    EXPECT_EQ(submitAndWait(reporter, input).status, IssueOutcome::Status::Invalid);
    input.title = QString(11, 'x');
    EXPECT_EQ(submitAndWait(reporter, input).status, IssueOutcome::Status::Invalid);
    input.title = QString(10, 'x');
    input.body = QString(21, 'y');
    EXPECT_EQ(submitAndWait(reporter, input).status, IssueOutcome::Status::Invalid);
    EXPECT_EQ(github.calls, 0);

    input.body = QString(20, 'y');
    EXPECT_EQ(submitAndWait(reporter, input).status, IssueOutcome::Status::Filed);
    EXPECT_EQ(github.calls, 1);
}

TEST(IssueReporterTest, ReportsAreNotLimited)
{
    FakeGithub github;
    IssueReporter reporter(configured(), github.transport());
    for (int i = 0; i < 20; ++i) {
        EXPECT_EQ(submitAndWait(reporter, sample()).status, IssueOutcome::Status::Filed);
    }
    EXPECT_EQ(github.calls, 20);
}

TEST(IssueReporterTest, GithubErrorsBecomeFailuresWithoutEchoingTheBody)
{
    FakeGithub github;
    github.status = 403;
    github.body = "secret detail ghp_secret_token";
    IssueReporter reporter(configured(), github.transport());
    const IssueOutcome outcome = submitAndWait(reporter, sample());
    EXPECT_EQ(outcome.status, IssueOutcome::Status::Failed);
    EXPECT_TRUE(outcome.message.contains("403"));
    EXPECT_FALSE(outcome.message.contains("secret"));
}

TEST(IssueReporterTest, UnreachableGithubAndOddAnswersFail)
{
    EXPECT_EQ(IssueReporter::parseReply(0, {}).status, IssueOutcome::Status::Failed);
    EXPECT_EQ(IssueReporter::parseReply(201, "not json").status, IssueOutcome::Status::Failed);
    EXPECT_EQ(IssueReporter::parseReply(500, {}).status, IssueOutcome::Status::Failed);
}
