// ChangeTargets (CHANGE-TARGETS): the resolve side. The support side is libcockatrice/rules/effects/change_targets.cpp.
//
// Changes the targets of spells on the stack, one arrow at a time: the spell named by the link's own target (an arrow
// from the resolving card to a card on any stack; TargetType$ says which kinds, YouCtrl whose) or by `Defined$`
// TriggeredSpellAbility (the spell a SpellCast trigger is about), TriggeredSourceSA (the source spell ability of the
// trigger's event), Targeted (what an earlier link of the chain targeted)
// or Remembered (what an earlier link of this resolve remembered, while it is still on the stack). The link's
// controller picks the new target of every arrow (a pick prompt per arrow; "you may" is the resolver's own yes / no
// first) from what the spell could legally target (the same query a client's target highlight uses,
// CardEffectResolver::validTargets, run for the spell's controller). Each arrow is deleted and drawn again to its new
// target, by the same player and in the same colour, and each records its own undo step, so undo restores every arrow.
//
// A face-down spell is changed from its public arrows alone: its face is never read (not its name, TargetType or
// restrictions). The arrow says what kind of thing it points at, and the new target is another public object of that
// kind (players for a player arrow, battlefield / stack cards for a card arrow). Generic: no card name is looked at.
//
// `DefinedMagnet$` names the new target itself (the source, an Aura's host, ...): the first arrow is changed to it
// when it is a legal target, with no prompt, and stays otherwise.
//
// Stays manual: the chooser / unless-cost variants (the support check refuses their parameters) and a spell whose
// legal targets the server cannot work out. The `TargetType$` shape (kinds, whose object, card words, one target,
// `+IsTargeting Self|You`) is judged per alternative before the arrows are changed.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_arrow.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QVariantMap>
#include <algorithm>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::stackKindOf;

namespace
{

const QString kFamily = QStringLiteral("ChangeTargets");

/// One arrow target: a player (cardId -1) or a card in @p zone of @p playerId.
struct TargetRef
{
    int playerId = -1;
    QString zone;
    int cardId = -1;

    bool operator==(const TargetRef &other) const
    {
        return playerId == other.playerId && zone == other.zone && cardId == other.cardId;
    }

