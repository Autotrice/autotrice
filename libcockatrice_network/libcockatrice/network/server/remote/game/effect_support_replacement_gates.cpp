// Can't-prevent and can't-be-countered statics (damageCantBePrevented), replacement blockers and event gates, split out
// of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using effecthandlers::nameOf;
using serverrules::faceOf;

namespace effectsupport
{
namespace
{
/// S5a: whether the `CheckSVar$` / `SVarCompare$` gate of a CantPreventDamage static holds now, measured from
/// @p holder's side of the table (the spell itself for an `EffectZone$ Stack` line). An undecidable gate does not
/// apply the static: prevention stays on.
bool cantPreventConditionHolds(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const rules::CantPreventStatic &spec,
                               const rules::CardFace *face,
                               const Server_Card *holder,
                               Server_Player *controller)
{
    if (!spec.condition.conditional) {
        return true;
    }
    if (!face || !controller) {
        return false;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    rules::BoardView board =
        serverrules::buildBoard(live, library, controller, holder, serverrules::anyTypeChangingStatic(live, library));
    board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
    if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount(); // buildBoard leaves it to the caller
    }
    if (holder && holder->getZone() && holder->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        board.xPaid = holder->getXPaid(); // a spell's X, read by `Count$xPaid`
    }
    return spec.condition.evaluate(spec.condition.measure(board, face->svars)) == rules::Match::Yes;
}

/// CANT-PREVENT: whether a CantPreventDamage static on the battlefield or in a resolved Effect passes @p covers, which
/// gets the static, the permanent carrying it (null for an Effect's), its controller and the Effect (null for a
/// permanent's or a spell's own line).
template <typename Covers>
bool anyCantPrevent(Server_Game *game, const rules::CardScriptLibrary &library, const Covers &covers)
{
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (!player || player->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(player)) {
            const rules::CardFace *face = holder->getFaceDown() ? nullptr : faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const rules::CantPreventStatic spec = rules::CantPreventStatic::parse(line, &face->svars);
                if (!spec.supported() || spec.stackOnly || spec.affectedRemembered ||
                    !cantPreventConditionHolds(game, library, spec, face, holder, player)) {
                    continue;
                }
                if (covers(spec, holder, player, nullptr)) {
                    return true;
                }
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        const rules::CantPreventStatic spec =
            rules::CantPreventStatic::parse(effect.ability, effect.face ? &effect.face->svars : nullptr);
        if (!spec.supported() || spec.stackOnly ||
            !cantPreventConditionHolds(game, library, spec, effect.face, nullptr, effect.controller)) {
            continue;
        }
        if (covers(spec, nullptr, effect.controller, &effect)) {
            return true;
        }
    }
    // S5a: a spell's own line on the stack (`ValidSource$ Spell.Self | EffectZone$ Stack`): its damage can't be
    // prevented while it resolves.
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        const Server_CardZone *stack =
            (player && !player->getConceded()) ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *spell : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (spell->getFaceDown() || spell->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, spell);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const rules::CantPreventStatic spec = rules::CantPreventStatic::parse(line, &face->svars);
                if (!spec.supported() || !spec.stackOnly ||
                    !cantPreventConditionHolds(game, library, spec, face, spell, player)) {
                    continue;
                }
                if (covers(spec, spell, player, nullptr)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// CANT-PREVENT: the Effect of the spell @p card on the stack that stops prevention before the spell deals its own
/// damage, whatever its condition; null when there is none.
const rules::ScriptAbility *ownPreventionStopper(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK) || card->isOfferedTrigger()) {
        return nullptr;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    return face ? rules::preventionStopper(*face) : nullptr;
}

/// CANT-PREVENT: whether the Charm spell @p card on the stack has a mode (the chosen ones, once picked) whose Effect
/// stops all prevention before the damage of a mode that follows it.
bool charmModeStopsOnStack(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK) || card->isOfferedTrigger()) {
        return false;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    return face && rules::charmModeStopsPrevention(*face, card->getCastModesChosen() ? &card->getCastModes() : nullptr);
}

/// Whether ownPreventionStopper() applies as the spell resolves now: its condition is measured as the resolver does.
bool stopsPreventionItself(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::ScriptAbility *link = ownPreventionStopper(library, card);
    if (!link) {
        return false;
    }
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &library;
    ctx.spell = const_cast<Server_Card *>(card);
    ctx.caster = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    for (auto *participant : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (player && !player->getConceded()) {
            ctx.players.append(player);
        }
    }
    return linkgate::check({*link}, 0, ctx).isEmpty();
}
} // namespace

/// A "prevent that damage and put that many counters on it" line, as opposed to "put that many counters instead".
bool preventsIntoCounters(const rules::ReplacementSpec &spec, const rules::ScriptAbility &line)
{
    return spec.kind == rules::ReplacementSpec::DamageAmountLine &&
           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
           (line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True") ||
            line.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True"));
}

/// UNPREVENTABLE-EFFECTS: a "prevent that damage and put that many counters" line (`AlwaysReplace$ True`) puts them
/// even when the damage can't be prevented (CR 615.12: the additional effects still happen); the "for each 1 damage
/// prevented this way" form lacks it, and 0 damage was prevented then.
bool countersEvenIfUnpreventable(const rules::ScriptAbility &line)
{
    return line.param(QStringLiteral("AlwaysReplace")).trimmed() == QLatin1String("True");
}

namespace
{
/// The spell selectors of a "can't be countered" line against @p spell: `ValidCard$` ANDed with any `ValidSA$`
/// alternative, judged from @p controller's side ("You"). @p remembered is the Effect's remembered cards for a
/// `Card.IsRemembered` subject (null when the holder keeps none). Yes/No/Unknown, like any selector.
rules::Match counterSelectorsHold(const rules::CardScriptLibrary &library,
                                  const rules::ReplacementSpec::CounterGrant &grant,
                                  const Server_Player *controller,
                                  const Server_Card *spell,
                                  const QList<const Server_Card *> *remembered)
{
    if (!spell || spell->getFaceDown()) {
        return rules::Match::No;
    }
    const bool mine = spell->getZone() && spell->getZone()->getPlayer() == controller;
    rules::CardFacts facts = serverrules::factsOf(library, spell, mine);
    if (remembered) {
        facts.rememberedKnown = true;
        facts.isRemembered = remembered->contains(spell);
    }
    bool anySpell = false;
    bool unknownSpell = false;
    for (const rules::ValidSelector &selector : grant.spells) {
        const rules::Match m = selector.matches(facts);
        anySpell = anySpell || m == rules::Match::Yes;
        unknownSpell = unknownSpell || m == rules::Match::Unknown;
    }
    if (!anySpell) {
        return unknownSpell ? rules::Match::Unknown : rules::Match::No;
    }
    if (!grant.hasValidCard) {
        return rules::Match::Yes;
    }
    return grant.validCard.matches(facts);
}

/// A "can't be countered" line's condition, judged when the counter resolves (CR 101.2) from @p controller's side
/// of the table. Yes when it holds, No when it certainly does not, Unknown when a count can't be read.
rules::Match counterConditionHolds(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const rules::StaticCondition &condition,
                                   Server_Player *controller,
                                   const rules::CardFace *face,
                                   const Server_Card *holder,
                                   const Server_Card *spell)
{
    if (!condition.conditional) {
        return rules::Match::Yes;
    }
    if (!game || !controller || !face) {
        return rules::Match::Unknown;
    }
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &library;
    ctx.caster = controller;
    ctx.spell = const_cast<Server_Card *>(spell);
    ctx.sourcePermanent = const_cast<Server_Card *>(holder);
    for (Server_AbstractPlayer *participant : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (player && !player->getConceded()) {
            ctx.players.append(player);
        }
    }
    const rules::BoardView board = boardFor(ctx, false);
    return condition.evaluate(condition.measure(board, face->svars));
}

/// `ValidCause$`: whether the countering spell @p cause is covered, judged from @p controller's side. Unknown when
/// the cause is unknown or not readable as a spell.
rules::Match counterCauseHolds(const rules::CardScriptLibrary &library,
                               const rules::ReplacementSpec::CounterGrant &grant,
                               const Server_Player *controller,
                               const Server_Card *cause)
{
    if (!grant.hasValidCause) {
        return rules::Match::Yes;
    }
    if (!cause || cause->isOfferedTrigger()) {
        return rules::Match::Unknown;
    }
    auto *causeController = cause->getZone() ? qobject_cast<Server_Player *>(cause->getZone()->getPlayer()) : nullptr;
    const rules::CardFacts facts = serverrules::factsOf(library, cause, causeController == controller);
    return grant.cause.matches(facts);
}

/// Judges one "can't be countered" line: its selectors (unless it is the spell's own line), its condition, then the
/// cause. @p holder is the permanent (or Effect source card) carrying the line, null for the spell's own line. Yes when
/// it covers @p spell, No when it certainly does not, Unknown when a part can't be read.
rules::Match counterShieldHolds(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const rules::ReplacementSpec &spec,
                                Server_Player *controller,
                                const rules::CardFace *face,
                                const Server_Card *holder,
                                const QList<const Server_Card *> *remembered,
                                const Server_Card *spell,
                                const Server_Card *cause)
{
    if (spec.kind != rules::ReplacementSpec::SelfCantBeCountered) {
        const rules::Match selectors = counterSelectorsHold(library, spec.counterGrant, controller, spell, remembered);
        if (selectors != rules::Match::Yes) {
            return selectors;
        }
    }
    const rules::Match condition =
        counterConditionHolds(game, library, spec.counterGrant.condition, controller, face, holder, spell);
    if (condition != rules::Match::Yes) {
        return condition;
    }
    return counterCauseHolds(library, spec.counterGrant, controller, cause);
}
} // namespace

rules::Match yesOrNo(bool value)
{
    return value ? rules::Match::Yes : rules::Match::No;
}

namespace
{
/// Whether the filters of @p spec, on @p holder and controlled by @p p, certainly leave the event alone. A damage line
/// is asked about each hit; when the caller names none it is only ruled out when it is about its own card and that
/// isn't @p affected.
bool filtersRuleOut(const rules::CardScriptLibrary &library,
                    const rules::ReplacementSpec &spec,
                    const Server_Player *p,
                    const Server_Card *holder,
                    const QString &holderZone,
                    const Server_Card *affected,
                    bool moves,
                    const EventSubject &subject)
{
    if (spec.events & rules::ReplacementSpec::DamageEvent) {
        if (subject.damage.isEmpty()) {
            return spec.selfOnly && (holderZone.isEmpty() || affected != holder);
        }
        return std::all_of(subject.damage.cbegin(), subject.damage.cend(), [&](const DamageParties &hit) {
            return damageLineRuledOut(library, spec, p, holder, holderZone, hit);
        });
    }
    rules::LineEvent event;
    event.phases = subject.phases;
    event.moves = moves || (spec.events & rules::ReplacementSpec::CounterEvent); // a spell or ability on the stack
    if (subject.player) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(subject.player == p);
        return spec.filters.matches(holderZone, event) == rules::Match::No;
    }
    if (!affected) {
        event.subject = rules::LineEvent::Subject::Unnamed;
        return spec.filters.matches(holderZone, event) == rules::Match::No;
    }
    // An Effect's card is not on the battlefield, so it is no card the words can be about.
    const bool isHolder = affected == holder && !holderZone.isEmpty();
    const Server_Card *source = holderZone.isEmpty() ? nullptr : holder;
    event.subjectIsHolder = yesOrNo(isHolder);
    if (affected->getFaceDown()) {
        return spec.filters.matches(holderZone, event) == rules::Match::No; // what it is isn't known
    }
    const auto ruledOut = [&](bool yours) {
        return spec.filters.matches(holderZone, event, [&]() {
            return serverrules::factsOf(library, affected, yours, isHolder,
                                        source && source->getParentCard() == affected, source);
        }) == rules::Match::No;
    };
    const Server_CardZone *zone = affected->getZone();
    if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE)) {
        return ruledOut(zone->getPlayer() == p);
    }
    // Who will control a card that enters, or whose card it is, isn't said here: both answers must be No.
    return ruledOut(true) && ruledOut(false);
}
} // namespace

