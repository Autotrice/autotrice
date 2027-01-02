#include "server_gap_recorder.h"

#include "../server.h"
#include "server_abstract_player.h"
#include "server_game.h"
#include "server_room.h"
#include "server_turn_service.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>
#include <algorithm>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/rules/gap_report.h>

namespace gaplog
{

GapRecorder::GapRecorder()
    : key(QString::number(QRandomGenerator::global()->generate64(), 16)), started(QDateTime::currentDateTimeUtc())
{
}

void GapRecorder::record(const GapRecord &gap)
{
    ++recorded;
    const QString id = gap.code + QLatin1Char('\x1f') + gap.card + QLatin1Char('\x1f') + gap.ability +
                       QLatin1Char('\x1f') + gap.playerKey;
    const auto it = index.constFind(id);
    if (it != index.constEnd()) {
        records[it.value()].count += 1;
        return;
    }
    if (flushedIds.contains(id)) {
        return;
    }
    if (flushedIds.size() + records.size() >= MAX_DISTINCT) {
        return;
    }
    GapRecord entry = gap;
    entry.count = 1;
    index.insert(id, records.size());
    records.append(entry);
}

GapReport GapRecorder::snapshot() const
{
    GapReport report;
    report.gameKey = key;
    report.started = started;
    report.ended = QDateTime::currentDateTimeUtc();
    report.gaps = records;
    report.players = playerCount;
    return report;
}

bool GapRecorder::flush(GapSink *sink, const QString &reason)
{
    const bool live = (reason == QLatin1String("live"));
    if (records.isEmpty()) {
        if (!live) {
            flushedIds.clear();
        }
        return false;
    }
    if (sink) {
        GapReport report = snapshot();
        report.endReason = reason;
        sink->submit(report);
    }
    if (live) {
        for (auto it = index.cbegin(); it != index.cend(); ++it) {
            flushedIds.insert(it.key());
        }
    } else {
        flushedIds.clear();
    }
    records.clear();
    index.clear();
    return true;
}

QByteArray FileGapSink::toJson(const GapReport &report)
{
    QJsonArray gaps;
    for (const GapRecord &g : report.gaps) {
        QJsonObject o;
        o.insert(QStringLiteral("code"), g.code);
        o.insert(QStringLiteral("card"), g.card);
        o.insert(QStringLiteral("ability"), g.ability);
        o.insert(QStringLiteral("api"), g.api);
        o.insert(QStringLiteral("detail"), g.detail);
        o.insert(QStringLiteral("trigger_mode"), g.triggerMode);
        o.insert(QStringLiteral("site"), g.site);
        o.insert(QStringLiteral("deck_key"), g.deckKey);
        o.insert(QStringLiteral("player_key"), g.playerKey);
        o.insert(QStringLiteral("phase"), g.phase);
        o.insert(QStringLiteral("automation"), report.automation);
        o.insert(QStringLiteral("count"), g.count);
        gaps.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("game_key"), report.gameKey);
    root.insert(QStringLiteral("started"), report.started.toString(Qt::ISODate));
    root.insert(QStringLiteral("ended"), report.ended.toString(Qt::ISODate));
    root.insert(QStringLiteral("automation"), report.automation);
    root.insert(QStringLiteral("end_reason"), report.endReason);
    root.insert(QStringLiteral("players"), report.players);
    root.insert(QStringLiteral("gaps"), gaps);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

void FileGapSink::submit(const GapReport &report)
{
    if (dir.isEmpty() || !QDir().mkpath(dir)) {
        return;
    }
    const QString name =
        QStringLiteral("gaps-%1-%2.json").arg(report.ended.toString(QStringLiteral("yyyyMMddTHHmmss")), report.gameKey);
    QSaveFile file(QDir(dir).filePath(name)); // temporary file, renamed on commit
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.write(toJson(report));
    file.commit();
}

namespace
{
/// Card and player names appear in refusal wording. The card's name becomes CARDNAME, so the detail is the same for
/// every card. A player's name becomes PLAYER, since a record never names a player.
QString anonymise(const Server_Game *game, QString text, const QString &card)
{
    QStringList names;
    const auto players = game->getPlayers();
    for (const Server_AbstractPlayer *p : players) {
        const QString name = QString::fromStdString(p->getUserInfo()->name());
        if (!name.isEmpty() && text.contains(name)) {
            names.append(name);
        }
    }
    // Longest first, so that a name inside a longer one doesn't leave the rest of the longer one behind. This holds
    // for the card too: "Forest" must not turn the player "Forest Fan" into "CARDNAME Fan".
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &name : std::as_const(names)) {
        if (!card.isEmpty() && card.size() >= name.size()) {
            text.replace(card, QStringLiteral("CARDNAME"));
        }
        // Whole words only: a player called "Cre" must not change the script text "Creature".
        const QRegularExpression word(QStringLiteral("(?<!\\w)%1(?!\\w)").arg(QRegularExpression::escape(name)),
                                      QRegularExpression::UseUnicodePropertiesOption);
        text.replace(word, QStringLiteral("PLAYER"));
    }
    if (!card.isEmpty()) {
        text.replace(card, QStringLiteral("CARDNAME"));
    }
    return text.left(300);
}

thread_local int quietDepth = 0;

/// Names the card, ability and player being worked on. GapScope installs one of these per nested scope.
struct ScopeState
{
    const Server_Game *game = nullptr;
    QString card;
    QString ability;
    QString api;
    const Server_AbstractParticipant *player = nullptr;
    const ScopeState *previous = nullptr;
};
thread_local const ScopeState *currentScope = nullptr;

/// The player whose card hit the gap: the scope's player, else the one whose decklist holds @p card (the active
/// player when several do), else none.
const Server_AbstractPlayer *playerFor(const Server_Game *game, const QString &card)
{
    if (currentScope) {
        if (const auto *scoped = dynamic_cast<const Server_AbstractPlayer *>(currentScope->player)) {
            return scoped;
        }
    }
    if (card.isEmpty()) {
        return nullptr;
    }
    const Server_AbstractPlayer *found = nullptr;
    const auto players = game->getPlayers();
    for (const Server_AbstractPlayer *p : players) {
        const DeckList *deck = p->getDeckList();
        if (!deck || !deck->getCardList().contains(card)) {
            continue;
        }
        if (p->getPlayerId() == game->turn().getActivePlayer()) {
            return p;
        }
        if (!found) {
            found = p;
        }
    }
    return found;
}
} // namespace

QuietProbe::QuietProbe()
{
    ++quietDepth;
}

QuietProbe::~QuietProbe()
{
    --quietDepth;
}

bool QuietProbe::active()
{
    return quietDepth > 0;
}

QByteArray loadOrCreateSalt(const QString &path)
{
    QFile in(path);
    if (in.open(QIODevice::ReadOnly)) {
        const QByteArray salt = QByteArray::fromHex(in.readAll().trimmed());
        if (salt.size() >= 16) {
            return salt;
        }
    }
    QByteArray salt(32, '\0');
    QRandomGenerator::securelySeeded().fillRange(reinterpret_cast<quint32 *>(salt.data()), salt.size() / 4);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        return {};
    }
    out.write(salt.toHex() + '\n');
    return out.commit() ? salt : QByteArray();
}

