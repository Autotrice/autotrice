#include "../effect_support_card_snapshot.h"
#include "../effect_support_move_verdict.h"
#include "damage_planner.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/link_specs/creature_damage_link_spec.h>

using namespace resolveinternal;

namespace
{

/// CR 122.1c: a shield counter replaces the destruction of its permanent; one counter comes off instead.
class ShieldCounterEffect : public PlannedEffect
{
public:
    ShieldCounterEffect(Server_Player *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card) {
            return;
        }
        effecthandlers::removeCounters(ges, controller, table, card, QStringLiteral("shield"), 1, &undoSteps);
    }

private:
    Server_Player *controller;
    Server_Card *card;
};

} // namespace

namespace resolveinternal
{

/// The card's toughness, read from the P/T the players see, else the script's base toughness. Returns
/// false when it can't be known (a `*` toughness, or a token without P/T).
bool toughnessOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &toughness)
{
    const QString pt = card->getPT();
    if (!pt.isEmpty()) {
        const int slash = pt.indexOf(QLatin1Char('/'));
        bool ok = false;
        toughness = slash < 0 ? 0 : pt.mid(slash + 1).trimmed().toInt(&ok);
        return ok;
    }
    if (card->getFaceDown()) {
        toughness = 2;
        return true;
    }
    int power = 0;
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face || !face->basePowerToughness(power, toughness)) {
        return false;
    }
    serverrules::applyCopyPt(card, power, toughness); // ETB-CLONE-MODS
    return true;
}

/// The card's own script has an ability that regenerates it.
bool hasRegenerate(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *face = card->getFaceDown() ? nullptr : faceOf(library, card);
    for (const rules::ScriptAbility &a : face ? face->abilities : QList<rules::ScriptAbility>()) {
        if (a.api == QLatin1String("Regenerate")) {
            return true;
        }
    }
    return false;
}

} // namespace resolveinternal

namespace
{

/// The card's own script replaces its destruction with a regeneration (`Event$ Destroy | ValidCard$ Card.Self |
/// Regeneration$ True`, read as ReplacementSpec::SelfRegeneration): it regenerates without spending a shield.
bool hasSelfRegeneration(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *face = card->getFaceDown() ? nullptr : faceOf(library, card);
    return face && rules::ReplacementSpec::hasSelfRegeneration(*face);
}

/// `Mode$ CantRegenerate` statics: whether a face-up permanent's static covers @p card, so a shield on it is not used.
/// Each ValidCard$ is judged from the static's source (`Self`, `Other`, `YouCtrl`); a gated static counts only while
/// its condition holds. A part the server can't read never covers (the support check keeps such a card manual).
bool cantBeRegenerated(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Player *cardController,
                       const Server_Card *card)
{
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const auto covers = [&](const rules::ScriptAbility &line, const rules::CardFace *face, Server_Player *controller,
                            const Server_Card *source, const serverrules::EffectStaticSource *effect = nullptr) {
        const rules::CantRegenerateStatic spec = rules::CantRegenerateStatic::parse(line);
        if (!spec.isSupported()) {
            return false;
        }
        if (spec.hasCard) {
            rules::CardFacts facts = serverrules::factsOf(library, card, cardController && cardController == controller,
                                                          card == source, source->getParentCard() == card, source);
            if (effect) {
                serverrules::markRemembered(facts, *effect, card); // `Card.IsRemembered`: the Effect's held set
            }
            if (spec.card.matches(facts) != rules::Match::Yes) {
                return false;
            }
        }
        if (spec.condition.conditional) {
            rules::BoardView board = serverrules::buildBoard(players, library, controller, source,
                                                             serverrules::anyTypeChangingStatic(players, library));
            board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
            if (spec.condition.evaluate(spec.condition.measure(board, face->svars)) != rules::Match::Yes) {
                return false;
            }
        }
        return true;
    };
    // AG2: an Animate's `staticAbilities$` can give a permanent a CantRegenerate line; its SVars are the grantor's.
    const StaticGrants grantedStatics(game, library, false, true);
    for (Server_Player *controller : players) {
        for (const Server_Card *source : serverrules::permanentsOf(controller)) {
            const rules::CardFace *face = (source->getFaceDown() || !serverrules::exists(source))
                                              ? nullptr
                                              : serverrules::faceOf(library, source);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : face->statics) {
                if (covers(line, face, controller, source)) {
                    return true;
                }
            }
            if (!grantedStatics.empty()) {
                for (const GrantedStatic &granted : grantedStatics.of(source)) {
                    if (!granted.uncertain && covers(granted.ability, granted.face, controller, source)) {
                        return true;
                    }
                }
            }
        }
    }
    // A running `DB$ Effect` hosting `Mode$ CantRegenerate` ("that creature can't be regenerated this turn"): its
    // source card may be anywhere, and its remembered set is what `Card.IsRemembered` reads.
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        if (effect.ability.api != QLatin1String("CantRegenerate") || !effect.controller || !effect.face ||
            !effect.card) {
            continue;
        }
        if (covers(effect.ability, effect.face, effect.controller, effect.card, &effect)) {
            return true;
        }
    }
    return false;
}

/// Whether a regeneration shield (MASS-S5) or the card's own "if it would be destroyed, regenerate it" replacement
/// would replace the destruction of @p card on @p controller's battlefield, with no CantRegenerate static covering it.
bool wouldRegenerate(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Server_Player *controller,
                     const Server_Card *card)
{
    if (!controller) {
        return false;
    }
    const bool shield = game->regenShieldsOf(controller->getPlayerId(), card->getId()) > 0;
    return (shield || hasSelfRegeneration(library, card)) && !cantBeRegenerated(game, library, controller, card);
}

} // namespace

