#include "server_abilities.h"

#include "effect_support_offer_lifecycle.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cast_restrictions.h"
#include "server_combat.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mill_cost.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/link_specs/abilities_link_spec.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
QString annotationFor(const rules::ScriptAbility &ability, const QString &name)
{
    QString text = rules::AbilitiesLinkSpec(ability).spellDescription().trimmed();
    text.replace(QLatin1String("CARDNAME"), name);
    text.replace(QLatin1String("NICKNAME"), name);
    if (text.isEmpty()) {
        text = QStringLiteral("Activated ability of %1.").arg(name);
    }
    text = QStringLiteral("Ability: %1 Resolve to run it, or move it away to decline.").arg(text);
    return text.left(MAX_TEXT_LENGTH);
}

/// The Forge name of a server zone, or an empty string when it has none.
QString forgeZoneName(const QString &zoneName)
{
    return rules::forgeWordOf(zoneName);
}

/// Whether an ability that says ActivationZone$ (a comma list of Forge zone names; Battlefield when absent) can be
/// activated while its card is in @p zoneName. Every zone the server has is named, so a card is only refused where the
/// script does not allow it; the names are compared without case, as Forge writes them loosely.
bool activationZoneAllows(const rules::ScriptAbility &ability, const QString &zoneName)
{
    const QString declared = rules::AbilitiesLinkSpec(ability).activationZone().trimmed();
    // t8-779: AdditionalActivationZone$ names more zones the ability may also be activated from; without
    // ActivationZone$ the base zone is the battlefield.
    const QString extra = rules::AbilitiesLinkSpec(ability).additionalActivationZone().trimmed();
    if (declared.isEmpty() && (zoneName == QLatin1String(ZoneNames::TABLE))) {
        return true;
    }
    if (declared.isEmpty() && extra.isEmpty()) {
        return false;
    }
    const QString here = forgeZoneName(zoneName);
    if (here.isEmpty()) {
        return false;
    }
    const QString value = declared.isEmpty() ? extra : declared + QLatin1Char(',') + extra;
    for (const QString &part : rules::splitTrimmed(value, QLatin1Char(','))) {
        if (part.compare(here, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

/// The zones an ability may be activated from, for the refusal notice.
QString activationZoneText(const rules::ScriptAbility &ability)
{
    QString text = rules::AbilitiesLinkSpec(ability).activationZone().trimmed().toLower();
    const QString extra = rules::AbilitiesLinkSpec(ability).additionalActivationZone().trimmed().toLower();
    if (text.isEmpty()) {
        text = QStringLiteral("the battlefield");
    }
    return extra.isEmpty() ? text : text + QLatin1Char(',') + extra;
}

AbilityActivation refused(AbilityActivation result, const QString &reason, bool unsupported)
{
    result.reason = reason;
    result.unsupported = unsupported;
    return result;
}

/// The attacks on record this turn. An attacker that was undeclared leaves an empty set behind.
bool anyAttackThisTurn(const Server_Game *game)
{
    const auto history = game->getTurnHistory();
    if (history) {
        for (const QSet<int> &attacked : history->attackedPlayersBySource) {
            if (!attacked.isEmpty()) {
                return true;
            }
        }
    }
    return false;
}

bool attackedThisTurn(const Server_Game *game, const Server_Card *card)
{
    const auto history = game->getTurnHistory();
    return history &&
           !history->attackedPlayersBySource.value(qMakePair(card->getSerial(), card->getZoneChanges())).isEmpty();
}

/// A combat step with creatures flagged attacking by hand but no declared attack on record: the server can't tell
/// whether blockers were declared.
bool attackedByHandOnly(const Server_Game *game, int phase)
{
    if (phase < combat::DECLARE_BLOCKERS_PHASE || phase > combat::LAST_PHASE || game->getCombat().isActive()) {
        return false;
    }
    for (const Server_Player *each : serverrules::livePlayers(game)) {
        const Server_CardZone *table = each->getZones().value(ZoneNames::TABLE);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            if (card->getAttacking()) {
                return true;
            }
        }
    }
    return false;
}

/// The one ActivationPhases$ check: @p restriction's phases (any player's turn) and, with ActivationFirstCombat$, no
/// attack on record before the declare attackers step and no second combat begun; with ActivationAfterBlockers$, the
/// blocks locked (or a combat played by hand), from the declare blockers step to the end of combat. @p unsure is always
/// cleared.
QString phaseRefusal(const Server_Game *game,
                     const rules::ActivationRestriction &restriction,
                     const QString &cardName,
                     const QString &what,
                     bool &unsure)
{
    unsure = false;
    const int phase = game->turn().getActivePhase();
    // "After blockers are declared": the blocks are locked (CR 509 gives priority only then), from the declare blockers
    // step to the end of combat. With no attackers there are no blocks to lock (CR 508.8), and the combat is forgotten
    // when the turn leaves its steps, so main phase 2 never passes. A combat played by hand (attacking flags with no
    // declared attack on record) can't be judged, so it is let through.
    if (restriction.afterBlockers &&
        (phase < combat::DECLARE_BLOCKERS_PHASE || phase > combat::LAST_PHASE ||
         !game->getCombat().getBlockersConfirmed()) &&
        !attackedByHandOnly(game, phase)) {
        return QStringLiteral("%1 can only %2 during combat after blockers are declared").arg(cardName, what);
    }
    if (restriction.phases.isEmpty()) {
        return {};
    }
    if (!restriction.phases.contains(phase)) {
        return QStringLiteral("%1 can't %2 in this phase").arg(cardName, what);
    }
    // An attack on record before the declare attackers step was made in an earlier combat. From that step on the
    // record can't tell this combat's attacks from an earlier one's, so a turn with extra phases gets a note.
    if (restriction.firstCombat && phase < combat::FIRST_PHASE && anyAttackThisTurn(game)) {
        return QStringLiteral("%1 can only %2 before or during the turn's first combat").arg(cardName, what);
    }
    // A combat after the first has begun (counted when each combat's steps start), with or without attackers.
    if (restriction.firstCombat) {
        const auto history = game->getTurnHistory();
        if (history && history->combatsBegun > 1) {
            return QStringLiteral("%1 can only %2 before or during the turn's first combat").arg(cardName, what);
        }
    }
    return {};
}

/// MANA-TARGET: whether ability @p abilityIndex of @p face is one the mana path runs: a `Mana`/`ManaReflected` line
/// that rules::manaAbilities lists. A mana ability that targets is not a mana ability (CR 605.1a), so it is
/// activated on the stack like any other ability.
bool isManaAbilityLine(const rules::CardFace &face, int abilityIndex)
{
    if (abilityIndex < 0 || abilityIndex >= face.abilities.size()) {
        return false;
    }
    const QString &api = face.abilities[abilityIndex].api;
    if (api != QLatin1String("Mana") && api != QLatin1String("ManaReflected")) {
        return false;
    }
    const QString source = QStringLiteral("A:%1").arg(abilityIndex);
    for (const rules::ManaAbility &mana : rules::manaAbilities(face)) {
        if (mana.source == source) {
            return true;
        }
    }
    return false;
}
} // namespace

QString spellPhaseRefusal(const Server_Game *game, const rules::CardFace &face, const QString &cardName)
{
    for (const rules::ScriptAbility &ability : face.abilities) {
        if (ability.kind == QLatin1String("SP")) {
            bool unsure = false;
            return phaseRefusal(game, rules::ActivationRestriction::parse(ability), cardName, QStringLiteral("be cast"),
                                unsure);
        }
    }
    return {};
}

AbilityRefusal checkAbility(const rules::CardFace &face, int abilityIndex)
{
    AbilityRefusal r;
    rules::ScriptAbility ability;
    rules::AttachSpec::Equip equip;
    if (!rules::AttachSpec::activatedAbility(face, abilityIndex, ability, &equip) ||
        ability.kind != QLatin1String("AB")) {
        r.reason = QStringLiteral("this card has no activated ability %1").arg(abilityIndex);
        return r;
    }
    if (abilityIndex >= face.abilities.size()) {
        // An Equip keyword (ATT-S3). The attach itself is automated whatever else the card says: statics the
        // server does not run only affect the bonuses, not the attaching, so the face veto does not apply.
        if (!equip.isSupported()) {
            r.unsupported = true;
            r.reason = QStringLiteral("this Equip is not automated yet; attach it by hand");
        } else if (const QStringList reasons = rules::checkAbilityLink(ability); !reasons.isEmpty()) {
            r.unsupported = true;
            r.reason = reasons.isEmpty()
                           ? QStringLiteral("this Equip is not automated yet")
                           : QStringLiteral("not automated yet (%1)").arg(reasons.join(QStringLiteral(", ")));
        }
        return r;
    }
    if (isManaAbilityLine(face, abilityIndex)) {
        // MANA-TARGET: a mana ability that targets is not one (CR 605.1a), so isManaAbilityLine leaves it out and it
        // is activated on the stack like any other ability, where its target is chosen and its cost paid.
        r.mana = true;
        r.unsupported = true;
        r.reason = QStringLiteral("a mana ability: tap it for mana instead");
        return r;
    }
    const rules::FaceSupport support = rules::checkSupport(face);
    if (support.abilitiesVetoed) {
        r.unsupported = true;
        r.reason = QStringLiteral("this card has effects the server does not automate (%1)")
                       .arg(support.vetoReasons.join(QStringLiteral(", ")));
        return r;
    }
    const QString tag = QStringLiteral("A:%1").arg(abilityIndex);
    for (const rules::AbilitySupport &a : support.abilities) {
        if (a.source == tag && !a.supported) {
            r.unsupported = true;
            r.reason = a.reasons.isEmpty()
                           ? QStringLiteral("this ability is not automated yet")
                           : QStringLiteral("not automated yet (%1)").arg(a.reasons.join(QStringLiteral(", ")));
            return r;
        }
    }
    return r;
}

QStringList activationKindsOfCost(const rules::Cost &cost)
{
    QStringList kinds;
    if (cost.tap) {
        kinds.append(QStringLiteral("TapCost"));
    }
    for (const rules::CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("Sac")) {
            kinds.append(QStringLiteral("SacrificedToPay"));
        } else if (part.kind == QLatin1String("SubCounter") && !part.amountIsX && part.amount >= 2) {
            kinds.append(QStringLiteral("CountersRemovedToPayGE2"));
        }
    }
    kinds.removeDuplicates();
    return kinds;
}

/// Whether the cost is the source's own {T} and nothing else.
static bool isTapOnly(const rules::Cost &cost)
{
    return cost.tap && !cost.untap && cost.mana.isEmpty() && cost.parts.isEmpty() && cost.unknownTokens.isEmpty();
}

/// COMBAT-SAC-SOURCE: whether the cost may move the source off the battlefield (a Sac part), so its block relations
/// have to be copied onto the ability before the payment.
bool costSacrifices(const rules::Cost &cost)
{
    for (const rules::CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("Sac")) {
            return true;
        }
    }
    return false;
}