QString playerKeyFor(const QByteArray &salt, int userId, const QString &fallbackName)
{
    if (salt.isEmpty()) {
        return {};
    }
    const QByteArray subject = userId >= 0 ? QByteArray::number(userId) : "name:" + fallbackName.toUtf8();
    return QString::fromLatin1(
        QMessageAuthenticationCode::hash(subject, salt, QCryptographicHash::Sha256).toHex().left(16));
}

QString deckKeyFor(const DeckList *deck)
{
    if (!deck || deck->getCardList().isEmpty()) {
        return {};
    }
    return deck->getDeckHash();
}

void recordGap(const Server_Game *game,
               const QString &code,
               const QString &card,
               const QString &ability,
               const QString &api,
               const QString &detail,
               const QString &site,
               const QString &triggerMode)
{
    if (!game || !game->getAutomateCardEffects()) {
        return; // with automation off nothing is automated, so nothing is a gap
    }
    QString effectiveCard = card;
    QString effectiveAbility = ability;
    QString effectiveDetail = detail;
    if (currentScope) {
        if (effectiveCard.isEmpty()) {
            effectiveCard = currentScope->card;
        }
        if (effectiveAbility.isEmpty()) {
            effectiveAbility = currentScope->ability;
        }
    }
    // A record without a card cannot be acted on: the recorder never writes one.
    if (effectiveCard.isEmpty()) {
        return;
    }
    if (effectiveDetail.isEmpty()) {
        effectiveDetail = effectiveAbility;
    }
    GapRecord gap;
    gap.code = code;
    gap.card = effectiveCard;
    gap.ability = effectiveAbility;
    gap.api = api;
    gap.detail = anonymise(game, effectiveDetail, effectiveCard);
    gap.site = site;
    gap.triggerMode = triggerMode;
    gap.phase = game->turn().getActivePhase();
    if (const Server_AbstractPlayer *who = playerFor(game, effectiveCard)) {
        gap.deckKey = deckKeyFor(who->getDeckList());
        gap.playerKey =
            playerKeyFor(game->gapSalt(), who->getUserInfo()->id(), QString::fromStdString(who->getUserInfo()->name()));
    }
    game->gapRecorder().setPlayerCount(int(game->getPlayers().size()));
    game->gapRecorder().record(gap);
}

void recordGaps(const Server_Game *game,
                const QStringList &reasons,
                const QString &card,
                const QString &ability,
                const QString &api,
                const QString &site)
{
    for (const QString &reason : reasons) {
        recordGap(game, reason, card, ability, api, {}, site);
    }
}

