#include "defined_resolver.h"

#include "effect_support.h"
#include "effects/exiled_with.h"
#include "server_arrow.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace definedresolver
{

namespace
{
/// The server's zone name for a zone word of a `Valid<Zone>` form (`ValidLibrary` reads the deck).
QString zoneKeyOf(const QString &zoneWord)
{
    if (zoneWord == QLatin1String("Exile")) {
        return QString::fromLatin1(ZoneNames::EXILE);
    }
    if (zoneWord == QLatin1String("Hand")) {
        return QString::fromLatin1(ZoneNames::HAND);
    }
    if (zoneWord == QLatin1String("Library")) {
        return QString::fromLatin1(ZoneNames::DECK);
    }
    if (zoneWord == QLatin1String("Graveyard")) {
        return QString::fromLatin1(ZoneNames::GRAVE);
    }
    return {};
}

/// DELAYED-REFS: whether @p card was remembered on the battlefield by the delayed trigger now resolving and has left it
/// since, even if it came back (rules 400.7 and 603.7c). A change of controller is no zone change.
bool leftSinceRemembered(const EffectPlanContext &ctx, const Server_Card *card)
{
    if (!ctx.spell || !ctx.spell->isOfferedTrigger() || !rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
        return false;
    }
    const int effectId = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
    for (const EffectStatic &entry : ctx.game->getEffectStatics()) {
        if (!entry.delayed || entry.id != effectId) {
            continue;
        }
        return std::any_of(entry.remembered.cbegin(), entry.remembered.cend(), [card](const RememberedObject &object) {
            const bool same = object.serial != 0 ? object.serial == card->getSerial() : object.card == card;
            return same && object.zone == QLatin1String(ZoneNames::TABLE) && object.zoneChanges >= 0 &&
                   object.zoneChanges != card->getZoneChanges();
        });
    }
    return false;
}

/// CR 400.7: whether the delayed trigger now resolving has a recorded source that has changed zones since.
bool delayedSourceChanged(const EffectPlanContext &ctx)
{
    if (!ctx.game || !ctx.spell || !ctx.spell->isOfferedTrigger() ||
        !rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
        return false;
    }
    const int effectId = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
    for (const EffectStatic &entry : ctx.game->getEffectStatics()) {
        if (!entry.delayed || entry.id != effectId) {
            continue;
        }
        const Server_Card *source = serverrules::effectSourceCard(ctx.game, entry);
        return source && entry.sourceZoneChanges >= 0 && source->getZoneChanges() != entry.sourceZoneChanges;
    }
    return false;
}

/// F3-5: the permanent whose stored memory a link with no earlier producer reads: the source, on the battlefield, with
/// a memory the server knows. Null otherwise (a source that left, or a memory a player resolved by hand).
const Server_Card *memoryHolder(const EffectPlanContext &ctx)
{
    const Server_Card *source = ctx.sourcePermanent;
    if (!source || !source->getZone() || !source->isRememberedKnown()) {
        return nullptr;
    }
    // An activated ability of an Effect object reads that object's memory wherever the object is: its emblem card
    // lives in the command zone, never on the battlefield.
    const bool carried = ctx.spell && ctx.spell->isOfferedAbility() && ctx.spell->getOfferedTriggerSource() == source &&
                         serverrules::isEffectEmblemCard(ctx.game, source);
    if (!carried && source->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
        return nullptr;
    }
    return source;
}

/// F3-6: what the permanent that set off the offered leaves-the-battlefield trigger now resolving knew as it left. The
/// offer has no source then (the card is a leaver), so the card and the count of its leaving come from the event
/// record. Only a `ValidCard$ Card.Self` Dies / ChangesZone trigger qualifies: for any other the event card is not
/// the trigger's own source. Nullopt when anything here does not hold; the caller refuses then.
std::optional<Server_Card::DepartedView> departedMemoryOf(const EffectPlanContext &ctx)
{
    if (ctx.sourcePermanent || !ctx.library || !ctx.spell || !ctx.spell->isOfferedTrigger()) {
        return std::nullopt;
    }
    const int index = ctx.spell->getOfferedTrigger();
    if (rules::isEffectTriggerOffer(index) || rules::isWardOffer(index)) {
        return std::nullopt;
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(*ctx.library, ctx.spell);
    if (!choice || index < 0 || index >= choice.script->faces[choice.face].triggers.size()) {
        return std::nullopt;
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    const rules::TriggerSpec trigger = rules::cachedTriggerSpec(face, face.triggers[index]);
    if (!trigger.selfOnly ||
        (trigger.event != rules::TriggerSpec::Event::Dies && trigger.event != rules::TriggerSpec::Event::ZoneChanged)) {
        return std::nullopt;
    }
    // The record keeps the card as it was one zone change after the event (LKI-TRIGGERED): the leaving was the one
    // before.
    const TriggerEventRecord &record = ctx.spell->getOfferedEvent();
    const auto *left = qobject_cast<const Server_Card *>(record.newCard.data());
    if (!left || record.newCardZoneChanges < 1) {
        return std::nullopt;
    }
    return left->departedMemoryAt(record.newCardZoneChanges - 1);
}

/// The cards "remembered" means for the link being planned. F3-5: an earlier link of this resolve wins; with none, the
/// permanent's stored cards stand in. A card that moved since is no longer among them (it is a new object). Nullopt
/// when only another resolve knows them.
std::optional<QList<Server_Card *>> rememberedCardsOf(const EffectPlanContext &ctx)
{
    if (ctx.remembered && ctx.remembered->produced) {
        return ctx.remembered->cards;
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
        ctx.spell->isRememberedKnown()) {
        return ctx.spell->getRememberedCards(); // the cards a reflexive trigger carries (RememberObjects$)
    }
    if (const Server_Card *holder = memoryHolder(ctx)) {
        return holder->getRememberedCards();
    }
    if (const auto departed = departedMemoryOf(ctx); departed && departed->known) {
        return departed->cards; // F3-6: what it remembered as it left the battlefield
    }
    return std::nullopt;
}

/// The players "remembered" means for the link being planned (PLAYER-SUBJECTS): the ones an earlier link of this
/// resolve remembered (a Discard's RememberDiscardingPlayers, the players a carried trigger remembered), else the
/// ones the source permanent stored. Nullopt when nothing here knows them.
std::optional<QList<int>> rememberedPlayerIdsOf(const EffectPlanContext &ctx)
{
    if (ctx.remembered && ctx.remembered->playersProduced) {
        QList<int> ids;
        for (const Server_Player *player : ctx.remembered->players) {
            if (player) {
                ids.append(player->getPlayerId());
            }
        }
        return ids;
    }
    if (const Server_Card *holder = memoryHolder(ctx)) {
        return holder->getRememberedPlayers();
    }
    if (const auto departed = departedMemoryOf(ctx); departed && departed->known) {
        return departed->players;
    }
    return std::nullopt;
}
} // namespace

namespace
{
/// Filters @p card through the selector of a filtered Defined$ form (`Remembered.Creature`, `Targeted.Artifact`),
/// judged against the board as it is planned. Yes when the form has no filter (or the facts are not built).
rules::Match filterMatch(const rules::DefinedSpec &spec, const EffectPlanContext &ctx, Server_Card *card)
{
    if (spec.selector.source.isEmpty() || !ctx.library) {
        return rules::Match::Yes;
    }
    Server_CardZone *cardZone = card ? card->getZone() : nullptr;
    auto *cardHolder = cardZone ? qobject_cast<Server_Player *>(cardZone->getPlayer()) : nullptr;
    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, cardHolder == ctx.caster,
                                                  ctx.sourcePermanent && card == ctx.sourcePermanent,
                                                  ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
    // A card that is not on the battlefield now (an OriginalHost that left, or a phased-out permanent, which does not
    // exist) fails `inZoneBattlefield`.
    facts.offBattlefield = !cardZone || cardZone->getName() != QLatin1String(ZoneNames::TABLE) ||
                           !serverrules::exists(card);
    effectsupport::applySpellChosenType(facts, ctx.remembered);
    effectsupport::applyEffectTargetFacts(facts, ctx, card);
    if (ctx.remembered && (ctx.remembered->produced || ctx.remembered->cleared)) {
        facts.rememberedKnown = true;
        facts.isRemembered = ctx.remembered->cards.contains(card);
    }
    if (ctx.remembered && ctx.remembered->chosenProduced) {
        facts.chosenCardKnown = true;
        facts.isChosenCard = ctx.remembered->chosen.contains(card);
    }
    return spec.selector.matches(facts);
}

QString resolveCardsIn(const rules::DefinedSpec &spec,
                       const EffectPlanContext &ctx,
                       const QString &zoneName,
                       bool anywhere,
                       QList<EffectTarget> &out,
                       bool includePhasedOut = false)
{
    const QString where = anywhere                                        ? QStringLiteral("game")
                          : zoneName == QLatin1String(ZoneNames::TABLE)   ? QStringLiteral("battlefield")
                          : zoneName == QLatin1String(ZoneNames::EXILE)   ? QStringLiteral("exile")
                          : zoneName == QLatin1String(ZoneNames::HAND)    ? QStringLiteral("hand")
                          : zoneName == QLatin1String(ZoneNames::DECK)    ? QStringLiteral("library")
                          : zoneName == QLatin1String(ZoneNames::COMMAND) ? QStringLiteral("command zone")
                                                                          : QStringLiteral("graveyard");
    // One named card: it must be in the zone the link works on (any zone for a reveal), and not already leaving it.
    auto add = [&](Server_Card *card) -> QString {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        // A card an earlier link of this resolve plans to put onto the battlefield is still in its old zone while
        // the chain is planned; the remembering says where it will be, so the zone it is in now does not matter.
        if (card && zone && holder && zoneName == QLatin1String(ZoneNames::TABLE) && ctx.remembered &&
            ctx.remembered->enteringBattlefield.contains(card)) {
            Server_Player *enterer = ctx.remembered->enteringBattlefield.value(card);
            if (!enterer) {
                return QStringLiteral("%1 is not on the %2; resolve it by hand").arg(nameOf(card), where);
            }
            if (ctx.isLeaving && ctx.isLeaving(card)) {
                return QStringLiteral("%1 would leave the %2 before this effect; resolve it by hand")
                    .arg(nameOf(card), where);
            }
            out.append({nullptr, card, enterer});
            return {};
        }
        // PHASING: a phased-out permanent is treated as though it doesn't exist (CR 702.26b), so no Defined$ form can
        // find it on the battlefield. The gate covers Defined$ Self and every other form at once.
        if (!card || !zone || !holder || (!anywhere && zone->getName() != zoneName) ||
            (!includePhasedOut && zone->getName() == QLatin1String(ZoneNames::TABLE) &&
             !serverrules::onBattlefield(card))) {
            return QStringLiteral("%1 is not in the %2; resolve it by hand")
                .arg(card ? nameOf(card) : spec.form, where);
        }
        if (ctx.isLeaving && ctx.isLeaving(card)) {
            return QStringLiteral("%1 would leave the %2 before this effect; resolve it by hand")
                .arg(nameOf(card), where);
        }
        out.append({nullptr, card, holder});
        return {};
    };
    using Kind = rules::DefinedSpec::Kind;
    // LKI-TRIGGERED: a filtered trigger subject (`TriggeredCardLKICopy.Spider`) keeps only the matching card. The
    // selector is judged on the live object; a card that moved is refused by its own reader below.
    // nullopt: the card is filtered out; a reason: the selector can't be decided.
    auto keep = [&](Server_Card *card) -> std::optional<QString> {
        if (!card || spec.selector.source.isEmpty() || !ctx.library) {
            return QString();
        }
        const rules::Match m = filterMatch(spec, ctx, card);
        if (m == rules::Match::Unknown) {
            return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), spec.form);
        }
        if (m == rules::Match::No) {
            return std::nullopt;
        }
        return QString();
    };
    // SPAWNER-REF: a `Spawner>` subject reads the record of the trigger that spawned this link; the offer keeps it
    // beside its own event. Without one (a link no trigger spawned) there is nothing to read.
    const TriggerEventRecord *ownEvent =
        ctx.spell && ctx.spell->isOfferedTrigger() ? &ctx.spell->getOfferedEvent() : nullptr;
    const TriggerEventRecord *event =
        spec.spawner ? (ctx.spell && ctx.spell->hasSpawnerEvent() ? &ctx.spell->getSpawnerEvent() : nullptr) : ownEvent;
    if (spec.spawner && !event) {
        return QStringLiteral("the trigger that spawned this effect is no longer known; resolve it by hand");
    }
    switch (spec.kind) {
        case Kind::Self: {
            // CR 400.7 / 608.2b: a source that has left the battlefield, or left and came back as a new object, is not
            // the permanent this ability came from. A link that acts on the battlefield names nothing then, but a
            // leaves-the-battlefield trigger may return the card from the graveyard or exile it went to (CR 400.7h).
            const bool sourceGone = ctx.spell && ctx.spell->isOfferedTrigger() &&
                                    effectsupport::offeredSourceState(ctx.spell) == effectsupport::ObjectState::Gone;
            if (sourceGone && !anywhere && zoneName != ZoneNames::GRAVE && zoneName != ZoneNames::EXILE) {
                return {};
            }
            if (!ctx.sourcePermanent && !spec.effectSource && delayedSourceChanged(ctx)) {
                return {};
            }
            Server_Card *self = ctx.sourcePermanent;
            if (!self && ctx.spell && ctx.spell->isOfferedTrigger()) {
                // The offer records the source; it is the same object, or the object it became on leaving the
                // battlefield (one zone change on). A source that moved further is a new object (CR 400.7).
                Server_Card *recorded = effectsupport::triggerSourceFor(ctx.spell);
                Server_CardZone *offeredZone = recorded ? recorded->getZone() : nullptr;
                // EffectSource also names a source that has left the battlefield, and a leaves trigger returning
                // itself from the graveyard or exile still names its own card (the offer records it).
                if (recorded && (spec.effectSource || (sourceGone && offeredZone &&
                                                       (offeredZone->getName() == ZoneNames::GRAVE ||
                                                        offeredZone->getName() == ZoneNames::EXILE)))) {
                    self = recorded;
                }
            }
            if (!self && anywhere && ctx.spell && !ctx.spell->isOfferedTrigger()) {
                self = ctx.spell; // the spell itself, on the stack
            }
            if (!self) {
                return QStringLiteral("this effect needs its own card (Defined$ Self); resolve it by hand");
            }
            // `Self.<selector>` keeps the source only when it matches (`Self.nonCreature`).
            if (!spec.selector.source.isEmpty() && ctx.library) {
                const rules::Match m = filterMatch(spec, ctx, self);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(self), spec.form);
                }
                if (m == rules::Match::No) {
                    return {};
                }
            }
            return add(self);
        }
        case Kind::OriginalHost: {
            // R6a: the card the ability was printed on. A granted ability token keeps its grantor; a printed one's
            // host is its own source (or the spell itself, for an ability activated off the battlefield).
            Server_Card *host = ctx.spell ? ctx.spell->getOriginalHost() : nullptr;
            if (!host) {
                host = ctx.sourcePermanent;
            }
            if (!host && ctx.spell && !ctx.spell->isOfferedTrigger()) {
                host = ctx.spell;
            }
            if (!host) {
                return QStringLiteral("this effect needs the card that granted it (Defined$ OriginalHost), and it is "
                                      "gone; resolve it by hand");
            }
            if (!spec.selector.source.isEmpty()) {
                const rules::Match m = filterMatch(spec, ctx, host);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(host), spec.form);
                }
                if (m == rules::Match::No) {
                    return {};
                }
            }
            return add(host);
        }
        case Kind::Targeted: {
            // ParentTarget is the targeted link just before this one (`ctx.parentTargets`). Targeted is every target
            // the chain chose (Forge getAllTargetChoices: "Destroy target artifact, target creature, target
            // enchantment, and target land"), so a later link still reads them when the nearest one took none;
            // `ctx.targets` is the fallback for contexts built without the chain.
            QList<EffectTarget> named =
                spec.parent ? ctx.parentTargets : (ctx.chainTargets.isEmpty() ? ctx.targets : ctx.chainTargets);
            if (named.isEmpty() && spec.parent && (ctx.parentTargetCard || ctx.parentTargetController)) {
                named.append({nullptr, ctx.parentTargetCard, ctx.parentTargetController});
            }
            if (named.isEmpty() && !spec.parent) {
                named = effectsupport::linkTargets(ctx);
            }
            if (named.isEmpty()) {
                return QStringLiteral(
                    "this effect needs the target of an earlier link, and there is none; resolve it by hand");
            }
            // A spell can name a player on one link and a card on another (Chandra, Pyromaster): card definitions
            // read the card targets, and only a set with no card at all is the player-only refusal.
            const bool anyCard = std::any_of(named.cbegin(), named.cend(),
                                             [](const EffectTarget &each) { return each.card != nullptr; });
            if (!anyCard) {
                return QStringLiteral("this spell targets a player, not a card");
            }
            for (const EffectTarget &each : named) {
                if (!each.card) {
                    continue;
                }
                // A filtered target list (`Targeted.Creature`): keep only the target cards matching it.
                const rules::Match m = filterMatch(spec, ctx, each.card);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(each.card), spec.form);
                }
                if (m == rules::Match::No) {
                    continue;
                }
                if (const QString reason = add(each.card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::TopOfLibrary: {
            // ZO1: the top card of the source controller's library as the line resolves; nothing when it is empty.
            Server_CardZone *deck = ctx.caster ? ctx.caster->getZones().value(ZoneNames::DECK) : nullptr;
            if (zoneName != QLatin1String(ZoneNames::DECK) || !deck) {
                return QStringLiteral("this effect needs the caster's library; resolve it by hand");
            }
            if (deck->getCards().isEmpty()) {
                return {};
            }
            return add(deck->getCards().first());
        }
        case Kind::BottomOfLibrary: {
            // ZO1: the bottom card of the caster's library as the line resolves; nothing when it is empty.
            Server_CardZone *deck = ctx.caster ? ctx.caster->getZones().value(ZoneNames::DECK) : nullptr;
            if (zoneName != QLatin1String(ZoneNames::DECK) || !deck) {
                return QStringLiteral("this effect needs the caster's library; resolve it by hand");
            }
            if (deck->getCards().isEmpty()) {
                return {};
            }
            return add(deck->getCards().last());
        }
        case Kind::AttachedTo:
        case Kind::Enchanted:
        case Kind::Equipped: {
            if (spec.kind == Kind::AttachedTo && !spec.parts.isEmpty()) {
                // `AttachedTo <defined>.<selector>`: the cards attached to the object <defined> names, kept when they
                // match the selector. The host need not stay: a link after a destroy reads what was attached when
                // the chain was planned.
                EffectPlanContext hostCtx = ctx;
                hostCtx.isLeaving = {};
                QList<EffectTarget> hosts;
                if (const QString reason =
                        resolveCardsIn(spec.parts.first(), hostCtx, zoneName, anywhere, hosts, includePhasedOut);
                    !reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : hosts) {
                    if (!each.card) {
                        continue;
                    }
                    for (Server_Card *attached : each.card->getAttachedCards()) {
                        const std::optional<QString> kept = keep(attached);
                        if (!kept) {
                            continue;
                        }
                        if (!kept->isEmpty()) {
                            return *kept;
                        }
                        if (const QString reason = add(attached); !reason.isEmpty()) {
                            return reason;
                        }
                    }
                }
                return {};
            }
            // The permanent the source is attached to. `AttachedTo <selector>` keeps it only when it matches.
            Server_Card *host = ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr;
            if (!host) {
                return QStringLiteral("%1 is not attached to anything; resolve it by hand")
                    .arg(ctx.sourcePermanent ? nameOf(ctx.sourcePermanent) : QStringLiteral("this card"));
            }
            if (!spec.selector.source.isEmpty() && ctx.library) {
                const rules::Match m = filterMatch(spec, ctx, host);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(host), spec.form);
                }
                if (m == rules::Match::No) {
                    return {};
                }
            }
            return add(host);
        }
        case Kind::AttachedBy: {
            // ATTACHED-BY-LKI: the permanent the named card is attached to. The card is found wherever it is (a
            // trigger card that left the battlefield sits in its new zone), and the host is read from the board
            // while the card is there, else from the record its leaving kept.
            if (spec.parts.size() != 1) {
                return QStringLiteral("this effect needs the card something is attached to; resolve it by hand");
            }
            QList<EffectTarget> attached;
            if (const QString reason =
                    resolveCardsIn(spec.parts.first(), ctx, zoneName, true, attached, includePhasedOut);
                !reason.isEmpty()) {
                return reason;
            }
            if (attached.isEmpty()) {
                return QStringLiteral("nothing is attached to the card this effect names; resolve it by hand");
            }
            for (const EffectTarget &each : attached) {
                Server_Card *card = each.card;
                if (!card) {
                    return QStringLiteral("this effect names a player, not a card; resolve it by hand");
                }
                Server_CardZone *cardZone = card->getZone();
                Server_Card *host = cardZone && cardZone->getName() == QLatin1String(ZoneNames::TABLE)
                                        ? card->getParentCard()
                                        : card->departedAttachedToAt(card->getZoneChanges() - 1);
                if (!host) {
                    return QStringLiteral("%1 is attached to nothing the server recorded; resolve it by hand")
                        .arg(nameOf(card));
                }
                if (const QString reason = add(host); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::Triggered: {
            // DR2a: a discard or sacrifice names the card where it went (the graveyard), the object it became; nothing
            // when it has moved again (CR 400.7), which newCardPtr() reports as null.
            // SPAWNER-REF: a Spawner> form reads the spawning trigger's record, not this link's event card.
            Server_Card *named = spec.spawner ? nullptr : ctx.triggeredCard;
            if (!named && event) {
                if (Server_Card *leaver = event->newCardPtr()) {
                    named = leaver;
                } else if (Server_Card *cast = event->spellPtr();
                           cast && cast->getZone() && cast->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
                    // LKI-TRIGGERED: a spell-cast trigger's card is the spell on the stack (an exile-from-stack
                    // ChangeZone reads it; effects that need a permanent refuse it themselves).
                    named = cast;
                }
            }
            if (!named) {
                return QStringLiteral("this effect needs the permanent that set the trigger off, and there is none; "
                                      "resolve it by hand");
            }
            const std::optional<QString> kept = keep(named);
            if (!kept) {
                return {};
            }
            if (!kept->isEmpty()) {
                return *kept;
            }
            return add(named);
        }
        case Kind::TriggeredNew:
        case Kind::TriggeredAttacker:
        case Kind::TriggeredBlocker: {
            // LKI-TRIGGERED: read from the offer token's record. Rule 400.7: a card that moved again since is a new
            // object, and a token that left the battlefield is gone, so both are refused.
            const TriggerEventRecord *record = event;
            if (spec.plural) {
                // The plural spelling names every such object of the event, which the record keeps in a list.
                const QList<Server_Card *> named = spec.kind == Kind::TriggeredAttacker
                                                       ? (record ? record->eventAttackerPtrs() : QList<Server_Card *>())
                                                   : spec.kind == Kind::TriggeredBlocker
                                                       ? (record ? record->eventBlockerPtrs() : QList<Server_Card *>())
                                                       : QList<Server_Card *>();
                if (named.isEmpty()) {
                    return QStringLiteral("the cards that set the trigger off have moved since (or do not exist); "
                                          "resolve it by hand");
                }
                for (Server_Card *card : named) {
                    const std::optional<QString> kept = keep(card);
                    if (!kept) {
                        continue;
                    }
                    if (!kept->isEmpty()) {
                        return *kept;
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            // This offer's own record: one trigger per blocker, never the last one declared.
            Server_Card *named = !record                               ? nullptr
                                 : spec.kind == Kind::TriggeredNew     ? record->newCardPtr()
                                 : spec.kind == Kind::TriggeredBlocker ? record->blockerPtr()
                                                                       : record->attackerPtr();
            if (!named) {
                return QStringLiteral("the card that set the trigger off has moved since (or no longer exists); "
                                      "resolve it by hand");
            }
            const std::optional<QString> kept = keep(named);
            if (!kept) {
                return {};
            }
            if (!kept->isEmpty()) {
                return *kept;
            }
            return add(named);
        }
        case Kind::TriggeredSource: {
            // The damage source from the offer token's record; one that moved since is a new object (rule 400.7).
            if (spec.plural) {
                const QList<Server_Card *> named = event ? event->eventSourcePtrs() : QList<Server_Card *>();
                if (named.isEmpty()) {
                    return QStringLiteral("the sources of the damage have moved since (or do not exist); "
                                          "resolve it by hand");
                }
                for (Server_Card *card : named) {
                    const std::optional<QString> kept = keep(card);
                    if (!kept) {
                        continue;
                    }
                    if (!kept->isEmpty()) {
                        return *kept;
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            Server_Card *named = event ? event->damageSourcePtr() : nullptr;
            if (!named) {
                return QStringLiteral("the source of the damage has moved since (or no longer exists); "
                                      "resolve it by hand");
            }
            const std::optional<QString> kept = keep(named);
            if (!kept) {
                return {};
            }
            if (!kept->isEmpty()) {
                return *kept;
            }
            return add(named);
        }
        case Kind::TriggeredTarget: {
            // TRIGGERED-TARGET-2: the damaged permanent, from the offer token's record. A permanent that moved since is
            // a new object (rule 400.7), and damage to a player names no card; both go to the player by hand.
            if (spec.plural) {
                const QList<Server_Card *> named = event ? event->eventTargetPtrs() : QList<Server_Card *>();
                if (named.isEmpty()) {
                    return QStringLiteral("the permanents the damage went to have moved since (or it went to "
                                          "players); resolve it by hand");
                }
                for (Server_Card *card : named) {
                    const std::optional<QString> kept = keep(card);
                    if (!kept) {
                        continue;
                    }
                    if (!kept->isEmpty()) {
                        return *kept;
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            Server_Card *named = event ? event->damagedCardPtr() : nullptr;
            if (!named) {
                return QStringLiteral(
                    "the permanent the damage went to has moved since (or the damage went to a player); "
                    "resolve it by hand");
            }
            const std::optional<QString> kept = keep(named);
            if (!kept) {
                return {};
            }
            if (!kept->isEmpty()) {
                return *kept;
            }
            return add(named);
        }
        case Kind::TriggeredSpellAbilityTargets: {
            // TRIGGERED-SA-TARGETS: the triggering spell's targets, read from the arrows it has while it is still on
            // the stack (the trigger resolves above it).
            Server_Card *spell = event ? event->spellPtr() : nullptr;
            Server_CardZone *stackZone = spell ? spell->getZone() : nullptr;
            auto *caster = stackZone ? qobject_cast<Server_Player *>(stackZone->getPlayer()) : nullptr;
            // CR 608.2b: the triggering spell has left the stack (or was a copy that ceased to exist): the part that
            // needs it does nothing instead of refusing the whole ability.
            if (event && (!spell || !stackZone || stackZone->getName() != QLatin1String(ZoneNames::STACK))) {
                return {};
            }
            if (!spell || !caster) {
                return QStringLiteral("the triggering spell is no longer on the stack; resolve it by hand");
            }
            bool anyArrow = false;
            for (const Server_Arrow *arrow : caster->getArrows()) {
                if (arrow->getStartCard() != spell) {
                    continue;
                }
                anyArrow = true;
                auto *card = qobject_cast<Server_Card *>(arrow->getTargetItem());
                if (!card) {
                    return QStringLiteral("the triggering spell targets a player, not a card; resolve it by hand");
                }
                const std::optional<QString> kept = keep(card);
                if (!kept) {
                    continue;
                }
                if (!kept->isEmpty()) {
                    return *kept;
                }
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            if (!anyArrow) {
                return QStringLiteral("the triggering spell's targets are not recorded; resolve it by hand");
            }
            return {};
        }
        case Kind::TriggeredCards: {
            // COPY-BATCH: a ChangesZoneAll trigger's own matching cards, each still the object it was when the event
            // fired (batchPtrs() drops the ones that moved since).
            const QList<Server_Card *> cards = event ? event->batchPtrs() : QList<Server_Card *>();
            if (cards.isEmpty()) {
                return QStringLiteral(
                    "this effect needs the cards of a batch trigger, and there are none; resolve it by hand");
            }
            for (Server_Card *card : cards) {
                // A filtered batch (`TriggeredCards.Artifact,Creature`): keep only the matching cards.
                const std::optional<QString> kept = keep(card);
                if (!kept) {
                    continue;
                }
                if (!kept->isEmpty()) {
                    return *kept;
                }
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::Combined:
            // The union of the parts, in order, each card once. A part that can't be read refuses the whole value.
            for (const rules::DefinedSpec &part : spec.parts) {
                QList<EffectTarget> found;
                if (const QString reason =
                        resolveCardsIn(part, ctx, zoneName, anywhere, found, includePhasedOut);
                    !reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : found) {
                    const bool seen = std::any_of(out.cbegin(), out.cend(),
                                                  [&](const EffectTarget &have) { return have.card == each.card; });
                    if (!seen) {
                        out.append(each);
                    }
                }
            }
            return {};
        case Kind::PlayerPart:
            return {}; // a player among the parts: no cards (the effect decides what a player gets)
        case Kind::Remembered: {
            if (ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty()) {
                return QStringLiteral(
                    "this effect acts on tokens made earlier in this resolve, which the server does not "
                    "do for this effect yet; resolve it by hand");
            }
            const std::optional<QList<Server_Card *>> remembered = rememberedCardsOf(ctx);
            if (!remembered) {
                return QStringLiteral(
                    "this effect reads cards remembered by another resolve, which the server does not "
                    "keep; resolve it by hand");
            }
            for (Server_Card *card : *remembered) {
                if (zoneName == QLatin1String(ZoneNames::TABLE) &&
                    !(ctx.remembered && ctx.remembered->enteringBattlefield.contains(card)) &&
                    leftSinceRemembered(ctx, card)) {
                    continue; // the delayed trigger's card is another object now: nothing happens to it
                }
                if (!spec.selector.source.isEmpty() && ctx.library) {
                    // A filtered remembering (`Remembered.Creature`): keep only what matches now.
                    const rules::Match m = filterMatch(spec, ctx, card);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(nameOf(card), spec.form);
                    }
                    if (m == rules::Match::No) {
                        continue;
                    }
                }
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::DiscardedCards: {
            // COST-PAID-LKI: the cards an activated ability's discard cost paid, recorded as objects on the ability
            // token. Only the same object is read (CR 400.7): a card that moved again since is not it.
            if (!ctx.spell) {
                return QStringLiteral("this effect reads a discarded card of another resolve; resolve it by hand");
            }
            const QList<RememberedObject> &objects = ctx.spell->getPaidDiscardedObjects();
            if (objects.isEmpty()) {
                return QStringLiteral("no card was discarded to pay for this; resolve it by hand");
            }
            for (const RememberedObject &object : objects) {
                Server_Card *card = serverrules::sameObject(ctx.game, object);
                if (!card) {
                    return QStringLiteral("the discarded card has moved since it was paid; resolve it by hand");
                }
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::Sacrificed: {
            // COST-PAID-LKI: the cards an activated ability's cost sacrificed, recorded as objects on the ability
            // token, or the cards an earlier RememberSacrificed$ link of this resolve remembered. Only the same
            // object is read (CR 400.7): a card that moved again since is not it.
            QList<RememberedObject> objects;
            if (ctx.spell) {
                objects = ctx.spell->getPaidSacrificedObjects();
            }
            if (!objects.isEmpty()) {
                for (const RememberedObject &object : objects) {
                    Server_Card *card = serverrules::sameObject(ctx.game, object);
                    if (!card) {
                        return QStringLiteral("the sacrificed card has moved since it was paid; resolve it by hand");
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            if (ctx.remembered && ctx.remembered->produced) {
                for (Server_Card *card : ctx.remembered->cards) {
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            return QStringLiteral("this effect reads a card sacrificed earlier, and this resolve has none; "
                                  "resolve it by hand");
        }
        case Kind::PaidTapped: {
            // PAID-TAPPED: the permanents a `tapXType` cost tapped, recorded as objects on the spell or ability token.
            // They stay on the battlefield, so only the same object is read (CR 400.7).
            if (!ctx.spell || ctx.spell->getPaidTappedObjects().isEmpty()) {
                return QStringLiteral("no permanent was tapped to pay for this; resolve it by hand");
            }
            for (const RememberedObject &object : ctx.spell->getPaidTappedObjects()) {
                Server_Card *card = serverrules::sameObject(ctx.game, object);
                if (!card) {
                    return QStringLiteral("the permanent tapped to pay has moved since; resolve it by hand");
                }
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::TriggeredSpellTapped: {
            // The permanents the triggering ability's `tapXType` cost tapped, read from the ability on the stack. The
            // cost is paid by the time the static run is offered; an unpaid one has recorded nothing.
            if (!ctx.triggeredSpell || ctx.triggeredSpell->getPaidTappedObjects().isEmpty()) {
                return QStringLiteral("no permanent was tapped to pay for the triggering ability; resolve it by hand");
            }
            for (const RememberedObject &object : ctx.triggeredSpell->getPaidTappedObjects()) {
                if (Server_Card *card = serverrules::sameObject(ctx.game, object)) {
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
            }
            return {};
        }
        case Kind::Convoked: {
            // The creatures tapped to convoke the spell, recorded as objects on the spell and kept by the permanent it
            // became. Only the same object is read (CR 400.7): a creature that left since is not touched.
            Server_Card *spellCard = ctx.spell && ctx.spell->getConvoked() >= 0 ? ctx.spell : ctx.sourcePermanent;
            if (!spellCard || spellCard->getConvoked() < 0) {
                return QStringLiteral("what convoked this is not known; resolve it by hand");
            }
            for (const RememberedObject &object : spellCard->getConvokedObjects()) {
                if (Server_Card *card = serverrules::sameObject(ctx.game, object)) {
                    // Only creatures convoke: one that has stopped being a creature since is left alone.
                    if (ctx.library) {
                        const rules::CardFacts facts =
                            serverrules::factsOf(*ctx.library, card, true, false, false, ctx.sourcePermanent);
                        if (!facts.typesKnown) {
                            return QStringLiteral("can't tell whether %1 is still a creature; resolve it by hand")
                                .arg(nameOf(card));
                        }
                        if (!facts.types.contains(QLatin1String("Creature"))) {
                            continue;
                        }
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
            }
            return {};
        }
        case Kind::ChosenCard:
        case Kind::Imprinted: {
            // CHOSEN-STATE: the cards chosen earlier in this resolve, else the ones kept on the source permanent.
            // IMPRINT-TOKENS: this resolve's imprinted set while it has one (the cards it imprinted or the tokens its
            // ImprintTokens$ link made), else the source permanent's full set, else what a departed source had left.
            const bool chosen = spec.kind == Kind::ChosenCard;
            QList<Server_Card *> cards;
            if (chosen) {
                if (ctx.remembered && ctx.remembered->chosenProduced) {
                    cards = ctx.remembered->chosen;
                } else if (ctx.sourcePermanent) {
                    cards = ctx.sourcePermanent->getChosenCards();
                } else {
                    return QStringLiteral("this effect reads the chosen card of a permanent that is not on the "
                                          "battlefield; resolve it by hand");
                }
            } else if (const auto imprinted = imprintedSet(ctx)) {
                cards = *imprinted;
            } else if (ctx.remembered && ctx.spell && !ctx.spell->isOfferedTrigger() && ctx.spell->getZone() &&
                       ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
                // t8-988: a spell on the stack is a new object (CR 400.7) and has imprinted nothing before this
                // resolve: the set is known and empty (Tainted Pact's first pass remembers no earlier card).
            } else {
                return QStringLiteral("this effect reads the imprinted card of a permanent that is not on the "
                                      "battlefield; resolve it by hand");
            }
            for (Server_Card *card : cards) {
                if (const QString reason = add(card); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        case Kind::ExiledWith: {
            // Forge's `Exiled`: the card a cost exiled, recorded as an object on the ability token. Only the same
            // object is read (CR 400.7). `ExiledWith` keeps reading the source's exile record below.
            if (spec.form == QLatin1String("Exiled") && ctx.spell && !ctx.spell->getPaidExiledObjects().isEmpty()) {
                for (const RememberedObject &object : ctx.spell->getPaidExiledObjects()) {
                    Server_Card *card = serverrules::sameObject(ctx.game, object);
                    if (!card) {
                        return QStringLiteral("the exiled card has moved since it was paid; resolve it by hand");
                    }
                    if (const QString reason = add(card); !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            }
            // EXILED-WITH: read from the source object recorded on the offer token (CR 400.7). Its identity is the
            // card (by its never-reused serial when recorded, so a retired/deleted token still matches without
            // dereferencing a dangling pointer) plus the zone-change count it had when the trigger/ability was offered;
            // never the event's card or a name match.
            const bool offered = ctx.spell && (ctx.spell->isOfferedTrigger() || ctx.spell->isOfferedAbility());
            const Server_Card *host = offered ? ctx.spell->getOfferedTriggerSource() : ctx.spell;
            const quintptr hostSerial =
                offered ? (ctx.spell->getOfferedSourceSerial() != 0 ? ctx.spell->getOfferedSourceSerial()
                                                                    : (host ? host->getSerial() : 0))
                        : (host ? host->getSerial() : 0);
            const int hostChanges =
                offered ? ctx.spell->getOfferedSourceZoneChanges() : (host ? host->getZoneChanges() : -1);
            const QList<EffectStatic> entries = ctx.game->getEffectStatics();
            // A delayed trigger names the object that made it, which may be a spell (including a destroyed token
            // copy on the stack); match its exiled-with records by sourceCardId without dereferencing entry.sourceCard.
            int delayedId = -1;
            int delayedChanges = -1;
            if (offered && ctx.spell->isOfferedTrigger() &&
                rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
                const int effectId = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
                for (const EffectStatic &entry : entries) {
                    if (entry.delayed && entry.id == effectId) {
                        delayedId = entry.sourceCardId;
                        delayedChanges = entry.sourceZoneChanges;
                        break;
                    }
                }
            }
            bool recorded = false;
            for (const EffectStatic &entry : entries) {
                const bool hostMatches = delayedId >= 0 ? entry.sourceCardId == delayedId
                                         : (hostSerial != 0 && entry.sourceSerial != 0)
                                             ? entry.sourceSerial == hostSerial
                                             : (host && entry.sourceCard == host);
                const bool sameObject = delayedId >= 0 ? (delayedChanges < 0 || entry.sourceZoneChanges < 0 ||
                                                          entry.sourceZoneChanges == delayedChanges)
                                                       : (hostChanges >= 0 && entry.sourceZoneChanges >= 0
                                                              ? entry.sourceZoneChanges == hostChanges
                                                              : (host && entry.sourceCardId == host->getId()));
                if (!hostMatches || !entry.exiledWith || !sameObject) {
                    continue;
                }
                recorded = true;
                if (entry.remembered.isEmpty()) {
                    continue; // a known-empty record: the host exiled only tokens that ceased to exist
                }
                if (!serverrules::rememberedObjectPresent(ctx.game, entry.remembered.first())) {
                    continue;
                }
                if (const QString reason = add(serverrules::rememberedCard(ctx.game, entry.remembered.first()));
                    !reason.isEmpty()) {
                    return reason;
                }
            }
            if (out.isEmpty()) {
                return recorded ? QString() : kNoExiledWithRecord;
            }
            return {};
        }
        case Kind::ValidCards:
        case Kind::ValidGraveyard:
        case Kind::ValidZone:
        case Kind::AllCards: {
            const Kind kind = spec.kind;
            // The zone the form names. A plain `Valid <sel>` always names battlefield permanents (Forge: Valid is
            // the battlefield), read only where the effect works on the battlefield. The `Valid<Zone>` forms name
            // their zone outright, and `ValidAll` names every zone of the game.
            const bool everyZone = kind == Kind::AllCards;
            const QString scanZone = kind == Kind::ValidGraveyard ? QString::fromLatin1(ZoneNames::GRAVE)
                                     : kind == Kind::ValidZone    ? zoneKeyOf(spec.zone)
                                                                  : QString::fromLatin1(ZoneNames::TABLE);
            // A caller that reads anywhere (a combined `Defined$` that moves the card from wherever it is) does not
            // know the zone: each form scans the zone it names itself (the battlefield for a plain `Valid`).
            const bool zoneOk = everyZone || anywhere || zoneName == scanZone;
            if (!spec.isSupported() || !ctx.library || (!everyZone && scanZone.isEmpty()) || !zoneOk) {
                return QStringLiteral("Defined$ %1 is not resolved by the server yet").arg(spec.form);
            }
            // The selector's memory references: the cards this resolve remembered, chose or imprinted. Tokens an
            // earlier link is about to make are not on the board yet, so a memory answer with any pending stays
            // unknown.
            std::optional<QList<Server_Card *>> remembered;
            if (spec.form.contains(QLatin1String("IsRemembered")) &&
                !(ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty())) {
                remembered = rememberedCardsOf(ctx);
            }
            // `Card.ExiledWithSource` in a zone scan: the cards the source exiled that are still in exile, the
            // record the ExiledWith subject reads (effecthandlers::exiledWithSourceCards).
            QSet<const Server_Card *> exiledWithSource;
            const bool readsExiledWithSource =
                kind == Kind::ValidZone && spec.form.contains(QLatin1String("ExiledWithSource"));
            if (readsExiledWithSource) {
                if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource);
                    !reason.isEmpty()) {
                    return reason;
                }
            }
            std::optional<QList<Server_Card *>> chosen;
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                chosen = ctx.remembered->chosen;
            } else if (ctx.sourcePermanent) {
                chosen = ctx.sourcePermanent->getChosenCards();
            }
            const std::optional<QList<Server_Card *>> imprinted = imprintedSet(ctx);
            // Judges one card of one zone; a reason stops the scan, nullopt keeps going.
            const auto scanCard = [&](Server_Player *player, Server_Card *card,
                                      bool battlefield) -> std::optional<QString> {
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, card, player == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card, ctx.sourcePermanent);
                // CHOOSE-TYPE-SPELLS: an earlier ChooseType/ChooseColor/NameCard link of this resolve chose a type,
                // colour or name; a selector over these cards reads it (`Bookkeeping | RememberAll$
                // Creature.ChosenType`), the same way counts over the board read it (effectsupport::buildBoardShared).
                effectsupport::applySpellChosenType(facts, ctx.remembered);
                // PLAYER-RELATIVE: `TargetedPlayerCtrl` / `OwnedBy TargetedPlayer` read this link's target player, as
                // the board builder fills them (a CopyPermanent of `Valid Creature.TargetedPlayerCtrl`).
                facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                facts.controlledByTarget = ctx.targetPlayer == player;
                facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
                effectsupport::applyEffectTargetFacts(facts, ctx, card);
                // `EquippedByTargeted` (Unforge's `Bookkeeping | RememberAll$ Creature.EquippedByTargeted`): the
                // effect's one targeted card is an Equipment attached to this card.
                const Server_Card *namedTarget = ctx.targetCard;
                if (!namedTarget && ctx.chainTargets.size() == 1) {
                    namedTarget = ctx.chainTargets.first().card;
                }
                if (namedTarget) {
                    facts.equippedByTargetedKnown = true;
                    facts.equippedByTargeted =
                        card->getAttachedCards().contains(const_cast<Server_Card *>(namedTarget));
                }
                if (battlefield) {
                    // COMBAT-SELECTOR-PROPS: `blockedBySource` and kin read the current combat and the
                    // remembered cards.
                    serverrules::fillCombatRelations(facts, card, ctx.sourcePermanent, nullptr, ctx.game->getCombat(),
                                                     ctx.caster, remembered ? &*remembered : nullptr);
                } else {
                    // A card outside the battlefield sits in its owner's zone.
                    facts.ownerKnown = true;
                    facts.ownerId = player->getPlayerId();
                    facts.youOwn = player == ctx.caster;
                    // OWNED-BY: the ids an `OwnedBy <spec>` word can name in this resolve; an id it does not
                    // have stays -1, which answers Unknown rather than No.
                    facts.ownedBy.chosen = ctx.chosenPlayer ? ctx.chosenPlayer->getPlayerId() : -1;
                    facts.ownedBy.parentTarget =
                        ctx.parentTargetController ? ctx.parentTargetController->getPlayerId() : -1;
                    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                        const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
                        facts.ownedBy.triggered = event.player;
                        facts.ownedBy.triggeredTarget = event.damagedPlayer;
                        facts.ownedBy.triggeredDefender = event.defendingPlayer;
                    }
                }
                if (remembered) {
                    facts.rememberedKnown = true;
                    facts.isRemembered = remembered->contains(card);
                }
                if (readsExiledWithSource) {
                    facts.exiledWithSourceKnown = true;
                    facts.exiledWithSource = exiledWithSource.contains(card);
                }
                if (chosen) {
                    facts.chosenCardKnown = true;
                    facts.isChosenCard = chosen->contains(card);
                }
                if (imprinted) {
                    facts.imprintedKnown = true;
                    facts.isImprinted = imprinted->contains(card);
                }
                const rules::Match m = spec.selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(card), spec.form);
                }
                if (m == rules::Match::Yes && !(ctx.isLeaving && ctx.isLeaving(card))) {
                    out.append({nullptr, card, player});
                }
                return std::nullopt;
            };
            bool zoneKnown = false;
            for (Server_Player *player : ctx.players) {
                if (!player) {
                    continue;
                }
                const auto zones = player->getZones();
                const QList<QString> keys = everyZone ? zones.keys() : QList<QString>{scanZone};
                for (const QString &key : keys) {
                    Server_CardZone *zone = zones.value(key);
                    if (!zone) {
                        continue;
                    }
                    zoneKnown = true;
                    const bool battlefield = zone->getName() == QLatin1String(ZoneNames::TABLE);
                    // PHASING: battlefield scans walk permanentsOf, which leaves out phased-out permanents, except
                    // phasing itself, which asks for them explicitly (resolveCards includePhasedOut).
                    const QList<Server_Card *> cards = battlefield && !includePhasedOut
                                                           ? serverrules::permanentsOf(player)
                                                           : zone->getCards();
                    for (Server_Card *card : cards) {
                        if (const auto reason = scanCard(player, card, battlefield)) {
                            return *reason;
                        }
                    }
                }
            }
            if (!zoneKnown) {
                return QStringLiteral("Defined$ %1 is not resolved by the server yet").arg(spec.form);
            }
            return {};
        }
        case Kind::Unsupported:
            break;
    }
    return QStringLiteral("Defined$ %1 is not resolved by the server yet").arg(spec.form);
}
} // namespace

QString resolveCards(const rules::DefinedSpec &spec,
                     const EffectPlanContext &ctx,
                     const QString &zoneName,
                     QList<EffectTarget> &out,
                     bool includePhasedOut)
{
    return resolveCardsIn(spec, ctx, zoneName, false, out, includePhasedOut);
}

std::optional<QList<int>> rememberedPlayerIds(const EffectPlanContext &ctx)
{
    return rememberedPlayerIdsOf(ctx);
}

QString resolvePartsBesideTargets(const rules::ScriptAbility &link,
                                  const EffectPlanContext &ctx,
                                  const QString &zoneName,
                                  QList<EffectTarget> &out)
{
    const rules::DefinedSpec spec = rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")).trimmed());
    if (spec.kind != rules::DefinedSpec::Combined) {
        return {};
    }
    for (const rules::DefinedSpec &part : spec.parts) {
        if (part.kind == rules::DefinedSpec::Targeted) {
            continue;
        }
        if (const QString reason = resolveCards(part, ctx, zoneName, out); !reason.isEmpty()) {
            return reason;
        }
    }
    return {};
}

QString resolveCardsAnywhere(const rules::DefinedSpec &spec, const EffectPlanContext &ctx, QList<EffectTarget> &out)
{
    return resolveCardsIn(spec, ctx, QString(), true, out);
}

std::optional<QList<Server_Card *>> imprintedSet(const EffectPlanContext &ctx, Server_Card *fallbackSource)
{
    if (ctx.remembered && (ctx.remembered->imprintedProduced || !ctx.remembered->imprinted.isEmpty())) {
        return ctx.remembered->imprinted;
    }
    if (Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : fallbackSource) {
        return source->getImprintedCards();
    }
    if (const auto departed = departedMemoryOf(ctx)) {
        return departed->imprinted;
    }
    return std::nullopt;
}

bool isImprinted(const EffectPlanContext &ctx, const Server_Card *card)
{
    const auto cards = imprintedSet(ctx);
    return cards && cards->contains(const_cast<Server_Card *>(card));
}

QString resolveImprintedHolders(bool owner, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    QList<Server_Card *> cards;
    if (const auto imprinted = imprintedSet(ctx)) {
        cards = *imprinted;
    }
    if (cards.isEmpty()) {
        if (const auto departed = departedMemoryOf(ctx); departed && !departed->imprinted.isEmpty()) {
            cards = departed->imprinted;
        }
    }
    if (cards.isEmpty()) {
        return QStringLiteral("Defined$ %1 needs the cards the source imprinted, and it has none; resolve it by hand");
    }
    for (Server_Card *card : cards) {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!holder) {
            continue;
        }
        Server_Player *named = owner ? effectsupport::cardOwner(ctx.game, card, holder) : holder;
        if (named && !out.contains(named)) {
            out.append(named);
        }
    }
    return {};
}

QString resolvePlayers(const rules::PlayerSpec &spec, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    using Kind = rules::PlayerSpec::Kind;
    auto one = [&](Server_Player *p) {
        if (p && !p->getConceded()) {
            out.append(p);
        }
    };
    auto byId = [&](int id) { one(effecthandlers::findLivePlayer(ctx.game, id)); };
    // ENCHANTED-PLAYER: the host permanent the source (an Aura or Equipment) is attached to, or null when it isn't
    // attached to a permanent (a Curse enchanting a player directly, or detached mid-chain).
    auto host = [&]() -> Server_Card * { return ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr; };
    auto controllerOf = [&](Server_Card *card) -> Server_Player * {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        return zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    };
    // t8-942: `Player.Opponent+controlsX_EQ0+controlsY_LE0`: the players every counted property names (the first is
    // this spec's own, the rest are in allOf).
    if (!spec.allOf.isEmpty()) {
        rules::PlayerSpec first = spec;
        first.allOf.clear();
        QList<Server_Player *> kept;
        if (const QString reason = resolvePlayers(first, ctx, kept); !reason.isEmpty()) {
            return reason;
        }
        for (const rules::PlayerSpec &more : spec.allOf) {
            rules::PlayerSpec each = more;
            each.base = spec.base;
            each.form = spec.form;
            QList<Server_Player *> named;
            if (const QString reason = resolvePlayers(each, ctx, named); !reason.isEmpty()) {
                return reason;
            }
            for (int i = int(kept.size()) - 1; i >= 0; --i) {
                if (!named.contains(kept[i])) {
                    kept.removeAt(i);
                }
            }
        }
        for (Server_Player *p : kept) {
            one(p);
        }
        return {};
    }
    // Triggered*: the offer token's record; resolve reads the token, so nothing here is stored.
    const Server_Card *offer = ctx.spell;
    switch (spec.kind) {
        case Kind::ChosenPlayer:
            one(ctx.chosenPlayer);
            return {};
        case Kind::Promised:
            if (ctx.spell && ctx.spell->getGiftPromisedTo() >= 0) {
                byId(ctx.spell->getGiftPromisedTo()); // GIFT: the opponent the caster promised the gift to
            }
            return {};
        case Kind::RememberedPlayer:
            byId(spec.rememberedId);
            return {};
        case Kind::RememberedPlayers:
            // W23-6: the players an earlier RememberDiscardingPlayers$ Discard of this resolve saw discard.
            if (ctx.remembered && ctx.remembered->playersProduced) {
                for (Server_Player *p : ctx.remembered->players) {
                    one(p);
                }
                return {};
            }
            // F3-5: no discard of this resolve remembered players: read the ones the permanent stored.
            if (const Server_Card *holder = memoryHolder(ctx)) {
                for (int id : holder->getRememberedPlayers()) {
                    byId(id);
                }
                return {};
            }
            // F3-6: a leaves-the-battlefield trigger reads what the permanent remembered as it left.
            if (const auto departed = departedMemoryOf(ctx); departed && departed->known) {
                for (int id : departed->players) {
                    byId(id);
                }
                return {};
            }
            return QStringLiteral("Defined$ Remembered needs the players an earlier discard remembered, and this "
                                  "resolve has none; resolve it by hand");
        case Kind::TargetedAndYou:
            one(ctx.targetPlayer);
            if (ctx.caster != ctx.targetPlayer) {
                one(ctx.caster);
            }
            return {};
        case Kind::NotTargetedPlayer:
            // `NonTargeted`: every player still in the game except the one this link targeted (Death by Dragons).
            for (Server_Player *p : ctx.players) {
                if (p != ctx.targetPlayer) {
                    one(p);
                }
            }
            return {};
        case Kind::NonTargetedController: {
            // `NonTargetedController`: every player except the controller of this link's target (Fractured
            // Identity's "each player other than its controller"). A targeted player is its own controller.
            Server_Player *except = ctx.targetPlayer ? ctx.targetPlayer : ctx.targetedController;
            if (!except) {
                return QStringLiteral("Defined$ %1 needs a target whose controller is known; resolve it by hand")
                    .arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                if (p != except) {
                    one(p);
                }
            }
            return {};
        }
        case Kind::ChosenAndYou:
            one(ctx.chosenPlayer);
            if (ctx.caster != ctx.chosenPlayer) {
                one(ctx.caster);
            }
            return {};
        case Kind::TargetedController:
            one(ctx.targetedController);
            return {};
        case Kind::TargetedOwner:
            one(ctx.targetedOwner);
            return {};
        case Kind::TargetedPlayer:
            // DR2c: a card target is not a player; reading it as "nobody" would let the effect silently do nothing.
            if (!ctx.targetPlayer && (ctx.targetCard || !ctx.targets.isEmpty())) {
                gaplog::noteResolveGap(
                    ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, spec.form,
                    QStringLiteral("Defined$ %1 names a player, but the earlier target is a card").arg(spec.form),
                    QStringLiteral("resolve"));
                return QStringLiteral(
                           "Defined$ %1 names a player, but the earlier target is a card; resolve it by hand")
                    .arg(spec.form);
            }
            one(ctx.targetPlayer);
            return {};
        case Kind::TargetedOrController:
            // TargetedOrController: the targeted player when the link targeted a player, else the controller
            // of the targeted card.
            one(ctx.targetPlayer ? ctx.targetPlayer : ctx.targetedController);
            return {};
        case Kind::ParentTargetedController: {
            // The controller of the parent link's single target: a card's controller, or the targeted player
            // itself. The support check keeps the form to a lone parent target.
            QSet<Server_Player *> named;
            for (const EffectTarget &each : ctx.parentTargets) {
                Server_Player *who = each.card ? each.controller : each.player;
                if (who && !who->getConceded()) {
                    named.insert(who);
                }
            }
            if (named.isEmpty() && ctx.parentTargetController && !ctx.parentTargetController->getConceded()) {
                named.insert(ctx.parentTargetController);
            }
            if (named.size() != 1) {
                return QStringLiteral("Defined$ %1 needs one target of the link before it, and there is none (or "
                                      "several); resolve it by hand")
                    .arg(spec.form);
            }
            out.append(*named.begin());
            return {};
        }
        // PLAYER-SUBJECTS S2: each name reads its own record field. A mode that doesn't fill it leaves -1, and the
        // support check (TriggerScope) keeps such a script manual, so an unfilled field names nobody here.
        case Kind::TriggeredPlayer:
            if (offer) {
                byId(offer->getOfferedEvent().player);
            }
            return {};
        case Kind::TriggeredActivator:
            if (offer) {
                byId(offer->getOfferedEvent().activator);
            }
            return {};
        case Kind::TriggeredCardController:
            if (offer) {
                const int controller = offer->getOfferedEvent().cardController;
                // A spell's controller is the player who cast it: the record may only carry the activator.
                byId(controller >= 0 ? controller : offer->getOfferedEvent().activator);
            }
            return {};
        case Kind::TriggeredCardOwner:
            if (offer) {
                byId(offer->getOfferedEvent().owner);
            }
            return {};
        case Kind::TriggeredDefendingPlayer:
            if (offer) {
                const TriggerEventRecord &event = offer->getOfferedEvent();
                // A batch attack offer names every attacked player in its list (one per attacker); a single-target
                // event keeps the one in defendingPlayer. Each player once.
                QList<int> ids;
                if (event.defendingPlayer >= 0) {
                    ids.append(event.defendingPlayer);
                }
                for (const int id : event.eventTargetPlayers) {
                    if (!ids.contains(id)) {
                        ids.append(id);
                    }
                }
                for (const int id : ids) {
                    byId(id);
                }
            }
            return {};
        case Kind::TriggeredAttackerController:
            if (offer) {
                byId(offer->getOfferedEvent().attackerController);
            }
            return {};
        case Kind::TriggeredBlockerController:
            // The controller recorded with this trigger when the block was declared, never the blocker's current one.
            if (offer) {
                byId(offer->getOfferedEvent().blockerController);
            }
            return {};
        case Kind::TriggeredCauseController:
            // The controller of the spell or ability that caused the event, recorded when it happened.
            if (offer) {
                byId(offer->getOfferedEvent().causeController);
            }
            return {};
        case Kind::TriggeredTargetController: {
            // The controller of the thing the trigger was aimed at: the damaged player, the controller of the damaged
            // permanent (or the host an Aura became attached to). The record keeps the object as it was; a card that
            // moved since is a new object (rule 400.7) and names nobody.
            if (!offer) {
                return {};
            }
            const TriggerEventRecord &event = offer->getOfferedEvent();
            if (event.damagedPlayer >= 0) {
                byId(event.damagedPlayer);
                return {};
            }
            if (Server_Card *target = event.damagedCardPtr()) {
                one(controllerOf(target));
            }
            return {};
        }
        case Kind::TriggeredCardOpponent:
        case Kind::NonTriggeredCardController: {
            // Every opponent of the triggering card's controller, or every player but that controller ("any other
            // player"). A spell's controller is its caster, which the record may carry as the activator only.
            if (!offer) {
                return {};
            }
            int controller = offer->getOfferedEvent().cardController;
            if (controller < 0) {
                controller = offer->getOfferedEvent().activator;
            }
            if (controller < 0) {
                return QStringLiteral("the controller of the card that set the trigger off is not known; resolve it "
                                      "by hand");
            }
            Server_Player *except = effecthandlers::findLivePlayer(ctx.game, controller);
            for (Server_Player *p : ctx.players) {
                if (p != except) {
                    one(p);
                }
            }
            return {};
        }
        case Kind::NonTriggeredCardOwner: {
            // Every player but the owner of the triggering card ("each other player").
            if (!offer) {
                return {};
            }
            const int ownerId = offer->getOfferedEvent().owner;
            if (ownerId < 0) {
                return QStringLiteral("the owner of the card that set the trigger off is not known; resolve it by "
                                      "hand");
            }
            Server_Player *except = effecthandlers::findLivePlayer(ctx.game, ownerId);
            for (Server_Player *p : ctx.players) {
                if (p != except) {
                    one(p);
                }
            }
            return {};
        }
        case Kind::TriggeredAttackerOwner: {
            // The owner of the attacking creature, as the attack trigger recorded it.
            Server_Card *attacker = offer ? offer->getOfferedEvent().attackerPtr() : nullptr;
            if (!attacker) {
                return QStringLiteral("the attacking creature has moved since (or no longer exists); resolve it by "
                                      "hand");
            }
            Server_Player *holder = controllerOf(attacker);
            Server_Player *owner = nullptr;
            if (holder) {
                effectsupport::findOwner(ctx.game, attacker, holder, owner);
            }
            one(owner);
            return {};
        }
        case Kind::Combined: {
            // Every player the parts name, in order, once.
            for (const rules::PlayerSpec &part : spec.parts) {
                QList<Server_Player *> named;
                if (const QString reason = resolvePlayers(part, ctx, named); !reason.isEmpty()) {
                    return reason;
                }
                for (Server_Player *p : named) {
                    if (!out.contains(p)) {
                        out.append(p);
                    }
                }
            }
            return {};
        }
        case Kind::TriggeredTarget:
            if (offer) {
                byId(offer->getOfferedEvent().damagedPlayer);
            }
            return {};
        case Kind::TriggeredTargets: {
            // The plural spelling: every player a merged damage trigger damaged, in order.
            const QList<int> named = offer ? offer->getOfferedEvent().eventTargetPlayers : QList<int>();
            if (named.isEmpty()) {
                return QStringLiteral("the trigger damaged no player the server recorded; resolve it by hand");
            }
            for (int id : named) {
                byId(id);
            }
            return {};
        }
        case Kind::TriggeredOpponentVotedSame:
        case Kind::TriggeredOpponentVotedDiff: {
            // A Vote trigger's lists, recorded when the offer was made for its controller; either may be empty.
            if (!offer) {
                break;
            }
            const TriggerEventRecord &event = offer->getOfferedEvent();
            for (const int id : spec.kind == Kind::TriggeredOpponentVotedSame ? event.votedSame : event.votedDiff) {
                byId(id);
            }
            return {};
        }
        case Kind::TriggeredSourceController:
            // The controller recorded when the damage was dealt (or the targeting spell cast), never the source's
            // current one: it may have died or changed hands since.
            if (offer) {
                byId(offer->getOfferedEvent().damageSourceController);
            }
            return {};
        case Kind::OppNonTriggeredTarget: {
            // The caster's opponents but the player the damage went to. No recorded damaged player (-1: a permanent was
            // damaged, or this isn't a damage trigger) is a refusal, never every opponent.
            if (!offer || offer->getOfferedEvent().damagedPlayer < 0) {
                break;
            }
            const int damaged = offer->getOfferedEvent().damagedPlayer;
            for (Server_Player *p : ctx.players) {
                if (p != ctx.caster && p->getPlayerId() != damaged) {
                    one(p);
                }
            }
            return {};
        }
        // ENCHANTED-PLAYER: EnchantedPlayer reads the Curse's own field directly (K:Enchant:Player never also sets
        // parentCard); EnchantedController/EnchantedOwner and EquippedController/EquippedOwner read the host
        // permanent's current controller/owner (K:Enchant:<permanent type> / Equipment, the common case).
        case Kind::EnchantedPlayer:
            if (ctx.sourcePermanent && !spec.negated) {
                byId(ctx.sourcePermanent->getEnchantedPlayerId());
                return {};
            }
            if (spec.negated) {
                // `Player.Opponent+!EnchantedBy` (Maddening Hex): every player of the base except the one the source
                // Aura is attached to. Without the source the exclusion is unanswerable, never every player.
                if (!ctx.sourcePermanent) {
                    return QStringLiteral("Defined$ %1 needs the source Aura; resolve it by hand").arg(spec.form);
                }
                const int enchantedId = ctx.sourcePermanent->getEnchantedPlayerId();
                for (Server_Player *p : ctx.players) {
                    if (!p || p->getConceded()) {
                        continue;
                    }
                    const bool you = p == ctx.caster;
                    if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                        continue;
                    }
                    if (p->getPlayerId() != enchantedId) {
                        out.append(p);
                    }
                }
                return {};
            }
            return {};
        case Kind::EnchantedController:
        case Kind::EquippedController:
            one(controllerOf(host()));
            return {};
        case Kind::OriginalHostController: {
            // R6a: the controller of the card the ability was printed on (a granted ability token keeps its
            // grantor), else of the ability's own source.
            Server_Card *original = ctx.spell ? ctx.spell->getOriginalHost() : nullptr;
            if (!original) {
                original = ctx.sourcePermanent;
            }
            Server_Player *controller = controllerOf(original);
            if (!controller) {
                return QStringLiteral("Defined$ %1 needs the card the ability came from, and it has no controller "
                                      "now; resolve it by hand")
                    .arg(spec.form);
            }
            one(controller);
            return {};
        }
        case Kind::EnchantedOwner:
        case Kind::EquippedOwner: {
            Server_Card *hostCard = host();
            Server_Player *controller = controllerOf(hostCard);
            Server_Player *owner = nullptr;
            if (hostCard && controller) {
                effectsupport::findOwner(ctx.game, hostCard, controller, owner);
            }
            one(owner);
            return {};
        }
        case Kind::RememberedOwner:
        case Kind::RememberedController: {
            // R3b2: the owner (or controller) of the cards an earlier link of this resolve remembered, else of what
            // the source permanent stored from an earlier resolve. The `NonRemembered*` forms are its complement:
            // the players (or the caster's opponents) that are not among them, as Forge's NonRememberedController.
            const std::optional<QList<Server_Card *>> remembered = rememberedCardsOf(ctx);
            if (!remembered || (remembered->isEmpty() && !spec.negated)) {
                return QStringLiteral("Defined$ %1 needs the cards an earlier link remembered, and this resolve has "
                                      "none; resolve it by hand")
                    .arg(spec.form);
            }
            QSet<Server_Player *> named;
            for (Server_Card *card : *remembered) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder) {
                    continue;
                }
                named.insert(spec.kind == Kind::RememberedOwner ? effectsupport::cardOwner(ctx.game, card, holder)
                                                                : holder);
            }
            if (!spec.negated) {
                if (named.size() > 1) {
                    return QStringLiteral("the remembered cards have more than one %1; resolve it by hand")
                        .arg(spec.kind == Kind::RememberedOwner ? QStringLiteral("owner")
                                                                : QStringLiteral("controller"));
                }
                for (Server_Player *p : named) {
                    one(p);
                }
                return {};
            }
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded() || named.contains(p) || (spec.opponentsOnly && p == ctx.caster)) {
                    continue;
                }
                out.append(p);
            }
            return {};
        }
        case Kind::ImprintedController:
        case Kind::ImprintedOwner: {
            // The controller (or owner) of the cards the source imprinted: what an earlier link of this resolve
            // imprinted, what the permanent kept, or what it had imprinted as it left.
            QList<Server_Player *> holders;
            if (const QString why = resolveImprintedHolders(spec.kind == Kind::ImprintedOwner, ctx, holders);
                !why.isEmpty()) {
                return why.arg(spec.form);
            }
            if (holders.size() != 1) {
                return QStringLiteral("the cards the source imprinted have more than one %1; resolve it by hand")
                    .arg(spec.kind == Kind::ImprintedOwner ? QStringLiteral("owner") : QStringLiteral("controller"));
            }
            one(holders.first());
            return {};
        }
        case Kind::ChosenCardController: {
            // The controller of the card an earlier ChooseCard link chose, else of the cards kept on the source.
            QList<Server_Card *> cards;
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                cards = ctx.remembered->chosen;
            } else if (ctx.sourcePermanent) {
                cards = ctx.sourcePermanent->getChosenCards();
            }
            QSet<Server_Player *> named;
            for (Server_Card *card : cards) {
                if (Server_Player *who = controllerOf(card)) {
                    named.insert(who);
                }
            }
            if (named.size() != 1) {
                return QStringLiteral("Defined$ %1 needs one card chosen earlier, and there is none (or several); "
                                      "resolve it by hand")
                    .arg(spec.form);
            }
            one(*named.begin());
            return {};
        }
        case Kind::IsRemembered: {
            // `Player.IsRemembered` / `Opponent.IsRemembered` / `Opponent.!IsRemembered`: the remembered players,
            // kept to the form's base (every player, you, your opponents) and dropped when negated.
            const std::optional<QList<int>> remembered = rememberedPlayerIdsOf(ctx);
            if (!remembered) {
                return QStringLiteral("Defined$ %1 needs the players an earlier effect remembered, and this resolve "
                                      "has none; resolve it by hand")
                    .arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded()) {
                    continue;
                }
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                if (remembered->contains(p->getPlayerId()) != spec.negated) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::You:
        case Kind::Each:
        case Kind::Opponents:
            for (Server_Player *p : ctx.players) {
                const bool you = p == ctx.caster;
                if (spec.kind == Kind::Each || (spec.kind == Kind::You) == you) {
                    out.append(p);
                }
            }
            return {};
        case Kind::OpponentOf: {
            // The opponents of the player the inner form names: everyone else still in the game.
            QList<Server_Player *> named;
            const QString reason = resolvePlayers(rules::PlayerSpec::parse(spec.innerForm), ctx, named);
            if (!reason.isEmpty()) {
                return reason;
            }
            if (named.isEmpty()) {
                return QStringLiteral("Defined$ %1 names no player to take opponents of; resolve it by hand")
                    .arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                if (!named.contains(p)) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::LostLifeThisTurn: {
            // Players who lost life this turn, from the turn history (kept only while the game automates).
            if (!ctx.game || !ctx.game->getAutomateCardEffects()) {
                return QStringLiteral("Defined$ %1 needs this turn's history; resolve it by hand").arg(spec.form);
            }
            const auto history = ctx.game->getTurnHistory();
            if (!history) {
                return QStringLiteral("Defined$ %1 needs this turn's history; resolve it by hand").arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                const int lost = history->lifeLost.value(p->getPlayerId());
                // A trailing comparison (`Opponent.LostLifeThisTurn GE3`) measures the life lost; without one
                // the property alone keeps the players who lost any.
                bool matches = lost > 0;
                switch (spec.countCompare) {
                    case rules::PlayerSpec::CountCompare::AtLeast:
                        matches = lost >= spec.countAmount;
                        break;
                    case rules::PlayerSpec::CountCompare::AtMost:
                        matches = lost <= spec.countAmount;
                        break;
                    case rules::PlayerSpec::CountCompare::Exactly:
                        matches = lost == spec.countAmount;
                        break;
                    case rules::PlayerSpec::CountCompare::None:
                        break;
                }
                if (matches) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::CardsInHandAtTurnStart: {
            // Players who had a card in hand as this turn began (negated: none), from the turn history.
            const auto history = ctx.game && ctx.game->getAutomateCardEffects() ? ctx.game->getTurnHistory() : nullptr;
            if (!history) {
                return QStringLiteral("Defined$ %1 needs this turn's history; resolve it by hand").arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                const bool had = history->handStarted.value(p->getPlayerId(), 0) > 0;
                if (had != spec.negated) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::TappedLandForManaThisTurn: {
            // Players who tapped a land for mana this turn, from the turn history (kept only while the game automates).
            if (!ctx.game || !ctx.game->getAutomateCardEffects() || !ctx.game->getTurnHistory()) {
                return QStringLiteral("Defined$ %1 needs this turn's history; resolve it by hand").arg(spec.form);
            }
            const auto history = ctx.game->getTurnHistory();
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded()) {
                    continue;
                }
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                if (history->tappedLandForMana.contains(p->getPlayerId())) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::AttackedBySourceThisTurn: {
            // The players the source attacked this turn, from the turn history (kept only while the game
            // automates). The attacker is recorded by identity and zone-change count, so a source that left and
            // came back is a new object and names nobody.
            if (!ctx.game || !ctx.game->getAutomateCardEffects() || !ctx.sourcePermanent) {
                return QStringLiteral("Defined$ %1 needs this turn's history and the source; resolve it by hand")
                    .arg(spec.form);
            }
            const auto history = ctx.game->getTurnHistory();
            if (!history) {
                return QStringLiteral("Defined$ %1 needs this turn's history; resolve it by hand").arg(spec.form);
            }
            const QSet<int> attacked = history->attackedPlayersBySource.value(
                {ctx.sourcePermanent->getSerial(), ctx.sourcePermanent->getZoneChanges()});
            for (const int id : attacked) {
                byId(id);
            }
            return {};
        }
        case Kind::SourceController: {
            // The source's controller: a permanent on the battlefield, else the caster of the spell or ability.
            Server_Player *sourceController = controllerOf(ctx.sourcePermanent);
            one(sourceController ? sourceController : ctx.caster);
            return {};
        }
        case Kind::CardOwner: {
            // The owner of the source card (the permanent that triggered, or the spell on the stack).
            Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            Server_Player *holder = controllerOf(source);
            one(holder ? effectsupport::cardOwner(ctx.game, source, holder) : ctx.caster);
            return {};
        }
        case Kind::ActivePlayer:
            if (ctx.game) {
                byId(ctx.game->getActivePlayer());
            }
            return {};
        case Kind::NextPlayerToYourRight:
        case Kind::NextOpponentToYourLeft: {
            // Left is the next seat in seat order (CR 101.4 / 103.1: turns pass to the left); right is the seat
            // before it. The caster is not an opponent of itself, so a table of one names nobody. Without a seat
            // order the neighbour cannot be read: refuse rather than guess by player id.
            if (!ctx.game || !ctx.caster) {
                return QStringLiteral("Defined$ %1 needs the seat order; resolve it by hand").arg(spec.form);
            }
            const int step =
                spec.kind == Kind::NextPlayerToYourRight ? Server_Game::SEAT_STEP_RIGHT : Server_Game::SEAT_STEP_LEFT;
            const QList<int> seats = ctx.game->seatsFrom(ctx.caster->getPlayerId(), step);
            if (seats.isEmpty()) {
                return QStringLiteral("Defined$ %1 can't read where %2 sits; resolve it by hand")
                    .arg(spec.form, ctx.caster->getPlayerName());
            }
            if (seats.first() != ctx.caster->getPlayerId()) {
                byId(seats.first());
            } else if (seats.size() > 1) {
                byId(seats.at(1));
            }
            return {};
        }
        case Kind::ChoosingPlayer:
            // The player making the choice. Only the caster's own choice is modelled: a Chooser$ naming another
            // player keeps the whole line manual (Charm.Chooser is not read), so nothing else reaches here.
            one(ctx.caster);
            return {};
        case Kind::NotedFor: {
            // `Player.NotedFor<name>`: the players a Bookkeeping note link recorded under that name. An unnoted
            // name is the empty set.
            if (!ctx.game) {
                return QStringLiteral("Defined$ %1 needs the game; resolve it by hand").arg(spec.form);
            }
            // An earlier link of this plan that noted or cleared the name hasn't run yet: its set wins.
            const QSet<int> noted = ctx.remembered && ctx.remembered->notedPlanned.contains(spec.notedName)
                                        ? ctx.remembered->notedPlanned.value(spec.notedName)
                                        : ctx.game->notedPlayers(spec.notedName);
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded()) {
                    continue;
                }
                const bool you = p == ctx.caster;
                // `Opponent.NotedFor<name>` keeps the form's base (every player, you, your opponents); `!NotedFor`
                // names the players not noted.
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                if (noted.contains(p->getPlayerId()) != spec.negated) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::IsCorrupted:
        case Kind::AtMaxSpeed:
        case Kind::NotAtMaxSpeed:
        case Kind::IsMonarch:
        case Kind::ControlsCreature:
        case Kind::ControlsPermanent:
        case Kind::HandCount: {
            if (!ctx.game) {
                return QStringLiteral("Defined$ %1 needs the board; resolve it by hand").arg(spec.form);
            }
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded()) {
                    continue;
                }
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                bool matches = true;
                if (spec.kind == Kind::IsCorrupted) {
                    matches = serverrules::controllerIsCorrupted(p); // three or more poison counters
                } else if (spec.kind == Kind::AtMaxSpeed || spec.kind == Kind::NotAtMaxSpeed) {
                    matches = p->hasMaxSpeed() == (spec.kind == Kind::AtMaxSpeed);
                } else if (spec.kind == Kind::IsMonarch) {
                    // `Player.isMonarch`: the one player holding the designation (M'Baku's defending player check).
                    matches = p->getPlayerId() == ctx.game->getDesignationHolder(Command_SetDesignation::MONARCH);
                } else {
                    if (!ctx.library) {
                        return QStringLiteral("Defined$ %1 needs the card scripts; resolve it by hand").arg(spec.form);
                    }
                    int matched = 0;
                    if (spec.kind == Kind::HandCount) {
                        // The hand's cards counted over the selector (`HasCardsInHand_Card_EQ0`).
                        const Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
                        for (Server_Card *card : hand ? hand->getCards() : QList<Server_Card *>()) {
                            const rules::CardFacts facts =
                                serverrules::factsOf(*ctx.library, card, you, false, false, nullptr, false);
                            const rules::Match match = spec.selector.matches(facts);
                            if (match == rules::Match::Yes) {
                                ++matched;
                            } else if (match == rules::Match::Unknown) {
                                return QStringLiteral("can't tell which cards %1 has in hand; resolve it by hand")
                                    .arg(p->getPlayerName());
                            }
                        }
                    } else {
                        for (Server_Card *card : serverrules::permanentsOf(p)) {
                            rules::CardFacts facts = serverrules::factsOf(
                                *ctx.library, card, true, card == ctx.sourcePermanent, false, ctx.sourcePermanent);
                            // COMBAT-SELECTOR-PROPS: `attacking <player spec>` and kin read the current combat.
                            serverrules::fillCombatRelations(facts, card, ctx.sourcePermanent, nullptr,
                                                             ctx.game->getCombat(), ctx.caster, nullptr);
                            if (spec.kind == Kind::ControlsCreature &&
                                !facts.types.contains(QLatin1String("Creature"))) {
                                continue;
                            }
                            const rules::Match match = spec.selector.matches(facts);
                            if (match == rules::Match::Yes) {
                                ++matched;
                            } else if (match == rules::Match::Unknown) {
                                return QStringLiteral("can't tell whether %1 controls a matching permanent; resolve "
                                                      "it by hand")
                                    .arg(p->getPlayerName());
                            }
                        }
                    }
                    // The count comparison a `_GE1` / `_EQ0` suffix asks for; no suffix means "at least one".
                    switch (spec.countCompare) {
                        case rules::PlayerSpec::CountCompare::AtLeast:
                            matches = matched >= spec.countAmount;
                            break;
                        case rules::PlayerSpec::CountCompare::AtMost:
                            matches = matched <= spec.countAmount;
                            break;
                        case rules::PlayerSpec::CountCompare::Exactly:
                            matches = matched == spec.countAmount;
                            break;
                        case rules::PlayerSpec::CountCompare::None:
                            matches = matched >= 1;
                            break;
                    }
                }
                if (matches) {
                    one(p);
                }
            }
            return {};
        }
        case Kind::LifeEquals:
            // `Player.lifeEQ<N>`: every player whose life total is exactly N.
            for (Server_Player *p : ctx.players) {
                if (p && !p->getConceded() && p->getLifeTotal() == spec.amount) {
                    out.append(p);
                }
            }
            return {};
        case Kind::MostOfType:
        case Kind::MostCardsInHand: {
            // The players with the most permanents of a type (or the most cards in hand). A tie names every tied
            // player; the `Only` spelling names nobody on a tie, like Forge's "if a player has more than each other".
            if (!ctx.game) {
                return QStringLiteral("Defined$ %1 needs the board; resolve it by hand").arg(spec.form);
            }
            QList<std::pair<Server_Player *, int>> counts;
            int extreme = -1;
            bool any = false;
            for (Server_Player *p : ctx.players) {
                if (!p || p->getConceded()) {
                    continue;
                }
                const bool you = p == ctx.caster;
                if ((spec.base == Kind::You && !you) || (spec.base == Kind::Opponents && you)) {
                    continue;
                }
                int count = 0;
                if (spec.kind == Kind::MostCardsInHand) {
                    const Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
                    count = hand ? int(hand->getCards().size()) : 0;
                } else {
                    if (!ctx.library) {
                        return QStringLiteral("Defined$ %1 needs the card scripts; resolve it by hand").arg(spec.form);
                    }
                    for (Server_Card *card : serverrules::permanentsOf(p)) {
                        const rules::CardFacts facts = serverrules::factsOf(
                            *ctx.library, card, true, card == ctx.sourcePermanent, false, ctx.sourcePermanent);
                        const rules::Match match = spec.selector.matches(facts);
                        if (match == rules::Match::Yes) {
                            ++count;
                        } else if (match == rules::Match::Unknown) {
                            return QStringLiteral("can't tell whether %1 controls a matching permanent; resolve it "
                                                  "by hand")
                                .arg(p->getPlayerName());
                        }
                    }
                }
                counts.append({p, count});
                // `Player.controlsCreature_EQX` names the fewest (every tied player), the other forms the most.
                if (!any || (spec.fewest ? count < extreme : count > extreme)) {
                    extreme = count;
                    any = true;
                }
            }
            QList<Server_Player *> named;
            for (const auto &[p, count] : counts) {
                if ((count == extreme) != spec.belowMost) {
                    named.append(p);
                }
            }
            if (named.size() > 1 && spec.uniqueOnly) {
                return QStringLiteral("more than one player is tied for the most; Defined$ %1 names nobody")
                    .arg(spec.form);
            }
            for (Server_Player *p : named) {
                one(p);
            }
            return {};
        }
        case Kind::HighestLife: {
            // D4: the players tied for the highest life total among the ones still in the game. The base keeps the
            // set to you (`You.lifeEQX`) or your opponents (`Player.Opponent+lifeEQX`), as it does elsewhere.
            auto inBase = [&](const Server_Player *p) {
                if (spec.base == Kind::You) {
                    return p == ctx.caster;
                }
                if (spec.base == Kind::Opponents) {
                    return p != ctx.caster;
                }
                return true;
            };
            int highest = 0;
            bool any = false;
            for (Server_Player *p : ctx.players) {
                if (p && !p->getConceded() && inBase(p) &&
                    (!any || (spec.lowestLife ? p->getLifeTotal() < highest : p->getLifeTotal() > highest))) {
                    highest = p->getLifeTotal();
                    any = true;
                }
            }
            for (Server_Player *p : ctx.players) {
                if (any && p && !p->getConceded() && inBase(p) && p->getLifeTotal() == highest) {
                    out.append(p);
                }
            }
            return {};
        }
        case Kind::Unsupported:
            // H10a: `ParentTarget` read as the chain's targeted player. The rules check lets it through only behind a
            // lone targeting parent link, where that player is the parent's own target.
            if (spec.form == QLatin1String("ParentTarget") && ctx.targetPlayer) {
                one(ctx.targetPlayer);
                return {};
            }
            if (spec.form == QLatin1String("ParentTarget") && (ctx.targetCard || !ctx.targets.isEmpty())) {
                gaplog::noteResolveGap(
                    ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, spec.form,
                    QStringLiteral("Defined$ ParentTarget names a player, but the earlier target is a card"),
                    QStringLiteral("resolve"));
                return QStringLiteral(
                    "Defined$ ParentTarget names a player, but the earlier target is a card; resolve it by hand");
            }
            // T5-TARGET-KEYS: the controller of the latest targeted link's target, named explicitly
            // (`TargetsWithDefinedController$ ParentTargetedController`). The planner sets it from that link's one
            // target, and the rules check accepts the form only when it took exactly one.
            if (spec.form == QLatin1String("ParentTargetedController") && ctx.parentTargetController) {
                one(ctx.parentTargetController);
                return {};
            }
            break;
    }
    return QStringLiteral("Defined$ %1 names players the server does not read; resolve it by hand").arg(spec.form);
}

QString resolvePlacer(const rules::ScriptAbility &link, const EffectPlanContext &ctx, Server_Player *&placer)
{
    placer = nullptr;
    const QString word = link.param(QStringLiteral("Placer")).trimmed();
    if (word.isEmpty() || word == QLatin1String("You") || word == QLatin1String("Controller")) {
        return {};
    }
    QList<Server_Player *> placers;
    if (const QString why = resolvePlayers(rules::PlayerSpec::parse(word), ctx, placers); !why.isEmpty()) {
        return why;
    }
    placers.removeAll(nullptr);
    if (placers.size() != 1) {
        return QStringLiteral("can't tell which player puts the counters (%1); resolve it by hand").arg(word);
    }
    placer = placers.first();
    return {};
}

} // namespace definedresolver