void noteAbilityActivated(Server_Player *player,
                          const rules::CardScriptLibrary &library,
                          Server_Card *source,
                          Server_Card *token,
                          const QStringList &kinds,
                          bool tappedCostPaid)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !source || !game->getAutomateCardEffects()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::AbilityActivated;
    event.subject = source;
    event.abilityToken = token;
    event.subjectZoneChanges = source->getZoneChanges();
    serverrules::applyPublicIdentity(event, source);
    event.token = source->getDestroyOnZoneChange();
    event.controllerId = player->getPlayerId();
    event.turnPlayerId = game->turn().getActivePlayer();
    event.originZone = source->getZone() ? source->getZone()->getName() : QString();
    event.facts = serverrules::factsOf(library, source, true);
    event.activationKinds = kinds;
    event.tappedCostPaid = tappedCostPaid;
    game->noteTriggerEvent(event);
}

namespace
{
/// Mode$ AbilityCast: @p player put @p ability of @p source on a stack, as @p token. Noted before its cost is paid, so
/// a source that is sacrificed as the cost is seen as it was when the ability was activated.
void noteActivation(Server_Player *player,
                    const rules::CardScriptLibrary &library,
                    Server_Card *source,
                    Server_Card *token,
                    const rules::CardFace &face,
                    const rules::ScriptAbility &ability,
                    const rules::ActivationRestriction &restriction,
                    bool equipAbility = false)
{
    // A mana ability is noted where it is tapped for mana (server_mana). A Mana line that targets or is a loyalty
    // ability is not one (CR 605.1a) and is noted here like any other (#2846).
    if (rules::isManaAbility(face, ability)) {
        return;
    }
    QStringList kinds = activationKindsOfCost(rules::Cost::parse(rules::AbilitiesLinkSpec(ability).cost()));
    if (rules::isLoyaltyAbility(ability)) {
        kinds.append(QStringLiteral("Loyalty"));
    }
    static const QRegularExpression xInCost(QStringLiteral("(^|[ <])X([ >/]|$)"));
    if (xInCost.match(rules::AbilitiesLinkSpec(ability).cost()).hasMatch()) {
        kinds.append(QStringLiteral("XCost")); // HasXManaCost$ True
    }
    if (rules::isNinjutsuAbility(ability)) {
        kinds.append(QStringLiteral("Ninjutsu"));
    }
    if (restriction.boast) {
        kinds.append(QStringLiteral("Boast"));
    }
    if (restriction.powerUp) {
        kinds.append(QStringLiteral("PowerUp"));
    }
    if (restriction.exhaust) {
        kinds.append(QStringLiteral("Exhaust"));
    }
    if (equipAbility) {
        kinds.append(QStringLiteral("Equip")); // Count$ThisTurnActivated_Activated.Equip, the first-equip alt cost
    }
    if (token) {
        token->setOfferedActivationKinds(kinds);
    }
    noteAbilityActivated(player, library, source, token, kinds);
}

/// GAP-LOG: the structured reasons (checkSupport codes) an ability the server won't run was refused for.
void recordActivationGap(Server_Player *player,
                         const rules::CardScriptLibrary &library,
                         Server_Card *source,
                         int abilityIndex,
                         const AbilityActivation &result)
{
    if (result.reason.isEmpty() || !result.unsupported || !player || !source) {
        return;
    }
    Server_Game *game = player->getGame();
    const QString ability = QStringLiteral("A:%1").arg(abilityIndex);
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, source);
    if (choice) {
        const rules::CardFace &face = choice.script->faces[choice.face];
        if (abilityIndex >= 0 && abilityIndex < face.abilities.size()) {
            const QString api = face.abilities[abilityIndex].api;
            if (isManaAbilityLine(face, abilityIndex)) {
                return; // a mana ability is tapped for mana; not a gap
            }
            const rules::FaceSupport support = rules::checkSupport(face);
            QStringList reasons = support.vetoReasons;
            for (const rules::AbilitySupport &a : support.abilities) {
                if (a.source == ability && !a.supported) {
                    reasons += a.reasons;
                }
            }
            if (!reasons.isEmpty()) {
                gaplog::noteResolveGaps(game, reasons, source->getName(), ability, api, QStringLiteral("activate"));
                return;
            }
        }
    }
    gaplog::noteResolveGap(game, QStringLiteral("refused:activate"), source->getName(), ability, {}, result.reason,
                           QStringLiteral("activate"));
}
} // namespace