struct GapScope::Impl
{
    ScopeState state;
    rules::GapHandlerScope handlers;
    Impl(const Server_Game *g,
         const QString &c,
         const QString &a,
         const QString &p,
         const Server_AbstractParticipant *who)
        : handlers(&Impl::onGap, this)
    {
        state.game = g;
        state.card = c;
        state.ability = a;
        state.api = p;
        state.player = who ? who : (currentScope ? currentScope->player : nullptr);
        state.previous = currentScope;
        currentScope = &state;
    }
    ~Impl()
    {
        currentScope = state.previous;
    }
    static void onGap(void *context, const QString &code, const QString &detail)
    {
        const auto *self = static_cast<const Impl *>(context);
        recordGap(self->state.game, code, self->state.card, self->state.ability, self->state.api, detail,
                  QStringLiteral("rules"));
    }
};

GapScope::GapScope(const Server_Game *game,
                   const QString &card,
                   const QString &ability,
                   const QString &api,
                   const Server_AbstractParticipant *player)
    : impl(new Impl(game, card, ability, api, player))
{
}

GapScope::~GapScope()
{
    delete impl;
}

thread_local ResolveRefusalScope::Impl *currentResolve = nullptr;

struct ResolveRefusalScope::Impl
{
    const Server_Game *game;
    int gapsBefore;
    RefusalKind kind = RefusalKind::NotImplemented;
    QList<GapRecord> notes;
    Impl *previous;
    explicit Impl(const Server_Game *g)
        : game(g), gapsBefore(g ? g->gapRecorder().total() : 0), previous(currentResolve)
    {
        if (g) {
            currentResolve = this;
        }
    }
    ~Impl()
    {
        if (currentResolve == this) {
            currentResolve = previous;
        }
    }
};

QString refusal(RefusalKind kind, const QString &reason)
{
    if (currentResolve) {
        currentResolve->kind = kind;
    }
    return kind == RefusalKind::DoNothing ? QString() : reason;
}

void noteResolveGap(const Server_Game *game,
                    const QString &code,
                    const QString &card,
                    const QString &ability,
                    const QString &api,
                    const QString &detail,
                    const QString &site,
                    const QString &triggerMode)
{
    if (currentResolve && (game == nullptr || currentResolve->game == game)) {
        GapRecord note;
        note.code = code;
        note.card = card;
        note.ability = ability;
        note.api = api;
        note.detail = detail;
        note.site = site;
        note.triggerMode = triggerMode;
        currentResolve->notes.append(note);
        return;
    }
    recordGap(game, code, card, ability, api, detail, site, triggerMode);
}

void noteResolveGaps(const Server_Game *game,
                     const QStringList &reasons,
                     const QString &card,
                     const QString &ability,
                     const QString &api,
                     const QString &site)
{
    for (const QString &reason : reasons) {
        noteResolveGap(game, reason, card, ability, api, {}, site);
    }
}

ResolveRefusalScope::ResolveRefusalScope(const Server_Game *game) : impl(new Impl(game))
{
}

ResolveRefusalScope::~ResolveRefusalScope()
{
    delete impl;
}

void ResolveRefusalScope::setKind(RefusalKind kind)
{
    impl->kind = kind;
}

RefusalKind ResolveRefusalScope::kind() const
{
    return impl->kind;
}

void ResolveRefusalScope::finish(const QString &refusal, const QString &code, const QString &site)
{
    Impl *state = impl;
    if (state->kind == RefusalKind::DoNothing) {
        return;
    }
    const bool waiting = state->kind == RefusalKind::WaitingForPlayer;
    bool recordedNote = false;
    for (const GapRecord &note : std::as_const(state->notes)) {
        // A refusal note for the waiting refusal itself is not a gap. Notes of other gaps found before the wait
        // (an unsupported line, a selector the server could not read) still are.
        if (waiting && note.code == QLatin1String("refused:resolve")) {
            continue;
        }
        const QString noteCard = note.card.isEmpty() && currentScope ? currentScope->card : note.card;
        const QString noteAbility = note.ability.isEmpty() && currentScope ? currentScope->ability : note.ability;
        if (noteCard.isEmpty()) {
            continue;
        }
        const QString noteDetail = note.detail.isEmpty() ? refusal : note.detail;
        recordGap(state->game, note.code.isEmpty() ? code : note.code, noteCard, noteAbility, note.api, noteDetail,
                  note.site.isEmpty() ? site : note.site, note.triggerMode);
        recordedNote = true;
    }
    if (waiting || refusal.isEmpty() || recordedNote) {
        return;
    }
    if (state->game && state->game->gapRecorder().total() != state->gapsBefore) {
        return; // a rules gap recorded during the resolve already names this refusal
    }
    const QString card = currentScope ? currentScope->card : QString();
    const QString ability = currentScope ? currentScope->ability : QString();
    recordGap(state->game, code, card, ability, {}, refusal, site);
}

} // namespace gaplog