namespace resolveinternal
{

/// Uses up one regeneration shield on @p card (or the card's own intrinsic regeneration replacement): it is tapped
/// and its damage healed instead of being destroyed. The undo step records the damage and tapped state it had, and
/// the shield, so an undo puts all three back.
void regenerateCard(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    Server_Player *controller,
                    Server_Card *card,
                    ResolveRecord &record,
                    GameEventStorage &ges,
                    int noticePlayerId)
{
    const int playerId = controller->getPlayerId();
    // A card whose own script regenerates it uses no shield buff: one it holds stays for a later destruction.
    const bool intrinsic = hasSelfRegeneration(library, card);
    EndOfTurnBuff shield;
    bool found = false;
    if (!intrinsic) {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.regenShield && buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
                shield = buff;
                found = true;
                break;
            }
        }
        if (!found) {
            return;
        }
        game->removeEotBuffs({shield});
    }
    // REGEN-THIS-TURN: the shield was used (or the card regenerates itself), so this permanent regenerated once more
    // this turn. The resolve's history snapshot puts it back if the resolve is undone.
    game->noteRegenerated(qMakePair(card->getSerial(), card->getZoneChanges()));
    ResolveUndoStep undoStep = effecthandlers::handlerStep(QStringLiteral("Regenerate"), playerId, card->getId());
    undoStep.tappedBefore = card->getTapped();
    undoStep.delta = card->getDamage();
    if (found) {
        undoStep.addedBuffs = {shield};
    }
    undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("consume"));
    // Undo finds this object by its stable serial, not a slot; a card that regenerates itself has no shield to name it.
    undoStep.data.insert(QStringLiteral("card"), QVariant::fromValue(QPointer<QObject>(card)));
    undoStep.data.insert(QStringLiteral("cardSerial"), static_cast<qulonglong>(card->getSerial()));
    undoStep.data.insert(QStringLiteral("zoneChanges"), card->getZoneChanges());
    // Rule 701.19a: a regenerated creature is removed from combat. The whole combat is kept for the undo.
    if (game->getCombat().isActive()) {
        undoStep.combatBefore = std::make_shared<CombatState>(game->getCombat());
        undoStep.data.insert(QStringLiteral("combat"), true);
        undoStep.data.insert(QStringLiteral("wasAttacking"), card->getAttacking());
        combat::cardLeft(game, ges, playerId, card->getId());
        if (card->getAttacking()) {
            controller->setCardAttrHelper(ges, playerId, ZoneNames::TABLE, card->getId(), AttrAttacking,
                                          QStringLiteral("0"));
        }
    }
    if (!card->getTapped()) {
        mutators::setCardTapped(controller, ges, card->getId(), true, false);
    }
    if (card->getDamage() > 0) {
        mutators::setCardDamage(controller, ges, card->getId(), 0);
    }
    record.steps.append(undoStep);
    // t8-488: the shield's `RegenerationAbility$` follow-up is queued, not run here: a destroy-all may regenerate
    // several creatures, and each follow-up runs once the destroy finished (drained after the steps).
    if (found && !shield.regenFollowUpSvar.isEmpty()) {
        RegenFollowUp followUp;
        followUp.playerId = playerId;
        followUp.cardId = card->getId();
        followUp.casterId = shield.regenFollowUpCasterId;
        followUp.sourceCard = shield.regenFollowUpSource;
        followUp.sourceName = shield.sourceName;
        followUp.face = shield.regenFollowUpFace;
        followUp.svar = shield.regenFollowUpSvar;
        record.regenFollowUps.append(followUp);
    }
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::REGENERATED);
    notice.set_card_id(card->getId());
    notice.set_card_name(nameOf(card).toStdString());
    notice.set_value(undoStep.delta);
    ges.enqueueGameEvent(notice, noticePlayerId);
}

/// Runs the `RegenerationAbility$` follow-ups queued while the steps of one resolve ran. Each is a chain of its own,
/// run after the destroy (or damage deal) finished: the regenerated permanent is its `ReplacedCard` (rewritten to
/// `Remembered`, as a replacement body does) and its controller is `ReplacedPlayer`. Undo steps go to the same
/// record, so the resolve still undoes as one unit.
void runRegenFollowUps(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       ResolveRecord &record,
                       GameEventStorage &ges)
{
    if (record.regenFollowUps.isEmpty()) {
        return;
    }
    const QList<RegenFollowUp> queued = record.regenFollowUps;
    record.regenFollowUps.clear();
    const QList<Server_Player *> players = livePlayers(game);
    for (const RegenFollowUp &followUp : queued) {
        Server_Player *controller = nullptr;
        Server_Player *caster = nullptr;
        for (Server_Player *player : players) {
            if (player->getPlayerId() == followUp.playerId) {
                controller = player;
            }
            if (player->getPlayerId() == followUp.casterId) {
                caster = player;
            }
        }
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(followUp.cardId) : nullptr;
        if (!caster || !card) {
            continue;
        }
        const rules::CardScriptLibrary::Lookup lookup = library.find(followUp.sourceName);
        if (!lookup) {
            continue;
        }
        const rules::CardFace *face =
            lookup.face >= 0 ? &lookup.script->faces[lookup.face] : &lookup.script->faces.first();
        for (const rules::CardFace &each : lookup.script->faces) {
            if (!followUp.face.isEmpty() && each.name == followUp.face) {
                face = &each;
                break;
            }
        }
        Server_Card *source = nullptr;
        if (auto *object = qobject_cast<Server_Card *>(followUp.sourceCard.data())) {
            source = serverrules::findCardByObject(game, object);
        }
        if (!source && !followUp.sourceName.isEmpty()) {
            // The card may have moved zones (a new object): any copy of the same card holds the same script.
            for (Server_Player *player : players) {
                for (Server_CardZone *zone : player->getZones()) {
                    const QList<Server_Card *> cards = zone->getCards();
                    const auto it = std::find_if(cards.cbegin(), cards.cend(), [&](const Server_Card *each) {
                        return each->getName() == followUp.sourceName;
                    });
                    if (it != cards.cend()) {
                        source = *it;
                        break;
                    }
                }
                if (source) {
                    break;
                }
            }
        }
        RememberedCards remembered;
        remembered.produced = true;
        remembered.cards = {card};
        QString next = followUp.svar;
        QSet<QString> ran;
        while (!next.isEmpty() && !ran.contains(next)) {
            ran.insert(next);
            QString text = rules::replacementBodyText(face->svars.value(next));
            const rules::ScriptAbility link = rules::ScriptAbility::parse(text);
            const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
            if (!handler) {
                break;
            }
            EffectPlanContext ctx;
            ctx.game = game;
            ctx.caster = caster;
            ctx.library = &library;
            // The source reads its own SVars (the follow-up may name more of them); a card that left is still found.
            ctx.spell = source ? source : card;
            ctx.sourcePermanent = card;
            ctx.svars = &face->svars;
            ctx.players = players;
            ctx.remembered = &remembered;
            ctx.targeted = true;
            ctx.targetCard = card;
            ctx.targetController = controller;
            ctx.targetZone = ZoneNames::TABLE;
            ctx.parentTargets = {{nullptr, card, controller}};
            ctx.targets = ctx.parentTargets;
            ctx.chainTargets = ctx.parentTargets;
            ctx.definedPlayers = [caster](const QString &) { return QList<Server_Player *>{caster}; };
            EffectPlan plan;
            const QString reason = handler->plan(link, ctx, plan);
            if (!reason.isEmpty()) {
                // The support check accepted the script; a refusal here is a card the server can't finish.
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), followUp.sourceName, {}, link.api,
                                       reason, QStringLiteral("resolve"));
                break;
            }
            for (const auto &effect : plan.effects) {
                effect->execute(ges, record.steps);
            }
            next = rules::CreatureDamageLinkSpec(link).subAbility().trimmed();
        }
    }
}

} // namespace resolveinternal