/// The first face-up permanent whose replacement line blocks an automated move: one the server can't apply
/// and, when @p redirectsBlock, also a supported graveyard redirect (callers that can't apply a redirect refuse).
const Server_Card *firstBlocker(const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                int events,
                                const Server_Card *affected,
                                const QString &origin,
                                const QString &destination,
                                bool redirectsBlock,
                                bool appliesPrevention,
                                bool appliesDamageAmount,
                                const Server_Card *cause,
                                const EventSubject &subject)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    // UNPREVENTABLE-EFFECTS: a "prevent that damage and put that many counters" line puts them on damage that can't be
    // prevented, but the spell path's lethal-damage pass reads the displayed toughness without those counters, so a
    // creature that should live would die: that form stays manual here while some noncombat damage can't be
    // prevented. Which damage is meant isn't known here, so any such static counts. (The "for each 1 damage prevented"
    // form deals the damage and puts none, so it is applied.)
    std::optional<bool> preventionOff;
    const auto someDamageUnpreventable = [&]() {
        if (!preventionOff) {
            Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
            preventionOff = game && anyCantPrevent(game, library,
                                                   [](const rules::CantPreventStatic &spec, const Server_Card *,
                                                      const Server_Player *, const serverrules::EffectStaticSource *) {
                                                       return !spec.combatOnly;
                                                   });
            for (Server_Player *p : players) {
                const Server_CardZone *stack = p->getZones().value(ZoneNames::STACK);
                for (const Server_Card *spell : stack ? stack->getCards() : QList<Server_Card *>()) {
                    preventionOff =
                        *preventionOff || ownPreventionStopper(library, spell) || charmModeStopsOnStack(library, spell);
                }
            }
        }
        return *preventionOff;
    };
    // "This spell can't be countered": an automated Counter aimed at the spell itself refuses. Its condition is
    // judged now, as the counter resolves (CR 101.2): a line that certainly does not hold does not block.
    Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
    if ((events & rules::ReplacementSpec::CounterEvent) && affected && !affected->getFaceDown()) {
        if (const rules::CardFace *own = faceOf(library, affected)) {
            auto *spellController =
                qobject_cast<Server_Player *>(affected->getZone() ? affected->getZone()->getPlayer() : nullptr);
            for (const rules::ScriptAbility &r : own->replacements) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*own, r);
                if (spec.kind != rules::ReplacementSpec::SelfCantBeCountered) {
                    continue;
                }
                if (counterShieldHolds(game, library, spec, spellController, own, nullptr, nullptr, affected, cause) !=
                    rules::Match::No) {
                    return affected;
                }
            }
        }
    }
    const QString battlefield = QStringLiteral("Battlefield");
    const bool moves = (events & rules::ReplacementSpec::MoveEvent) && affected;
    const auto ruledOut = [&](const rules::ReplacementSpec &spec, const Server_Player *p, const Server_Card *holder,
                              const QString &holderZone) {
        return filtersRuleOut(library, spec, p, holder, holderZone, affected, moves, subject);
    };
    // C1-1: with a scope active, no replacement line anywhere in these events means neither scan below can block.
    // The check on `affected` above reads a card that may be off the battlefield, so it stays in front; the finality
    // check at the end stays behind.
    bool noReplacementForEvents = false;
    if (!players.isEmpty() && players.first()->getGame()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureReplacementIndex(*cache);
            noReplacementForEvents = (events & cache->replacementEventsMask) == 0;
        }
    }
    for (Server_Player *p : noReplacementForEvents ? QList<Server_Player *>() : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, permanent);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (appliesDamageAmount && (spec.events & events) && preventsIntoCounters(spec, r) &&
                    countersEvenIfUnpreventable(r) &&
                    (subject.damage.isEmpty() || !ruledOut(spec, p, permanent, battlefield)) &&
                    someDamageUnpreventable()) {
                    return permanent;
                }
                if ((events & rules::ReplacementSpec::CounterEvent) &&
                    spec.kind == rules::ReplacementSpec::GrantedCantBeCountered && affected &&
                    !affected->getFaceDown() && !affected->isOfferedTrigger() && affected->getZone() &&
                    affected->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
                    counterShieldHolds(game, library, spec, p, face, permanent, nullptr, affected, cause) !=
                        rules::Match::No) {
                    return permanent;
                }
                // T5B: a `Layer$ CantHappen` move restriction (cards can't enter from a graveyard, lands can't
                // enter, ...) refuses the automated move unless its selector certainly rejects the card.
                if (spec.kind == rules::ReplacementSpec::MovePreventionLine && affected && (spec.events & events) &&
                    spec.matchesMove(origin, destination) && !ruledOut(spec, p, permanent, battlefield)) {
                    return permanent;
                }
                const bool blocks =
                    spec.kind == rules::ReplacementSpec::Unsupported ||
                    // REPL-STUN: only the untap step enforces it; an automated removal of a stun counter refuses.
                    spec.kind == rules::ReplacementSpec::StunRemovalPrevention ||
                    (!appliesPrevention && spec.kind == rules::ReplacementSpec::DamagePrevention) ||
                    (!appliesDamageAmount && (spec.kind == rules::ReplacementSpec::DamageAmountLine ||
                                              spec.kind == rules::ReplacementSpec::DamageRedirectLine ||
                                              (spec.kind == rules::ReplacementSpec::DamageCounterRemovalLine &&
                                               !subject.appliesCounterRemoval))) ||
                    // C3b: only combat damage runs the body (damageBody); every other damage path refuses.
                    spec.kind == rules::ReplacementSpec::DamageBodyLine ||
                    (redirectsBlock &&
                     (spec.kind == rules::ReplacementSpec::GraveyardRedirect ||
                      (spec.kind == rules::ReplacementSpec::MoveBodyLine && !spec.moveBody.foundSearching)));
                if (blocks && (spec.events & events) && spec.matchesMove(origin, destination) &&
                    !ruledOut(spec, p, permanent, battlefield)) {
                    return permanent;
                }
            }
        }
    }
    if (!noReplacementForEvents && !players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if ((events & rules::ReplacementSpec::CounterEvent) &&
                    (spec.kind == rules::ReplacementSpec::SelfCantBeCountered ||
                     spec.kind == rules::ReplacementSpec::GrantedCantBeCountered)) {
                    if (spec.selfOnly && affected != source.card) {
                        continue;
                    }
                    // A "can't be countered" line an Effect holds ("spells you control can't be countered this
                    // turn", or one that remembers the spell) is applied here: judged as the counter resolves, a
                    // certain No does not block, while a Yes (or a part that can't be read) refuses the counter.
                    if (counterShieldHolds(game, library, spec, source.controller, source.face, nullptr,
                                           &source.remembered, affected, cause) != rules::Match::No) {
                        return source.card;
                    }
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::MovePreventionLine && affected && (spec.events & events) &&
                    spec.matchesMove(origin, destination) && !ruledOut(spec, source.controller, source.card, {})) {
                    return source.card;
                }
                // FX-PREVENT: only DamagePrevention (when supported and appliesPrevention), GraveyardRedirect (for
                // moveVerdict), RememberedEntersWithCounters, EffectEnterCopyLine (applied by the pre-move enter
                // planning), CounterAmountLine (applied by forEachCounterLine) and Inert lines can avoid blocking from
                // an Effect; every other kind (amounts, tokens, draws, counters, ETB tap/untap, unsupported) is never
                // applied from an Effect and must refuse rather than being silently ignored.
                // RX3: a once-only line that sends the damage to a player is applied by damageRedirect, which the
                // callers that apply amount lines also run.
                // #2292: a DamageDone amount line an Effect holds (ActiveZones$ Command) is applied by
                // replacedDamageAmount, which the callers that set appliesDamageAmount run; a "put counters instead"
                // line is skipped there, so it still blocks.
                // A life-gain prevention over the Effect's remembered players is applied by replacedLifeGain.
                const int lineIndex = int(&r - source.lines.constData());
                const bool rememberedGainPrevention = spec.kind == rules::ReplacementSpec::LifeGainAmountLine &&
                                                      spec.lifeGain.prevent && lineIndex >= 0 &&
                                                      lineIndex < source.needsRememberedPlayer.size() &&
                                                      source.needsRememberedPlayer[lineIndex];
                const bool effectApplied =
                    rememberedGainPrevention ||
                    (appliesDamageAmount && spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                     spec.damageAmount.mode != rules::ReplacementSpec::DamageAmount::ToCounters) ||
                    ((spec.prevention.redirectTo.isEmpty() ? appliesPrevention : appliesDamageAmount) &&
                     (spec.kind == rules::ReplacementSpec::Unsupported ||
                      spec.kind == rules::ReplacementSpec::DamagePrevention) &&
                     spec.prevention.supported()) ||
                    (!redirectsBlock && (spec.kind == rules::ReplacementSpec::GraveyardRedirect ||
                                         spec.kind == rules::ReplacementSpec::MoveBodyLine)) ||
                    spec.kind == rules::ReplacementSpec::CounterAmountLine ||
                    spec.kind == rules::ReplacementSpec::RememberedEntersWithCounters ||
                    spec.kind == rules::ReplacementSpec::EffectEnterCopyLine || spec.isInert();
                const bool blocks = !effectApplied;
                if (blocks && (spec.events & events) && spec.matchesMove(origin, destination) &&
                    !ruledOut(spec, source.controller, source.card, {})) {
                    return source.card;
                }
            }
        }
    }
    if (redirectsBlock && affected && origin == QLatin1String("Battlefield") &&
        destination == QLatin1String("Graveyard")) {
        const int finalityId = affected->counterIdForType(QStringLiteral("finality"));
        if (finalityId >= 0 && affected->getCounter(finalityId) > 0) {
            return affected;
        }
    }
    return nullptr;
}

