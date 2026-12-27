// Effect (static abilities until end of turn): the resolve side. The support side is
// libcockatrice/rules/effects/effect_static.cpp. A resolved Effect adds one EffectStatic (ids and the SVar name,
// see server_effect_statics.h) to the game's list; the P/T, keyword and combat-restriction computes read it like a
// permanent's `S:` line, and the turn-ended hook clears it. Generic over every card: the static comes from the
// source card's script and no card name is looked at.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_granted_abilities.h"
#include "../server_play_permissions.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <algorithm>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("EffectStatic");

/// The server zone a Forge zone name an `ExileOnMoved$` / `ForgetOnMoved$` names stands for; empty for none.
QString zoneNameOf(const QString &forgeZone)
{
    if (forgeZone == QLatin1String("Battlefield")) {
        return ZoneNames::TABLE;
    }
    if (forgeZone == QLatin1String("Exile")) {
        return ZoneNames::EXILE;
    }
    if (forgeZone == QLatin1String("Graveyard")) {
        return ZoneNames::GRAVE;
    }
    if (forgeZone == QLatin1String("Stack")) {
        return ZoneNames::STACK;
    }
    return {};
}

/// The server zones a comma list of Forge zone names stands for (`ExileOnMoved$ Graveyard,Stack`), in order, without
/// repeats: the card is watched in each of them.
QStringList zoneNamesOf(const QString &forgeZones)
{
    QStringList out;
    for (const QString &raw : forgeZones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = zoneNameOf(raw.trimmed());
        if (!zone.isEmpty() && !out.contains(zone)) {
            out.append(zone);
        }
    }
    return out;
}

/// `Stackable$ False`: two effects are the same only when they remember the same things too.
/// EffectStatic::operator== leaves the remembered sets out (undo matches entries by value), so the duplicate test
/// compares them here: the cards by id, watched zone and zone-change count (a card that left and came back is a new
/// object), the imprinted ones the same way, and the remembered players.
bool sameMemory(const EffectStatic &a, const EffectStatic &b)
{
    if (a.remembersPlayer != b.remembersPlayer || a.rememberedPlayers != b.rememberedPlayers) {
        return false;
    }
    const auto sameObjects = [](const QList<RememberedObject> &x, const QList<RememberedObject> &y) {
        if (x.size() != y.size()) {
            return false;
        }
        for (qsizetype i = 0; i < x.size(); ++i) {
            if (x[i].cardId != y[i].cardId || x[i].zone != y[i].zone || x[i].zoneChanges != y[i].zoneChanges) {
                return false;
            }
        }
        return true;
    };
    return sameObjects(a.remembered, b.remembered) && sameObjects(a.imprinted, b.imprinted);
}