namespace
{

/// Whether @p aura is an Aura whose own replacement sacrifices it instead of destroying what it enchants (Crackling
/// Emergence, Harmonious Emergence: ReplacementSpec::EnchantedDestroySacrificeLine).
bool sacrificesInsteadOfDestroy(const rules::CardScriptLibrary &library, const Server_Card *aura)
{
    const rules::CardFace *face = aura->getFaceDown() ? nullptr : serverrules::faceOf(library, aura);
    return face && rules::ReplacementSpec::hasEnchantedDestroySacrifice(*face);
}

/// The Auras with Umbra armor attached to @p card (CR 702.89a). Read through combatKeywordsOf, so a granted or
/// removed keyword counts as it does in combat.
QList<Server_Card *> umbraArmorAuras(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QList<Server_Card *> auras;
    for (Server_Card *attached : card->getAttachedCards()) {
        if (attached->getZone() && attached->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
            (combatKeywordsOf(library, attached).contains(QStringLiteral("Umbra armor")) ||
             sacrificesInsteadOfDestroy(library, attached))) {
            auras.append(attached);
        }
    }
    return auras;
}

} // namespace

namespace resolveinternal
{

/// Reads every replacement that would save @p card from destruction. @p allowRegenerate is false for a destruction
/// that says "can't be regenerated": that stops regeneration only, never Umbra armor. @p byEffect is false for lethal
/// damage and deathtouch: a shield counter only replaces destruction by an effect (CR 122.1c).
DestructionSave destructionSave(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Player *controller,
                                const Server_Card *card,
                                bool allowRegenerate,
                                bool byEffect)
{
    DestructionSave save;
    const QList<Server_Card *> umbras = umbraArmorAuras(library, card);
    const bool regenerate = allowRegenerate && wouldRegenerate(game, library, controller, card);
    const bool shielded = byEffect && damageplanner::EventShieldCounters::held(game, card);
    if (umbras.size() + (regenerate ? 1 : 0) + (shielded ? 1 : 0) > 1) {
        save.kind = DestructionSave::Ambiguous;
        save.reason =
            QStringLiteral("%1 has more than one replacement that would save it; choose one by hand").arg(nameOf(card));
        return save;
    }
    if (!umbras.isEmpty()) {
        save.kind = DestructionSave::Umbra;
        save.umbra = umbras.first();
        save.sacrifice = sacrificesInsteadOfDestroy(library, save.umbra);
        return save;
    }
    if (shielded) {
        save.kind = DestructionSave::Shield;
    } else if (regenerate) {
        save.kind = DestructionSave::Regenerate;
    }
    return save;
}

DestroyKeywords destroyKeywordsOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    // Only a doubt about Indestructible itself matters: one about flying doesn't change what a destroy does.
    const QString indestructible = QStringLiteral("Indestructible");
    QStringList uncertain;
    const QStringList keywords = combatKeywordsOf(library, card, nullptr, &uncertain);
    if (uncertain.contains(indestructible)) {
        return DestroyKeywords::Unknown;
    }
    return keywords.contains(indestructible) ? DestroyKeywords::Indestructible : DestroyKeywords::Destructible;
}

DestructionSave destroyOutcome(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Player *controller,
                               const Server_Card *card,
                               bool allowRegenerate)
{
    DestructionSave outcome;
    switch (destroyKeywordsOf(library, card)) {
        case DestroyKeywords::Indestructible:
            outcome.kind = DestructionSave::Survives;
            return outcome;
        case DestroyKeywords::Unknown:
            outcome.kind = DestructionSave::Unknown;
            outcome.reason =
                QStringLiteral("can't tell whether %1 is indestructible; resolve it by hand").arg(nameOf(card));
            return outcome;
        case DestroyKeywords::Destructible:
            break;
    }
    return destructionSave(game, library, controller, card, allowRegenerate);
}

/// The step that takes the shield counter off @p card in place of its destruction.
Step shieldStep(Server_Card *card, Server_Player *controller)
{
    Step step{Step::Handler, {}, 0};
    step.effect = std::make_shared<ShieldCounterEffect>(controller, card);
    return step;
}

/// The step that plays an Umbra armor save: the Aura in it is destroyed and the damage on the card removed. A null
/// @p aura only removes the damage: the Aura is indestructible, or leaves in the same step as everything else.
Step umbraStep(Server_Card *card, Server_Player *controller, Server_Card *aura, bool sacrifice)
{
    Step step{Step::Umbra, {}, 0};
    step.umbraSacrifice = sacrifice;
    step.card = card;
    step.controller = controller;
    step.umbraAura = aura;
    return step;
}

/// The zone a ChangeZone Destination$ names, or an empty string for zones not resolved yet (a countered spell is never
/// put onto the battlefield, the stack or the command zone here).
QString zoneFor(const QString &destination)
{
    const QString zone = rules::ZoneMoveSpec::serverZoneName(destination);
    if (zone == QLatin1String(ZoneNames::GRAVE) || zone == QLatin1String(ZoneNames::EXILE) ||
        zone == QLatin1String(ZoneNames::HAND) || zone == QLatin1String(ZoneNames::DECK)) {
        return zone;
    }
    return {};
}

/// The one notice for a batch of cards a graveyard redirect sent to @p zone instead: card_id and card_name are
/// the permanent whose replacement did it, zone_name where the cards went, value how many, reason their names.
Event_GameLogNotice
redirectNotice(const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards)
{
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::GRAVEYARD_REDIRECTED);
    notice.set_card_id(redirector->getId());
    notice.set_card_name(nameOf(redirector).toStdString());
    notice.set_zone_name(zone.toStdString());
    notice.set_value(cards.size());
    QStringList names;
    for (const ResolveSnapshotCard &snap : cards) {
        names.append(snap.name);
    }
    notice.set_reason(names.join(QStringLiteral(", ")).toStdString());
    return notice;
}

} // namespace resolveinternal

bool creaturedamage::toughnessOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &toughness)
{
    return ::toughnessOf(library, card, toughness);
}