rules::Match counterShieldMatch(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                const Server_Card *spell,
                                const Server_Card *cause)
{
    if (spell && spell->isOfferedTrigger()) {
        // An ability on the stack is not a spell: only a face-up permanent's line naming `Activated` / `Triggered`
        // in ValidSA$ shields it (Spider-Punk); its own condition is judged now, as the counter resolves.
        const bool activated = spell->isOfferedAbility();
        rules::Match result = rules::Match::No;
        for (Server_Player *p : players) {
            for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
                const rules::CardFace *face = permanent->getFaceDown() ? nullptr : faceOf(library, permanent);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                    if (spec.kind != rules::ReplacementSpec::GrantedCantBeCountered ||
                        !(activated ? spec.counterGrant.activated : spec.counterGrant.triggered)) {
                        continue;
                    }
                    const rules::Match condition =
                        counterConditionHolds(game, library, spec.counterGrant.condition, p, face, permanent, spell);
                    if (condition == rules::Match::Yes) {
                        return rules::Match::Yes;
                    }
                    if (condition == rules::Match::Unknown) {
                        result = rules::Match::Unknown;
                    }
                }
            }
        }
        return result;
    }
    if (!spell || spell->getFaceDown()) {
        return rules::Match::No;
    }
    bool unknown = false;
    const auto combine = [&unknown](rules::Match m) {
        if (m == rules::Match::Unknown) {
            unknown = true;
        }
        return m == rules::Match::Yes;
    };
    auto *spellController = qobject_cast<Server_Player *>(spell->getZone() ? spell->getZone()->getPlayer() : nullptr);
    // The spell's own "can't be countered" line.
    if (const rules::CardFace *own = faceOf(library, spell)) {
        for (const rules::ScriptAbility &r : own->replacements) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*own, r);
            if (spec.kind == rules::ReplacementSpec::SelfCantBeCountered &&
                combine(
                    counterShieldHolds(game, library, spec, spellController, own, nullptr, nullptr, spell, cause))) {
                return rules::Match::Yes;
            }
        }
    }
    if (spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        // A face-up permanent granting it.
        for (Server_Player *p : players) {
            for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
                const rules::CardFace *face = permanent->getFaceDown() ? nullptr : faceOf(library, permanent);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                    if (spec.kind == rules::ReplacementSpec::GrantedCantBeCountered &&
                        combine(counterShieldHolds(game, library, spec, p, face, permanent, nullptr, spell, cause))) {
                        return rules::Match::Yes;
                    }
                }
            }
        }
        // An Effect holding it ("spells you control can't be countered this turn", or one remembering the spell).
        if (game) {
            for (const serverrules::EffectReplacementSource &source :
                 serverrules::effectReplacementSources(game, library)) {
                for (const rules::ScriptAbility &r : source.lines) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                    if (spec.selfOnly && spell != source.card) {
                        continue;
                    }
                    if ((spec.kind == rules::ReplacementSpec::GrantedCantBeCountered ||
                         spec.kind == rules::ReplacementSpec::SelfCantBeCountered) &&
                        combine(counterShieldHolds(game, library, spec, source.controller, source.face, nullptr,
                                                   &source.remembered, spell, cause))) {
                        return rules::Match::Yes;
                    }
                }
            }
        }
    }
    return unknown ? rules::Match::Unknown : rules::Match::No;
}

