// ChangeTargets (CHANGE-TARGETS): the resolve side. The support side is libcockatrice/rules/effects/change_targets.cpp.
//
// Changes the one target of a spell on a stack: the one targeted (an arrow from the resolving card to a card on any stack;
// TargetType$ says which kinds, YouCtrl whose) or the one a SpellCast trigger is about (Defined$ TriggeredSpellAbility).
// The link's controller picks the new target (a pick prompt; "you may" is the resolver's own yes / no first) from what the spell
// could legally target (the same query a client's target highlight uses, CardEffectResolver::validTargets, run for the
// spell's controller). The spell's arrow is deleted and drawn again to the new target, by the same player and in the same
// colour. Undo draws the old arrow back. Generic: no card name is looked at.
//
// Stays manual: a spell with several targets (or none, for the mandatory kinds), an activated or triggered ability on the
// stack (its own targeted link isn't what the spell query lists), a face-down spell, and the random / magnet / chooser /
// unless-cost variants (the support check refuses their parameters).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_arrow.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/zone_names.h>

#include <QVariantMap>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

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

/// Draws an arrow from @p start on its controller's stack to @p target, owned by @p owner. Returns its id.
int drawArrow(Server_Game *game, Server_Player *owner, Server_Card *start, Server_ArrowTarget *target, const color &arrowColor,
              GameEventStorage &ges)
{
    auto *made = new Server_Arrow(game->generateArrowId(), start, target, arrowColor, game->getActivePhase(),
                                  game->getActivePhase());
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

QString stackKindOf(const Server_Card *card)
{
    if (card->isOfferedTrigger()) {
        return QStringLiteral("Triggered");
    }
    if (card->isOfferedAbility()) {
        return QStringLiteral("Activated");
    }
    return QStringLiteral("Spell");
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

class ChangeTargetsEffect : public PlannedEffect
{
public:
    ChangeTargetsEffect(Server_Game *_game, Server_Card *_spell, int _arrowId, int _ownerId, TargetRef _to)
        : game(_game), spell(_spell), arrowId(_arrowId), ownerId(_ownerId), to(_to)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *owner = findLivePlayer(game, ownerId);
        Server_ArrowTarget *newTarget = targetOf(game, to);
        Server_Arrow *old = nullptr;
        if (owner) {
            for (Server_Arrow *arrow : owner->getArrows()) {
                if (arrow->getId() == arrowId) {
                    old = arrow;
                }
            }
        }
        if (!old || !newTarget || !spell->getZone()) {
            return;
        }
        const TargetRef from = refOf(old->getTargetItem());
        const color arrowColor = old->getColor();
        eraseArrow(owner, arrowId, ges);
        const int madeId = drawArrow(game, owner, spell, newTarget, arrowColor, ges);

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = spell->getZone()->getPlayer()->getPlayerId();
        step.cardId = spell->getId();
        step.data.insert("owner", ownerId);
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
    int ownerId;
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
        Server_Card *spell = nullptr;
        if (!spec.validTgts.isEmpty()) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("draw an arrow from this to the spell on the stack, then resolve");
            }
            spell = ctx.targetCard;
        } else {
            spell = ctx.triggeredSpell;
            if (!spell || !spell->getZone() || spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("the spell is no longer on the stack; change its target by hand");
            }
        }
        auto *controller = spell->getZone() ? qobject_cast<Server_Player *>(spell->getZone()->getPlayer()) : nullptr;
        if (!controller) {
            return QStringLiteral("the spell has no controller; change its target by hand");
        }
        if (!spec.validTgts.isEmpty() && !spec.allowsKind(stackKindOf(spell), controller == ctx.caster)) {
            return QStringLiteral("%1 is not a legal target (%2)")
                .arg(nameOf(spell), spec.targetType.isEmpty() ? QStringLiteral("Spell") : spec.targetType);
        }
        if (spell == ctx.spell) {
            return QStringLiteral("%1 can't change its own target").arg(nameOf(spell));
        }
        if (spell->getFaceDown()) {
            return QStringLiteral("a face-down spell's target is changed by hand");
        }
        if (spell->isOfferedAbility() || (spell->isOfferedTrigger() && spell->getOfferedTrigger() != rules::kImmediateTriggerOffer)) {
            return QStringLiteral("the target of an ability on the stack is changed by hand");
        }
        // The spell's arrows, by whoever drew them.
        Server_Arrow *arrow = nullptr;
        Server_Player *owner = nullptr;
        int arrows = 0;
        for (auto *player : ctx.game->getPlayers()) {
            for (Server_Arrow *candidate : player->getArrows()) {
                if (candidate->getStartCard() == spell) {
                    ++arrows;
                    arrow = candidate;
                    owner = qobject_cast<Server_Player *>(player);
                }
            }
        }
        if (arrows == 0) {
            if (spec.singleTarget || spec.hasTargeting()) {
                return QStringLiteral("%1 has no target to change").arg(nameOf(spell));
            }
            return {}; // nothing to choose new targets for
        }
        if (arrows > 1 || !owner) {
            return QStringLiteral("%1 has several targets; choose new ones by hand").arg(nameOf(spell));
        }
        const TargetRef current = refOf(arrow->getTargetItem());

        if (!ctx.library) {
            return QStringLiteral("no card scripts; change the target by hand");
        }
        if (spec.hasTargeting()) {
            // TargetValidTargeting$: the spell's target must be one the filter names.
            bool matches = false;
            if (current.cardId < 0) {
                matches = rules::ChangeTargetsSpec::playerAdmitted(spec.targetingPlayers,
                                                                   current.playerId == ctx.caster->getPlayerId());
            } else if (auto *targetCard = qobject_cast<Server_Card *>(targetOf(ctx.game, current))) {
                const bool youControl = current.playerId == ctx.caster->getPlayerId();
                const rules::Match m = spec.targeting.matches(serverrules::factsOf(*ctx.library, targetCard, youControl));
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("whether %1 is a valid target is not known; change the target by hand")
                        .arg(nameOf(spell));
                }
                matches = m == rules::Match::Yes;
            }
            if (!matches) {
                return QStringLiteral("%1 doesn't target %2").arg(nameOf(spell), spec.targetingText);
            }
        }
        Response_ValidTargets legal;
        CardEffectResolver(ctx.game, controller, *ctx.library).validTargets(spell, legal);
        if (legal.status() != Response_ValidTargets::OK) {
            return QStringLiteral("the spell's legal targets are not known (%1); change its target by hand")
                .arg(QString::fromStdString(legal.reason()));
        }
        QList<TargetRef> candidates;
        for (const int id : legal.legal_player_ids()) {
            candidates.append({id, QString(), -1});
        }
        for (const auto &card : legal.legal_cards()) {
            candidates.append({card.player_id(), QString::fromStdString(card.zone()), card.card_id()});
        }
        for (int i = candidates.size() - 1; i >= 0; --i) {
            // TargetRestriction$ of player words: the new target must be such a player.
            if (!spec.restrictPlayers.isEmpty() &&
                (candidates[i].cardId >= 0 || !rules::ChangeTargetsSpec::playerAdmitted(
                                                  spec.restrictPlayers, candidates[i].playerId == ctx.caster->getPlayerId()))) {
                candidates.removeAt(i);
                continue;
            }
            if (candidates[i] == current || candidates[i].playerId < 0 || labelOf(ctx.game, candidates[i]).isEmpty() ||
                (candidates[i].cardId >= 0 && candidates[i].cardId == spell->getId() &&
                 candidates[i].playerId == controller->getPlayerId())) {
                candidates.removeAt(i);
            }
        }
        if (candidates.isEmpty()) {
            return {}; // no other legal target: the target stays
        }

        bool anyCard = false;
        bool anyPlayer = false;
        for (const TargetRef &c : candidates) {
            (c.cardId < 0 ? anyPlayer : anyCard) = true;
        }
        PromptSpec prompt;
        prompt.kind = anyCard && anyPlayer ? PromptSpec::PickMode : anyCard ? PromptSpec::PickCards : PromptSpec::PickPlayer;
        prompt.min = 1; // "you may" (Optional$) was already asked by the resolver as a yes / no
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a new target for %1 (%2)").arg(nameOf(spell), labelOf(ctx.game, current));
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
            return {};
        }
        for (const TargetRef &c : candidates) {
            if (keyOf(c) == keys.first()) {
                out.effects.append(
                    std::make_shared<ChangeTargetsEffect>(ctx.game, spell, arrow->getId(), owner->getPlayerId(), c));
                return {};
            }
        }
        return QStringLiteral("the chosen target is not offered; change the target by hand");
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
        drawArrow(game, owner, spell, targetOf(game, TargetRef::fromMap(step.data.value("from").toMap())), arrowColor, ges);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeChangeTargetsHandler()
{
    return std::make_shared<ChangeTargetsHandler>();
}
