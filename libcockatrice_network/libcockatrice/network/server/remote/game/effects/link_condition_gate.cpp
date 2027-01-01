#include "link_condition_gate.h"

#include "../defined_resolver.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_utils.h"
#include "../server_arrow.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "guarded_effect.h"

#include <QSet>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_specs/link_condition_gate_link_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

namespace linkgate
{

namespace
{

const QString manual = QStringLiteral("this effect's condition can't be checked; resolve it by hand");

/// The cards ConditionDefined$ names, wherever they are. Returns a refusal reason or an empty string.
QString
definedCards(const rules::LinkGate &gate, const EffectPlanContext &ctx, QList<Server_Card *> &out, bool &remembered)
{
    using Kind = rules::DefinedSpec::Kind;
    remembered = false;
    auto one = [&](Server_Card *card) -> QString {
        if (!card) {
            return manual;
        }
        out.append(card);
        return {};
    };
    if (gate.parentTarget) {
        return one(ctx.parentTargetCard);
    }
    switch (gate.defined.kind) {
        case Kind::Self:
            if (ctx.sourcePermanent) {
                return one(ctx.sourcePermanent);
            }
            return one(ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : nullptr);
        case Kind::Targeted: {
            // `Defined$ Targeted` on a card-condition names every target card the chain chose, as a spell's target
            // choices add up across its links; a player target (Chandra, Pyromaster's first link) is not a card.
            const QList<EffectTarget> named = effectsupport::chainLinkTargets(ctx);
            if (named.isEmpty()) {
                return manual;
            }
            for (const EffectTarget &each : named) {
                if (!each.card) {
                    continue;
                }
                if (const QString reason = one(each.card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::Enchanted:
        case Kind::Equipped:
            return one(ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr);
        case Kind::Triggered:
            // A leave trigger (it dies) has no entered permanent: its TriggeredCard is the card where it went, while it
            // is still there (CR 400.7). The support check only lets a selector through that reads what it keeps.
            if (!ctx.triggeredCard && ctx.spell && ctx.spell->isOfferedTrigger()) {
                return one(ctx.spell->getOfferedEvent().newCardPtr());
            }
            return one(ctx.triggeredCard);
        case Kind::TriggeredNew:
            return one(ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().newCardPtr()
                                                                  : nullptr);
        case Kind::TriggeredAttacker:
        case Kind::TriggeredBlocker:
        case Kind::TriggeredSource:
        case Kind::TriggeredTarget: {
            // LKI-TRIGGERED: read from the offer token's record, as defined_resolver does. The plural spelling names
            // every object of the event, not only the one the singular field keeps.
            if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
                return manual;
            }
            const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
            const Kind kind = gate.defined.kind;
            if (!gate.defined.plural) {
                return one(kind == Kind::TriggeredAttacker  ? event.attackerPtr()
                           : kind == Kind::TriggeredBlocker ? event.blockerPtr()
                           : kind == Kind::TriggeredSource  ? event.damageSourcePtr()
                                                            : event.damagedCardPtr());
            }
            // A player among the damaged things has no card to check (the singular form refuses it too).
            if (kind == Kind::TriggeredTarget && !event.eventTargetPlayers.isEmpty()) {
                return manual;
            }
            const QList<Server_Card *> named = kind == Kind::TriggeredAttacker  ? event.eventAttackerPtrs()
                                               : kind == Kind::TriggeredBlocker ? event.eventBlockerPtrs()
                                               : kind == Kind::TriggeredSource  ? event.eventSourcePtrs()
                                                                                : event.eventTargetPtrs();
            if (named.isEmpty()) {
                return manual; // none, or one moved since: a new object (rule 400.7)
            }
            for (Server_Card *card : named) {
                if (const QString reason = one(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::TriggeredSpellAbilityTargets: {
            // TRIGGERED-SA-TARGETS: the triggering spell's targets, from the arrows it has while it is still on the
            // stack (the same reader as defined_resolver).
            Server_Card *spell =
                ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().spellPtr() : nullptr;
            Server_CardZone *stackZone = spell ? spell->getZone() : nullptr;
            auto *caster = stackZone ? qobject_cast<Server_Player *>(stackZone->getPlayer()) : nullptr;
            if (!spell || !caster) {
                return manual;
            }
            bool anyArrow = false;
            for (const Server_Arrow *arrow : caster->getArrows()) {
                if (arrow->getStartCard() != spell) {
                    continue;
                }
                anyArrow = true;
                auto *card = qobject_cast<Server_Card *>(arrow->getTargetItem());
                if (!card) {
                    return manual; // a player target: no card to check
                }
                if (const QString reason = one(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            if (!anyArrow) {
                return manual;
            }
            return {};
        }
        case Kind::StackObject:
            // STACK-OBJECTS: the spell a SpellCast trigger is about, or the source spell ability of the event.
            return one(gate.defined.stackRef == rules::DefinedSpec::StackRef::TriggeredSourceSA ? ctx.triggeredSourceSa
                                                                                                : ctx.triggeredSpell);
        case Kind::Sacrificed:
            // T8-935: the cards an earlier link of this resolve sacrificed and remembered (a switched `UnlessCost$ Sac`
            // payment); none when it was declined. Cost-paid facts are read before this is reached.
            if (ctx.remembered && ctx.remembered->produced) {
                remembered = true;
                out.append(ctx.remembered->cards);
                return {};
            }
            return manual;
        case Kind::Remembered:
            if (ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty()) {
                // t8-927: tokens a targeted CopyPermanent will make copy the target's types: read those. Every
                // pending group must be one of them, and nothing else may have been remembered.
                QList<Server_Card *> predicted;
                for (int group : ctx.remembered->pendingTokenGroups) {
                    if (!ctx.remembered->predictedTokenSources.contains(group)) {
                        return manual;
                    }
                    predicted += ctx.remembered->predictedTokenSources.value(group);
                }
                if (predicted.isEmpty() || ctx.remembered->produced) {
                    return manual;
                }
                // CR 707.2: the tokens copy copiable values, but the facts read here include what statics and
                // effects change on the target (layer 4). With any type-changer around, don't judge from them.
                if (ctx.library && serverrules::anyTypeChangingStatic(ctx.players, *ctx.library)) {
                    return manual;
                }
                // Also any type a static grants the target (a subtype, or a grant decided in layer order) shows up
                // in factsOf: the copy has only the printed types, so a difference means it can't be judged here.
                for (const Server_Card *source : predicted) {
                    const rules::CardFace *printed =
                        ctx.library ? serverrules::printedFaceOf(*ctx.library, source) : nullptr;
                    if (!printed || source->getFaceDown()) {
                        return manual;
                    }
                    QStringList printedTypes = printed->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    QStringList nowTypes =
                        serverrules::factsOf(*ctx.library, source,
                                             source->getZone() && source->getZone()->getPlayer() == ctx.caster)
                            .types;
                    printedTypes.sort();
                    nowTypes.sort();
                    if (printedTypes != nowTypes) {
                        return manual;
                    }
                }
                for (const Server_Card *source : predicted) {
                    auto *owner = source && source->getZone() ? source->getZone()->getPlayer() : nullptr;
                    QStringList scratch;
                    if (owner && owner->getGame() &&
                        owner->getGame()->buffs().eotApplyTypes(owner->getPlayerId(), source->getId(), scratch)) {
                        return manual;
                    }
                }
                remembered = true;
                out.append(predicted);
                return {};
            }
            if (ctx.remembered && ctx.remembered->produced) {
                remembered = true;
                out.append(ctx.remembered->cards);
                return {};
            }
            // F3-5: no earlier link of this resolve remembered: the source permanent's stored cards, when it is on the
            // battlefield and its memory is known.
            if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE) && ctx.library) {
                if (const auto stored = serverrules::storedMemoryCards(*ctx.library, ctx.sourcePermanent, ctx.game)) {
                    remembered = true;
                    out.append(*stored);
                    return {};
                }
            }
            return manual;
        case Kind::ChosenCard:
        case Kind::Imprinted: {
            const bool chosen = gate.defined.kind == Kind::ChosenCard;
            if (chosen) {
                if (ctx.remembered && ctx.remembered->chosenProduced) {
                    out.append(ctx.remembered->chosen);
                    return {};
                }
                if (!ctx.sourcePermanent) {
                    return manual;
                }
                out.append(ctx.sourcePermanent->getChosenCards());
                return {};
            }
            // t8-1060 / IMPRINT-TOKENS: a spell has no permanent to keep them, but an earlier look or ImprintTokens$
            // link of this resolve that imprinted (possibly nothing) holds the set in the resolve's memory; otherwise
            // the source permanent's full set.
            if (const auto imprinted = definedresolver::imprintedSet(ctx)) {
                out.append(*imprinted);
                return {};
            }
            return manual;
        }
        case Kind::TopOfLibrary: {
            // ZO1: the top card of the caster's library as the link resolves; none when it is empty (the count is 0).
            Server_CardZone *deck = ctx.caster ? ctx.caster->getZones().value(ZoneNames::DECK) : nullptr;
            if (!deck) {
                return manual;
            }
            if (!deck->getCards().isEmpty()) {
                out.append(deck->getCards().first());
            }
            return {};
        }
        default:
            return manual;
    }
}

/// The mana spent to cast the card the effect belongs to, by colour (WUBRGC); false when it isn't known: a manual
/// payment, a copied spell, a card that has left, or an activated ability's own cost.
bool manaSpentOf(const EffectPlanContext &ctx, QList<int> &out)
{
    const Server_Card *card = ctx.spell;
    if (card && card->isOfferedTrigger()) {
        if (card->isOfferedAbility()) {
            return false; // the mana paid for an ability isn't recorded
        }
        card = ctx.sourcePermanent; // a trigger reads the permanent's own cast
    }
    if (!card || !card->getZone()) {
        return false;
    }
    const QString &zone = card->getZone()->getName();
    if (!card->getManaSpent().isEmpty() &&
        (zone == QLatin1String(ZoneNames::STACK) || zone == QLatin1String(ZoneNames::TABLE))) {
        out = card->getManaSpent();
        return true;
    }
    if (zone == QLatin1String(ZoneNames::TABLE) && card->getEnteredCastFrom().isEmpty()) {
        out = QList<int>(6, 0); // a permanent that was not cast: no mana was spent
        return true;
    }
    return false;
}

} // namespace

const QString &skip()
{
    static const QString value = QStringLiteral("condition-gate:skip");
    return value;
}

QString conditionZoneName(const QString &forgeZone)
{
    // Only these zones are counted by name; any other word asks about the stack.
    static const QStringList counted = {QStringLiteral("Graveyard"), QStringLiteral("Exile"), QStringLiteral("Hand"),
                                        QStringLiteral("Library")};
    return rules::serverZoneOfForgeWordOr(counted.contains(forgeZone) ? forgeZone : QString(), ZoneNames::STACK);
}

const QString &dependsOnEarlier()
{
    static const QString value =
        QStringLiteral("this effect's condition depends on what an earlier part of it does; resolve it by hand");
    return value;
}

namespace
{

/// Storied: whether the earlier links can't change what a link gated by `Condition$ EnduringStory` alone reads. A
/// latched story lasts for the rest of the game, and discarding or drawing changes nothing on the battlefield.
bool storyUndisturbed(const QList<rules::ScriptAbility> &links,
                      int index,
                      int earlier,
                      const rules::LinkGate &gate,
                      const EffectPlanContext &ctx)
{
    if (gate.named.named != QLatin1String("EnduringStory") || !ctx.game) {
        return false;
    }
    // Only the turn and phase keys may stand beside `Condition$`: nothing in a resolve changes them. Any other
    // condition or presence key is a read of its own that the earlier links may disturb.
    static const QStringList steady = {"Condition", "ConditionPlayerTurn", "ConditionOpponentTurn", "ConditionPhases",
                                       "ConditionFirstCombat"};
    for (const auto &pair : links.at(index).params) {
        const QString &key = pair.first;
        if ((key.startsWith(QLatin1String("Condition")) && !steady.contains(key)) ||
            key.startsWith(QLatin1String("IsPresent")) || key.startsWith(QLatin1String("Present"))) {
            return false;
        }
    }
    if (ctx.game->hasEnduringStory(ctx.caster->getPlayerId()).value_or(false)) {
        return true;
    }
    for (int i = 0; i < earlier && i < links.size(); ++i) {
        const QString &api = links.at(i).api;
        if (api != QLatin1String("Discard") && api != QLatin1String("Draw") &&
            !rules::linkfacts::Writes::isNeutral(api)) {
            return false;
        }
    }
    return !serverrules::anyTypeChangingStatic(ctx.players, *ctx.library);
}

/// check() with @p earlier links counted as having run before the gate is read: all of them at planning, none when a
/// guard reads the board as its step is reached (the earlier links have then really run).
/// True when the chain up to @p index has one targeting link and it says `TargetMin$ 0` ("up to one target").
bool optionalTargetOnly(const QList<rules::ScriptAbility> &links, int index)
{
    int targeting = 0;
    bool optional = false;
    for (int i = 0; i < index && i < links.size(); ++i) {
        if (rules::LinkConditionGateLinkSpec(links.at(i)).hasValidTgts()) {
            ++targeting;
            optional = rules::LinkConditionGateLinkSpec(links.at(i)).targetMin().trimmed() == QLatin1String("0");
        }
    }
    return targeting == 1 && optional && !rules::LinkConditionGateLinkSpec(links.at(index)).hasValidTgts();
}

QString measure(const QList<rules::ScriptAbility> &links, int index, int earlier, const EffectPlanContext &ctx)
{
    const rules::ScriptAbility &link = links.at(index);
    rules::linkfacts::Writes writes; // what the earlier links write (link_facts.h, shared with the support check)
    bool effectEarlier = false;
    bool nonMoveEarlier = false;
    for (int i = 0; i < earlier && i < links.size(); ++i) {
        const QString &api = links.at(i).api;
        const rules::EffectCheck *registered = rules::EffectRegistry::instance().find(api);
        effectEarlier = effectEarlier || (api != QLatin1String("TargetOnly") && api != QLatin1String("ChoosePlayer") &&
                                          api != QLatin1String("Cleanup") && api != QLatin1String("DamageResolve") &&
                                          api != QLatin1String("Nothing"));
        nonMoveEarlier = nonMoveEarlier ||
                         (effectEarlier && api != QLatin1String("ChangeZone") && api != QLatin1String("TargetOnly") &&
                          api != QLatin1String("ChoosePlayer") && api != QLatin1String("Cleanup") &&
                          api != QLatin1String("DamageResolve") && api != QLatin1String("Nothing"));
        // T8-816: a gate on the chosen card reads the recorded moves of it, not the board they have not reached.
        const bool lookOrChoice =
            links.at(i).api == QLatin1String("ChooseCard") || links.at(i).api == QLatin1String("PeekAndReveal");
        if (!((rules::readsChosenMoves(link) && rules::leavesChosenCardZone(links.at(i))) ||
              (rules::readsChosenCard(link) && lookOrChoice) ||
              // A gate on the remembered cards reads the same after a look: the card stays in its zone (CR 701.20).
              (lookOrChoice &&
               rules::LinkConditionGateLinkSpec(link).conditionDefined().trimmed() == QLatin1String("Remembered")))) {
            writes.add(links.at(i));
        }
    }
    const rules::LinkGate gate = rules::LinkGate::parse(link);
    if (!gate.present) {
        return {};
    }
    // t8-1060: a look earlier in the chain that imprints what it reveals fixes the imprinted set of a spell's resolve,
    // also when its own gate skipped it (nothing imprinted): the later gate on `Imprinted` reads that set.
    if (ctx.remembered && !ctx.sourcePermanent &&
        rules::LinkConditionGateLinkSpec(link).conditionDefined().trimmed() == QLatin1String("Imprinted")) {
        for (int i = 0; i < earlier && i < links.size(); ++i) {
            if (links.at(i).api == QLatin1String("PeekAndReveal") &&
                rules::LinkConditionGateLinkSpec(links.at(i)).imprintRevealed().trimmed() == QLatin1String("True")) {
                ctx.remembered->imprintedProduced = true;
            }
        }
    }
    if (!gate.isSupported() || !ctx.library || !ctx.caster) {
        return manual;
    }
    // T8-643: a gate on the chain's target behind the Destroy of that target is read now, before the Destroy runs: the
    // target is judged as it was (CR 608.2h). The Destroy then doesn't count as a write, as in the support check
    // (script_support.cpp). Only when it is the one link that chooses targets, and the target holds no regeneration
    // shield (a regenerated permanent stays, tapped, out of combat and without damage).
    if (earlier > 0 && !gate.onBattlefield && gate.defined.kind == rules::DefinedSpec::Kind::Targeted &&
        !gate.parentTarget && !rules::LinkConditionGateLinkSpec(link).hasValidTgts()) {
        int destroys = 0;
        int targeting = 0;
        rules::linkfacts::Writes beside;
        for (int i = 0; i < earlier && i < links.size(); ++i) {
            // Neutral links (TargetOnly) don't count, as in Writes::add (link_facts.h).
            targeting += (!rules::linkfacts::Writes::isNeutral(links.at(i).api) &&
                          rules::LinkConditionGateLinkSpec(links.at(i)).hasValidTgts())
                             ? 1
                             : 0;
            if (links.at(i).api == QLatin1String("Destroy") &&
                rules::LinkConditionGateLinkSpec(links.at(i)).hasValidTgts()) {
                ++destroys;
            } else {
                beside.add(links.at(i));
            }
        }
        if (destroys == 1 && targeting == 1 && !rules::linkfacts::conflicts(gate.reads, beside)) {
            QList<EffectTarget> named = effectsupport::linkTargets(ctx, true);
            for (const EffectTarget &each : named) {
                auto *holder = each.card && each.card->getZone()
                                   ? qobject_cast<Server_Player *>(each.card->getZone()->getPlayer())
                                   : nullptr;
                if (ctx.game && holder &&
                    ctx.game->buffs().regenShieldsOf(holder->getPlayerId(), each.card->getId()) > 0) {
                    return manual;
                }
            }
            writes = beside;
        }
    }
    if (gate.turn) {
        if (!ctx.game) {
            return manual;
        }
        if (rules::LinkGate::sameTeam(ctx.game->turn().getActivePlayer(), ctx.caster->getPlayerId()) !=
            gate.turnWanted) {
            return skip();
        }
    }
    if (!gate.manaNeeded.isEmpty()) {
        QList<int> spent;
        if (!manaSpentOf(ctx, spent)) {
            return manual;
        }
        for (int i = 0; i < gate.manaNeeded.size(); ++i) {
            if (gate.manaNeeded.at(i) > (i < spent.size() ? spent.at(i) : 0)) {
                return skip();
            }
        }
    }
    if (!gate.manaNotNeeded.isEmpty()) {
        // `ConditionManaNotSpent$`: the second link of a Mythos cycle, which runs only when the named colours were not
        // all spent. Unknown mana stays manual, never "not spent".
        QList<int> spent;
        if (!manaSpentOf(ctx, spent)) {
            return manual;
        }
        bool allSpent = true;
        for (int i = 0; i < gate.manaNotNeeded.size(); ++i) {
            if (gate.manaNotNeeded.at(i) > (i < spent.size() ? spent.at(i) : 0)) {
                allSpent = false;
                break;
            }
        }
        if (allSpent) {
            return skip();
        }
    }
    if (gate.opponentTurn) {
        if (!ctx.game) {
            return manual;
        }
        if (rules::LinkGate::sameTeam(ctx.game->turn().getActivePlayer(), ctx.caster->getPlayerId())) {
            return skip();
        }
    }
    if (gate.firstCombat) {
        const auto history = ctx.game ? ctx.game->getTurnHistory() : nullptr;
        if (!history) {
            return manual;
        }
        if (!rules::LinkGate::firstCombatHolds(history->combatsBegun, ctx.game->turn().getActivePhase())) {
            return skip();
        }
    }
    if (!gate.phases.isEmpty()) {
        if (!ctx.game) {
            return manual;
        }
        if (!gate.phases.contains(ctx.game->turn().getActivePhase())) {
            return skip();
        }
    }
    if (gate.blessing) {
        bool hasBlessing = ctx.plannedAscend || (ctx.game && ctx.game->hasCitysBlessing(ctx.caster->getPlayerId()));
        if (!hasBlessing && ctx.game && ctx.library) {
            bool hasAscendPermanent = false;
            for (const Server_Card *permanent : serverrules::permanentsOf(ctx.caster)) {
                if (permanent->getFaceDown() || permanent->isOfferedTrigger()) {
                    continue;
                }
                const rules::CardFace *permFace = serverrules::faceOf(*ctx.library, permanent);
                if (permFace && permFace->keywords.contains(QStringLiteral("Ascend"))) {
                    hasAscendPermanent = true;
                    break;
                }
            }
            if (hasAscendPermanent) {
                bool onlyTokensEarlier = true;
                for (int i = 0; i < earlier && i < links.size(); ++i) {
                    const QString &api = links.at(i).api;
                    if (api != QLatin1String("Token") && api != QLatin1String("TargetOnly") &&
                        api != QLatin1String("ChoosePlayer") && api != QLatin1String("Cleanup") &&
                        api != QLatin1String("DamageResolve") && api != QLatin1String("Nothing")) {
                        onlyTokensEarlier = false;
                        break;
                    }
                }
                if (!onlyTokensEarlier) {
                    return dependsOnEarlier();
                }
                int plannedOwnTokens = 0;
                if (ctx.plannedTokenFacts) {
                    for (const rules::CardFacts &tokenFacts : *ctx.plannedTokenFacts) {
                        if (tokenFacts.youControl) {
                            ++plannedOwnTokens;
                        }
                    }
                }
                if (ctx.tokensPlanned &&
                    (!ctx.plannedTokenFacts || ctx.plannedTokenFacts->size() < *ctx.tokensPlanned)) {
                    return dependsOnEarlier();
                }
                hasBlessing = serverrules::countControlledPermanents(ctx.caster) + plannedOwnTokens >= 10;
            }
        }
        if (!hasBlessing) {
            return skip();
        }
        if (!gate.hasPresence) {
            return {};
        }
    }
    if (!gate.hasPresence && !gate.blessing && gate.named.named.isEmpty() &&
        gate.noDifferentColors.kind == rules::DefinedSpec::Kind::Unsupported && gate.lifeTotal.isEmpty() &&
        gate.playerContains.isEmpty() && gate.chosenColor.isEmpty()) {
        return {}; // only a turn, phase, combat or mana gate, and it holds
    }
    // CR 608.2b: an earlier "up to one" target that was not chosen leaves `Targeted` empty, so the gate counts 0.
    if (gate.hasPresence && !gate.onBattlefield && gate.zone.isEmpty() && !gate.parentTarget &&
        gate.defined.kind == rules::DefinedSpec::Kind::Targeted && ctx.targets.isEmpty() && !ctx.targetCard &&
        !ctx.targetPlayer && optionalTargetOnly(links, index)) {
        const auto holds = [&](const rules::ConditionCompare &compare) -> std::optional<bool> {
            int right = compare.value;
            if (!compare.operandSVar.isEmpty() && !effectsupport::evalAmount(compare.operandSVar, ctx, &right)) {
                return std::nullopt;
            }
            return compare.test(0, right);
        };
        const std::optional<bool> first = holds(gate.compare);
        const std::optional<bool> second = gate.hasSecondPresence ? holds(gate.compare2) : std::optional<bool>(true);
        if (!first || !second) {
            return manual;
        }
        return *first && *second ? QString() : skip();
    }
    // `ConditionPlayerDefined$ Remembered` when nobody was remembered: the set contains no one, so the condition fails
    // (Mishra's War Machine after the discard: no damage, no tap). No earlier link can change that, so it is read
    // before the writes are judged. A memory the server doesn't know stays with the resolver below, except after a
    // damage link that a paid UnlessCost$ skipped: that link remembered nobody.
    if (!gate.playerContains.isEmpty() &&
        rules::PlayerSpec::parse(gate.playerDefined).kind == rules::PlayerSpec::Kind::RememberedPlayers) {
        const std::optional<QList<int>> ids = definedresolver::rememberedPlayerIds(ctx);
        if (ids ? ids->isEmpty() : (ctx.remembered && ctx.remembered->damageSkipped)) {
            return skip();
        }
    }
    // LINK-FACTS-FIX: a type or colour test is only as good as the board's types. When a static ability on the board
    // adds, removes or sets card types (a Spacecraft that is a creature from N counters, a permanent that is one from
    // a life total), an earlier link may change them without writing anything the table lists, so the test reads
    // everything and any earlier effect disturbs it. On an ordinary board a creature count stays automatic.
    rules::linkfacts::Reads reads = gate.reads;
    if (reads.facts.types && writes.any && serverrules::anyTypeChangingStatic(ctx.players, *ctx.library)) {
        reads.facts = rules::linkfacts::Facts::everything();
    }
    // H8: a trigger that hands over only the card's last-known facts and controller (a counter put on a creature that
    // may be dead by now): the gate judges that record, which no earlier link can change.
    const std::optional<rules::CardFacts> *recorded = nullptr;
    if (gate.defined.kind == rules::DefinedSpec::Kind::Triggered && !gate.parentTarget && !ctx.triggeredCard &&
        ctx.spell && ctx.spell->isOfferedTrigger() && !ctx.spell->getOfferedEvent().newCardPtr() &&
        ctx.spell->getOfferedEvent().cardLki) {
        recorded = &ctx.spell->getOfferedEvent().cardLki;
        reads = rules::linkfacts::Reads();
    }
    if (storyUndisturbed(links, index, earlier, gate, ctx)) {
        reads = rules::linkfacts::Reads();
    }
    if (rules::linkfacts::conflicts(reads, writes) ||
        (gate.selector.usesX() && effectEarlier &&
         !(ctx.svars &&
           rules::LinkGate::xStableAfter(ctx.svars->value(gate.selector.xVar), !nonMoveEarlier, writes)))) {
        return dependsOnEarlier();
    }
    // T5A: `Condition$ <named>` is the named condition a static ability reads (StaticCondition): measure it from the
    // caster's side of the board. Its reads are everything (storyUndisturbed aside), so an earlier link makes it depend
    // on earlier.
    if (!gate.named.named.isEmpty()) {
        const Server_Player *controller = ctx.caster;
        const Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        rules::BoardView board = serverrules::buildBoard(ctx.players, *ctx.library, controller, source,
                                                         serverrules::anyTypeChangingStatic(ctx.players, *ctx.library));
        board.yourTurn = ctx.game && ctx.game->turn().getActivePlayer() == controller->getPlayerId();
        if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            board.yourLife = life->getCount();
        }
        if (ctx.game) {
            board.enduringStoryLatched = ctx.game->hasEnduringStory(controller->getPlayerId()); // Storied
        }
        if (ctx.spell && ctx.spell->getTimesKicked() >= 0) {
            board.timesKicked = ctx.spell->getTimesKicked(); // recorded by CostPayer; a manual cast leaves it unknown
        }
        if (ctx.spell && ctx.spell->getAnnouncedNumber() >= 0 && !ctx.spell->isOfferedAbility() &&
            !ctx.spell->isOfferedTrigger() && !board.chosenNumber) {
            board.chosenNumber = ctx.spell->getAnnouncedNumber(); // ANNOUNCED-NUMBER
        }
        if (ctx.spell && !ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger()) {
            board.announcedCounts = ctx.spell->getAnnouncedCounts(); // ANNOUNCED-COST
        }
        if (ctx.spell && ctx.spell->getTimesCostRepeated() >= 0) {
            board.timesCostRepeated = ctx.spell->getTimesCostRepeated();
        }
        if (ctx.spell && ctx.spell->getBargained() >= 0) {
            board.bargained = ctx.spell->getBargained() > 0; // the caster's answer as it resolves
        }
        if (ctx.spell && ctx.spell->getZone() && ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
            !ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility()) {
            // KW-FORETELL: the spell keeps its foretell epoch while it is cast, so on the stack it says whether the
            // card was foretold (CR 702.143a), which is what `Condition$ Foretold` asks; a card never foretold has -1.
            board.foretold = ctx.spell->getForetoldEpoch() >= 0;
        }
        const QMap<QString, QString> noSvars;
        const rules::Match holds = gate.named.evaluate(gate.named.measure(board, ctx.svars ? *ctx.svars : noSvars));
        if (holds == rules::Match::Unknown) {
            return manual;
        }
        if (holds == rules::Match::No) {
            return skip();
        }
    }
    // TOKEN-CHOSEN-COLOR: `ConditionChosenColor$` reads the colour the source permanent chose as it entered (a
    // ChooseColor answer kept on the card). No chosen colour means the choice is unknown: manual, never a guess.
    if (!gate.chosenColor.isEmpty()) {
        const QString stored = ctx.sourcePermanent ? ctx.sourcePermanent->getChosenColor().trimmed() : QString();
        if (stored.isEmpty()) {
            return manual;
        }
        const auto names = [](const QString &text) {
            QStringList out;
            for (const QString &raw : rules::splitTrimmed(text, QLatin1Char(','), Qt::KeepEmptyParts)) {
                const QString word = raw.toLower();
                const auto index = word.size() == 1 ? rules::wubrgLetters().indexOf(word.at(0).toUpper()) : -1;
                const QString name = index < 0 ? word : rules::wubrgLowerNames().at(index);
                if (!name.isEmpty() && !out.contains(name)) {
                    out.append(name);
                }
            }
            return out;
        };
        const QStringList have = names(stored);
        bool any = false;
        for (const QString &want : names(gate.chosenColor)) {
            any = any || have.contains(want);
        }
        if (!any) {
            return skip();
        }
    }
    // T5A: `ConditionNoDifferentColors$`: every named card must share one colour set.
    if (gate.noDifferentColors.kind != rules::DefinedSpec::Kind::Unsupported) {
        rules::LinkGate named = gate;
        named.defined = gate.noDifferentColors;
        named.parentTarget = false;
        named.sacrificed = false;
        named.returned = false;
        named.discarded = false;
        named.lki = false;
        QList<Server_Card *> cards;
        bool remembered = false;
        if (const QString reason = definedCards(named, ctx, cards, remembered); !reason.isEmpty()) {
            return reason;
        }
        if (cards.isEmpty()) {
            return skip(); // Forge: no first card, the condition fails
        }
        std::optional<QStringList> colors;
        for (const Server_Card *card : cards) {
            Server_CardZone *zone = card->getZone();
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            const rules::CardFacts facts = serverrules::factsOf(
                *ctx.library, card, holder == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
            if (!facts.colorsKnown) {
                return manual;
            }
            if (!colors) {
                colors = facts.colors;
            } else if (!rules::LinkGate::sameColors(*colors, facts.colors)) {
                return skip();
            }
        }
    }
    // T5A: `ConditionPlayerContains$` names players that must all be in the `ConditionPlayerDefined$` set.
    if (!gate.playerContains.isEmpty()) {
        if (!ctx.definedPlayers) {
            return manual;
        }
        const QList<Server_Player *> defined = ctx.definedPlayers(gate.playerDefined);
        const QList<Server_Player *> contains = ctx.definedPlayers(gate.playerContains);
        if (defined.isEmpty() || contains.isEmpty()) {
            return manual;
        }
        for (const Server_Player *player : contains) {
            if (!defined.contains(player)) {
                return skip();
            }
        }
    }
    // T5A: `ConditionLifeTotal$` read against `ConditionLifeAmount$` (a literal or an SVar/X operand).
    if (!gate.lifeTotal.isEmpty()) {
        if (!ctx.definedPlayers) {
            return manual;
        }
        const QList<Server_Player *> named = ctx.definedPlayers(gate.lifeTotal);
        if (named.isEmpty()) {
            return manual;
        }
        int right = gate.lifeAmount.value;
        if (!gate.lifeAmount.operandSVar.isEmpty() &&
            !effectsupport::evalAmount(gate.lifeAmount.operandSVar, ctx, &right)) {
            return manual;
        }
        for (const Server_Player *player : named) {
            if (!gate.lifeAmount.test(player->getLifeTotal(), right)) {
                return skip();
            }
        }
    }
    if (!gate.hasPresence) {
        return {}; // the named, life and player gates above held; there is no count to test
    }
    int count = 0;
    auto tally = [&](const rules::ValidSelector &sel, const Server_Card *card, bool isRemembered, int &into) -> bool {
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        const bool onTable = zone && zone->getName() == QLatin1String(ZoneNames::TABLE);
        rules::CardFacts facts = serverrules::factsOf(
            *ctx.library, card, holder == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
            ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
        // `Card.NamedCard`: the name an earlier link of this resolve chose (Vexing Arcanix) is only on the plan yet.
        effectsupport::applySpellChosenType(facts, ctx.remembered);
        // `Card.ChosenCard`: the cards an earlier ChooseCard of this resolve planned.
        if (ctx.remembered && ctx.remembered->chosenProduced) {
            facts.chosenCardKnown = true;
            facts.isChosenCard = ctx.remembered->chosen.contains(const_cast<Server_Card *>(card));
        }
        if (zone && !onTable) {
            facts.offBattlefield = true; // `Permanent` must not match an instant or sorcery
            facts.ownerKnown = true;     // off the battlefield a card is in its owner's zone
            facts.youOwn = holder == ctx.caster;
            // T8-816: an earlier recorded move of the chosen card puts it onto the battlefield (its step has not run
            // yet); the resolver notes it in movedFromLibrary, and only such a move leaves the writes unjudged here.
            if (rules::readsChosenMoves(link) && ctx.remembered && ctx.remembered->movedFromLibrary.contains(card)) {
                facts.offBattlefield = false;
            }
        }
        if (isRemembered) {
            facts.rememberedKnown = true;
            facts.isRemembered = true;
        }
        if (ctx.remembered) {
            // `IsImprinted` / `SharesCMCWith Imprinted`: this resolve's imprinted set while it has one, else the cards
            // the source permanent keeps, as definedCards reads `Imprinted`.
            const QList<Server_Card *> imprinted = definedresolver::imprintedSet(ctx).value_or(QList<Server_Card *>());
            facts.imprintedKnown = true;
            facts.isImprinted = imprinted.contains(card);
            rules::CardFacts::ManaValueRef &values = facts.imprintedNames.manaValues;
            values.known = true;
            // T8-675: `sharesCardTypeWith Imprinted` reads the types of the same cards (Creeping Dread).
            rules::CardFacts::CreatureTypeRef &types = facts.imprintedTypeRef;
            types.known = true;
            for (const Server_Card *each : imprinted) {
                if (!serverrules::exists(each)) {
                    continue;
                }
                const rules::CardFacts other = serverrules::factsOf(*ctx.library, each, false);
                types.known = types.known && other.typesKnown;
                types.typesMutable = types.typesMutable || other.typesMutable;
                types.changeling = types.changeling || other.changeling;
                for (const QString &t : other.types) {
                    if (!types.types.contains(t)) {
                        types.types.append(t);
                    }
                }
                if (!other.cmcKnown) {
                    values.known = false;
                } else if (!values.values.contains(other.cmc)) {
                    values.values.append(other.cmc);
                }
            }
        }
        const rules::Match m = sel.matches(facts);
        if (m == rules::Match::Unknown) {
            return false;
        }
        if (m == rules::Match::Yes) {
            ++into;
        }
        return true;
    };
    /// One count over the cards of this gate's zone set (or the defined cards), with @p selector.
    auto countWith = [&](const rules::ValidSelector &selector, const QString &raw, int &into) -> QString {
        if (!gate.rememberedPlayerForm.isEmpty()) {
            // `ConditionPresent$ Player|Opponent|You` over `ConditionDefined$ Remembered`: the players an earlier
            // link remembered (a PutCounter's RememberPut). Unknown memory refuses, never counts zero.
            const std::optional<QList<int>> ids = definedresolver::rememberedPlayerIds(ctx);
            if (!ids) {
                return manual;
            }
            const rules::PlayerSpec who = rules::PlayerSpec::parse(gate.rememberedPlayerForm);
            for (const int id : *ids) {
                if (who.kind == rules::PlayerSpec::Kind::Each ||
                    (who.kind == rules::PlayerSpec::Kind::You && id == ctx.caster->getPlayerId()) ||
                    (who.kind == rules::PlayerSpec::Kind::Opponents && id != ctx.caster->getPlayerId())) {
                    ++into;
                }
            }
            return {};
        }
        rules::ValidSelector sel = selector;
        if (sel.usesX()) { // `Card.cmcLEX`: SVar X, counted now like the compare's operand.
            int x = 0;
            if (!effectsupport::evalAmount(sel.xVar, ctx, &x)) {
                return manual;
            }
            sel.bindX(x);
        }
        // T8-935: no cost recorded a sacrifice, but an earlier link of this resolve remembered the card it sacrificed
        // (a switched `UnlessCost$ Sac<..>` payment): read that memory like any remembered card, an empty one meaning
        // nothing was sacrificed.
        const bool sacrificedFromMemory = gate.sacrificed && !(ctx.spell && ctx.spell->getPaidSacrificed()) &&
                                          ctx.remembered && ctx.remembered->produced;
        if (!sacrificedFromMemory && (gate.sacrificed || gate.returned || gate.discarded || gate.tapped)) {
            // COST-PAID-LKI: the facts recorded when the spell or ability's cost was paid (`ConditionDefined$
            // Sacrificed|Returned|Discarded`). Not recorded (a cost the picker didn't take, a payment by hand):
            // manual, never false.
            if (!ctx.spell || (gate.returned && !ctx.spell->isOfferedAbility())) {
                return manual;
            }
            const std::optional<QList<rules::CardFacts>> &paid = gate.sacrificed ? ctx.spell->getPaidSacrificed()
                                                                 : gate.returned ? ctx.spell->getPaidReturned()
                                                                 : gate.tapped   ? ctx.spell->getPaidTapped()
                                                                                 : ctx.spell->getPaidDiscarded();
            if (!paid) {
                return manual;
            }
            for (const rules::CardFacts &facts : *paid) {
                const rules::Match m = sel.matches(facts);
                if (m == rules::Match::Unknown) {
                    return manual;
                }
                if (m == rules::Match::Yes) {
                    ++into;
                }
            }
        } else if (!gate.zone.isEmpty()) {
            // H8: `ConditionZone$ Graveyard|Hand|Exile|Library|Stack`: the matching cards of every player's zone. The
            // resolving spell is itself on the stack and is not counted; a `Self` test over any zone list that
            // includes the stack is left to the players.
            const QStringList zones = gate.zone.split(QLatin1Char(','));
            if (zones.contains(QLatin1String("Stack")) && raw.contains(QLatin1String("Self"))) {
                // KW-TEAMWORK: `ConditionZone$ Stack | ConditionPresent$ Card.Self+Teamwork` asks the resolving spell
                // about itself: its own cast flags. Any other Self test over the stack is left to the players.
                const bool onStack = zones.size() == 1 && ctx.spell && !ctx.spell->isOfferedAbility() &&
                                     !ctx.spell->isOfferedTrigger() && ctx.spell->getZone() &&
                                     ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK);
                if (!onStack || !raw.trimmed().startsWith(QLatin1String("Card.Self"))) {
                    return manual;
                }
                rules::CardFacts facts = serverrules::factsOf(*ctx.library, ctx.spell, true, true);
                const rules::CardFace *selfFace = serverrules::faceOf(*ctx.library, ctx.spell);
                const std::optional<bool> teamwork =
                    rules::teamworkPaid(selfFace ? selfFace->keywords : QStringList(), ctx.spell->getTeamwork());
                facts.teamworkKnown = teamwork.has_value();
                facts.teamwork = teamwork.value_or(false);
                const rules::Match m = sel.matches(facts);
                if (m == rules::Match::Unknown) {
                    return manual;
                }
                into = m == rules::Match::Yes ? 1 : 0;
                return {};
            }
            for (const QString &rawZone : zones) {
                const QString zoneName = rawZone.trimmed();
                if (zoneName.isEmpty()) {
                    continue;
                }
                if (zoneName == QLatin1String("Battlefield")) {
                    for (Server_Player *player : ctx.players) {
                        for (const Server_Card *permanent : serverrules::permanentsOf(player)) {
                            if (!tally(sel, permanent, false, into)) {
                                return manual;
                            }
                        }
                    }
                    continue;
                }
                const QString name = conditionZoneName(zoneName);
                for (Server_Player *player : ctx.players) {
                    Server_CardZone *cards = player->getZones().value(name);
                    for (const Server_Card *card : cards ? cards->getCards() : QList<Server_Card *>()) {
                        if (card == ctx.spell || card->isOfferedTrigger()) {
                            continue;
                        }
                        if (!tally(sel, card, false, into)) {
                            return manual;
                        }
                    }
                }
            }
        } else if (gate.onBattlefield) {
            for (Server_Player *player : ctx.players) {
                for (const Server_Card *permanent : serverrules::permanentsOf(player)) {
                    if (!tally(sel, permanent, false, into)) {
                        return manual;
                    }
                }
            }
        } else if (recorded) {
            rules::CardFacts facts = **recorded;
            facts.youControl = ctx.spell->getOfferedEvent().cardLkiController == ctx.caster->getPlayerId();
            facts.isSource = false;
            const rules::Match m = sel.matches(facts);
            if (m == rules::Match::Unknown) {
                return manual;
            }
            into = m == rules::Match::Yes ? 1 : 0;
        } else {
            QList<Server_Card *> cards;
            bool remembered = false;
            if (const QString reason = definedCards(gate, ctx, cards, remembered); !reason.isEmpty()) {
                return reason;
            }
            if (gate.lkiNeedsFacts) {
                // LKI: the card answers as it last was (CR 608.2h). No record for one of them: manual, never false.
                for (const Server_Card *card : cards) {
                    if (!ctx.remembered || !remembered || !ctx.remembered->lkiFacts.contains(card)) {
                        return manual;
                    }
                    const rules::Match m = sel.matches(ctx.remembered->lkiFacts.value(card));
                    if (m == rules::Match::Unknown) {
                        return manual;
                    }
                    into += m == rules::Match::Yes ? 1 : 0;
                }
                return {};
            }
            for (const Server_Card *card : cards) {
                const bool offTable = !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE);
                if (ctx.targetLastKnown && !gate.parentTarget &&
                    gate.defined.kind == rules::DefinedSpec::Kind::Targeted && cards.size() == 1 && offTable) {
                    // CR 608.2h: the target left the battlefield after the plan: judge what it last was there.
                    const rules::Match m = sel.matches(*ctx.targetLastKnown);
                    if (m == rules::Match::Unknown) {
                        return manual;
                    }
                    into += m == rules::Match::Yes ? 1 : 0;
                    continue;
                }
                if (!tally(sel, card, remembered, into)) {
                    return manual;
                }
            }
        }
        return {};
    };
    const QString presence = rules::LinkConditionGateLinkSpec(link).hasIsPresent()
                                 ? rules::LinkConditionGateLinkSpec(link).isPresent()
                             : rules::LinkConditionGateLinkSpec(link).hasConditionPresent()
                                 ? rules::LinkConditionGateLinkSpec(link).conditionPresent()
                                 : rules::LinkConditionGateLinkSpec(link).conditionNotPresent();
    if (const QString reason = countWith(gate.selector, presence, count); !reason.isEmpty()) {
        return reason;
    }
    if (gate.hasSecondPresence) {
        // `ConditionPresent2$`: a second count over the same zone set, ANDed with the first (Forge's isPresent2).
        int second = 0;
        if (const QString reason =
                countWith(gate.selector2, rules::LinkConditionGateLinkSpec(link).conditionPresent2(), second);
            !reason.isEmpty()) {
            return reason;
        }
        int right = gate.compare2.value;
        if (!gate.compare2.operandSVar.isEmpty() &&
            !effectsupport::evalAmount(gate.compare2.operandSVar, ctx, &right)) {
            return manual;
        }
        if (!gate.compare2.test(second, right)) {
            return skip();
        }
    }
    int right = gate.compare.value;
    if (!gate.compare.operandSVar.isEmpty() && !effectsupport::evalAmount(gate.compare.operandSVar, ctx, &right)) {
        return manual;
    }
    return gate.compare.test(count, right) ? QString() : skip();
}

} // namespace

QString check(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &ctx)
{
    return measure(links, index, index, ctx);
}

namespace
{
/// True when every static on the board that gives or takes away a card type can be read now: the grant is understood,
/// and a gate on it (a life total, a count) measures to a yes or a no. Otherwise a creature count read after an earlier
/// step could miss a creature the static makes, and the guard would skip a step it should run.
bool typeGrantsReadable(const EffectPlanContext &ctx)
{
    if (!ctx.library) {
        return true;
    }
    static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                          "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
    for (const Server_Player *player : ctx.players) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            const rules::CardFace *face = (card->getFaceDown() || !serverrules::exists(card))
                                              ? nullptr
                                              : serverrules::printedFaceOf(*ctx.library, card);
            for (const rules::ScriptAbility &ability : face ? face->statics : QList<rules::ScriptAbility>()) {
                if (!rules::changesTypes(ability)) {
                    continue;
                }
                const rules::TypeGrant grant = serverrules::typeGrantOf(ability, face->svars);
                if (!grant.supported()) {
                    return false;
                }
                bool cardType = grant.removal.touchesCardTypes();
                for (const QString &type : grant.types) {
                    cardType = cardType || cardTypes.contains(type);
                }
                if (!cardType || !grant.condition.conditional) {
                    continue;
                }
                const rules::BoardView board =
                    serverrules::buildBoard(ctx.players, *ctx.library, player, card,
                                            serverrules::anyTypeChangingStatic(ctx.players, *ctx.library));
                if (grant.condition.evaluate(grant.condition.measure(board, face->svars)) == rules::Match::Unknown) {
                    return false;
                }
            }
        }
    }
    return true;
}
} // namespace

QString measureNow(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &ctx)
{
    // F1-5: a gate on the spell's own target, behind a link that may have moved it, can't be read at step time: the
    // guard would see the card where it is now (a destroyed tapped creature, untapped in the graveyard), not as it was
    // when it left (CR 608.2h). It stays with the players.
    if (const rules::LinkGate gate = rules::LinkGate::parse(links.at(index));
        gate.present && !gate.onBattlefield && gate.defined.kind == rules::DefinedSpec::Kind::Targeted) {
        // A gate on the chain's target reads it where the earlier links left it. That is only wrong when it may
        // have left the battlefield (CR 608.2h): damage, counters, a pump, a tap or a move between other zones
        // leave it where it is, and a selector that reads what a card keeps in every zone (types, colours, name,
        // mana value) gives the same answer after a move. More than one targeting link makes "the target"
        // ambiguous. A link that takes its own target is read live instead: the target is chosen when it runs, so
        // no earlier link can have moved it.
        const bool ownTarget = !gate.parentTarget && rules::LinkConditionGateLinkSpec(links.at(index)).hasValidTgts();
        if (!ownTarget) {
            const bool moveStable = rules::linkfacts::selectorSurvivesMove(
                rules::LinkConditionGateLinkSpec(links.at(index)).conditionPresent());
            int targeting = rules::LinkConditionGateLinkSpec(links.at(index)).hasValidTgts() ? 1 : 0;
            rules::linkfacts::Writes writes;
            for (int i = 0; i < index; ++i) {
                // Neutral links (TargetOnly) don't count, as in Writes::add (link_facts.h).
                targeting += (!rules::linkfacts::Writes::isNeutral(links.at(i).api) &&
                              rules::LinkConditionGateLinkSpec(links.at(i)).hasValidTgts())
                                 ? 1
                                 : 0;
                writes.add(links.at(i));
            }
            // CR 608.2h: a lone target that still stands on the battlefield now has its facts recorded, and the
            // guard reads that record once an earlier link has moved it (gateReader, lastKnownTarget).
            const Server_Card *lone = ctx.targets.size() == 1 ? ctx.targets.first().card : ctx.targetCard;
            const bool recordable =
                ctx.targetLastKnown ||
                (lone && ctx.library && !lone->getFaceDown() && lone->getZone() &&
                 lone->getZone()->getName() == QLatin1String(ZoneNames::TABLE) && !gate.parentTarget);
            if (targeting > 1 ||
                (!moveStable && writes.mayRemoveFromBattlefield() && (!recordable || writes.alteredBeforeRemoval))) {
                return manual;
            }
        }
    }
    // F1-5: the guard reads types at step time, which is only right when the statics that give them can be read.
    if (rules::LinkConditionGateLinkSpec(links.at(index)).hasConditionPresent() && !typeGrantsReadable(ctx)) {
        return manual;
    }
    return measure(links, index, 0, ctx);
}

} // namespace linkgate