/// CE7: the players an `EffectOwner$` word names (a rules::PlayerSpec), conceded players dropped. A word that names
/// nobody here (no target, no trigger event, nobody left) is a refusal with a gap record; nothing has changed.
QString resolveOwners(const QString &word,
                      const EffectPlanContext &ctx,
                      const rules::ScriptAbility &link,
                      QList<Server_Player *> &owners)
{
    QList<Server_Player *> named;
    QString reason;
    if (rules::PlayerSpec::isRememberedOpponentWord(word)) {
        // `RememberedOwner.Opponent`: the opponents of the caster among the players an earlier link of this resolve
        // remembered. Only a set of players alone is read: remembered cards (or a mix) stay manual.
        if (!ctx.remembered || !ctx.remembered->playersProduced || !ctx.remembered->cards.isEmpty()) {
            reason = QStringLiteral("the opponents this effect belongs to need a remembered set of players alone, "
                                    "and this resolve has none; apply this effect by hand");
        } else {
            for (Server_Player *p : ctx.remembered->players) {
                if (p && p != ctx.caster) {
                    named.append(p);
                }
            }
        }
    } else {
        reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(word), ctx, named);
    }
    for (Server_Player *p : named) {
        if (p && !p->getConceded() && !owners.contains(p)) {
            owners.append(p);
        }
    }
    if (reason.isEmpty() && owners.isEmpty()) {
        reason =
            QStringLiteral("the player this effect belongs to (%1) is not known; apply this effect by hand").arg(word);
    }
    if (!reason.isEmpty()) {
        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {}, link.api,
                          QStringLiteral("param:Effect.EffectOwner"), QStringLiteral("resolve"));
    }
    return reason;
}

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
    entry.faceScript = step.data.value(QStringLiteral("faceScript")).toString();
    entry.faceName = step.data.value(QStringLiteral("faceName")).toString();
    entry.triggers = step.data.value(QStringLiteral("triggers")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    entry.abilities =
        step.data.value(QStringLiteral("abilities")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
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
    std::shared_ptr<const serverrules::PlayGate> gate; ///< the static's own condition, judged when it is listed
    const Server_Card *whileControlled = nullptr;      ///< `Duration$ AsLongAsControl`: the source it is tied to
    const Server_Card *host = nullptr; ///< `Duration$ UntilHostLeavesPlay`: the permanent it lasts with, by identity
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
                       const QStringList &_zones)
        : game(_game), entry(_entry), cards(_cards), watchedZones(_zones)
    {
    }

    /// IMPULSE: the `MayPlay$` statics of the link; each becomes a stored play permission on the remembered cards.
    void setMayPlay(const rules::CardScriptLibrary *_library, const QList<MayPlayGrant> &_mayPlay)
    {
        library = _library;
        mayPlay = _mayPlay;
    }

    /// T8-917: `ImprintOnHost$ True`: the stored permissions are the imprint of @p host.
    void setImprintHost(Server_Card *host)
    {
        imprintHost = host;
    }

    /// DRAFT-REMEMBER: the effect remembers the card @p source conjures; it does not exist until that effect has run.
    void setLateCards(const PlannedEffect *source)
    {
        lateSource = source;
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

    /// CE5: the cards of `ImprintCards$`, kept beside the remembered ones (a card may be in both).
    void setImprinted(const QList<Server_Card *> &_imprinted)
    {
        imprinted = _imprinted;
    }

    /// K3: an emblem (`Duration$ Permanent`) is shown as a display-only card in its controller's command zone.
    void setEmblemCard(const QString &_name, const QString &_text)
    {
        emblemName = _name;
        emblemText = _text;
    }

    /// `AtEOT$`: the end-step duty on the effect's source permanent (a rules::TokenEffect::EndStep value).
    /// @p _creatorId is the player who activated the ability ("your"), not whoever controls the permanent by now.
    void setEndStep(int _action, const Server_Card *_subject, int _playerId, int _creatorId)
    {
        endStepAction = _action;
        endStepSubject = _subject;
        endStepPlayerId = _playerId;
        endStepCreatorId = _creatorId;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (lateSource) {
            for (Server_Card *made : lateSource->madeTokens()) {
                if (made && !cards.contains(made)) {
                    cards.append(made);
                }
            }
        }
        for (const Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            // CE5: with an imprinted set beside it the remembered cards keep to the zone they were taken in (the
            // land stays remembered on the battlefield while ForgetOnMoved watches the exiled source).
            if (!zone || (!watchedZones.isEmpty() && !entry.imprints && !watchedZones.contains(zone->getName()))) {
                continue;
            }
            entry.remembered.append({card, card->getId(), zone->getName(), card->getZoneChanges()});
            if (library && !entry.forgetOnMoved && entry.forgetCounter.isEmpty() && !entry.forgetUntapped) {
                const rules::CardFacts facts = serverrules::factsOf(*library, card, false);
                if (facts.nameKnown && !entry.rememberedNames.contains(facts.name)) {
                    entry.rememberedNames.append(facts.name);
                }
            }
        }
        for (const Server_Card *card : imprinted) {
            if (const Server_CardZone *zone = card->getZone()) {
                entry.imprinted.append({card, card->getId(), zone->getName(), card->getZoneChanges()});
            }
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
        if (!entry.statics.isEmpty() || !entry.triggers.isEmpty() || !entry.replacements.isEmpty() ||
            !entry.abilities.isEmpty()) {
            if (!stackable) {
                // The same effect is the same script from a card of the same name, held by the same controller,
                // remembering the same objects (sameMemory).
                const Server_Card *self =
                    serverrules::findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
                for (const EffectStatic &existing : game->getEffectStatics()) {
                    const Server_Card *other = serverrules::effectSourceCard(game, existing);
                    EffectStatic probe = existing;
                    probe.id = entry.id;
                    probe.sourcePlayerId = entry.sourcePlayerId;
                    probe.sourceCardId = entry.sourceCardId;
                    if (self && other && other->getName() == self->getName() && probe == entry &&
                        sameMemory(entry, existing)) {
                        deduped = true; // Stackable$ False: the same effect is already active
                        break;
                    }
                }
            }
        }
        // EFFECT-ABILITIES: the abilities live on the effect object's card, so an ability-carrying effect gets one even
        // when it is not shown as an emblem. It is made before the entry is stored, so the entry names it.
        Server_Card *emblem = nullptr;
        if (!deduped && !emblemName.isEmpty() && (entry.isPermanent() || !entry.abilities.isEmpty())) {
            // Display only: the stored effect stays the rules. The token has no script, so nothing reads it.
            auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(entry.controllerId, nullptr));
            Server_CardZone *command = owner ? owner->getZones().value(ZoneNames::COMMAND) : nullptr;
            if (command) {
                emblem = owner->createTokenCard(command, {emblemName, QString()}, int(command->getCards().size()), 0,
                                                emblemText, true, ges, false);
            }
        }
        if (!deduped && entry.spellCopy) {
            game->keepSpellCopy(entry.spellCopy);
        }
        if (emblem && !entry.abilities.isEmpty()) {
            entry.emblemCardId = emblem->getId();
            entry.emblemName = emblemName;
            entry.emblemText = emblemText;
            if (entry.remembers || entry.remembersPlayer) {
                // The carried abilities read the effect's memory as their own (`Defined$ Remembered`): the card keeps
                // the same set, by object identity.
                QList<Server_Card *> rememberedCards;
                for (const RememberedObject &object : entry.remembered) {
                    if (Server_Card *found = serverrules::rememberedCard(game, object)) {
                        rememberedCards.append(found);
                    }
                }
                emblem->setRemembered(rememberedCards, entry.rememberedPlayers, true);
            }
        }
        if (!deduped && (!entry.statics.isEmpty() || !entry.triggers.isEmpty() || !entry.replacements.isEmpty() ||
                         !entry.abilities.isEmpty())) {
            entry.id = game->addEffectStatic(entry);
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
        undoStep.data.insert(QStringLiteral("faceScript"), entry.faceScript);
        undoStep.data.insert(QStringLiteral("faceName"), entry.faceName);
        undoStep.data.insert(QStringLiteral("triggers"), entry.triggers.join(QLatin1Char(',')));
        undoStep.data.insert(QStringLiteral("abilities"), entry.abilities.join(QLatin1Char(',')));
        undoStep.data.insert(QStringLiteral("duration"), serverrules::toVariant(entry.duration));
        undoStep.data.insert(QStringLiteral("grants"), grantKeys.join(QLatin1Char(';')));
        undoStep.data.insert(QStringLiteral("castKeywords"), castIds.join(QLatin1Char(',')));
        if (emblem) {
            undoStep.data.insert(QStringLiteral("emblemCard"), emblem->getId());
        }
        if (endStepAction != 0 && endStepSubject) {
            // AtEOT$: one duty on the source permanent, kept by Server_Game like a token's; undo drops it.
            EndStepDuty duty;
            duty.playerId = endStepPlayerId;
            duty.creatorId = endStepCreatorId; // CR 603.7c, 701.21a, 800.4a
            duty.cardId = endStepSubject->getId();
            duty.card = endStepSubject;
            duty.action = endStepAction;
            duty.source = endStepSubject->getName();
            game->addEndStepDuty(duty);
            undoStep.data.insert(QStringLiteral("endStepDutyPlayer"), duty.playerId);
            undoStep.data.insert(QStringLiteral("endStepDutyCard"), duty.cardId);
            undoStep.data.insert(QStringLiteral("endStepDutySource"), duty.source);
        }
        undoSteps.append(undoStep);
    }

private:
    int endStepAction = 0;
    const Server_Card *endStepSubject = nullptr;
    int endStepPlayerId = -1;
    int endStepCreatorId = -1;
    QString emblemName; ///< empty: no card is shown
    QString emblemText;
    /// A permission for each remembered card still in the zone a MayPlay static names and that its selector accepts.
    QList<serverrules::PlayPermission> grantsFor() const
    {
        QList<serverrules::PlayPermission> out;
        const Server_Card *source = serverrules::findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
        QList<int> groups; // one per limited static, shared by the cards it grants
        for (const MayPlayGrant &m : mayPlay) {
            groups.append(m.spec.limit > 0 ? game->getPlayBook().newLimitGroup(m.spec.limit) : 0);
        }
        QList<const Server_Card *> held;
        for (const QList<RememberedObject> *list : {&entry.remembered, &entry.imprinted}) {
            for (const RememberedObject &object : *list) {
                if (const Server_Card *found = serverrules::findCardByObject(game, object.card);
                    found && !held.contains(found)) {
                    held.append(found);
                }
            }
        }
        for (const Server_Card *card : held) {
            const Server_CardZone *zone = card->getZone();
            // A card exiled face down may still be played by the one the permission names (who may then look at
            // it, see playPermissionsOf). In any other zone a face-down card says nothing of itself.
            // (Face-down exile is allowed on purpose: the grant still applies to a card exiled face down.)
            if (!zone || (card->getFaceDown() && zone->getName() != QLatin1String(ZoneNames::EXILE))) {
                continue;
            }
            const int owner = zone->getPlayer()->getPlayerId();
            for (int i = 0; i < mayPlay.size(); ++i) {
                const MayPlayGrant &m = mayPlay[i];
                // AffectedZone$ may name a list (`Graveyard,Exile`): the card is playable from every zone it names.
                const bool fromGrave = m.spec.coversZone(QStringLiteral("Graveyard"));
                const bool fromExile = m.spec.coversZone(QStringLiteral("Exile"));
                if (!((zone->getName() == QLatin1String(ZoneNames::GRAVE) && fromGrave) ||
                      (zone->getName() == QLatin1String(ZoneNames::EXILE) && fromExile))) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(*library, card, owner == entry.controllerId, false, false, source);
                facts.ownerKnown = true; // in these zones "YouCtrl" and "YouOwn" both mean the owner
                facts.youOwn = owner == entry.controllerId;
                facts.offBattlefield = true; // Permanent must match permanent types, not instants/sorceries
                const auto in = [card](const QList<RememberedObject> &list) {
                    return std::any_of(list.cbegin(), list.cend(),
                                       [card](const RememberedObject &o) { return o.card == card; });
                };
                if (entry.remembers) {
                    facts.rememberedKnown = true;
                    facts.isRemembered = in(entry.remembered);
                }
                if (entry.imprints) {
                    facts.imprintedKnown = true;
                    facts.isImprinted = in(entry.imprinted);
                }
                // ExiledWithSource: this effect is tracking the card because it (or an earlier link of the same
                // ability) put it where it is; true exactly when that is the exile zone.
                facts.exiledWithSourceKnown = true;
                facts.exiledWithSource = zone->getName() == QLatin1String(ZoneNames::EXILE);
                if (m.spec.affected.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                serverrules::PlayPermission g;
                // `MayPlayPlayer$ CardOwner`: the permission is the card owner's, not the effect controller's.
                g.playerId = m.spec.who == rules::PlayPermissionStatic::Who::CardOwner ? owner : entry.controllerId;
                g.cardPlayerId = owner;
                g.zone = zone->getName();
                g.cardId = card->getId();
                g.sourcePlayerId = entry.sourcePlayerId;
                g.sourceCardId =
                    -1; // outlives its source card (a spell goes to the graveyard): the card's zone is the limit
                g.sourceZone = QString();
                g.duration = m.duration;
                if (m.host) {
                    // UntilHostLeavesPlay: the host itself, by identity and zone-change count; sourceCardId stays -1
                    // so the lapse needs no controller and no zone.
                    g.source = const_cast<Server_Card *>(m.host);
                    g.sourceZoneChanges = m.host->getZoneChanges();
                }
                g.epoch = game->getTurnHistoryEpoch();
                if (g.duration == serverrules::PlayDuration::UntilYourNextEndStep) {
                    g.lapseEpoch = serverrules::endStepEpochFor(game, g.playerId);
                } else if (g.duration == serverrules::PlayDuration::UntilEndOfCombatOfYourNextTurn) {
                    g.lapseEpoch = serverrules::endOfCombatEpochFor(game, g.playerId);
                }
                g.limitGroup = groups[i];
                g.ignoreColor = m.spec.ignoreColor;
                g.ignoreType = m.spec.ignoreType;
                g.exileAfter = m.spec.exileAfter;
                g.withFlash = m.spec.withFlash;
                g.laterTurnOnly = m.spec.laterTurn;
                g.gate = m.gate;
                if (m.whileControlled) {
                    g.sourceCardId = m.whileControlled->getId();
                    g.sourcePlayerId = entry.controllerId; // it ends as the source leaves this player's battlefield
                    g.sourceZone = ZoneNames::TABLE;
                    g.source = const_cast<Server_Card *>(m.whileControlled);
                    g.sourceZoneChanges = m.whileControlled->getZoneChanges();
                }
                g.card = const_cast<Server_Card *>(card);
                g.cardZoneChanges = card->getZoneChanges();
                g.effectHost = const_cast<Server_Card *>(source);
                g.faceDownCard = card->getFaceDown();
                if (imprintHost) {
                    g.imprintHost = imprintHost;
                    g.imprintHostChanges = imprintHost->getZoneChanges();
                }
                out.append(g);
            }
        }
        return out;
    }

    Server_Game *game;
    EffectStatic entry;
    Server_Card *imprintHost = nullptr; ///< `ImprintOnHost$ True`: the host the permissions are imprinted on
    QList<Server_Card *> cards;
    QList<Server_Card *> imprinted;
    QStringList watchedZones;
    const rules::CardScriptLibrary *library = nullptr;
    QList<MayPlayGrant> mayPlay;
    const PlannedEffect *lateSource = nullptr; ///< DRAFT-REMEMBER: the effect whose conjured card is remembered
    QStringList castKeywords;
    bool stackable = true;
};

/// CHOOSESOURCE-PREVENT: "the next time the chosen source would deal damage to you this turn, prevent it": an
/// end-of-turn prevention shield on the caster, tied to the source a ChooseSource link of this resolve picked, that
/// ends after one damage event. Undone by the PreventDamage handler's grant step.
class ChosenSourceShieldEffect : public PlannedEffect
{
public:
    ChosenSourceShieldEffect(Server_Game *_game,
                             Server_Player *_player,
                             Server_Card *_source,
                             const QString &_name,
                             bool _once,
                             Server_Card *_victim = nullptr,
                             Server_Player *_victimController = nullptr,
                             bool _gainsLife = false,
                             bool _anyVictim = false,
                             int _amount = 0,
                             bool _reflect = false)
        : game(_game), player(_player), source(_source), name(_name), once(_once), victim(_victim),
          victimController(_victimController), gainsLife(_gainsLife), anyVictim(_anyVictim), amount(_amount),
          reflect(_reflect)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff shield;
        // RX1: a shield on the caster, on the one card the effect imprinted ("damage dealt to that creature"), or an
        // amount shield's target (a player has no victim card, only victimController).
        shield.targetPlayerId = (victimController ? victimController : player)->getPlayerId();
        shield.targetCardId = victim ? victim->getId() : -1;
        // t8-407: a line with no ValidTarget$ stops the chosen source's damage to any victim.
        shield.preventAnyVictim = anyVictim;
        shield.sourceName = name;
        shield.preventAmount = amount > 0 ? amount : EndOfTurnBuff::kPreventAll;
        shield.preventOnce = once;
        shield.preventGainLifePlayerId = gainsLife ? player->getPlayerId() : -1; // RX2
        shield.preventReflect = reflect;
        shield.preventSourcePlayerId = source->getZone() ? source->getZone()->getPlayer()->getPlayerId() : -1;
        shield.preventSourceCardId = source->getId();
        shield.preventSourceZoneChanges = source->getZoneChanges();
        game->addEotBuffs({shield});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("PreventDamage");
        undoStep.playerId = shield.targetPlayerId;
        undoStep.cardId = shield.targetCardId;
        undoStep.addedBuffs = {shield};
        undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("grant"));
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Player *player;
    Server_Card *source;
    QString name;
    bool once;
    Server_Card *victim;
    Server_Player *victimController;
    bool gainsLife;
    bool anyVictim;
    int amount;   ///< "the next N damage"; 0 prevents all
    bool reflect; ///< the prevented damage is dealt to the chosen source's controller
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

    /// `TgtZone$ Graveyard`: the card the effect remembers is chosen in a graveyard.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        if (link.param(QStringLiteral("TgtZone")).trimmed() == QLatin1String("Graveyard")) {
            return {QString::fromLatin1(ZoneNames::GRAVE)};
        }
        return targetZones();
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace = ctx.spell ? serverrules::printedFaceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        if (!svars) {
            return QStringLiteral("this effect's script is not known; apply it by hand");
        }
        // H4a: ConditionCheckSVar$ / ConditionSVarCompare$ were measured by the resolver's generic gate before this
        // plan.
        rules::ScriptAbility gated = link;
        gated.params.erase(std::remove_if(gated.params.begin(), gated.params.end(),
                                          [](const auto &pair) {
                                              return pair.first == QLatin1String("ConditionCheckSVar") ||
                                                     pair.first == QLatin1String("ConditionSVarCompare") ||
                                                     pair.first == QLatin1String("OrOtherConditionSVarCompare");
                                          }),
                           gated.params.end());
        const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(gated, *svars);
        if (!spec.supported()) {
            return QStringLiteral("this effect's static ability is applied by hand");
        }
        // CHOOSESOURCE-PREVENT: the one replacement line names the chosen source: it is kept as a shield.
        if (spec.replacements.size() == 1) {
            rules::CardFace scratch;
            scratch.svars = *svars;
            const rules::ReplacementSpec line = rules::ReplacementSpec::parse(
                scratch, rules::effectReplacementLine(svars->value(spec.replacements.first()), *svars).line);
            if (line.prevention.present && line.prevention.chosenSource) {
                if (!ctx.remembered || !ctx.remembered->chosenProduced || ctx.remembered->chosen.size() != 1 ||
                    !ctx.remembered->chosen.first()->getZone() || !ctx.caster) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                      {}, link.api, QStringLiteral("chosen-source:none"), QStringLiteral("resolve"));
                    return QStringLiteral("no source was chosen for this effect; apply it by hand");
                }
                Server_Card *const chosenCard = ctx.remembered->chosen.first();
                // "A red source of your choice": the colour / type words narrow the choice, so they are judged now,
                // against the source just chosen (CR 609.7). A source that doesn't fit gets no shield.
                if (line.prevention.narrowsSource) {
                    const Server_Player *owner =
                        qobject_cast<const Server_Player *>(chosenCard->getZone()->getPlayer());
                    const rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, chosenCard, owner == ctx.caster,
                                             chosenCard == ctx.sourcePermanent, false, ctx.sourcePermanent);
                    const rules::Match m = line.prevention.source.matches(facts);
                    if (m == rules::Match::Unknown) {
                        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"),
                                          effecthandlers::nameOf(ctx.spell), {}, link.api,
                                          QStringLiteral("chosen-source:narrowing"), QStringLiteral("resolve"));
                        return QStringLiteral("can't tell whether %1 fits the choice; apply it by hand")
                            .arg(effecthandlers::nameOf(chosenCard));
                    }
                    if (m == rules::Match::No) {
                        return {};
                    }
                }
                // RX1: "damage dealt to that creature": the one card the link imprinted from its targets.
                Server_Card *victim = nullptr;
                Server_Player *victimController = nullptr;
                // t8-459: a shield on the link's own target (an amount shield, or `RememberObjects$ Targeted`).
                const bool onTarget =
                    line.prevention.shieldAmount > 0 ||
                    link.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("Targeted");
                if (line.prevention.hasTargetCard && !line.prevention.targetYou && !onTarget) {
                    QList<EffectTarget> named = link.has(QStringLiteral("ValidTgts")) ? ctx.targets : ctx.parentTargets;
                    // An imprint the effect's own context names (Kithkin Armor: `AttachedBy Sacrificed`, the creature
                    // the sacrificed Aura was attached to) is the victim too, with no target to read it from.
                    const QString imprintForm = link.param(QStringLiteral("ImprintCards")).trimmed();
                    bool imprintRead = imprintForm == QLatin1String("Targeted");
                    if (!imprintForm.isEmpty() && !imprintRead) {
                        named.clear();
                        const rules::DefinedSpec imprintSpec = rules::DefinedSpec::parse(imprintForm);
                        if (imprintSpec.isSupported() &&
                            definedresolver::resolveCardsAnywhere(imprintSpec, ctx, named).isEmpty()) {
                            imprintRead = true; // read: the single named card is the victim
                        } else {
                            named.clear();
                        }
                    }
                    if (!imprintRead || named.size() != 1 || !named.first().card || !named.first().card->getZone() ||
                        named.first().card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"),
                                          effecthandlers::nameOf(ctx.spell), {}, link.api,
                                          QStringLiteral("chosen-source:victim"), QStringLiteral("resolve"));
                        return QStringLiteral("the creature this shield protects is not known; apply it by hand");
                    }
                    victim = named.first().card;
                    victimController = qobject_cast<Server_Player *>(victim->getZone()->getPlayer());
                    if (!victimController) {
                        return QStringLiteral("the creature this shield protects is not known; apply it by hand");
                    }
                }
                if (onTarget) {
                    const EffectTarget target = ctx.targets.value(0);
                    if (target.card && target.card->getZone() &&
                        target.card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                        victim = target.card;
                        victimController = qobject_cast<Server_Player *>(victim->getZone()->getPlayer());
                    } else if (!target.card) {
                        victimController = target.player;
                    }
                    if (ctx.targets.size() != 1 || !victimController) {
                        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"),
                                          effecthandlers::nameOf(ctx.spell), {}, link.api,
                                          QStringLiteral("chosen-source:victim"), QStringLiteral("resolve"));
                        return QStringLiteral("what this shield protects is not known; apply it by hand");
                    }
                }
                const QString by = ctx.sourceLabel();
                out.effects.append(std::make_shared<ChosenSourceShieldEffect>(
                    ctx.game, ctx.caster, chosenCard, by, line.prevention.nextOnly, victim, victimController,
                    line.prevention.gainsLife, line.prevention.anyTarget && line.prevention.shieldAmount == 0,
                    line.prevention.shieldAmount, line.prevention.reflectsToSourceController));
                return {};
            }
        }
        // A host-bound effect of an ability whose source already left would end at once: it does nothing (CR 611.2b). A
        // resolving instant or sorcery has no host to leave, so there it is a plain end-of-turn effect.
        const bool fromAbility = !ctx.spell || ctx.spell->isOfferedTrigger();
        if (spec.untilHostLeaves && fromAbility &&
            (!ctx.sourcePermanent || !ctx.sourcePermanent->getZone() ||
             ctx.sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
            return {};
        }
        // "For as long as you control this creature" / "remains tapped" / "remains on the battlefield": already over
        // when the source isn't there (CR 611.2b).
        if (spec.tiedToSource()) {
            if (!fromAbility) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, QStringLiteral("source-tied-duration:spell"), QStringLiteral("resolve"));
                return QStringLiteral("a spell isn't something that stays on the battlefield once it resolved; apply "
                                      "this effect by hand");
            }
            const Server_CardZone *where = ctx.sourcePermanent ? ctx.sourcePermanent->getZone() : nullptr;
            if (!where || where->getName() != QLatin1String(ZoneNames::TABLE) ||
                (spec.whileControlled && where->getPlayer() != ctx.caster) ||
                (spec.untilUntaps && !ctx.sourcePermanent->getTapped())) {
                return {};
            }
        }
        // AtEOT$ deals with the effect's source permanent at the next end step: an ability whose source is still on the
        // battlefield. A spell, or a source that left, has no permanent to exile or sacrifice, so that stays manual.
        if (spec.atEot != 0 && (!fromAbility || !ctx.sourcePermanent || !ctx.sourcePermanent->getZone() ||
                                ctx.sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                              link.api, QStringLiteral("AtEOT:no-source-permanent"), QStringLiteral("resolve"));
            return QStringLiteral("this effect ends with its source permanent leaving at end of turn, which is no "
                                  "longer on the battlefield; apply it by hand");
        }
        // The card whose script the computes will read the static from: the spell itself, or for an offered
        // trigger the permanent it came from.
        const Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        // A spell's own cast trigger (`SpellCast | ValidCard$ Card.Self`) is offered with no source permanent: the
        // spell on the stack that set it off is the card whose script holds the lines.
        if (!source && ctx.spell && ctx.spell->isOfferedTrigger() &&
            !rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
            const Server_Card *cast = ctx.spell->getOfferedEventSpell() ? ctx.spell->getOfferedEventSpell()
                                                                        : ctx.spell->getOfferedEventCard();
            // The spell may have resolved (or been countered) while its trigger waited: the card still holds its
            // script.
            if (cast && !cast->isOfferedTrigger() && cast->getZone()) {
                source = cast;
            }
        }
        // A trigger of an earlier Effect (FX-S3) has no source permanent: its offer token is destroyed as it resolves.
        // The effect it came from names the card whose script holds the lines, so a chained Effect reads that one.
        const EffectStatic *detachedParent = nullptr;
        std::shared_ptr<Server_Card> spellCopy; // #3083: set when the lines come from a copy of a spell
        if (ctx.spell && ctx.spell->isOfferedTrigger() && rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
            const int parentId = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
            for (const EffectStatic &parent : ctx.game->getEffectStatics()) {
                if (parent.id == parentId) {
                    source = serverrules::effectSourceCard(ctx.game, parent);
                    if (source && source == parent.spellCopy.get()) {
                        spellCopy = parent.spellCopy;
                    }
                    if (!source && parent.detachedSource && !parent.sourceName.isEmpty()) {
                        detachedParent = &parent;
                    }
                }
            }
        }
        // CR 113.7a: the source's own dies or leaves trigger still makes its Effect. Only one that carries triggers
        // alone (a boon): nothing in it reads the departed card again, so it is held like a detached source's.
        EffectStatic departed;
        // `ImprintOnHost$` (a play-until-you-exile-another permission): the host's own ability still makes its Effect
        // when the host is a token copy that ceased to exist before the ability resolved. The ability on the stack
        // names the host, so its printed face is read by name.
        if ((!source || !source->getZone() || !source->getZone()->getPlayer()) && !detachedParent &&
            spec.imprintOnHost && ctx.caster && ctx.spell && !ctx.spell->getName().isEmpty()) {
            departed.detachedSource = true;
            departed.sourceName = ctx.spell->getName();
            departed.sourceProviderId = ctx.spell->getProviderId();
            departed.sourceActiveFace = ctx.spell->getActiveFace();
            departed.sourcePlayerId = ctx.caster->getPlayerId();
            detachedParent = &departed;
            source = nullptr;
        }
        if (!source && !detachedParent && ctx.caster && ctx.spell && ctx.spell->isOfferedTrigger() &&
            ctx.spell->getOfferedEvent().cardIsSource && !spec.triggers.isEmpty() && spec.statics.isEmpty() &&
            spec.replacements.isEmpty() && spec.effectAbilities.isEmpty() && !spec.tiedToSource() && spec.atEot == 0) {
            departed.detachedSource = true;
            departed.sourceName = ctx.spell->getName();
            departed.sourceProviderId = ctx.spell->getProviderId();
            departed.sourceActiveFace = ctx.spell->getActiveFace();
            departed.sourcePlayerId = ctx.caster->getPlayerId();
            detachedParent = &departed;
        }
        if ((!source || !source->getZone() || !source->getZone()->getPlayer()) && !detachedParent) {
            return QStringLiteral("the source of this effect has left; apply it by hand");
        }
        const rules::CardFace *sourceFace = detachedParent ? serverrules::detachedFaceOf(*ctx.library, *detachedParent)
                                                           : serverrules::printedFaceOf(*ctx.library, source);
        // An MDFC's back face (a planeswalker whose `-7` sends it to the graveyard before this resolves) has lost its
        // `activeFace` by now, so the printed face falls back to the front one: look for the face of the source's
        // script that holds the lines this effect names instead, and record it on the entry (CR 114.3).
        QString recordedScript;
        QString recordedFace;
        if (!detachedParent && source && source->getCopyOf().isEmpty() && source->getTokenScript().isEmpty()) {
            const QStringList names = spec.triggers + spec.statics + spec.replacements + spec.effectAbilities;
            auto holdsLines = [&](const rules::CardFace &face) {
                for (const QString &name : names) {
                    if (face.svars.value(name) != svars->value(name)) {
                        return false;
                    }
                }
                return true;
            };
            const auto lookup = ctx.library->find(source->getName());
            if (lookup && lookup.script->faces.size() > 1 && !names.isEmpty()) {
                const rules::CardFace *chosen = sourceFace && holdsLines(*sourceFace) ? sourceFace : nullptr;
                if (!chosen) {
                    for (const rules::CardFace &face : lookup.script->faces) {
                        if (holdsLines(face)) {
                            chosen = &face;
                            break;
                        }
                    }
                }
                if (chosen) {
                    sourceFace = chosen;
                    recordedScript = source->getName();
                    recordedFace = chosen->name;
                }
            }
        }
        // CONT-ADDABILITY: a granted ability's chain is SVars of the grantor's face (`ctx.svars`), not of the permanent
        // that has the ability: the lines are read from the grantor's face, and the entry records it (Bigger on the
        // Inside's cascade grant).
        if (!detachedParent && ctx.spell && ctx.spell->isOfferedAbility() &&
            ctx.spell->getOfferedAbility() == rules::kGrantedAbilityOffer) {
            const GrantedAbilityLine granted = grantedAbilityLineOf(*ctx.library, ctx.spell);
            const QString grantor = ctx.spell->getOfferedTriggerSvar().split(QChar(0x1f)).value(0);
            if (granted.face && !grantor.isEmpty() && ctx.library->find(grantor)) {
                sourceFace = granted.face;
                recordedScript = grantor;
                recordedFace = granted.face->name;
            }
        }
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
        entry.faceScript = recordedScript;
        entry.faceName = recordedFace;
        if (detachedParent) {
            entry.detachedSource = true;
            entry.sourceName = detachedParent->sourceName;
            entry.sourceProviderId = detachedParent->sourceProviderId;
            entry.sourceActiveFace = detachedParent->sourceActiveFace;
            entry.sourceCopyOf = detachedParent->sourceCopyOf;
            entry.sourceTokenScript = detachedParent->sourceTokenScript;
        }
        QList<Server_Player *> owners;
        entry.controllerId = ctx.caster->getPlayerId();
        entry.forgetOnCast = spec.forgetOnCast; // CS6: bound to the next spell cast (bindForgetOnCast)
        if (!spec.chosenNumber.isEmpty()) {
            // `SetChosenNumber$ X`: worked out now, from the spell or ability that made the effect (its paid X).
            int chosen = 0;
            if (!effectsupport::evalAmount(spec.chosenNumber, ctx, &chosen)) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, QStringLiteral("param:Effect.SetChosenNumber"), QStringLiteral("resolve"));
                return QStringLiteral("the number this effect stamps (%1) can't be worked out; apply it by hand")
                    .arg(spec.chosenNumber);
            }
            entry.chosenNumber = chosen;
            if (ctx.remembered) {
                // Later links of this resolve read the stamped number as `Count$ChosenNumber` (a MayPlay grant's
                // `cmcLTX` selector binds X from it).
                ctx.remembered->chosenNumber = chosen;
            }
        }
        if (ctx.remembered) {
            // The colour or name a ChooseColor / NameCard link of this resolve chose: the spell is gone by the time
            // the effect's lines are read, so the Effect keeps them (read as `ChosenColor` / `NamedCard`).
            entry.chosenColor = ctx.remembered->spellChosenColor.value_or(QString());
            entry.chosenName = ctx.remembered->plannedChosenName.value_or(QString());
        }
        if (ctx.sourcePermanent && !(ctx.remembered && ctx.remembered->plannedChosenName)) {
            // The permanent named the card in an earlier resolve (a Saga's previous chapter). Its Cleanup may forget
            // the name right after this link, so the Effect keeps its own copy.
            entry.chosenName = ctx.sourcePermanent->getChosenName();
        }
        if (ctx.chosenPlayer) {
            // The player an earlier ChoosePlayer link picked: a combat static reads it as `MustAttack$ ChosenPlayer`.
            entry.chosenPlayerId = ctx.chosenPlayer->getPlayerId();
        }
        if (spec.ownedByTarget) {
            auto *owner = ctx.targets.size() == 1 ? ctx.targets.first().player : ctx.targetPlayer;
            if (!owner) {
                return QStringLiteral("the player this effect belongs to is not known; apply it by hand");
            }
            entry.controllerId = owner->getPlayerId();
        } else if (!spec.ownerWord.isEmpty()) {
            if (spec.ownerWord == QLatin1String("Player.IsRemembered") && ctx.remembered && ctx.remembered->produced &&
                ctx.remembered->players.isEmpty()) {
                return {}; // an earlier link ran and remembered no player (all its damage prevented): nobody gets one
            }
            // `RememberedOwner.Opponent` over a set of players that names no opponent: the effect does nothing.
            if (rules::PlayerSpec::isRememberedOpponentWord(spec.ownerWord) && ctx.remembered &&
                ctx.remembered->playersProduced && ctx.remembered->cards.isEmpty() &&
                std::none_of(ctx.remembered->players.cbegin(), ctx.remembered->players.cend(),
                             [&](const Server_Player *p) { return p && p != ctx.caster && !p->getConceded(); })) {
                return {};
            }
            // CE7: the owner word is a player reference; one entry per player it names (`Opponent`: each opponent).
            const QString refuse = resolveOwners(spec.ownerWord, ctx, link, owners);
            if (!refuse.isEmpty()) {
                return refuse;
            }
            entry.controllerId = owners.first()->getPlayerId();
        }
        entry.sourcePlayerId = source ? source->getZone()->getPlayer()->getPlayerId() : detachedParent->sourcePlayerId;
        entry.sourceCardId = source ? source->getId() : -1;
        // The carried abilities live on the effect's emblem card in the command zone, which only a Commander game
        // has (Server_Player::setupZones). Without it nothing could ever offer or activate them: refuse, don't
        // silently drop them.
        if (!spec.effectAbilities.isEmpty() && !ctx.game->getCommanderRules()) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                              link.api, QStringLiteral("param:Effect.Abilities.no-command-zone"),
                              QStringLiteral("resolve"));
            return QStringLiteral("the effect's activated abilities need the command zone, which this game has not; "
                                  "apply it by hand");
        }
        const bool tiedEntry = spec.tiedToSource() && spec.mayPlay.isEmpty() && fromAbility;
        if (source && ((spec.untilHostLeaves && fromAbility) || tiedEntry)) {
            entry.sourceCard = source;
            entry.hostZoneChanges = source->getZoneChanges();
        }
        if (source) {
            // The source object as it is now: a later ExiledWith link to it is to this object, not to a new one the
            // card becomes after leaving and returning (CR 400.7, 607.2a).
            entry.sourceZoneChanges = source->getZoneChanges();
        }
        // #3083: a copy of a spell stops existing once it has resolved, so its effect keeps what it reads of it.
        // #3403: so does the effect of a token's ability, unless it is tied to the token (CR 113.7a, 611.2).
        if (source && source->getDestroyOnZoneChange() && entry.hostZoneChanges < 0) {
            spellCopy = serverrules::snapshotSpellCopy(source);
        }
        if (spellCopy) {
            entry.spellCopy = spellCopy;
            entry.sourceCard = source;
            entry.sourceObject = const_cast<Server_Card *>(source);
            entry.sourceRecorded = true;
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
            grant.spec = rules::PlayPermissionStatic::parse(rules::effectStaticLine(svars->value(name)));
            if (spec.playLimitOne) {
                grant.spec.limit = 1; // STATIC-ENDS: Play1/Play2 > ExileSelf, the first play ends the effect
            }
            // VALID-TAIL: `cmcLEX` in the grant's selector reads SVar X from this resolve, as it is now.
            const QString xReason = effectsupport::bindSelectorX(grant.spec.affected, name, ctx);
            if (!xReason.isEmpty()) {
                return xReason;
            }
            grant.duration = spec.untilEndOfCombatNextTurn ? serverrules::PlayDuration::UntilEndOfCombatOfYourNextTurn
                             : spec.untilEndOfNextTurn     ? serverrules::PlayDuration::UntilEndOfYourNextTurn
                             : link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("UntilYourNextEndStep")
                                 ? serverrules::PlayDuration::UntilYourNextEndStep
                             : spec.untilNextTurn || spec.untilNextUpkeep ? serverrules::PlayDuration::UntilYourNextTurn
                             : spec.permanent || spec.whileControlled || spec.asLongAsInPlay
                                 ? serverrules::PlayDuration::WhileSource
                                 : serverrules::PlayDuration::ThisTurn;
            if (spec.asLongAsInPlay) {
                // UntilHostLeavesPlay: the grant ends with its host, whatever controls it (no controller test).
                grant.host = ctx.sourcePermanent;
            }
            if (grant.spec.condition.conditional) {
                auto gate = std::make_shared<serverrules::PlayGate>();
                gate->condition = std::make_shared<const rules::StaticCondition>(grant.spec.condition);
                gate->svars = *svars;
                grant.gate = gate;
            }
            grant.whileControlled = spec.whileControlled ? ctx.sourcePermanent : nullptr;
            mayPlay.append(grant);
        }
        entry.replacements = spec.replacements;
        entry.triggers = spec.triggers;
        entry.abilities = spec.effectAbilities;
        entry.boon = spec.boon;
        entry.boonRemaining = spec.boon ? spec.boonCount : 0;
        // `ExileOnMoved$` / `ForgetOnMoved$` with nothing remembered watches the card its lines read as
        // `EffectSource`: the effect ends when that card leaves the named zone. A source that isn't in that zone has
        // nothing to watch, and the effect keeps its ordinary duration.
        if (spec.watchesEffectSource) {
            if (!source) {
                return QStringLiteral("the source of this effect has left; apply it by hand");
            }
            const QString watches = !link.param(QStringLiteral("ExileOnMoved")).trimmed().isEmpty()
                                        ? link.param(QStringLiteral("ExileOnMoved"))
                                        : link.param(QStringLiteral("ForgetOnMoved"));
            const QStringList watched = zoneNamesOf(watches);
            const Server_CardZone *sourceZone = source->getZone();
            if (!watched.isEmpty() && sourceZone && watched.contains(sourceZone->getName())) {
                entry.exileOnMovedSource = true;
                entry.exileOnMovedSourceZones = watched;
                entry.watchedSourceZoneChanges = source->getZoneChanges();
            }
        }
        // A permission-only effect keeps no entry of its own, so the lapse flags belong to the stored grants. An
        // ability-carrying effect does keep one (its emblem card is what offers them), so its duration is its own.
        const bool permissionsOnly = entry.statics.isEmpty() && spec.triggers.isEmpty() &&
                                     spec.replacements.isEmpty() && spec.effectAbilities.isEmpty();
        // "Your" in UntilTheEndOfYourNextTurn / UntilYourNextUpkeep is the effect's owner: the EffectOwner$ player when
        // the link names one, else the source card's owner (not whoever controls it now).
        const auto yourPlayer = [&](const EffectStatic &e) {
            if (spec.ownedByTarget || !spec.ownerWord.isEmpty()) {
                return e.controllerId;
            }
            Server_Player *own = effectsupport::cardOwner(
                ctx.game, source, qobject_cast<Server_Player *>(ctx.game->getPlayer(entry.sourcePlayerId)));
            return own ? own->getPlayerId() : e.controllerId;
        };
        const auto applyDuration = [&](EffectStatic &e) {
            if (spec.startsOnTurnOf >= 0) {
                // "During that player's next turn": waits for the turn, ends with it (RepeatEach
                // NextTurnForEachPlayer).
                e.duration = serverrules::Duration::duringNextTurnOf(spec.startsOnTurnOf, ctx.game->getTurnNumber());
            } else if (spec.permanent && !permissionsOnly) {
                e.duration = serverrules::Duration::permanent();
            } else if (spec.untilTargetedUntaps) {
                e.duration = serverrules::Duration::permanent(); // ends when its last remembered card untaps
            } else if (spec.untilNextTurn && !permissionsOnly) {
                e.duration = serverrules::Duration::untilTurnOf(e.controllerId);
            } else if (tiedEntry && !permissionsOnly) {
                // AsLongAsControl / UntilUntaps / AsLongAsInPlay: kept while the source holds (effectSourceCard).
                e.duration =
                    serverrules::Duration::whileSource(spec.whileControlled ? e.sourcePlayerId : -1, spec.untilUntaps);
            } else if (spec.untilNextUpkeep && !permissionsOnly) {
                e.duration = serverrules::Duration::untilUpkeepOf(yourPlayer(e), ctx.game->getTurnNumber());
            } else if (spec.untilEndOfNextTurn && !permissionsOnly) {
                // R1: "until the end of your next turn": its owner's turn, later than the one this was made in.
                e.duration = serverrules::Duration::untilEndOfTurnOf(yourPlayer(e), ctx.game->getTurnNumber());
            } else if (spec.thisTurnAndNextTurn) {
                e.duration = serverrules::Duration::thisAndNextTurn(ctx.game->getTurnNumber());
            } else if (spec.untilEndOfCombat) {
                e.duration = serverrules::Duration::endOfCombat();
            } else if (spec.untilEndOfNextUntap) {
                // C4: an Untap hold only matters in the untap step, so ending with that turn is the same as ending with
                // the step.
                e.duration = serverrules::Duration::untilEndOfTurnOf(e.controllerId, ctx.game->getTurnNumber());
            }
        };
        applyDuration(entry);
        entry.oneOffTriggers = spec.oneOffTriggers;
        // F3-9/CE5: `ImprintCards$` keeps its cards in the imprinted set, read as `IsImprinted`, beside the remembered
        // set `RememberObjects$` makes (a link may do both).
        const QString form = spec.rememberObjects;
        const QString imprintForm = spec.imprintObjects;
        entry.imprints = !imprintForm.isEmpty();
        const QString sourceDisplayName = source ? source->getName() : detachedParent->sourceName;
        QString emblemName;
        QString emblemText;
        if (entry.isPermanent() || !spec.effectAbilities.isEmpty()) {
            emblemName = link.param(QStringLiteral("Name")).trimmed();
            if (emblemName.isEmpty()) {
                emblemName = QStringLiteral("Emblem - %1").arg(sourceDisplayName);
            }
            QStringList lines;
            for (const QString &svar : entry.statics + entry.triggers + entry.replacements + spec.effectAbilities) {
                const rules::ScriptAbility line = rules::ScriptAbility::parse(svars->value(svar));
                for (const char *key : {"Description", "TriggerDescription"}) {
                    QString text = line.param(QLatin1String(key)).trimmed();
                    text.replace(QLatin1String("CARDNAME"), sourceDisplayName);
                    if (!text.isEmpty()) {
                        lines.append(text);
                        break;
                    }
                }
            }
            emblemText = lines.join(QLatin1Char('\n'));
        }
        // `AtEOT$`: the duty on the source permanent, armed on every path below.
        const auto armEndStep = [&](const std::shared_ptr<EffectStaticEffect> &target) {
            if (spec.atEot == 0) {
                return;
            }
            const Server_CardZone *sourceZone = ctx.sourcePermanent ? ctx.sourcePermanent->getZone() : nullptr;
            target->setEndStep(spec.atEot, ctx.sourcePermanent,
                               sourceZone ? sourceZone->getPlayer()->getPlayerId() : -1,
                               ctx.caster ? ctx.caster->getPlayerId() : -1);
        };
        if (form.isEmpty() && imprintForm.isEmpty()) {
            auto plain = std::make_shared<EffectStaticEffect>(ctx.game, entry);
            plain->setStackable(spec.stackable);
            armEndStep(plain);
            plain->setEmblemCard(emblemName, emblemText);
            out.effects.append(plain);
            // CE7: one entry per further player the owner word names; each is its own effect, so undo takes all.
            for (int i = 1; i < owners.size(); ++i) {
                EffectStatic other = entry;
                other.controllerId = owners[i]->getPlayerId();
                applyDuration(other);
                auto more = std::make_shared<EffectStaticEffect>(ctx.game, other);
                more->setStackable(spec.stackable);
                more->setEmblemCard(emblemName, emblemText);
                out.effects.append(more);
            }
            return {};
        }
        // M2-1: `ValidTgts$ Any` + `RememberObjects$ Targeted` remembers a targeted player as it would for a
        // player-only target; a targeted card takes the card path below. A `&` value may name both kinds: each goes
        // into the one remembered set (cards and players). F3-10: a `ValidTgts$ Player` link (spec.remembersPlayer)
        // takes the same player path: the shared Defined reader would read `Targeted` as a card form.
        // A link with no ValidTgts of its own remembers its parent's targets (Will Kenrith: the Draw's player).
        const QList<EffectTarget> &rememberedTargets =
            link.has(QStringLiteral("ValidTgts")) ? ctx.targets : ctx.parentTargets;
        const bool targetedPlayerOnly = form == QLatin1String("Targeted") && !rememberedTargets.isEmpty() &&
                                        std::all_of(rememberedTargets.cbegin(), rememberedTargets.cend(),
                                                    [](const EffectTarget &t) { return t.player && !t.card; });
        QStringList cardForms;
        QStringList playerForms;
        if (targetedPlayerOnly) {
            playerForms.append(QStringLiteral("Targeted"));
        } else {
            const bool ownTargetsArePlayers = link.has(QStringLiteral("ValidTgts")) && !rememberedTargets.isEmpty() &&
                                              std::all_of(rememberedTargets.cbegin(), rememberedTargets.cend(),
                                                          [](const EffectTarget &t) { return t.player && !t.card; });
            for (const rules::RememberObjectPart &part : rules::rememberObjectParts(form)) {
                // `ParentTarget & Targeted` with a player target: that part names the targeted player.
                if (part.form == QLatin1String("Targeted") && ownTargetsArePlayers) {
                    playerForms.append(part.form);
                    continue;
                }
                // TriggeredTarget names the damaged player when a static reads `Player.IsRemembered` (parser rule).
                // T8-770: a delayed trigger's carried player is this resolve's remembered player.
                if (spec.remembersPlayer && (part.form == QLatin1String("DelayTriggerRemembered") ||
                                             part.form == QLatin1String("DelayTriggerRememberedLKI"))) {
                    playerForms.append(QStringLiteral("Player.IsRemembered"));
                } else if (part.player || (spec.remembersPlayer && part.form == QLatin1String("TriggeredTarget"))) {
                    playerForms.append(part.form);
                } else {
                    cardForms.append(part.form);
                }
            }
        }
        QList<int> playerIds;
        for (const QString &who : playerForms) {
            if (who == QLatin1String("Targeted")) {
                // F3-10: the players the link targets.
                for (const EffectTarget &target : rememberedTargets) {
                    if (target.player && !target.card && !playerIds.contains(target.player->getPlayerId())) {
                        playerIds.append(target.player->getPlayerId());
                    }
                }
                continue;
            }
            QList<Server_Player *> named;
            const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
            if (!reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, QStringLiteral("param:Effect.RememberObjects.") + who,
                                  QStringLiteral("resolve"));
                return reason;
            }
            for (Server_Player *p : named) {
                if (p && !playerIds.contains(p->getPlayerId())) {
                    playerIds.append(p->getPlayerId());
                }
            }
        }
        if (!playerForms.isEmpty() && playerIds.isEmpty()) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                              link.api, QStringLiteral("targets:none"), QStringLiteral("resolve"));
            return QStringLiteral("this effect remembers a player, but none is known; apply it by hand");
        }
        entry.remembersPlayer = !playerIds.isEmpty();
        entry.rememberedPlayers = playerIds;
        // Several owners each get their own entry, which only a set of remembered players (the same for every
        // owner) can be shared by: remembered cards would differ per entry, so that stays manual.
        if (owners.size() > 1 && (!cardForms.isEmpty() || entry.imprints)) {
            return QStringLiteral("this effect belongs to several players and remembers cards; apply it by hand");
        }

        // The source is where its own effect can name it: on the battlefield, or (an ability that exiled it as its
        // cost) in exile.
        const auto selfInPlace = [&](const Server_Card *self) {
            const QString zoneName = self && self->getZone() ? self->getZone()->getName() : QString();
            return zoneName == QLatin1String(ZoneNames::TABLE) ||
                   (fromAbility && zoneName == QLatin1String(ZoneNames::EXILE));
        };
        // FX-S4: which cards the effect remembers (CE5: and which it imprints, by the same forms).
        const PlannedEffect *lateSource = nullptr; // DRAFT-REMEMBER: a card not made yet
        const auto gather = [&](const QString &form, bool forRemember, QList<Server_Card *> &cards) -> QString {
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(form);
            if (form == QLatin1String("Targeted")) {
                // No ValidTgts of its own: the parent link's targets (F1).
                const QList<EffectTarget> &named =
                    link.has(QStringLiteral("ValidTgts")) ? ctx.targets : ctx.parentTargets;
                if (named.isEmpty() && link.has(QStringLiteral("ValidTgts")) && form != spec.rememberObjects &&
                    link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {}; // `Self & Targeted` with "up to one" and none chosen: the rest of the set stands
                }
                if (named.isEmpty()) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                      {}, link.api, QStringLiteral("targets:none"), QStringLiteral("resolve"));
                    return QStringLiteral("this effect remembers a target, but there is none; apply it by hand");
                }
                for (const EffectTarget &target : named) {
                    if (!target.card) {
                        return QStringLiteral("this effect remembers a player; apply it by hand");
                    }
                    cards.append(target.card);
                }
                if (forRemember && spec.remembersSelfToo) {
                    Server_Card *self = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
                    if (!selfInPlace(self)) {
                        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"),
                                          effecthandlers::nameOf(ctx.spell), {}, link.api,
                                          QStringLiteral("self:left-battlefield"), QStringLiteral("resolve"));
                        return QStringLiteral(
                            "the permanent this effect remembers has left the battlefield; apply it by hand");
                    }
                    if (!cards.contains(self)) {
                        cards.append(self);
                    }
                }
            } else if (forRemember && !spec.rememberValid.isEmpty()) {
                // `RememberObjects$ Valid <selector>`: the permanents that match now, as the effect resolves.
                const auto refuse = [&](const QString &reason) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                      {}, link.api, reason, QStringLiteral("resolve"));
                    return reason;
                };
                if (!ctx.library) {
                    return refuse(
                        QStringLiteral("the server can't judge which permanents this effect remembers; apply it "
                                       "by hand"));
                }
                const rules::ValidSelector selector =
                    rules::ValidSelector::parse(spec.rememberValid, false, false, true);
                for (Server_Player *p : ctx.players) {
                    for (Server_Card *permanent : serverrules::permanentsOf(p)) {
                        if (permanent->getFaceDown() || (ctx.isLeaving && ctx.isLeaving(permanent))) {
                            continue;
                        }
                        rules::CardFacts facts = serverrules::factsOf(
                            *ctx.library, permanent, p == ctx.caster,
                            ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                            ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                        // `blockedBySource` / `blockingSource` read the combat as it stands when the effect resolves.
                        serverrules::fillCombatRelations(facts, permanent, ctx.sourcePermanent, nullptr,
                                                         ctx.game->getCombat(), ctx.caster,
                                                         ctx.remembered ? &ctx.remembered->cards : nullptr);
                        const rules::Match m = selector.matches(facts);
                        if (m == rules::Match::Unknown) {
                            return refuse(QStringLiteral("can't tell whether %1 matches; apply it by hand")
                                              .arg(effecthandlers::nameOf(permanent)));
                        }
                        if (m == rules::Match::Yes) {
                            cards.append(permanent);
                        }
                    }
                }
            } else if (forRemember && spec.remembersTriggered) {
                // The spell the SpellCast trigger was about, while it is still on the stack.
                Server_Card *spell =
                    ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEventSpell() : nullptr;
                if (!spell && ctx.spell && ctx.spell->isOfferedTrigger() &&
                    ctx.spell->getOfferedEvent().newCardZoneChanges >= 0) {
                    // A dies trigger: the card it is about, as the object it became (CR 400.7). Planning runs before
                    // any link applies, so it is still in the graveyard it died to (the chain's earlier link moves it
                    // to exile when it runs) or already one move on. Which zone it ends in is judged when the effect
                    // applies, by the zones the effect watches (ForgetOnMoved$): a card that never reached exile is
                    // not remembered.
                    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
                    auto *moved = static_cast<Server_Card *>(event.newCard.data());
                    const int sinceDeath = moved ? moved->getZoneChanges() - event.newCardZoneChanges : -1;
                    if (!moved || !moved->getZone() || sinceDeath < 0 || sinceDeath > 1) {
                        return {};
                    }
                    cards.append(moved);
                } else {
                    if (!spell || !spell->getZone() ||
                        spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                        return QStringLiteral(
                            "the spell this effect remembers is no longer on the stack; apply it by hand");
                    }
                    cards.append(spell);
                }
            } else if (forRemember && spec.remembersTriggeredAttacker) {
                // The creature the attack trigger was about, while it is still on the battlefield.
                Server_Card *attacker =
                    ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().attackerPtr() : nullptr;
                if (!attacker || !attacker->getZone() ||
                    attacker->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                      {}, link.api,
                                      QStringLiteral("param:Effect.RememberObjects.TriggeredAttackerLKICopy"),
                                      QStringLiteral("resolve"));
                    return QStringLiteral(
                        "the attacker this effect remembers is not known or has left the battlefield; "
                        "apply it by hand");
                }
                cards.append(attacker);
            } else if (form == QLatin1String("Self")) {
                Server_Card *self = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
                // KW-EPIC: a resolving spell remembers itself (the upkeep copy reads it after it has left the stack).
                const bool resolvingSpell = self && self == ctx.spell && !self->isOfferedTrigger() &&
                                            !self->isOfferedAbility() && self->getZone() &&
                                            self->getZone()->getName() == QLatin1String(ZoneNames::STACK);
                if (!selfInPlace(self) && !resolvingSpell) {
                    return QStringLiteral(
                        "the permanent this effect remembers has left the battlefield; apply it by hand");
                }
                cards.append(self);
            } else if (form == QLatin1String("ChosenCard")) {
                // The card a ChooseCard link of this resolve picked; a choice of an earlier resolve is not this one's.
                if (!ctx.remembered || !ctx.remembered->chosenProduced) {
                    return QStringLiteral("no card was chosen for this effect to remember; apply it by hand");
                }
                cards = ctx.remembered->chosen;
            } else if (form == QLatin1String("Imprinted")) {
                // What the links before this one imprinted, beside what the source already had.
                if (ctx.sourcePermanent) {
                    cards = ctx.sourcePermanent->getImprintedCards();
                }
                if (ctx.remembered) {
                    for (Server_Card *card : ctx.remembered->imprinted) {
                        if (!cards.contains(card)) {
                            cards.append(card);
                        }
                    }
                }
            } else if (defined.kind == rules::DefinedSpec::Remembered && defined.selector.source.isEmpty()) {
                // Remembered, RememberedCard: what an earlier link of this resolve remembered
                if (forRemember && ctx.remembered && ctx.remembered->conjured) {
                    lateSource = ctx.remembered->conjured; // the drafted card is made when the plan runs
                } else if (!ctx.remembered || !ctx.remembered->produced) {
                    return QStringLiteral(
                        "this effect uses cards remembered by another effect, which the server doesn't keep; "
                        "apply it by hand");
                } else {
                    cards = ctx.remembered->cards;
                }
            } else {
                // Any other Defined form the effect may remember (a filtered target or remembered list, the event's
                // card, the attached host...): the shared Defined reader names the cards, and refuses what it can't
                // read instead of taking some other link's remembered set.
                QList<EffectTarget> named;
                const QString reason = definedresolver::resolveCardsAnywhere(defined, ctx, named);
                if (!reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : named) {
                    if (each.card) {
                        cards.append(each.card);
                    }
                }
            }
            return {};
        };
        QList<Server_Card *> cards;
        QList<Server_Card *> imprintCards;
        for (const QString &part : cardForms) {
            if (const QString error = gather(part, true, cards); !error.isEmpty()) {
                return error;
            }
        }
        if (!imprintForm.isEmpty()) {
            if (const QString error = gather(imprintForm, false, imprintCards); !error.isEmpty()) {
                return error;
            }
        }
        // `Targeted & TargetedOwner` read by a name-sharing cast bar (Reflector Mage): the target moves (a token ceases
        // to exist) when the chain applies, so only its last-known name is kept. plan() runs for every link before any
        // step applies (server_card_effects.cpp builds `steps` first), so the card is still in place and the pointer
        // valid here; the name is copied and no card pointer is held. `entry.remembers` stays true on purpose: the
        // cast-restriction reader (server_cast_restrictions.cpp) only reads rememberedNames when it is set, and the
        // empty card list means no live card is ever read.
        if (spec.remembersTargetedNames) {
            if (!ctx.library || cards.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, QStringLiteral("param:Effect.RememberObjects.Targeted:name"),
                                  QStringLiteral("resolve"));
                return QStringLiteral("the name of the card this effect remembers is not known; apply it by hand");
            }
            for (const Server_Card *card : cards) {
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, false);
                if (!facts.nameKnown) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                      {}, link.api, QStringLiteral("param:Effect.RememberObjects.Targeted:name"),
                                      QStringLiteral("resolve"));
                    return QStringLiteral("the name of the card this effect remembers is not known; apply it by hand");
                }
                if (!entry.rememberedNames.contains(facts.name)) {
                    entry.rememberedNames.append(facts.name);
                }
            }
            cards.clear();
        }
        entry.remembers = !cardForms.isEmpty();
        entry.forgetCounter = spec.forgetCounter;
        entry.forgetUntapped = spec.untilTargetedUntaps;
        entry.forgetOnPhasedIn = spec.forgetOnPhasedIn;
        entry.phaseInTapped = spec.phaseInTapped;
        // EFFECT-REMEMBERED: a "when it leaves" trigger must still see the card after it moved, so the set is not
        // pruned; the zone-change count keeps a card that came back from counting.
        entry.exileOnMoved = !spec.watchesEffectSource &&
                             ((!spec.exileOnMoved.isEmpty() && !spec.watchesLeaving) || spec.endsWhenRememberedLeave);
        // CE6: an end trigger on `IsImprinted` cards leaving the battlefield: the imprinted set is watched too.
        entry.exileOnImprintedMoved = spec.endsWhenImprintedLeave;
        entry.forgetOnMoved = !spec.forgetOnMoved.isEmpty() && !spec.watchesLeaving && !spec.watchesEffectSource;
        QString moved = !spec.exileOnMoved.isEmpty() ? spec.exileOnMoved : spec.forgetOnMoved;
        if (moved.isEmpty() && (spec.endsWhenRememberedLeave || spec.endsWhenImprintedLeave)) {
            moved = QStringLiteral("Battlefield");
        }
        const QStringList zones = zoneNamesOf(moved);
        auto effect = std::make_shared<EffectStaticEffect>(ctx.game, entry, cards, zones);
        // A host that is gone by now (a token copy that ceased to exist) imprints nothing: no later trigger of it can
        // end the permission, which is what Forge's imprint on a vanished card amounts to.
        if (spec.imprintOnHost && ctx.sourcePermanent) {
            effect->setImprintHost(ctx.sourcePermanent);
        }
        effect->setStackable(spec.stackable);
        armEndStep(effect);
        effect->setImprinted(imprintCards);
        effect->setMayPlay(ctx.library, mayPlay);
        effect->setLateCards(lateSource);
        effect->setCastKeywords(castKeywords);
        effect->setEmblemCard(emblemName, emblemText);
        out.effects.append(effect);
        // One further entry per further owner (remembered players only; checked above): each is its own effect, so
        // undo takes all.
        for (int i = 1; i < owners.size(); ++i) {
            EffectStatic other = entry;
            other.controllerId = owners[i]->getPlayerId();
            applyDuration(other);
            auto more = std::make_shared<EffectStaticEffect>(ctx.game, other, cards, zones);
            more->setStackable(spec.stackable);
            more->setEmblemCard(emblemName, emblemText);
            out.effects.append(more);
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // an effect that already ended with the turn leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.value(QStringLiteral("ended")).toBool()) {
            // STATIC-ENDS: the effect exiled itself; it comes back where it was, with its id and what it remembered.
            auto entry = step.data.value(QStringLiteral("endedEntry")).value<EffectStatic>();
            if (!game->lapsedSince(entry,
                                   step.data.value(QStringLiteral("endedMoment"), game->effectsNextMoment()).toInt())) {
                game->insertEffectStaticAt(step.data.value(QStringLiteral("endedIndex")).toInt(), entry);
            }
            return;
        }
        if (step.data.contains(QStringLiteral("endStepDutyCard"))) {
            game->removeEndStepDuty(step.data.value(QStringLiteral("endStepDutyPlayer")).toInt(),
                                    step.data.value(QStringLiteral("endStepDutyCard")).toInt(),
                                    step.data.value(QStringLiteral("endStepDutySource")).toString());
        }
        if (!step.data.value(QStringLiteral("deduped")).toBool()) {
            game->removeEffectStatic(entryOf(step)); // a deduplicated resolve added nothing to take back
        }
        if (step.data.contains(QStringLiteral("emblemCard"))) {
            auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(step.playerId, nullptr));
            Server_CardZone *command = owner ? owner->getZones().value(ZoneNames::COMMAND) : nullptr;
            Server_CardZone *grave = owner ? owner->getZones().value(ZoneNames::GRAVE) : nullptr;
            const int shownId = step.data.value(QStringLiteral("emblemCard")).toInt();
            for (Server_Card *card : command ? command->getCards() : QList<Server_Card *>()) {
                if (card && card->getId() == shownId && grave) {
                    effectsupport::moveCards(ges, owner, command, {card}, grave, 0); // a token: it just ceases
                    break;
                }
            }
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