namespace
{

using DyingMap = QMap<std::pair<Server_Player *, Server_Player *>, QList<Server_Card *>>;

/// Dying creatures grouped by where they go: the graveyard, or (a graveyard redirect) another zone.
struct DyingGroups
{
    DyingMap graveyard;
    struct Redirected
    {
        const Server_Card *redirector = nullptr;
        DyingMap cards;
        /// S2a1: the follow-up links of the Moved replacement that sent these cards elsewhere (one per card).
        QList<std::shared_ptr<PlannedEffect>> followUps;
    };
    QMap<std::pair<QString, int>, Redirected> redirected;
};

/// Decides where a dying @p card (on @p controller's battlefield) goes. Returns the reason it can't be moved
/// automatically, or an empty string once it is in @p groups.
QString planDying(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  const QList<Server_Player *> &players,
                  Server_Card *card,
                  Server_Player *controller,
                  DyingGroups &groups)
{
    Server_Player *owner = nullptr;
    QString reason = findOwner(game, card, controller, owner);
    QList<std::shared_ptr<PlannedEffect>> followUp;
    const effectsupport::MoveFollowUpPlanner planFollowUp = [&](const effectsupport::MoveFollowUp &body) {
        return effecthandlers::planMoveBodyFollowUp(game, library, players, {}, body, controller, owner, followUp);
    };
    effectsupport::AutomatedMoveOptions moveOptions;
    moveOptions.planFollowUp = planFollowUp;
    const effectsupport::AutomatedMoveResult move =
        effectsupport::automatedMove(library, players, card, controller, owner, QStringLiteral("Battlefield"),
                                     QStringLiteral("Graveyard"), moveOptions);
    const effectsupport::MoveVerdict &verdict = move.verdict;
    if (move.prohibited) {
        return move.refusal;
    }
    if (verdict.blocker) {
        return QStringLiteral("%1 changes where cards go; move it by hand").arg(nameOf(verdict.blocker));
    }
    if (!reason.isEmpty()) {
        return reason;
    }
    if (verdict.redirector) {
        DyingGroups::Redirected &group = groups.redirected[{verdict.zone, verdict.libraryPosition}];
        group.redirector = verdict.redirector;
        group.cards[{controller, owner}].append(card);
        group.followUps.append(followUp);
    } else {
        groups.graveyard[{controller, owner}].append(card);
    }
    return {};
}

/// Moves the planned dying creatures (the graveyard group, then each redirected group) as one LeaveBattlefield undo
/// step appended to @p record, with one notice per redirected group. @p dealt is the damage this resolve marked
/// (undone with the move; null leaves the snapshot's damage alone). @p noticePlayerId is the event's player for those
/// notices. @p destroyed: the creatures are destroyed (lethal damage or deathtouch, CR 704.5g-h), not put into the
/// graveyard for zero toughness (CR 704.5f), so their Dies events are marked for Mode$ Destroyed (#2269).
void moveDying(GameEventStorage &ges,
               ResolveRecord &record,
               const DyingGroups &groups,
               const QMap<const Server_Card *, int> *dealt,
               int noticePlayerId,
               bool destroyed)
{
    QList<std::tuple<QString, int, const DyingMap *, const Server_Card *>> batches;
    batches.append({QString::fromLatin1(ZoneNames::GRAVE), 0, &groups.graveyard, nullptr});
    for (auto it = groups.redirected.cbegin(); it != groups.redirected.cend(); ++it) {
        batches.append({it.key().first, it.key().second, &it.value().cards, it.value().redirector});
    }
    QSet<QPair<int, int>> leavingSet;
    for (const auto &batch : batches) {
        const DyingMap &map = *std::get<2>(batch);
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            for (const Server_Card *permanent : it.value()) {
                leavingSet.insert({it.key().first->getPlayerId(), permanent->getId()});
            }
        }
    }
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::LeaveBattlefield;
    QList<Event_GameLogNotice> notices;
    for (const auto &batch : batches) {
        const QString zone = std::get<0>(batch);
        const int x = std::get<1>(batch);
        const DyingMap &map = *std::get<2>(batch);
        const int groupStart = undoStep.leftBattlefield.size();
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            Server_Player *battlefield = it.key().first;
            Server_Player *owner = it.key().second;
            const int batchStart = undoStep.leftBattlefield.size();
            for (Server_Card *permanent : it.value()) {
                undoStep.leftBattlefield.append(
                    snapshotCard(permanent, battlefield->getPlayerId(), owner->getPlayerId(), zone, x));
                // The damage dealt now is undone with the move; what was marked before comes back.
                if (dealt) {
                    undoStep.leftBattlefield.last().damage =
                        qMax(0, permanent->getDamage() - dealt->value(permanent, 0));
                }
                for (Server_Card *attached : permanent->getAttachedCards()) {
                    if (attached->getZone() && attached->getZone()->getPlayer()) {
                        const int attOwner = attached->getZone()->getPlayer()->getPlayerId();
                        if (!leavingSet.contains({attOwner, attached->getId()})) {
                            undoStep.detachedAttachments.append({attOwner, attached->getId(),
                                                                 battlefield->getPlayerId(), permanent->getId(),
                                                                 attached->isBestowed()});
                        }
                    }
                }
            }
            {
                const Server_Game::DestroyScope destroying(owner->getGame(), destroyed);
                effectsupport::leaveBattlefield(ges, battlefield, owner, it.value(), zone, x);
            }
            for (int k = 0; k < it.value().size(); ++k) {
                ResolveSnapshotCard &snap = undoStep.leftBattlefield[batchStart + k];
                if (!snap.wasToken) {
                    snap.movedCardId = it.value().at(k)->getId();
                }
            }
        }
        if (const Server_Card *redirector = std::get<3>(batch)) {
            notices.append(redirectNotice(redirector, zone, undoStep.leftBattlefield.mid(groupStart)));
        }
    }
    if (!undoStep.leftBattlefield.isEmpty()) {
        record.steps.append(undoStep);
    }
    // S2a1: the links after each redirect's move (their undo steps follow the move's, so undo takes them back first).
    for (auto it = groups.redirected.cbegin(); it != groups.redirected.cend(); ++it) {
        for (const auto &effect : it.value().followUps) {
            effect->execute(ges, record.steps);
            effect->finish();
        }
    }
    for (const Event_GameLogNotice &notice : notices) {
        ges.enqueueGameEvent(notice, noticePlayerId);
    }
}

} // namespace