AbilityActivation activateAbilityImpl(Server_Player *player,
                                      const rules::CardScriptLibrary &library,
                                      Server_Card *source,
                                      int abilityIndex,
                                      GameEventStorage &ges,
                                      bool payCost);

/// TAP-POWER-VALUE reader, defined in libcockatrice_rules statics/combat.cpp (the support check uses the same one).
namespace rules
{
namespace statics
{
bool readTapPowerValue(const ScriptAbility &ability,
                       int &kinds,
                       bool &toughness,
                       int &bonus,
                       QStringList &reasons,
                       const QMap<QString, QString> *svars,
                       QString *validCard,
                       int *powerMultiple);
} // namespace statics
} // namespace rules

namespace rules
{
namespace statics
{
bool readActivations(const ScriptAbility &ability,
                     int &kind,
                     int &minLimit,
                     QString &validCard,
                     bool &yourTurn,
                     bool &noneYet,
                     QStringList &reasons,
                     const QMap<QString, QString> *svars);
} // namespace statics
} // namespace rules

namespace
{
/// ACTIVATIONS: how many times @p source's boast (kind 1, each turn) / exhaust (2) / power-up (3) ability may be
/// activated by @p player now: 1 unless a `Mode$ Activations` static on their battlefield raises it (the largest
/// MinLimit; -1 lifts the limit, for as long as its condition holds). Never less than 1.
int activationsAllowed(Server_Player *player,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *source,
                       int kindWanted)
{
    Server_Game *game = player->getGame();
    const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
    if (!game || !game->getAutomateCardEffects() || !table) {
        return 1;
    }
    int allowed = 1;
    for (const Server_Card *host : table->getCards()) {
        if (host->getFaceDown() || !serverrules::exists(host)) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(library, host);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            if (ability.api != QLatin1String("Activations")) {
                continue;
            }
            int kind = 0;
            int minLimit = 0;
            bool yourTurn = false;
            bool noneYet = false;
            QString validCard;
            QStringList unread;
            if (!rules::statics::readActivations(ability, kind, minLimit, validCard, yourTurn, noneYet, unread,
                                                 &face->svars) ||
                kind != kindWanted || (yourTurn && game->turn().getActivePlayer() != player->getPlayerId())) {
                continue;
            }
            if (!validCard.isEmpty() && rules::ValidSelector::parse(validCard).matches(
                                            serverrules::factsOf(library, source, true, false)) != rules::Match::Yes) {
                continue;
            }
            if (noneYet) {
                const auto history = game->getTurnHistory();
                const std::optional<int> done =
                    history ? history->countActivations(
                                  rules::ValidSelector::parse(QStringLiteral("Card.YouCtrl+withExhaust")),
                                  player->getPlayerId())
                            : std::nullopt;
                if (!done || *done > 0) {
                    continue;
                }
            }
            allowed = minLimit < 0 ? 1000000 : qMax(allowed, minLimit);
        }
    }
    return allowed;
}

/// How many times @p source has used the once-per-object ability @p key: the key itself and every `key#N`. Counted
/// over all of them, not a prefix, since taking back an earlier activation leaves a gap.
int exhaustUses(const Server_Card *source, const QString &key)
{
    const QString prefix = key + QLatin1Char('#');
    int used = source->isExhausted(key) ? 1 : 0;
    for (const QString &held : source->getExhaustedKeys()) {
        used += held.startsWith(prefix) ? 1 : 0;
    }
    return used;
}

/// The first of `key`, `key#1`, ... not yet held.
QString nextExhaustKey(const Server_Card *source, const QString &key)
{
    for (int i = 0;; ++i) {
        const QString candidate = i == 0 ? key : QStringLiteral("%1#%2").arg(key).arg(i);
        if (!source->isExhausted(candidate)) {
            return candidate;
        }
    }
}
} // namespace

int tapPowerValueBonus(const rules::CardScriptLibrary &library, const Server_Card *card, int kinds, bool &toughness)
{
    // The statics that speak for @p card: its own, and those of the creatures on its controller's battlefield that
    // name `Creature.YouCtrl` (every paying creature here is controlled by the player paying).
    QList<const Server_Card *> sources;
    sources.append(card);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    for (const Server_Card *other : zone ? zone->getCards() : QList<Server_Card *>()) {
        if (other != card && !other->getFaceDown() && serverrules::exists(other)) {
            sources.append(other);
        }
    }
    int bonus = 0;
    for (const Server_Card *source : sources) {
        const rules::CardFace *face = serverrules::faceOf(library, source);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            if (ability.api != QLatin1String("TapPowerValue")) {
                continue;
            }
            int readKinds = 0;
            int add = 0;
            int multiple = 0;
            bool tough = false;
            QString validCard;
            QStringList unread;
            if (!rules::statics::readTapPowerValue(ability, readKinds, tough, add, unread, &face->svars, &validCard,
                                                   &multiple) ||
                !(readKinds & kinds)) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
            if (validCard == QLatin1String("Card.Self")) {
                if (source != card) {
                    continue;
                }
            } else if (rules::ValidSelector::parse(validCard).matches(facts) != rules::Match::Yes) {
                continue;
            }
            bonus += add;
            if (multiple > 0 && facts.powerKnown) {
                bonus += multiple * qMax(0, facts.power);
            }
            toughness = toughness || tough;
        }
    }
    return bonus;
}