const QString kFlashbackFamily = QStringLiteral("FlashbackGrant");

/// GRAVEYARD-KEYWORDS: the `Escape:`, `Unearth:`, `Harmonize` or `Jump-start` keyword a `PumpZone$ Graveyard` Pump
/// grants, as written (`CardManaCost` included), or empty. The same form graveyardKeywordPump in
/// rules/script_support.cpp accepts.
QString graveyardKeywordOf(const rules::ScriptAbility &link)
{
    if ((link.api != QLatin1String("Pump") && link.api != QLatin1String("PumpAll")) ||
        link.param(QStringLiteral("PumpZone")).trimmed() != QLatin1String("Graveyard")) {
        return {};
    }
    if (link.has(QStringLiteral("ValidTgts")) &&
        link.param(QStringLiteral("TgtZone")).trimmed() != QLatin1String("Graveyard")) {
        return {};
    }
    const QString duration = link.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("EOT") && duration != QLatin1String("EndOfTurn") &&
        duration != QLatin1String("UntilEndOfTurn")) {
        return {};
    }
    const QString keyword = link.param(QStringLiteral("KW")).trimmed();
    QString text = keyword;
    text.replace(QLatin1String("CardManaCost"), QLatin1String("1")); // the card's own cost, substituted when read
    if (text == QLatin1String("Harmonize")) {
        text = QStringLiteral("Harmonize:1"); // a bare Harmonize is priced with the card's own cost
    }
    if (const int colon = text.indexOf(QLatin1Char(':'));
        colon > 0 && !rules::graveyardKeywordAbility(text.left(colon), text.mid(colon + 1).trimmed()).isEmpty()) {
        return keyword; // Embalm / Encore: offered as an activated ability from the graveyard
    }
    const rules::AltCastSpec spec = rules::AltCastSpec::parse(text);
    if ((spec.kind != rules::AltCastSpec::Escape && spec.kind != rules::AltCastSpec::Unearth &&
         spec.kind != rules::AltCastSpec::Harmonize && spec.kind != rules::AltCastSpec::JumpStart) ||
        !spec.isSupported()) {
        return {};
    }
    return keyword;
}