namespace resolveinternal
{

/// @p sacrifice: @p aura is sacrificed (not destroyed, even if indestructible), @p card keeps its damage and gains
/// indestructible until end of turn (Crackling Emergence). Otherwise:
/// Umbra armor (CR 702.89a): @p aura, an Aura with Umbra armor attached to @p card, is destroyed instead of @p card
/// (null: only the damage is removed, see umbraStep), and all damage marked on @p card is removed. Both are undo steps
/// of @p record, so one undo brings the Aura back and marks the damage again. Returns the reason the Aura could not be
/// moved, or an empty string.
QString umbraSave(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  const QList<Server_Player *> &players,
                  Server_Card *card,
                  Server_Card *aura,
                  bool sacrifice,
                  ResolveRecord &record,
                  GameEventStorage &ges,
                  int noticePlayerId)
{
    if (!card || (aura && !aura->getZone())) {
        return QStringLiteral("the Umbra armor Aura is gone; do it by hand");
    }
    if (aura && (aura->getZone()->getName() != QLatin1String(ZoneNames::TABLE) || aura->getParentCard() != card)) {
        return QStringLiteral("the Umbra armor Aura is no longer attached; do it by hand");
    }
    if (aura && !sacrifice && isIndestructible(library, aura)) {
        aura = nullptr; // "destroy this Aura" does nothing to it, and the permanent is still saved
    }
    auto *auraController = aura ? qobject_cast<Server_Player *>(aura->getZone()->getPlayer()) : nullptr;
    auto *controller = qobject_cast<Server_Player *>(card->getZone() ? card->getZone()->getPlayer() : nullptr);
    if ((aura && !auraController) || !controller) {
        return QStringLiteral("its Umbra armor Aura has no controller to move it; do it by hand");
    }
    // Where the Aura would go is decided first: a replacement the server can't follow changes nothing.
    DyingGroups dying;
    if (aura) {
        if (const QString reason = planDying(game, library, players, aura, auraController, dying); !reason.isEmpty()) {
            return reason;
        }
    }
    if (sacrifice) {
        // The Aura's own replacement: it is sacrificed, not destroyed, and the permanent keeps its damage and gains
        // indestructible until end of turn.
        EndOfTurnBuff grant;
        grant.targetPlayerId = controller->getPlayerId();
        grant.targetCardId = card->getId();
        grant.addKeywords = {QStringLiteral("Indestructible")};
        grant.sourceName = nameOf(aura);
        Step pump{Step::Pump, {}, 0};
        pump.buffs.append(grant);
        resolvearms::executePumpStep(game, pump, record.steps, ges);
    } else if (card->getDamage() > 0) {
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Damage;
        undoStep.playerId = controller->getPlayerId();
        if (mutators::setCardDamage(controller, ges, card->getId(), 0, &undoStep) == Response::RespOk &&
            undoStep.delta != 0) {
            record.steps.append(undoStep);
        }
    }
    moveDying(ges, record, dying, nullptr, noticePlayerId, !sacrifice);
    return {};
}

} // namespace resolveinternal

/// Ogre Enforcer: the creature is destroyed by lethal damage only when one source marked it (the one place that
/// rule's keyword is read). It changes whether lethal damage destroys, not how much damage is lethal (CR 120.6).
bool creaturedamage::needsSingleSourceLethal(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    return combatKeywordsOf(library, card)
        .contains(QStringLiteral("CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a "
                                 "single source is marked on it."));
}

creaturedamage::LethalLeft creaturedamage::lethalLeft(const rules::CardScriptLibrary &library,
                                                      const Server_Card *card,
                                                      bool deathtouchSource,
                                                      int damageAlready,
                                                      int toughnessDelta,
                                                      bool alreadyLethal,
                                                      const rules::CardFacts *facts)
{
    LethalLeft result;
    if (!card) {
        result.status = LethalLeftStatus::Unknown;
        result.reason = QStringLiteral("there is no permanent to judge lethal damage for; resolve it by hand");
        return result;
    }
    if (int counterId = 0; loyaltyCounterOf(library, card, counterId)) {
        result.status = LethalLeftStatus::Known;
        result.left = alreadyLethal ? 0 : qMax(0, card->getCounter(counterId));
        return result;
    }
    int toughness = 0;
    const bool hasKnownToughness = facts && facts->powerKnown;
    if (!hasKnownToughness && !toughnessOf(library, card, toughness)) {
        if (isCreature(library, card)) {
            result.status = LethalLeftStatus::Unknown;
            result.reason = QStringLiteral("the toughness of %1 is not known; resolve it by hand").arg(nameOf(card));
        }
        return result;
    }
    if (hasKnownToughness) {
        toughness = facts->toughness;
    }
    result.status = LethalLeftStatus::Known;
    const int effectiveToughness = toughness + toughnessDelta;
    const int dealt = qMax(0, damageAlready < 0 ? card->getDamage() : damageAlready);
    if (alreadyLethal || effectiveToughness <= 0 || dealt >= effectiveToughness) {
        result.left = 0;
    } else if (deathtouchSource) {
        result.left = 1; // CR 702.2c: any nonzero damage from a deathtouch source is lethal
    } else {
        result.left = effectiveToughness - dealt;
    }
    return result;
}

creaturedamage::LethalVerdict creaturedamage::lethalVerdict(const rules::CardScriptLibrary &library,
                                                            const Server_Card *creature,
                                                            int damage,
                                                            int toughness,
                                                            int largestSingle,
                                                            bool deathtouch,
                                                            int priorDamage,
                                                            const PlannedToughness *planned,
                                                            int *effectiveToughness)
{
    if (planned) {
        if (planned->ptDelta) {
            // A +1/+1 counter or a pump an earlier link of this resolve planned counts.
            int power = 0;
            int plannedToughness = 0;
            planned->ptDelta(creature, power, plannedToughness, true);
            toughness += plannedToughness;
        }
        toughness -= planned->counterLoss;
    }
    if (effectiveToughness) {
        *effectiveToughness = toughness;
    }
    if (deathtouch) {
        return LethalVerdict::Lethal;
    }
    if (damage < toughness) {
        return LethalVerdict::Survives;
    }
    if (needsSingleSourceLethal(library, creature) && largestSingle < toughness) {
        // The earlier damage may be from the same source (double strike), and its source isn't recorded.
        return qMax(0, priorDamage) + largestSingle >= toughness ? LethalVerdict::SourceUnknown
                                                                 : LethalVerdict::SingleSourceShort;
    }
    return LethalVerdict::Lethal;
}

