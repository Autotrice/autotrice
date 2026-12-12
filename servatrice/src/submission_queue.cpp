#include "submission_queue.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <algorithm>

namespace
{
SubmissionOutcome refusal(SubmissionOutcome::Status status, const QString &message)
{
    SubmissionOutcome outcome;
    outcome.status = status;
    outcome.message = message;
    return outcome;
}

SubmissionOutcome invalid(const QString &message)
{
    return refusal(SubmissionOutcome::Status::Invalid, message);
}

QString idPrefix(SubmissionKind kind)
{
    switch (kind) {
        case SubmissionKind::PriorityDeck:
            return QStringLiteral("deck");
        case SubmissionKind::IssueReport:
            return QStringLiteral("issue");
        case SubmissionKind::GapReport:
            return QStringLiteral("gap");
    }
    return QStringLiteral("deck");
}

QString foldName(const QString &name)
{
    return name.simplified().toLower();
}
} // namespace

SubmissionsConfig SubmissionsConfig::fromSettings(const Getter &get)
{
    SubmissionsConfig config;
    config.maxPerDay = qMax(0, get(QStringLiteral("submissions/max_per_day"), 5).toInt());
    config.maxPendingGaps = qMax(0, get(QStringLiteral("submissions/max_pending_gaps"), 2000).toInt());
    config.maxListsPerMinute = qMax(0, get(QStringLiteral("submissions/max_lists_per_minute"), 30).toInt());
    return config;
}

SubmissionQueue::SubmissionQueue(SubmissionsConfig config, QString version, std::shared_ptr<SubmissionStore> storeIn)
    : cfg(std::move(config)), serverVersion(std::move(version)), store(std::move(storeIn))
{
}

QString SubmissionQueue::cleanLine(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r') || c == QLatin1Char('\t')) {
            out.append(QLatin1Char(' '));
        } else if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format ||
                   c == QChar::LineSeparator || c == QChar::ParagraphSeparator) {
            continue;
        } else {
            out.append(c);
        }
    }
    return out.simplified();
}

QString SubmissionQueue::cleanText(const QString &text)
{
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QString out;
    out.reserve(normalized.size());
    for (const QChar c : normalized) {
        if (c == QLatin1Char('\n') || c == QLatin1Char('\t')) {
            out.append(c);
        } else if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format ||
                   c == QChar::LineSeparator || c == QChar::ParagraphSeparator) {
            continue;
        } else {
            out.append(c);
        }
    }
    return out.trimmed();
}

QString SubmissionQueue::slugify(const QString &text)
{
    QString slug = text.toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug = slug.left(60);
    while (slug.startsWith(QLatin1Char('-'))) {
        slug.remove(0, 1);
    }
    while (slug.endsWith(QLatin1Char('-'))) {
        slug.chop(1);
    }
    return slug.isEmpty() ? QStringLiteral("deck") : slug;
}

bool SubmissionQueue::isValidId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_-]{0,99}$"));
    return pattern.match(id).hasMatch();
}

SubmissionOutcome SubmissionQueue::refuseIfOff() const
{
    SubmissionOutcome outcome;
    if (!isEnabled()) {
        outcome = refusal(SubmissionOutcome::Status::NotConfigured,
                          QStringLiteral("Submissions are not enabled on this server."));
    } else {
        outcome.status = SubmissionOutcome::Status::Ok;
    }
    return outcome;
}

SubmissionOutcome SubmissionQueue::rateLimited(const QString &limitKey, qint64 nowSecs, const QString &what) const
{
    SubmissionOutcome outcome =
        refusal(SubmissionOutcome::Status::RateLimited,
                QStringLiteral("You can submit at most %1 %2 per day.").arg(cfg.maxPerDay).arg(what));
    outcome.retryAfterSeconds = limiter.retryAfterSecondsAt(limitKey, cfg.maxPerDay, daySeconds, nowSecs);
    return outcome;
}