/// FLASHBACK-GRANT: the cards in the graveyards that @p link's ValidCards$ takes, as they are now. @p unknown is set
/// when one can't be judged.
QList<Server_Card *> flashbackCards(const rules::ScriptAbility &link,
                                    const QList<Server_Player *> &players,
                                    const rules::CardScriptLibrary &library,
                                    const Server_Player *caster,
                                    const Server_Card *source,
                                    bool &unknown)
{
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(link.param(QStringLiteral("ValidCards")).trimmed());
    QList<Server_Card *> out;
    for (Server_Player *owner : players) {
        const Server_CardZone *yard = owner->getZones().value(ZoneNames::GRAVE, nullptr);
        for (Server_Card *card : yard ? yard->getCards() : QList<Server_Card *>()) {
            const bool yours = owner == caster;
            rules::CardFacts facts = serverrules::factsOf(library, card, yours, card == source, false, source);
            facts.ownerKnown = true; // in a graveyard "YouCtrl" and "YouOwn" both mean the owner
            facts.youOwn = yours;
            facts.offBattlefield = true;
            const rules::Match match = selector.matches(facts);
            unknown = unknown || match == rules::Match::Unknown;
            if (match == rules::Match::Yes) {
                out.append(card);
            }
        }
    }
    return out;
}