QList<QPair<int, int>> creaturedamage::applyLethal(Server_Game *game,
                                                   const rules::CardScriptLibrary &library,
                                                   const QList<Damaged> &damaged,
                                                   ResolveRecord &record,
                                                   GameEventStorage &ges,
                                                   int noticePlayerId)
{
    // One entry per creature, in the order they were first damaged.
    QList<Damaged> merged;
    QMap<const Server_Card *, int> largestSingle; // the most one damage entry (one source) marked on each creature
    for (const Damaged &d : damaged) {
        if (!d.card || !d.controller) {
            continue;
        }
        largestSingle[d.card] = qMax(largestSingle.value(d.card), d.dealt);
        bool found = false;
        for (Damaged &m : merged) {
            if (m.card == d.card) {
                m.dealt += d.dealt;
                // t8-542: deathtouch damage dealt as -1/-1 counters marks no damage but is still lethal.
                m.deathtouch |= d.deathtouch;
                found = true;
            }
        }
        if (!found) {
            merged.append(d);
        }
    }

    const QList<Server_Player *> players = livePlayers(game);
    struct Flag
    {
        Server_Card *card;
        QString reason;
    };
    QList<Flag> flags;
    DyingGroups dying;
    QSet<const Server_Card *> killed;
    QList<QPair<int, int>> died;
    QList<Damaged> regenerated; // saved by a regeneration shield
    struct UmbraSaved
    {
        Server_Card *card;
        Server_Player *controller;
        Server_Card *aura;
        bool sacrifice;
    };
    QList<UmbraSaved> umbraSaved; // saved by an Aura with Umbra armor
    // #4724: who dies is decided before anything moves, so all of them are judged from one reading of the board.
    std::optional<serverrules::BoardEvalScope> judging;
    judging.emplace(game, library);
    for (const Damaged &m : merged) {
        int toughness = 0;
        const bool known = ::toughnessOf(library, m.card, toughness);
        const LethalVerdict verdict =
            known ? lethalVerdict(library, m.card, m.card->getDamage(), toughness, largestSingle.value(m.card),
                                  m.deathtouch, qMax(0, m.card->getDamage() - m.dealt))
                  : (m.deathtouch ? LethalVerdict::Lethal : LethalVerdict::Survives);
        if (verdict == LethalVerdict::SourceUnknown) {
            // Ogre Enforcer: only one source's damage counts, and damage marked before this action may be from the
            // same source, so that case is left to the players with a notice.
            flags.append({m.card, QStringLiteral("the source of the damage already on it is not known")});
            continue;
        }
        if (verdict == LethalVerdict::SingleSourceShort) {
            continue;
        }
        if (verdict != LethalVerdict::Lethal) {
            if (!known && m.dealt > 0) {
                flags.append({m.card, QStringLiteral("its toughness is not known")});
            }
            continue;
        }
        if (isIndestructible(library, m.card)) {
            flags.append({m.card, QStringLiteral("it is indestructible")});
            continue;
        }
        const DestructionSave save = destructionSave(game, library, m.controller, m.card, true, false);
        if (save.kind == DestructionSave::Ambiguous) {
            flags.append({m.card, save.reason});
            continue;
        }
        if (save.kind == DestructionSave::Regenerate) {
            regenerated.append(m);
            continue;
        }
        if (save.kind == DestructionSave::Umbra) {
            umbraSaved.append({m.card, m.controller, save.umbra, save.sacrifice});
            continue;
        }
        if (hasRegenerate(library, m.card)) {
            flags.append({m.card, QStringLiteral("it can regenerate")});
            continue;
        }
        const QString reason = planDying(game, library, players, m.card, m.controller, dying);
        if (!reason.isEmpty()) {
            flags.append({m.card, reason});
            continue;
        }
        killed.insert(m.card);
        died.append({m.controller->getPlayerId(), m.card->getId()});
    }
    judging.reset();

    QMap<const Server_Card *, int> dealt;
    for (const Damaged &m : merged) {
        dealt[m.card] = m.dealt;
        if (m.dealt > 0 && !killed.contains(m.card)) {
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::Damage;
            undoStep.playerId = m.controller->getPlayerId();
            undoStep.cardId = m.card->getId();
            undoStep.delta = m.dealt;
            record.steps.append(undoStep);
        }
    }

    // The creatures that died leave as one step (the same move as a resolve's lethal pass).
    moveDying(ges, record, dying, &dealt, noticePlayerId, true);
    for (const Damaged &m : regenerated) {
        regenerateCard(game, library, m.controller, m.card, record, ges, noticePlayerId);
    }
    // After the damage undo above, so undo takes the save back first and then the damage.
    for (const UmbraSaved &saved : umbraSaved) {
        if (const QString reason =
                umbraSave(game, library, players, saved.card, saved.aura, saved.sacrifice, record, ges, noticePlayerId);
            !reason.isEmpty()) {
            flags.append({saved.card, reason});
        }
    }
    // t8-488: the shields' follow-ups run once the whole lethal pass finished, not between the creatures.
    runRegenFollowUps(game, library, record, ges);

    for (const Flag &flag : flags) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LETHAL_DAMAGE);
        notice.set_card_id(flag.card->getId());
        notice.set_card_name(nameOf(flag.card).toStdString());
        notice.set_value(flag.card->getDamage());
        notice.set_reason(flag.reason.toStdString());
        ges.enqueueGameEvent(notice, noticePlayerId);
    }
    return died;
}

QList<creaturedamage::ZeroToughnessMove>
creaturedamage::moveZeroToughness(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const QList<QPair<Server_Player *, Server_Card *>> &creatures,
                                  ResolveRecord &record,
                                  GameEventStorage &ges,
                                  int noticePlayerId)
{
    const QList<Server_Player *> players = livePlayers(game);
    QList<ZeroToughnessMove> results;
    DyingGroups dying;
    for (const auto &entry : creatures) {
        Server_Player *controller = entry.first;
        Server_Card *card = entry.second;
        ZeroToughnessMove move;
        move.controllerId = controller->getPlayerId();
        move.cardId = card->getId();
        move.name = nameOf(card);
        const QString reason = planDying(game, library, players, card, controller, dying);
        if (reason.isEmpty()) {
            move.moved = true;
        } else {
            move.reason = reason;
        }
        results.append(move);
    }

    moveDying(ges, record, dying, nullptr, noticePlayerId, false);
    return results;
}

ResolveUndoStep creaturedamage::withoutShuffledAway(const QList<ResolveUndoStep> &steps, int at)
{
    ResolveUndoStep checked = steps.at(at);
    // A later shuffle step restores its library's order first, so cards shuffled into that library are back at the
    // position the move left them before this step's undo reads it.
    QSet<int> restoredLibraries;
    for (int later = at + 1; later < int(steps.size()); ++later) {
        const ResolveUndoStep &laterStep = steps.at(later);
        if (laterStep.kind == ResolveUndoStep::Handler && laterStep.handler == QLatin1String("Shuffle") &&
            laterStep.data.contains(QStringLiteral("order"))) {
            restoredLibraries.insert(laterStep.playerId);
        }
    }
    checked.leftBattlefield.removeIf([&](const ResolveSnapshotCard &snap) {
        return snap.destinationZone == QLatin1String(ZoneNames::DECK) && restoredLibraries.contains(snap.ownerId);
    });
    return checked;
}