/// A face-up permanent with a replacement effect the server can't apply, for any of the event kinds
/// in @p events (rules::ReplacementSpec::EventKind bits). A line counts unless its filters certainly rule out
/// @p affected or @p subject (rules::LineFilters). Moved lines count only when @p origin and
/// @p destination (Forge zone names, empty = any) match their Origin$ / Destination$. Inert lines never block.
/// A supported graveyard redirect blocks here too: callers that can apply one use moveVerdict() instead.
const Server_Card *blockingReplacer(const rules::CardScriptLibrary &library,
                                    const QList<Server_Player *> &players,
                                    int events,
                                    const Server_Card *affected,
                                    const QString &origin,
                                    const QString &destination,
                                    bool appliesPrevention,
                                    bool appliesDamageAmount,
                                    const Server_Card *cause,
                                    const EventSubject &subject)
{
    return firstBlocker(library, players, events, affected, origin, destination, true, appliesPrevention,
                        appliesDamageAmount, cause, subject);
}

/// What a gate answers when @p replacer (null: nothing) keeps the event by hand; records the gap when @p game is given.
EventGateResult gateResult(Server_Game *game,
                           const Server_Card *replacer,
                           const QString &gapSource,
                           const QString &gapApi,
                           const QString &gapSite)
{
    EventGateResult out;
    if (!replacer) {
        return out;
    }
    out.blockedBy = replacer;
    out.reason = QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
    if (game && !gaplog::QuietProbe::active()) {
        const QString cardName = gapSource.isEmpty() ? nameOf(replacer) : gapSource;
        gaplog::noteResolveGap(game, QStringLiteral("refused:replacement"), cardName, {}, gapApi, out.reason, gapSite);
    }
    return out;
}