class FlashbackGrantEffect : public PlannedEffect
{
public:
    FlashbackGrantEffect(const EffectPlanContext &ctx,
                         const QList<EffectTarget> &named,
                         const rules::ScriptAbility &_link,
                         const Server_Card *_source)
        : game(ctx.game), players(ctx.players), library(ctx.library), caster(ctx.caster), link(_link), source(_source)
    {
        for (const EffectTarget &target : named) {
            if (target.card) {
                targets.append({target.card, target.card->getZoneChanges()});
            }
        }
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<Server_Card *> cards;
        if (link.api == QLatin1String("PumpAll")) {
            bool unknown = false;
            cards = flashbackCards(link, players, *library, caster, source, unknown);
        } else {
            for (const auto &[card, zoneChanges] : targets) {
                if (card->getZoneChanges() == zoneChanges) {
                    cards.append(card);
                }
            }
        }
        QStringList keys;
        QStringList keywordIds;
        // GRAVEYARD-KEYWORDS: Escape or Unearth granted to the cards; empty for a Flashback pump.
        const QString graveyardKeyword = graveyardKeywordOf(link);
        for (Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            if (!zone || zone->getName() != QLatin1String(ZoneNames::GRAVE) || card->getFaceDown()) {
                continue;
            }
            if (!graveyardKeyword.isEmpty()) {
                // Kept as a cast keyword, which outlives the card leaving the graveyard: the spell cast from there
                // is priced from it (grantedGraveyardKeywordsOf) and the unearth activation reads it in the
                // graveyard. It ends with the turn, and a card that left and came back is a new object (CR 400.7).
                serverrules::CastKeyword grant;
                grant.playerId = caster->getPlayerId();
                grant.zone = zone->getName();
                grant.card = card;
                grant.zoneChanges = card->getZoneChanges();
                grant.epoch = game->getTurnHistoryEpoch();
                grant.keyword = graveyardKeyword;
                keywordIds.append(QString::number(game->getPlayBook().addCastKeyword(grant)));
                continue;
            }
            // FLASHBACK-GRANT: a `Flashback:<plain mana>` prices the cast instead of the card's own cost; a bare
            // Flashback uses the card's mana cost (CR 118.6: no payable mana cost -> not offered; split cards in the
            // graveyard check either half via canFlashbackForManaCost).
            const QString keyword = link.param(QStringLiteral("KW")).trimmed();
            const QString altCost =
                keyword.startsWith(QLatin1String("Flashback:")) ? keyword.mid(10).trimmed() : QString();
            if (altCost.isEmpty() && !serverrules::canFlashbackForManaCost(*library, card)) {
                continue;
            }
            serverrules::PlayPermission g;
            g.playerId = zone->getPlayer()->getPlayerId();
            g.cardPlayerId = g.playerId;
            g.zone = zone->getName();
            g.cardId = card->getId();
            g.sourcePlayerId = caster->getPlayerId();
            g.sourceCardId = source ? source->getId() : -1;
            g.duration = serverrules::PlayDuration::ThisTurn;
            g.epoch = game->getTurnHistoryEpoch();
            g.exileAfter = true;
            g.altManaCost = altCost;
            g.card = card;
            g.cardZoneChanges = card->getZoneChanges();
            const QString key = grantKey(g);
            bool had = false; // the same source gave it the same card earlier this turn: that grant isn't this one's
            for (const serverrules::PlayPermission &existing : game->getPlayBook().all()) {
                had = had || (grantKey(existing) == key && existing.epoch == g.epoch && existing.exileAfter);
            }
            if (!had) {
                game->getPlayBook().add(g);
                keys.append(key);
            }
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFlashbackFamily;
        step.playerId = caster->getPlayerId();
        step.data.insert(QStringLiteral("grants"), keys.join(QLatin1Char(';')));
        step.data.insert(QStringLiteral("castKeywords"), keywordIds.join(QLatin1Char(',')));
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<Server_Player *> players;
    const rules::CardScriptLibrary *library;
    Server_Player *caster;
    rules::ScriptAbility link;
    const Server_Card *source;
    QList<QPair<Server_Card *, int>> targets;
};

/// FLASHBACK-GRANT: `PumpZone$ Graveyard | KW$ Flashback` on a Pump (its targets) or a PumpAll (every matching card):
/// the cards may be cast from their graveyard this turn, and the spell is exiled afterwards.
/// GRAVEYARD-KEYWORDS: the same pump with `KW$ Escape:...` or `KW$ Unearth:...` keeps that keyword where
/// grantedGraveyardKeywordsOf reads it (the play book's cast keywords), so the card may be cast or unearthed.
class FlashbackGrantHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFlashbackFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Pump"), QStringLiteral("PumpAll")};
    }