QString creaturedamage::checkLeaveStep(Server_Game *game, const ResolveUndoStep &step)
{
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        Server_Player *controller = findLivePlayer(game, snap.playerId);
        Server_Player *owner = findLivePlayer(game, snap.ownerId);
        if (!controller || !owner) {
            return QStringLiteral("an affected player is no longer in the game");
        }
        const QString destName =
            snap.destinationZone.isEmpty() ? QString::fromLatin1(ZoneNames::GRAVE) : snap.destinationZone;
        Server_CardZone *destZone = owner->getZones().value(destName);
        Server_CardZone *controllerTable = controller->getZones().value(ZoneNames::TABLE);
        if (!destZone || !controllerTable) {
            return QStringLiteral("%1's zones are unavailable").arg(owner->getPlayerName());
        }
        if (!snap.wasToken) {
            if (destName == QLatin1String(ZoneNames::DECK)) {
                // By its id: other cards of this resolve may have gone to the same end of the library after it.
                const int at = milledCardRef(destZone, snap.movedCardId);
                if (at < 0 || destZone->getCards().at(at)->getName() != snap.name) {
                    return QStringLiteral("%1 is no longer in %2's library").arg(snap.name, owner->getPlayerName());
                }
            } else if (!destZone->getCard(snap.movedCardId)) {
                return QStringLiteral("%1 is no longer in %2's %3").arg(snap.name, owner->getPlayerName(), destName);
            }
        }
    }
    return {};
}

namespace
{

/// Points (@p playerId, @p cardId) at the battlefield @p card is on; kOffBattlefield when it is on none.
void placeOf(const Server_Card *card, int &playerId, int &cardId)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    const bool onTable = zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getPlayer();
    if (onTable) {
        playerId = zone->getPlayer()->getPlayerId();
    }
    cardId = onTable ? card->getId() : EndOfTurnBuff::kOffBattlefield;
}

/// placeOf for an object recorded at @p zoneChanges as it left a battlefield, which is cleared once its move is over.
/// Between two zones (a destroyed token stays there until it is deleted) nothing changes.
void settle(QPointer<QObject> &object, int &zoneChanges, int &playerId, int &cardId)
{
    const auto *card = qobject_cast<const Server_Card *>(object.data());
    if (card && !card->getZone()) {
        return;
    }
    placeOf(card && card->getZoneChanges() == zoneChanges ? card : nullptr, playerId, cardId);
    object.clear();
    zoneChanges = -1;
}

} // namespace

void followBuffTargets(QList<EndOfTurnBuff> &buffs)
{
    for (int i = buffs.size() - 1; i >= 0; --i) {
        const EndOfTurnBuff &now = buffs.at(i);
        if (!now.duration.card && now.targetZoneChanges < 0 && now.mustBlockAttackerZoneChanges < 0) {
            continue;
        }
        EndOfTurnBuff buff = now;
        if (buff.duration.card) {
            placeOf(qobject_cast<const Server_Card *>(buff.duration.card.data()), buff.targetPlayerId,
                    buff.targetCardId);
        } else if (buff.targetZoneChanges >= 0) {
            settle(buff.targetCard, buff.targetZoneChanges, buff.targetPlayerId, buff.targetCardId);
            if (buff.targetZoneChanges < 0 && buff.targetCardId == EndOfTurnBuff::kOffBattlefield) {
                buffs.removeAt(i);
                continue;
            }
        }
        if (buff.mustBlockAttackerZoneChanges >= 0) {
            settle(buff.mustBlockAttackerCard, buff.mustBlockAttackerZoneChanges, buff.mustBlockAttackerPlayerId,
                   buff.mustBlockAttackerCardId);
        }
        // Written only when something moved: a caller may be reading the list.
        if (buff.targetPlayerId != now.targetPlayerId || buff.targetCardId != now.targetCardId ||
            buff.targetZoneChanges != now.targetZoneChanges ||
            buff.mustBlockAttackerZoneChanges != now.mustBlockAttackerZoneChanges) {
            buffs[i] = buff;
        }
    }
}