bool damageLineRuledOut(const rules::CardScriptLibrary &library,
                        const rules::ReplacementSpec &spec,
                        const Server_Player *controller,
                        const Server_Card *holder,
                        const QString &holderZone,
                        const DamageParties &hit)
{
    const auto on = [](const Server_Card *card, const char *zoneName) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        return zone && zone->getName() == QLatin1String(zoneName);
    };
    // An Effect's card is not on the battlefield, so it is no card the words can be about.
    const Server_Card *self = holderZone.isEmpty() ? nullptr : holder;
    const auto facts = [&](const Server_Card *card, bool yours) {
        return serverrules::factsOf(library, card, yours, card == self, self && self->getParentCard() == card, self);
    };
    rules::LineEvent event;
    event.combat = hit.combat;
    std::function<rules::CardFacts()> victim;
    if (!hit.victim) {
        event.subject = rules::LineEvent::Subject::Unnamed;
    } else if (!hit.victimCard) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(hit.victim == controller);
    } else {
        event.subjectIsHolder = yesOrNo(hit.victimCard == self);
        if (on(hit.victimCard, ZoneNames::TABLE) && !hit.victimCard->getFaceDown()) {
            victim = [&]() { return facts(hit.victimCard, hit.victim == controller); };
        }
    }
    // A source that left deals its damage as it last was, which isn't read here, so no line is ruled out by it.
    std::function<rules::CardFacts()> source;
    if ((on(hit.source, ZoneNames::TABLE) || on(hit.source, ZoneNames::STACK)) && !hit.source->getFaceDown() &&
        !hit.source->isOfferedTrigger()) {
        source = [&]() { return facts(hit.source, controller && hit.sourceControllerId == controller->getPlayerId()); };
    }
    return spec.filters.matches(holderZone, event, victim, source) == rules::Match::No;
}

