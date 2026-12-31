// Fight: the resolve side. The support side is libcockatrice/rules/effects/fight.cpp.

#include "../../server.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_damage.h"
#include "../effect_support_replacement_gates.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "damage_counter_removal.h"
#include "resolve_arms.h"

#include <QMap>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Fight");

const QString kMinusCounter = QStringLiteral("M1M1");

/// t8-1019: the power and toughness a card will have once the counters and pumps earlier links of this resolve plan
/// have run (their steps come before the fight's, but the board still shows the old values).
void plannedPt(const EffectPlanContext &ctx, const Server_Card *card, int &power, int &toughness)
{
    if (ctx.plannedPtDelta) {
        ctx.plannedPtDelta(card, power, toughness, false);
    }
}

/// True when an effect prevents @p power damage from @p dealer to @p victimCard (a fight's damage, never combat);
/// @p by names the effect. Either side may be a card still to be created (null).
bool fightDamagePrevented(const EffectPlanContext &ctx,
                          const Server_Card *dealer,
                          const Server_Player *dealerController,
                          const Server_Player *victim,
                          const Server_Card *victimCard,
                          int power,
                          QString &by)
{
    return power > 0 &&
           effectsupport::effectPreventsDamage(ctx.game, *ctx.library, dealer, dealerController->getPlayerId(), victim,
                                               victimCard, power, false, &by);
}

/// Mode$ Fight / FightOnce: each creature that fought gets an event of its own (a fight is mutual, CR 701.12).
/// FightOnce groups the events of one command into a single offer per watcher.
void noteFight(Server_Card *card, Server_Player *controller)
{
    Server_Game *game = controller ? controller->getGame() : nullptr;
    if (!game || !card || !game->getAutomateCardEffects()) {
        return;
    }
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    TriggerEvent event;
    event.subject = card;
    event.subjectZoneChanges = card->getZoneChanges();
    serverrules::applyPublicIdentity(event, card);
    event.controllerId = controller->getPlayerId();
    event.turnPlayerId = game->getActivePlayer();
    if (library) {
        event.facts = serverrules::factsOf(*library, card, true);
    }
    event.kind = rules::TriggerSpec::Event::Fight;
    game->noteTriggerEvent(event);
    event.kind = rules::TriggerSpec::Event::FightOnce;
    game->noteTriggerEvent(event);
}

/// Marks each fighter's damage at once. The lethal pass runs after every link (the damage is planned through
/// EffectPlanContext::markDamaged), and undo takes the damage back through the ordinary Damage step.
/// FIGHT-KEYWORDS: damage from a fighter with Wither or Infect lands as -1/-1 counters instead (CR 702.80, 702.90; the
/// zero-toughness check after the command handles a creature they kill), Lifelink gains its controller the damage it
/// dealt (CR 702.15), and Deathtouch is planned as lethal damage. Every change is an ordinary Damage, CardCounter or
/// Life step, so one undo takes back the whole fight.
class FightEffect : public PlannedEffect
{
public:
    struct Fighter
    {
        Server_Card *card = nullptr;
        Server_Player *controller = nullptr;
        int damage = 0;          ///< what the other fighter deals to it
        bool asCounters = false; ///< the other has Wither or Infect: the damage is -1/-1 counters instead
        int counters = 0;        ///< how many, after the counter replacement lines
        bool lifelink = false;   ///< the damage this fighter deals gains its controller that much life
        /// PHANTOM: "prevent that damage and remove a +1/+1 counter from it instead" replaced this fighter's damage.
        bool removesCounters = false;
        int countersRemoved = 0;
        QString counterType;
        int shielded = 0; ///< the damage a shield counter prevents: that counter is the one removed
        /// t8-484: the rest of the removal line's body, run after the counters come off.
        QList<std::shared_ptr<PlannedEffect>> followUp;
    };