    QVariantMap toMap() const
    {
        return {{"p", playerId}, {"z", zone}, {"c", cardId}};
    }
    static TargetRef fromMap(const QVariantMap &m)
    {
        return {m.value("p").toInt(), m.value("z").toString(), m.value("c").toInt()};
    }
};

TargetRef refOf(Server_ArrowTarget *target)
{
    TargetRef ref;
    if (auto *card = qobject_cast<Server_Card *>(target)) {
        ref.playerId = card->getZone()->getPlayer()->getPlayerId();
        ref.zone = card->getZone()->getName();
        ref.cardId = card->getId();
    } else if (auto *player = qobject_cast<Server_AbstractPlayer *>(target)) {
        ref.playerId = player->getPlayerId();
    }
    return ref;
}

/// The live target @p ref names, or null when it has left.
Server_ArrowTarget *targetOf(Server_Game *game, const TargetRef &ref)
{
    Server_Player *player = findLivePlayer(game, ref.playerId);
    if (!player) {
        return nullptr;
    }
    if (ref.cardId < 0) {
        return player;
    }
    Server_CardZone *zone = player->getZones().value(ref.zone);
    return zone ? zone->getCard(ref.cardId) : nullptr;
}

/// The player who holds the arrow @p arrowId now, or null. A link earlier in the same resolve may have handed it over
/// with its spell (ControlSpell), so the player seen at planning may no longer have it.
Server_Player *holderOfArrow(Server_Game *game, int arrowId)
{
    for (Server_AbstractPlayer *player : game->getPlayers()) {
        if (player->getArrows().contains(arrowId)) {
            return qobject_cast<Server_Player *>(player);
        }
    }
    return nullptr;
}

/// Draws an arrow from @p start on its controller's stack to @p target, owned by @p owner. It gets the id @p wantedId
/// when that is free, a new one otherwise. Returns its id.
int drawArrow(Server_Game *game,
              Server_Player *owner,
              Server_Card *start,
              Server_ArrowTarget *target,
              const color &arrowColor,
              GameEventStorage &ges,
              int wantedId = -1)
{
    const int id = wantedId >= 0 && !holderOfArrow(game, wantedId) ? wantedId : game->generateArrowId();
    auto *made = new Server_Arrow(id, start, target, arrowColor, game->getActivePhase(), game->getActivePhase());
    owner->addArrow(made);
    Event_CreateArrow event;
    ServerInfo_Arrow *info = event.mutable_arrow_info();
    info->set_id(made->getId());
    info->set_start_player_id(start->getZone()->getPlayer()->getPlayerId());
    info->set_start_zone(start->getZone()->getName().toStdString());
    info->set_start_card_id(start->getId());
    const TargetRef ref = refOf(target);
    info->set_target_player_id(ref.playerId);
    if (ref.cardId >= 0) {
        info->set_target_zone(ref.zone.toStdString());
        info->set_target_card_id(ref.cardId);
    }
    info->mutable_arrow_color()->CopyFrom(arrowColor);
    ges.enqueueGameEvent(event, owner->getPlayerId());
    return made->getId();
}

void eraseArrow(Server_Player *owner, int arrowId, GameEventStorage &ges)
{
    Event_DeleteArrow event;
    event.set_arrow_id(arrowId);
    ges.enqueueGameEvent(event, owner->getPlayerId());
    owner->deleteArrow(arrowId);
}

QString labelOf(Server_Game *game, const TargetRef &ref)
{
    Server_Player *player = findLivePlayer(game, ref.playerId);
    if (!player) {
        return {};
    }
    const QString who = QString::fromStdString(player->getUserInfo()->name());
    if (ref.cardId < 0) {
        return who;
    }
    Server_CardZone *zone = player->getZones().value(ref.zone);
    Server_Card *card = zone ? zone->getCard(ref.cardId) : nullptr;
    return card ? nameOf(card) : QString();
}

QString keyOf(const TargetRef &ref)
{
    return ref.cardId < 0 ? QStringLiteral("p%1").arg(ref.playerId)
                          : QStringLiteral("c%1:%2:%3").arg(ref.playerId).arg(ref.zone).arg(ref.cardId);
}

/// The public objects of the same kind as @p current: every live player for a player arrow, every card of the same
/// public zone (battlefield or stack) on every player's side for a card arrow. Used for a face-down spell, whose own
/// restrictions are hidden.
QList<TargetRef> publicPeers(Server_Game *game, const TargetRef &current)
{
    QList<TargetRef> out;
    if (current.cardId < 0) {
        for (Server_Player *player : serverrules::livePlayers(game)) {
            out.append({player->getPlayerId(), QString(), -1});
        }
        return out;
    }
    if (current.zone != QLatin1String(ZoneNames::TABLE) && current.zone != QLatin1String(ZoneNames::STACK)) {
        return out; // a hidden zone's contents are not public, so they can't be offered
    }
    // The current target's zone tells the kind; any player may hold the next one (a face-down spell's controller
    // restrictions can't be read).
    for (Server_Player *holder : serverrules::livePlayers(game)) {
        Server_CardZone *zone = holder ? holder->getZones().value(current.zone) : nullptr;
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (serverrules::exists(card)) {
                out.append({holder->getPlayerId(), current.zone, card->getId()});
            }
        }
    }
    return out;
}

