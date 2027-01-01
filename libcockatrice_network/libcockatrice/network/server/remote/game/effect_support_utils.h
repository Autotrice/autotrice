#ifndef SERVER_EFFECT_SUPPORT_UTILS_H
#define SERVER_EFFECT_SUPPORT_UTILS_H

#include "effect_handler.h"
#include "server_card.h"
#include "server_prompt.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <random>
#include <libcockatrice/rng/rng_abstract.h>
#include <optional>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Small helpers shared by the resolver and handlers: plan contexts, yes/no questions, kept random picks, link
 * targets, live subjects and card refs.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// Whether everyone can see @p card where it is. A question that names a card that isn't public sets
/// PromptSpec::hidesAmounts, so only the player who answers it reads the name.
bool isPublicCard(const Server_Card *card);

/// The mana value a picked card counts for in a `WithTotalCMC$` bound: X in a cost is 0 off the stack, and a
/// double-faced card off the stack counts its front face. False when it can't be told (no script): the caller refuses.
bool pickManaValue(const EffectPlanContext &ctx, const Server_Card *card, int &value);

/// Bounds the answer of the PickCards @p prompt to a summed mana value of @p limit: each option weighs the mana value
/// of the matching card in @p cards (same order as the options), and the server refuses an answer over the bound.
/// False (prompt untouched) when some card's mana value is unknown: the caller refuses so the effect stays manual.
bool budgetPromptByManaValue(PromptSpec &prompt,
                             int limit,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards);

/// Library cards whose characteristics the server can't read (no Forge script for the name) don't refuse a search,
/// look or dig: they are offered by hand, marked unchecked. A search refuses only when more than a quarter of the
/// cards it looks through are unchecked: then the list is mostly guesswork and the checked picks would mislead.
bool tooManyUnchecked(int unchecked, int considered);
/// The prompt label of an unchecked card. Prompt options reach only the player who may see the card.
QString uncheckedLabel(const QString &name);
/// The prompt text addition saying how many listed cards weren't checked; names no card. Empty for 0.
QString uncheckedNote(int unchecked);

/// R13: the context a resolve built outside the stack (an entering permanent, a combat redirect) starts from: the game,
/// library, caster, @p spell, source permanent, the SVars of the face read and the players still in the game.
inline EffectPlanContext makePlanContext(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         Server_Player *caster,
                                         Server_Card *spell,
                                         Server_Card *sourcePermanent,
                                         const QMap<QString, QString> *svars,
                                         const QList<Server_Player *> &players)
{
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = caster;
    ctx.library = &library;
    ctx.spell = spell;
    ctx.sourcePermanent = sourcePermanent;
    ctx.svars = svars;
    ctx.players = players;
    return ctx;
}

/// B1: asks a yes/no question through ctx.ask. Empty when the question was asked (or is stale): stop planning and
/// return an empty string, as for ask(). Otherwise true for `yes`, false for any other answer.
inline std::optional<bool> askYesNo(const EffectPlanContext &ctx, const PromptSpec &spec)
{
    QStringList keys;
    if (!ctx.ask(spec, keys)) {
        return std::nullopt;
    }
    return keys.value(0) == QLatin1String("yes");
}

/// The random rank kept on @p spell under the (negative) roll @p key: read when an earlier plan already drew it, else
/// drawn once with rng->rand(0, @p maxRank) and stored, so a replan or an undo plans the same pick again. A null
/// @p spell keeps nothing (the draw is fresh each time).
inline int keptRandomRank(Server_Card *spell, int key, int maxRank)
{
    std::optional<int> rank = spell ? spell->getRolledResult(key) : std::nullopt;
    if (!rank) {
        rank = static_cast<int>(rng->rand(0, maxRank));
        if (spell) {
            spell->setRolledResult(key, *rank);
        }
    }
    return *rank;
}

/// A kept random index below @p size (> 0): keptRandomRank(spell, key, 1000000) % size, the draw every replan reads
/// back. The modulo bias is at most size / 1000001.
inline int keptRandomPick(Server_Card *spell, int key, int size)
{
    return keptRandomRank(spell, key, 1000000) % size;
}