QMap<QPair<int, int>, int>
creaturedamage::undoLeaveStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    // Map original (controllerId, cardId) -> restored card id (tokens, library cards,
    // and stolen cards moving back to another player's table receive a fresh id).
    QMap<QPair<int, int>, int> restoredIds;
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        Server_Player *controller = findLivePlayer(game, snap.playerId);
        Server_Player *owner = findLivePlayer(game, snap.ownerId);
        const QString destName =
            snap.destinationZone.isEmpty() ? QString::fromLatin1(ZoneNames::GRAVE) : snap.destinationZone;
        Server_CardZone *destZone = owner->getZones().value(destName);
        Server_CardZone *controllerTable = controller->getZones().value(ZoneNames::TABLE);
        Server_Card *restored = nullptr;
        if (snap.wasToken) {
            restored = recreateToken(controller, ZoneNames::TABLE, snap, ges);
        } else {
            QSet<int> beforeIds;
            for (const Server_Card *c : controllerTable->getCards()) {
                beforeIds.insert(c->getId());
            }
            CardToMove ret;
            if (destName == QLatin1String(ZoneNames::DECK)) {
                // Several cards of one step may be there: take this one when its id is known, not the one on its place.
                const int known = milledCardRef(destZone, snap.movedCardId);
                const bool same = known >= 0 && destZone->getCards().at(known)->getName() == snap.name;
                ret.set_card_id(
                    same ? known : effectsupport::libraryIndexOf(snap.destinationX, int(destZone->getCards().size())));
            } else {
                ret.set_card_id(snap.movedCardId);
            }
            ret.set_face_down(snap.faceDown);
            ret.set_tapped(snap.tapped);
            if (!snap.pt.isEmpty()) {
                ret.set_pt((snap.basePT.isEmpty() ? snap.pt : snap.basePT).toStdString());
            }
            {
                // Back on the slot it had, not the first free slot of its column.
                Server_CardZone::ExactPlacementScope exact(controllerTable);
                // An undo restores the old controller; it is not a new enter that picks one (issue #4434).
                // A library position is in ret.card_id() for the DECK; getCard() reads that position for a hidden zone.
                const Server_Card *undoneCard = destZone->getCard(ret.card_id());
                std::optional<Server_AbstractPlayer::EnterControlHonoured> honoured;
                if (undoneCard) {
                    honoured.emplace(owner, undoneCard);
                }
                mutators::moveCard(owner, ges, destZone, {&ret}, controllerTable, snap.x, snap.y, false);
            }
            for (Server_Card *c : controllerTable->getCards()) {
                if (!beforeIds.contains(c->getId())) {
                    restored = c;
                    break;
                }
            }
            if (!restored) {
                restored = controllerTable->getCard(snap.movedCardId);
            }
            if (restored) {
                effectsupport::restoreMovedCardId(game, restored, controllerTable, snap.cardId);
            }
        }
        if (restored) {
            restoreCardState(controller, ZoneNames::TABLE, restored, snap, ges);
            // The control the card had before it left is not a battlefield state the snapshot keeps: a permanent
            // dragged under another player's control would fall back to its owner on the next Layer 2 pass. Record
            // the same manual override a drag between battlefields does, so an undo restores who controlled it.
            game->restoreControlEffects(restored, snap.controlEffects ? *snap.controlEffects : QList<ControlEffect>(),
                                        snap.controlNextMoment);
            const int restoreControl = step.data.value(QStringLiteral("restoreControl"), -1).toInt();
            if (restoreControl >= 0) {
                game->noteManualControlOverride(restored, restoreControl);
            }
            restoredIds.insert({snap.playerId, snap.cardId}, restored->getId());
        }
    }

    // Re-attach cards that were attached to permanents that left the battlefield
    // (both affected auras and surviving equipment/auras).
    ResponseContainer rc(0);
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        if (snap.attachPlayerId < 0 || snap.attachCardId < 0 || snap.attachZone != ZoneNames::TABLE) {
            continue;
        }
        const int newChildId = restoredIds.value({snap.playerId, snap.cardId}, -1);
        const int newParentId = restoredIds.value({snap.attachPlayerId, snap.attachCardId}, snap.attachCardId);
        Server_Player *childOwner = findLivePlayer(game, snap.playerId);
        Server_Player *parentOwner = findLivePlayer(game, snap.attachPlayerId);
        if (!childOwner || !parentOwner || newChildId < 0) {
            continue;
        }
        Server_CardZone *childTable = childOwner->getZones().value(ZoneNames::TABLE);
        Server_CardZone *parentTable = parentOwner->getZones().value(ZoneNames::TABLE);
        Server_Card *child = childTable ? childTable->getCard(newChildId) : nullptr;
        if (child && parentTable && parentTable->getCard(newParentId)) {
            const quint64 savedTimestamp = child->getTimestamp();
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(newChildId);
            cmd.set_target_player_id(snap.attachPlayerId);
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(newParentId);
            childOwner->cmdAttachCard(cmd, rc, ges);
            child->setTimestamp(savedTimestamp);
        }
    }
    for (const ResolveDetachedAttachment &att : step.detachedAttachments) {
        Server_Player *attOwner = findLivePlayer(game, att.attachedPlayerId);
        Server_Player *parentOwner = findLivePlayer(game, att.parentPlayerId);
        const int newParentId = restoredIds.value({att.parentPlayerId, att.parentCardId}, -1);
        if (!attOwner || !parentOwner || newParentId < 0) {
            continue;
        }
        Server_CardZone *attTable = attOwner->getZones().value(ZoneNames::TABLE);
        Server_CardZone *parentTable = parentOwner->getZones().value(ZoneNames::TABLE);
        Server_Card *attCard = attTable ? attTable->getCard(att.attachedCardId) : nullptr;
        if (attCard && parentTable && parentTable->getCard(newParentId)) {
            const quint64 savedTimestamp = attCard->getTimestamp();
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(att.attachedCardId);
            cmd.set_target_player_id(att.parentPlayerId);
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(newParentId);
            if (att.bestowed) {
                attCard->setBestowed(true);
                serverrules::invalidateActiveEvalCache(game);
            }
            attOwner->cmdAttachCard(cmd, rc, ges);
            attCard->setTimestamp(savedTimestamp);
        }
    }

    const auto restoredCard = [&](int controllerId, int oldId) -> Server_Card * {
        Server_Player *holder = findLivePlayer(game, controllerId);
        Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
        return table ? table->getCard(restoredIds.value({controllerId, oldId}, oldId)) : nullptr;
    };
    // #3617: their places in the combat, the last one that left first.
    for (int i = int(step.leftBattlefield.size()) - 1; i >= 0; --i) {
        const ResolveSnapshotCard &snap = step.leftBattlefield.at(i);
        if (!snap.combatPlace || !restoredIds.contains({snap.playerId, snap.cardId})) {
            continue;
        }
        if (const Server_Card *back = restoredCard(snap.playerId, snap.cardId)) {
            combat::putBack(game, ges, *snap.combatPlace, snap.playerId, snap.cardId, back);
        }
    }
    game->nameTokensAgain(step);
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        if (Server_Card *card = restoredCard(snap.playerId, snap.cardId)) {
            game->noteReturned(snap, card);
        }
    }
    // The temporary effects and duties that went with these permanents.
    QList<QPair<const ResolveSnapshotCard *, Server_Card *>> back;
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        if (Server_Card *card = snap.leftEffects ? restoredCard(snap.playerId, snap.cardId) : nullptr) {
            back.append({&snap, card});
        }
    }
    game->restoreLeftEffects(back);
    // D4: a permanent put back by an end-step duty gets its duty back, so ending the step does it again. The same goes
    // for a permanent that left before that moment and is put back later.
    if (const int moment = step.data.value(QStringLiteral("moment"), -1).toInt(); moment >= 0) {
        game->takeDutyMomentBack(moment);
    }
    for (const QVariant &entry : step.data.value(QStringLiteral("duties")).toList()) {
        const QVariantMap data = entry.toMap();
        const int controllerId = data.value(QStringLiteral("player")).toInt();
        Server_Card *card = restoredCard(controllerId, data.value(QStringLiteral("card")).toInt());
        if (!card) {
            continue;
        }
        EndStepDuty duty;
        duty.playerId = controllerId;
        duty.cardId = card->getId();
        duty.setCard(card);
        duty.action = data.value(QStringLiteral("action")).toInt();
        duty.condition = data.value(QStringLiteral("condition")).toInt();
        duty.conditionSourcePlayerId = data.value(QStringLiteral("conditionPlayer"), -1).toInt();
        duty.conditionSourceCardId = data.value(QStringLiteral("conditionCard"), -1).toInt();
        duty.conditionSourceZoneChanges = data.value(QStringLiteral("conditionZc")).toInt();
        duty.source = data.value(QStringLiteral("source")).toString();
        duty.creatorId = data.value(QStringLiteral("creator")).toInt();
        duty.madeInEndStep = data.value(QStringLiteral("made")).toBool();
        game->reinstateEndStepDuty(duty);
    }
    return restoredIds;
}

void creaturedamage::undoDamageStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
    const Server_Card *c = table ? table->getCard(step.cardId) : nullptr;
    // A heal step has a negative delta and must be undone even when the damage is 0 again.
    if (c && (c->getDamage() > 0 || step.delta < 0)) {
        mutators::setCardDamage(p, ges, step.cardId, qMax(0, c->getDamage() - step.delta));
    }
}