    bool handles(const rules::ScriptAbility &link) const override
    {
        return rules::isFlashbackPump(link) || !graveyardKeywordOf(link).isEmpty();
    }

    /// Every other pump keeps the built-in targeting (no list of its own).
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return handles(link) ? QStringList{QString::fromLatin1(ZoneNames::GRAVE)} : QStringList();
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster || !ctx.library) {
            return QStringLiteral("nobody controls this effect; apply it by hand");
        }
        const Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        QList<EffectTarget> named;
        if (link.api == QLatin1String("PumpAll")) {
            bool unknown = false;
            flashbackCards(link, ctx.players, *ctx.library, ctx.caster, source, unknown);
            if (unknown) {
                return QStringLiteral("which graveyard cards gain flashback is not known; apply it by hand");
            }
        } else if (!link.has(QStringLiteral("ValidTgts"))) {
            // A1: `Defined$` Self / Targeted / Remembered / TriggeredCard, the forms the parser accepts.
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")));
            using Kind = rules::DefinedSpec::Kind;
            QString reason;
            if (!link.has(QStringLiteral("Defined")) ||
                (defined.kind != Kind::Self && defined.kind != Kind::Targeted && defined.kind != Kind::Remembered &&
                 defined.kind != Kind::Triggered)) {
                reason = QStringLiteral("this effect names a card the server can't find; apply it by hand");
            } else {
                reason = definedresolver::resolveCards(defined, ctx, ZoneNames::GRAVE, named);
            }
            if (!reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, reason, QStringLiteral("resolve"));
                return reason;
            }
        } else if (!ctx.targeted) {
            return QStringLiteral("this effect needs a target card in a graveyard; apply it by hand");
        } else {
            named = ctx.targets;
        }
        out.effects.append(std::make_shared<FlashbackGrantEffect>(ctx, named, link, source));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // a permission that already ended leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        for (const QString &key :
             step.data.value(QStringLiteral("grants")).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            game->getPlayBook().remove(grantOfKey(key));
        }
        for (const QString &id :
             step.data.value(QStringLiteral("castKeywords")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            game->getPlayBook().removeCastKeyword(id.toInt()); // GRAVEYARD-KEYWORDS: the granted Escape / Unearth
        }
    }
};

} // namespace

// Declared in effect_handler.cpp, which registers it.
namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeFlashbackGrantHandler()
{
    return std::make_shared<FlashbackGrantHandler>();
}
} // namespace effecthandlers

std::shared_ptr<const EffectHandler> effecthandlers::makeEffectStaticHandler()
{
    return std::make_shared<EffectStaticHandler>();
}