/// Picks @p count of @p candidates at random: each gets a kept rank (see keptRandomRank, key from @p keyOf) and the
/// lowest ranks win, ties in candidate order. One draw per candidate without a kept rank, in candidate order.
template <typename KeyOf>
QList<Server_Card *>
randomSubset(Server_Card *spell, const QList<Server_Card *> &candidates, int count, int maxRank, KeyOf keyOf)
{
    QList<QPair<int, Server_Card *>> ranked;
    for (Server_Card *card : candidates) {
        ranked.append({keptRandomRank(spell, keyOf(card), maxRank), card});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QList<Server_Card *> picked;
    for (const auto &entry : ranked.mid(0, count)) {
        picked.append(entry.second);
    }
    return picked;
}

/// The targets a link reads: `ctx.targets`, else the single `targetCard` / `targetPlayer` for a context built without
/// the list. Empty when the link has no target. @p cardOnly keeps the older gate of a site that only ever read a
/// single `targetCard` (a player-only single target then adds nothing).
inline QList<EffectTarget> linkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    QList<EffectTarget> named = ctx.targets;
    if (named.isEmpty() && (ctx.targetCard || (!cardOnly && ctx.targetPlayer))) {
        named.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
    }
    return named;
}

/// The targets a `Defined$ Targeted` read names: every target the chain chose (`ctx.chainTargets`), else this link's
/// own (linkTargets). Forge getAllTargetChoices; CR 608.2c "that"/"it" refers to the object the spell chose.
inline QList<EffectTarget> chainLinkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    return ctx.chainTargets.isEmpty() ? linkTargets(ctx, cardOnly) : ctx.chainTargets;
}

/// The targets a `ParentTarget` read names: the nearest earlier targeted link's (`ctx.parentTargets`), else this
/// link's own (linkTargets) for a context built without the chain.
inline QList<EffectTarget> parentLinkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    return ctx.parentTargets.isEmpty() ? linkTargets(ctx, cardOnly) : ctx.parentTargets;
}

/// DR2c: why `Defined$ TargetedPlayer` cannot be read from @p targets (the list the site reads: linkTargets for the
/// resolver, parentLinkTargets for a reflexive trigger), or empty when it can. It refuses when the list holds no
/// player but does hold a card: a card target is not a player, and reading it as "nobody" would let the effect
/// silently do nothing (CR 608.2c: the instruction uses the object the spell chose, and none is a player). @p form is
/// the Defined$ word, for the message.
QString targetedPlayerRefusal(const QList<EffectTarget> &targets, const QString &form);

/// randompick::shuffleRange over the whole of @p items, drawing from @p gen (the caller keeps its generator): for a
/// draw that must repeat from a seed (the Draft offer). Every other shuffle goes through randompick::shuffle.
template <typename List, typename Generator> void shuffleInPlace(List &items, Generator &&gen)
{
    randompick::shuffleRange(items, 0, static_cast<int>(items.size()) - 1, [&gen](int bound) {
        return static_cast<int>(std::uniform_int_distribution<qsizetype>(0, bound - 1)(gen));
    });
}

/// A7: what a handler does with a subject card an earlier link of this resolve already sends off the battlefield.
/// By CR 400.7 a later instruction does nothing to a card that left (Skip); Refuse hands the link to the players.
enum class LeavingPolicy
{
    Skip,
    Refuse
};

/// Copies @p in to @p kept, dealing with each card an earlier link sends away by @p policy: Skip drops it, Refuse
/// returns "<name> is leaving the battlefield; <verb> by hand" (@p verb such as "regenerate it") and leaves @p kept
/// as it was. Entries with no card (players) are kept. Empty when nothing was refused.
QString liveSubjects(const EffectPlanContext &ctx,
                     const QList<EffectTarget> &in,
                     LeavingPolicy policy,
                     const QString &verb,
                     QList<EffectTarget> &kept);

/// The cards of @p in that no earlier link of this resolve sends off the battlefield (CR 400.7: a card that changed
/// zones is a new object, so a later instruction does nothing to it). Order kept; the Skip policy of liveSubjects for
/// plain card lists.
QList<Server_Card *> liveCards(const EffectPlanContext &ctx, const QList<Server_Card *> &in);

/// @p player's permanents that exist (not phased out) and that no earlier link of this resolve sends off the
/// battlefield: serverrules::permanentsOf through liveCards.
QList<Server_Card *> livePermanentsOf(const EffectPlanContext &ctx, const Server_Player *player);

/// What kind of stack object @p card is, as TargetType$ names it: Triggered, Activated or Spell.
QString stackKindOf(const Server_Card *card);

/// Sends an annotation for @p card in @p zone (setCardAttrHelper refuses annotations outside the table and stack).
void sendAnnotation(GameEventStorage &ges, int playerId, Server_CardZone *zone, Server_Card *card, const QString &text);

/// `Op n` bound (`LE`/`LT`/`GE`/`GT`, else equality) over @p value.
bool valueInBound(const QString &op, int value, int n);

/// "playerId/zone/cardId" for each card, where it is now: how an undo step finds the cards again.
QStringList cardRefs(const QList<Server_Card *> &cards);

/// Cards named by cardRefs(), skipping any that moved or vanished.
QList<Server_Card *> cardsFromRefs(Server_Game *game, const QStringList &refs);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_UTILS_H