QString crewCandidates(Server_Player *player,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *vehicle,
                       int needed,
                       QList<CrewCandidate> &out)
{
    // Crew and Saddle share this payment; the paid kind is the source's: a Mount is saddled, anything else crewed.
    const rules::CardFacts sourceFacts = serverrules::factsOf(library, vehicle, true, false);
    const int kind = sourceFacts.types.contains(QStringLiteral("Mount")) ? 2 : 1;
    static const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature.untapped+Other"));
    out.clear();
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
    qint64 available = 0;
    for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
        if (c == vehicle || c->getTapped() || c->getFaceDown() || !serverrules::exists(c)) {
            continue;
        }
        // CANT-ACTION: a `CantCrew` static (e.g. "enchanted creature can't crew Vehicles") removes the candidate.
        if (!serverrules::canCrew(c)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, c, true, false);
        // A creature that is not one yet (an unanimated Vehicle) is not a candidate; a Vehicle animated earlier this
        // turn reads as one through factsOf (EOT types), so it can crew another.
        const rules::Match m = creature.matches(facts);
        if (m == rules::Match::Unknown) {
            return QStringLiteral("can't tell whether %1 is an untapped creature; crew by hand").arg(c->getName());
        }
        if (m != rules::Match::Yes) {
            continue;
        }
        if (!facts.powerKnown) {
            return QStringLiteral("can't tell %1's power; crew by hand").arg(c->getName());
        }
        // TAP-POWER-VALUE: a face-up creature's own `Mode$ TapPowerValue` statics for this kind of payment.
        int power = facts.power;
        bool useToughness = false;
        const int bonus = tapPowerValueBonus(library, c, kind, useToughness);
        if (useToughness) {
            power = facts.toughness;
        }
        power = qMax(0, power + bonus);
        out.append({c, power});
        available += power;
    }
    if (available < needed) {
        return QStringLiteral("your untapped creatures have total power %1; crewing needs %2")
            .arg(available)
            .arg(needed);
    }
    if (out.size() > 100) {
        return QStringLiteral("too many creatures to list; crew by hand");
    }
    return {};
}

AbilityActivation activateAbility(Server_Player *player,
                                  const rules::CardScriptLibrary &library,
                                  Server_Card *source,
                                  int abilityIndex,
                                  GameEventStorage &ges,
                                  bool payCost)
{
    // GAP-LOG: every refusal of Command_ActivateAbility passes through here.
    gaplog::GapScope scope(player ? player->getGame() : nullptr, source ? source->getName() : QString(),
                           QStringLiteral("A:%1").arg(abilityIndex), {}, player);
    const AbilityActivation result = activateAbilityImpl(player, library, source, abilityIndex, ges, payCost);
    recordActivationGap(player, library, source, abilityIndex, result);
    return result;
}