    FightEffect(const Fighter &_first,
                const Fighter &_second,
                Server_Game *_game = nullptr,
                const QList<EndOfTurnBuff> &_exileBuffs = {})
        : first(_first), second(_second), game(_game), exileBuffs(_exileBuffs)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // ReplaceDyingDefined$: marked as the fight runs (inside any guard or Branch arm that skips the link), before
        // the lethal-damage pass reads it.
        if (game && !exileBuffs.isEmpty()) {
            effecthandlers::addBuffsWithUndo(game, exileBuffs, kFamily, undoSteps);
        }
        noteFight(first.card, first.controller);
        noteFight(second.card, second.controller);
        for (const Fighter *fighter : {&first, &second}) {
            if (fighter->removesCounters) {
                removeCounters(*fighter, ges, undoSteps);
                if (fighter->shielded > 0) {
                    effectsupport::noticeEffectPrevented(ges, fighter->controller->getPlayerId(), fighter->card,
                                                         fighter->shielded, QStringLiteral("shield counter"));
                }
                for (const std::shared_ptr<PlannedEffect> &effect : fighter->followUp) {
                    effect->execute(ges, undoSteps);
                }
                if (fighter->damage <= 0) {
                    continue; // what was left of the damage was prevented
                }
            }
            if (fighter->damage <= 0) {
                continue;
            }
            if (fighter->asCounters) {
                if (fighter->counters > 0) {
                    putCounters(*fighter, ges, undoSteps);
                }
                continue;
            }
            const int before = fighter->card->getDamage();
            mutators::setCardDamage(fighter->controller, ges, fighter->card->getId(), before + fighter->damage);
            const int delta = fighter->card->getDamage() - before;
            if (delta > 0) {
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::Damage;
                undoStep.playerId = fighter->controller->getPlayerId();
                undoStep.cardId = fighter->card->getId();
                undoStep.delta = delta;
                undoSteps.append(undoStep);
            }
        }
        // Lifelink: the life comes with the damage, which was dealt whether it landed as damage or counters.
        for (const Fighter *dealer : {&first, &second}) {
            const Fighter &victim = dealer == &first ? second : first;
            if (dealer->lifelink && victim.damage > 0) {
                mutators::changeLife(dealer->controller, ges, victim.damage, &undoSteps);
            }
        }
    }

    /// CR 122.1c: a shield counter on @p victim prevents the damage @p source deals to it and comes off.
    static void
    useShieldCounter(const EffectPlanContext &ctx, const Server_Card *source, int sourceControllerId, Fighter &victim)
    {
        if (victim.damage > 0 &&
            effectsupport::shieldCounterPrevents(ctx.game, *ctx.library, source, sourceControllerId, victim.card)) {
            victim.removesCounters = true;
            victim.countersRemoved = 1;
            victim.counterType = QStringLiteral("shield");
            victim.shielded = victim.damage;
            victim.damage = 0;
        }
    }

