#ifndef SERVER_EFFECT_SUPPORT_REPLACEMENT_GATES_H
#define SERVER_EFFECT_SUPPORT_REPLACEMENT_GATES_H

#include "effect_handler.h"

#include <QList>
#include <QString>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>

class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
struct ScriptAbility;
} // namespace rules

/**
 * The replacement gates every automated event goes through: blockingReplacer, eventGate, replacementRefusal and the
 * counter shield check.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// One replacement line a battlefield permanent holds, as liveReplacementLines hands it out.
struct ReplacementHolder
{
    const rules::CardFace *face = nullptr;
    const rules::ScriptAbility *line = nullptr; ///< points into face->replacements
    rules::ReplacementSpec spec;
    Server_Player *controller = nullptr; ///< the player whose battlefield holds the permanent
    const Server_Card *holder = nullptr;
};

/// Which permanents liveReplacementLines skips beyond the always-skipped face-down and phased-out ones.
struct ReplacementScanGuards
{
    bool skipOffered = false;  ///< skip trigger-offer pseudo-cards
    bool skipConceded = false; ///< skip a conceded player's battlefield
};

/// Every replacement line about @p events (any of its bits) held by a face-up, phased-in battlefield permanent of
/// @p players, in player then zone order. Effect-held and granted lines (serverrules::effectReplacementSources) are not
/// included: their per-line side data differs by event, so each caller reads them itself.
QList<ReplacementHolder> liveReplacementLines(const QList<Server_Player *> &players,
                                              const rules::CardScriptLibrary &library,
                                              int events,
                                              ReplacementScanGuards guards = {});

/// One piece of damage, as the lines about damage see it. What isn't known stays empty and no line is ruled out by it.
struct DamageParties
{
    const Server_Card *source = nullptr;   ///< null when the server doesn't have the card
    int sourceControllerId = -1;           ///< whoever controls @ref source
    const Server_Player *victim = nullptr; ///< the damaged player, or the controller of @ref victimCard
    const Server_Card *victimCard = nullptr;
    bool combat = false;
};

/// #4372: what an event is about when it isn't a card, for the lines that name a player, a step or damage.
struct EventSubject
{
    static EventSubject ofDamage(const QList<DamageParties> &hits)
    {
        EventSubject subject;
        subject.damage = hits;
        return subject;
    }

    const Server_Player *player = nullptr; ///< who gains or loses the life, begins the turn, ...; null when not known
    QList<int> phases;                     ///< the steps that would begin; empty when not known
    /// A damage event: every hit of it. Empty when the caller doesn't know them yet: then every damage line counts that
    /// isn't only about its own card.
    QList<DamageParties> damage;
    /// The caller applies "prevent that damage and remove a counter" lines (damagecounters::decide), so they don't
    /// block.
    bool appliesCounterRemoval = false;
};

/// Whether the damage line @p spec, on @p holder (controlled by @p controller, in @p holderZone; Forge's name, empty
/// for a line an Effect holds) certainly leaves @p hit alone.
bool damageLineRuledOut(const rules::CardScriptLibrary &library,
                        const rules::ReplacementSpec &spec,
                        const Server_Player *controller,
                        const Server_Card *holder,
                        const QString &holderZone,
                        const DamageParties &hit);

/// A face-up permanent with a replacement effect the server can't apply, for any of the event kinds
/// in @p events (rules::ReplacementSpec::EventKind bits). A line counts unless its filters certainly rule out
/// @p affected or @p subject (rules::LineFilters). Moved lines count only when @p origin and
/// @p destination (Forge zone names, empty = any) match their Origin$ / Destination$. Inert lines never block.
/// A permanent's supported `Prevent$ True` line (DamagePrevention) blocks too unless @p appliesPrevention: callers that
/// pass it run the damage through effectPreventsDamage.
const Server_Card *blockingReplacer(const rules::CardScriptLibrary &library,
                                    const QList<Server_Player *> &players,
                                    int events,
                                    const Server_Card *affected = nullptr,
                                    const QString &origin = {},
                                    const QString &destination = {},
                                    bool appliesPrevention = false,
                                    bool appliesDamageAmount = false,
                                    const Server_Card *cause = nullptr,
                                    const EventSubject &subject = {});

/// Whether @p spell, being countered by @p cause (the counterspell; null when unknown), can't be countered now: a
/// `SelfCantBeCountered` line on the spell itself, a `GrantedCantBeCountered` line on a face-up permanent, or one an
/// Effect holds. Every condition and `ValidCause$` is judged here, as the counter resolves (CR 101.2). Yes when a
/// line covers it, No when none does, Unknown when a line might but a part can't be read (the caller refuses).
rules::Match counterShieldMatch(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                const Server_Card *spell,
                                const Server_Card *cause);

/// S1-I: outcome of checking whether an automated event can proceed against face-up permanents
/// and active Effects carrying replacement lines. Counters have their own: counterGate().
struct EventGateResult
{
    const Server_Card *blockedBy = nullptr;
    QString reason;
    [[nodiscard]] bool allowed() const
    {
        return blockedBy == nullptr;
    }
};

/// REPL-STUN: the refusal for an automated RemoveCounter / RemoveCounterAll / MoveCounter / AddOrRemoveCounter link
/// that could take a stun counter off a permanent while a face-up `StunRemovalPrevention` line is live (the server
/// enforces those lines only at the untap step). Empty when the link's counter kind is certainly not stun or nothing
/// blocks.
QString stunRemovalRefusal(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const QList<Server_Player *> &players,
                           const rules::ScriptAbility &link,
                           const QString &gapSource = {});

/// S1-I: shared replacement gate for automated events. Consults blockingReplacer() for @p events and,
/// when blocked, produces a clear refusal reason and records the gap via gaplog::noteResolveGap() when @p game
/// is non-null (unless gaplog::QuietProbe::active()).
EventGateResult eventGate(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int events,
                          const Server_Card *affected = nullptr,
                          const QString &origin = {},
                          const QString &destination = {},
                          bool appliesPrevention = false,
                          bool appliesDamageAmount = false,
                          const QString &gapSource = {},
                          const QString &gapApi = {},
                          const QString &gapSite = QStringLiteral("resolve"),
                          const Server_Card *cause = nullptr,
                          const EventSubject &subject = {});

/// B3: the refusal for the link being planned when a face-up replacement the server can't apply changes @p event
/// (a rules::ReplacementSpec::EventKind). Records the gap as eventGate does, under @p api. Empty when nothing blocks.
inline QString replacementRefusal(const EffectPlanContext &ctx,
                                  int event,
                                  const QString &api = {},
                                  const EventSubject &subject = {},
                                  const QString &site = QStringLiteral("resolve"))
{
    if (!ctx.library) {
        return {};
    }
    const EventGateResult gate = eventGate(ctx.game, *ctx.library, ctx.players, event, nullptr, {}, {}, false, false,
                                           effecthandlers::nameOf(ctx.spell), api, site, nullptr, subject);
    return gate.allowed() ? QString() : gate.reason;
}

/// B3, for a caller with no EffectPlanContext (combat, mana): the refusal when a replacement the server can't apply
/// changes @p event for @p player (null = not known). The sentence reads "<card> changes @p what; @p closing", e.g.
/// what "how counters are put", closing "send the damage by hand". Records no gap: the caller does. Empty when nothing
/// blocks.
inline QString replacementRefusal(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  int event,
                                  const Server_Player *player,
                                  const QString &what,
                                  const QString &closing)
{
    const Server_Card *replacer =
        blockingReplacer(library, players, event, nullptr, {}, {}, false, false, nullptr, {player, {}});
    return replacer ? QStringLiteral("%1 changes %2; %3").arg(effecthandlers::nameOf(replacer), what, closing)
                    : QString();
}

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_REPLACEMENT_GATES_H