AbilityActivation activateAbilityImpl(Server_Player *player,
                                      const rules::CardScriptLibrary &library,
                                      Server_Card *source,
                                      int abilityIndex,
                                      GameEventStorage &ges,
                                      bool payCost)
{
    AbilityActivation result;
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (player && player->getGame()) {
        evalScope.emplace(player->getGame(), library);
    }
    if (source->getFaceDown()) {
        return refused(result, QStringLiteral("face-down permanents are activated by hand"), true);
    }
    result.cardName = source->getName();
    if (!serverrules::exists(source)) {
        return refused(result, QStringLiteral("%1 is phased out").arg(source->getName()), false); // PHASING
    }
    const QString sourceZone = source->getZone() ? source->getZone()->getName() : QString();
    if ((sourceZone == QLatin1String(ZoneNames::TABLE) || sourceZone == QLatin1String(ZoneNames::GRAVE)) &&
        player->getGame()->getAutomateCardEffects()) {
        const AbilityLoss loss = abilityLossOf(player->getGame(), library, source);
        if (loss.kind == AbilityLossKind::Lost) {
            return refused(result, QStringLiteral("%1 has lost all abilities").arg(source->getName()), false);
        }
        if (loss.kind == AbilityLossKind::Unknown) {
            return refused(result,
                           QStringLiteral("%1 may have lost its abilities; resolve it by hand").arg(source->getName()),
                           true);
        }
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, source);
    if (!choice.script) {
        return refused(result, QStringLiteral("no card script for this card"), true);
    }
    if (!choice) {
        return refused(result, QStringLiteral("split card: activate the half you mean by hand"), true);
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    const AbilityRefusal refusal = checkAbility(face, abilityIndex);
    if (!refusal.reason.isEmpty()) {
        return refused(result, refusal.reason, refusal.unsupported);
    }
    // M5c: an Animate's `RemoveThisAbility$ True` hides the ability that made it while its buff stands.
    {
        const Server_Player *holder =
            source->getZone() ? qobject_cast<Server_Player *>(source->getZone()->getPlayer()) : nullptr;
        for (const EndOfTurnBuff &buff : player->getGame()->buffs().getEotBuffs()) {
            if (buff.removedAbilityIndex == abilityIndex && holder && buff.targetPlayerId == holder->getPlayerId() &&
                buff.targetCardId == source->getId()) {
                return refused(result, QStringLiteral("%1 no longer has this ability").arg(source->getName()), false);
            }
        }
    }
    rules::ScriptAbility ability;
    rules::AttachSpec::activatedAbility(face, abilityIndex, ability);
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(ability, &face.svars);
    if (rules::AbilitiesLinkSpec(ability).hasActivationGameTypes() && !player->getGame()->getCommanderRules()) {
        // FORMAT-ACTIVATION: the line is legal only in Commander (the one format the server models).
        return refused(result, QStringLiteral("%1 can only be activated in a Commander game").arg(source->getName()),
                       false);
    }
    {
        // I6: `Activator$` says who may activate (any player, only opponents, the controller off their own turn);
        // without it only the controller does. Effects read "you" as the activator.
        const auto *controller = source->getZone() ? source->getZone()->getPlayer() : player;
        // `Player.EnchantedController`: the controller of the permanent this one is attached to.
        const Server_Card *host = source->getParentCard();
        const bool hostControlled = host && host->getZone() && host->getZone()->getPlayer() == player;
        // `Player.Owner`: the player who owns this permanent, whoever controls it now.
        const bool isOwner = source->getOwnerPlayerId() == player->getPlayerId();
        if (!restriction.activatorAllows(controller == player,
                                         player->getGame()->turn().getActivePlayer() == player->getPlayerId(),
                                         hostControlled, isOwner)) {
            return refused(result,
                           controller == player
                               ? QStringLiteral("%1 can't be activated by its controller now").arg(source->getName())
                               : QStringLiteral("only %1's controller can activate that").arg(source->getName()),
                           false);
        }
    }
    if (!activationZoneAllows(ability, sourceZone)) {
        // Manual play still works; this only keeps an ability from being put on the stack from a zone it cannot use.
        return refused(
            result,
            QStringLiteral("%1 can only be activated from %2").arg(source->getName(), activationZoneText(ability)),
            false);
    }
    if (restriction.sorcerySpeed && sourceZone == QLatin1String(ZoneNames::GRAVE) &&
        rules::AbilitiesLinkSpec(ability).activationZone().contains(QLatin1String("Graveyard"))) {
        // CR 702.97a (Scavenge), 702.184a (Renew) and the like: "Activate only as a sorcery" from the graveyard. The
        // cost exiles the card, so unlike the battlefield's advisory timing it is refused before anything is paid.
        const Server_Game *game = player->getGame();
        if (game->turn().getActivePlayer() != player->getPlayerId() ||
            !TurnService::isMainPhase(game->turn().getActivePhase()) || !game->stack().getStackOrder().isEmpty()) {
            return refused(result,
                           QStringLiteral("%1 can only be activated as a sorcery (your main phase, empty stack)")
                               .arg(source->getName()),
                           false);
        }
    }
    if (const QString forbidden = serverrules::activationRefusal(player->getGame(), library, player->getPlayerId(),
                                                                 source, &ability, false, &face);
        !forbidden.isEmpty()) {
        // CAST-RESTRICT: CantBeActivated. Manual play still works; only the automated activation is refused.
        return refused(result, forbidden, false);
    }
    {
        // KW-CLASS: an activation condition (IsPresent$ / CheckSVar$), e.g. the level a Class must be at to gain the
        // next one, is judged when the ability is activated. Manual play still works; only the automated activation is
        // refused.
        const rules::StaticCondition gate = rules::StaticCondition::parseParams(ability);
        if (gate.conditional && gate.isSupported()) {
            const QList<Server_Player *> players = serverrules::livePlayers(player->getGame());
            rules::BoardView board = serverrules::buildBoard(players, library, player, source,
                                                             serverrules::anyTypeChangingStatic(players, library));
            const rules::CardFacts own = serverrules::factsOf(library, source, true, true);
            if (own.countersKnown) {
                board.sourceCounters = own.counters;
            }
            {
                // "Opponents attacked this combat" (Nemesis Phoenix): the distinct other players the activator's live
                // attacks aim at, a planeswalker or battle counting for its controller. Read from the combat, not the
                // turn's history, which spans every combat and misses creatures put onto the battlefield attacking.
                QSet<int> defenders;
                for (const CombatAttack &attack : player->getGame()->getCombat().getAttacks()) {
                    if (attack.attackerPlayerId == player->getPlayerId() &&
                        attack.defenderPlayerId != player->getPlayerId()) {
                        defenders.insert(attack.defenderPlayerId);
                    }
                }
                board.triggerOpponentsAttackedCount = int(defenders.size());
            }
            if (gate.evaluate(gate.measure(board, face.svars)) == rules::Match::No) {
                return refused(
                    result,
                    QStringLiteral("%1 can't be activated now (its condition is not met)").arg(source->getName()),
                    false);
            }
        }
    }
    const bool loyaltyAbility = rules::isLoyaltyAbility(ability);
    if (loyaltyAbility && source->getLoyaltyActCount(player->getGame()->getTurnEpoch()) >=
                              serverrules::loyaltyActivationLimit(player->getGame(), library, source)) {
        // One loyalty ability per planeswalker per turn (more with NumLoyaltyAct); manual play (moving the counters by
        // hand) still works.
        return refused(result, QStringLiteral("%1 already used a loyalty ability this turn").arg(source->getName()),
                       false);
    }
    {
        // t8-1042: `Mill<N>` in the cost (CR 118.3, 602.2b): the library must hold N cards to pay it.
        const int millCost = serverrules::millCostOf(rules::Cost::parse(rules::AbilitiesLinkSpec(ability).cost()));
        if (millCost > 0 && serverrules::millableCards(player) < millCost) {
            return refused(result,
                           QStringLiteral("%1 can't be activated: your library has fewer than %2 cards to mill")
                               .arg(source->getName())
                               .arg(millCost),
                           false);
        }
    }
    const int epoch = player->getGame()->getTurnEpoch();
    int activationLimit = restriction.limit;
    if (!restriction.limitText.isEmpty()) {
        // ACTIVATION-LIMIT: a count limit is worked out against the board as it is now.
        const QList<Server_Player *> players = serverrules::livePlayers(player->getGame());
        rules::BoardView board = serverrules::buildBoard(players, library, player, source,
                                                         serverrules::anyTypeChangingStatic(players, library));
        const std::optional<int> computed =
            rules::CountExpr::parseAmount(restriction.limitText, face.svars).evaluate(board);
        if (!computed) {
            return refused(result,
                           QStringLiteral("%1 can only be activated by hand: its activation limit can't be counted "
                                          "now")
                               .arg(source->getName()),
                           false);
        }
        activationLimit = qMax(0, *computed);
    }
    if ((activationLimit > 0 || !restriction.limitText.isEmpty()) &&
        source->getActivationCount(abilityIndex, epoch) >= activationLimit) {
        // ACTIVATION-LIMIT: refused like the loyalty limit; the counters are not touched, and play by hand still works.
        return refused(result,
                       QStringLiteral("%1 can only activate this ability %2 time(s) each turn")
                           .arg(source->getName())
                           .arg(activationLimit),
                       false);
    }
    const QString exhaustKey = QStringLiteral("A:%1").arg(abilityIndex);
    if (restriction.exhaust && exhaustUses(source, exhaustKey) >= activationsAllowed(player, library, source, 2)) {
        // EXHAUST (CR 702.177): once per object; play by hand still works.
        return refused(result, QStringLiteral("%1 already used that exhaust ability").arg(source->getName()), false);
    }
    if (restriction.powerUp && exhaustUses(source, exhaustKey) >= activationsAllowed(player, library, source, 3)) {
        // POWER-UP: once per object, like Exhaust; play by hand still works.
        return refused(result, QStringLiteral("%1 already used that power-up ability").arg(source->getName()), false);
    }
    if (restriction.oncePerGame && source->isExhausted(exhaustKey)) {
        // ONCE-PER-GAME: "Activate only once" is once per object, like Exhaust; play by hand still works.
        return refused(result, QStringLiteral("%1 can only activate this ability once").arg(source->getName()), false);
    }
    if (restriction.boast) {
        // BOAST (CR 702.142): only if the creature attacked this turn, and once each turn.
        if (!attackedThisTurn(player->getGame(), source)) {
            return refused(result, QStringLiteral("%1 can only boast if it attacked this turn").arg(source->getName()),
                           false);
        }
        if (source->getActivationCount(abilityIndex, epoch) >= activationsAllowed(player, library, source, 1)) {
            return refused(result, QStringLiteral("%1 already boasted this turn").arg(source->getName()), false);
        }
    }
    bool combatNumberUnsure = false;
    if (const QString why = phaseRefusal(player->getGame(), restriction, source->getName(),
                                         QStringLiteral("activate this ability"), combatNumberUnsure);
        !why.isEmpty()) {
        return refused(result, why, false);
    }
    if (restriction.blessing && !player->getGame()->hasCitysBlessing(player->getPlayerId())) {
        return refused(
            result, QStringLiteral("%1 can only be activated if you have the city's blessing").arg(source->getName()),
            false);
    }
    rules::Cost loyaltyCost;
    bool loyaltyOnly = false;
    if (loyaltyAbility) {
        loyaltyCost = rules::Cost::parse(rules::AbilitiesLinkSpec(ability).cost());
        loyaltyOnly = (loyaltyCost.loyaltyDelta().has_value() || loyaltyCost.hasLoyaltyX()) &&
                      loyaltyCost.mana.isEmpty() && !loyaltyCost.tap && !loyaltyCost.untap &&
                      loyaltyCost.parts.size() == 1 && loyaltyCost.unknownTokens.isEmpty();
        // CR 606.6: no loyalty ability whose cost would take loyalty below 0. Refused only where the server pays the
        // loyalty cost (a loyalty-only cost, or pay_cost); play by hand is untouched.
        if ((loyaltyOnly || payCost) && loyaltyCost.loyaltyDelta().has_value() && *loyaltyCost.loyaltyDelta() < 0 &&
            source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0) +
                    *loyaltyCost.loyaltyDelta() <
                0) {
            return refused(result, QStringLiteral("%1 does not have enough loyalty counters").arg(source->getName()),
                           false);
        }
    }
    if (ability.api == QLatin1String("Crew") || ability.api == QLatin1String("Saddle")) {
        // KW-SADDLE shares this cost: the same tap-creatures-of-total-power-N payment (CR 702.171a).
        // KW-CREW-COST (CR 702.122, 602.2b): tapping the crew is the cost, so it is chosen as the ability is activated
        // and an activation that cannot be paid never reaches the stack. Manual play (tapping by hand) is untouched.
        bool numeric = false;
        const int needed = rules::AbilitiesLinkSpec(ability).crewPower().trimmed().toInt(&numeric);
        if (!numeric || needed < 0 || sourceZone != QLatin1String(ZoneNames::TABLE)) {
            return refused(result, QStringLiteral("this Crew is not one the server reads; crew by hand"), true);
        }
        if (player->getGame()->getPendingResolve()) {
            return refused(result, QStringLiteral("another question is waiting for an answer; answer it, then crew"),
                           false);
        }
        const QString why = crewCandidates(player, library, source, needed, result.crewOptions);
        if (!why.isEmpty()) {
            result.crewOptions.clear();
            return refused(result, why, false);
        }
        result.crewNeeded = needed;
    }
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
    if (!stack) {
        return refused(result, QStringLiteral("there is no stack to put the ability on"), true);
    }
    evalScope.reset();
    // Script-made tokens (Clue, Food, Blood, Incubator...) have no cardsfolder entry, so the stack offer must carry
    // the source's tokenScript for chooseFace() during cost payment, target checks and resolution.
    const QString tokenScript = source->getCopyOf().isEmpty() ? source->getTokenScript() : QString();
    Server_Card *token = effectsupport::createAbilityOffer(
        player, stack, {source->getName(), source->getProviderId(), tokenScript},
        annotationFor(ability, source->getName()), AbilityTokenMark{source, abilityIndex, -1}, ges);
    token->setActiveFace(source->getActiveFace());
    // The source's chosen values stay readable on the ability after a cost sacrifices it (Floating Shield's
    // `Gains$ ChosenColor` reads the colour chosen for the permanent that is gone by resolve time).
    token->setChosenColor(source->getChosenColor());
    // Its keywords can be granted (an Equipment's Deathtouch and Lifelink) and leave with it when the cost or a
    // state-based action moves it off the battlefield; keep the facts so its damage still reads them.
    if (source->getZone() && source->getZone()->getName() == ZoneNames::TABLE && !source->getFaceDown()) {
        token->setOfferedSourceFacts(serverrules::factsOf(library, source, source->getZone()->getPlayer() == player));
    }
    // COMBAT-SAC-SOURCE: a cost that may sacrifice the source still lets the target check read its block relations:
    // copy them onto the ability now, before the payment (fillCombatRelations reads them once it is gone).
    if (costSacrifices(rules::Cost::parse(rules::AbilitiesLinkSpec(ability).cost()))) {
        serverrules::snapshotCombatRelations(token, source, player->getGame());
    }
    result.token = token;
    result.loyaltyOnlyCost = loyaltyOnly;
    result.tapOnlyCost = isTapOnly(rules::Cost::parse(rules::AbilitiesLinkSpec(ability).cost()));
    if (restriction.limit > 0 || !restriction.limitText.isEmpty() || restriction.boast ||
        rules::chainReadsActivationCount(ability, face.svars)) {
        source->addActivation(abilityIndex, epoch);
        token->setActivationCounted(true,
                                    epoch); // given back if the token is declined (Server_Player::onCardBeingMoved)
    }
    if (restriction.exhaust) {
        source->exhaust(nextExhaustKey(source, exhaustKey), token);
        player->getGame()->notePlayerEvent(rules::TriggerSpec::Event::ExhaustActivated, player->getPlayerId());
    }
    if (restriction.powerUp || restriction.oncePerGame) {
        source->exhaust(restriction.powerUp ? nextExhaustKey(source, exhaustKey) : exhaustKey, token);
    }
    {
        rules::ScriptAbility keywordAbility;
        rules::AttachSpec::Equip equipKeyword;
        const bool equipActivated =
            abilityIndex >= face.abilities.size() &&
            rules::AttachSpec::activatedAbility(face, abilityIndex, keywordAbility, &equipKeyword) &&
            !equipKeyword.costText.isEmpty() && !equipKeyword.fortify;
        noteActivation(player, library, source, token, face, ability, restriction, equipActivated);
    }
    if (combatNumberUnsure) {
        result.advisory = QStringLiteral("normally only in the turn's first combat");
    }
    if (loyaltyAbility || restriction.sorcerySpeed) {
        // Advisory only: the ability is on the stack either way.
        const Server_Game *game = player->getGame();
        const int phase = game->turn().getActivePhase();
        bool otherOnStack = false;
        for (const StackRef &ref : game->stack().getStackOrder()) {
            otherOnStack |= !(ref.playerId == player->getPlayerId() && ref.cardId == token->getId());
        }
        // An Equip keyword ability; the Crew, Station, Saddle and Craft keywords are indexed after the Equip ones.
        rules::ScriptAbility keywordAbility;
        rules::AttachSpec::Equip equip;
        const bool equipAbility = abilityIndex >= face.abilities.size() &&
                                  rules::AttachSpec::activatedAbility(face, abilityIndex, keywordAbility, &equip) &&
                                  !equip.costText.isEmpty() && !equip.fortify;
        const bool instantSpeed =
            (loyaltyAbility || equipAbility) &&
            serverrules::activationHasFlash(player->getGame(), library, player->getPlayerId(), source, equipAbility);
        if (!instantSpeed && (game->turn().getActivePlayer() != player->getPlayerId() ||
                              !TurnService::isMainPhase(phase) || otherOnStack)) {
            result.advisory = QStringLiteral("sorcery speed: normally only in your main phase with an empty stack");
        }
    }
    return result;
}