private:
    static void removeCounters(const Fighter &fighter, GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
    {
        Server_CardZone *table = fighter.controller->getZones().value(ZoneNames::TABLE);
        if (!table || !serverrules::onBattlefield(fighter.card) || fighter.card->getZone() != table) {
            return;
        }
        const int counterId = fighter.card->counterIdForType(fighter.counterType);
        const int before = fighter.card->getCounter(counterId);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = fighter.controller->getPlayerId();
        if (before > 0 &&
            mutators::setCardCounter(ges, fighter.controller->getPlayerId(), table, fighter.card, counterId,
                                     fighter.counterType, before - fighter.countersRemoved, &step)) {
            undoSteps.append(step);
        }
    }

    static void putCounters(const Fighter &fighter, GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
    {
        Server_CardZone *table = fighter.controller->getZones().value(ZoneNames::TABLE);
        if (!table || !serverrules::onBattlefield(fighter.card) || fighter.card->getZone() != table) {
            return;
        }
        const int counterId = fighter.card->counterIdForType(kMinusCounter);
        const int before = fighter.card->getCounter(counterId);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = fighter.controller->getPlayerId();
        if (mutators::setCardCounter(ges, fighter.controller->getPlayerId(), table, fighter.card, counterId,
                                     kMinusCounter, before + fighter.counters, &step)) {
            undoSteps.append(step);
        }
    }

private:
    Fighter first;
    Fighter second;
    Server_Game *game;
    QList<EndOfTurnBuff> exileBuffs;
};

/// A fight between a card a pass names and the token the pass's Token link makes (`Defined$ Imprinted &
/// Remembered`). The token does not exist while the chain is planned, so this step is handed the tokens made by its
/// token group (bindTokens) when it runs. The damage each deals is known when planned (the token's power comes from
/// its script), so the fight itself is an ordinary FightEffect and its undo is the Damage steps it records.
/// Anything but exactly one token on the battlefield, or a fighter that has left, does nothing.
class TokenLaterFightEffect : public PlannedEffect
{
public:
    TokenLaterFightEffect(Server_Game *_game, const FightEffect::Fighter &_card, int _tokenDamage, int _tokenGroup)
        : game(_game), card(_card), tokenDamage(_tokenDamage), tokenGroup(_tokenGroup)
    {
    }

    void bindTokens(const QHash<int, QList<Server_Card *>> &made) override
    {
        tokens = made.value(tokenGroup);
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (tokens.size() != 1) {
            return;
        }
        Server_Card *token = tokens.first();
        Server_CardZone *tokenZone = token ? token->getZone() : nullptr;
        Server_Player *tokenOwner = tokenZone ? qobject_cast<Server_Player *>(tokenZone->getPlayer()) : nullptr;
        Server_CardZone *cardZone = card.card->getZone();
        if (!token || !tokenOwner || tokenZone->getName() != QLatin1String(ZoneNames::TABLE) || token == card.card ||
            !cardZone || cardZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            cardZone != card.controller->getZones().value(ZoneNames::TABLE)) {
            return;
        }
        FightEffect::Fighter other;
        other.card = token;
        other.controller = tokenOwner;
        other.damage = tokenDamage;
        FightEffect::Fighter mine = card;
        FightEffect(mine, other).execute(ges, undoSteps);
    }

private:
    Server_Game *game;
    FightEffect::Fighter card;
    int tokenDamage; ///< what the card deals to the token (its own power, set while planning)
    int tokenGroup;
    QList<Server_Card *> tokens;
};

/// Creature tokens lethally damaged in a deferred token-fight loop's fights. State-based actions wait until the
/// whole spell is done, so they leave in one step after every fight of the loop has run; the ordinary LeaveBattlefield
/// undo brings them back before the loop's CreateTokens undo takes them away.
class TokenFightAftermathEffect : public PlannedEffect
{
public:
    TokenFightAftermathEffect(Server_Game *_game, const rules::CardScriptLibrary *_library, const QList<int> &_groups)
        : game(_game), library(_library), groups(_groups)
    {
    }

    void bindTokens(const QHash<int, QList<Server_Card *>> &made) override
    {
        tokens.clear();
        for (int group : groups) {
            tokens.append(made.value(group));
        }
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !library) {
            return;
        }
        QMap<std::pair<Server_Player *, Server_Player *>, QList<Server_Card *>> dying;
        for (Server_Card *token : tokens) {
            // PHASING: a phased-out token is not on the battlefield and is not lethally damaged this way.
            if (!serverrules::onBattlefield(token) || token->getDamage() <= 0) {
                continue;
            }
            auto *controller = qobject_cast<Server_Player *>(token->getZone()->getPlayer());
            if (!controller) {
                continue;
            }
            int toughness = 0;
            if (!creaturedamage::toughnessOf(*library, token, toughness) || token->getDamage() < toughness) {
                continue;
            }
            if (serverrules::isIndestructible(*library, token)) {
                continue;
            }
            Server_Player *owner = nullptr;
            if (!effectsupport::findOwner(game, token, controller, owner).isEmpty() || !owner) {
                continue;
            }
            dying[{controller, owner}].append(token);
        }
        if (dying.isEmpty()) {
            return;
        }
        resolvearms::Step leave{resolvearms::Step::LeaveBattlefield, {}, 0};
        leave.destination = ZoneNames::GRAVE;
        leave.destroyed = true; // lethal damage destroys (CR 704.5g)
        leave.cards = dying;
        QList<Event_GameLogNotice> notices;
        resolvearms::runLeaveStep(
            game, *library, leave, QString(), [](Server_Card *card) { return card ? card->getDamage() : 0; }, ges,
            undoSteps, notices);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    QList<int> groups;
    QList<Server_Card *> tokens;
};

/// Why the late-bound token fight cannot be resolved, or empty. @p tokenPowerOut and @p cardPowerOut receive the damage
/// each side deals when it can be resolved (both are set before the refusal checks that only read them).
QString validateTokenFight(const EffectPlanContext &ctx,
                           Server_Card *targetCard,
                           Server_Player *targetController,
                           const rules::CardFacts &token,
                           int tokenCount,
                           bool tokenHasCounters,
                           int *tokenPowerOut,
                           int *cardPowerOut)
{
    // A token doubler (Doubling Season, Parallel Lives) makes more than one token: the step would fight none.
    if (tokenCount != 1) {
        return QStringLiteral("the pass makes more than one token (a token replacement applies); resolve "
                              "the fight by hand");
    }
    // The token's power and toughness are read from its script; counters on entering or a power/toughness static
    // on the battlefield that can affect the token would change them. A static that cannot affect the token (even
    // one changing another creature's P/T, which the fighter's own facts already include) is irrelevant.
    bool changesPt = tokenHasCounters;
    QList<QPair<const rules::ScriptAbility *, const Server_Player *>> keywordStatics;
    for (const Server_Player *player : ctx.players) {
        for (const Server_Card *card : serverrules::permanentsOf(player)) {
            const rules::CardFace *face = card->getFaceDown() ? nullptr : serverrules::faceOf(*ctx.library, card);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const QString affectedText = line.param(QStringLiteral("Affected"));
                if (!changesPt) {
                    for (const char *key : {"AddPower", "AddToughness", "SetPower", "SetToughness"}) {
                        if (!line.has(QString::fromLatin1(key))) {
                            continue;
                        }
                        rules::CardFacts tokenFacts = token;
                        tokenFacts.youControl = ctx.caster == player;
                        if (rules::ValidSelector::parse(affectedText).matches(tokenFacts) != rules::Match::No) {
                            changesPt = true;
                        }
                        break;
                    }
                }
                if (line.has(QStringLiteral("AddKeyword"))) {
                    // Evasion and similar keywords do not change what a fight does; anything else may.
                    static const QStringList harmless{"Flying",  "Reach",    "Vigilance",    "Haste",        "Menace",
                                                      "Trample", "Defender", "First Strike", "Double Strike"};
                    for (const QString &word : line.param(QStringLiteral("AddKeyword")).split(QStringLiteral(" & "))) {
                        if (!harmless.contains(word.trimmed())) {
                            keywordStatics.append({&line, player});
                            break;
                        }
                    }
                }
            }
        }
    }
    if (changesPt) {
        return QStringLiteral("the new token's power or toughness would change on entering; resolve the "
                              "fight by hand");
    }
    rules::CardFacts facts = serverrules::factsOf(*ctx.library, targetCard, targetController == ctx.caster);
    int basePower = 0;
    int baseToughness = 0;
    if (!facts.powerKnown && targetCard->getPT().isEmpty() &&
        serverrules::basePtOf(*ctx.library, targetCard, basePower, baseToughness)) {
        facts.powerKnown = true;
        facts.power = basePower;
    }
    if (!facts.powerKnown || !facts.keywordsKnown || !token.powerKnown || !token.keywordsKnown) {
        return QStringLiteral("the power or keywords of a fighter are not known; resolve it by hand");
    }
    // A keyword static only matters when its Affected$ can reach the fighter or the new token; one that cannot
    // touch either leaves the fight alone. An answer the selector cannot give counts as reaching.
    for (const auto &entry : keywordStatics) {
        const rules::ValidSelector affected =
            rules::ValidSelector::parse(entry.first->param(QStringLiteral("Affected")));
        rules::CardFacts fighterFacts =
            serverrules::factsOf(*ctx.library, targetCard, targetController == entry.second);
        rules::CardFacts tokenFacts = token;
        tokenFacts.youControl = ctx.caster == entry.second;
        if (affected.matches(fighterFacts) != rules::Match::No || affected.matches(tokenFacts) != rules::Match::No) {
            return QStringLiteral("a static on the battlefield may give a fighter keywords the fight does "
                                  "not model, so the keywords would change; resolve the fight by hand");
        }
    }
    // Lifelink, deathtouch, wither and infect change what the damage does; the server fights them only in the
    // ordinary form. A fighter with any keyword by hand keeps the fight by hand.
    for (const QStringList &keywords : {facts.keywords, token.keywords}) {
        const effectsupport::KeywordDamage kind = effectsupport::keywordDamageOf(keywords);
        if (kind.lifelink || kind.deathtouch || kind.minusCounters || kind.protection) {
            return QStringLiteral("a fighter's keyword changes its damage; resolve the fight by hand");
        }
    }
    int plannedPower = 0;
    int plannedToughness = 0;
    plannedPt(ctx, targetCard, plannedPower, plannedToughness);
    const int cardPower = qMax(0, facts.power + plannedPower);
    const int tokenPower = qMax(0, token.power);
    if (tokenPowerOut) {
        *tokenPowerOut = tokenPower;
    }
    if (cardPowerOut) {
        *cardPowerOut = cardPower;
    }
    if (!ctx.tokenFightDeathModeled && cardPower >= token.toughness) {
        return QStringLiteral("the new token would die in the fight; resolve it by hand");
    }
    if (const Server_Card *replacer = effectsupport::blockingReplacer(
            *ctx.library, ctx.players, rules::ReplacementSpec::DamageEvent, nullptr, {}, {}, false)) {
        return QStringLiteral("%1 changes how damage is dealt; resolve it by hand").arg(nameOf(replacer));
    }
    QString preventedBy;
    if (fightDamagePrevented(ctx, nullptr, ctx.caster, targetController, targetCard, tokenPower, preventedBy)) {
        return QStringLiteral("%1 stops the token's damage to the fighter; resolve it by hand").arg(preventedBy);
    }
    QString fighterPrevention;
    if (fightDamagePrevented(ctx, targetCard, targetController, ctx.caster, nullptr, cardPower, fighterPrevention)) {
        return QStringLiteral("%1 stops the fighter's damage to the token; resolve it by hand").arg(fighterPrevention);
    }
    if (ctx.game->preventShieldOf(targetController->getPlayerId(), targetCard->getId()) > 0 ||
        damagecounters::lineActive(*ctx.library, targetCard)) {
        return QStringLiteral("%1 has a damage prevention shield; resolve the fight by hand").arg(nameOf(targetCard));
    }
    return {};
}

class FightHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Fight")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    /// Names exactly the pass's imprinted card and the remembered tokens (either order).
    static bool namesImprintedAndRemembered(const QString &defined)
    {
        QStringList pieces = defined.split(QStringLiteral(" & "));
        for (QString &piece : pieces) {
            piece = piece.trimmed();
        }
        pieces.sort();
        return pieces == QStringList{QStringLiteral("Imprinted"), QStringLiteral("Remembered")};
    }

    /// Late-bound fight: the pass's imprinted creature against the one token its Token link makes.
    static QString planTokenFight(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (ctx.targeted || link.has(QStringLiteral("ValidTgts")) || ctx.remembered->pendingTokenGroups.size() != 1 ||
            !ctx.remembered->cards.isEmpty() || !ctx.plannedTokenFacts || ctx.plannedTokenFacts->isEmpty()) {
            return refuse(QStringLiteral("this fights tokens made earlier in this resolve; resolve it by hand"));
        }
        QList<EffectTarget> named;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(QStringLiteral("Imprinted")),
                                                                 ctx, ZoneNames::TABLE, named);
            !reason.isEmpty()) {
            return reason;
        }
        if (named.size() != 1 || !named.first().card || !named.first().controller) {
            return refuse(QStringLiteral("a fight needs exactly two creatures; resolve it by hand"));
        }
        const EffectTarget &target = named.first();
        if (ctx.leaving(target.card)) {
            return refuse(QStringLiteral("%1 would fight after leaving the battlefield; resolve it by hand")
                              .arg(nameOf(target.card)));
        }
        const int group = ctx.remembered->pendingTokenGroups.first();
        const rules::CardFacts &token = ctx.plannedTokenFacts->last();
        int tokenPower = 0;
        int cardPower = 0;
        if (const QString reason = validateTokenFight(
                ctx, target.card, target.controller, token, ctx.remembered->tokenGroupCounts.value(group, -1),
                ctx.remembered->tokenGroupsWithCounters.contains(group), &tokenPower, &cardPower);
            !reason.isEmpty()) {
            return refuse(reason);
        }
        FightEffect::Fighter mine;
        mine.card = target.card;
        mine.controller = target.controller;
        mine.damage = tokenPower;
        FightEffect::useShieldCounter(ctx, nullptr, ctx.caster->getPlayerId(), mine);
        if (mine.damage > 0) {
            ctx.markDamaged(target.card, mine.damage);
        }
        out.effects.append(std::make_shared<TokenLaterFightEffect>(ctx.game, mine, cardPower, group));
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty() &&
            namesImprintedAndRemembered(link.param(QStringLiteral("Defined")))) {
            return planTokenFight(link, ctx, out);
        }
        // The fighters: the Defined$ cards (TARGETS-NONE-2), then the link's own targets.
        QList<EffectTarget> fighterTargets;
        // FIGHT-DIVIDED: Defined$ ParentTarget plus this link's own target: the earlier link's card fights it. With
        // TargetMin$ 0 ("up to one") and nothing chosen there is no fight.
        const bool parentFights =
            ctx.targeted && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget");
        if (parentFights) {
            if (ctx.targets.isEmpty()) {
                return {};
            }
            if (!ctx.parentTargetCard || !ctx.parentTargetController) {
                return QStringLiteral(
                    "the earlier target is not one creature on the battlefield; resolve the fight by hand");
            }
            fighterTargets.append({nullptr, ctx.parentTargetCard, ctx.parentTargetController});
        } else if (link.has(QStringLiteral("Defined")) || !ctx.targeted) {
            // A1: with neither Defined$ nor a target the fighter is Defined$ Self, as the support side reads it.
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self"));
            if (ctx.targeted && defined.needsTarget()) {
                return QStringLiteral("a fight can't name its own targets twice; resolve it by hand");
            }
            if (const QString reason = definedresolver::resolveCards(defined, ctx, ZoneNames::TABLE, fighterTargets);
                !reason.isEmpty()) {
                return reason;
            }
        }
        // "Up to one target" with none chosen: there is no fight (the earlier cases return the same way).
        if (ctx.targeted && ctx.targets.isEmpty() &&
            link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
            return {};
        }
        if (ctx.targeted) {
            fighterTargets.append(ctx.targets);
        }
        if (fighterTargets.size() != 2 || !fighterTargets[0].card || !fighterTargets[1].card) {
            const QString reason = QStringLiteral("a fight needs exactly two creatures; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        FightEffect::Fighter fighters[2];
        int powers[2] = {0, 0};
        for (int i = 0; i < 2; ++i) {
            const EffectTarget &target = fighterTargets[i];
            if (!target.controller || ctx.leaving(target.card)) {
                return QStringLiteral("%1 would fight after leaving the battlefield; resolve it by hand")
                    .arg(nameOf(target.card));
            }
            // Power at resolve time, from the same P/T the board shows (statics included).
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, target.card, target.controller == ctx.caster);
            int basePower = 0;
            int baseToughness = 0;
            if (!facts.powerKnown && target.card->getPT().isEmpty() &&
                serverrules::basePtOf(*ctx.library, target.card, basePower, baseToughness)) {
                facts.powerKnown = true; // no displayed P/T yet: the script's, as the lethal pass does for toughness
                facts.power = basePower;
            }
            if (!facts.powerKnown) {
                return QStringLiteral("the power of %1 is not known; resolve it by hand").arg(nameOf(target.card));
            }
            int plannedPower = 0;
            int plannedToughness = 0;
            plannedPt(ctx, target.card, plannedPower, plannedToughness);
            powers[i] = qMax(0, facts.power + plannedPower);
            fighters[i].card = target.card;
            fighters[i].controller = target.controller;
        }
        if (fighters[0].card == fighters[1].card) {
            return QStringLiteral("a creature can't fight itself; resolve it by hand");
        }
        if (!ctx.dealDamage) {
            return QStringLiteral("a fight here can't be planned; resolve it by hand");
        }
        // CR 701.14a: each fighter deals damage equal to its power to the other, at the same time. The shared damage
        // planner decides what happens to each hit (CR 615 prevention, 614 replacement, 120.3 results).
        QList<EffectPlanContext::DamageBatchHit> hits;
        for (int i = 0; i < 2; ++i) {
            if (powers[i] > 0) {
                hits.append({fighters[i].card, fighters[i].controller == ctx.caster, fighters[1 - i].card, nullptr,
                             powers[i]});
            }
        }
        bool asking = false;
        if (const QString reason = ctx.dealDamage(hits, link, out.steps, asking); !reason.isEmpty()) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (asking) {
            return {}; // the question is open; the resolver reports it
        }
        // "If that creature would die this turn, exile it instead": the link's own targets (the creature fought
        // besides the Defined$ one), marked like DealDamage's ReplaceDyingDefined$.
        QList<EndOfTurnBuff> exileBuffs;
        const QString dying = link.param(QStringLiteral("ReplaceDyingDefined")).trimmed();
        if (!dying.isEmpty()) {
            if (dying != QLatin1String("Targeted") && dying != QLatin1String("ThisTargetedCard")) {
                const QString reason =
                    QStringLiteral("ReplaceDyingDefined$ %1 is not read by the server; resolve it by hand").arg(dying);
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            for (const EffectTarget &each : ctx.targets) {
                if (!each.card || !each.controller) {
                    continue;
                }
                EndOfTurnBuff buff;
                buff.targetPlayerId = each.controller->getPlayerId();
                buff.targetCardId = each.card->getId();
                buff.exileIfDies = true;
                buff.sourceName = ctx.sourceLabel();
                exileBuffs.append(buff);
                if (ctx.markDyingExile) {
                    ctx.markDyingExile(each.card);
                }
            }
        }
        out.effects.append(std::make_shared<FightEffect>(fighters[0], fighters[1], ctx.game, exileBuffs));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // the Handler step is only the ReplaceDyingDefined$ buff; the rest are ordinary Damage steps
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

QString effecthandlers::tokenFightRefusal(const EffectPlanContext &ctx,
                                          const rules::ScriptAbility &link,
                                          Server_Card *fighter,
                                          Server_Player *fighterController,
                                          const rules::CardFacts &tokenFacts,
                                          int tokenCount,
                                          bool tokenHasCounters)
{
    Q_UNUSED(link)
    return validateTokenFight(ctx, fighter, fighterController, tokenFacts, tokenCount, tokenHasCounters, nullptr,
                              nullptr);
}

std::shared_ptr<PlannedEffect> effecthandlers::makeTokenFightAftermathEffect(Server_Game *game,
                                                                             const rules::CardScriptLibrary &library,
                                                                             const QList<int> &tokenGroups)
{
    return std::make_shared<TokenFightAftermathEffect>(game, &library, tokenGroups);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeFightHandler()
{
    return std::make_shared<FightHandler>();
}