/// Whether @p candidate passes one restriction (player words and/or a card selector; @p current is the arrow's old
/// target, the source of an `Other` property). No/Unknown drops it: a restriction must be certain, and a card selector
/// the server can't judge on this candidate keeps it out rather than guessing.
bool restrictionAllows(const QList<rules::ValidSelector::PlayerWord> &players,
                       const rules::ValidSelector &selector,
                       bool restrictsCards,
                       const EffectPlanContext &ctx,
                       const TargetRef &candidate,
                       const TargetRef &current)
{
    const bool isYou = candidate.playerId == ctx.caster->getPlayerId();
    if (candidate.cardId < 0) {
        return rules::ChangeTargetsSpec::playerAdmitted(players, isYou);
    }
    if (!restrictsCards) {
        return false;
    }
    Server_Card *card = qobject_cast<Server_Card *>(targetOf(ctx.game, candidate));
    if (!card || !ctx.library) {
        return false;
    }
    const bool isSource =
        candidate.playerId == current.playerId && candidate.zone == current.zone && candidate.cardId == current.cardId;
    const rules::Match match = selector.matches(serverrules::factsOf(*ctx.library, card, isYou, isSource));
    return match == rules::Match::Yes;
}

/// One arrow to change: the arrow from @p spell.
struct ArrowChange
{
    Server_Card *spell = nullptr;
    Server_Arrow *arrow = nullptr;
};

class ChangeTargetsEffect : public PlannedEffect
{
public:
    ChangeTargetsEffect(Server_Game *_game, Server_Card *_spell, int _arrowId, TargetRef _to)
        : game(_game), spell(_spell), arrowId(_arrowId), to(_to)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *owner = holderOfArrow(game, arrowId);
        Server_ArrowTarget *newTarget = targetOf(game, to);
        const Server_Arrow *old = owner ? owner->getArrows().value(arrowId) : nullptr;
        if (!old || !newTarget || !spell->getZone()) {
            return;
        }
        const TargetRef from = refOf(old->getTargetItem());
        const color arrowColor = old->getColor();
        eraseArrow(owner, arrowId, ges);
        const int madeId = drawArrow(game, owner, spell, newTarget, arrowColor, ges);

        ResolveUndoStep step =
            effecthandlers::handlerStep(kFamily, spell->getZone()->getPlayer()->getPlayerId(), spell->getId());
        step.data.insert("owner", owner->getPlayerId());
        step.data.insert("oldArrow", arrowId);
        step.data.insert("made", madeId);
        step.data.insert("from", from.toMap());
        step.data.insert("to", to.toMap());
        step.data.insert("color", QByteArray::fromStdString(arrowColor.SerializeAsString()));
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    Server_Card *spell;
    int arrowId;
    TargetRef to;
};

class ChangeTargetsHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeTargets")};
    }

    QStringList targetZones() const override
    {
        return {ZoneNames::STACK};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        rules::ChangeTargetsSpec spec;
        if (!rules::ChangeTargetsSpec::parse(link, spec) || !spec.isSupported()) {
            return QStringLiteral("this change of targets is made by hand");
        }
        // The stack objects the link names.
        QList<Server_Card *> spells;
        auto addSpell = [&spells](Server_Card *card) {
            if (card && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
                !spells.contains(card)) {
                spells.append(card);
            }
        };
        if (!spec.validTgts.isEmpty()) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("draw an arrow from this to the spell on the stack, then resolve");
            }
            addSpell(ctx.targetCard);
        } else if (spec.defined == QLatin1String("TriggeredSpellAbility") ||
                   spec.defined == QLatin1String("TriggeredSourceSA")) {
            // The spell a SpellCast trigger is about, or the source spell ability of the event (a targeting spell
            // or ability, an activated ability).
            Server_Card *named =
                spec.defined == QLatin1String("TriggeredSourceSA") ? ctx.triggeredSourceSa : ctx.triggeredSpell;
            if (named && named->getZone() && named->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
                addSpell(named);
            } // CR 608.2b: a spell that has left the stack has nothing to change

        } else if (spec.defined == QLatin1String("Targeted")) {
            // What an earlier link of this chain targeted (this link has no target of its own: the support check
            // refuses Defined$ together with ValidTgts$).
            for (const EffectTarget &each : ctx.targeted ? ctx.targets : ctx.parentTargets) {
                addSpell(each.card);
            }
        } else if (spec.defined == QLatin1String("ValidStack SpellAbility")) {
            // Every other spell and ability on the stack (the resolving object itself is not "other"); each asks for
            // its own new targets below.
            for (Server_Player *player : ctx.players) {
                Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
                if (!stack) {
                    continue;
                }
                for (Server_Card *each : stack->getCards()) {
                    if (each != ctx.spell) {
                        addSpell(each);
                    }
                }
            }
        } else if (spec.defined == QLatin1String("Remembered")) {
            if (!ctx.remembered) {
                return QStringLiteral("no memory to change a target from; change it by hand");
            }
            if (!ctx.remembered->produced) {
                return QStringLiteral("this effect reads cards remembered by another resolve, which the server does "
                                      "not keep; change the target by hand");
            }
            if (!ctx.remembered->pendingTokenGroups.isEmpty()) {
                return QStringLiteral("this effect acts on tokens made earlier in this resolve, which the server does "
                                      "not do for this effect yet; change the target by hand");
            }
            for (Server_Card *each : ctx.remembered->cards) {
                addSpell(each);
            }
        } else {
            return QStringLiteral("this change of targets is made by hand");
        }
        if (spells.isEmpty()) {
            return {}; // nothing named (it has left the stack): nothing to change
        }

        // DefinedMagnet$: the arrow's new target is this permanent itself, no choice asked. It is changed only when
        // it is one of the spell's legal targets ("change the target to CARDNAME if able").
        QList<TargetRef> magnet;
        if (!spec.definedMagnet.isEmpty()) {
            QList<EffectTarget> named;
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.definedMagnet), ctx,
                                                                     ZoneNames::TABLE, named);
                !reason.isEmpty()) {
                return reason;
            }
            QList<EffectTarget> live;
            effectsupport::liveSubjects(ctx, named, effectsupport::LeavingPolicy::Skip, QString(), live);
            for (const EffectTarget &each : live) {
                if (each.card && each.controller) {
                    magnet.append({each.controller->getPlayerId(), ZoneNames::TABLE, each.card->getId()});
                }
            }
            if (magnet.isEmpty()) {
                return {}; // the magnet has left the battlefield: there is nothing to change to
            }
        }

        for (Server_Card *spell : spells) {
            if (spell == ctx.spell) {
                return QStringLiteral("%1 can't change its own target").arg(nameOf(spell));
            }
            // The player holding the spell's stack and arrows now; an earlier ControlSpell link of this resolve moves
            // both only when it runs, so the arrows are read from the holder.
            auto *holder = spell->getZone() ? qobject_cast<Server_Player *>(spell->getZone()->getPlayer()) : nullptr;
            if (!holder) {
                return QStringLiteral("the spell has no controller; change its target by hand");
            }
            // Whose targets "you" means once the earlier links ran (CR 115.1, 601.2c): a stolen spell's new
            // controller chooses.
            Server_Player *controller = holder;
            if (ctx.plannedSpellController && ctx.plannedSpellController->contains(spell)) {
                controller = ctx.plannedSpellController->value(spell);
            }
            if (!spec.validTgts.isEmpty() && !spec.allowsKind(stackKindOf(spell), holder == ctx.caster)) {
                return QStringLiteral("%1 is not a legal target (%2)")
                    .arg(nameOf(spell), spec.targetType.isEmpty() ? QStringLiteral("Spell") : spec.targetType);
            }
            // The spell's arrows from the controller only (other players' arrows are just pointers).
            QList<ArrowChange> arrows;
            for (Server_Arrow *candidate : holder->getArrows()) {
                if (candidate->getStartCard() == spell) {
                    arrows.append({spell, candidate});
                }
            }
            std::sort(arrows.begin(), arrows.end(),
                      [](const ArrowChange &a, const ArrowChange &b) { return a.arrow->getId() < b.arrow->getId(); });
            if (arrows.isEmpty()) {
                if (spec.singleTarget || spec.hasTargeting()) {
                    return QStringLiteral("%1 has no target to change").arg(nameOf(spell));
                }
                continue; // nothing to choose new targets for
            }
            if (spec.singleTarget && arrows.size() > 1) {
                return QStringLiteral("%1 has several targets; choose new ones by hand").arg(nameOf(spell));
            }
            // ConditionTargetsSingleTarget$ / ConditionTargetValidTargeting$: Forge's conditions on the effect.
            // When one fails the link does nothing, but it still resolves (unlike a TargetType$ mismatch above).
            if (spec.conditionSingleTarget.has_value() && (arrows.size() == 1) != *spec.conditionSingleTarget) {
                continue;
            }
            if (spec.hasConditionTargeting()) {
                if (!ctx.library) {
                    return QStringLiteral("no card scripts; change the target by hand");
                }
                bool matches = false;
                bool unknown = false;
                for (const ArrowChange &each : arrows) {
                    const TargetRef ref = refOf(each.arrow->getTargetItem());
                    if (ref.cardId < 0) {
                        matches = matches ||
                                  rules::ChangeTargetsSpec::playerAdmitted(spec.conditionTargetingPlayers,
                                                                           ref.playerId == ctx.caster->getPlayerId());
                    } else if (Server_Card *targetCard = qobject_cast<Server_Card *>(targetOf(ctx.game, ref))) {
                        const bool youControl = ref.playerId == ctx.caster->getPlayerId();
                        const bool isSource = ctx.sourcePermanent && targetCard == ctx.sourcePermanent;
                        const rules::Match m = spec.conditionTargeting.matches(
                            serverrules::factsOf(*ctx.library, targetCard, youControl, isSource));
                        unknown = unknown || m == rules::Match::Unknown;
                        matches = matches || m == rules::Match::Yes;
                    }
                }
                if (!matches) {
                    if (unknown) {
                        return QStringLiteral("whether %1 matches %2 is not known; change the target by hand")
                            .arg(nameOf(spell), spec.conditionTargetingText);
                    }
                    continue;
                }
            }
            // The TargetType$ shape, judged per alternative: kind, whose stack object it is, card words on a spell,
            // one target, and what it targets (+IsTargeting Self|You).
            if (!spec.validTgts.isEmpty()) {
                rules::StackTargetFacts facts;
                facts.kind = stackKindOf(spell);
                facts.youControl = holder == ctx.caster;
                if (facts.kind == QLatin1String("Spell") && ctx.library) {
                    facts.card = serverrules::factsOf(*ctx.library, spell, facts.youControl);
                }
                facts.targetCount = arrows.size();
                for (const ArrowChange &each : arrows) {
                    const TargetRef ref = refOf(each.arrow->getTargetItem());
                    if (ref.cardId < 0 && ref.playerId == ctx.caster->getPlayerId()) {
                        facts.targetsYou = true;
                    }
                    if (ctx.sourcePermanent && ref.cardId >= 0 && ref.cardId == ctx.sourcePermanent->getId() &&
                        ref.playerId == ctx.sourcePermanent->getZone()->getPlayer()->getPlayerId() &&
                        ref.zone == ctx.sourcePermanent->getZone()->getName()) {
                        facts.targetsSelf = true;
                    }
                }
                if (!rules::targetTypeMatches(spec.targetTypeSpec, facts)) {
                    return QStringLiteral("%1 is not a legal target (%2)")
                        .arg(nameOf(spell), spec.targetType.isEmpty() ? QStringLiteral("Spell") : spec.targetType);
                }
            }

            // What a new target may be. A face-down spell's own restrictions are hidden, so only its public arrows
            // are read and the pick stays among public objects (see publicPeers).
            const bool faceDown = spell->getFaceDown();
            QList<TargetRef> legal;
            if (!faceDown) {
                if (!ctx.library) {
                    return QStringLiteral("no card scripts; change the target by hand");
                }
                Response_ValidTargets asked;
                CardEffectResolver(ctx.game, controller, *ctx.library).validTargets(spell, asked);
                if (asked.status() != Response_ValidTargets::OK) {
                    return QStringLiteral("the spell's legal targets are not known (%1); change its target by hand")
                        .arg(QString::fromStdString(asked.reason()));
                }
                for (const int id : asked.legal_player_ids()) {
                    legal.append({id, QString(), -1});
                }
                for (const auto &card : asked.legal_cards()) {
                    // A battlefield card's ref carries no zone name: it is the table.
                    const QString zone =
                        card.zone().empty() ? QString(ZoneNames::TABLE) : QString::fromStdString(card.zone());
                    legal.append({card.player_id(), zone, card.card_id()});
                }
            }

            QSet<QString> taken; // the targets already spoken for: the arrows' current ones, then the new picks
            for (const ArrowChange &each : arrows) {
                taken.insert(keyOf(refOf(each.arrow->getTargetItem())));
            }
            // ChangeSingleTarget$ True changes one target only: the first arrow, in the order they were drawn.
            const QList<ArrowChange> toChange =
                spec.changeSingleTarget && arrows.size() > 1 ? QList<ArrowChange>{arrows.first()} : arrows;
            for (const ArrowChange &each : toChange) {
                const TargetRef current = refOf(each.arrow->getTargetItem());
                if (spec.hasTargeting()) {
                    // TargetValidTargeting$: the spell's target must be one the filter names.
                    bool matches = false;
                    if (current.cardId < 0) {
                        matches = rules::ChangeTargetsSpec::playerAdmitted(
                            spec.targetingPlayers, current.playerId == ctx.caster->getPlayerId());
                    } else if (auto *targetCard = qobject_cast<Server_Card *>(targetOf(ctx.game, current))) {
                        const bool youControl = current.playerId == ctx.caster->getPlayerId();
                        const rules::Match m =
                            spec.targeting.matches(serverrules::factsOf(*ctx.library, targetCard, youControl));
                        if (m == rules::Match::Unknown) {
                            return QStringLiteral(
                                       "whether %1 is a valid target is not known; change the target by hand")
                                .arg(nameOf(spell));
                        }
                        matches = m == rules::Match::Yes;
                    }
                    if (!matches) {
                        return QStringLiteral("%1 doesn't target %2").arg(nameOf(spell), spec.targetingText);
                    }
                }
                QList<TargetRef> candidates;
                for (const TargetRef &candidate : faceDown ? publicPeers(ctx.game, current) : legal) {
                    if (taken.contains(keyOf(candidate)) || candidate.playerId < 0 ||
                        labelOf(ctx.game, candidate).isEmpty()) {
                        continue;
                    }
                    if (candidate.cardId >= 0 && candidate.cardId == spell->getId() &&
                        candidate.playerId == holder->getPlayerId()) {
                        continue;
                    }
                    if (spec.hasRestriction() && !restrictionAllows(spec.restrictPlayers, spec.restrict,
                                                                    spec.restrictsCards, ctx, candidate, current)) {
                        continue;
                    }
                    // RandomTargetRestriction$ narrows a random pick (the support check wants RandomTarget$ with it).
                    if (spec.randomTarget && spec.hasRandomRestriction() &&
                        !restrictionAllows(spec.randomRestrictPlayers, spec.randomRestrict, spec.randomRestrictsCards,
                                           ctx, candidate, current)) {
                        continue;
                    }
                    candidates.append(candidate);
                }
                if (candidates.isEmpty()) {
                    continue; // no other legal target for this arrow: it stays
                }
                TargetRef pick;
                bool picked = false;
                if (!magnet.isEmpty()) {
                    // DefinedMagnet$: the named permanent, when it is a legal target; otherwise the arrow stays.
                    for (const TargetRef &named : magnet) {
                        if (candidates.contains(named)) {
                            pick = named;
                            picked = true;
                            break;
                        }
                    }
                } else if (spec.randomTarget) {
                    // RandomTarget$ True: the server picks, on its RNG (a test fixes it to the lowest index).
                    pick = candidates.at(static_cast<int>(rng->rand(0, static_cast<int>(candidates.size()) - 1)));
                    picked = true;
                } else {
                    bool anyCard = false;
                    bool anyPlayer = false;
                    for (const TargetRef &c : candidates) {
                        (c.cardId < 0 ? anyPlayer : anyCard) = true;
                    }
                    PromptSpec prompt;
                    prompt.kind = anyCard && anyPlayer ? PromptSpec::PickMode
                                  : anyCard            ? PromptSpec::PickCards
                                                       : PromptSpec::PickPlayer;
                    prompt.min = 0; // CR 115.7: any or all of the targets may stay unchanged
                    prompt.max = 1;
                    prompt.text = QStringLiteral("Choose a new target for %1 (%2), or none to leave it unchanged")
                                      .arg(nameOf(spell), labelOf(ctx.game, current));
                    for (const TargetRef &c : candidates) {
                        PromptOption o;
                        o.key = keyOf(c);
                        o.label = labelOf(ctx.game, c);
                        o.playerId = c.playerId;
                        if (c.cardId >= 0) {
                            o.zoneName = c.zone;
                            o.cardId = c.cardId;
                        }
                        prompt.options.append(o);
                    }
                    QStringList keys;
                    if (!ctx.ask || !ctx.ask(prompt, keys)) {
                        return {};
                    }
                    if (keys.isEmpty()) {
                        continue;
                    }
                    for (const TargetRef &c : candidates) {
                        if (keyOf(c) == keys.first()) {
                            pick = c;
                            picked = true;
                            break;
                        }
                    }
                }
                if (!picked) {
                    continue;
                }
                out.effects.append(std::make_shared<ChangeTargetsEffect>(ctx.game, spell, each.arrow->getId(), pick));
                taken.remove(keyOf(current));
                taken.insert(keyOf(pick));
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *controller = findLivePlayer(game, step.playerId);
        Server_CardZone *stack = controller ? controller->getZones().value(ZoneNames::STACK) : nullptr;
        Server_Card *spell = stack ? stack->getCard(step.cardId) : nullptr;
        if (!spell) {
            return QStringLiteral("the spell whose target changed has left the stack");
        }
        Server_Player *owner = findLivePlayer(game, step.data.value("owner").toInt());
        Server_Arrow *made = owner ? owner->getArrows().value(step.data.value("made").toInt(), nullptr) : nullptr;
        if (!made || made->getStartCard() != spell ||
            !(refOf(made->getTargetItem()) == TargetRef::fromMap(step.data.value("to").toMap()))) {
            return QStringLiteral("the new target of %1 has been changed since").arg(nameOf(spell));
        }
        if (!targetOf(game, TargetRef::fromMap(step.data.value("from").toMap()))) {
            return QStringLiteral("the old target of %1 is gone").arg(nameOf(spell));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *controller = findLivePlayer(game, step.playerId);
        Server_Card *spell = controller->getZones().value(ZoneNames::STACK)->getCard(step.cardId);
        Server_Player *owner = findLivePlayer(game, step.data.value("owner").toInt());
        color arrowColor;
        arrowColor.ParseFromString(step.data.value("color").toByteArray().toStdString());
        eraseArrow(owner, step.data.value("made").toInt(), ges);
        // Under its old id: the undo of an earlier step (a ControlSpell that handed it over) looks for it by id.
        drawArrow(game, owner, spell, targetOf(game, TargetRef::fromMap(step.data.value("from").toMap())), arrowColor,
                  ges, step.data.value("oldArrow", -1).toInt());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeChangeTargetsHandler()
{
    return std::make_shared<ChangeTargetsHandler>();
}
