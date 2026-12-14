// Effect (static abilities until end of turn): the resolve side. The support side is
// libcockatrice/rules/effects/effect_static.cpp. A resolved Effect adds one EffectStatic (ids and the SVar name,
// see server_effect_statics.h) to the game's list; the P/T, keyword and combat-restriction computes read it like a
// permanent's `S:` line, and the turn-ended hook clears it. Generic over every card: the static comes from the
// source card's script and no card name is looked at.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_play_permissions.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("EffectStatic");

EffectStatic entryOf(const ResolveUndoStep &step)
{
    EffectStatic entry;
    entry.controllerId = step.playerId;
    entry.sourcePlayerId = step.data.value(QStringLiteral("sourcePlayerId")).toInt();
    entry.sourceCardId = step.cardId;
    entry.statics = step.data.value(QStringLiteral("svar")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    entry.replacements =
        step.data.value(QStringLiteral("replacements")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    entry.id = step.data.value(QStringLiteral("effectId")).toInt();
    entry.triggers = step.data.value(QStringLiteral("triggers")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (step.data.contains(QStringLiteral("duration"))) {
        entry.duration = serverrules::durationFrom(step.data.value(QStringLiteral("duration")));
    } else if (step.data.value(QStringLiteral("permanent")).toBool()) { // a step written before durations were recorded
        entry.duration = serverrules::Duration::permanent();
    } else if (step.data.value(QStringLiteral("untilNextTurn")).toBool()) {
        entry.duration = serverrules::Duration::untilTurnOf(entry.controllerId);
    }
    return entry; // the remembered set is not part of an entry's identity: the id is
}

/// IMPULSE: how a play permission (a stored grant) is carried in an undo step:
/// "player,cardPlayer,zone,card,srcPlayer,srcCard".
QString grantKey(const serverrules::PlayPermission &g)
{
    return QStringLiteral("%1,%2,%3,%4,%5,%6")
        .arg(g.playerId)
        .arg(g.cardPlayerId)
        .arg(g.zone)
        .arg(g.cardId)
        .arg(g.sourcePlayerId)
        .arg(g.sourceCardId);
}

serverrules::PlayPermission grantOfKey(const QString &key)
{
    const QStringList p = key.split(QLatin1Char(','));
    serverrules::PlayPermission g;
    if (p.size() == 6) {
        g.playerId = p[0].toInt();
        g.cardPlayerId = p[1].toInt();
        g.zone = p[2];
        g.cardId = p[3].toInt();
        g.sourcePlayerId = p[4].toInt();
        g.sourceCardId = p[5].toInt();
    }
    return g;
}

/// What a MayPlay static of an Effect grants: the permission's own spec, and how long it lasts.
struct MayPlayGrant
{
    rules::PlayPermissionStatic spec;
    serverrules::PlayDuration duration = serverrules::PlayDuration::ThisTurn;
};

class EffectStaticEffect : public PlannedEffect
{
public:
    EffectStaticEffect(Server_Game *_game, const EffectStatic &_entry) : game(_game), entry(_entry)
    {
    }

    /// FX-S4: the cards the effect remembers, each watched in the zone it is in once the earlier links have run. A card
    /// that is not in the zone ExileOnMoved / ForgetOnMoved names is not watched at all: it has already moved.
    EffectStaticEffect(Server_Game *_game,
                       const EffectStatic &_entry,
                       const QList<Server_Card *> &_cards,
                       const QString &_zone)
        : game(_game), entry(_entry), cards(_cards), watchedZone(_zone)
    {
    }

    /// IMPULSE: the `MayPlay$` statics of the link; each becomes a stored play permission on the remembered cards.
    void setMayPlay(const rules::CardScriptLibrary *_library, const QList<MayPlayGrant> &_mayPlay)
    {
        library = _library;
        mayPlay = _mayPlay;
    }

    /// CAST-AFFINITY: the keywords a spell cast through one of those permissions has.
    /// `Stackable$ False`: no second identical entry is added.
    void setStackable(bool _stackable)
    {
        stackable = _stackable;
    }

    void setCastKeywords(const QStringList &_castKeywords)
    {
        castKeywords = _castKeywords;
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            if (!zone || (!watchedZone.isEmpty() && zone->getName() != watchedZone)) {
                continue;
            }
            entry.remembered.append({card, card->getId(), zone->getName(), card->getZoneChanges()});
        }
        QStringList grantKeys;
        QStringList castIds;
        if (library) {
            for (const serverrules::PlayPermission &g : grantsFor()) {
                game->getPlayBook().add(g);
                grantKeys.append(grantKey(g));
                const auto *card = qobject_cast<const Server_Card *>(g.card.data());
                for (const QString &keyword : castKeywords) {
                    castIds.append(QString::number(game->getPlayBook().addCastKeyword(
                        {0, g.playerId, g.zone, g.card, card->getZoneChanges(), g.epoch, keyword})));
                }
            }
        }
        bool deduped = false;
        if (!entry.statics.isEmpty() || !entry.triggers.isEmpty() || !entry.replacements.isEmpty()) {
            if (!stackable) {
                // The same effect is the same script from a card of the same name, held by the same controller.
                const Server_Card *self = serverrules::findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
                for (const EffectStatic &existing : game->getEffectStatics()) {
                    const Server_Card *other = serverrules::effectSourceCard(game, existing);
                    EffectStatic probe = existing;
                    probe.id = entry.id;
                    probe.sourcePlayerId = entry.sourcePlayerId;
                    probe.sourceCardId = entry.sourceCardId;
                    if (self && other && other->getName() == self->getName() && probe == entry) {
                        deduped = true; // Stackable$ False: the same effect is already active
                        break;
                    }
                }
            }
            if (!deduped) {
                entry.id = game->addEffectStatic(entry);
            }
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = entry.controllerId;
        undoStep.cardId = entry.sourceCardId;
        undoStep.data.insert(QStringLiteral("sourcePlayerId"), entry.sourcePlayerId);
        undoStep.data.insert(QStringLiteral("svar"), entry.statics.join(QLatin1Char(',')));
        undoStep.data.insert(QStringLiteral("replacements"), entry.replacements.join(QLatin1Char(',')));
        undoStep.data.insert(QStringLiteral("effectId"), deduped ? -1 : entry.id);
        undoStep.data.insert(QStringLiteral("deduped"), deduped);
        undoStep.data.insert(QStringLiteral("triggers"), entry.triggers.join(QLatin1Char(',')));
        undoStep.data.insert(QStringLiteral("duration"), serverrules::toVariant(entry.duration));
        undoStep.data.insert(QStringLiteral("grants"), grantKeys.join(QLatin1Char(';')));
        undoStep.data.insert(QStringLiteral("castKeywords"), castIds.join(QLatin1Char(',')));
        undoSteps.append(undoStep);
    }

private:
    /// A permission for each remembered card still in the zone a MayPlay static names and that its selector accepts.
    QList<serverrules::PlayPermission> grantsFor() const
    {
        QList<serverrules::PlayPermission> out;
        const Server_Card *source = serverrules::findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
        QList<int> groups; // one per limited static, shared by the cards it grants
        for (const MayPlayGrant &m : mayPlay) {
            groups.append(m.spec.limit > 0 ? game->getPlayBook().newLimitGroup() : 0);
        }
        for (const RememberedObject &object : entry.remembered) {
            const Server_Card *card = serverrules::findCardByObject(game, object.card);
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (!zone || card->getFaceDown()) {
                continue;
            }
            const int owner = zone->getPlayer()->getPlayerId();
            for (int i = 0; i < mayPlay.size(); ++i) {
                const MayPlayGrant &m = mayPlay[i];
                const QString wanted =
                    m.spec.zone == QLatin1String("Graveyard") ? QString(ZoneNames::GRAVE) : QString(ZoneNames::EXILE);
                if (zone->getName() != wanted) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(*library, card, owner == entry.controllerId, false, false, source);
                facts.ownerKnown = true; // in these zones "YouCtrl" and "YouOwn" both mean the owner
                facts.youOwn = owner == entry.controllerId;
                facts.offBattlefield = true; // Permanent must match permanent types, not instants/sorceries
                facts.rememberedKnown = true;
                facts.isRemembered = true;
                // ExiledWithSource: this effect is tracking the card because it (or an earlier link of the same
                // ability) put it where it is; true exactly when that is the exile zone.
                facts.exiledWithSourceKnown = true;
                facts.exiledWithSource = zone->getName() == QLatin1String(ZoneNames::EXILE);
                if (m.spec.affected.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                serverrules::PlayPermission g;
                g.playerId = entry.controllerId;
                g.cardPlayerId = owner;
                g.zone = zone->getName();
                g.cardId = card->getId();
                g.sourcePlayerId = entry.sourcePlayerId;
                g.sourceCardId =
                    -1; // outlives its source card (a spell goes to the graveyard): the card's zone is the limit
                g.sourceZone = QString();
                g.duration = m.duration;
                g.epoch = game->getTurnHistoryEpoch();
                if (g.duration == serverrules::PlayDuration::UntilYourNextEndStep) {
                    g.lapseEpoch = serverrules::endStepEpochFor(game, g.playerId);
                }
                g.limitGroup = groups[i];
                g.ignoreColor = m.spec.ignoreColor;
                g.ignoreType = m.spec.ignoreType;
                g.card = const_cast<Server_Card *>(card);
                out.append(g);
            }
        }
        return out;
    }

    Server_Game *game;
    EffectStatic entry;
    QList<Server_Card *> cards;
    QString watchedZone;
    const rules::CardScriptLibrary *library = nullptr;
    QList<MayPlayGrant> mayPlay;
    QStringList castKeywords;
    bool stackable = true;
};

class EffectStaticHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Effect")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace = ctx.spell ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        if (!svars) {
            return QStringLiteral("this effect's script is not known; apply it by hand");
        }
        const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(link, *svars);
        if (!spec.supported()) {
            return QStringLiteral("this effect's static ability is applied by hand");
        }
        // A host-bound effect of an ability whose source already left would end at once: it does nothing (CR 611.2b). A
        // resolving instant or sorcery has no host to leave, so there it is a plain end-of-turn effect.
        const bool fromAbility = !ctx.spell || ctx.spell->isOfferedTrigger();
        if (spec.untilHostLeaves && fromAbility &&
            (!ctx.sourcePermanent || !ctx.sourcePermanent->getZone() ||
             ctx.sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
            return {};
        }
        // The card whose script the computes will read the static from: the spell itself, or for an offered
        // trigger the permanent it came from.
        const Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        // A trigger of an earlier Effect (FX-S3) has no source permanent: its offer token is destroyed as it resolves.
        // The effect it came from names the card whose script holds the lines, so a chained Effect reads that one.
        if (ctx.spell && ctx.spell->isOfferedTrigger() && rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
            const int parentId = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
            for (const EffectStatic &parent : ctx.game->getEffectStatics()) {
                if (parent.id == parentId) {
                    source = serverrules::effectSourceCard(ctx.game, parent);
                }
            }
        }
        if (!source || !source->getZone() || !source->getZone()->getPlayer()) {
            return QStringLiteral("the source of this effect has left; apply it by hand");
        }
        const rules::CardFace *sourceFace = serverrules::faceOf(*ctx.library, source);
        if (!sourceFace) {
            return QStringLiteral("the face this effect comes from is not known; apply it by hand");
        }
        for (const QString &name : spec.triggers + spec.statics + spec.replacements) {
            if (sourceFace->svars.value(name) != svars->value(name)) {
                return QStringLiteral("the face this effect comes from is not known; apply it by hand");
            }
        }
        if (!ctx.caster) {
            return QStringLiteral("nobody controls this effect; apply it by hand");
        }
        EffectStatic entry;
        entry.controllerId = ctx.caster->getPlayerId();
        if (spec.ownedByTarget) {
            auto *owner = ctx.targets.size() == 1 ? ctx.targets.first().player : ctx.targetPlayer;
            if (!owner) {
                return QStringLiteral("the player this effect belongs to is not known; apply it by hand");
            }
            entry.controllerId = owner->getPlayerId();
        }
        entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        if (spec.untilHostLeaves && fromAbility) {
            entry.sourceCard = source;
            entry.hostZoneChanges = source->getZoneChanges();
        }
        QList<MayPlayGrant> mayPlay; // IMPULSE: these are permissions, not statics the computes read
        QStringList castKeywords;
        for (const QString &name : spec.statics) {
            if (spec.castKeywords.contains(name)) {
                castKeywords.append(
                    rules::CostModifier::castAffinityOf(rules::ScriptAbility::parse(svars->value(name))));
                continue;
            }
            if (!spec.mayPlay.contains(name)) {
                entry.statics.append(name);
                continue;
            }
            MayPlayGrant grant;
            grant.spec = rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(svars->value(name)));
            // VALID-TAIL: `cmcLEX` in the grant's selector reads SVar X from this resolve, as it is now.
            const QString xReason = effectsupport::bindSelectorX(grant.spec.affected, name, ctx);
            if (!xReason.isEmpty()) {
                return xReason;
            }
            grant.duration = spec.untilEndOfNextTurn ? serverrules::PlayDuration::UntilEndOfYourNextTurn
                             : link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("UntilYourNextEndStep")
                                 ? serverrules::PlayDuration::UntilYourNextEndStep
                             : spec.untilNextTurn ? serverrules::PlayDuration::UntilYourNextTurn
                             : spec.permanent     ? serverrules::PlayDuration::WhileSource
                                                  : serverrules::PlayDuration::ThisTurn;
            mayPlay.append(grant);
        }
        entry.replacements = spec.replacements;
        entry.triggers = spec.triggers;
        // A permission-only effect keeps no entry of its own, so the lapse flags belong to the stored grants.
        const bool permissionsOnly = entry.statics.isEmpty() && spec.triggers.isEmpty() && spec.replacements.isEmpty();
        if (spec.permanent && !permissionsOnly) {
            entry.duration = serverrules::Duration::permanent();
        } else if (spec.untilNextTurn && !permissionsOnly) {
            entry.duration = serverrules::Duration::untilTurnOf(entry.controllerId);
        } else if (spec.untilEndOfCombat) {
            entry.duration = serverrules::Duration::endOfCombat();
        }
        entry.oneOff = spec.oneOff;
        if (spec.rememberObjects.isEmpty()) {
            auto plain = std::make_shared<EffectStaticEffect>(ctx.game, entry);
            plain->setStackable(spec.stackable);
            out.effects.append(plain);
            return {};
        }
        if (spec.remembersPlayer) {
            // FX-S4-PLAYER: the effect remembers the triggering event's player (no card list to carry).
            const int playerId = ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEventPlayer() : -1;
            if (playerId < 0) {
                return QStringLiteral(
                    "this effect remembers the triggering player, which is not known here; apply it by hand");
            }
            entry.remembersPlayer = true;
            entry.rememberedPlayers = {playerId};
            out.effects.append(std::make_shared<EffectStaticEffect>(ctx.game, entry));
            return {};
        }

        // FX-S4: which cards the effect remembers.
        QList<Server_Card *> cards;
        if (spec.rememberObjects == QLatin1String("Targeted")) {
            for (const EffectTarget &target : ctx.targets) {
                if (!target.card) {
                    return QStringLiteral("this effect remembers a player; apply it by hand");
                }
                cards.append(target.card);
            }
        } else if (spec.remembersTriggered) {
            // The spell the SpellCast trigger was about, while it is still on the stack.
            Server_Card *spell = ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEventSpell() : nullptr;
            if (!spell || !spell->getZone() || spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("the spell this effect remembers is no longer on the stack; apply it by hand");
            }
            cards.append(spell);
        } else if (spec.rememberObjects == QLatin1String("Self")) {
            Server_Card *self = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            if (!self || !self->getZone() || self->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                return QStringLiteral("the permanent this effect remembers has left the battlefield; apply it by hand");
            }
            cards.append(self);
        } else { // Remembered, RememberedCard: what an earlier link of this resolve remembered
            if (!ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral(
                    "this effect uses cards remembered by another effect, which the server doesn't keep; "
                    "apply it by hand");
            }
            cards = ctx.remembered->cards;
        }
        entry.remembers = true;
        // EFFECT-REMEMBERED: a "when it leaves" trigger must still see the card after it moved, so the set is not
        // pruned; the zone-change count keeps a card that came back from counting.
        entry.exileOnMoved = !spec.exileOnMoved.isEmpty() && !spec.watchesLeaving;
        entry.forgetOnMoved = !spec.forgetOnMoved.isEmpty() && !spec.watchesLeaving;
        const QString moved = !spec.exileOnMoved.isEmpty() ? spec.exileOnMoved : spec.forgetOnMoved;
        QString zone;
        if (moved == QLatin1String("Battlefield")) {
            zone = ZoneNames::TABLE;
        } else if (moved == QLatin1String("Exile")) {
            zone = ZoneNames::EXILE;
        } else if (moved == QLatin1String("Graveyard")) {
            zone = ZoneNames::GRAVE;
        }
        auto effect = std::make_shared<EffectStaticEffect>(ctx.game, entry, cards, zone);
        effect->setMayPlay(ctx.library, mayPlay);
        effect->setCastKeywords(castKeywords);
        out.effects.append(effect);
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // an effect that already ended with the turn leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        if (!step.data.value(QStringLiteral("deduped")).toBool()) {
            game->removeEffectStatic(entryOf(step)); // a deduplicated resolve added nothing to take back
        }
        const QStringList grants =
            step.data.value(QStringLiteral("grants")).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString &key : grants) {
            game->getPlayBook().remove(grantOfKey(key)); // IMPULSE: the permissions this effect gave
        }
        const QStringList castIds =
            step.data.value(QStringLiteral("castKeywords")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &id : castIds) {
            game->getPlayBook().removeCastKeyword(id.toInt());
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeEffectStaticHandler()
{
    return std::make_shared<EffectStaticHandler>();
}