QString SubmissionQueue::newId(SubmissionKind kind, const QDateTime &now) const
{
    return QStringLiteral("%1-%2-%3")
        .arg(idPrefix(kind), now.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")))
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}

QJsonObject
SubmissionQueue::baseItem(SubmissionKind kind, const QString &id, const QString &userName, const QDateTime &now) const
{
    QJsonObject item;
    item.insert(QStringLiteral("id"), id);
    item.insert(QStringLiteral("kind"), submissionKindName(kind));
    item.insert(QStringLiteral("created"), now.toUTC().toString(Qt::ISODate));
    item.insert(QStringLiteral("created_unix"), static_cast<double>(now.toSecsSinceEpoch()));
    item.insert(QStringLiteral("submitter"), cleanLine(userName));
    item.insert(QStringLiteral("server_version"), serverVersion);
    return item;
}

bool SubmissionQueue::writeItem(const QString &id, const QJsonObject &item) const
{
    SubmissionItem row;
    row.id = id;
    row.kind = submissionKindFromName(item.value(QStringLiteral("kind")).toString()).value_or(SubmissionKind::PriorityDeck);
    row.created = static_cast<qint64>(item.value(QStringLiteral("created_unix")).toDouble());
    row.submitter = item.value(QStringLiteral("submitter")).toString();
    row.payloadJson = QString::fromUtf8(QJsonDocument(item).toJson(QJsonDocument::Compact));
    return store && store->insert(row);
}

bool SubmissionQueue::hasPendingDeckKey(const QString &deckKey) const
{
    SubmissionFilter filter;
    filter.kind = SubmissionKind::PriorityDeck;
    filter.limit = 100000;
    for (const SubmissionItem &row : store->query(filter)) {
        if (QJsonDocument::fromJson(row.payloadJson.toUtf8()).object().value(QStringLiteral("deck_key")).toString() ==
            deckKey) {
            return true;
        }
    }
    return false;
}

SubmissionOutcome SubmissionQueue::submitDeck(const PriorityDeckInput &input, const QDateTime &now)
{
    using Status = SubmissionOutcome::Status;
    if (SubmissionOutcome off = refuseIfOff(); off.status != Status::Ok) {
        return off;
    }

    const QString name = cleanLine(input.deckName);
    if (name.isEmpty()) {
        return invalid(QStringLiteral("The deck needs a name."));
    }
    if (name.size() > maxDeckNameLength) {
        return invalid(QStringLiteral("The deck name is longer than %1 characters.").arg(maxDeckNameLength));
    }

    const QString url = cleanLine(input.url);
    if (!url.isEmpty() &&
        (url.size() > maxUrlLength || url.contains(QLatin1Char(' ')) ||
         !(url.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
           url.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)))) {
        return invalid(QStringLiteral("The URL must be an http(s) link of at most %1 characters.").arg(maxUrlLength));
    }

    const QString notes = cleanLine(input.notes);
    if (notes.size() > maxNotesLength) {
        return invalid(QStringLiteral("The notes are longer than %1 characters.").arg(maxNotesLength));
    }

    static const QRegularExpression cardLine(QStringLiteral("^(\\d{1,3})\\s*x?\\s+(\\S.*)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    QStringList cards;
    QStringList keyParts;
    QStringList cardNames;
    for (const QString &raw : input.decklist.split(QLatin1Char('\n'))) {
        const QString line = cleanLine(raw);
        if (line.isEmpty()) {
            continue;
        }
        const auto match = cardLine.match(line);
        if (!match.hasMatch()) {
            return invalid(QStringLiteral("The decklist does not parse. This line is not in the form "
                                          "\"1 Card Name\": %1")
                               .arg(line.left(60)));
        }
        const int count = match.captured(1).toInt();
        const QString cardName = match.captured(2).trimmed();
        if (count < 1 || count > maxCardCount || cardName.size() > maxCardNameLength ||
            cardName.startsWith(QLatin1Char('#'))) {
            return invalid(QStringLiteral("This card line has a bad count or name: %1").arg(line.left(60)));
        }
        cards.append(QStringLiteral("%1 %2").arg(count).arg(cardName));
        keyParts.append(QStringLiteral("%1 %2").arg(count).arg(foldName(cardName)));
        cardNames.append(foldName(cardName));
        if (cards.size() > maxCardLines) {
            return invalid(QStringLiteral("The decklist has more than %1 card lines.").arg(maxCardLines));
        }
    }
    if (cards.isEmpty()) {
        return invalid(QStringLiteral("The decklist is empty."));
    }

    // Commander: the banner card wins when it is in the decklist, else the given field.
    QString commander;
    const QString banner = cleanLine(input.bannerCard);
    if (!banner.isEmpty() && cardNames.contains(foldName(banner))) {
        commander = banner;
    } else {
        QStringList commanders;
        static const QRegularExpression plusSeparator(QStringLiteral("(?:^|\\s)\\+(?:\\s|$)"));
        for (const QString &part : cleanLine(input.commander).split(plusSeparator)) {
            const QString trimmed = part.trimmed();
            if (!trimmed.isEmpty()) {
                commanders.append(trimmed);
            }
        }
        commander = commanders.join(QStringLiteral(" + "));
        if (commanders.size() > 4 || commander.size() > maxCommanderLength) {
            return invalid(QStringLiteral("Too many commanders or the commander name is longer than %1 characters.")
                               .arg(maxCommanderLength));
        }
    }
    if (commander.isEmpty()) {
        return invalid(QStringLiteral("No commander was found: the banner card is not in the decklist and no "
                                      "commander was given."));
    }

    keyParts.sort();
    const QString deckKey = QString::fromLatin1(
        QCryptographicHash::hash(keyParts.join(QLatin1Char('\n')).toUtf8(), QCryptographicHash::Sha256).toHex());

    const QString limitKey = QStringLiteral("deck:") + input.userName.toLower();
    const qint64 nowSecs = now.toSecsSinceEpoch();

    QMutexLocker locker(&mutex);
    if (limiter.isBlockedAt(limitKey, cfg.maxPerDay, daySeconds, nowSecs)) {
        return rateLimited(limitKey, nowSecs, QStringLiteral("decks"));
    }
    if (hasPendingDeckKey(deckKey)) {
        return invalid(QStringLiteral("This exact deck is already waiting in the queue."));
    }

    const QString id = newId(SubmissionKind::PriorityDeck, now);
    QJsonObject item = baseItem(SubmissionKind::PriorityDeck, id, input.userName, now);
    item.insert(QStringLiteral("deck_name"), name);
    item.insert(QStringLiteral("commander"), commander);
    item.insert(QStringLiteral("url"), url);
    item.insert(QStringLiteral("notes"), notes);
    item.insert(QStringLiteral("decklist"), cards.join(QLatin1Char('\n')));
    item.insert(QStringLiteral("card_lines"), static_cast<int>(cards.size()));
    item.insert(QStringLiteral("deck_key"), deckKey);
    if (!writeItem(id, item)) {
        return refusal(Status::Failed, QStringLiteral("The server could not store the deck."));
    }

    // Only a stored submission uses up the daily allowance.
    limiter.recordAttemptAt(limitKey, cfg.maxPerDay, daySeconds, nowSecs);
    SubmissionOutcome outcome;
    outcome.status = Status::Ok;
    outcome.cardLines = static_cast<int>(cards.size());
    outcome.itemId = id;
    return outcome;
}

SubmissionOutcome SubmissionQueue::submitIssue(const QueuedIssueInput &input, const QDateTime &now)
{
    using Status = SubmissionOutcome::Status;
    if (SubmissionOutcome off = refuseIfOff(); off.status != Status::Ok) {
        return off;
    }

    const QString title = cleanLine(input.title);
    if (title.isEmpty()) {
        return invalid(QStringLiteral("The report needs a title."));
    }
    if (title.size() > maxTitleLength) {
        return invalid(QStringLiteral("The title is longer than %1 characters.").arg(maxTitleLength));
    }
    const QString body = cleanText(input.body);
    if (body.isEmpty()) {
        return invalid(QStringLiteral("The report needs a description."));
    }
    if (body.size() > maxBodyLength) {
        return invalid(QStringLiteral("The description is longer than %1 characters.").arg(maxBodyLength));
    }

    QMutexLocker locker(&mutex); // reports have no daily limit
    const QString id = newId(SubmissionKind::IssueReport, now);
    QJsonObject item = baseItem(SubmissionKind::IssueReport, id, input.userName, now);
    item.insert(QStringLiteral("title"), title);
    item.insert(QStringLiteral("body"), body);
    if (input.gameId >= 0) {
        item.insert(QStringLiteral("game_id"), input.gameId);
    }
    item.insert(QStringLiteral("client_version"), cleanLine(input.clientVersion).left(100));
    if (!writeItem(id, item)) {
        return refusal(Status::Failed, QStringLiteral("The server could not store the report."));
    }

    SubmissionOutcome outcome;
    outcome.status = Status::Ok;
    outcome.itemId = id;
    return outcome;
}

SubmissionOutcome SubmissionQueue::enqueueGap(const QJsonObject &payload, const QDateTime &now)
{
    using Status = SubmissionOutcome::Status;
    if (SubmissionOutcome off = refuseIfOff(); off.status != Status::Ok) {
        return off;
    }
    if (payload.isEmpty() || cfg.maxPendingGaps <= 0) {
        return refusal(Status::Invalid, QStringLiteral("Nothing to queue."));
    }

    QMutexLocker locker(&mutex);
    // Make room first: the oldest pending gap reports are deleted so at most maxPendingGaps stay.
    store->pruneOldestPending(SubmissionKind::GapReport, cfg.maxPendingGaps - 1);

    const QString id = newId(SubmissionKind::GapReport, now);
    QJsonObject item = baseItem(SubmissionKind::GapReport, id, QStringLiteral("server"), now);
    for (auto it = payload.constBegin(); it != payload.constEnd(); ++it) {
        if (!item.contains(it.key())) { // the queue's own fields (id, kind, created, ...) always win
            item.insert(it.key(), it.value());
        }
    }
    if (!writeItem(id, item)) {
        return refusal(Status::Failed, QStringLiteral("The server could not store the gap report."));
    }
    SubmissionOutcome outcome;
    outcome.status = Status::Ok;
    outcome.itemId = id;
    return outcome;
}

SubmissionList SubmissionQueue::list(SubmissionFilter filter) const
{
    SubmissionList result;
    if (!isEnabled()) {
        return result;
    }
    filter.limit = std::clamp(filter.limit, 1, static_cast<int>(maxListLimit));
    filter.offset = qMax(0, filter.offset);
    result.items = store->query(filter, &result.total);
    result.more = qMax(0, result.total - filter.offset - static_cast<int>(result.items.size()));
    return result;
}

bool SubmissionQueue::allowList(const QString &sessionKey, const QDateTime &now)
{
    QMutexLocker locker(&mutex);
    return !limiter.recordAttemptAt(QStringLiteral("list:") + sessionKey, cfg.maxListsPerMinute, 60,
                                    now.toSecsSinceEpoch());
}

QString SubmissionQueue::publicPayload(const QString &payloadJson)
{
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(payloadJson.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return QString();
    }
    QJsonObject object = doc.object();
    for (const char *key : {"submitter", "ip", "ip_address", "email", "account_id", "user_id", "user"}) {
        object.remove(QLatin1String(key));
    }
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

SubmissionAckResult SubmissionQueue::acknowledge(const QStringList &ids, const QString &by, const QDateTime &now)
{
    SubmissionAckResult result;
    if (!isEnabled()) {
        result.ignored = static_cast<int>(ids.size());
        return result;
    }
    const QString who = cleanLine(by);
    for (const QString &id : ids) {
        if (isValidId(id) && store->acknowledge(id, who, now.toSecsSinceEpoch())) {
            ++result.acked;
        } else {
            ++result.ignored;
        }
    }
    return result;
}