QString grantedAbilityRefusal(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              int activatorId,
                              const Server_Card *source,
                              const GrantedActivatedAbility &granted)
{
    if (const QString forbidden =
            serverrules::activationRefusal(game, library, activatorId, source, &granted.line, false, granted.face);
        !forbidden.isEmpty()) {
        return forbidden;
    }
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(granted.line);
    if (rules::AbilitiesLinkSpec(granted.line).hasActivationGameTypes() && !game->getCommanderRules()) {
        return QStringLiteral("%1 can only be activated in a Commander game").arg(source->getName());
    }
    if (restriction.exhaust && source->isExhausted(granted.key)) {
        return QStringLiteral("%1 already used that exhaust ability").arg(source->getName());
    }
    if (restriction.oncePerGame && source->isExhausted(QStringLiteral("G:%1").arg(granted.key))) {
        // ONCE-PER-GAME: "Activate only once" on a granted ability is once per receiving permanent, like Exhaust.
        return QStringLiteral("%1 can only activate this ability once").arg(source->getName());
    }
    if (restriction.blessing && !game->hasCitysBlessing(activatorId)) {
        return QStringLiteral("%1 can only be activated if you have the city's blessing").arg(source->getName());
    }
    const int epoch = game->getTurnEpoch();
    // D2: ActivationLimit$ on the granted ability, or the granting static's GainsAbilitiesLimitPerTurn$, counted per
    // receiving permanent and grant; play by hand still works. The tighter cap holds when both are given.
    const int limit = rules::grantedActivationLimit(restriction.limit, granted.limitPerTurn);
    if (limit > 0 && source->getActivationCount(
                         grantedAbilityLimitKey(grantedAbilityToken(*granted.face, granted.svar)), epoch) >= limit) {
        return QStringLiteral("%1 can only activate this ability %2 time(s) each turn")
            .arg(source->getName())
            .arg(limit);
    }
    // R2c1: a planeswalker given a loyalty ability counts it against its one-per-turn limit like a printed one, and
    // may not pay more loyalty than it has (CR 606.6).
    if (rules::isLoyaltyAbility(granted.line)) {
        if (source->getLoyaltyActCount(epoch) >= serverrules::loyaltyActivationLimit(game, library, source)) {
            return QStringLiteral("%1 already used a loyalty ability this turn").arg(source->getName());
        }
        const std::optional<int> delta =
            rules::Cost::parse(rules::AbilitiesLinkSpec(granted.line).cost()).loyaltyDelta();
        if (delta && *delta < 0 &&
            source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0) + *delta < 0) {
            return QStringLiteral("%1 does not have enough loyalty counters").arg(source->getName());
        }
    }
    // GRANTED-COST: the untap symbol and counter removal can't be paid: nothing to activate (CR 602.1a).
    const rules::Cost cost = rules::Cost::parse(rules::AbilitiesLinkSpec(granted.line).cost());
    if (const auto *activator = qobject_cast<Server_Player *>(game->getPlayer(activatorId))) {
        return grantedSelfCostRefusal(game, library, activator, source, cost);
    }
    return {};
}