EventGateResult eventGate(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int events,
                          const Server_Card *affected,
                          const QString &origin,
                          const QString &destination,
                          bool appliesPrevention,
                          bool appliesDamageAmount,
                          const QString &gapSource,
                          const QString &gapApi,
                          const QString &gapSite,
                          const Server_Card *cause,
                          const EventSubject &subject)
{
    return gateResult(game,
                      blockingReplacer(library, players, events, affected, origin, destination, appliesPrevention,
                                       appliesDamageAmount, cause, subject),
                      gapSource, gapApi, gapSite);
}

QString stunRemovalRefusal(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const QList<Server_Player *> &players,
                           const rules::ScriptAbility &link,
                           const QString &gapSource)
{
    // REPL-STUN: a link whose counter kind is certainly not stun can't remove one.
    const QString type = link.param(QStringLiteral("CounterType")).trimmed();
    const bool anyKind = type.isEmpty() || type.contains(QLatin1Char(',')) || type.startsWith(QLatin1String("Any")) ||
                         type.startsWith(QLatin1String("All")) || type.startsWith(QLatin1String("EACH")) ||
                         link.param(QStringLiteral("AllCounterTypes")).trimmed() == QLatin1String("True") ||
                         link.has(QStringLiteral("Choices"));
    if (!anyKind && Server_Card::normalizeCounterType(type) != QLatin1String("stun")) {
        return {};
    }
    const EventGateResult gate = eventGate(game, library, players, rules::ReplacementSpec::RemoveCounterEvent, nullptr,
                                           {}, {}, false, false, gapSource, link.api, QStringLiteral("resolve"));
    return gate.allowed() ? QString() : gate.reason;
}

bool damageCantBePrevented(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           bool combat,
                           const Server_Card *victimCard)
{
    if (!game->getAutomateCardEffects()) {
        return false;
    }
    if (!combat && stopsPreventionItself(game, library, source)) {
        return true;
    }
    return anyCantPrevent(
        game, library,
        [&](const rules::CantPreventStatic &spec, const Server_Card *holder, const Server_Player *controller,
            const serverrules::EffectStaticSource *effect) {
            if (spec.combatOnly && !combat) {
                return false;
            }
            // `Affected$ Creature.IsRemembered`: only damage to a card the Effect remembers.
            if (spec.affectedRemembered && !(effect && victimCard && effect->remembered.contains(victimCard))) {
                return false;
            }
            switch (spec.source) {
                case rules::CantPreventStatic::Any:
                    return true;
                case rules::CantPreventStatic::Self:
                    return holder && holder == source;
                case rules::CantPreventStatic::YourCreatures: // combat damage only, so the source is a creature
                    return source && controller->getPlayerId() == sourceControllerId;
            }
            return false;
        });
}
} // namespace effectsupport