AbilityActivation activateGrantedAbility(Server_Player *player,
                                         const rules::CardScriptLibrary &library,
                                         Server_Card *source,
                                         const QString &key,
                                         GameEventStorage &ges)
{
    gaplog::GapScope scope(player ? player->getGame() : nullptr, source ? source->getName() : QString(), key, {},
                           player);
    AbilityActivation result;
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (player && player->getGame()) {
        evalScope.emplace(player->getGame(), library);
    }
    if (source->getFaceDown()) {
        return refused(result, QStringLiteral("face-down permanents are activated by hand"), true);
    }
    result.cardName = source->getName();
    if (!serverrules::exists(source)) {
        return refused(result, QStringLiteral("%1 is phased out").arg(source->getName()), false);
    }
    Server_Game *game = player->getGame();
    GrantedActivatedAbility granted;
    bool found = false;
    for (const GrantedActivatedAbility &candidate : grantedAbilitiesOf(game, library, source)) {
        if (candidate.key == key) {
            granted = candidate;
            found = true;
            break;
        }
    }
    if (!found) {
        return refused(result, QStringLiteral("%1 does not have that ability right now").arg(source->getName()), false);
    }
    // ACTIVATION-ZONE: the line's own ActivationZone$ says where it may be activated (an Effect's emblem ability in
    // the command zone, an Animate's grant on a card kept in exile, t8-507); without one it is the battlefield.
    const QString sourceZone = source->getZone() ? source->getZone()->getName() : QString();
    if (sourceZone.isEmpty() || !activationZoneAllows(granted.line, sourceZone)) {
        return refused(result,
                       QStringLiteral("%1 can only be activated from %2")
                           .arg(source->getName(),
                                rules::AbilitiesLinkSpec(granted.line).activationZone().trimmed().isEmpty()
                                    ? QStringLiteral("the battlefield")
                                    : rules::AbilitiesLinkSpec(granted.line).activationZone().trimmed().toLower()),
                       false);
    }
    if (const QString refusal = grantedAbilityRefusal(game, library, player->getPlayerId(), source, granted);
        !refusal.isEmpty()) {
        return refused(result, refusal, false);
    }
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(granted.line);
    const QString grantToken = grantedAbilityToken(*granted.face, granted.svar);
    const int limitKey = grantedAbilityLimitKey(grantToken);
    const int epoch = game->getTurnEpoch();
    // The tighter of the granted line's ActivationLimit$ and the granting static's GainsAbilitiesLimitPerTurn$.
    const int limit = rules::grantedActivationLimit(restriction.limit, granted.limitPerTurn);
    // R2c1: a planeswalker's loyalty cost has nothing to choose, so the server pays it (CR 606.4).
    const bool loyaltyAbility = rules::isLoyaltyAbility(granted.line);
    const rules::Cost loyaltyCost = rules::Cost::parse(rules::AbilitiesLinkSpec(granted.line).cost());
    // LOYALTY-X: a `SubCounter<X/LOYALTY>` cost is paid here too, with the X sent with the activation.
    const bool loyaltyOnly = loyaltyAbility && (loyaltyCost.loyaltyDelta().has_value() ||
                                                (loyaltyCost.hasLoyaltyX() && loyaltyCost.mana.xCount() == 0));
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
    if (!stack) {
        return refused(result, QStringLiteral("there is no stack to put the ability on"), true);
    }
    evalScope.reset();
    Server_Card *token = effectsupport::createAbilityOffer(
        player, stack, {source->getName(), source->getProviderId()}, annotationFor(granted.line, source->getName()),
        AbilityTokenMark{source, rules::kGrantedAbilityOffer, -1, const_cast<Server_Card *>(granted.grantor)}, ges);
    token->setActiveFace(source->getActiveFace());
    token->setOfferedTriggerSvar(grantToken);
    if (source->getZone() && source->getZone()->getName() == ZoneNames::TABLE && !source->getFaceDown()) {
        token->setOfferedSourceFacts(serverrules::factsOf(library, source, source->getZone()->getPlayer() == player));
    }
    // COMBAT-SAC-SOURCE: the same copy as a printed ability, before a cost that may sacrifice the source is paid.
    if (costSacrifices(rules::Cost::parse(rules::AbilitiesLinkSpec(granted.line).cost()))) {
        serverrules::snapshotCombatRelations(token, source, player->getGame());
    }
    result.token = token;
    // GRANTED-COST: a cost that is only `Q` / counter removal has nothing to choose either, so it is paid here too.
    const rules::Cost selfCost = rules::Cost::parse(rules::AbilitiesLinkSpec(granted.line).cost());
    const rules::Cost selfRest = selfCost.withoutGrantPaid();
    result.loyaltyOnlyCost = loyaltyOnly || (selfRest.parts.isEmpty() && !selfRest.tap && selfRest.mana.isEmpty() &&
                                             (selfCost.untap || !selfCost.parts.isEmpty()));
    result.tapOnlyCost = isTapOnly(selfCost);
    if (limit > 0) {
        source->addActivation(limitKey, epoch);
        token->setActivationCounted(true,
                                    epoch); // given back if the token is declined (Server_Player::onCardBeingMoved)
    }
    if (restriction.exhaust) {
        source->exhaust(key, token);
        player->getGame()->notePlayerEvent(rules::TriggerSpec::Event::ExhaustActivated, player->getPlayerId());
    }
    if (restriction.oncePerGame) {
        source->exhaust(QStringLiteral("G:%1").arg(key), token);
    }
    noteActivation(player, library, source, token, *granted.face, granted.line, restriction);
    if (loyaltyAbility || restriction.sorcerySpeed) {
        const int phase = game->turn().getActivePhase();
        bool otherOnStack = false;
        for (const StackRef &ref : game->stack().getStackOrder()) {
            otherOnStack |= !(ref.playerId == player->getPlayerId() && ref.cardId == token->getId());
        }
        if (game->turn().getActivePlayer() != player->getPlayerId() || !TurnService::isMainPhase(phase) ||
            otherOnStack) {
            result.advisory = QStringLiteral("sorcery speed: normally only in your main phase with an empty stack");
        }
    }
    return result;
}

CyclingCheck checkCycling(const rules::CardScriptLibrary &library, Server_Card *card, int typeChoice)
{
    CyclingCheck check;
    if (card->getFaceDown()) {
        check.reason = QStringLiteral("face-down cards are cycled by hand");
        check.unsupported = true;
        return check;
    }
    // #3911: only reads, so the board is worked out once for the card's own face and what it is granted.
    const Server_CardZone *checkedZone = card->getZone();
    const serverrules::BoardEvalScope evalScope(
        checkedZone && checkedZone->getPlayer() ? checkedZone->getPlayer()->getGame() : nullptr, library);
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, card);
    if (!choice.script) {
        check.reason = QStringLiteral("no card script for this card");
        check.unsupported = true;
        return check;
    }
    if (!choice) {
        check.reason = QStringLiteral("split card: cycle the half you mean by hand");
        check.unsupported = true;
        return check;
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    QStringList problems;
    int typeIndex = 0;
    bool firstType = true;
    // ZONE-KEYWORDS: the Cycling a static on the battlefield gives this card in hand, after its printed keywords.
    QStringList lines = face.keywords;
    const qsizetype printedLines = lines.size();
    if (card->getZone() && card->getZone()->getPlayer()) {
        const GrantedKeywords granted = grantedHandKeywordsOf(card->getZone()->getPlayer()->getGame(), library, card);
        lines.append(granted.keywords);
        // An undecidable grant could only be the plain Cycling the typeChoice 0 path looks for; it never blocks a
        // printed or granted TypeCycling the player picked.
        if (granted.unknown && typeChoice == 0) {
            problems << QStringLiteral("a keyword grant the server cannot decide");
        }
    }
    for (qsizetype lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        const QString &line = lines.at(lineIndex);
        const QString grantedLine = lineIndex >= printedLines ? line : QString();
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind == rules::AltCastSpec::TypeCycling) {
            const int index = typeIndex++;
            if (index >= rules::kTypeCyclingOfferLimit - rules::kTypeCyclingOfferBase) {
                continue;
            }
            const bool wanted = typeChoice > 0 ? index == typeChoice - 1 : firstType;
            if (!wanted) {
                continue;
            }
            firstType = false;
            // A search the server can't run keeps the keyword manual; it is not the line asked for, so keep looking.
            const rules::ScriptAbility link = spec.typeCyclingLink();
            if (!spec.isSupported() || !rules::checkAbilityLink(link).isEmpty()) {
                problems << spec.reasons;
                problems << rules::checkAbilityLink(link);
                continue;
            }
            if (typeChoice > 0) {
                check.cost = spec.cost;
                check.search = true;
                check.searchIndex = index;
                check.cardType = spec.cardType;
                check.grantedLine = grantedLine;
                return check;
            }
            // typeChoice 0 prefers a plain Cycling line, found below or earlier; remember this one.
            if (!check.search) {
                check.cost = spec.cost;
                check.search = true;
                check.searchIndex = index;
                check.cardType = spec.cardType;
                check.grantedLine = grantedLine;
            }
        } else if (spec.kind == rules::AltCastSpec::Cycling && typeChoice == 0) {
            if (spec.isSupported()) {
                check = CyclingCheck();
                check.cost = spec.cost;
                return check;
            }
            problems << spec.reasons;
        }
    }
    if (check.search) {
        return check;
    }
    check.unsupported = true;
    if (!problems.isEmpty()) {
        check.reason =
            QStringLiteral("a cycling line the server cannot run (%1)").arg(problems.join(QStringLiteral(", ")));
    } else if (typeChoice > 0) {
        check.reason = QStringLiteral("this card has no such typecycling the server can run");
    } else {
        check.reason = QStringLiteral("this card has no cycling");
        check.unsupported = false;
    }
    return check;
}
