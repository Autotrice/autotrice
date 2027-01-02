#include "server_mana.h"

#include "effect_handler.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_damage.h"
#include "effect_support_identity.h"
#include "effect_support_move_verdict.h"
#include "effect_support_offer_lifecycle.h"
#include "effect_support_replacement_gates.h"
#include "effect_support_untap_face_up.h"
#include "effects/damage_planner.h"
#include "effects/exiled_with.h"
#include "server_abilities.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cast_options.h"
#include "server_cast_preview.h"
#include "server_cast_restrictions.h"
#include "server_combat.h"
#include "server_cost_parts.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_life_statics.h"
#include "server_lost_abilities.h"
#include "server_mill_cost.h"
#include "server_mutators.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QHash>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card_mana.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_number.h>
#include <libcockatrice/rules/cost_words.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/line_filters.h>
#include <libcockatrice/rules/link_specs/abilities_link_spec.h>
#include <libcockatrice/rules/link_specs/mana_link_spec.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/mana_convert_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/triggers/event_params.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <tuple>

namespace
{
/// The face's mana abilities, then those a static grants right now (GRANTED-ABILITIES S2), always last.
/// Two-half abilities (`ManaAbility::upgraded`): the board picks which half a tap produces, before anything reads the
/// ability. A gate that can't be told leaves the ability unsupported.
void applyUpgrades(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   const Server_Card *card,
                   const rules::CardFace &face,
                   QList<rules::ManaAbility> &abilities)
{
    const Server_CardZone *zone = card->getZone();
    auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    for (rules::ManaAbility &ability : abilities) {
        if (!ability.upgraded || !controller || zone->getName() != ZoneNames::TABLE) {
            continue;
        }
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        rules::BoardView board = serverrules::buildBoard(players, library, controller, card,
                                                         serverrules::anyTypeChangingStatic(players, library));
        const rules::CardFacts own = serverrules::factsOf(library, card, true, true);
        if (!card->getFaceDown() && own.countersKnown) {
            board.sourceCounters = own.counters; // the gate may count the source's own counters
        }
        const rules::Match match = ability.upgradeWhen.evaluate(ability.upgradeWhen.measure(board, face.svars));
        if (match == rules::Match::Unknown) {
            ability.unsupported << QStringLiteral("condition:unknown");
        } else if (match == rules::Match::Yes) {
            const std::shared_ptr<const rules::ManaAbility> half = ability.upgraded;
            ability.fixed = half->fixed;
            ability.choose = half->choose;
            ability.options = half->options;
            ability.amount = half->amount;
            ability.commanderIdentity = half->commanderIdentity;
            ability.chosenColor = half->chosenColor;
            ability.anyDifferent = half->anyDifferent;
            ability.singleColor = half->singleColor;
            ability.doublePool = half->doublePool;
            ability.counted = half->counted;
            ability.count = half->count;
            ability.eachColor = half->eachColor;
            ability.eachColorValid = half->eachColorValid;
        }
    }
}

/// Public display name for refusal/warning text so face-down permanents (e.g. basic lands) never leak their name.
QString publicCardName(const Server_Card *card)
{
    const serverrules::CardPublicIdentity identity = serverrules::publicIdentityOf(card);
    return identity.faceDown ? QStringLiteral("a face-down permanent") : identity.name;
}

/// A face-down permanent has no abilities of its own, but a type change that makes it a land with a basic land type
/// (Yedora, Grave Gardener's "Forest land") gives it that type's intrinsic mana ability (CR 305.6).
bool faceDownBasicLand(Server_Game *game, const Server_Card *card)
{
    const Server_CardZone *zone = card->getZone();
    if (!game || !card->getFaceDown() || !zone || !zone->getPlayer() || zone->getName() != ZoneNames::TABLE) {
        return false;
    }
    QStringList types{QStringLiteral("Creature")};
    if (!game->buffs().eotApplyTypes(zone->getPlayer()->getPlayerId(), card->getId(), types)) {
        return false;
    }
    return types.contains(QStringLiteral("Land"));
}

/// The face whose mana abilities @p card has: an empty face for a face-down basic land (so only its granted
/// basic-land abilities are read, never the hidden face), else textBoxFaceOf (which resolves copies, copy
/// exceptions, merged permanents, tokens and text-box swaps). Null when face-down (not a basic land) or unreadable.
const rules::CardFace *
effectiveManaFaceOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card) {
        return nullptr;
    }
    static const rules::CardFace kBareFace;
    if (card->getFaceDown()) {
        return faceDownBasicLand(game, card) ? &kBareFace : nullptr;
    }
    return serverrules::textBoxFaceOf(library, card);
}

QList<rules::ManaAbility> everyManaAbilityOf(Server_Game *game,
                                             const rules::CardScriptLibrary &library,
                                             const Server_Card *card,
                                             const rules::CardFace &printedFace,
                                             bool ignoreUnknownLoss = false)
{
    static const rules::CardFace bareFace;
    const rules::CardFace &face = card->getFaceDown() ? bareFace : printedFace;
    const AbilityLoss loss =
        (game && game->getAutomateCardEffects()) ? abilityLossOf(game, library, card) : AbilityLoss{};
    if (!ignoreUnknownLoss && loss.kind == AbilityLossKind::Unknown) {
        return {};
    }
    // Each type grant layers on in order: `RemoveLandTypes$ True` (Blood Moon) drops the land subtypes (and their
    // intrinsic abilities) first, and when it makes the land a basic type (CR 305.7) the land's own mana abilities go.
    QStringList printed = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (!card->getFaceDown() && !card->getCopyOf().isEmpty()) {
        card->getCopyMods().applyToTypes(printed);
    }
    bool setsBasic = false;
    serverrules::applyTypeGrants(printed, serverrules::typeGrantsOf(library, card), &setsBasic);
    rules::CardFace shown = face;
    if (loss.kind == AbilityLossKind::Lost) {
        static const QSet<QString> basicLandTypes = {QStringLiteral("Plains"), QStringLiteral("Island"),
                                                     QStringLiteral("Swamp"), QStringLiteral("Mountain"),
                                                     QStringLiteral("Forest")};
        QStringList withoutBasics;
        for (const QString &t : printed) {
            if (!basicLandTypes.contains(t)) {
                withoutBasics.append(t);
            }
        }
        shown.types = withoutBasics.join(QLatin1Char(' '));
        shown.abilities.clear();
    } else {
        shown.types = printed.join(QLatin1Char(' '));
        if (setsBasic) {
            shown.abilities.clear();
        }
    }
    QList<rules::ManaAbility> result =
        rules::manaAbilities(shown, QStringList(), grantedManaOf(game, library, card).lines);
    if (!ignoreUnknownLoss) {
        applyUpgrades(game, library, card, face, result);
    }
    if (loss.kind == AbilityLossKind::Lost) {
        return result;
    }
    // CONT-GRANTS-4: an Animate's type change (layer 4) decides the intrinsic land abilities too (CR 305.6/305.7): a
    // basic land type it removes takes its ability away, one it adds gives it.
    const Server_CardZone *zone = card->getZone();
    if (!zone || !zone->getPlayer() || zone->getName() != ZoneNames::TABLE) {
        return result;
    }
    QStringList types = printed;
    if (!game->buffs().eotApplyTypes(zone->getPlayer()->getPlayerId(), card->getId(), types)) {
        return result;
    }
    QList<rules::ManaAbility> basics;
    for (const rules::ManaAbility &ability : rules::manaAbilities(rules::CardFace{}, types)) {
        if (ability.source.startsWith(QLatin1String("basic:"))) {
            basics.append(ability);
        }
    }
    // The intrinsic abilities keep their place: after the face's own, before the granted ones.
    QList<rules::ManaAbility> rebuilt;
    int insertAt = -1;
    for (const rules::ManaAbility &ability : result) {
        if (ability.source.startsWith(QLatin1String("basic:"))) {
            insertAt = insertAt < 0 ? rebuilt.size() : insertAt;
            continue;
        }
        if (insertAt < 0 && ability.source.startsWith(QLatin1String("G:"))) {
            insertAt = rebuilt.size();
        }
        rebuilt.append(ability);
    }
    if (insertAt < 0) {
        insertAt = rebuilt.size();
    }
    for (int i = 0; i < basics.size(); ++i) {
        rebuilt.insert(insertAt + i, basics[i]);
    }
    return rebuilt;
}

/// The abilities usable from the zone @p card is in: an `ActivationZone$` ability only from that zone, every other
/// one anywhere but the hand and graveyard.
QList<rules::ManaAbility> manaAbilitiesOf(Server_Game *game,
                                          const rules::CardScriptLibrary &library,
                                          const Server_Card *card,
                                          const rules::CardFace &face,
                                          bool ignoreUnknownLoss = false)
{
    const Server_CardZone *zone = card->getZone();
    const QString name = zone ? zone->getName() : QString();
    const QString here = name == ZoneNames::HAND || name == ZoneNames::GRAVE ? rules::forgeWordOf(name) : QString();
    QList<rules::ManaAbility> result = everyManaAbilityOf(game, library, card, face, ignoreUnknownLoss);
    const auto elsewhere = [&here](const rules::ManaAbility &ability) { return ability.activationZone != here; };
    result.erase(std::remove_if(result.begin(), result.end(), elsewhere), result.end());
    return result;
}

/// Whether @p card on the battlefield may have any mana ability the player could tap manually (ignoring
/// AbilityLossKind::Unknown short-circuits so autoTapSources can still flag manual-only sources).
bool mayHaveBattlefieldManaAbility(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const Server_Card *card,
                                   const rules::CardFace &face)
{
    return grantedManaOf(game, library, card).unknown ||
           !manaAbilitiesOf(game, library, card, face, /*ignoreUnknownLoss=*/true).isEmpty();
}

/// CR 302.6: a creature that came under its controller's control this turn can't pay its own {T} or {Q} (haste lifts
/// it). Anything else, or a permanent whose types or haste can't be read, is blocked conservatively.
bool tapBlockedBySickness(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          bool *unknownOut = nullptr)
{
    if (unknownOut) {
        *unknownOut = false;
    }
    if (!card->getSummoningSick()) {
        return false;
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    if (!facts.typesKnown) {
        if (unknownOut) {
            *unknownOut = true;
        }
        return true;
    }
    if (!facts.types.contains(QStringLiteral("Creature"))) {
        return false;
    }
    if (serverrules::activatesAsIfHaste(game, library, card)) {
        return false;
    }
    bool unknown = false;
    const bool hasHaste =
        combatKeywordsOf(library, card, &unknown).contains(QStringLiteral("Haste"), Qt::CaseInsensitive);
    if (unknownOut) {
        *unknownOut = unknown;
    }
    return !hasHaste || unknown;
}

bool isGranted(const rules::ManaAbility &ability)
{
    return ability.source.startsWith(QLatin1String("G:"));
}

/// MANA-ACTIVATION-LIMIT: the key a scripted ability's activations are counted under on its permanent (the `A:` index,
/// the same one an ability's own `ActivationLimit$` uses; a line is either a mana ability or not, so they never share
/// one). -1 for an ability that has no such index (a basic land type's, a granted line's).
int activationIndexOf(const rules::ManaAbility &ability)
{
    bool ok = false;
    const int index = ability.source.startsWith(QLatin1String("A:")) ? ability.source.mid(2).toInt(&ok) : -1;
    return ok ? index : -1;
}

/// The mana letter of a source's chosen colour ("Green" -> "G"); empty when it is not exactly one colour.
QString chosenColorLetters(const QString &stored)
{
    const QString text = stored.trimmed();
    const QChar letter = rules::wubrgLetter(text.left(1).toUpper() + text.mid(1).toLower());
    return letter.isNull() ? QString() : QString(letter);
}

QString counterNameFor(QChar letter)
{
    if (letter == QLatin1Char('C')) {
        return QStringLiteral("x");
    }
    const auto color = rules::wubrgLetters().indexOf(letter);
    return color < 0 ? QString() : rules::wubrgLowerLetters().mid(color, 1);
}

/// ALT-COST-OTHERS: the cost @p line (on @p face) lets the caster pay for @p spell instead of its mana cost, or nothing
/// when it is not a cost for other spells or its spell filter does not match this one.
std::optional<rules::AlternativeCostStatic> grantedAltCost(const rules::CardScriptLibrary &library,
                                                           const rules::ScriptAbility &line,
                                                           const rules::CardFace &face,
                                                           const Server_Card *spell)
{
    if (line.api != QLatin1String("AlternativeCost") || line.kind != QLatin1String("Mode")) {
        return std::nullopt;
    }
    rules::AlternativeCostStatic alt = rules::AlternativeCostStatic::parse(line, face.svars);
    if (!alt.valid || !alt.forOtherSpells ||
        !rules::ManaLinkSpec(line).validSA().trimmed().startsWith(QLatin1String("Spell")) ||
        !rules::effectZoneNames(line, QStringLiteral("Battlefield"))) {
        return std::nullopt;
    }
    const rules::CardFacts spellFacts = serverrules::factsOf(library, spell, true);
    rules::Match holds =
        alt.validCardSelector.source.isEmpty() ? rules::Match::Yes : alt.validCardSelector.matches(spellFacts);
    if (holds == rules::Match::Yes && !alt.saSelector.source.isEmpty()) {
        rules::SpellAbilityFacts saFacts;
        saFacts.isSpell = true;
        saFacts.spell = spellFacts;
        holds = alt.saSelector.matches(saFacts);
    }
    if (holds != rules::Match::Yes) { // No, or Unknown (not scripted): not granted
        return std::nullopt;
    }
    alt.effectZone = QStringLiteral("All"); // the spell's own zone is what the cast cares about
    return alt;
}

/// ALT-COST-OTHERS: the `Mode$ AlternativeCost | ValidSA$ Spell` statics that let @p caster pay another cost for
/// @p spell: those of face-up battlefield permanents (Fist of Suns, Rooftop Storm, Runeforge Champion) and of a
/// "next spell you cast" effect bound to this spell (Marshland Bloodcaster). A source permanent that lost its abilities
/// gives nothing.
QList<rules::AlternativeCostStatic> grantedAltCostsFor(Server_Game *game,
                                                       const rules::CardScriptLibrary &library,
                                                       const Server_Player *caster,
                                                       const Server_Card *spell)
{
    QList<rules::AlternativeCostStatic> result;
    if (!game || !caster || !spell) {
        return result;
    }
    for (const auto &[owner, card] : serverrules::permanentsInPlay(game)) {
        if (card->getFaceDown()) {
            continue;
        }
        const rules::CardFace *face = serverrules::textBoxFaceOf(library, card);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &line : face->statics) {
            // `ValidPlayer$ You` is the source's controller; no ValidPlayer names every player.
            if (rules::ManaLinkSpec(line).hasValidPlayer() && owner != caster) {
                continue;
            }
            const auto alt = grantedAltCost(library, line, *face, spell);
            if (alt && abilityLossOf(game, library, card).kind == AbilityLossKind::None) {
                result.append(*alt);
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::scopedEffectStaticSources(game, library)) {
        if (effect.scopedTo != spell || effect.controller != caster || !effect.face) {
            continue;
        }
        if (const auto alt = grantedAltCost(library, effect.ability, *effect.face, spell)) {
            result.append(*alt);
        }
    }
    return result;
}

/// FIRST-EQUIP-FREE: whether a `Mode$ AlternativeCost | ValidSA$ Activated.Equip | Cost$ 0 | CheckSVar$ X |
/// SVarCompare$ LT1` static (Forge Anew, Bruenor Battlehammer) on @p payer's battlefield makes the equip ability @p
/// token, now being paid, cost {0}: no earlier equip ability was activated by them this turn (the token's own
/// activation, noted when it was put on the stack, does not count), and on their own turn when the static says
/// `Condition$ PlayerTurn`. False when the turn history can't be read.
bool equipFirstFree(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const Server_Player *payer,
                    const Server_Card *token)
{
    if (!game || !payer || !token) {
        return false;
    }
    bool granted = false;
    for (const Server_Card *card : serverrules::permanentsOf(payer)) {
        if (card->getFaceDown()) {
            continue;
        }
        const rules::CardFace *face = serverrules::textBoxFaceOf(library, card);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &line : face->statics) {
            if (line.api != QLatin1String("AlternativeCost") || line.kind != QLatin1String("Mode")) {
                continue;
            }
            const rules::AlternativeCostStatic alt = rules::AlternativeCostStatic::parse(line, face->svars);
            if (!alt.valid || !alt.firstEquipFree || !alt.reasons.isEmpty() ||
                (alt.firstEquipYourTurnOnly && game->turn().getActivePlayer() != payer->getPlayerId()) ||
                abilityLossOf(game, library, card).kind != AbilityLossKind::None) {
                continue;
            }
            granted = true;
        }
    }
    if (!granted) {
        return false;
    }
    const auto history = game->getTurnHistory();
    if (!history || history->activationsTruncated) {
        return false;
    }
    // Find this activation's own entry by identity (the newest one if the same token was noted more than once) and
    // look only at entries before it: a later equipment's activation never makes an earlier one not the first.
    const quintptr self = token->getSerial();
    int own = -1;
    for (int i = int(history->activations.size()) - 1; i >= 0; --i) {
        if (history->activations.at(i).token == self) {
            own = i;
            break;
        }
    }
    if (own < 0) {
        return false; // no entry of its own: it cannot be shown to be the first
    }
    for (int i = 0; i < own; ++i) {
        const rules::TurnActivation &activation = history->activations.at(i);
        if (activation.playerId == payer->getPlayerId() && activation.kinds.contains(QStringLiteral("Equip"))) {
            return false;
        }
    }
    return true;
}

/// A board-wide ManaConvert that takes ways to spend away (or can't be read) could make an ability's own mana cost
/// unpayable, so it vetoes every tap. The answer is the same for every card; callers check it once per command.
QString manaSpendRestriction(Server_Game *game, const rules::CardScriptLibrary &library)
{
    if (!game) {
        return {};
    }
    for (const auto &[other, permanent] : serverrules::permanentsInPlay(game)) {
        if (permanent->getFaceDown()) {
            continue;
        }
        const rules::CardFace *face = serverrules::textBoxFaceOf(library, permanent);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &s : face->statics) {
            // MANA-CONVERT: how mana is spent, not what is made. One that takes ways to spend away (or can't be
            // read) could make an ability's own mana cost unpayable.
            const rules::ManaConvertStatic convert = rules::ManaConvertStatic::parse(s);
            if (convert.present && (convert.conversion.isIdentity() || convert.restricts)) {
                return permanent->getName();
            }
        }
    }
    return {};
}

/// A face-up permanent whose static can change what @p card taps for and that the server can't read per land
/// (Blood Moon and Urborg's types and Chromatic Lantern's grant are read by typeGrantsOf and grantedManaOf, so those
/// don't veto any more).
QString manaChangingStatic(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!game || !card || card->getFaceDown()) {
        return {};
    }
    ContinuousWalk walk(game, library, card);
    QString changer;
    const auto judge = [&](const ContinuousStatic &line, const rules::ValidSelector &affected,
                           const rules::StaticCondition &condition, bool readable) {
        if (!changer.isEmpty()) {
            return;
        }
        const rules::Match match = walk.affects(line, affected);
        if (match == rules::Match::No) {
            return;
        }
        if (condition.conditional) {
            const rules::Match gate = walk.gate(line, condition);
            if (gate == rules::Match::No) {
                return;
            }
            if (gate == rules::Match::Unknown) {
                changer = line.source ? line.source->getName() : card->getName();
                return;
            }
        }
        if (match == rules::Match::Unknown || !readable) {
            changer = line.source ? line.source->getName() : card->getName();
        }
    };
    walk.forEach([&](const ContinuousStatic &line) {
        if (!changer.isEmpty()) {
            return;
        }
        const rules::ScriptAbility &s = *line.ability;
        if (s.api != QLatin1String("Continuous")) {
            return;
        }
        // MANA-S7 / LOSE-ABILITIES: a supported AddType$ is read by typeGrantsOf and a RemoveAllAbilities$ line by
        // abilityLossOf (per permanent); only an unreadable type/ability grant affecting this card still vetoes.
        // An added ability never takes a printed mana ability away, so an unreadable AddAbility$ keeps the old limit
        // to a line that names Land (a creature under an unreadable equipment grant still taps for its own mana).
        if (rules::ManaLinkSpec(s).hasAddAbility() &&
            rules::ManaLinkSpec(s).affected().contains(QLatin1String("Land"))) {
            const rules::AbilityGrant grant = rules::cachedAbilityGrant(*line.face, s);
            if (grant.present) {
                judge(line, grant.affected, grant.condition, grant.supported() && grant.runs);
            }
        }
        if (rules::TypeGrant::isOn(s) || rules::ManaLinkSpec(s).hasSetType()) {
            bool removesLandTypes = false;
            const rules::TypeGrant grant = serverrules::typeGrantOf(*line.face, s, &removesLandTypes);
            if (!grant.present) {
                return;
            }
            // SET-PT-STATION: `Station$ N` grants only while the source has N or more charge counters.
            if (grant.station > 0 && (!line.source || line.source->getCounter(line.source->counterIdForType(
                                                          QStringLiteral("CHARGE"))) < grant.station)) {
                return;
            }
            const bool readable = !rules::ManaLinkSpec(s).hasSetType() && (grant.supported() || removesLandTypes);
            judge(line, grant.affected, grant.condition, readable);
        }
    });
    return changer;
}

/// Both checks a mana tap needs: a board-wide spend restriction, then a static changing what @p card taps for.
QString manaChangingPermanent(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (const QString restriction = manaSpendRestriction(game, library); !restriction.isEmpty()) {
        return restriction;
    }
    return manaChangingStatic(game, library, card);
}

/// The ways mana may be spent on one ability a `GainsAbilitiesOf$` static gave @p receiver (`ManaConversion$`). Read
/// from the gained list, which already holds only grants that are live now (grantor on the battlefield or hosted where
/// its static works, gate and selector passed), and only from the static that granted this ability: @p key names it
/// (a mana ability's `G:` key), or @p grantor and @p token (a stack token's face name and SVar).
rules::ManaConversion grantedAbilityConversion(Server_Game *game,
                                               const rules::CardScriptLibrary &library,
                                               const Server_Card *receiver,
                                               const QString &key,
                                               const Server_Card *grantor,
                                               const QString &token)
{
    rules::ManaConversion conversion;
    if (!receiver) {
        return conversion;
    }
    for (const GainedAbility &gained : gainedAbilitiesOf(game, library, receiver)) {
        const bool same = !key.isEmpty()
                              ? gained.key == key
                              : gained.grantor == grantor && grantedAbilityToken(*gained.face, gained.svar) == token;
        if (!same || gained.manaConversion.isEmpty()) {
            continue;
        }
        if (const auto parsed = rules::ManaConversion::parse(gained.manaConversion)) {
            conversion.merge(*parsed);
        }
    }
    return conversion;
}

/// MANA-CONVERT: every way @p payer may spend mana "as though it were" another kind for @p purpose, from the
/// `ManaConvert` statics on the battlefield. @p subject is the spell, or the permanent whose ability it is.
/// @p unread names the permanents whose line may matter here but can't be worked out; @p restricts is set when one
/// of those also takes ways to spend mana away.
rules::ManaConversion boardSpendConversion(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const Server_Player *payer,
                                           const rules::SpendPurpose &purpose,
                                           const Server_Card *subject,
                                           QStringList *unread = nullptr,
                                           bool *restricts = nullptr)
{
    rules::ManaConversion conversion;
    auto applyLine = [&](const rules::ScriptAbility &line, const Server_Card *host, bool byController) {
        const rules::ManaConvertStatic spec = rules::ManaConvertStatic::parse(line);
        if (!spec.present || (spec.youOnly && !byController)) {
            return;
        }
        rules::SpendPurpose seen = purpose; // from the host's side
        seen.facts.youControl = byController;
        seen.facts.isSource = subject == host;
        const rules::Match answer = spec.covers(seen, byController);
        if (answer == rules::Match::Yes) {
            conversion.merge(spec.conversion);
        } else if (answer == rules::Match::Unknown) {
            if (unread) {
                unread->append(host->getName());
            }
            if (restricts) {
                *restricts = *restricts || spec.restricts;
            }
        }
    };
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        const bool byController = controller == payer;
        for (const Server_Card *host : serverrules::permanentsOf(controller)) {
            const rules::CardFace *face = host->getFaceDown() ? nullptr : serverrules::faceOf(library, host);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : liveStaticsOf(host, *face)) {
                applyLine(line, host, byController);
            }
        }
    }
    // EffectZone$ Command: a static hosted by a card in the command zone (a conspiracy's "you may spend mana
    // as though it were mana of any color"). Only the lines that say they work from there.
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        const Server_CardZone *command = controller->getZones().value(ZoneNames::COMMAND, nullptr);
        if (!command) {
            continue;
        }
        const bool byController = controller == payer;
        for (const Server_Card *host : command->getCards()) {
            const rules::CardFace *face =
                host->getFaceDown() || !serverrules::exists(host) ? nullptr : serverrules::faceOf(library, host);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : liveStaticsOf(host, *face)) {
                if (rules::effectZoneNames(line, QStringLiteral("Command"))) {
                    applyLine(line, host, byController);
                }
            }
        }
    }
    // An Effect's static ("until end of turn, you may spend white mana as though it were mana of any color"): the
    // card that made it is not on the battlefield, so it is read from the game's effect statics.
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        const rules::ManaConvertStatic spec = rules::ManaConvertStatic::parse(effect.ability);
        if (!spec.present || !effect.controller) {
            continue;
        }
        const bool byController = effect.controller == payer;
        if (spec.youOnly && !byController) {
            continue;
        }
        rules::SpendPurpose seen = purpose;
        seen.facts.youControl = byController;
        seen.facts.isSource = false;
        // `Card.IsRemembered`: only the cards the Effect still remembers (Abstruse Appropriation's exiled card).
        seen.rememberedChecked = subject && effect.remembers &&
                                 (effect.remembered.contains(subject) || effect.rememberedCast.contains(subject));
        const rules::Match answer = spec.covers(seen, byController);
        if (answer == rules::Match::Yes) {
            conversion.merge(spec.conversion);
        } else if (answer == rules::Match::Unknown) {
            if (unread) {
                unread->append(effect.card ? effect.card->getName() : QString());
            }
            if (restricts) {
                *restricts = *restricts || spec.restricts;
            }
        }
    }
    return conversion;
}

/// The letters a choose ability picks from: its own, or the commanders' colour identity in WUBRG order.
QString optionsOf(const rules::ManaAbility &ability,
                  const Server_Card *card,
                  Server_Player *player,
                  const rules::CardScriptLibrary &library)
{
    if (ability.notedType) {
        // `Produced$ Special LastNotedType`: the one type CostPayer noted (WUBRGC order); nothing noted adds none.
        QString noted;
        const QList<int> spent = card ? card->getNotedMana() : QList<int>();
        for (int i = 0; i < spent.size() && i < 6; ++i) {
            if (spent.at(i) > 0) {
                noted = QString(QChar(rules::wubrgColorlessLetters().at(i)));
                break;
            }
        }
        return noted;
    }
    if (ability.chosenColor) {
        // CHARM-CHOICE-TAIL: `Produced$ Chosen` adds the colour this permanent chose; none chosen adds only the fixed
        // options.
        QString options = ability.options;
        const QChar chosen = rules::wubrgLetter(card ? card->getChosenColor() : QString());
        if (!chosen.isNull() && !options.contains(chosen)) {
            options.append(chosen);
        }
        QString ordered;
        for (const QChar c : rules::wubrgLetters()) {
            if (options.contains(c)) {
                ordered.append(c);
            }
        }
        return ordered; // `Combo W Chosen` before a colour is chosen still offers W; plain `Chosen` offers nothing
    }
    if (!ability.commanderIdentity) {
        return ability.options;
    }
    QString options;
    for (const Server_Card *commander : player->getCommanders()) {
        if (const auto found = library.find(commander->getName())) {
            options += rules::colorIdentity(*found.script);
        }
    }
    QString ordered;
    for (const QChar c : rules::wubrgLetters()) {
        if (options.contains(c)) {
            ordered.append(c);
        }
    }
    return ordered;
}

/// Letters a supported, non-reflected ability can add, in WUBRGC order; unknown when the server cannot tell.
QString lettersOf(const rules::ManaAbility &ability,
                  const Server_Card *card,
                  Server_Player *owner,
                  const rules::CardScriptLibrary &library)
{
    const QString raw = ability.choose ? optionsOf(ability, card, owner, library) : ability.fixed;
    QString ordered;
    for (const QChar c : rules::wubrgColorlessLetters()) {
        if (raw.contains(c)) {
            ordered.append(c);
        }
    }
    return ordered;
}

/// Damage dealt to the controller by a self-tap trigger on @p face (`T:Mode$ Taps | ValidCard$ Card.Self |
/// Execute$ ...` whose Execute SVar is `DB$ DealDamage | Defined$ You | NumDmg$ N`, e.g. City of Brass), or 0.
int selfTapTriggerDamage(const rules::CardFace &face)
{
    int total = 0;
    for (const rules::ScriptAbility &trigger : face.triggers) {
        if (trigger.kind != QLatin1String("Mode") || trigger.api != QLatin1String("Taps")) {
            continue;
        }
        if (rules::ManaLinkSpec(trigger).validCard().trimmed() != QLatin1String("Card.Self")) {
            continue;
        }
        const QString exec = rules::ManaLinkSpec(trigger).execute().trimmed();
        if (exec.isEmpty() || !face.svars.contains(exec)) {
            continue;
        }
        const rules::ScriptAbility sub = rules::ScriptAbility::parse(face.svars.value(exec));
        if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("DealDamage")) {
            continue;
        }
        if (rules::ManaLinkSpec(sub).defined().trimmed() != QLatin1String("You")) {
            continue;
        }
        bool ok = false;
        const int dmg = rules::ManaLinkSpec(sub).numDmg().trimmed().toInt(&ok);
        if (ok && dmg > 0) {
            total += dmg;
        }
    }
    return total;
}

/// Whether a mana ability's activation condition (IsPresent$ / CheckSVar$) holds right now for @p player.
rules::Match conditionHolds(const rules::ManaAbility &ability,
                            const rules::CardFace &face,
                            const Server_Card *card,
                            Server_Player *player,
                            Server_Game *game,
                            const rules::CardScriptLibrary &library)
{
    return serverrules::staticConditionMatch(game, library, serverrules::livePlayers(game), ability.condition, face,
                                             player, card);
}

/// ManaReflected: the letters the matching permanents could produce. @p known is false when one of them has a mana
/// ability the server cannot read, or a selector cannot be answered, so the answer would be a guess.
QString reflectedOptions(const rules::ManaAbility &ability,
                         const Server_Card *self,
                         Server_Player *player,
                         Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         bool &known,
                         const QList<Server_Card *> &pickPool = {})
{
    known = true;
    QString letters;
    const auto addColors = [&](const rules::CardFacts &facts) {
        if (!facts.colorsKnown) {
            known = false;
            return;
        }
        for (const QString &name : rules::wubrgNames()) {
            if (facts.colors.contains(name)) {
                letters.append(rules::wubrgLetter(name));
            }
        }
    };
    if (ability.reflectImprinted) {
        // MANA-REFLECT-IMPRINT: the colours of the card imprinted on the source (Chrome Mox), not of the board.
        for (const Server_Card *imprinted : self ? self->getImprintedCards() : QList<Server_Card *>()) {
            if (imprinted && !imprinted->getFaceDown()) {
                addColors(serverrules::factsOf(library, imprinted, true, false));
            }
        }
        QString ordered;
        for (const QChar c : rules::wubrgColorlessLetters()) {
            if (letters.contains(c) && (c != QLatin1Char('C') || ability.reflectType)) {
                ordered.append(c);
            }
        }
        return ordered;
    }
    if (ability.reflectGraveyard) {
        // MANA-REFLECT-GRAVEYARD: the colours among the matching cards in the activator's graveyard.
        const Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE, nullptr);
        for (const Server_Card *card : grave ? grave->getCards() : QList<Server_Card *>()) {
            rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
            // A card outside the battlefield sits in its owner's zone.
            facts.ownerKnown = true;
            facts.ownerId = player->getPlayerId();
            facts.youOwn = true;
            const rules::Match match = ability.reflectValid.matches(facts);
            if (match == rules::Match::Unknown) {
                known = false;
                continue;
            }
            if (match == rules::Match::Yes) {
                addColors(facts);
            }
        }
        QString ordered;
        for (const QChar c : rules::wubrgLetters()) {
            if (letters.contains(c)) {
                ordered.append(c);
            }
        }
        return ordered;
    }
    if (ability.reflectExiledWith) {
        // MANA-REFLECT-EXILED-WITH: the colours of the cards the source's own exiled-with records hold (Pit of
        // Offerings), as this object: one that left and came back starts anew (CR 400.7).
        if (!self) {
            known = false;
            return QString();
        }
        serverrules::ExiledWithReader reader = serverrules::exiledWithReaderOfText(game, library, self, nullptr);
        reader.hostId = self->getId();
        reader.hostChanges = self->getZoneChanges();
        if (!reader.card) {
            known = false; // several merged cards read what they exiled
            return QString();
        }
        for (const Server_Card *live : serverrules::exiledWithCards(game, reader)) {
            if (live->getZone()->getName() == QLatin1String(ZoneNames::EXILE) && !live->getFaceDown()) {
                addColors(serverrules::factsOf(library, live, true, false));
            }
        }
        QString ordered;
        for (const QChar c : rules::wubrgLetters()) {
            if (letters.contains(c)) {
                ordered.append(c);
            }
        }
        return ordered;
    }
    const auto scanPermanent = [&](const Server_Card *card, Server_Player *controller) {
        if ((card == self && !ability.reflectIs) ||
            (card->getFaceDown() && (ability.reflectIs || !faceDownBasicLand(game, card)))) {
            return; // a face-down permanent is colourless and has no abilities unless a basic land
        }
        rules::CardFacts facts = serverrules::factsOf(library, card, controller == player, false);
        // A `Valid$ Defined.Self` selector is read as `Card.Self`, which matches the source card only.
        facts.isSource = card == self;
        if (!ability.reflectSacrificed && !ability.reflectUntapped) {
            // MANA-REFLECT-PICK reads the card the cost picked: there is no Valid$ selector to match.
            const rules::Match match = ability.reflectValid.matches(facts);
            if (match == rules::Match::Unknown) {
                known = false;
                return;
            }
            if (match != rules::Match::Yes) {
                return;
            }
        }
        if (ability.reflectIs) {
            // MANA-QW `ReflectProperty$ Is`: the permanent's own colours.
            addColors(facts);
            return;
        }
        if (game->getAutomateCardEffects() && abilityLossOf(game, library, card).kind == AbilityLossKind::Unknown) {
            known = false;
            return;
        }
        const rules::CardFace *theirsFacePtr = effectiveManaFaceOf(game, library, card);
        if (!theirsFacePtr) {
            known = false;
            return;
        }
        const rules::CardFace &theirsFace = *theirsFacePtr;
        for (const rules::ManaAbility &theirs : manaAbilitiesOf(game, library, card, theirsFace)) {
            if (theirs.reflected) {
                continue; // a reflecting permanent adds what the others could, nothing of its own
            }
            if (!theirs.isSupported()) {
                known = false;
                continue;
            }
            const rules::Match cond = conditionHolds(theirs, theirsFace, card, controller, game, library);
            if (cond == rules::Match::No) {
                continue;
            }
            if (cond == rules::Match::Unknown) {
                known = false;
                continue;
            }
            letters += lettersOf(theirs, card, controller, library);
        }
    };
    if (ability.reflectSacrificed || ability.reflectUntapped) {
        // MANA-REFLECT-PICK: the card the cost picks (before the pick: every candidate) stands in for the board.
        for (const Server_Card *picked : pickPool) {
            Server_Player *controller =
                picked->getZone() ? qobject_cast<Server_Player *>(picked->getZone()->getPlayer()) : nullptr;
            scanPermanent(picked, controller ? controller : player);
        }
    } else {
        for (const auto &[other, card] : serverrules::permanentsInPlay(game)) {
            scanPermanent(card, other);
        }
    }
    QString ordered;
    for (const QChar c : rules::wubrgColorlessLetters()) {
        if (letters.contains(c) && (c != QLatin1Char('C') || ability.reflectType)) {
            ordered.append(c);
        }
    }
    return ordered;
}

/// MANA-EACHCOLOR: one letter per colour among the permanents matching the ability's selector, in WUBRG order.
/// @p known is false when a permanent's colours or match can't be told, so the answer would be a guess.
QString eachColorLetters(const rules::ManaAbility &ability,
                         Server_Player *player,
                         Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         bool &known)
{
    known = true;
    QStringList names;
    for (const auto &[other, card] : serverrules::permanentsInPlay(game)) {
        const rules::CardFacts facts = serverrules::factsOf(library, card, other == player, false);
        const rules::Match match = ability.eachColorValid.matches(facts);
        if (match == rules::Match::Unknown) {
            known = false;
            continue;
        }
        if (match != rules::Match::Yes) {
            continue;
        }
        if (card->getFaceDown()) {
            continue; // a face-down permanent is colourless
        }
        if (!facts.colorsKnown) {
            known = false;
            continue;
        }
        names += facts.colors;
    }
    QString letters;
    for (const QString &name : rules::wubrgNames()) {
        if (names.contains(name)) {
            letters.append(rules::wubrgLetter(name));
        }
    }
    return letters;
}

/// What a counted ability adds right now (nullopt: the count can't be known). Plain abilities add their own amount.
/// @p tapPicks: for a `tapXType<X/Valid>` cost (MANA-X-TAP), the permanents the player picked, which are the X the
/// amount counts; -1 when the caller has none.
std::optional<int> amountOf(const rules::ManaAbility &ability,
                            const Server_Card *card,
                            Server_Player *player,
                            Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            int tapPicks = -1,
                            const Server_Card *exiledPick = nullptr)
{
    if (!ability.counted) {
        return ability.amount;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    rules::BoardView board =
        serverrules::buildBoard(players, library, player, card, serverrules::anyTypeChangingStatic(players, library));
    if ((ability.tapAmountIsX || ability.sacAmountIsX) && tapPicks >= 0) {
        board.xPaid = tapPicks;
    }
    if (ability.sacToExile && exiledPick) {
        // `Exile<1/Valid>` (Food Chain): `Exiled$CardManaCost` is the card the cost exiled, as it was when paid.
        board.paidExiled = QList<rules::CardFacts>{serverrules::factsOf(library, exiledPick, true)};
    }
    return ability.count.evaluate(board);
}

/// Kinds of picked TapsForMana bonus: one mana of a colour / type the tap produced, or of any colour.
constexpr int kNoPick = -1;
constexpr int kReflectColor = 0;
constexpr int kReflectType = 1;
constexpr int kAnyColor = 2;

/// The letter of a colour name the server stores on a permanent (`ChosenColor`), or a null QChar.
QChar colorLetter(const QString &name)
{
    return rules::wubrgLetter(name);
}

/// What one TapsForMana trigger adds to a tap: its letters, or one mana of a kind that is settled later.
struct BonusMana
{
    const Server_Card *source = nullptr; ///< null for an Effect whose source card is gone
    Server_Player *controller = nullptr; ///< the trigger's controller
    QString letters;
    int kind = kNoPick;
};

} // namespace

/// #4887: the lines in play that add to or change what a tap makes, in the order they are read.
struct serverrules::TapModifierLines
{
    /// A TapsForMana or ManaAdded trigger that adds mana.
    struct Bonus
    {
        Server_Player *holder = nullptr;
        const Server_Card *source = nullptr; ///< null for an Effect whose source card is gone
        const rules::CardFace *face = nullptr;
        rules::ManaBonus bonus;
        QString sourceName; ///< what a refusal calls a source that is gone
    };
    /// An `Event$ ProduceMana` replacement.
    struct Replacement
    {
        Server_Player *holder = nullptr;
        const Server_Card *card = nullptr;
        bool byEffect = false; ///< held by an Effect of @ref card, not by the permanent itself
        rules::ReplacementSpec::ManaProduce line;
    };
    QList<Bonus> bonuses;
    QList<Replacement> replacements;
};

namespace
{
using serverrules::TapModifierLines;

bool activeIn(const rules::ReplacementSpec::ManaProduce &line, const QString &zone)
{
    return line.activeZones.isEmpty() || line.activeZones.contains(zone);
}

TapModifierLines collectTapModifierLines(Server_Game *game, const rules::CardScriptLibrary &library)
{
    TapModifierLines out;
    // Battlefield permanents hold the ordinary bonuses; a `TriggerZones$ Command` one (Sisay, a plane) is held by a
    // card in the command zone and applies from there only. The two are never mixed: a commander's battlefield
    // trigger must not fire from the command zone, nor a command-zone one from the battlefield.
    for (Server_Player *holder : serverrules::livePlayers(game)) {
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            const Server_CardZone *zone = holder->getZones().value(zoneName, nullptr);
            const bool fromCommand = qstrcmp(zoneName, ZoneNames::COMMAND) == 0;
            for (const Server_Card *held : zone ? zone->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face =
                    !serverrules::exists(held) || held->getFaceDown() ? nullptr : serverrules::faceOf(library, held);
                if (!face) {
                    continue;
                }
                for (const rules::ManaBonus &bonus : rules::manaBonuses(*face)) {
                    if (bonus.commandZone == fromCommand) {
                        out.bonuses.append({holder, held, face, bonus, QString()});
                    }
                }
                if (fromCommand || held->isOfferedTrigger()) {
                    continue;
                }
                for (const rules::ScriptAbility &r : face->replacements) {
                    const rules::ReplacementSpec::ManaProduce &line =
                        rules::cachedReplacementSpec(*face, r).manaProduce;
                    if (line.present && activeIn(line, QStringLiteral("Battlefield"))) {
                        out.replacements.append({holder, held, false, line});
                    }
                }
            }
        }
    }
    // The lines an end-of-turn Effect holds (High Tide): one bonus per Effect, so two casts add twice.
    for (const serverrules::EffectTriggerSource &effect : serverrules::effectTriggerSources(game, library)) {
        if (effect.delayed) {
            continue;
        }
        for (const QString &name : effect.triggers) {
            const rules::ScriptAbility line = rules::effectTriggerLine(effect.face->svars.value(name), true);
            if (line.api != QLatin1String("TapsForMana") ||
                rules::ManaLinkSpec(line).staticText().trimmed() != QLatin1String("True")) {
                continue;
            }
            if (const std::optional<rules::ManaBonus> bonus = rules::effectManaBonusOf(*effect.face, line)) {
                // A source card that is gone (CR 113.7a) still leaves the face: run the line from that.
                out.bonuses.append({effect.controller, effect.card, effect.face, *bonus, effect.sourceName});
            }
        }
    }
    for (const serverrules::EffectReplacementSource &effect : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : effect.lines) {
            const rules::ReplacementSpec::ManaProduce &line = rules::cachedReplacementSpec(*effect.face, r).manaProduce;
            if (line.present && activeIn(line, QStringLiteral("Command"))) {
                out.replacements.append({effect.controller, effect.card, true, line});
            }
        }
    }
    return out;
}

/// The board's tap modifier lines, kept for the open eval scope. A read inside a walk or a resolving ability's objects
/// can see other faces, so it collects its own.
std::shared_ptr<const TapModifierLines> tapModifierLines(Server_Game *game, const rules::CardScriptLibrary &library)
{
    serverrules::BoardEvalCache *cache =
        serverrules::factsWalkFlags() == 0 ? serverrules::activeEvalCache(game, library) : nullptr;
    if (cache && cache->tapModifiers) {
        return cache->tapModifiers;
    }
    auto lines = std::make_shared<const TapModifierLines>(collectTapModifierLines(game, library));
    if (cache) {
        cache->tapModifiers = lines;
    }
    return lines;
}

/// The mana the ability adds beyond its own, from TapsForMana triggers of permanents on the table (MANA-S7).
/// @p baseProduced is what the tapped permanent's own ability adds (before bonuses), and @p baseExact whether the
/// server knows it exactly: `Produced$ Chosen` bonuses are matched against it.
/// @p unreadable names a permanent whose bonus the server can't compute (the tap is then left to the player).
QList<BonusMana> bonusesOf(Server_Game *game,
                           Server_Player *player,
                           const Server_Card *tapped,
                           const rules::CardScriptLibrary &library,
                           const QString &baseProduced,
                           bool baseExact,
                           QString &unreadable,
                           QList<std::tuple<int, int, QString>> &bonusRiders,
                           bool tappedForMana = true)
{
    QList<BonusMana> added;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const std::shared_ptr<const TapModifierLines> lines = tapModifierLines(game, library);
    const auto nameOf = [](const TapModifierLines::Bonus &entry) {
        return entry.source ? entry.source->getName() : entry.sourceName;
    };
    for (const TapModifierLines::Bonus &entry : lines->bonuses) {
        Server_Player *holder = entry.holder;
        const Server_Card *source = entry.source;
        const rules::CardFace *face = entry.face;
        const rules::ManaBonus &bonus = entry.bonus;
        if (bonus.activatorYou && holder != player) {
            continue;
        }
        // CR 106.12: a TapsForMana line fires only for a {T} ability; ManaAdded (Caged Sun) for any mana ability.
        if (!tappedForMana && !bonus.manaAdded) {
            continue;
        }
        const rules::Match match = bonus.valid.matches(serverrules::factsOf(
            library, tapped, holder == player, source == tapped, source && source->getParentCard() == tapped, source));
        if (match == rules::Match::No) {
            continue;
        }
        if (match == rules::Match::Unknown || !bonus.unsupported.isEmpty()) {
            unreadable = nameOf(entry);
            continue;
        }
        // The trigger's intervening-if gate (IsPresent$, PresentDefined$, CheckSVar$ ...) is judged now,
        // with the tapping player as "you" and the bonus's permanent as the source.
        if (bonus.gate.conditional) {
            const rules::Match gate = serverrules::gateConditionHolds(game, library, bonus.gate, *face, player, source);
            if (gate == rules::Match::No) {
                continue;
            }
            if (gate == rules::Match::Unknown) {
                unreadable = nameOf(entry);
                continue;
            }
        }
        if (!bonus.checkDefinedPlayer.isEmpty()) {
            // CheckDefinedPlayer$ You.isMonarch and friends: who holds the designation the trigger names.
            rules::TriggerSpec::DesignationCondition designation = rules::TriggerSpec::DesignationCondition::None;
            if (!rules::eventparams::designationCondition(bonus.checkDefinedPlayer, designation)) {
                unreadable = nameOf(entry);
                continue;
            }
            const bool initiative = designation == rules::TriggerSpec::DesignationCondition::YouHaveInitiative;
            const int holder = game->getDesignationHolder(initiative ? Command_SetDesignation::INITIATIVE
                                                                     : Command_SetDesignation::MONARCH);
            const bool opponents = designation == rules::TriggerSpec::DesignationCondition::OpponentIsMonarch;
            if (holder < 0 || (holder == player->getPlayerId()) == opponents) {
                continue;
            }
        }
        if (bonus.producedChosen || !bonus.producedMatch.isEmpty()) {
            if (!baseExact) {
                unreadable = nameOf(entry); // which colour the tap makes is still a choice to be made
                continue;
            }
            const QChar chosen = source ? colorLetter(source->getChosenColor()) : QChar();
            bool adds = true;
            if (bonus.producedChosen) {
                adds = !chosen.isNull() && baseProduced.contains(chosen);
            }
            for (const QChar c : bonus.producedMatch) {
                adds = adds && baseProduced.contains(c);
            }
            if (!adds) {
                continue;
            }
        }
        if (!bonus.riderSvar.isEmpty() && (bonus.commandZone || !source)) {
            // The rider runs from a trigger token put on the battlefield holder's stack; a command-zone holder or a
            // vanished Effect source has no permanent to be its source, so the bonus is not automated rather than
            // half-run.
            unreadable = nameOf(entry);
            continue;
        }
        if (!bonus.riderSvar.isEmpty()) {
            // T8-445: the bonus's `SubAbility$` rider (Barbflare Gremlin's damage) runs with the mana. The source
            // is the enchantment holding the trigger; the tapped permanent is `TriggeredCard`.
            bonusRiders.append({holder->getPlayerId(), source->getId(), bonus.riderSvar});
        }
        if (bonus.reflectProduced) {
            int times = 1;
            if (bonus.repeatEach) {
                // RepeatEach: one reflected mana per matching card, read with the tapped permanent as
                // `TriggeredCard` ("for each other land you control with the same name").
                times = 0;
                const serverrules::RefCardsScope refs(nullptr, false, tapped, true);
                for (Server_Player *owner : players) {
                    for (const Server_Card *other : serverrules::permanentsOf(owner)) {
                        if (bonus.repeatExcludesTapped && other == tapped) {
                            continue;
                        }
                        const rules::Match counted = bonus.repeatSelector.matches(
                            serverrules::factsOf(library, other, owner == holder, source == other,
                                                 source->getParentCard() == other, source));
                        if (counted == rules::Match::Unknown) {
                            unreadable = source->getName();
                            times = -1;
                            break;
                        }
                        if (counted == rules::Match::Yes) {
                            ++times;
                        }
                    }
                    if (times < 0) {
                        break;
                    }
                }
                if (times < 0) {
                    continue;
                }
            }
            for (int i = 0; i < times; ++i) {
                // from what the tap made
                added.append({source, holder, QString(), bonus.reflectType ? kReflectType : kReflectColor});
            }
            continue;
        }
        if (bonus.anyColor) {
            // The player picks a colour for each mana (BONUS-PICK), in any combination.
            for (int i = 0; i < qMax(1, bonus.anyColorAmount); ++i) {
                added.append({source, holder, QString(), kAnyColor});
            }
            continue;
        }
        if (bonus.chosenColor) {
            const QChar chosen = colorLetter(source->getChosenColor());
            if (!chosen.isNull()) {
                added.append({source, holder, chosen}); // a colour was chosen; nothing chosen adds nothing
            }
            continue;
        }
        if (bonus.counted) {
            // `Produced$ G | Amount$ X`: repeat the fixed letters by the count on this board.
            const std::shared_ptr<const rules::BoardView> board = serverrules::buildBoardShared(
                players, library, player, source, serverrules::anyTypeChangingStatic(players, library));
            const std::optional<int> count = bonus.count.evaluate(*board);
            if (!count) {
                unreadable = source->getName();
                continue;
            }
            added.append({source, holder, bonus.fixed.repeated(qMax(0, *count))});
            continue;
        }
        added.append({source, holder, bonus.fixed});
    }
    return added;
}

/// The restriction's answer for @p purpose, with the chosen type and colour of the permanent the mana comes from.
rules::Match restrictionAnswer(const rules::ManaRestriction &restriction,
                               const rules::SpendPurpose &purpose,
                               const Server_Card *source)
{
    rules::SpendPurpose judged = purpose;
    judged.facts.sourceChosenKnown = true;
    judged.facts.sourceChosenType = source->getChosenType();
    judged.facts.sourceChosenColor = source->getChosenColor();
    return restriction.allows(judged);
}

/// What the permanent the player picks for the cost must be, in the cost's own words; empty when it picks none.
QString pickCostText(const rules::ManaAbility &ability)
{
    if (!ability.tapValid.isEmpty()) {
        // MANA-TAPX: the field is named for a sacrifice, so the text says it is about an untapped permanent.
        const QString words = ability.tapDescription.isEmpty() ? ability.tapValid : ability.tapDescription;
        return words.startsWith(QLatin1String("untapped")) ? words : QStringLiteral("untapped %1").arg(words);
    }
    if (!ability.cardPick.kind.isEmpty()) {
        // MANA-COST-PICK: the field is named for a sacrifice, so the text says which card it takes.
        if (ability.cardPick.totalManaValue) {
            // CollectEvidence: any number of cards whose mana values add up to the amount.
            return QStringLiteral("cards to exile: total mana value %1 or more").arg(ability.cardPick.amount);
        }
        const QString words =
            ability.cardPick.description.isEmpty() ? ability.cardPick.valid : ability.cardPick.description;
        return ability.cardPick.kind == QLatin1String("Discard") ? QStringLiteral("card to discard: %1").arg(words)
                                                                 : QStringLiteral("card to exile: %1").arg(words);
    }
    return ability.sacDescription.isEmpty() ? ability.sacValid : ability.sacDescription;
}

/// The cost part pickCostText() names, as the script writes it.
QString pickCostRaw(const rules::ManaAbility &ability)
{
    if (!ability.tapValid.isEmpty()) {
        return ability.tapRaw;
    }
    return ability.cardPick.kind.isEmpty() ? ability.sacRaw : ability.cardPick.raw;
}

/// cockatrice-commander#1164: every spend from @p pool that pays @p cost exactly (checkPayment accepts it), each
/// listed once. A mana ability's pool is a few mana, so this tries every sub-pool; empty when that would be too many.
QList<rules::ManaPool>
payableSpends(const rules::Cost &cost, const rules::ManaPool &pool, int life, const rules::ManaConversion &conversion)
{
    constexpr int kMaxTries = 4096;
    qint64 tries = 1;
    QList<int> caps;
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        caps << pool.at(i);
        tries *= pool.at(i) + 1;
    }
    QList<rules::ManaPool> out;
    if (tries > kMaxTries) {
        return out;
    }
    rules::ManaPool spend;
    for (qint64 n = 0; n < tries; ++n) {
        qint64 rest = n;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            spend.at(i) = static_cast<int>(rest % (caps[i] + 1));
            rest /= caps[i] + 1;
        }
        rules::PaymentChoice chosen;
        chosen.spend = spend;
        chosen.life = life;
        if (rules::checkPayment(cost, pool, chosen, conversion).isEmpty()) {
            out << spend;
        }
    }
    return out;
}

ManaTapResult refused(const QString &reason, bool unsupported = false, ManaRefusal kind = ManaRefusal::Other)
{
    ManaTapResult r;
    r.refusalKind = kind;
    r.status = ManaTapResult::Refused;
    r.reason = reason;
    r.unsupported = unsupported;
    return r;
}

/// Why a face with no runnable mana ability has none: a printed `AB$ Mana` line the mana path refuses names its cost
/// part (`mana-cost:...`) instead of the generic "no mana ability" answer.
QString noManaAbilityReason(const rules::CardFace &face)
{
    QStringList reasons;
    for (int i = 0; i < face.abilities.size(); ++i) {
        reasons += rules::manaAbilityReasons(face, i);
    }
    reasons.removeDuplicates();
    if (reasons.isEmpty()) {
        return QStringLiteral("this card has no mana ability the server knows");
    }
    return QStringLiteral("not automated yet (%1)").arg(reasons.join(QStringLiteral(", ")));
}

void addToCounter(Server_Player *player, int counterId, int delta, GameEventStorage &ges)
{
    Server_Counter *counter = player->getCounters().value(counterId, nullptr);
    if (counter && counter->incrementCount(delta)) {
        Event_SetCounter event;
        event.set_counter_id(counterId);
        event.set_value(counter->getCount());
        ges.enqueueGameEvent(event, player->getPlayerId());
        if (player->getGame() && counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
            // Energy paid counts as counters lost this turn; undo (a positive delta) takes it out again.
            player->getGame()->notePlayerCountersRemoved(player->getPlayerId(), QStringLiteral("energy"), -delta);
        }
    }
}
} // namespace

bool serverrules::canPayOwnTap(Server_Player *player,
                               const rules::CardScriptLibrary &library,
                               const Server_Card *source)
{
    const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    return source && table && source->getZone() == table && !source->getTapped() &&
           !tapBlockedBySickness(player->getGame(), library, source);
}

bool CostPayer::costsOnlyOwnTap(Server_Card *ability, const QList<ManaRecord> &history) const
{
    const CostPayResult preview = pay(ability, CostPayRequest(), history, nullptr);
    const rules::Cost &cost = preview.plan.effectiveCost;
    return preview.plan.status == rules::PaymentPlan::Forced && !preview.costMayChange && preview.plan.needsTap &&
           preview.plan.payment.life == 0 && cost.mana.manaValue() == 0 && cost.mana.xCount() == 0 &&
           cost.parts.isEmpty();
}

namespace manareplace
{
namespace
{
/// Whether a ProduceMana line could apply to the mana @p source is making for @p activator: No when a filter
/// certainly rules it out, Unknown when one can't be judged (the tap is then refused).
enum class Verdict
{
    No,
    Yes,
    Unknown,
};

/// Judges @p line (a ProduceMana line held by @p holder; @p holderCard is its card on the battlefield, null for an
/// Effect) against @p source making @p amount mana for @p activator.
Verdict lineVerdict(const rules::ReplacementSpec::ManaProduce &line,
                    const rules::CardScriptLibrary &library,
                    Server_Player *holder,
                    const Server_Card *holderCard,
                    const Server_Card *effectCard,
                    const Server_Card *source,
                    Server_Player *activator,
                    MadeBy madeBy)
{
    if (line.spellOnly) {
        return Verdict::No; // a spell's mana is not made by a mana ability
    }
    if (madeBy == MadeBy::Trigger && !line.controllerOnly && !line.saUnreadable) {
        return Verdict::No; // "if you tap a permanent for mana, it produces": not what a trigger adds (CR 605.1b)
    }
    if (line.saUnreadable) {
        return Verdict::Unknown;
    }
    if (line.controllerOnly && holder != activator) {
        return Verdict::No;
    }
    if (line.hasValidCard) {
        if (!source) {
            return Verdict::Unknown;
        }
        const bool attachedTo = holderCard && holderCard->getParentCard() == source;
        const rules::Match match =
            line.validCard.matches(serverrules::factsOf(library, source, holder == activator, holderCard == source,
                                                        attachedTo, holderCard ? holderCard : effectCard));
        if (match == rules::Match::No) {
            return Verdict::No;
        }
        if (match == rules::Match::Unknown) {
            return Verdict::Unknown;
        }
    }
    using Who = rules::ReplacementSpec::ManaProduce;
    if ((line.activator == Who::You && holder != activator) ||
        (line.activator == Who::Opponent && holder == activator)) {
        return Verdict::No;
    }
    if (line.activator == Who::Other) {
        return Verdict::Unknown;
    }
    return Verdict::Yes;
}

/// A ProduceMana line that could apply, with its holder's name.
struct MayApply
{
    QString holderName;
    rules::ReplacementSpec::ManaProduce line;
    Verdict verdict = Verdict::No; ///< of every filter but ManaAmount$, which @ref verdictFor adds
};

/// Whether @p may applies to @p amount mana (ManaAmount$ GE2, Damping Sphere).
Verdict verdictFor(const MayApply &may, std::optional<int> amount)
{
    const rules::ReplacementSpec::ManaProduce &line = may.line;
    if (!line.hasAmount || may.verdict != Verdict::Yes) {
        return may.verdict;
    }
    if (line.unreadable || !line.amount.operandSVar.isEmpty() || !amount) {
        return Verdict::Unknown;
    }
    return line.amount.test(*amount, line.amount.value) ? Verdict::Yes : Verdict::No;
}

/// Every ProduceMana line on the battlefield or in an active Effect that is not certainly ruled out, whatever the
/// amount of mana.
QList<MayApply> gather(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *source,
                       Server_Player *activator,
                       MadeBy madeBy)
{
    QList<MayApply> out;
    const std::shared_ptr<const TapModifierLines> lines = tapModifierLines(game, library);
    for (const TapModifierLines::Replacement &held : lines->replacements) {
        const Verdict verdict = lineVerdict(held.line, library, held.holder, held.byEffect ? nullptr : held.card,
                                            held.byEffect ? held.card : nullptr, source, activator, madeBy);
        if (verdict != Verdict::No) {
            out.append({held.card ? held.card->getName() : QStringLiteral("an effect"), held.line, verdict});
        }
    }
    return out;
}

/// Lines that do the same to the mana (two Mana Reflections): which of them comes first makes no difference.
struct SameLines
{
    MayApply may;
    int count = 1;
};

bool doTheSame(const MayApply &a, const MayApply &b)
{
    const rules::ReplacementSpec::ManaProduce &x = a.line;
    const rules::ReplacementSpec::ManaProduce &y = b.line;
    return a.verdict == b.verdict && x.replacesMana() == y.replacesMana() && x.type == y.type && x.color == y.color &&
           x.only == y.only && x.amountMultiplier == y.amountMultiplier && x.chooseAny == y.chooseAny &&
           x.singleMana == y.singleMana && x.unreadable == y.unreadable && x.hasAmount == y.hasAmount &&
           x.amount.op == y.amount.op && x.amount.value == y.amount.value && x.amount.modulus == y.amount.modulus &&
           x.amount.operandSVar == y.amount.operandSVar;
}

/// The mana after some of the lines were applied: @p letters, @p times over.
struct ManaSoFar
{
    QString letters;
    int times = 1;
    std::optional<int> amount;
    QList<int> left; ///< how many of each SameLines have not been applied yet
    bool operator==(const ManaSoFar &) const = default;
};

/// Applies one line: the type, then the amount.
ManaSoFar applyLine(ManaSoFar mana, const rules::ReplacementSpec::ManaProduce &line, int chosenColor)
{
    const int type = line.chooseAny ? chosenColor : line.type;
    for (QChar &letter : mana.letters) {
        const int index = rules::ManaPool::indexOf(letter);
        if (index < 0 || (line.only >= 0 && index != line.only)) {
            continue;
        }
        if (type >= 0) {
            letter = rules::ManaPool::letter(type);
        } else if (line.color >= 0 && index != 5) {
            letter = rules::ManaPool::letter(line.color); // ReplaceColor changes coloured mana only
        }
    }
    if (line.singleMana) {
        mana.letters = mana.letters.left(1);
        mana.times = 1;
        mana.amount = 1;
    }
    mana.times *= line.amountMultiplier;
    if (mana.amount) {
        *mana.amount *= line.amountMultiplier;
    }
    return mana;
}
} // namespace

QString producingReplacer(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *source,
                          Server_Player *activator,
                          std::optional<int> amount)
{
    for (const MayApply &may : gather(game, library, source, activator, MadeBy::Tap)) {
        if (verdictFor(may, amount) != Verdict::No) {
            return may.holderName;
        }
    }
    return {};
}

ManaReplacement replaceProduced(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Card *source,
                                Server_Player *activator,
                                const QString &mana,
                                std::optional<int> amount,
                                MadeBy madeBy,
                                int chosenColor)
{
    ManaReplacement out;
    out.mana = mana;
    QList<SameLines> lines;
    ManaSoFar start{mana, 1, amount, {}};
    for (const MayApply &may : gather(game, library, source, activator, madeBy)) {
        const auto same = std::find_if(lines.begin(), lines.end(),
                                       [&may](const SameLines &each) { return doTheSame(each.may, may); });
        if (same != lines.end()) {
            ++same->count;
        } else {
            lines.append({may, 1});
        }
    }
    for (const SameLines &each : std::as_const(lines)) {
        start.left.append(each.count);
    }
    // CR 616.1: the affected player picks which line applies next, each applies once, and a line can start to apply
    // when another changed the amount (Damping Sphere and a doubled Forest, CR 616.1f). Every order is followed. The
    // one that makes the most is used; when the type depends on the order, the choice is the player's.
    const auto kindsOf = [](const ManaSoFar &made) {
        QSet<QChar> kinds;
        for (const QChar letter : made.letters) {
            kinds.insert(letter);
        }
        return kinds;
    };
    std::optional<ManaSoFar> best;
    QList<ManaSoFar> reached{start};
    for (int at = 0; at < reached.size(); ++at) {
        const ManaSoFar now = reached[at];
        QList<int> next;
        for (int i = 0; i < lines.size(); ++i) {
            const Verdict verdict = now.left[i] > 0 ? verdictFor(lines[i].may, now.amount) : Verdict::No;
            if (verdict == Verdict::No) {
                continue;
            }
            if (verdict == Verdict::Unknown || !lines[i].may.line.replacesMana()) {
                out.refuse =
                    QStringLiteral("%1 may change the mana this makes; tap it by hand").arg(lines[i].may.holderName);
                return out;
            }
            next.append(i);
        }
        for (const int i : std::as_const(next)) {
            const rules::ReplacementSpec::ManaProduce &line = lines[i].may.line;
            if (line.chooseAny && (chosenColor < 0 || chosenColor > 4)) {
                // "mana of a color of your choice": the activator names the colour; without one the tap asks for it.
                out.needsColor = true;
                return out;
            }
            ManaSoFar after = applyLine(now, line, chosenColor);
            --after.left[i];
            if (!reached.contains(after)) {
                reached.append(after);
            }
        }
        if (!next.isEmpty()) {
            continue;
        }
        if (best && kindsOf(*best) != kindsOf(now)) {
            out.refuse = QStringLiteral("several mana replacements apply; tap it by hand");
            return out;
        }
        if (!best || now.letters.size() * now.times > best->letters.size() * best->times) {
            best = now;
        }
    }
    out.mana = best->letters.repeated(best->times);
    return out;
}
} // namespace manareplace

namespace
{
/// The result of resolving one tap's mana after `ProduceMana` replacements and TapsForMana bonuses.
struct TapManaOutcome
{
    enum Status
    {
        Done,
        NeedsReplacementColor,
        NeedsBonusPick,
        Refused,
    } status = Refused;
    QString produced;  ///< final letters added, in order (Done)
    int bonusSize = 0; ///< how many of them came from TapsForMana bonuses (Done)
    QString reason;    ///< Refused: why the tap changes nothing
    bool unsupported = false;
    QString pickChoices; ///< NeedsBonusPick: the kinds to choose from, in order
    int pickAmount = 1;  ///< NeedsBonusPick: how many bonuses one answer sets (ManaTapResult::amount)
};

/// Works out what tapping @p card for @p ability adds: its own mana @p ownProduced after the readable
/// `Event$ ProduceMana` replacements, then the readable TapsForMana bonuses (CR 106.12a). One that needs a choice or
/// can't be read stops with the matching status instead of guessing. @p bonusBase and @p bonusBaseExact are what the
/// bonuses match their `Produced$` filters against; @p bonusPicks answers the replacement-colour and bonus questions
/// (consumed as answered), and @p bonusRiders receives the T8-445 bonus riders (reset when a replacement changes the
/// mana the bonus reads). @p plainPick: the ability has no pick of its own, so a replacement colour is a plain pick.
TapManaOutcome resolveTapMana(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              Server_Player *player,
                              const Server_Card *card,
                              bool tapsForMana,
                              bool plainPick,
                              const QString &bonusBase,
                              bool bonusBaseExact,
                              const QString &ownProduced,
                              std::optional<int> replaceAmount,
                              QStringList &bonusPicks,
                              QList<std::tuple<int, int, QString>> &bonusRiders)
{
    auto refusedTap = [](const QString &reason, bool unsupported = false) {
        TapManaOutcome out;
        out.status = TapManaOutcome::Refused;
        out.reason = reason;
        out.unsupported = unsupported;
        return out;
    };
    bonusRiders.clear();
    QString unreadable;
    QList<BonusMana> bonuses =
        bonusesOf(game, player, card, library, bonusBase, bonusBaseExact, unreadable, bonusRiders, tapsForMana);
    if (!unreadable.isEmpty()) {
        return refusedTap(QStringLiteral("%1 may add mana when this taps; tap it by hand").arg(unreadable), true);
    }
    QString produced = ownProduced;
    if (tapsForMana) {
        // MANA-PRODUCE-REPLACE: the `Event$ ProduceMana` lines the server read change the mana made (a type, an
        // amount); one it can't judge refuses the tap. They come first: the bonuses read what the permanent made.
        manareplace::ManaReplacement replaced = manareplace::replaceProduced(game, library, card, player, produced,
                                                                             replaceAmount, manareplace::MadeBy::Tap);
        if (replaced.needsColor) {
            // The colour answer is a plain pick, or a `bonus:` one when the ability has picks of its own.
            const QString answer = bonusPicks.value(0);
            const int colorIndex = answer.size() == 1 ? rules::ManaPool::indexOf(answer.at(0)) : -1;
            if (plainPick && !answer.isEmpty() && (colorIndex < 0 || colorIndex > 4)) {
                return refusedTap(QStringLiteral("%1 is not one of WUBRG").arg(answer));
            }
            if (colorIndex < 0 || colorIndex > 4) {
                TapManaOutcome out;
                out.status = TapManaOutcome::NeedsReplacementColor;
                return out;
            }
            bonusPicks.removeFirst();
            replaced = manareplace::replaceProduced(game, library, card, player, produced, replaceAmount,
                                                    manareplace::MadeBy::Tap, colorIndex);
        }
        if (!replaced.refuse.isEmpty()) {
            return refusedTap(replaced.refuse, true);
        }
        if (replaced.mana != produced) {
            // A trigger for mana of one colour (`Produced$`) looks at the mana that was made (CR 106.12a).
            produced = replaced.mana;
            bonusRiders.clear();
            bonuses = bonusesOf(game, player, card, library, produced, true, unreadable, bonusRiders, tapsForMana);
            if (!unreadable.isEmpty()) {
                return refusedTap(QStringLiteral("%1 may add mana when this taps; tap it by hand").arg(unreadable),
                                  true);
            }
        }
    }
    // MANA-QW: each "one mana of any type that permanent produced" bonus. With one kind produced there is nothing to
    // choose; with two or more the player picks (BONUS-PICK).
    auto kindsFor = [&](int kind) -> QString {
        if (kind == kAnyColor) {
            return rules::wubrgLetters();
        }
        QString k;
        for (const QChar c : produced) {
            if (!k.contains(c) && (kind == kReflectType || c != QLatin1Char('C'))) {
                k.append(c);
            }
        }
        return k;
    };
    for (int bi = 0; bi < bonuses.size(); ++bi) {
        if (bonuses[bi].kind == kNoPick) {
            continue;
        }
        const QString kinds = kindsFor(bonuses[bi].kind);
        if (kinds.size() > 1) {
            if (bonusPicks.isEmpty()) {
                int sameKindsCount = 0;
                for (int j = bi; j < bonuses.size(); ++j) {
                    if (bonuses[j].kind != kNoPick && kindsFor(bonuses[j].kind) == kinds) {
                        ++sameKindsCount;
                    }
                }
                TapManaOutcome out;
                out.status = TapManaOutcome::NeedsBonusPick;
                out.pickChoices = kinds;
                out.pickAmount = sameKindsCount;
                return out;
            }
            const QString pick = bonusPicks.takeFirst();
            if (pick.size() != 1 || !kinds.contains(pick)) {
                return refusedTap(QStringLiteral("%1 is not one of %2").arg(pick, kinds));
            }
            bonuses[bi].letters = pick;
            continue;
        }
        bonuses[bi].letters = kinds;
    }
    QString bonus;
    for (const BonusMana &added : std::as_const(bonuses)) {
        if (!tapsForMana || added.letters.isEmpty()) {
            bonus += added.letters;
            continue;
        }
        const manareplace::ManaReplacement replaced =
            manareplace::replaceProduced(game, library, added.source, added.controller, added.letters,
                                         int(added.letters.size()), manareplace::MadeBy::Trigger);
        if (!replaced.refuse.isEmpty() || replaced.needsColor) {
            return refusedTap(replaced.needsColor ? QStringLiteral("a bonus needs a colour choice; tap it by hand")
                                                  : replaced.refuse,
                              true);
        }
        bonus += replaced.mana;
    }
    TapManaOutcome out;
    out.status = TapManaOutcome::Done;
    out.produced = produced + bonus;
    out.bonusSize = static_cast<int>(bonus.size());
    return out;
}

/// The loyalty, mill and energy parts of a printed mana ability's cost (`AddCounter<N/LOYALTY>`, `Mill<N>`,
/// `PayEnergy<N>`), read back from its `Cost$`: ManaAbility keeps only what the other cost parts need.
struct NonManaCost
{
    int loyalty = 0;
    /// A loyalty part was there even when it changes nothing (`+0` / `-0`): it is still the turn's loyalty activation.
    bool loyaltyCost = false;
    int mill = 0;
    int energy = 0;
    [[nodiscard]] bool any() const
    {
        return loyaltyCost || mill > 0 || energy > 0;
    }
};

NonManaCost nonManaCostOf(const rules::CardFace &face, const rules::ManaAbility &ability)
{
    NonManaCost out;
    if (!ability.source.startsWith(QLatin1String("A:"))) {
        return out;
    }
    bool ok = false;
    const int index = ability.source.mid(2).toInt(&ok);
    if (!ok || index < 0 || index >= face.abilities.size()) {
        return out;
    }
    const rules::Cost cost = rules::cachedAbilityCost(face, face.abilities[index]);
    for (const rules::CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("AddCounter") || part.kind == QLatin1String("SubCounter")) {
            // Only a LOYALTY part is a loyalty ability; a charge/storage counter cost is not (loyaltyDelta is null).
            if (const std::optional<int> delta = part.loyaltyDelta()) {
                out.loyalty += *delta; // negative: a minus loyalty ability
                out.loyaltyCost = true;
            }
        } else if (serverrules::isMillCostPart(part)) {
            out.mill += part.amount;
        } else if (part.kind == QLatin1String("PayEnergy")) {
            out.energy += part.amount;
        }
    }
    return out;
}

/// The player's energy counter id, -1 when they have never had energy.
int energyCounterId(const Server_Player *player)
{
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
            return counter->getId();
        }
    }
    return -1;
}
} // namespace

ManaTapper::ManaTapper(Server_Game *_game, Server_Player *_player, const rules::CardScriptLibrary &_library)
    : game(_game), player(_player), library(_library)
{
}

int ManaTapper::counterIdFor(const Server_Player *player, QChar letter)
{
    const QString name = counterNameFor(letter);
    if (name.isEmpty()) {
        return -1;
    }
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName() == name) {
            return counter->getId();
        }
    }
    return -1;
}

ManaTapResult ManaTapper::tap(Server_Card *card,
                              int abilityIndex,
                              const QStringList &choice,
                              GameEventStorage &ges,
                              const QString &abilityKey) const
{
    ManaTapResult result = !abilityKey.isEmpty() ? check(card, abilityIndex, choice, abilityKey)
                           : abilityIndex < 0    ? checkAny(card, choice)
                                                 : check(card, abilityIndex, choice);
    if (result.status == ManaTapResult::Refused && result.unsupported && card) {
        // GAP-LOG: a mana ability the server does not model (every refusal of a tap passes through here).
        gaplog::noteResolveGap(game, QStringLiteral("refused:mana"), card->getName(),
                               QStringLiteral("A:%1").arg(abilityIndex), {}, result.reason, QStringLiteral("mana"));
    }
    if (result.status == ManaTapResult::Done) {
        applyRecording(result, ges);
    }
    return result;
}

namespace
{
/// `Mill<N>` in a mana ability's cost: the top N cards of the player's library go to the graveyard. The milled cards
/// are held as the resolver's own Mill step in `record.riderRecord`, so undoing the mana puts them back. check() has
/// already refused a short library and any replacer.
void payMillCost(Server_Game *game,
                 Server_Player *player,
                 const rules::CardScriptLibrary &library,
                 ManaTapResult &checked,
                 GameEventStorage &ges)
{
    ManaRecord &record = checked.record;
    if (record.kind != ManaRecord::TapForMana || checked.abilityIndex < 0 || !checked.abilityKey.isEmpty()) {
        return;
    }
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    Server_Card *card = table ? table->getCard(record.cardId) : nullptr;
    const rules::CardFace *facePtr = effectiveManaFaceOf(game, library, card);
    if (!card || !facePtr) {
        return;
    }
    const rules::CardFace &face = *facePtr;
    bool faceHasMillCost = false;
    for (const rules::ScriptAbility &ab : face.abilities) {
        if (rules::ManaLinkSpec(ab).cost().contains(QLatin1String("Mill<"))) {
            faceHasMillCost = true;
            break;
        }
    }
    if (!faceHasMillCost) {
        return;
    }
    int amount = 0;
    {
        serverrules::BoardEvalScope evalScope(game, library);
        const QList<rules::ManaAbility> abilities = manaAbilitiesOf(game, library, card, face);
        if (checked.abilityIndex >= abilities.size()) {
            return;
        }
        amount = nonManaCostOf(face, abilities[checked.abilityIndex]).mill;
    }
    if (amount <= 0) {
        return;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Mill;
    step.playerId = player->getPlayerId();
    step.milledCardIds = serverrules::millForCost(player, ges, amount);
    if (!step.milledCardIds.isEmpty()) {
        record.costSteps(player).append(step);
    }
}

/// A rider that did not run must not be silent (the mana it came with was already added): tell the table, so the
/// players can do the rest by hand.
void noteRiderNotRun(const Server_Game *game,
                     GameEventStorage &ges,
                     const Server_Player *player,
                     const QString &cardName,
                     const QString &reason)
{
    gaplog::noteResolveGap(game, QStringLiteral("refused:mana"), cardName, {}, {}, reason,
                           QStringLiteral("mana-rider"));
    ges.enqueueGameEvent(gaplog::resolveRefusedNotice(-1, cardName, {}, reason, true), player->getPlayerId());
}
} // namespace

QList<ResolveUndoStep> &ManaRecord::costSteps(const Server_Player *player)
{
    if (!riderRecord) {
        riderRecord = std::make_shared<ResolveRecord>();
        riderRecord->noSpell = true; // no spell: a mana ability or a payment is not on the stack
        riderRecord->casterPlayerId = player->getPlayerId();
    }
    return riderRecord->steps;
}

void ManaTapper::applyRecording(ManaTapResult &checked, GameEventStorage &ges) const
{
    if (checked.record.payers.isEmpty()) {
        ManaRecord::Payer own;
        own.playerId = player->getPlayerId();
        checked.record.payers.append(own);
    }
    ManaRecord::Payer &own = checked.record.payers.first();
    for (auto it = own.counterDeltas.cbegin(); it != own.counterDeltas.cend(); ++it) {
        if (it.value() >= 0) {
            continue;
        }
        const int type = player->manaTypeForCounter(it.key());
        if (type >= 0) {
            const Server_Counter *counter = player->getCounters().value(it.key(), nullptr);
            const int before = counter ? counter->getCount() : 0;
            int combat = 0;
            const int spent = player->takePersistentMana(type, -it.value(), before, &combat);
            if (spent > 0) {
                own.persistentSpent.at(type) += spent;
                own.combatSpent.at(type) += combat;
                own.persistentEpoch = game->getTurnEpoch();
            }
        }
    }
    if (!checked.record.sacrificed) {
        apply(checked, ges);
        payMillCost(game, player, library, checked, ges);
        runRider(checked, ges);
        runBonusRider(checked, ges);
        return;
    }
    // A sacrifice cost (MANA-S9): remember the permanent as it is now, pay the rest, then move it. The undo is the
    // resolver's own LeaveBattlefield step.
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    const int sacrificedId =
        checked.record.sacrificedCardId >= 0 ? checked.record.sacrificedCardId : checked.record.cardId;
    Server_Card *card = table ? table->getCard(sacrificedId) : nullptr;
    Server_Player *owner = nullptr;
    if (!card || !effectsupport::findOwner(game, card, player, owner).isEmpty()) {
        apply(checked, ges);
        checked.record.sacrificed = false;
        runRider(checked, ges);
        runBonusRider(checked, ges);
        return;
    }
    QList<Server_Card *> allSacrificed{card};
    for (const int extraId : std::as_const(checked.record.sacrificedCardIds)) {
        Server_Card *extraCard = table->getCard(extraId);
        if (extraCard && extraCard != card) {
            allSacrificed.append(extraCard);
        }
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::LeaveBattlefield;
    const bool leavesElsewhere =
        checked.record.leftTo == QLatin1String("Exile") || checked.record.leftTo == QLatin1String("Hand");
    const QString leftZone = rules::serverZoneOfForgeWordOr(checked.record.leftTo, ZoneNames::GRAVE);
    for (Server_Card *sacCard : std::as_const(allSacrificed)) {
        step.leftBattlefield.append(
            effectsupport::snapshotCard(sacCard, player->getPlayerId(), owner->getPlayerId(), leftZone, 0));
        step.leftBattlefield.last().damage = sacCard->getDamage();
    }
    const rules::CardFacts sacFacts = serverrules::sacrificedFactsOf(library, card);
    checked.record.turnHistoryBefore = game->getTurnHistory();
    checked.record.turnHistoryEpoch = game->getTurnHistoryEpoch();
    for (Server_Card *sacCard : std::as_const(allSacrificed)) {
        for (Server_Card *attached : sacCard->getAttachedCards()) {
            if (attached->getZone() && attached->getZone()->getPlayer()) {
                step.detachedAttachments.append({attached->getZone()->getPlayer()->getPlayerId(), attached->getId(),
                                                 player->getPlayerId(), sacCard->getId(),
                                                 attached->castAs().mode == CastMode::Bestow});
            }
        }
    }
    if (!leavesElsewhere) {
        for (Server_Card *sacCard : std::as_const(allSacrificed)) {
            serverrules::noteSacrificeEvent(game, player, sacCard);
        }
    }
    apply(checked, ges);
    runRider(checked, ges); // while the permanent is still there: the rider's token names it as its source
    runBonusRider(checked, ges);
    if (!leavesElsewhere) {
        for (Server_Card *sacCard : std::as_const(allSacrificed)) {
            const rules::CardFacts facts =
                sacCard == card ? sacFacts : serverrules::sacrificedFactsOf(library, sacCard);
            serverrules::noteSacrificeHistory(game, library, player, owner, sacCard, &facts);
        }
    }
    effectsupport::leaveBattlefield(ges, player, owner, allSacrificed, leftZone, 0);
    for (int i = 0; i < step.leftBattlefield.size() && i < allSacrificed.size(); ++i) {
        if (!step.leftBattlefield.at(i).wasToken) {
            step.leftBattlefield[i].movedCardId = allSacrificed.at(i)->getId();
        }
    }
    checked.record.leftStep = step;
}

void ManaTapper::runRider(ManaTapResult &checked, GameEventStorage &ges) const
{
    ManaRecord &record = checked.record;
    if (record.riderSvar.isEmpty()) {
        return;
    }
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
    Server_Card *source = table ? table->getCard(record.cardId) : nullptr;
    if (!source || !stack) {
        noteRiderNotRun(game, ges, player, record.cardName,
                        QStringLiteral("its extra effect could not be put on the stack; do it by hand"));
        return;
    }
    // A mana ability uses no stack: the rider is put on the stack as a trigger token only so the generic resolver can
    // run it, and resolves at once. Nothing else gets priority in between.
    // A granted ability's rider is read from the card that granted it, so the token is made as that card's face.
    QString faceName = source->getName();
    QString providerId = source->getProviderId();
    QString activeFace = source->getActiveFace();
    if (!record.riderFace.isEmpty()) {
        if (!library.find(record.riderFace)) {
            noteRiderNotRun(game, ges, player, record.cardName,
                            QStringLiteral("the card that granted its extra effect has no script; do it by hand"));
            return;
        }
        faceName = record.riderFace;
        activeFace = record.riderFace;
        providerId = QString();
    }
    Server_Card *token =
        effectsupport::createAbilityOffer(player, stack, {faceName, providerId}, QString(),
                                          AbilityTokenMark{source, -1, rules::kImmediateTriggerOffer}, ges);
    token->setActiveFace(activeFace);
    token->setOfferedTriggerSvar(record.riderSvar);
    token->setRiderActivationIndex(record.limitIndex); // ConditionActivationLimit$ counts this mana ability's turn
    if (record.xPaid >= 0) {
        token->setXPaid(record.xPaid); // X-PAID: the rider's `Count$xPaid` is what the cost spent
    }
    if (!record.paidSacrificed.isEmpty() || !record.paidDiscarded.isEmpty() || !record.paidExiled.isEmpty() ||
        !record.paidReturned.isEmpty()) {
        const auto optional = [](const QList<rules::CardFacts> &facts) {
            return facts.isEmpty() ? std::nullopt : std::optional<QList<rules::CardFacts>>(facts);
        };
        token->setPaidCards(optional(record.paidSacrificed), optional(record.paidDiscarded), {}, {},
                            optional(record.paidExiled));
        if (!record.paidReturned.isEmpty()) {
            token->setPaidReturned(std::optional<QList<rules::CardFacts>>(record.paidReturned));
        }
    }
    if (!record.paidTapped.isEmpty()) {
        token->setPaidTapped(std::optional<QList<rules::CardFacts>>(record.paidTapped));
    }
    TriggerEventRecord riderEvent;
    riderEvent.player = player->getPlayerId();
    riderEvent.activator = player->getPlayerId(); // the player who tapped
    riderEvent.cardController = player->getPlayerId();
    token->setOfferedEvent(riderEvent);
    const int tokenId = token->getId();
    if (record.riderAsks) {
        // Mana may be tapped in the middle of paying a cost, so the question waits: the rider stays on the stack for
        // its controller to resolve, and undoing the mana withdraws it.
        record.riderTokenId = tokenId;
        record.offeredTokens.append({player->getPlayerId(), tokenId});
        return;
    }
    auto resolved = std::make_shared<ResolveRecord>();
    QString warning;
    const QString reason =
        CardEffectResolver(game, player, library).resolve(token, stack, ges, resolved.get(), &warning);
    if (!reason.isEmpty() || (stack->getCard(tokenId) && stack->getCard(tokenId)->isOfferedTrigger())) {
        effectsupport::withdrawOffers(game, {{player->getPlayerId(), tokenId}}, ges);
        noteRiderNotRun(game, ges, player, record.cardName,
                        reason.isEmpty() ? QStringLiteral("its extra effect needs an answer; do it by hand") : reason);
        return;
    }
    if (!warning.isEmpty()) {
        noteRiderNotRun(game, ges, player, record.cardName, warning);
    }
    if (record.riderRecord) {
        resolved->steps = record.riderRecord->steps + resolved->steps; // the costs were paid before the rider ran
    }
    record.riderRecord = resolved;
}

void ManaTapper::runBonusRider(ManaTapResult &checked, GameEventStorage &ges) const
{
    ManaRecord &record = checked.record;
    if (record.bonusRiders.isEmpty()) {
        return;
    }
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
    Server_Card *tapped = table ? table->getCard(record.cardId) : nullptr;
    if (!tapped || !stack) {
        noteRiderNotRun(game, ges, player, record.cardName,
                        QStringLiteral("its extra effect could not be put on the stack; do it by hand"));
        return;
    }
    // T8-445: a TapsForMana bonus's rider runs with the mana, on a throwaway trigger token whose source is the
    // enchantment and whose `TriggeredCard` is the tapped permanent (Barbflare Gremlin's damage).
    for (ManaRecord::BonusRider &rider : record.bonusRiders) {
        // "Whenever a player taps a land": the holder of the trigger may be another player, on whose battlefield the
        // source stands.
        Server_Player *holder = qobject_cast<Server_Player *>(game->getPlayer(rider.sourcePlayerId));
        Server_CardZone *holderTable = holder ? holder->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
        Server_Card *source = holderTable ? holderTable->getCard(rider.sourceId) : nullptr;
        if (!source) {
            noteRiderNotRun(game, ges, player, record.cardName,
                            QStringLiteral("its extra effect could not be put on the stack; do it by hand"));
            continue;
        }
        Server_Card *token =
            effectsupport::createAbilityOffer(player, stack, {source->getName(), source->getProviderId()}, QString(),
                                              AbilityTokenMark{source, -1, rules::kImmediateTriggerOffer}, ges);
        token->setActiveFace(source->getActiveFace());
        token->setOfferedTriggerSvar(rider.svar);
        TriggerEventRecord riderEvent;
        riderEvent.player = player->getPlayerId();
        riderEvent.activator = player->getPlayerId();      // TriggeredActivator: who tapped the land
        riderEvent.cardController = player->getPlayerId(); // TriggeredCardController
        riderEvent.card = tapped;                          // TriggeredCard: the tapped permanent
        riderEvent.cardZoneChanges = tapped->getZoneChanges();
        token->setOfferedEvent(riderEvent);
        const int tokenId = token->getId();
        auto resolved = std::make_shared<ResolveRecord>();
        QString warning;
        const QString reason =
            CardEffectResolver(game, player, library).resolve(token, stack, ges, resolved.get(), &warning);
        if (!reason.isEmpty() || (stack->getCard(tokenId) && stack->getCard(tokenId)->isOfferedTrigger())) {
            effectsupport::withdrawOffers(game, {{player->getPlayerId(), tokenId}}, ges);
            noteRiderNotRun(game, ges, player, source->getName(),
                            reason.isEmpty() ? QStringLiteral("its extra effect needs an answer; do it by hand")
                                             : reason);
            continue;
        }
        if (!warning.isEmpty()) {
            noteRiderNotRun(game, ges, player, source->getName(), warning);
        }
        rider.record = resolved;
    }
}

void ManaTapper::apply(ManaTapResult &checked, GameEventStorage &ges) const
{
    player->syncRestrictedMana(); // before the counters rise: lots a hook-less change left behind must not be revived
    // Everything checked: tap and add the mana in one batch.
    if (!checked.record.notTapped) {
        mutators::setCardTapped(player, ges, checked.record.cardId, true, true);
    }
    // MANA-Q: a `Q` cost untaps the permanent instead of tapping it.
    if (checked.record.untappedSource) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            mutators::setCardTapped(player, ges, card, false, true);
        }
    }
    // MANA-TAPX: the permanents a `tapXType<N/Valid>` cost taps (check() picked them from the untapped ones).
    for (const int id : checked.record.tappedIds) {
        mutators::setCardTapped(player, ges, id, true, true);
    }
    // MANA-UNTAP-PICK: the permanents an `untapYType<N/Valid>` cost untapped, on their controller's battlefield.
    for (const ManaRecord::UntappedPick &pick : checked.record.untappedPicks) {
        auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pick.playerId, nullptr));
        Server_CardZone *controllerTable =
            controller ? controller->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
        if (Server_Card *picked = controllerTable ? controllerTable->getCard(pick.cardId) : nullptr) {
            mutators::setCardTapped(controller, ges, picked, false, true);
        }
    }
    // MANA-COST-PICK: the cards a Discard/ExileFromGrave/ExileFromHand cost had the player pick leave their zone.
    if (checked.record.kind == ManaRecord::TapForMana && !checked.record.altExiled.isEmpty()) {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE, nullptr);
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE, nullptr);
        for (const ManaRecord::AltExiled &pick : checked.record.altExiled) {
            Server_CardZone *from = pick.fromGrave ? grave : hand;
            Server_CardZone *to = !pick.discarded ? exile : (pick.redirected ? exile : grave);
            Server_Card *card = from ? from->getCard(pick.cardId) : nullptr;
            if (!card || !to) {
                continue;
            }
            effectsupport::moveCards(ges, player, from, {card}, to, 0);
            if (pick.discarded) {
                if (Server_Card *gone = to->getCard(pick.cardId)) {
                    game->noteDiscard(gone, player->getPlayerId());
                }
            }
        }
        if (checked.record.collectEvidence) {
            // Mode$ CollectEvidence: the picks were exiled as collecting evidence (CR 701.59).
            game->notePlayerEvent(rules::TriggerSpec::Event::CollectEvidence, player->getPlayerId());
        }
    }
    if (!checked.record.exhaustKey.isEmpty()) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            card->exhaust(checked.record.exhaustKey);
            game->notePlayerEvent(rules::TriggerSpec::Event::ExhaustActivated, player->getPlayerId());
        }
    }
    if (checked.record.returnMarkSet) {
        // Undiscovered Paradise: the permanent goes back to hand at its controller's next untap step.
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            card->setReturnAtUntap(true);
        }
    }
    if (checked.record.exertSet) {
        // MANA-EXERT: the permanent skips its controller's next untap step (Server_Game::holdUntapRestricted).
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            card->setExerted(true);
            game->noteCardEvent(rules::TriggerSpec::Event::Exerted, card); // P5d: Mode$ Exerted
        }
    }
    if (checked.record.limitIndex >= 0) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            card->addActivation(checked.record.limitIndex, checked.record.limitEpoch);
        }
    }
    if (checked.record.xRemoved != 0) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.cardId) : nullptr) {
            if (checked.record.xRemoved > 0) {
                effecthandlers::removeCounters(ges, player, table, card, checked.record.xCounter,
                                               checked.record.xRemoved);
            } else {
                mutators::setCardCounterByType(ges, player->getPlayerId(), table, card, checked.record.xCounter,
                                               checked.record.xBefore - checked.record.xRemoved);
            }
        }
    }
    if (checked.record.kind == ManaRecord::TapForMana && checked.record.loyaltyRecorded) {
        // PW-LOYALTY: `AddCounter<N/LOYALTY>` raises the permanent's loyalty and uses its turn's loyalty activation.
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *card = table ? table->getCard(checked.record.loyaltySourceId) : nullptr) {
            mutators::setCardCounterByType(ges, player->getPlayerId(), table, card, QStringLiteral("loyalty"),
                                           checked.record.loyaltyBefore + checked.record.loyaltyDelta);
            card->recordLoyaltyAct(game->getTurnEpoch());
        }
    }

    for (const ManaRecord::Payer &entry : checked.record.payers) {
        Server_Player *payer = entry.playerId < 0 || entry.playerId == player->getPlayerId()
                                   ? player
                                   : qobject_cast<Server_Player *>(game->getPlayers().value(entry.playerId, nullptr));
        if (!payer) {
            continue;
        }
        for (auto it = entry.counterDeltas.cbegin(); it != entry.counterDeltas.cend(); ++it) {
            addToCounter(payer, it.key(), it.value(), ges);
        }
    }
    for (const rules::ManaLot &lot : checked.record.lotsAdded) {
        player->restrictedMana().add(lot);
    }
    for (const rules::ProvenanceLot &lot : checked.record.provAdded) {
        player->restrictedMana().addProvenance(lot);
    }
    if (checked.record.lifePaid > 0) {
        {
            // ValidCause$: life paid as a cost is lost to the paying player's own spell or ability (CR 118.3).
            const Server_Game::LifeLossCauseScope cause(game, player->getPlayerId());
            mutators::changeLife(player, ges, -checked.record.lifePaid, &checked.record.costSteps(player));
        }
        // Mode$ PayLife: life paid as a cost, with the amount TriggerCount$LifeAmount reads.
        game->notePlayerEvent(rules::TriggerSpec::Event::PayLife, player->getPlayerId(), checked.record.lifePaid);
    }
    if (checked.record.selfDamage > 0) {
        // #1985: the painland rider is damage the permanent deals to its controller, not more life paid: `IsDamage$
        // True` life-loss replacements (Worship, Archon of Coronation) apply, and DamageDone watchers hear it.
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        Server_Card *source = table ? table->getCard(checked.record.cardId) : nullptr;
        // CR 605.3: a mana ability resolves at once, so its damage is one event dealt now by the planner that
        // decides every other damage: shields, prevention effects, "can't be prevented" (CR 615.12) and amount lines.
        // All it did (life lost or gained by any player, a shield used up, a once-only Effect retired) is one list of
        // undo steps.
        damageplanner::DamageEventHit hit;
        hit.source = source;
        hit.sourceController = player;
        hit.sourceControllerId = player->getPlayerId();
        hit.victim = player;
        hit.amount = checked.record.selfDamage;
        damageplanner::ImmediateDamageOutcome outcome;
        QString notDealt;
        {
            // ValidCause$: damage has no cause (CR 119.3a), whatever effect may be running around this tap.
            const Server_Game::LifeLossCauseScope noCause(game, -1);
            notDealt = damageplanner::dealImmediateDamage(game, library, ges, hit, outcome);
        }
        if (!notDealt.isEmpty()) {
            noteRiderNotRun(game, ges, player, source ? source->getName() : QString(), notDealt);
        }
        if (!outcome.steps.isEmpty()) {
            checked.record.costSteps(player) += outcome.steps;
        }
        if (!outcome.events.isEmpty()) {
            checked.record.offeredTokens += effectsupport::offerDamage(game, outcome.events, ges);
        }
    }
    // CS10: a mana ability is an activated ability too (CR 605.1a). Watchers that name no ValidSA$, or only hasTapCost
    // / !hasTapCost (Artifact Possession, Haunting Wind, Powerleech: "without {T} in its activation cost"), hear it;
    // the TapCost kind keeps a land's {T} ability out of !hasTapCost and a mana ability with no {T} cost (a Treasure)
    // in it.
    if (!checked.convoke) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *source = table ? table->getCard(checked.record.cardId) : nullptr) {
            QStringList kinds = {QStringLiteral("ManaAbility")};
            if (!checked.record.notTapped) {
                kinds.append(QStringLiteral("TapCost"));
            }
            noteAbilityActivated(player, library, source, nullptr, kinds);
        }
    }
    // Whenever a permanent is tapped for mana (the mana itself, and any triggered mana ability, is already added).
    // A permanent sacrificed for running out of counters was still tapped for mana first (only those pay counters and
    // are sacrificed: a Sac cost never comes with a counter cost).
    const bool sourceSacrificed =
        checked.record.sacrificed && checked.record.sacrificedCardId < 0 && checked.record.xRemoved == 0;
    if (!checked.produced.isEmpty() && !checked.record.notTapped && !sourceSacrificed && !checked.convoke) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (Server_Card *tapped = table ? table->getCard(checked.record.cardId) : nullptr) {
            game->noteTappedForMana(tapped, player->getPlayerId(), checked.produced);
        }
    }
}

namespace
{
int tapTriggerDamageOf(const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       const rules::CardFace &face,
                       const AbilityLoss &loss)
{
    // CR 305.7 / Layer 6: a permanent that lost its printed abilities loses their self-tap triggers too.
    if (card->getFaceDown() || serverrules::losesIntrinsicAbilities(library, card) ||
        loss.kind == AbilityLossKind::Lost) {
        return 0;
    }
    return selfTapTriggerDamage(face);
}

} // namespace

struct InspectedManaSource
{
    const rules::CardFace *face = nullptr;
    AbilityLoss loss;
    QList<rules::ManaAbility> abilities;
    ManaTapResult blocked;
};

namespace
{
InspectedManaSource
inspectManaSourceForTap(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    InspectedManaSource out;
    if (!serverrules::exists(card)) {
        out.blocked = refused(QStringLiteral("%1 is phased out").arg(publicCardName(card))); // PHASING
        return out;
    }
    const rules::CardFace *face = effectiveManaFaceOf(game, library, card);
    if (!face) {
        if (card->getFaceDown()) {
            out.blocked = refused(QStringLiteral("face-down permanents are tapped for mana by hand"), true);
        } else if (card->getCopyOf().isEmpty() && card->getManualTypes().isEmpty() &&
                   serverrules::chooseFace(library, card).script) {
            out.blocked = refused(QStringLiteral("split card: tap it for mana by hand"), true);
        } else {
            out.blocked = refused(QStringLiteral("no card script for this card"), true);
        }
        return out;
    }
    out.loss = game->getAutomateCardEffects() ? abilityLossOf(game, library, card) : AbilityLoss{};
    if (out.loss.kind == AbilityLossKind::Unknown) {
        if (const QString changer = manaChangingPermanent(game, library, card); !changer.isEmpty()) {
            out.blocked =
                refused(QStringLiteral("%1 may change what this taps for; tap it by hand").arg(changer), true);
            return out;
        }
        out.blocked =
            refused(QStringLiteral("%1 may have lost its abilities; tap it by hand").arg(publicCardName(card)), true);
        return out;
    }
    out.abilities = manaAbilitiesOf(game, library, card, *face);
    if (out.abilities.isEmpty()) {
        if (out.loss.kind == AbilityLossKind::Lost) {
            if (grantedManaOf(game, library, card).unknown) {
                out.blocked = refused(QStringLiteral("whether %1 has a mana ability is uncertain; tap it by hand")
                                          .arg(publicCardName(card)),
                                      true);
                return out;
            }
            out.blocked = refused(QStringLiteral("%1 has lost all abilities").arg(publicCardName(card)), false);
            return out;
        }
        out.blocked = refused(noManaAbilityReason(*face), true);
        return out;
    }
    out.face = face;
    return out;
}

struct ResolvedManaOutput
{
    bool ok = false;
    bool choose = false;
    int amount = 0;
    QString options;
};

ResolvedManaOutput resolveManaOutput(const rules::ManaAbility &ability,
                                     const Server_Card *card,
                                     Server_Player *player,
                                     Server_Game *game,
                                     const rules::CardScriptLibrary &library)
{
    const std::optional<int> counted = amountOf(ability, card, player, game, library);
    if (!counted || *counted < 1) {
        return {};
    }
    int amount = *counted;
    bool isChoose = ability.choose;
    QString options;
    if (ability.reflected) {
        bool known = true;
        options = reflectedOptions(ability, card, player, game, library, known);
        if (!known) {
            return {};
        }
    } else if (ability.eachColor) {
        bool known = true;
        options = eachColorLetters(ability, player, game, library, known);
        if (!known) {
            return {};
        }
        amount = options.size();
    } else {
        options = ability.choose ? optionsOf(ability, card, player, library) : ability.fixed;
        if (ability.counted && !ability.choose && !options.isEmpty()) {
            options = QString(*counted, options.at(0));
        }
    }
    if (options.isEmpty()) {
        return {};
    }
    if (isChoose && options.size() == 1) {
        isChoose = false;
        options = QString(amount, options.at(0));
    }
    return {true, isChoose, amount, options};
}

/// What a tap for mana offers for @p ability: @p mana (a letter, or every letter in order when they differ) @p amount
/// times, and all it costs or does besides. The one place an option is described, so checkAny() can compare them.
ManaChoiceOption manaOptionOf(const rules::ManaAbility &ability,
                              int abilityIndex,
                              const rules::CardFace &face,
                              const QString &mana,
                              int amount,
                              int triggerDamage)
{
    ManaChoiceOption opt;
    opt.abilityIndex = abilityIndex;
    opt.abilityKey = isGranted(ability) ? ability.source : QString();
    opt.mana = mana;
    opt.amount = amount;
    opt.selfDamage = ability.selfDamage;
    opt.lifeCost = ability.lifeCost;
    opt.sacrificesSelf = ability.sacrificesSelf;
    opt.triggerDamage = triggerDamage;
    opt.sacrificeCost = pickCostText(ability);
    opt.sacrificeCostRaw = pickCostRaw(ability);
    if (ability.hasManaCost) {
        QStringList shards;
        for (const rules::ManaShard &shard : ability.manaCost.mana.shards) {
            shards << shard.text;
        }
        opt.manaCost = shards.join(QLatin1Char(' '));
    }
    if (ability.restricted) {
        opt.restriction = ability.restriction.text();
    }
    const NonManaCost extra = nonManaCostOf(face, ability);
    opt.others = QStringList{ability.taps ? QStringLiteral("T") : QString(),
                             ability.untaps ? QStringLiteral("Q") : QString(),
                             ability.selfDestination,
                             ability.xCounter,
                             ability.counterCostType,
                             QString::number(ability.counterCostAmount),
                             ability.sacrificesWhenEmpty ? QStringLiteral("empties") : QString(),
                             ability.exerts || ability.doesntUntap ? QStringLiteral("stays tapped") : QString(),
                             ability.returnsAtUntap ? QStringLiteral("returns") : QString(),
                             ability.exhaust ? QStringLiteral("exhaust") : QString(),
                             QString::number(ability.activationLimit),
                             ability.riderFace,
                             ability.riderSvar,
                             ability.addsKeywords.join(QLatin1Char(',')),
                             ability.addsKeywordsValidText,
                             ability.spentTriggerSvar,
                             extra.loyaltyCost ? QString::number(extra.loyalty) : QString(),
                             QString::number(extra.mill),
                             QString::number(extra.energy)}
                     .join(QLatin1Char('|'));
    return opt;
}

/// Whether tapping for @p opt costs the player nothing besides the tap.
bool isFreeOption(const ManaChoiceOption &opt)
{
    return opt.manaCost.isEmpty() && opt.selfDamage == 0 && opt.lifeCost == 0 && opt.triggerDamage == 0 &&
           !opt.sacrificesSelf && opt.sacrificeCost.isEmpty();
}

/// @p letters in WUBRGC order.
QString inWubrgcOrder(const QString &letters)
{
    QString ordered;
    for (const QChar c : rules::wubrgColorlessLetters()) {
        ordered += QString(letters.count(c), c);
    }
    return ordered;
}

/// Whether anything in play could change or add to what a tap makes (a `ProduceMana` replacement or a
/// TapsForMana bonus). Without one, summary() has no need to work through them card by card.
bool anyTapModifier(Server_Game *game, const rules::CardScriptLibrary &library)
{
    const std::shared_ptr<const TapModifierLines> lines = tapModifierLines(game, library);
    return !lines->bonuses.isEmpty() || !lines->replacements.isEmpty();
}

/// Puts @p letters (all of them when not @p choose, else the kinds to pick from) in the summary's shape.
void shapeDryRun(ManaDryRun &dry, const QString &letters, bool choose, int amount)
{
    dry.choose = choose && letters.size() > 1;
    dry.amount = amount;
    if (dry.choose) {
        dry.produces = inWubrgcOrder(letters);
    } else if (!letters.isEmpty() && letters.count(letters.at(0)) == letters.size()) {
        dry.produces = letters.left(1);
        dry.amount = choose ? amount : static_cast<int>(letters.size());
    } else {
        dry.produces = inWubrgcOrder(letters);
        dry.amount = letters.isEmpty() ? 0 : 1;
    }
}

/// Runs the tap's own resolveTapMana() over every output the ability can make (one per colour it can be told, and
/// per colour a replacement asks for) and puts what comes out in @p dry. A refusal of every output is the tap's.
std::optional<TapManaOutcome> dryResolve(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         Server_Player *player,
                                         const Server_Card *card,
                                         bool taps,
                                         const QStringList &runs,
                                         bool choose,
                                         ManaDryRun &dry)
{
    QStringList made;
    std::optional<TapManaOutcome> denied;
    bool changed = false;
    bool leftOut = false;
    for (const QString &run : runs) {
        QStringList colors{QString()};
        for (int c = 0; c < colors.size(); ++c) {
            QStringList picks = colors[c].isEmpty() ? QStringList() : QStringList{colors[c]};
            QList<std::tuple<int, int, QString>> riders;
            const TapManaOutcome out = resolveTapMana(game, library, player, card, taps, !choose, run, true, run,
                                                      static_cast<int>(run.size()), picks, riders);
            if (out.status == TapManaOutcome::Done) {
                made << out.produced;
                changed = changed || out.produced != run;
            } else if (out.status == TapManaOutcome::NeedsReplacementColor && colors[c].isEmpty()) {
                for (const QChar color : rules::wubrgLetters()) {
                    colors << QString(color);
                }
            } else if (out.status == TapManaOutcome::Refused) {
                denied = out;
            } else {
                leftOut = true; // a bonus the player picks a colour for can't be said in one entry
            }
        }
    }
    dry.partial = leftOut;
    if (made.isEmpty()) {
        return leftOut ? std::nullopt : denied;
    }
    if (!changed) {
        return std::nullopt;
    }
    dry.changed = true;
    QString kinds;
    bool uniform = true;
    for (const QString &output : std::as_const(made)) {
        uniform = uniform && !output.isEmpty() && output.size() == made.first().size() &&
                  output.count(output.at(0)) == output.size();
        if (uniform && !kinds.contains(output.at(0))) {
            kinds += output.at(0);
        }
    }
    if (uniform) {
        const int size = static_cast<int>(made.first().size());
        const bool several = kinds.size() > 1;
        shapeDryRun(dry, several ? kinds : QString(size, kinds.at(0)), several, size);
    } else if (std::all_of(made.cbegin(), made.cend(), [&](const QString &m) { return m == made.first(); })) {
        shapeDryRun(dry, made.first(), false, 0);
    } else {
        dry.partial = true; // a picked colour beside a fixed bonus: only the ability's own mana is said
    }
    return std::nullopt;
}

/// Whether @p face prints a battlefield mana line the mana path refuses.
bool hasRefusedManaLine(const rules::CardFace &face)
{
    for (int i = 0; i < face.abilities.size(); ++i) {
        const QString zone = rules::AbilitiesLinkSpec(face.abilities[i]).activationZone().trimmed();
        if (zone != QLatin1String("Hand") && zone != QLatin1String("Graveyard") &&
            !rules::manaAbilityReasons(face, i).isEmpty()) {
            return true;
        }
    }
    return false;
}

} // namespace

bool ManaChoiceOption::sameForPlayer(const ManaChoiceOption &other) const
{
    const auto parts = [](const ManaChoiceOption &o) {
        return std::tie(o.mana, o.amount, o.selfDamage, o.lifeCost, o.sacrificesSelf, o.triggerDamage, o.sacrificeCost,
                        o.manaCost, o.restriction, o.others);
    };
    return parts(*this) == parts(other);
}

ManaTapResult ManaTapper::check(Server_Card *card,
                                int abilityIndex,
                                const QStringList &rawChoice,
                                const QString &abilityKey,
                                ManaDryRun *dry) const
{
    serverrules::BoardEvalScope evalScope(game, library);
    // summary()'s dry run keeps going past an ordinary refusal, to say what the ability adds all the same. One the
    // server doesn't model ends it, as it ends a tap.
    const auto stop = [&](ManaTapResult result) -> std::optional<ManaTapResult> {
        if (dry && !result.unsupported) {
            if (dry->blocker == ManaRefusal::None) {
                dry->blocker = result.refusalKind;
            }
            return std::nullopt;
        }
        return result;
    };
    // The dry run's answer goes to every client, so it may not depend on which cards are in a library or hand, only
    // on how many there are. A check on those cards asks this first and is left to the tap itself.
    const auto hiddenFromDryRun = [dry](const char *zoneName) {
        return dry && (qstrcmp(zoneName, ZoneNames::DECK) == 0 || qstrcmp(zoneName, ZoneNames::HAND) == 0);
    };
    // BONUS-PICK: entries `bonus:X` answer the "one mana of a type it produced" TapsForMana bonuses; the rest are the
    // ability's own picks.
    QStringList choice;
    QStringList bonusPicks;
    for (const QString &entry : rawChoice) {
        if (entry.startsWith(QLatin1String("bonus:"))) {
            bonusPicks << entry.mid(6);
        } else {
            choice << entry;
        }
    }
    std::optional<InspectedManaSource> own;
    if (!dry) {
        own = inspectManaSourceForTap(game, library, card);
    }
    const InspectedManaSource &inspected = dry ? *dry->inspected : *own;
    if (!inspected.face) {
        return inspected.blocked;
    }
    const rules::CardFace &checkFace = *inspected.face;
    const AbilityLoss &loss = inspected.loss;
    const QList<rules::ManaAbility> &abilities = inspected.abilities;
    if (!abilityKey.isEmpty()) {
        // A granted ability is addressed by its key, never by a position that drifts when a grant changes.
        abilityIndex = -1;
        for (int i = 0; i < abilities.size(); ++i) {
            if (abilities[i].source == abilityKey) {
                abilityIndex = i;
            }
        }
        if (abilityIndex < 0) {
            return refused(QStringLiteral("that mana ability is no longer granted"));
        }
    } else if (abilityIndex >= 0 && abilityIndex < abilities.size() && isGranted(abilities[abilityIndex])) {
        return refused(QStringLiteral("no such mana ability"));
    }
    if (abilityIndex < 0 || abilityIndex >= abilities.size()) {
        return refused(QStringLiteral("no such mana ability"));
    }
    const rules::ManaAbility &ability = abilities[abilityIndex];
    // MANA-COST-PICK: a numeric entry answers a card-or-permanent pick of the cost (tapXType<N>, Discard,
    // ExileFrom...), in order; the remaining entries are the ability's mana choices. Only an ability with such a cost
    // reads them, so a storage counter's leading number still names X.
    QList<int> pickIds;
    if (!ability.tapValid.isEmpty() || !ability.cardPick.kind.isEmpty() || ability.sacAmountIsX) {
        for (int i = 0; i < choice.size();) {
            bool isNumber = false;
            const int id = choice[i].toInt(&isNumber);
            if (isNumber && id >= 0) {
                pickIds << id;
                choice.removeAt(i);
            } else {
                ++i;
            }
        }
        if (pickIds.isEmpty() && sacrificeChoice >= 0) {
            pickIds << sacrificeChoice;
        }
    }
    std::optional<int> triggerDamage; // worked out when the first option is described
    const auto optionOf = [&](const QString &mana, int amount) {
        if (!triggerDamage) {
            triggerDamage = ability.taps ? tapTriggerDamageOf(library, card, checkFace, loss) : 0;
        }
        return manaOptionOf(ability, abilityIndex, checkFace, mana, amount, *triggerDamage);
    };
    if (!ability.isSupported()) {
        return refused(QStringLiteral("not automated yet (%1)").arg(ability.unsupported.join(QStringLiteral(", "))),
                       true);
    }
    if (ability.exhaust && card->isExhausted(ability.source)) {
        // EXHAUST-MANA (CR 702.177): once per object; play by hand still works.
        if (const auto result =
                stop(refused(QStringLiteral("%1 already used that exhaust ability").arg(publicCardName(card)), false,
                             ManaRefusal::LimitReached))) {
            return *result;
        }
    }
    const int limitIndex = activationIndexOf(ability);
    if (ability.activationLimit > 0 && limitIndex >= 0 &&
        card->getActivationCount(limitIndex, game->getTurnEpoch()) >= ability.activationLimit) {
        // MANA-ACTIVATION-LIMIT: like any ability's `ActivationLimit$`; play by hand still works.
        if (const auto result = stop(refused(QStringLiteral("%1 can only activate this ability %2 time(s) each turn")
                                                 .arg(publicCardName(card))
                                                 .arg(ability.activationLimit),
                                             false, ManaRefusal::LimitReached))) {
            return *result;
        }
    }
    if (ability.sorcerySpeed) {
        // MANA-ACTIVATION-GATES: `SorcerySpeed$ True` is the casting timing (own main phase, empty stack). The
        // stack path can only advise, because its ability is already there; the mana path refuses instead.
        // Play by hand still works.
        if (game->turn().getActivePlayer() != player->getPlayerId() ||
            !TurnService::isMainPhase(game->turn().getActivePhase()) || !game->stack().getStackOrder().isEmpty()) {
            if (const auto result =
                    stop(refused(QStringLiteral("%1 can only tap for mana in your main phase with an empty stack")
                                     .arg(publicCardName(card)),
                                 false, ManaRefusal::WrongTime))) {
                return *result;
            }
        }
    }
    if (!ability.activationPhases.isEmpty() && !ability.activationPhases.contains(game->turn().getActivePhase())) {
        // MANA-ACTIVATION-GATES: `ActivationPhases$` names the phases the ability may be used in (Mana Cache's
        // `Upkeep->Main2`). Play by hand still works.
        if (const auto result =
                stop(refused(QStringLiteral("%1 can't tap for mana in this phase").arg(publicCardName(card)), false,
                             ManaRefusal::WrongTime))) {
            return *result;
        }
    }
    if (dry && !spendRestriction) {
        spendRestriction = manaSpendRestriction(game, library);
    }
    const QString changer = !dry                           ? manaChangingPermanent(game, library, card)
                            : !spendRestriction->isEmpty() ? *spendRestriction
                                                           : manaChangingStatic(game, library, card);
    if (!changer.isEmpty()) {
        return refused(QStringLiteral("%1 may change what this taps for; tap it by hand").arg(changer), true);
    }
    if (!dry && ability.taps && card->getTapped()) {
        return refused(QStringLiteral("it is already tapped"));
    }
    if (!dry && ability.untaps && !card->getTapped()) {
        // MANA-Q: `Q` (the untap symbol) can only be paid by untapping a tapped permanent (CR 107.6).
        return refused(QStringLiteral("it is already untapped"));
    }
    if (ability.taps) {
        // CAST-RESTRICT: a `{T}` ability is refused (before any prompt) while a HasTapCost restriction is active.
        bool timing = false;
        if (const QString forbidden = serverrules::activationRefusal(game, library, player->getPlayerId(), card,
                                                                     nullptr, true, nullptr, &timing);
            !forbidden.isEmpty()) {
            if (const auto result =
                    stop(refused(forbidden, false, timing ? ManaRefusal::WrongTime : ManaRefusal::Other))) {
                return *result;
            }
        }
    }
    if (!dry && (ability.taps || ability.untaps) && card->getSummoningSick()) {
        // CR 302.6: sickness does not stop another permanent from being tapped, only this creature's own {T}/{Q}.
        bool unknown = false;
        if (tapBlockedBySickness(game, library, card, &unknown)) {
            return refused(QStringLiteral("%1 has summoning sickness").arg(publicCardName(card)), unknown,
                           ManaRefusal::SummoningSick);
        }
    }
    const bool runsOut =
        ability.sacrificesWhenEmpty &&
        card->getCounters().value(card->counterIdForType(ability.counterCostType), 0) == ability.counterCostAmount;
    if (ability.sacrificesSelf && !serverrules::canSacrifice(card, true, player)) {
        if (const auto result =
                stop(refused(QStringLiteral("%1 can't be sacrificed to pay a cost").arg(publicCardName(card)), false,
                             ManaRefusal::CannotPay))) {
            return *result;
        }
    }
    if (ability.sacrificesSelf || runsOut) {
        // Sacrificing it is a move to the graveyard: refuse when a replacement the server can't apply, or one that
        // sends it elsewhere, is about (the player sacrifices it by hand and taps it for mana first).
        const QString selfDest = ability.selfDestination.isEmpty()                  ? QStringLiteral("Graveyard")
                                 : ability.selfDestination == QLatin1String("Hand") ? QStringLiteral("Hand")
                                                                                    : QStringLiteral("Exile");
        const effectsupport::CostMoveJudgement judged =
            effectsupport::costMoveRefusal(game, library, card, player, QStringLiteral("Battlefield"), selfDest);
        if (!judged.ownerProblem.isEmpty()) {
            return refused(judged.ownerProblem, true);
        }
        if (judged.culprit) {
            return refused(QStringLiteral("%1 changes where it goes when it leaves; pay that cost by hand")
                               .arg(judged.culprit->getName()),
                           true);
        }
    }
    if (!ability.activationZone.isEmpty()) {
        // The cost exiles the card from the hand or graveyard: refuse when a replacement is about.
        const effectsupport::CostMoveJudgement judged = effectsupport::costMoveRefusal(
            game, library, card, player, ability.activationZone, QStringLiteral("Exile"));
        if (!judged.ownerProblem.isEmpty()) {
            return refused(judged.ownerProblem, true);
        }
        if (judged.culprit) {
            return refused(QStringLiteral("%1 changes where it goes when it leaves; pay that cost by hand")
                               .arg(judged.culprit->getName()),
                           true);
        }
    }
    // MANA-SAC: a `Sac<1/Valid>` cost sacrifices a permanent the player picks. Checked before any colour is asked:
    // with nothing to sacrifice, or a pick that can't go, the tap is refused; without a pick, the candidates are
    // sent once everything else is settled (below).
    QList<Server_Card *> sacCandidates;
    Server_Card *victim = nullptr;
    QList<Server_Card *> victims; ///< MANA-X-SAC: every permanent a `Sac<X/Valid>` cost sacrifices
    if (ability.sacAmountIsX && !ability.sacValid.isEmpty()) {
        sacCandidates = sacrificeCandidates(ability, card);
        QSet<int> seen;
        for (const int id : std::as_const(pickIds)) {
            Server_Card *chosen = nullptr;
            for (Server_Card *candidate : std::as_const(sacCandidates)) {
                if (candidate->getId() == id) {
                    chosen = candidate;
                }
            }
            if (!chosen || seen.contains(id)) {
                return refused(QStringLiteral("that permanent can't be sacrificed for this cost"));
            }
            seen.insert(id);
            victims.append(chosen);
        }
        if (sacCandidates.isEmpty()) {
            if (const auto result =
                    stop(refused(QStringLiteral("you control nothing it can sacrifice (%1)")
                                     .arg(ability.sacDescription.isEmpty() ? ability.sacValid : ability.sacDescription),
                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        Server_Player *firstOwner = nullptr;
        for (Server_Card *chosen : std::as_const(victims)) {
            Server_Player *owner = nullptr;
            const QString ownerProblem = effectsupport::findOwner(game, chosen, player, owner);
            if (!ownerProblem.isEmpty()) {
                return refused(ownerProblem, true);
            }
            if (firstOwner && owner != firstOwner) {
                return refused(QStringLiteral("sacrifice permanents with one owner at a time; do it by hand"), true);
            }
            firstOwner = owner;
            const effectsupport::CostMoveJudgement judged = effectsupport::costMoveRefusal(
                game, library, chosen, player, QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
            if (judged.culprit) {
                return refused(QStringLiteral("%1 changes where it goes when sacrificed; sacrifice it by hand")
                                   .arg(judged.culprit->getName()),
                               true);
            }
        }
        if (!victims.isEmpty()) {
            victim = victims.first();
        }
    } else if (!ability.sacValid.isEmpty()) {
        sacCandidates = sacrificeCandidates(ability, card);
        if (sacCandidates.isEmpty()) {
            if (const auto result =
                    stop(refused(QStringLiteral("you control nothing it can sacrifice (%1)")
                                     .arg(ability.sacDescription.isEmpty() ? ability.sacValid : ability.sacDescription),
                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        for (Server_Card *candidate : sacCandidates) {
            if (candidate->getId() == sacrificeChoice) {
                victim = candidate;
            }
        }
        if (sacrificeChoice >= 0 && !victim) {
            return refused(QStringLiteral("that permanent can't be sacrificed for this cost"));
        }
        if (victim) {
            const effectsupport::CostMoveJudgement judged = effectsupport::costMoveRefusal(
                game, library, victim, player, QStringLiteral("Battlefield"),
                ability.sacToExile ? QStringLiteral("Exile") : QStringLiteral("Graveyard"));
            if (!judged.ownerProblem.isEmpty()) {
                return refused(judged.ownerProblem, true);
            }
            if (judged.culprit) {
                return refused(QStringLiteral("%1 changes where it goes when it leaves; pay that cost by hand")
                                   .arg(judged.culprit->getName()),
                               true);
            }
        }
    }
    // MANA-TAPX: a `tapXType<N/Valid>` cost taps N permanents the player picks, asked for the same way. The picks are
    // judged here on every command, so one that was tapped, left or changed controller since the question is refused.
    QList<Server_Card *> tapPicks;
    QList<Server_Card *> tapChosen;
    if (!ability.tapValid.isEmpty()) {
        tapPicks = tapCandidates(ability, card);
        // MANA-X-TAP: with `X` the picks themselves are X, so any number from one up is asked for and paid.
        const int need = qMax(1, ability.tapAmountIsX ? static_cast<int>(pickIds.size()) : ability.tapAmount);
        if (tapPicks.size() < need) {
            if (const auto result = stop(refused(QStringLiteral("you control %1 it can tap, not %2 (%3)")
                                                     .arg(tapPicks.size())
                                                     .arg(need)
                                                     .arg(pickCostText(ability)),
                                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        QSet<int> seen;
        for (const int id : std::as_const(pickIds)) {
            Server_Card *chosen = nullptr;
            for (Server_Card *candidate : std::as_const(tapPicks)) {
                if (candidate->getId() == id) {
                    chosen = candidate;
                }
            }
            if (!chosen || seen.contains(id)) {
                return refused(QStringLiteral("that permanent can't be tapped for this cost"));
            }
            seen.insert(id);
            tapChosen.append(chosen);
        }
        if (pickIds.size() > need) {
            return refused(QStringLiteral("tap %1 permanent(s) for this cost, not %2").arg(need).arg(pickIds.size()));
        }
    }
    // MANA-COST-PICK: `Discard<N/Valid>`, `ExileFromGrave<N/Valid>`, `ExileFromHand<N/Valid>`: N matching cards
    // from the hand (or graveyard) the player picks, sent like the tap picks above. `CollectEvidence<N>` is the same
    // graveyard pick, except that the picks' mana values must total N (any number of cards).
    QList<Server_Card *> cardPickCandidates;
    QList<Server_Card *> cardPickChosen;
    QSet<int> discardToExile;    ///< the discarded cards a replacement sends to exile instead
    int cardPickChosenValue = 0; ///< CollectEvidence: the summed mana value of the picks
    if (!ability.cardPick.kind.isEmpty()) {
        const bool fromGrave = ability.cardPick.kind == QLatin1String("ExileFromGrave");
        const bool byManaValue = ability.cardPick.totalManaValue;
        // `Discard<0/Hand>` discards the whole hand: every card in it, with nothing to pick.
        const bool wholeHand = ability.cardPick.wholeHand;
        const char *fromName = fromGrave ? ZoneNames::GRAVE : ZoneNames::HAND;
        const bool unseen = hiddenFromDryRun(fromName);
        Server_CardZone *fromZone = player->getZones().value(fromName, nullptr);
        int available = 0;
        bool availableKnown = !unseen;
        if (fromZone && unseen) {
            cardPickCandidates = fromZone->getCards(); // any of them may match: only their number is said
        } else if (fromZone) {
            for (Server_Card *candidate : fromZone->getCards()) {
                const rules::CardFacts facts = serverrules::factsOf(library, candidate, true);
                if (wholeHand || ability.cardPick.selector.matches(facts) == rules::Match::Yes) {
                    cardPickCandidates.append(candidate);
                    if (byManaValue) {
                        if (facts.cmcKnown) {
                            available += facts.cmc;
                        } else {
                            availableKnown = false;
                        }
                    }
                }
            }
        }
        const int need = wholeHand ? 0 : qMax(1, ability.cardPick.amount);
        if (byManaValue ? (availableKnown && available < need) : cardPickCandidates.size() < need) {
            if (const auto result =
                    stop(refused(QStringLiteral("you have %1 it can use, not %2 (%3)")
                                     .arg(byManaValue ? QStringLiteral("mana value %1").arg(available)
                                                      : QString::number(cardPickCandidates.size()))
                                     .arg(need)
                                     .arg(ability.cardPick.description.isEmpty() ? ability.cardPick.valid
                                                                                 : ability.cardPick.description),
                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        if (wholeHand) {
            cardPickChosen = unseen ? QList<Server_Card *>() : cardPickCandidates;
        } else {
            QSet<int> seen;
            for (const int id : std::as_const(pickIds)) {
                Server_Card *chosen = nullptr;
                for (Server_Card *candidate : std::as_const(cardPickCandidates)) {
                    if (candidate->getId() == id) {
                        chosen = candidate;
                    }
                }
                if (!chosen || seen.contains(id)) {
                    return refused(QStringLiteral("that card can't pay this cost"));
                }
                seen.insert(id);
                cardPickChosen.append(chosen);
                if (byManaValue) {
                    const rules::CardFacts facts = serverrules::factsOf(library, chosen, true);
                    if (facts.cmcKnown) {
                        cardPickChosenValue += facts.cmc;
                    }
                }
            }
            if (!byManaValue && pickIds.size() > need) {
                return refused(QStringLiteral("pick %1 card(s) for this cost, not %2").arg(need).arg(pickIds.size()));
            }
            if (byManaValue && !cardPickChosen.isEmpty() && cardPickChosenValue < need) {
                return refused(
                    QStringLiteral("those cards' mana values total %1, not %2").arg(cardPickChosenValue).arg(need));
            }
        }
        // The move each pick makes is judged now: a replacement the server can't apply refuses the tap.
        for (Server_Card *chosen : std::as_const(cardPickChosen)) {
            const QString to = ability.cardPick.kind == QLatin1String("Discard") ? QStringLiteral("Graveyard")
                                                                                 : QStringLiteral("Exile");
            // The move is judged as the payer's own (owner = payer), as before; the lookup only vets the card.
            Server_Player *pickOwner = nullptr;
            if (!effectsupport::findOwner(game, chosen, player, pickOwner).isEmpty()) {
                return refused(QStringLiteral("%1 can't be moved for this cost").arg(chosen->getName()), true);
            }
            const effectsupport::CostMoveJudgement judged = effectsupport::costMoveRefusal(
                game, library, chosen, player,
                ability.cardPick.kind == QLatin1String("ExileFromGrave") ? QStringLiteral("Graveyard")
                                                                         : QStringLiteral("Hand"),
                to, true, false);
            if (judged.culprit) {
                return refused(
                    QStringLiteral("%1 changes where it goes; pay that cost by hand").arg(judged.culprit->getName()),
                    true);
            }
            if (judged.verdict.redirector) {
                discardToExile.insert(chosen->getId()); // "exile it instead" still pays the discard
            }
        }
    }
    rules::PaymentPlan manaPlan;
    rules::ManaConversion conversion;
    if (ability.hasManaCost) {
        rules::SpendPurpose purpose;
        purpose.kind = rules::SpendPurpose::Ability;
        purpose.facts = serverrules::factsOf(library, card, true);
        purpose.onBattlefield = true;
        conversion = boardSpendConversion(game, library, player, purpose, card);
        if (ability.source.startsWith(QLatin1String("G:"))) {
            conversion.merge(grantedAbilityConversion(game, library, card, ability.source, nullptr, QString()));
        }
        manaPlan = rules::planPayment(ability.manaCost, CostPayer::poolOf(player), 0, {}, conversion);
        switch (manaPlan.status) {
            case rules::PaymentPlan::Forced:
            case rules::PaymentPlan::NeedsChoice: // settled below, once the mana it adds is known
                break;
            case rules::PaymentPlan::Insufficient:
                if (dry) {
                    break; // the pool is paid into on the way to the tap; `mana_cost` says what it needs
                }
                return refused(QStringLiteral("your pool is %1 mana short of its cost").arg(manaPlan.shortfall), false,
                               ManaRefusal::CannotPay);
            case rules::PaymentPlan::Unsupported:
                return refused(
                    QStringLiteral("not automated yet (%1)").arg(manaPlan.reasons.join(QStringLiteral(", "))), true);
        }
        if (ability.lifeCost + manaPlan.payment.life > 0 &&
            serverrules::payableLife(player, rules::LifePayment::ManaAbility) <
                ability.lifeCost + manaPlan.payment.life) {
            if (const auto result =
                    stop(refused(QStringLiteral("you do not have the life it costs"), false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
    }
    if (ability.lifeCost > 0 && serverrules::payableLife(player, rules::LifePayment::ManaAbility) < ability.lifeCost) {
        if (const auto result = stop(refused(QStringLiteral("you have %1 life and it costs %2 to tap")
                                                 .arg(player->getLifeTotal())
                                                 .arg(ability.lifeCost),
                                             false, ManaRefusal::CannotPay))) {
            return *result;
        }
    }
    // `AddCounter<N/LOYALTY>`, `Mill<N>`, `PayEnergy<N>` (read back from the printed cost; granted lines never have
    // them).
    const NonManaCost extra = nonManaCostOf(checkFace, ability);
    if (extra.energy > 0) {
        const int energyId = energyCounterId(player);
        const Server_Counter *energy = energyId >= 0 ? player->getCounters().value(energyId, nullptr) : nullptr;
        if (!energy || energy->getCount() < extra.energy) {
            if (const auto result = stop(refused(QStringLiteral("you have %1 energy and it costs %2")
                                                     .arg(energy ? energy->getCount() : 0)
                                                     .arg(extra.energy),
                                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
    }
    if (extra.loyaltyCost) {
        // PW-LOYALTY: the same once-a-turn limit a loyalty ability paid through PayCost has. A `+0`/`-0` changes
        // nothing but is still a loyalty ability.
        if (card->getLoyaltyActCount(game->getTurnEpoch()) >=
            serverrules::loyaltyActivationLimit(game, library, card)) {
            if (const auto result = stop(
                    refused(QStringLiteral("%1 already used a loyalty ability this turn").arg(publicCardName(card)),
                            false, ManaRefusal::LimitReached))) {
                return *result;
            }
        }
        const int have = card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
        if (extra.loyalty != 0 && have + extra.loyalty <= 0) {
            // a minus ability that would empty the planeswalker is the state-based death the mana path does not run
            if (const auto result = stop(refused(QStringLiteral("%1 has %2 loyalty and it costs %3")
                                                     .arg(publicCardName(card))
                                                     .arg(have)
                                                     .arg(-extra.loyalty),
                                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
    }
    if (extra.mill > 0) {
        // The milled cards are undone with the resolver's own Mill step, held in the rider slot, so no rider with it.
        if (!ability.riderSvar.isEmpty()) {
            return refused(QStringLiteral("it mills and runs an extra effect; tap it by hand"), true);
        }
        const int deckSize = serverrules::millableCards(player);
        if (deckSize < extra.mill) {
            if (const auto result = stop(
                    refused(QStringLiteral("your library has %1 cards and it mills %2").arg(deckSize).arg(extra.mill),
                            false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        if (const Server_Card *changer = hiddenFromDryRun(ZoneNames::DECK)
                                             ? nullptr
                                             : serverrules::millCostChanger(game, library, player, extra.mill)) {
            return refused(QStringLiteral("%1 changes where cards go; mill them by hand").arg(changer->getName()),
                           true);
        }
    }
    if (ability.selfDamage > 0) {
        if (!player->hasLifeCounter()) {
            if (const auto result = stop(refused(QStringLiteral("this player has no life counter")))) {
                return *result;
            }
        }
        // CR 605.3: the damage is dealt as the ability resolves, so one the planner would need a prompt for is left
        // to the player (DamagePlanner's immediateDamageRefusal).
        damageplanner::DamageEventHit riderHit;
        riderHit.source = card;
        riderHit.sourceController = player;
        riderHit.sourceControllerId = player->getPlayerId();
        riderHit.victim = player;
        riderHit.amount = ability.selfDamage;
        if (const QString why = damageplanner::immediateDamageRefusal(game, library, riderHit); !why.isEmpty()) {
            return refused(why, true);
        }
    }
    const rules::Match cond = conditionHolds(ability, checkFace, card, player, game, library);
    if (cond == rules::Match::No) {
        if (const auto result = stop(refused(QStringLiteral("this mana ability's condition is not met"), false,
                                             ManaRefusal::ConditionFalse))) {
            return *result;
        }
    }
    if (cond == rules::Match::Unknown) {
        return refused(QStringLiteral("can't tell whether this mana ability's condition is met; tap it by hand"), true);
    }
    QString options;
    if (ability.reflected) {
        bool known = true;
        QList<Server_Card *> reflectPool;
        if (ability.reflectSacrificed) {
            // MANA-REFLECT-PICK: the sacrificed card once picked, else every candidate's colours.
            reflectPool = victim ? QList<Server_Card *>{victim} : sacCandidates;
        } else if (ability.reflectUntapped) {
            reflectPool = tapChosen.isEmpty() ? tapPicks : tapChosen;
        }
        options = reflectedOptions(ability, card, player, game, library, known, reflectPool);
        if (!known) {
            return refused(QStringLiteral("what the other permanents could produce is not known; tap it by hand"),
                           true);
        }
        if (options.isEmpty()) {
            if (const auto result =
                    stop(refused(QStringLiteral("no permanent could produce mana of the kind it needs")))) {
                return *result;
            }
        }
    } else {
        options = optionsOf(ability, card, player, library);
    }
    QString eachColor;
    if (ability.eachColor) {
        bool known = true;
        eachColor = eachColorLetters(ability, player, game, library, known);
        if (!known) {
            return refused(QStringLiteral("the colours among those permanents are not known; tap it by hand"), true);
        }
    }
    if (ability.commanderIdentity && options.isEmpty()) {
        return refused(QStringLiteral("no commander colour identity to produce mana of"), true);
    }
    if (ability.notedType && options.isEmpty()) {
        if (const auto result =
                stop(refused(QStringLiteral("no mana type has been noted for this permanent; nothing to add")))) {
            return *result;
        }
    }
    if (ability.chosenColor && options.isEmpty()) {
        return refused(QStringLiteral("no colour has been chosen for this permanent; tap it by hand"), true);
    }
    std::optional<int> counted =
        amountOf(ability, card, player, game, library, qMax(1, static_cast<int>(pickIds.size())), victim);
    if (!counted && ability.sacToExile && !victim) {
        counted = 1; // the amount reads the exiled pick, which is asked for once the rest is settled (below)
    }
    if (!counted) {
        return refused(QStringLiteral("how much mana it adds can't be counted; tap it by hand"), true);
    }
    const int amount = *counted;
    // What this ability adds before TapsForMana bonuses: `Produced$ Chosen` triggers are matched against it. A colour
    // a choose ability has not been told yet is not exact (the bonus then waits for that pick).
    QString baseProduced =
        ability.counted && !ability.fixed.isEmpty() ? QString(qMax(0, amount), ability.fixed.at(0)) : ability.fixed;
    bool baseExact = true;
    if (ability.eachColor) {
        baseProduced = eachColor;
    } else if (ability.choose || !ability.xCounter.isEmpty()) {
        QStringList picks;
        for (const QString &entry : choice) {
            if (entry.size() == 1 && options.contains(entry)) {
                picks << entry;
            }
        }
        if (!picks.isEmpty()) {
            baseProduced = picks.join(QString());
        } else if (options.size() == 1 && ability.xCounter.isEmpty()) {
            baseProduced = QString(qMax(0, amount), options.at(0));
        } else {
            baseExact = false;
        }
    }
    if (dry && !tapModifiers) {
        tapModifiers = anyTapModifier(game, library);
    }
    if (!dry || *tapModifiers) {
        // Refuse before asking the ability's own colour question when a tap bonus can't be read (the question would
        // send the player back to tap by hand after picking a colour).
        QString unreadable;
        QList<std::tuple<int, int, QString>> bonusRiders;
        bonusesOf(game, player, card, library, baseProduced, baseExact, unreadable, bonusRiders, ability.taps);
        if (!unreadable.isEmpty()) {
            return refused(QStringLiteral("%1 may add mana when this taps; tap it by hand").arg(unreadable), true);
        }
    }
    QString produced =
        ability.counted && !ability.fixed.isEmpty() ? QString(qMax(0, amount), ability.fixed.at(0)) : ability.fixed;
    if (ability.eachColor) {
        produced = eachColor;
    }
    int xRemoved = 0;
    int xHeld = 0;
    if (!ability.counterCostType.isEmpty()) {
        // `SubCounter<N/TYPE>`: the permanent needs N counters of the type and loses them
        // (`AddCounter<N/TYPE>`: it gains N, so there is nothing to require).
        xHeld = card->getCounters().value(card->counterIdForType(ability.counterCostType), 0);
        if (ability.counterCostAmount > 0 && xHeld < ability.counterCostAmount) {
            if (const auto result = stop(refused(QStringLiteral("%1 needs %2 %3 counters to remove")
                                                     .arg(publicCardName(card))
                                                     .arg(ability.counterCostAmount)
                                                     .arg(ability.counterCostType.toLower()),
                                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
        xRemoved = ability.counterCostAmount;
    }
    if (!ability.xCounter.isEmpty()) {
        // STORAGE-MANA: X is read from `choice` (ManaAbility::xCounter says how); nothing given asks.
        xHeld = card->getCounters().value(card->counterIdForType(ability.xCounter), 0);
        if (!ability.xAddsBase && xHeld < 1) {
            if (const auto result = stop(refused(QStringLiteral("%1 has no %2 counters to remove")
                                                     .arg(publicCardName(card), ability.xCounter.toLower()),
                                                 false, ManaRefusal::CannotPay))) {
                return *result;
            }
        }
    }
    if (dry) {
        // Nothing is asked and nothing changes. An amount that X, a pick or the pool decides is said as 0.
        const bool open = !ability.xCounter.isEmpty() || ability.doublePool || ability.tapAmountIsX ||
                          ability.sacAmountIsX || ability.sacToExile;
        const bool choose = ability.choose || !ability.xCounter.isEmpty();
        const QString letters = ability.eachColor ? eachColor : ability.reflected || choose ? options : ability.fixed;
        const int count = open ? 0 : qMax(0, amount);
        dry->picks = count;
        if (ability.eachColor) {
            shapeDryRun(*dry, letters, false, 0);
        } else if (count == 0 && !choose) {
            shapeDryRun(*dry, letters.left(1), false, 0);
            dry->amount = 0;
        } else {
            const bool repeated = !choose && ability.counted && !letters.isEmpty();
            shapeDryRun(*dry, repeated ? QString(count, letters.at(0)) : letters, choose, count);
        }
        if (open) {
            dry->amount = 0;
        } else if (*tapModifiers && (ability.choose ? count > 0 : !produced.isEmpty())) {
            QStringList runs;
            if (ability.choose) {
                for (const QChar c : std::as_const(options)) {
                    runs << QString(count, c);
                }
            } else {
                runs << produced;
            }
            if (const auto refusal =
                    dryResolve(game, library, player, card, ability.taps, runs, ability.choose, *dry)) {
                if (const auto result = stop(refused(refusal->reason, refusal->unsupported))) {
                    return *result;
                }
            }
        }
        ManaTapResult result;
        result.status = dry->blocker == ManaRefusal::None ? ManaTapResult::Done : ManaTapResult::Refused;
        result.refusalKind = dry->blocker;
        return result;
    }
    if (!ability.xCounter.isEmpty()) {
        const QString letters = ability.choose ? options : ability.fixed;
        QStringList picks = choice;
        bool named = false;
        const int number = picks.isEmpty() ? 0 : picks.first().toInt(&named);
        if (named) {
            picks.removeFirst();
        }
        const int minX = ability.xAddsBase ? 0 : 1;
        const bool ask =
            picks.isEmpty() && (letters.size() > 1 || (!named && (ability.xAddsBase ? xHeld >= 1 : xHeld > 1)));
        xRemoved = named ? number : (picks.size() > 1 ? static_cast<int>(picks.size()) : xHeld);
        if (xRemoved < minX || xRemoved > xHeld) {
            return refused(QStringLiteral("remove from %1 to %2 counters, not %3").arg(minX).arg(xHeld).arg(xRemoved));
        }
        const int totalAdded = ability.xAddsBase ? (amount + xRemoved) : xRemoved;
        if (ask) {
            ManaTapResult r;
            r.status = ManaTapResult::NeedsChoice;
            for (const QChar c : letters) {
                r.options << QString(c);
                r.detailedOptions.append(optionOf(QString(c), totalAdded));
            }
            r.amount = totalAdded;
            r.abilityIndex = abilityIndex;
            r.abilityKey = isGranted(ability) ? ability.source : QString();
            r.restricted = ability.restricted;
            r.restriction = ability.restriction;
            return r;
        }
        if (picks.isEmpty()) {
            picks = QStringList(totalAdded, letters);
        } else if (picks.size() == 1) {
            picks = QStringList(totalAdded, picks.first());
        } else if (picks.size() != (ability.xAddsBase ? totalAdded : xRemoved) &&
                   !(ability.xAddsBase && picks.size() == xRemoved)) {
            return refused(QStringLiteral("choose %1 mana, got %2").arg(totalAdded).arg(picks.size()));
        }
        for (const QString &pick : picks) {
            if (pick.size() != 1 || !letters.contains(pick)) {
                return refused(QStringLiteral("%1 is not one of %2").arg(pick, letters));
            }
        }
        produced = ability.xAddsBase ? QString(totalAdded, letters.at(0)) : picks.join(QString());
    } else if (ability.choose && amount > 0) {
        QStringList picks;
        if (options.size() == 1) {
            picks = QStringList(amount, options);
        } else if (choice.isEmpty()) {
            ManaTapResult r;
            r.status = ManaTapResult::NeedsChoice;
            for (const QChar c : options) {
                r.options << QString(c);
                r.detailedOptions.append(optionOf(QString(c), amount));
            }
            r.amount = amount;
            r.abilityIndex = abilityIndex;
            r.abilityKey = isGranted(ability) ? ability.source : QString();
            r.restricted = ability.restricted;
            r.restriction = ability.restriction;
            return r;
        } else if (choice.size() == amount) {
            picks = choice;
            if (ability.singleColor && picks.count(picks.first()) != picks.size()) {
                return refused(QStringLiteral("choose one colour for all %1 mana").arg(amount));
            }
        } else if (choice.size() == 1 && !ability.anyDifferent) {
            picks = QStringList(amount, choice.first());
        } else {
            return refused(ability.anyDifferent
                               ? QStringLiteral("choose %1 different colors, got %2").arg(amount).arg(choice.size())
                               : QStringLiteral("choose %1 mana, got %2").arg(amount).arg(choice.size()));
        }
        for (const QString &pick : picks) {
            if (pick.size() != 1 || !options.contains(pick)) {
                return refused(QStringLiteral("%1 is not one of %2").arg(pick, options));
            }
        }
        if (ability.anyDifferent) {
            QSet<QString> seen;
            for (const QString &pick : picks) {
                if (seen.contains(pick)) {
                    return refused(QStringLiteral("choose %1 different colors").arg(amount));
                }
                seen.insert(pick);
            }
        }
        produced = picks.join(QString());
    }
    if (manaPlan.status == rules::PaymentPlan::NeedsChoice) {
        // FILTER-MANA: the pool can pay more than one way (both halves of a hybrid cost are floating). Spend only mana
        // the ability gives straight back, so no type the player had goes down; if that is still not one way, they pay.
        const rules::ManaPool pool = CostPayer::poolOf(player);
        rules::ManaPool replaced;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            replaced.at(i) = qBound(0, pool.at(i), static_cast<int>(produced.count(rules::ManaPool::letter(i))));
        }
        const rules::PaymentPlan filtered = rules::planPayment(ability.manaCost, replaced, 0, {}, conversion);
        if (filtered.status == rules::PaymentPlan::Forced) {
            manaPlan = filtered;
        } else if (spendChoice) {
            // cockatrice-commander#1164: the player said which mana pays (a Signet's {1} from {U} or {B}).
            rules::PaymentChoice chosen;
            chosen.spend = *spendChoice;
            chosen.life = manaPlan.payment.life;
            const QString problem = rules::checkPayment(manaPlan.effectiveCost, pool, chosen, conversion);
            if (!problem.isEmpty()) {
                return refused(QStringLiteral("that mana doesn't pay its cost: %1").arg(problem));
            }
            manaPlan.status = rules::PaymentPlan::Forced;
            manaPlan.payment = chosen;
        } else {
            // cockatrice-commander#1164: ask which mana pays, listing each different spend the pool allows.
            const QList<rules::ManaPool> spends =
                payableSpends(manaPlan.effectiveCost, pool, manaPlan.payment.life, conversion);
            if (spends.size() < 2) {
                return refused(QStringLiteral("more than one way to pay its mana cost; pay it by hand"), true);
            }
            ManaTapResult r;
            r.status = ManaTapResult::NeedsChoice;
            r.spendOptions = spends;
            r.produced = produced;
            r.amount = amount;
            r.abilityIndex = abilityIndex;
            r.abilityKey = isGranted(ability) ? ability.source : QString();
            r.restricted = ability.restricted;
            r.restriction = ability.restriction;
            return r;
        }
    }
    if (ability.doublePool) {
        const rules::ManaPool total = CostPayer::countersOf(player);
        QString doubled;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const int remaining = qMax(0, total.at(i) - manaPlan.payment.spend.at(i));
            doubled.append(QString(remaining, rules::ManaPool::letter(i)));
        }
        produced = doubled;
    }
    if (bonusPicks.isEmpty() && !ability.choose && ability.xCounter.isEmpty()) {
        bonusPicks = choice; // the ability picks nothing itself, so a plain answer is the colour or bonus pick
    }
    const bool plainPick = !ability.choose && ability.xCounter.isEmpty();
    const bool prefixBonus = !plainPick;
    // The mana really made: `amount` stays 1 for one mana per counter removed (STORAGE-MANA) and for one of each
    // colour.
    const std::optional<int> replaceAmount =
        ability.doublePool ? std::nullopt : std::optional<int>(static_cast<int>(produced.size()));
    QList<std::tuple<int, int, QString>> bonusRiders;
    const TapManaOutcome resolved = resolveTapMana(game, library, player, card, ability.taps, plainPick, baseProduced,
                                                   baseExact, produced, replaceAmount, bonusPicks, bonusRiders);
    if (resolved.status == TapManaOutcome::NeedsReplacementColor) {
        ManaTapResult r;
        r.status = ManaTapResult::NeedsChoice;
        for (const QChar c : rules::wubrgLetters()) {
            const QString optStr = plainPick ? QString(c) : QStringLiteral("bonus:") + c;
            r.options << optStr;
            r.detailedOptions.append(optionOf(optStr, 1));
        }
        r.amount = 1; // one colour is asked, and it is the one consumed
        r.abilityIndex = abilityIndex;
        r.abilityKey = isGranted(ability) ? ability.source : QString();
        r.restricted = ability.restricted;
        r.restriction = ability.restriction;
        return r;
    }
    if (resolved.status == TapManaOutcome::NeedsBonusPick) {
        // BONUS-PICK: ask which type; the answer comes back as `bonus:X` beside the ability's own picks.
        ManaTapResult r;
        r.status = ManaTapResult::NeedsChoice;
        for (const QChar c : resolved.pickChoices) {
            const QString optStr = prefixBonus ? (QStringLiteral("bonus:") + c) : QString(c);
            r.options << optStr;
            r.detailedOptions.append(optionOf(optStr, 1));
        }
        r.amount = resolved.pickAmount;
        r.abilityIndex = abilityIndex;
        r.abilityKey = isGranted(ability) ? ability.source : QString();
        r.restricted = ability.restricted;
        r.restriction = ability.restriction;
        return r;
    }
    if (resolved.status == TapManaOutcome::Refused) {
        return refused(resolved.reason, resolved.unsupported);
    }
    produced = resolved.produced;

    // MANA-SAC, MANA-TAPX, MANA-COST-PICK: no pick yet: send the candidates (and the option, so a multi-ability
    // prompt can offer it).
    if ((!ability.sacValid.isEmpty() && !victim) ||
        (!ability.tapValid.isEmpty() &&
         tapChosen.size() < qMax(1, ability.tapAmountIsX ? static_cast<int>(pickIds.size()) : ability.tapAmount)) ||
        (!ability.cardPick.kind.isEmpty() && !ability.cardPick.wholeHand &&
         (ability.cardPick.totalManaValue ? cardPickChosenValue < ability.cardPick.amount
                                          : cardPickChosen.size() < qMax(1, ability.cardPick.amount)))) {
        ManaTapResult r;
        r.status = ManaTapResult::NeedsChoice;
        r.amount = produced.size();
        r.abilityIndex = abilityIndex;
        r.abilityKey = isGranted(ability) ? ability.source : QString();
        r.restricted = ability.restricted;
        r.restriction = ability.restriction;
        for (Server_Card *candidate : !ability.tapValid.isEmpty()        ? tapPicks
                                      : !ability.cardPick.kind.isEmpty() ? cardPickCandidates
                                                                         : sacCandidates) {
            r.sacrificeCandidates.append(candidate->getId());
        }
        const bool uniform = !produced.isEmpty() && produced == QString(produced.size(), produced.at(0));
        const ManaChoiceOption opt =
            optionOf(uniform ? produced.left(1) : produced, uniform ? static_cast<int>(produced.size()) : 1);
        r.options << opt.mana;
        r.detailedOptions.append(opt);
        return r;
    }
    const int sacrificedId = victim ? victim->getId() : -1;

    ManaRecord record;
    {
        ManaRecord::Payer own;
        own.playerId = player->getPlayerId();
        record.payers.append(own);
    }
    record.cardId = card->getId();
    record.cardName = card->getName();
    // a player who can't lose life pays none (refused above) and takes the damage without losing any
    record.lifePaid = serverrules::canLoseLife(player) ? ability.lifeCost + manaPlan.payment.life : 0;
    // #1985: the painland rider is damage, applied by apply() on its own, not folded into the life paid.
    record.selfDamage = ability.selfDamage;
    record.notTapped = !ability.taps;
    record.untappedSource = ability.untaps;
    record.sacrificed = ability.sacrificesSelf || runsOut || sacrificedId >= 0;
    if (ability.sacrificesSelf && !runsOut) {
        record.leftTo = ability.selfDestination;
    } else if (ability.sacToExile && sacrificedId >= 0) {
        record.leftTo = QStringLiteral("Exile");
    }
    // Sacrificing the source itself is the self-sacrifice path (nothing is left to untap on undo).
    // (also when it is a later pick of several: the source is then among the sacrificed, whichever came first)
    const bool sourceAmongVictims =
        std::any_of(victims.cbegin(), victims.cend(), [card](const Server_Card *v) { return v == card; });
    record.sacrificedCardId = sacrificedId == card->getId() || sourceAmongVictims ? -1 : sacrificedId;
    for (Server_Card *extraVictim : std::as_const(victims)) {
        record.sacrificedCardIds.append(extraVictim->getId());
    }
    record.xPaid = ability.sacAmountIsX          ? static_cast<int>(victims.size())
                   : ability.tapAmountIsX        ? static_cast<int>(tapChosen.size())
                   : !ability.xCounter.isEmpty() ? xRemoved
                                                 : -1;
    for (Server_Card *tapPick : std::as_const(tapChosen)) {
        if (ability.tapUntaps) {
            // MANA-UNTAP-PICK: it was untapped, on its controller's battlefield; undo taps it again.
            ManaRecord::UntappedPick pick;
            pick.playerId = tapPick->getZone() && tapPick->getZone()->getPlayer()
                                ? tapPick->getZone()->getPlayer()->getPlayerId()
                                : player->getPlayerId();
            pick.cardId = tapPick->getId();
            pick.name = serverrules::publicIdentityOf(tapPick).name;
            record.untappedPicks.append(pick);
            continue;
        }
        record.tappedIds.append(tapPick->getId());
        record.tappedNames.append(tapPick->getName());
    }
    if (!ability.activationZone.isEmpty()) {
        // The source itself is exiled: recorded like a picked card, so apply() moves it and undo puts it back.
        ManaRecord::AltExiled self;
        self.cardId = card->getId();
        self.slot = int(card->getZone()->getCards().indexOf(card));
        self.name = serverrules::publicIdentityOf(card).name;
        self.fromGrave = ability.activationZone == QLatin1String("Graveyard");
        record.altExiled.append(self);
    }
    for (Server_Card *picked : std::as_const(cardPickChosen)) {
        // MANA-COST-PICK: the cards move in apply(); the record says where each came from so undo puts it back.
        const bool discard = ability.cardPick.kind == QLatin1String("Discard");
        const bool fromGrave = ability.cardPick.kind == QLatin1String("ExileFromGrave");
        record.collectEvidence = ability.cardPick.totalManaValue;
        Server_CardZone *fromZone = player->getZones().value(fromGrave ? ZoneNames::GRAVE : ZoneNames::HAND, nullptr);
        ManaRecord::AltExiled moved;
        moved.cardId = picked->getId();
        moved.slot = fromZone ? int(fromZone->getCards().indexOf(picked)) : 0;
        moved.name = serverrules::publicIdentityOf(picked).name;
        moved.discarded = discard;
        moved.redirected = discardToExile.contains(picked->getId());
        moved.fromGrave = fromGrave;
        if (discard && !record.turnHistoryBefore) {
            // Undo takes the discard out of the turn's counts as well.
            record.turnHistoryBefore = game->getTurnHistory();
            record.turnHistoryEpoch = game->getTurnHistoryEpoch();
        }
        record.altExiled.append(moved);
    }
    if (extra.energy > 0) {
        record.payers.first().counterDeltas[energyCounterId(player)] -= extra.energy;
    }
    if (extra.loyaltyCost) {
        record.loyaltyRecorded = true;
        record.loyaltySourceId = card->getId();
        record.loyaltySourceName = card->getName();
        record.loyaltyDelta = extra.loyalty;
        record.loyaltyBefore = card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
        record.loyaltyPrevEpoch = card->getLoyaltyPaidEpoch();
    }
    {
        const auto factsFor = [&](const Server_Card *c) {
            rules::CardFacts facts = serverrules::factsOf(library, c, true, false);
            if (c->getFaceDown()) {
                facts.typesKnown = false;
                facts.types.clear();
                facts.powerKnown = false;
                facts.cmcKnown = false;
            }
            return facts;
        };
        if (record.sacrificed) {
            const auto addLeft = [&](const Server_Card *c) {
                if (record.leftTo == QLatin1String("Exile")) {
                    record.paidExiled.append(factsFor(c));
                } else if (record.leftTo == QLatin1String("Hand")) {
                    record.paidReturned.append(factsFor(c));
                } else {
                    record.paidSacrificed.append(factsFor(c));
                }
            };
            if (ability.sacrificesSelf || runsOut) {
                addLeft(card);
            }
            for (const Server_Card *victimCard : std::as_const(victims)) {
                addLeft(victimCard);
            }
        }
        if (!ability.tapUntaps) {
            for (const Server_Card *tapped : std::as_const(tapChosen)) {
                record.paidTapped.append(factsFor(tapped));
            }
        }
        for (const Server_Card *picked : std::as_const(cardPickChosen)) {
            if (ability.cardPick.kind == QLatin1String("Discard")) {
                record.paidDiscarded.append(factsFor(picked));
            } else {
                record.paidExiled.append(factsFor(picked));
            }
        }
        if (!ability.activationZone.isEmpty()) {
            record.paidExiled.append(factsFor(card));
        }
    }
    record.riderSvar = ability.riderSvar;
    for (const auto &[sourcePlayerId, sourceId, svar] : bonusRiders) {
        // T8-445: each TapsForMana bonus that fired carries its rider; run it with the mana (applyRecording).
        ManaRecord::BonusRider rider;
        rider.svar = svar;
        rider.sourcePlayerId = sourcePlayerId;
        rider.sourceId = sourceId;
        record.bonusRiders.append(rider);
    }
    record.riderFace = ability.riderFace;
    if (record.riderFace.isEmpty() && !record.riderSvar.isEmpty()) {
        if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
            record.riderFace = swapped->name;
        } else if (!card->getCopyOf().isEmpty() && card->getCopyMods().copyTokenScript.isEmpty()) {
            record.riderFace = card->getCopyOf();
        }
    }
    record.riderAsks = ability.riderAsks;
    record.xCounter = ability.counterCostType.isEmpty() ? ability.xCounter : ability.counterCostType;
    record.xRemoved = xRemoved;
    record.xBefore = xHeld;
    if (ability.exhaust) {
        record.exhaustKey = ability.source;
        record.exhaustZoneChanges = card->getZoneChanges();
    }
    if (ability.returnsAtUntap && !card->getReturnAtUntap()) {
        record.returnMarkSet = true;
        record.returnMarkZoneChanges = card->getZoneChanges();
    }
    if ((ability.exerts || ability.doesntUntap) && !card->getExerted()) {
        // Already exerted: the cost is paid and nothing more happens (CR 701.43a), so there is nothing to undo.
        record.exertSet = true;
        record.exertZoneChanges = card->getZoneChanges();
    }
    if ((ability.activationLimit > 0 || ability.riderCountsActivations) && limitIndex >= 0) {
        record.limitIndex = limitIndex;
        record.limitEpoch = game->getTurnEpoch();
        record.limitZoneChanges = card->getZoneChanges();
    }
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const int spent = manaPlan.payment.spend.at(i);
        if (spent > 0) {
            const int id = counterIdFor(player, rules::ManaPool::letter(i));
            if (id < 0) {
                return refused(QStringLiteral("this player has no %1 mana counter").arg(rules::ManaPool::letter(i)));
            }
            record.payers.first().counterDeltas[id] -= spent;
        }
    }
    for (const QChar letter : produced) {
        const int id = counterIdFor(player, letter);
        if (id < 0) {
            return refused(QStringLiteral("this player has no %1 mana counter").arg(letter));
        }
        record.payers.first().counterDeltas[id] += 1;
    }
    {
        // CS8: where this mana came from, copied now: the permanent may be sacrificed (a Treasure) or change later. A
        // bonus another permanent adds is of unknown origin; so is everything when the types can't be read.
        const rules::CardFacts own = serverrules::factsOf(library, card, true);
        const int ownCount = static_cast<int>(produced.size() - resolved.bonusSize);
        if (own.typesKnown && ownCount > 0) {
            int facts = 0;
            static const QStringList words = {"Treasure", "Artifact", "Creature", "Snow", "Cave", "Desert"};
            for (int f = 0; f < words.size(); ++f) {
                if (own.types.contains(words.at(f))) {
                    facts |= rules::ManaOrigin::bitOf(f);
                }
            }
            const QString ownLetters = produced.left(ownCount);
            for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
                rules::ProvenanceLot lot;
                lot.type = i;
                lot.count = static_cast<int>(ownLetters.count(rules::ManaPool::letter(i)));
                lot.facts = facts;
                lot.sourceId = card->getId();
                lot.sourceZoneChanges = card->getZoneChanges();
                // MANA-ADDKEYWORDS: the rider travels with this ability's own mana, not with a bonus another
                // permanent adds.
                lot.keywords = ability.addsKeywords;
                lot.keywordValid = ability.addsKeywordsValidText;
                lot.keywordPermanent = ability.addsKeywordsPermanent;
                // MANA-SPENT-TRIGGER: the "when this mana is spent" line travels with this ability's own mana.
                lot.spentSvar = ability.spentTriggerSvar;
                if (lot.count > 0) {
                    record.provAdded.append(lot);
                }
            }
        }
    }
    if (ability.restricted) {
        // F4-S3: the ability's own mana floats as a lot (a bonus another permanent adds is plain mana). The source's
        // choices are copied now: the permanent may leave or change before the mana is spent.
        const QString own = produced.left(static_cast<int>(produced.size() - resolved.bonusSize));
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            rules::ManaLot lot;
            lot.type = i;
            lot.count = static_cast<int>(own.count(rules::ManaPool::letter(i)));
            lot.restriction = ability.restriction;
            lot.sourceName = card->getName();
            lot.chosenType = card->getChosenType();
            lot.chosenColor = card->getChosenColor();
            record.lotsAdded.append(lot); // add() ignores an empty one: filtered below
        }
        record.lotsAdded.erase(std::remove_if(record.lotsAdded.begin(), record.lotsAdded.end(),
                                              [](const rules::ManaLot &lot) { return lot.count <= 0; }),
                               record.lotsAdded.end());
    }

    ManaTapResult r;
    r.status = ManaTapResult::Done;
    r.abilityIndex = abilityIndex;
    r.abilityKey = isGranted(ability) ? ability.source : QString();
    r.amount = produced.size();
    r.restricted = ability.restricted;
    r.restriction = ability.restriction;
    r.extraCost = ability.hasManaCost || ability.sacrificesSelf || ability.exerts || ability.doesntUntap ||
                  ability.returnsAtUntap || !ability.sacValid.isEmpty() || !ability.tapValid.isEmpty() ||
                  !ability.cardPick.kind.isEmpty() || ability.exhaust || ability.activationLimit > 0 ||
                  !ability.riderSvar.isEmpty() || !ability.xCounter.isEmpty() || !ability.counterCostType.isEmpty() ||
                  ability.doublePool || !record.bonusRiders.isEmpty() || extra.any();
    r.produced = produced;
    r.record = record;
    return r;
}

ManaTapResult ManaTapper::checkConvoke(Server_Card *card, QChar letter, const QString &preferred) const
{
    serverrules::BoardEvalScope evalScope(game, library);
    if (!serverrules::exists(card)) {
        return refused(QStringLiteral("%1 is phased out").arg(card->getName()));
    }
    if (card->getFaceDown()) {
        return refused(QStringLiteral("face-down creatures are tapped to convoke by hand"), true);
    }
    if (card->getTapped()) {
        return refused(QStringLiteral("%1 is tapped").arg(card->getName()));
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature"))) {
        return refused(QStringLiteral("%1 is not a creature the server can see").arg(card->getName()),
                       !facts.typesKnown);
    }
    if (!facts.colorsKnown) {
        return refused(QStringLiteral("the colours of %1 are not known: tap it by hand").arg(card->getName()), true);
    }
    // A creature pays {1} (any mana of its colour covers that) or one mana of its colour; a colourless one pays {1}
    // only.
    QString allowed;
    for (const QString &name : facts.colors) {
        allowed.append(rules::wubrgLetter(name));
    }
    if (allowed.isEmpty()) {
        allowed = QStringLiteral("C");
    }
    if (letter.isNull()) {
        // The server picks: a coloured pip the cost still needs if the creature can pay one, else its first colour.
        letter = allowed.at(0);
        for (const QChar wanted : preferred) {
            if (allowed.contains(wanted)) {
                letter = wanted;
                break;
            }
        }
    }
    if (!allowed.contains(letter)) {
        return refused(QStringLiteral("%1 can pay %2, not %3").arg(card->getName(), allowed, QString(letter)));
    }
    const int id = counterIdFor(player, letter);
    if (id < 0) {
        return refused(QStringLiteral("this player has no %1 mana counter").arg(letter));
    }
    ManaTapResult r;
    r.status = ManaTapResult::Done;
    r.abilityIndex = CostPayRequest::kConvokeAbilityIndex;
    r.amount = 1;
    r.convoke = true;
    r.produced = QString(letter);
    r.record.cardId = card->getId();
    r.record.cardName = card->getName();
    {
        ManaRecord::Payer own;
        own.playerId = player->getPlayerId();
        own.counterDeltas[id] += 1;
        r.record.payers.append(own);
    }
    return r;
}

QList<Server_Card *> ManaTapper::sacrificeCandidates(const rules::ManaAbility &ability, const Server_Card *source) const
{
    // The source itself may go when it matches (Skirk Prospector, a Goblin, sacrificing itself); `.Other` excludes it.
    costparts::SacrificeFilter filter;
    filter.source = source;
    return costparts::sacrificeCandidates(library, ability.sacSelector, player, filter);
}

QList<Server_Card *> ManaTapper::tapCandidates(const rules::ManaAbility &ability, const Server_Card *source) const
{
    QList<Server_Card *> result;
    if (ability.tapUntaps) {
        // MANA-UNTAP-PICK: `untapYType<N/Valid>` takes permanents that are tapped already, and its selector may name
        // another player's (Benthic Explorers untaps an opponent's land).
        for (const auto &[controller, candidate] : serverrules::permanentsInPlay(game)) {
            if (!candidate->getTapped() || candidate == source) {
                continue;
            }
            const rules::CardFacts facts =
                serverrules::factsOf(library, candidate, controller == player, candidate == source);
            if (ability.tapSelector.matches(facts) == rules::Match::Yes) {
                result.append(candidate);
            }
        }
        return result;
    }
    for (Server_Card *candidate : serverrules::permanentsOf(player)) {
        if (candidate->getTapped() || (ability.taps && candidate == source)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, candidate, true, candidate == source);
        if (ability.tapSelector.matches(facts) == rules::Match::Yes) {
            result.append(candidate);
        }
    }
    return result;
}

ManaTapResult ManaTapper::checkAny(Server_Card *card, const QStringList &choice) const
{
    serverrules::BoardEvalScope evalScope(game, library);
    const InspectedManaSource inspected = inspectManaSourceForTap(game, library, card);
    if (!inspected.face) {
        return inspected.blocked;
    }
    const rules::CardFace &face = *inspected.face;
    const AbilityLoss &loss = inspected.loss;
    const QList<rules::ManaAbility> &abilities = inspected.abilities;
    auto keyAt = [&](int i) { return isGranted(abilities[i]) ? abilities[i].source : QString(); };
    if (abilities.size() == 1) {
        return check(card, 0, choice, keyAt(0));
    }

    // FILTER-MANA: a `{U/B}, {T}` ability is offered beside the free one whenever the pool can pay it (check() refuses
    // it otherwise): a client that only asks for "any" ability has no other way to reach it.
    auto collect = [&](bool plainTapOnly) {
        QList<ManaTapResult> runnable;
        QList<int> runnableIdx;
        ManaTapResult firstRefusal;
        bool hasRefusal = false;
        ManaTapResult stepAside; // an ability the server leaves to the player (refused as unsupported)
        bool hasStepAside = false;
        for (int i = 0; i < abilities.size(); ++i) {
            const rules::ManaAbility &a = abilities[i];
            // MANA-SAC: a `Sac<1/Valid>` ability stays in: it sacrifices nothing until the player picks what.
            // MANA-TAPX: so does `T tapXType<1/Valid>`.
            // STORAGE-MANA: `{1}, remove X counters` asks before it removes anything, so it stays in too.
            if (plainTapOnly && ((!a.taps && a.xCounter.isEmpty()) || a.sacrificesSelf || a.exerts || a.exhaust ||
                                 a.activationLimit > 0 || nonManaCostOf(face, a).any())) {
                continue;
            }
            const ManaTapResult r = check(card, i, choice, keyAt(i));
            if (r.status == ManaTapResult::Done || r.status == ManaTapResult::NeedsChoice) {
                runnable.append(r);
                runnableIdx.append(i);
            } else {
                if (!hasRefusal) {
                    firstRefusal = r;
                    hasRefusal = true;
                }
                if (r.unsupported && !hasStepAside) {
                    stepAside = r;
                    hasStepAside = true;
                }
            }
        }
        return std::tuple{runnable, runnableIdx, firstRefusal, hasRefusal, stepAside, hasStepAside};
    };

    auto [runnable, runnableIdx, firstRefusal, hasRefusal, stepAside, hasStepAside] = collect(true);
    // #1154: a plain tap ability the server leaves to the player (a painland's coloured half while a damage
    // replacement is out) must not be skipped silently, or "tap for mana" quietly adds what the others make ({C})
    // and the player never sees the choice. Step aside with its reason so the land is tapped by hand.
    if (hasStepAside) {
        return stepAside;
    }
    if (runnable.isEmpty()) {
        std::tie(runnable, runnableIdx, firstRefusal, hasRefusal, stepAside, hasStepAside) = collect(false);
    }
    if (runnable.isEmpty()) {
        return hasRefusal ? firstRefusal : check(card, 0, choice, keyAt(0));
    }
    if (runnable.size() == 1) {
        return runnable.first();
    }

    const int cardTapTrigDmg = tapTriggerDamageOf(library, card, face, loss);
    ManaTapResult combined;
    combined.status = ManaTapResult::NeedsChoice;
    combined.abilityIndex = runnableIdx.first();
    combined.amount = 1;
    int firstListed = -1;
    // Every option is listed, unless one that is the same in all the player can see is there already.
    const auto offer = [&](const ManaChoiceOption &opt, int k) {
        const bool listed = std::any_of(combined.detailedOptions.cbegin(), combined.detailedOptions.cend(),
                                        [&opt](const ManaChoiceOption &other) { return other.sameForPlayer(opt); });
        if (listed) {
            return;
        }
        combined.detailedOptions.append(opt);
        firstListed = firstListed < 0 ? k : firstListed;
    };
    for (int k = 0; k < runnable.size(); ++k) {
        const ManaTapResult &r = runnable[k];
        const rules::ManaAbility &a = abilities[runnableIdx[k]];
        for (const ManaChoiceOption &opt : r.detailedOptions) {
            offer(opt, k);
        }
        // It runs as it is, or only asks which mana pays its cost.
        const bool settled = r.status == ManaTapResult::Done || r.detailedOptions.isEmpty();
        if (settled && !r.produced.isEmpty()) {
            const bool uniform = r.produced == QString(r.produced.size(), r.produced.at(0));
            offer(manaOptionOf(a, runnableIdx[k], face, uniform ? r.produced.left(1) : r.produced,
                               uniform ? static_cast<int>(r.produced.size()) : 1, a.taps ? cardTapTrigDmg : 0),
                  k);
        }
        if (r.restricted && (r.status == ManaTapResult::NeedsChoice || !r.produced.isEmpty())) {
            if (!combined.restricted) {
                combined.restriction = r.restriction;
            } else if (combined.restriction.text() != r.restriction.text()) {
                combined.restrictionMixed = true;
            }
            combined.restricted = true;
        }
    }
    if (combined.detailedOptions.size() <= 1) {
        return runnable.at(qMax(0, firstListed)); // they are all the same to the player
    }
    // The free ones first: a client that knows one option per mana takes the first, and must not pay for it unasked.
    std::stable_partition(combined.detailedOptions.begin(), combined.detailedOptions.end(), isFreeOption);
    combined.abilityIndex = combined.detailedOptions.first().abilityIndex;
    for (const ManaChoiceOption &opt : std::as_const(combined.detailedOptions)) {
        combined.options << opt.mana;
    }
    return combined;
}

std::optional<ManaSummary> ManaTapper::summary(Server_Card *card) const
{
    const Server_CardZone *zone = card->getZone();
    if (!game->getAutomateCardEffects() || !zone || zone->getName() != ZoneNames::TABLE || card->getFaceDown() ||
        !serverrules::exists(card)) {
        return std::nullopt;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    const rules::CardFace *face = effectiveManaFaceOf(game, library, card);
    if (!face) {
        return std::nullopt; // no script, or no single face: the server says nothing about this card
    }
    ManaSummary out;
    const bool refusedLine = hasRefusedManaLine(*face);
    if (!refusedLine && !mayHaveBattlefieldManaAbility(game, library, card, *face)) {
        return out;
    }
    const InspectedManaSource inspected = inspectManaSourceForTap(game, library, card);
    if (!inspected.face) {
        out.unmodelled = inspected.blocked.unsupported;
        return out;
    }
    out.unmodelled = refusedLine && inspected.loss.kind != AbilityLossKind::Lost;

    std::optional<bool> sick; // of this card: the same for every ability
    struct Listed
    {
        ManaChoiceOption option;
        ManaSummaryAbility entry;
        QList<QPair<QString, QString>> condition;
    };
    QList<Listed> options;
    for (int i = 0; i < inspected.abilities.size(); ++i) {
        const rules::ManaAbility &ability = inspected.abilities[i];
        if (!ability.isSupported()) {
            out.unmodelled = true;
            continue;
        }
        const QString key = isGranted(ability) ? ability.source : QString();
        ManaDryRun dry;
        dry.inspected = &inspected;
        const ManaTapResult checked = check(card, i, {}, key, &dry);
        if (checked.unsupported) {
            out.unmodelled = true; // the tap is left to the player
            continue;
        }

        ManaSummaryAbility entry;
        if ((ability.taps || ability.untaps) && !sick) {
            sick = tapBlockedBySickness(game, library, card);
        }
        if ((ability.taps || ability.untaps) && *sick) {
            entry.refusalKind = ManaRefusal::SummoningSick;
        } else if (conditionHolds(ability, *inspected.face, card, player, game, library) == rules::Match::No) {
            entry.refusalKind = ManaRefusal::ConditionFalse;
        } else if (checked.status == ManaTapResult::Refused) {
            entry.refusalKind = checked.refusalKind;
        }
        entry.choose = dry.choose;
        entry.produces = dry.produces;
        entry.amount = dry.amount;
        // A replacement that adds more (Mana Reflection) adds more of what was picked: there's nothing more to split.
        entry.combination = dry.choose && dry.amount > 1 && dry.amount == dry.picks && !ability.singleColor;
        entry.differentColors = dry.choose && ability.anyDifferent;

        const int triggerDamage = ability.taps ? tapTriggerDamageOf(library, card, *inspected.face, inspected.loss) : 0;
        const ManaChoiceOption option =
            manaOptionOf(ability, i, *inspected.face, entry.produces, entry.amount, triggerDamage);
        entry.abilityIndex = i;
        entry.abilityKey = key;
        if (ability.hasManaCost) {
            for (const rules::ManaShard &shard : ability.manaCost.mana.shards) {
                entry.manaCost += QStringLiteral("{%1}").arg(shard.text);
            }
        }
        entry.lifeCost = option.lifeCost;
        entry.selfDamage = option.selfDamage;
        entry.triggerDamage = option.triggerDamage;
        entry.sacrificesSelf = option.sacrificesSelf;
        entry.sacrificeCost = option.sacrificeCost;
        entry.restriction = option.restriction;
        entry.dynamic = ability.condition.conditional || ability.upgraded || ability.counted ||
                        ability.commanderIdentity || ability.chosenColor || ability.notedType || ability.reflected ||
                        ability.eachColor || ability.doublePool || !ability.xCounter.isEmpty() || ability.sacToExile ||
                        dry.changed || dry.partial;
        entry.taps = ability.taps;
        entry.untaps = ability.untaps;

        // As in checkAny(): one that is the same in all the player can see is listed once. Two gated differently stay
        // two entries even while both gates answer the same, so the list doesn't change shape with the board.
        const bool listed = std::any_of(options.cbegin(), options.cend(), [&](const Listed &other) {
            return other.entry.choose == entry.choose && other.entry.refusalKind == entry.refusalKind &&
                   other.entry.dynamic == entry.dynamic && other.entry.differentColors == entry.differentColors &&
                   other.condition == ability.condition.written && other.option.sameForPlayer(option);
        });
        if (!listed) {
            options.append({option, entry, ability.condition.written});
        }
    }
    std::stable_partition(options.begin(), options.end(), [](const Listed &o) { return isFreeOption(o.option); });
    for (const Listed &listed : std::as_const(options)) {
        out.abilities.append(listed.entry);
    }
    return out;
}

void ManaSummary::fillProto(ServerInfo_CardMana *out) const
{
    for (const ManaSummaryAbility &ability : abilities) {
        ServerInfo_CardMana::Ability *a = out->add_abilities();
        a->set_ability_index(ability.abilityIndex);
        if (!ability.abilityKey.isEmpty()) {
            a->set_ability_key(ability.abilityKey.toStdString());
        }
        a->set_produces(ability.produces.toStdString());
        a->set_choose(ability.choose);
        a->set_amount(ability.amount);
        if (ability.combination) {
            a->set_combination(true);
        }
        if (ability.differentColors) {
            a->set_different_colors(true);
        }
        if (!ability.manaCost.isEmpty()) {
            a->set_mana_cost(ability.manaCost.toStdString());
        }
        if (ability.lifeCost != 0) {
            a->set_life_cost(ability.lifeCost);
        }
        if (ability.selfDamage != 0) {
            a->set_self_damage(ability.selfDamage);
        }
        if (ability.triggerDamage != 0) {
            a->set_trigger_damage(ability.triggerDamage);
        }
        if (ability.sacrificesSelf) {
            a->set_sacrifices_self(true);
        }
        if (!ability.sacrificeCost.isEmpty()) {
            a->set_sacrifice_cost(ability.sacrificeCost.toStdString());
        }
        if (!ability.restriction.isEmpty()) {
            a->set_restriction(ability.restriction.toStdString());
        }
        if (ability.dynamic) {
            a->set_dynamic(true);
        }
        a->set_taps(ability.taps);
        if (ability.untaps) {
            a->set_untaps(true);
        }
        a->set_refusal(static_cast<ServerInfo_CardMana::Refusal>(ability.refusalKind));
    }
    if (unmodelled) {
        out->set_unmodelled(true);
    }
}

QList<ManaSource> ManaTapper::sources(const rules::SpendPurpose *purpose) const
{
    serverrules::BoardEvalScope evalScope(game, library);
    QList<ManaSource> result;
    if (!manaSpendRestriction(game, library).isEmpty()) {
        return result; // a board-wide ManaConvert that restricts how mana is spent
    }
    for (const Server_Card *card : serverrules::permanentsOf(player)) {
        if (card->getTapped()) {
            continue;
        }
        const rules::CardFace *facePtr = effectiveManaFaceOf(game, library, card);
        if (!facePtr) {
            continue;
        }
        const AbilityLoss loss = game->getAutomateCardEffects() ? abilityLossOf(game, library, card) : AbilityLoss{};
        if (loss.kind == AbilityLossKind::Unknown) {
            continue;
        }
        const rules::CardFace &face = *facePtr;
        const int tapTrigDmg = tapTriggerDamageOf(library, card, face, loss);
        const QList<rules::ManaAbility> abilities = manaAbilitiesOf(game, library, card, face);
        if (abilities.isEmpty()) {
            continue;
        }
        if (!manaChangingStatic(game, library, card).isEmpty()) {
            continue; // an unreadable static changes what this permanent taps for
        }
        if (tapBlockedBySickness(game, library, card)) {
            continue; // CR 302.6: every source listed here has {T} in its cost
        }
        for (int i = 0; i < abilities.size(); ++i) {
            const rules::ManaAbility &ability = abilities[i];
            if (!ability.isSupported() || ability.lifeCost > 0 || ability.selfDamage > 0 ||
                (ability.taps && tapTrigDmg > 0) || ability.hasManaCost || ability.sacrificesSelf ||
                !ability.sacValid.isEmpty() || !ability.tapValid.isEmpty() || !ability.cardPick.kind.isEmpty() ||
                !ability.taps || !ability.riderSvar.isEmpty() || ability.exhaust || ability.exerts ||
                ability.doesntUntap || ability.returnsAtUntap || ability.activationLimit > 0 ||
                !ability.xCounter.isEmpty() || !ability.counterCostType.isEmpty() || ability.anyDifferent ||
                ability.singleColor || ability.doublePool || ability.sorcerySpeed ||
                !ability.activationPhases.isEmpty() || nonManaCostOf(face, ability).any()) {
                continue; // life, damage, mana, a sacrifice, another permanent, a once-only use or a timing gate is
                          // never spent by the auto-payer
            }
            if (conditionHolds(ability, face, card, player, game, library) != rules::Match::Yes) {
                continue;
            }
            // F4-S2: restricted mana is spent only on what its restriction allows; No and Unknown (an unreadable
            // restriction, or no purpose given) are never auto-paid.
            if (ability.restricted &&
                (!purpose || restrictionAnswer(ability.restriction, *purpose, card) != rules::Match::Yes)) {
                continue;
            }
            if (purpose && !purpose->sourceRules.isEmpty()) {
                // ManaRestriction on the spell being paid: only a source every rule allows is tapped.
                const rules::CardFacts sourceFacts = serverrules::factsOf(library, card, true, false, false, nullptr);
                bool allowed = true;
                for (const rules::SpendSourceRule &rule : purpose->sourceRules) {
                    allowed = allowed && rule.allows(sourceFacts) == rules::Match::Yes;
                }
                if (!allowed) {
                    continue;
                }
            }
            if (!serverrules::activationRefusal(game, library, player->getPlayerId(), card, nullptr, true).isEmpty()) {
                continue; // CAST-RESTRICT: a `{T}` ability the auto-payer may not activate
            }
            const ResolvedManaOutput out = resolveManaOutput(ability, card, player, game, library);
            if (!out.ok) {
                continue;
            }
            ManaSource source;
            source.cardId = card->getId();
            source.cardName = serverrules::publicIdentityOf(card).name;
            source.abilityIndex = i;
            source.abilityKey = isGranted(ability) ? ability.source : QString(); // granted: addressed by key
            source.choose = out.choose;
            source.amount = out.amount;
            source.produces = out.options;
            // MANA-PRODUCE-REPLACE / MANA-S7: use what a tap really adds, after `Event$ ProduceMana` replacements
            // and TapsForMana bonuses. A source whose result needs a choice or can't be read is left to the player.
            if (!source.choose) {
                QStringList noPicks;
                QList<std::tuple<int, int, QString>> bonusRiders;
                const TapManaOutcome resolved = resolveTapMana(
                    game, library, player, card, /*tapsForMana=*/true, /*plainPick=*/true, source.produces,
                    /*bonusBaseExact=*/true, source.produces, std::optional<int>(out.amount), noPicks, bonusRiders);
                if (resolved.status != TapManaOutcome::Done || !bonusRiders.isEmpty()) {
                    continue; // a replacement or bonus the planner can't apply, or a bonus with a rider (T8-445)
                }
                source.produces = resolved.produced;
                source.amount = static_cast<int>(source.produces.size());
                if (source.produces.isEmpty()) {
                    continue;
                }
            } else {
                // The ability itself has a colour choice to make: a replacement or bonus may settle differently for
                // each pick. Keep the source as develop did when every possible pick resolves without another
                // question or refusal; leave it to the player if any pick needs another question or can't be read.
                bool picksSettle = true;
                QSet<QChar> checkedPicks;
                for (const QChar pick : source.produces) {
                    if (checkedPicks.contains(pick)) {
                        continue;
                    }
                    checkedPicks.insert(pick);
                    QStringList noPicks;
                    QList<std::tuple<int, int, QString>> bonusRiders;
                    const TapManaOutcome resolved =
                        resolveTapMana(game, library, player, card, /*tapsForMana=*/true, /*plainPick=*/false,
                                       QString(pick), /*bonusBaseExact=*/true, QString(out.amount, pick),
                                       std::optional<int>(out.amount), noPicks, bonusRiders);
                    // Fewer than the ability says ("one mana ... instead of any other type and amount") would be
                    // counted on for too much.
                    if (resolved.status != TapManaOutcome::Done || !bonusRiders.isEmpty() ||
                        resolved.produced.size() < out.amount) {
                        picksSettle = false;
                        break;
                    }
                }
                if (!picksSettle) {
                    continue;
                }
            }
            if (purpose && purpose->limitMana) {
                // ManaRestriction$ ChosenColor on the ability being paid: only that colour is tapped.
                if (!source.choose) {
                    bool allowed = true;
                    for (const QChar letter : source.produces) {
                        allowed = allowed && purpose->onlyMana.contains(letter);
                    }
                    if (!allowed) {
                        continue;
                    }
                } else {
                    QString kept;
                    for (const QChar letter : source.produces) {
                        if (purpose->onlyMana.contains(letter)) {
                            kept += letter;
                        }
                    }
                    source.produces = kept;
                    if (kept.isEmpty()) {
                        continue;
                    }
                }
            }
            result.append(source);
        }
    }
    return result;
}

ManaTapper::AutoTapPrice ManaTapper::autoTapPrice(const AutoTapPain &pain, damageplanner::DamageForecastUse &use) const
{
    AutoTapPrice price;
    price.lifeLoss = pain.lifeCost;
    int dealt = 0;
    for (const bool own : {true, false}) {
        const int printed = own ? pain.selfDamage : pain.tapDamage;
        if (printed <= 0) {
            continue;
        }
        damageplanner::DamageEventHit hit;
        hit.source = pain.card;
        hit.sourceController = player;
        hit.sourceControllerId = player->getPlayerId();
        hit.victim = player;
        hit.amount = printed;
        const damageplanner::DamageForecast forecast = damageplanner::forecastImmediateDamage(game, library, hit, &use);
        // The trigger's damage is dealt from the stack, where what the forecast can't judge may be answered: the
        // printed amount stands then.
        price.refused = price.refused || (own && !forecast.refusal.isEmpty());
        price.usesUp = price.usesUp || forecast.usesUp;
        price.lifeLoss += forecast.known ? forecast.lifeLost : printed;
        dealt += forecast.known ? forecast.dealt : printed;
    }
    const QString name = pain.card->getName();
    if (dealt > 0 && pain.lifeCost == 0) {
        price.warning = QStringLiteral("%1 deals %2 damage to you").arg(name).arg(dealt);
    } else if (price.lifeLoss > 0) {
        price.warning = QStringLiteral("%1 costs %2 life").arg(name).arg(price.lifeLoss);
    }
    return price;
}

rules::AutoTapPlan ManaTapper::autoTap(const rules::Cost &cost,
                                       const rules::AutoTapFloating &floating,
                                       const rules::SpendPurpose *purpose,
                                       const QSet<int> &excludedIds,
                                       const rules::ManaConversion &conversion,
                                       int maxPayableLife,
                                       bool *hasManualOnly) const
{
    const serverrules::BoardEvalScope evalScope(game, library);
    QList<AutoTapPain> pains;
    QList<rules::AutoTapPermanent> sources = autoTapSources(purpose, excludedIds, hasManualOnly, &pains);
    const int life = player->getLifeTotal();
    const auto planned = [&] {
        return rules::planAutoTap(cost, floating, sources, conversion, life, serverrules::canLoseLife(player),
                                  /*allowCostedTaps=*/true, maxPayableLife);
    };
    rules::AutoTapPlan plan = planned();
    if (std::none_of(pains.cbegin(), pains.cend(), [](const AutoTapPain &pain) { return pain.usesUp; })) {
        return plan; // no tap changes what the next one costs
    }
    const auto painOf = [&](int cardId, int abilityIndex, const QString &abilityKey) -> const AutoTapPain * {
        for (const AutoTapPain &pain : std::as_const(pains)) {
            if (pain.card->getId() == cardId && pain.abilityIndex == abilityIndex && pain.abilityKey == abilityKey) {
                return &pain;
            }
        }
        return nullptr;
    };
    // The taps of the plan in the order they are made, each on what the ones before it left of the shields.
    const auto settle = [&](rules::AutoTapPlan &settled) {
        damageplanner::DamageForecastUse use;
        QStringList warnings;
        int oldWarnings = 0;
        settled.tapLifeLoss = 0;
        for (rules::AutoTapStep &step : settled.steps) {
            oldWarnings += step.warning.isEmpty() ? 0 : 1;
            if (const AutoTapPain *pain = painOf(step.cardId, step.abilityIndex, step.abilityKey)) {
                const AutoTapPrice price = autoTapPrice(*pain, use);
                step.lifeLoss = price.lifeLoss;
                step.warning = price.warning;
            }
            if (!step.warning.isEmpty()) {
                warnings.append(step.warning);
            }
            settled.tapLifeLoss += step.lifeLoss;
        }
        settled.warnings = warnings + settled.warnings.mid(oldWarnings); // the steps' warnings come first
    };
    const int assumed = plan.tapLifeLoss;
    settle(plan);
    if (!plan.feasible || plan.tapLifeLoss <= assumed) {
        return plan;
    }
    // The shields don't cover every tap of this plan. Plan again with a tap they don't cover priced as if all the
    // others came before it: first keeping the ones they do cover, and then none, which never counts on too much.
    damageplanner::DamageForecastUse used;
    for (const AutoTapPain &pain : std::as_const(pains)) {
        autoTapPrice(pain, used);
    }
    const auto survives = [life](const rules::AutoTapPlan &p) {
        return p.feasible && (p.tapLifeLoss == 0 || p.tapLifeLoss + p.life < life);
    };
    rules::AutoTapPlan best = plan;
    for (const bool keepCovered : {true, false}) {
        for (rules::AutoTapPermanent &source : sources) {
            const bool covered =
                keepCovered &&
                std::any_of(plan.steps.cbegin(), plan.steps.cend(), [&source](const rules::AutoTapStep &step) {
                    return step.cardId == source.cardId && step.lifeLoss == 0;
                });
            for (rules::AutoTapOption &option : source.options) {
                const AutoTapPain *pain =
                    covered ? nullptr : painOf(source.cardId, option.abilityIndex, option.abilityKey);
                if (!pain) {
                    continue;
                }
                damageplanner::DamageForecastUse before = used;
                const AutoTapPrice price = autoTapPrice(*pain, before);
                if (price.lifeLoss > option.lifeLoss) {
                    option.lifeLoss = price.lifeLoss;
                    option.warning = price.warning;
                }
            }
        }
        rules::AutoTapPlan careful = planned();
        settle(careful);
        if (survives(careful) &&
            (!survives(best) || careful.tapLifeLoss + careful.life < best.tapLifeLoss + best.life)) {
            best = careful;
        }
    }
    return survives(best) ? best : rules::AutoTapPlan();
}

QList<rules::AutoTapPermanent> ManaTapper::autoTapSources(const rules::SpendPurpose *purpose,
                                                          const QSet<int> &excludedIds,
                                                          bool *hasManualOnly,
                                                          QList<AutoTapPain> *pains) const
{
    if (hasManualOnly) {
        *hasManualOnly = false;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    QList<rules::AutoTapPermanent> result;
    if (!manaSpendRestriction(game, library).isEmpty()) {
        if (hasManualOnly) {
            for (const Server_Card *card : serverrules::permanentsOf(player)) {
                if (card->getTapped() || excludedIds.contains(card->getId())) {
                    continue;
                }
                const rules::CardFace *facePtr = effectiveManaFaceOf(game, library, card);
                if (facePtr && mayHaveBattlefieldManaAbility(game, library, card, *facePtr)) {
                    *hasManualOnly = true;
                    break;
                }
            }
        }
        return result; // a board-wide ManaConvert that restricts how mana is spent
    }
    for (const Server_Card *card : serverrules::permanentsOf(player)) {
        if (card->getTapped() || excludedIds.contains(card->getId())) {
            continue;
        }
        const rules::CardFace *facePtr = effectiveManaFaceOf(game, library, card);
        if (!facePtr) {
            continue;
        }
        const rules::CardFace &face = *facePtr;
        const AbilityLoss loss = game->getAutomateCardEffects() ? abilityLossOf(game, library, card) : AbilityLoss{};
        if (loss.kind == AbilityLossKind::Unknown) {
            if (hasManualOnly && mayHaveBattlefieldManaAbility(game, library, card, face)) {
                *hasManualOnly = true;
            }
            continue;
        }
        const QList<rules::ManaAbility> abilities = manaAbilitiesOf(game, library, card, face);
        if (abilities.isEmpty()) {
            if (hasManualOnly && grantedManaOf(game, library, card).unknown) {
                *hasManualOnly = true;
            }
            continue;
        }
        if (!manaChangingStatic(game, library, card).isEmpty()) {
            if (hasManualOnly) {
                *hasManualOnly = true;
            }
            continue; // an unreadable static changes what this permanent taps for
        }
        const bool sickBlocked = tapBlockedBySickness(game, library, card);
        const rules::CardFacts sourceFacts = serverrules::factsOf(library, card, true, false, false, nullptr);
        if (purpose && !purpose->sourceRules.isEmpty()) {
            bool allowed = true;
            for (const rules::SpendSourceRule &rule : purpose->sourceRules) {
                allowed = allowed && rule.allows(sourceFacts) == rules::Match::Yes;
            }
            if (!allowed) {
                continue;
            }
        }
        const int tapTrigDmg = tapTriggerDamageOf(library, card, face, loss);

        rules::AutoTapPermanent perm;
        perm.cardId = card->getId();
        perm.cardName = serverrules::publicIdentityOf(card).name;
        perm.isLand = sourceFacts.typesKnown && sourceFacts.types.contains(QStringLiteral("Land"));
        perm.isCreature = sourceFacts.typesKnown && sourceFacts.types.contains(QStringLiteral("Creature"));
        perm.isBasic = sourceFacts.typesKnown && sourceFacts.types.contains(QStringLiteral("Basic"));
        perm.isSnow = sourceFacts.typesKnown && sourceFacts.types.contains(QStringLiteral("Snow"));
        perm.hasNonManaTapAbility = rules::cachedHasNonManaTapAbility(face);

        for (int i = 0; i < abilities.size(); ++i) {
            const rules::ManaAbility &ability = abilities[i];
            if (!ability.isSupported()) {
                continue;
            }
            if ((ability.taps || ability.untaps) && sickBlocked) {
                continue; // CR 302.6: summoning-sick creatures cannot {T} or {Q} for mana
            }
            bool sorceryOnly = false;
            if (ability.sorcerySpeed) {
                const bool isOwnMain = game->turn().getActivePlayer() == player->getPlayerId() &&
                                       TurnService::isMainPhase(game->turn().getActivePhase());
                if (!isOwnMain || !game->stack().getStackOrder().isEmpty()) {
                    continue;
                }
                sorceryOnly = true;
            }
            if (!ability.activationPhases.isEmpty() &&
                !ability.activationPhases.contains(game->turn().getActivePhase())) {
                continue;
            }
            if (conditionHolds(ability, face, card, player, game, library) != rules::Match::Yes) {
                continue;
            }
            if (ability.restricted &&
                (!purpose || restrictionAnswer(ability.restriction, *purpose, card) != rules::Match::Yes)) {
                continue;
            }
            if (ability.taps &&
                !serverrules::activationRefusal(game, library, player->getPlayerId(), card, nullptr, true).isEmpty()) {
                continue; // CAST-RESTRICT: a `{T}` ability the auto-payer may not activate
            }
            const bool manualOnly = ability.hasManaCost || ability.sacrificesSelf || !ability.sacValid.isEmpty() ||
                                    !ability.tapValid.isEmpty() || !ability.cardPick.kind.isEmpty() || !ability.taps ||
                                    !ability.riderSvar.isEmpty() || ability.exhaust || ability.exerts ||
                                    ability.doesntUntap || ability.returnsAtUntap || ability.activationLimit > 0 ||
                                    !ability.xCounter.isEmpty() || !ability.counterCostType.isEmpty() ||
                                    ability.anyDifferent || ability.singleColor || ability.doublePool ||
                                    nonManaCostOf(face, ability).any();
            if (manualOnly) {
                if (hasManualOnly) {
                    *hasManualOnly = true;
                }
                continue;
            }
            if (ability.lifeCost > 0 &&
                (!serverrules::canLoseLife(player) ||
                 serverrules::payableLife(player, rules::LifePayment::ManaAbility) < ability.lifeCost)) {
                continue;
            }

            const ResolvedManaOutput out = resolveManaOutput(ability, card, player, game, library);
            if (!out.ok) {
                continue;
            }
            const int amount = out.amount;
            const bool isChoose = out.choose;
            const QString &options = out.options;

            AutoTapPain pain{card,
                             i,
                             isGranted(ability) ? ability.source : QString(),
                             ability.lifeCost,
                             ability.selfDamage,
                             ability.taps ? tapTrigDmg : 0};
            damageplanner::DamageForecastUse unused;
            const AutoTapPrice price = autoTapPrice(pain, unused);
            if (price.refused) {
                if (hasManualOnly) {
                    *hasManualOnly = true;
                }
                continue; // check() refuses this tap: something about its damage is left to the player
            }
            if (pains && (pain.selfDamage > 0 || pain.tapDamage > 0)) {
                pain.usesUp = price.usesUp;
                pains->append(pain);
            }
            bool grantsUseful = false;
            bool grantsUnused = false;
            if (!ability.addsKeywords.isEmpty()) {
                if (purpose && purpose->kind == rules::SpendPurpose::Spell &&
                    (ability.addsKeywordsValidText.isEmpty() ||
                     ability.addsKeywordsSelector.matches(purpose->facts) == rules::Match::Yes)) {
                    grantsUseful = true;
                } else {
                    grantsUnused = true;
                }
            }

            auto makeBaseOption = [&]() {
                rules::AutoTapOption opt;
                opt.abilityIndex = i;
                opt.abilityKey = isGranted(ability) ? ability.source : QString();
                opt.lifeLoss = price.lifeLoss;
                // a tap that spends a shield comes after one that spends nothing
                opt.drawbackScore = price.usesUp ? 1 : 0;
                opt.restricted = ability.restricted;
                opt.grantsUsefulKeyword = grantsUseful;
                opt.grantsUnusedKeyword = grantsUnused;
                opt.sorcerySpeedOnly = sorceryOnly;
                opt.warning = price.warning;
                return opt;
            };

            if (!isChoose) {
                QStringList noPicks;
                QList<std::tuple<int, int, QString>> bonusRiders;
                const TapManaOutcome resolved =
                    resolveTapMana(game, library, player, card, /*tapsForMana=*/true, /*plainPick=*/true, options,
                                   /*bonusBaseExact=*/true, options, std::optional<int>(amount), noPicks, bonusRiders);
                if (resolved.status != TapManaOutcome::Done || !bonusRiders.isEmpty() || resolved.produced.isEmpty()) {
                    continue;
                }
                if (purpose && purpose->limitMana) {
                    bool allowed = true;
                    for (const QChar letter : resolved.produced) {
                        allowed = allowed && purpose->onlyMana.contains(letter);
                    }
                    if (!allowed) {
                        continue;
                    }
                }
                rules::AutoTapOption opt = makeBaseOption();
                for (const QChar letter : resolved.produced) {
                    const int idx = rules::ManaPool::indexOf(letter);
                    if (idx >= 0) {
                        opt.fixed.at(idx) += 1;
                    }
                }
                if (opt.fixed.total() > 0) {
                    perm.options.append(std::move(opt));
                }
            } else {
                QList<QChar> validPicks;
                for (const QChar pick : options) {
                    if (validPicks.contains(pick)) {
                        continue;
                    }
                    if (purpose && purpose->limitMana && !purpose->onlyMana.contains(pick)) {
                        continue;
                    }
                    if (rules::ManaPool::indexOf(pick) >= 0) {
                        validPicks.append(pick);
                    }
                }
                if (validPicks.isEmpty()) {
                    continue;
                }
                QList<rules::ManaPool> pickPools;
                bool picksSettle = true;
                for (const QChar pick : validPicks) {
                    QStringList noPicks;
                    QList<std::tuple<int, int, QString>> bonusRiders;
                    const TapManaOutcome resolved = resolveTapMana(game, library, player, card, /*tapsForMana=*/true,
                                                                   /*plainPick=*/false, QString(pick),
                                                                   /*bonusBaseExact=*/true, QString(amount, pick),
                                                                   std::optional<int>(amount), noPicks, bonusRiders);
                    if (resolved.status != TapManaOutcome::Done || !bonusRiders.isEmpty() ||
                        resolved.produced.isEmpty()) {
                        picksSettle = false;
                        break;
                    }
                    rules::ManaPool poolForPick;
                    for (const QChar letter : resolved.produced) {
                        const int idx = rules::ManaPool::indexOf(letter);
                        if (idx >= 0) {
                            poolForPick.at(idx) += 1;
                        }
                    }
                    pickPools.append(poolForPick);
                }
                if (!picksSettle) {
                    continue;
                }
                if (validPicks.size() == 1) {
                    const int idx = rules::ManaPool::indexOf(validPicks.first());
                    if (pickPools[0].at(idx) >= amount) {
                        rules::AutoTapOption opt = makeBaseOption();
                        opt.chooseCount = amount;
                        opt.chooseMask = (1 << idx);
                        opt.fixed = pickPools[0];
                        opt.fixed.at(idx) -= amount;
                        perm.options.append(std::move(opt));
                    }
                    continue;
                }
                const int idx0 = rules::ManaPool::indexOf(validPicks[0]);
                const int diff = pickPools[0].at(idx0) - pickPools[1].at(idx0);
                int reflectCopies = -1;
                rules::ManaPool commonFixed;
                bool uniform = false;
                if (diff > 0 && diff % amount == 0) {
                    const int mult = diff / amount;
                    reflectCopies = mult - 1;
                    commonFixed = pickPools[0];
                    commonFixed.at(idx0) -= mult * amount;
                    uniform = true;
                    for (int k = 0; k < validPicks.size(); ++k) {
                        const int idxK = rules::ManaPool::indexOf(validPicks[k]);
                        if (pickPools[k].at(idxK) < mult * amount) {
                            uniform = false;
                            break;
                        }
                        rules::ManaPool extra = pickPools[k];
                        extra.at(idxK) -= mult * amount;
                        if (!(extra == commonFixed)) {
                            uniform = false;
                            break;
                        }
                    }
                }
                if (uniform && amount >= 2 && validPicks.size() >= 2) {
                    const QString mixedProduced = QString(1, validPicks.at(0)) + QString(amount - 1, validPicks.at(1));
                    QStringList noPicks;
                    QList<std::tuple<int, int, QString>> mixedBonusRiders;
                    const TapManaOutcome mixedResolved = resolveTapMana(
                        game, library, player, card, /*tapsForMana=*/true, /*plainPick=*/false, mixedProduced,
                        /*bonusBaseExact=*/true, mixedProduced, std::optional<int>(amount), noPicks, mixedBonusRiders);
                    if (mixedResolved.status != TapManaOutcome::Done || !mixedBonusRiders.isEmpty()) {
                        uniform = false;
                    } else {
                        rules::ManaPool expectedMixed = commonFixed;
                        expectedMixed.at(idx0) += 1 + reflectCopies;
                        expectedMixed.at(rules::ManaPool::indexOf(validPicks.at(1))) +=
                            (amount - 1) * (1 + reflectCopies);
                        rules::ManaPool actualMixed;
                        for (const QChar letter : mixedResolved.produced) {
                            const int idx = rules::ManaPool::indexOf(letter);
                            if (idx >= 0) {
                                actualMixed.at(idx) += 1;
                            }
                        }
                        if (!(actualMixed == expectedMixed)) {
                            uniform = false;
                        }
                    }
                }
                if (uniform) {
                    rules::AutoTapOption opt = makeBaseOption();
                    opt.chooseCount = amount;
                    for (const QChar pick : validPicks) {
                        opt.chooseMask |= (1 << rules::ManaPool::indexOf(pick));
                    }
                    opt.fixed = commonFixed;
                    opt.reflectBonusCopies = reflectCopies;
                    opt.reflectBonusChoiceCount = 0;
                    perm.options.append(std::move(opt));
                } else {
                    for (int k = 0; k < validPicks.size(); ++k) {
                        const int idxK = rules::ManaPool::indexOf(validPicks[k]);
                        if (pickPools[k].at(idxK) < amount) {
                            continue;
                        }
                        rules::AutoTapOption opt = makeBaseOption();
                        opt.chooseCount = amount;
                        opt.chooseMask = (1 << idxK);
                        opt.fixed = pickPools[k];
                        opt.fixed.at(idxK) -= amount;
                        perm.options.append(std::move(opt));
                    }
                }
            }
        }

        if (!perm.options.isEmpty()) {
            result.append(std::move(perm));
        }
    }
    return result;
}

/// The permanent an `IgnoreEffectCost$` payment names, on its controller's battlefield; null when it left.
static const Server_Card *ignoredSource(Server_Game *game, int controllerId, int cardId)
{
    Server_AbstractPlayer *controller = game->getPlayer(controllerId);
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
    return table ? table->getCard(cardId) : nullptr;
}

QString ManaTapper::undo(Server_Game *game,
                         Server_Player *player,
                         const ManaRecord &record,
                         GameEventStorage &ges,
                         bool checkOnly)
{
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    QList<Server_Card *> toUntap;
    QList<Server_Card *> toTap;
    QList<QPair<Server_Player *, Server_Card *>> toTapForeign;
    const auto payerOf = [&](const ManaRecord::Payer &entry) -> Server_Player * {
        if (entry.playerId < 0 || entry.playerId == player->getPlayerId()) {
            return player;
        }
        return qobject_cast<Server_Player *>(game->getPlayers().value(entry.playerId, nullptr));
    };
    if (record.kind == ManaRecord::TapForMana) {
        if (record.sacrificed) {
            // The permanent was sacrificed: undo brings it back from the graveyard as the resolver's undo does.
            const QString problem = creaturedamage::checkLeaveStep(game, record.leftStep);
            if (!problem.isEmpty()) {
                return problem;
            }
        }
        // An `ActivationZone$` cost exiled the source itself: the exile check below covers it.
        const bool selfExiled =
            std::any_of(record.altExiled.cbegin(), record.altExiled.cend(),
                        [&record](const ManaRecord::AltExiled &e) { return e.cardId == record.cardId; });
        if (!selfExiled && (!record.sacrificed || record.sacrificedCardId >= 0)) {
            // MANA-SAC: another permanent was sacrificed; the source itself is still there (and untaps).
            Server_Card *card = table ? table->getCard(record.cardId) : nullptr;
            if (!card || card->getName() != record.cardName) {
                return QStringLiteral("%1 is no longer on the battlefield").arg(record.cardName);
            }
            if (!record.notTapped) {
                if (!card->getTapped()) {
                    return QStringLiteral("%1 was untapped since").arg(record.cardName);
                }
                toUntap.append(card);
            }
            if (record.untappedSource) {
                if (card->getTapped()) {
                    return QStringLiteral("%1 was tapped since").arg(record.cardName);
                }
                toTap.append(card);
            }
        }
        if (record.loyaltyRecorded) {
            const Server_Card *source = table ? table->getCard(record.loyaltySourceId) : nullptr;
            if (!source || source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0) !=
                               record.loyaltyBefore + record.loyaltyDelta) {
                return QStringLiteral("%1's loyalty changed since").arg(record.cardName);
            }
        }
        if (record.selfCostSourceId >= 0) {
            const Server_Card *source = table ? table->getCard(record.selfCostSourceId) : nullptr;
            if (!source || (record.selfUntapped && source->getTapped()) ||
                (record.selfCounterRemoved > 0 &&
                 source->getCounters().value(source->counterIdForType(record.selfCounterType), 0) !=
                     record.selfCounterBefore - record.selfCounterRemoved)) {
                return QStringLiteral("%1's state changed since").arg(record.cardName);
            }
        }
        if (record.counterAllRecorded) {
            const Server_Card *source = table ? table->getCard(record.counterAllSourceId) : nullptr;
            if (!source || source->getCounters().value(source->counterIdForType(record.counterAllType), 0) != 0) {
                return QStringLiteral("%1's counters changed since").arg(record.cardName);
            }
        }
        // MANA-COST-PICK: the cards a Discard/ExileFrom.. cost moved must still be where the cost put them.
        for (const ManaRecord::AltExiled &exiled : record.altExiled) {
            Server_CardZone *from = exiled.discarded && !exiled.redirected
                                        ? player->getZones().value(ZoneNames::GRAVE, nullptr)
                                        : player->getZones().value(ZoneNames::EXILE, nullptr);
            const Server_Card *card = from ? from->getCard(exiled.cardId) : nullptr;
            if (!card || card->getName() != exiled.name) {
                return (exiled.discarded && !exiled.redirected ? QStringLiteral("%1 is no longer in the graveyard")
                                                               : QStringLiteral("%1 is no longer exiled"))
                    .arg(exiled.name);
            }
        }
        // A source sacrificed for running out of counters comes back with them from the leave step.
        if (record.xRemoved != 0 && !(record.sacrificed && record.sacrificedCardId < 0)) {
            const Server_Card *card = table ? table->getCard(record.cardId) : nullptr;
            if (!card || card->getCounters().value(card->counterIdForType(record.xCounter), 0) !=
                             record.xBefore - record.xRemoved) {
                return QStringLiteral("%1's counters changed since").arg(record.cardName);
            }
        }
    } else if (record.kind == ManaRecord::PayCost && record.ignoredControllerId >= 0) {
        if (!game->ignoredEffectUnused(player->getPlayerId(),
                                       ignoredSource(game, record.ignoredControllerId, record.cardId))) {
            return QStringLiteral("%1's effect has already been ignored, or the turn or the permanent changed")
                .arg(record.cardName);
        }
    } else if (record.kind == ManaRecord::PayCost) {
        if (record.rollRecorded) {
            return QStringLiteral("a die was rolled paying for %1; it can't be rolled back").arg(record.cardName);
        }
        // A payment is undone only while its spell is still on the stack it was paid on. KW-MORPH: a turn-face-up
        // payment, while its permanent is still on the battlefield face up.
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        Server_CardZone *foretoldIn = (record.foretoldRecorded || record.plotRecorded)
                                          ? player->getZones().value(ZoneNames::EXILE, nullptr)
                                          : nullptr;
        Server_CardZone *companionIn =
            record.companionRecorded ? player->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
        const Server_Card *spell = record.turnedUpRecorded || record.unlockedRecorded
                                       ? (table ? table->getCard(record.cardId) : nullptr)
                                   : companionIn ? companionIn->getCard(record.cardId)
                                   : foretoldIn  ? foretoldIn->getCard(record.cardId)
                                   : stack       ? stack->getCard(record.cardId)
                                                 : nullptr;
        if (record.foretoldRecorded && (!spell || !spell->getFaceDown() || spell->getForetoldEpoch() < 0)) {
            return QStringLiteral("the foretold card is no longer in exile");
        }
        if (record.companionRecorded && !spell) {
            return QStringLiteral("the companion is no longer in your hand");
        }
        if (record.plotRecorded && (!spell || spell->getPlottedEpoch() < 0)) {
            return QStringLiteral("the plotted card is no longer in exile");
        }
        if (record.turnedUpRecorded && (!spell || spell->getName() != record.cardName)) {
            return QStringLiteral("the permanent turned face up is no longer on the battlefield");
        }
        if (record.unlockedRecorded && (!spell || spell->getName() != record.cardName)) {
            return QStringLiteral("the Room is no longer on the battlefield");
        }
        if (record.unlockedRecorded) {
            const QStringList &doors = spell->getUnlockedDoors();
            const bool priorOpen = std::all_of(record.doorsBefore.cbegin(), record.doorsBefore.cend(),
                                               [&doors](const QString &door) { return doors.contains(door); });
            if (record.unlockedDoor.isEmpty() || !doors.contains(record.unlockedDoor) || !priorOpen) {
                return QStringLiteral("%1's doors are no longer the ones the payment left open; undo what changed "
                                      "them first")
                    .arg(record.cardName);
            }
        }
        if (record.turnedUpRecorded && spell->getFaceDown()) {
            return QStringLiteral("%1 was turned face down since").arg(record.cardName);
        }
        if (!spell || (!record.cardName.isEmpty() && spell->getName() != record.cardName)) {
            return QStringLiteral("the spell is no longer on the stack");
        }
        Server_CardZone *exileZone = player->getZones().value(ZoneNames::EXILE, nullptr);
        Server_CardZone *graveZone = player->getZones().value(ZoneNames::GRAVE, nullptr);
        for (const ManaRecord::AltExiled &exiled : record.altExiled) {
            const bool inGrave = exiled.discarded && !exiled.redirected;
            const Server_Card *card =
                (inGrave ? graveZone : exileZone) ? (inGrave ? graveZone : exileZone)->getCard(exiled.cardId) : nullptr;
            if (!card || card->getName() != exiled.name) {
                return (inGrave ? QStringLiteral("%1 is no longer in the graveyard")
                                : QStringLiteral("%1 is no longer exiled"))
                    .arg(exiled.name);
            }
        }
        for (const ResolveUndoStep &step : record.altLeft) {
            const QString problem = creaturedamage::checkLeaveStep(game, step);
            if (!problem.isEmpty()) {
                return problem;
            }
        }
        for (const ManaRecord::UnattachedForCost &unattached : record.unattachedForCost) {
            Server_Player *attachedOwner =
                qobject_cast<Server_Player *>(game->getPlayers().value(unattached.attachedPlayerId, nullptr));
            Server_Player *hostOwner =
                qobject_cast<Server_Player *>(game->getPlayers().value(unattached.hostPlayerId, nullptr));
            Server_CardZone *attachedTable =
                attachedOwner ? attachedOwner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
            Server_CardZone *hostTable = hostOwner ? hostOwner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
            const Server_Card *attachedCard =
                attachedTable ? attachedTable->getCard(unattached.attachedCardId) : nullptr;
            const Server_Card *hostCard = hostTable ? hostTable->getCard(unattached.hostCardId) : nullptr;
            if (!attachedCard || !hostCard || attachedCard->getParentCard()) {
                return QStringLiteral("a card unattached for the cost changed since");
            }
        }
        for (const ManaRecord::AltLifeGain &gain : record.altLifeGains) {
            if (gain.playerId >= 0 && !game->getPlayers().value(gain.playerId, nullptr)) {
                return QStringLiteral("a player who gained life has left the game");
            }
        }
        if (record.loyaltyRecorded) {
            const Server_Card *source = table ? table->getCard(record.loyaltySourceId) : nullptr;
            if (!source || source->getName() != record.loyaltySourceName ||
                source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0) !=
                    record.loyaltyBefore + record.loyaltyDelta) {
                return QStringLiteral("%1's loyalty changed since").arg(record.loyaltySourceName);
            }
        }
    } else if (record.kind == ManaRecord::Unearth) {
        // UNEARTH-UNDO: only while the unearthed permanent is still the same object on the activator's battlefield
        // and the turn has not changed: only then are its Haste buff and its exile duty still the activation's.
        Server_Card *permanent = table ? table->getCard(record.cardId) : nullptr;
        if (!permanent || permanent->getName() != record.cardName) {
            return QStringLiteral("%1 is no longer on the battlefield").arg(record.cardName);
        }
        if (!permanent->isUnearthed()) {
            return QStringLiteral("%1 is no longer unearthed").arg(record.cardName);
        }
        if (permanent->getZoneChanges() != record.unearthZoneChanges) {
            return QStringLiteral("%1 left the battlefield since").arg(record.cardName);
        }
        if (game->getTurnEpoch() != record.unearthTurnEpoch) {
            return QStringLiteral("the turn changed since %1 was unearthed").arg(record.cardName);
        }
    } else {
        // PoolEmptied: check that every drained mana counter still exists before restoring anything.
        for (const ManaRecord::Payer &entry : record.payers) {
            Server_Player *payer = payerOf(entry);
            if (!payer) {
                return QStringLiteral("a player who paid is no longer in the game");
            }
            for (auto it = entry.counterDeltas.cbegin(); it != entry.counterDeltas.cend(); ++it) {
                if (!payer->getCounters().contains(it.key())) {
                    return QStringLiteral("a mana counter is no longer there");
                }
            }
        }
    }
    // PayCost: the sources tapped for it. TapForMana (MANA-TAPX): the permanent the cost tapped.
    for (int i = 0; i < record.tappedIds.size(); ++i) {
        Server_Card *card = table ? table->getCard(record.tappedIds[i]) : nullptr;
        const QString name = record.tappedNames.value(i);
        if (!card || card->getName() != name) {
            return QStringLiteral("%1 is no longer on the battlefield").arg(name);
        }
        if (!card->getTapped()) {
            return QStringLiteral("%1 was untapped since").arg(name);
        }
        toUntap.append(card);
    }
    if (Server_Card *source = record.ownTapId >= 0 && table ? table->getCard(record.ownTapId) : nullptr) {
        if (source->getName() == record.ownTapName && source->getTapped()) {
            toUntap.append(source);
        }
    }
    // MANA-UNTAP-PICK: the permanents the cost untapped must still be untapped, on the same battlefield.
    for (const ManaRecord::UntappedPick &pick : record.untappedPicks) {
        auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pick.playerId, nullptr));
        Server_CardZone *controllerTable =
            controller ? controller->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
        Server_Card *card = controllerTable ? controllerTable->getCard(pick.cardId) : nullptr;
        if (!card || serverrules::publicIdentityOf(card).name != pick.name) {
            return QStringLiteral("%1 is no longer on the battlefield").arg(pick.name);
        }
        if (card->getTapped()) {
            return QStringLiteral("%1 was tapped since").arg(pick.name);
        }
        toTapForeign.append({controller, card});
    }
    for (const ManaRecord::Payer &entry : record.payers) {
        Server_Player *payer = payerOf(entry);
        if (!payer) {
            if (!entry.counterDeltas.isEmpty()) {
                return QStringLiteral("a player who paid is no longer in the game");
            }
            continue;
        }
        for (auto it = entry.counterDeltas.cbegin(); it != entry.counterDeltas.cend(); ++it) {
            const Server_Counter *counter = payer->getCounters().value(it.key(), nullptr);
            if (!counter || counter->getCount() < it.value()) {
                return QStringLiteral("the mana is no longer in the pool");
            }
        }
    }
    if (!record.lotsAdded.isEmpty()) {
        // F4-S3: the restricted mana this action made must still be in the ledger (as it is after putting back what the
        // action spent). Otherwise undo would take someone's free mana instead.
        rules::RestrictedMana after = player->restrictedMana();
        for (const rules::ManaLot &lot : record.lotsSpent) {
            after.add(lot);
        }
        if (!after.remove(record.lotsAdded)) {
            return QStringLiteral("the mana is no longer in the pool");
        }
    }
    if (record.kind == ManaRecord::PayCost && record.tappedNoted && game->hasResolveHistory() &&
        game->lastResolveRecord().id != record.tappedNoteResolveId) {
        return QStringLiteral("a static line remembered the tapped cards after this payment; undo that first");
    }
    if (record.riderTokenId >= 0) {
        // What the rider showed can't be taken back with the mana: its resolve has to be undone first.
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        const Server_Card *waiting = stack ? stack->getCard(record.riderTokenId) : nullptr;
        if (!waiting || !waiting->isOfferedTrigger()) {
            return QStringLiteral("its extra effect has already resolved; undo that first");
        }
        if (record.riderAsked) {
            return QStringLiteral("its extra effect has shown you cards; finish resolving it first");
        }
    }
    // Riders are undone one after the other: a rider that is known to refuse is found now, in the same order the
    // undo runs them and through the same checks, so a check-only answer never says yes when the undo says no.
    for (auto it = record.bonusRiders.crbegin(); it != record.bonusRiders.crend(); ++it) {
        if (!it->record) {
            continue;
        }
        if (!it->record->undoBlockedBy.isEmpty()) {
            return it->record->undoBlockedBy;
        }
        if (const QString problem = CardEffectResolver::checkUndo(game, *it->record); !problem.isEmpty()) {
            return problem;
        }
    }
    if (record.riderRecord) {
        if (!record.riderRecord->undoBlockedBy.isEmpty()) {
            return record.riderRecord->undoBlockedBy;
        }
        if (const QString problem = CardEffectResolver::checkUndo(game, *record.riderRecord); !problem.isEmpty()) {
            return problem;
        }
    }
    if (checkOnly) {
        return {}; // everything above is a check; nothing below runs until undo proper
    }
    for (auto it = record.bonusRiders.crbegin(); it != record.bonusRiders.crend(); ++it) {
        // T8-445: a bonus rider came last of all, so its undo goes before the ability's own rider.
        if (!it->record) {
            continue;
        }
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        if (!stack) {
            return QStringLiteral("its extra effect can no longer be undone");
        }
        QSet<int> before;
        for (const Server_Card *c : stack->getCards()) {
            before.insert(c->getId());
        }
        const QString problem = CardEffectResolver::undo(game, *it->record, ges);
        if (!problem.isEmpty()) {
            return problem;
        }
        QList<QPair<int, int>> restored;
        for (const Server_Card *c : stack->getCards()) {
            if (!before.contains(c->getId())) {
                restored.append({player->getPlayerId(), c->getId()});
            }
        }
        effectsupport::withdrawOffers(game, restored, ges);
    }
    if (record.riderRecord) {
        // MANA-SUB: the rider goes first (it came last); its undo checks everything before it changes anything.
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        QSet<int> before;
        for (const Server_Card *c : stack->getCards()) {
            before.insert(c->getId());
        }
        const QString problem = CardEffectResolver::undo(game, *record.riderRecord, ges);
        if (!problem.isEmpty()) {
            return problem;
        }
        // The resolver puts the spent token back on the stack; a mana ability never left anything there.
        QList<QPair<int, int>> restored;
        for (const Server_Card *c : stack->getCards()) {
            if (!before.contains(c->getId())) {
                restored.append({player->getPlayerId(), c->getId()});
            }
        }
        effectsupport::withdrawOffers(game, restored, ges);
    }
    effectsupport::withdrawOffers(game, record.offeredTokens, ges);
    if (!record.exhaustKey.isEmpty()) {
        // EXHAUST-MANA: undo gives the use back. A sacrificed permanent returns as a new object with nothing used.
        if (Server_Card *card = table ? table->getCard(record.cardId) : nullptr) {
            card->unexhaust(record.exhaustKey, record.exhaustZoneChanges);
        }
    }
    if (record.returnMarkSet) {
        if (Server_Card *card = table ? table->getCard(record.cardId) : nullptr) {
            if (card->getZoneChanges() == record.returnMarkZoneChanges) {
                card->setReturnAtUntap(false);
            }
        }
    }
    if (record.exertSet) {
        // MANA-EXERT: undo takes the exert back, unless the permanent has been through a zone since (a new object).
        if (Server_Card *card = table ? table->getCard(record.cardId) : nullptr) {
            if (card->getZoneChanges() == record.exertZoneChanges && card->getExerted()) {
                card->setExerted(false);
            }
        }
    }
    if (record.limitIndex >= 0) {
        // MANA-ACTIVATION-LIMIT: undo gives the use back, unless the permanent has been through a zone since (a new
        // object, whose count started at nothing) or the turn has changed (the count was already cleared).
        if (Server_Card *card = table ? table->getCard(record.cardId) : nullptr) {
            if (card->getZoneChanges() == record.limitZoneChanges &&
                card->getActivationCount(record.limitIndex, record.limitEpoch) > 0) {
                card->addActivation(record.limitIndex, record.limitEpoch, -1);
            }
        }
    }
    for (Server_Card *card : toUntap) {
        mutators::setCardTapped(player, ges, card, false, false);
    }
    for (Server_Card *card : toTap) {
        mutators::setCardTapped(player, ges, card, true, false);
    }
    for (const auto &[controller, card] : toTapForeign) {
        mutators::setCardTapped(controller, ges, card, true, false);
    }
    if (record.kind == ManaRecord::TapForMana && record.sacrificed) {
        creaturedamage::undoLeaveStep(game, record.leftStep, ges);
    }
    if (record.kind == ManaRecord::TapForMana && record.turnHistoryBefore) {
        game->restoreTurnHistory(record.turnHistoryBefore, record.turnHistoryEpoch);
    }
    if (record.kind == ManaRecord::PayCost && record.crewRecorded) {
        // KW-CREW-COST: the activation is undone as a whole: the crew was untapped above, the ability leaves the stack.
        Server_CardZone *saddlerTable = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const ManaRecord::SaddlerBefore &before : record.saddlersBefore) {
            if (Server_Card *saddler = saddlerTable ? saddlerTable->getCard(before.cardId) : nullptr) {
                saddler->setSaddlerRecord(before.epoch, before.mountIds);
            }
        }
        Server_CardZone *crewStack = player->getZones().value(ZoneNames::STACK, nullptr);
        Server_CardZone *crewGrave = player->getZones().value(ZoneNames::GRAVE, nullptr);
        if (crewStack && crewGrave && crewStack->getCard(record.cardId)) {
            CardToMove gone;
            gone.set_card_id(record.cardId);
            mutators::moveCard(player, ges, crewStack, {&gone}, crewGrave, 0, 0);
        }
    }
    if (record.kind == ManaRecord::PayCost) {
        // ALT-COST-PICK: what the alternative cost moved goes back, newest first.
        for (const ManaRecord::AltLifeGain &gain : record.altLifeGains) {
            if (auto *gainer = qobject_cast<Server_Player *>(game->getPlayers().value(gain.playerId, nullptr))) {
                gainer->changeLife(-gain.amount, ges);
            }
        }
        QMap<QPair<int, int>, int> restoredIds;
        for (auto it = record.unattachedForCost.crbegin(); it != record.unattachedForCost.crend(); ++it) {
            // UNATTACH-COST: put the granting card back on the host it was taken off.
            Server_Player *attachedOwner =
                qobject_cast<Server_Player *>(game->getPlayers().value(it->attachedPlayerId, nullptr));
            Server_CardZone *attachedTable =
                attachedOwner ? attachedOwner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
            Server_Card *attachedCard = attachedTable ? attachedTable->getCard(it->attachedCardId) : nullptr;
            if (!attachedOwner || !attachedCard) {
                continue;
            }
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(it->attachedCardId);
            cmd.set_target_player_id(it->hostPlayerId);
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(it->hostCardId);
            ResponseContainer attachRc(0);
            if (attachedOwner->cmdAttachCard(cmd, attachRc, ges) == Response::RespOk) {
                attachedCard->setTimestamp(it->timestamp);
            }
        }
        for (auto it = record.altLeft.crbegin(); it != record.altLeft.crend(); ++it) {
            const auto ids = creaturedamage::undoLeaveStep(game, *it, ges);
            for (auto idIt = ids.cbegin(); idIt != ids.cend(); ++idIt) {
                restoredIds.insert(idIt.key(), idIt.value());
            }
        }
        if (record.ninjaRecorded) {
            // KW-NINJUTSU: the returned attacker is back on the battlefield; it attacks the same defender again.
            CombatAttack attack;
            attack.attackerPlayerId = player->getPlayerId();
            attack.attackerCardId = restoredIds.value({player->getPlayerId(), record.ninjaCardId}, record.ninjaCardId);
            attack.defenderPlayerId = record.ninjaDefenderPlayer;
            attack.defenderCardId = record.ninjaDefenderCard;
            attack.enteredAttacking = record.ninjaEnteredAttacking;
            game->getCombat().setAttack(attack);
            game->getCombat().clearNinjutsuDefender(player->getPlayerId(), record.cardId);
            combat::sendChanged(game, ges);
        }
        if (record.turnHistoryBefore) {
            game->restoreTurnHistory(record.turnHistoryBefore, record.turnHistoryEpoch);
        }
        Server_CardZone *exileZone = player->getZones().value(ZoneNames::EXILE, nullptr);
        Server_CardZone *graveZoneBack = player->getZones().value(ZoneNames::GRAVE, nullptr);
        Server_CardZone *handZone = player->getZones().value(ZoneNames::HAND, nullptr);
        for (const int id : record.exiledWithIds) {
            game->removeEffectStaticById(id);
        }
        for (auto it = record.altExiled.crbegin(); it != record.altExiled.crend(); ++it) {
            Server_CardZone *fromZone = it->discarded && !it->redirected ? graveZoneBack : exileZone;
            if (it->discarded && it->redirected && exileZone) {
                // B6: a madness card still waiting in exile: withdraw its question; the graveyard move is then undone.
                const Server_Card *waiting = exileZone->getCard(it->cardId);
                if (waiting && waiting->getMadness() == Server_Card::MadnessPending) {
                    player->withdrawMadness(it->cardId, ges);
                    fromZone = graveZoneBack;
                }
            }
            Server_CardZone *backTo = it->fromGrave ? graveZoneBack : handZone;
            if (fromZone && backTo) {
                CardToMove back;
                back.set_card_id(it->cardId);
                mutators::moveCard(player, ges, fromZone, {&back}, backTo,
                                   qMin(it->slot, int(backTo->getCards().size())), 0);
            }
        }
    }
    if (!record.keywordBuffs.isEmpty()) {
        // MANA-ADDKEYWORDS: the keyword the spent mana gave the spell goes with the payment.
        game->buffs().removeEotBuffs(record.keywordBuffs);
    }
    for (const ManaRecord::Payer &entry : record.payers) {
        Server_Player *payer = payerOf(entry);
        if (!payer) {
            continue;
        }
        for (auto it = entry.counterDeltas.cbegin(); it != entry.counterDeltas.cend(); ++it) {
            addToCounter(payer, it.key(), -it.value(), ges);
        }
    }
    for (const rules::ManaLot &lot : record.lotsSpent) {
        player->restrictedMana().add(lot);
    }
    player->restrictedMana().remove(record.lotsAdded); // checked above
    // CS8: the spent provenance goes back first, then the taps' own come out (best effort: the counters win).
    for (const rules::ProvenanceLot &lot : record.provSpent) {
        player->restrictedMana().addProvenance(lot);
    }
    player->restrictedMana().removeProvenance(record.provAdded);
    player->syncRestrictedMana();
    for (const ManaRecord::Payer &entry : record.payers) {
        Server_Player *payer = payerOf(entry);
        if (!payer) {
            continue;
        }
        if (entry.persistentEpoch == game->getTurnEpoch()) {
            for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
                if (entry.persistentSpent.at(i) > 0) {
                    payer->addPersistentMana(i, entry.persistentSpent.at(i));
                }
                if (entry.combatSpent.at(i) > 0) {
                    // The part that was CombatMana$ True keeps its end-of-combat bound.
                    payer->addCombatMana(i, entry.combatSpent.at(i));
                }
            }
        }
        payer->syncPersistentMana();
    }
    if (record.xRemoved != 0 && table) {
        if (Server_Card *source = table->getCard(record.cardId)) {
            mutators::setCardCounterByType(ges, player->getPlayerId(), table, source, record.xCounter, record.xBefore);
        }
    }
    if ((record.foretoldRecorded || record.plotRecorded) && record.kind == ManaRecord::PayCost) {
        // FORETELL-PAY / KW-PLOT: foretelling is undone as a whole: the card goes back to hand (which ends it being
        // foretold).
        Server_CardZone *exiled = player->getZones().value(ZoneNames::EXILE, nullptr);
        Server_CardZone *hand =
            player->getZones().value(record.plotFromLibrary ? ZoneNames::DECK : ZoneNames::HAND, nullptr);
        if (exiled && hand && exiled->getCard(record.cardId)) {
            CardToMove back;
            back.set_card_id(record.cardId);
            mutators::moveCard(player, ges, exiled, {&back}, hand,
                               record.plotFromLibrary ? 0 : int(hand->getCards().size()), 0);
        }
    }
    if (record.companionRecorded && record.kind == ManaRecord::PayCost) {
        // COMPANION: the companion goes back to the sideboard and the once-per-game action is available again.
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr);
        Server_CardZone *sideboard = player->getZones().value(ZoneNames::SIDEBOARD, nullptr);
        if (hand && sideboard && hand->getCard(record.cardId)) {
            CardToMove back;
            back.set_card_id(record.cardId);
            mutators::moveCard(player, ges, hand, {&back}, sideboard, int(sideboard->getCards().size()), 0);
        }
        player->setCompanionActionUsed(false);
    }
    if (record.kind == ManaRecord::TapForMana && !record.altExiled.isEmpty()) {
        // MANA-COST-PICK: the picked cards go back where the cost took them from, newest first.
        Server_CardZone *exileZone = player->getZones().value(ZoneNames::EXILE, nullptr);
        Server_CardZone *graveZone = player->getZones().value(ZoneNames::GRAVE, nullptr);
        Server_CardZone *handZone = player->getZones().value(ZoneNames::HAND, nullptr);
        for (auto it = record.altExiled.crbegin(); it != record.altExiled.crend(); ++it) {
            Server_CardZone *fromZone = it->discarded && !it->redirected ? graveZone : exileZone;
            Server_CardZone *backTo = it->fromGrave ? graveZone : handZone;
            if (fromZone && backTo) {
                CardToMove back;
                back.set_card_id(it->cardId);
                mutators::moveCard(player, ges, fromZone, {&back}, backTo,
                                   qMin(it->slot, int(backTo->getCards().size())), 0);
            }
        }
    }
    if (record.loyaltyRecorded && table) {
        if (Server_Card *source = table->getCard(record.loyaltySourceId)) {
            mutators::setCardCounterByType(ges, player->getPlayerId(), table, source, QStringLiteral("loyalty"),
                                           record.loyaltyBefore);
            source->undoLoyaltyAct(record.loyaltyPrevEpoch);
        }
    }
    if (record.selfCostSourceId >= 0 && table) {
        if (Server_Card *source = table->getCard(record.selfCostSourceId)) {
            if (record.selfCounterRemoved > 0) {
                mutators::setCardCounterByType(ges, player->getPlayerId(), table, source, record.selfCounterType,
                                               record.selfCounterBefore, nullptr, false);
            }
            if (record.selfUntapped) {
                mutators::setCardTapped(player, ges, source, true, false);
            }
        }
    }
    if (record.counterAllRecorded && record.kind == ManaRecord::PayCost) {
        if (table) {
            if (Server_Card *source = table->getCard(record.counterAllSourceId)) {
                mutators::setCardCounterByType(ges, player->getPlayerId(), table, source, record.counterAllType,
                                               record.counterAllRemoved);
            }
        }
        if (Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr)) {
            if (Server_Card *spell = stack->getCard(record.cardId)) {
                spell->setCostCountersRemoved(-1);
            }
        }
    }
    if (record.ignoredControllerId >= 0 && record.kind == ManaRecord::PayCost) {
        game->undoIgnoredEffect(player->getPlayerId(), ignoredSource(game, record.ignoredControllerId, record.cardId));
    }
    if (record.turnedUpRecorded && record.kind == ManaRecord::PayCost && table) {
        // KW-MORPH: the permanent goes back face down, as it was before the payment (its P/T is recomputed as a 2/2).
        if (Server_Card *permanent = table->getCard(record.cardId); permanent && !permanent->getFaceDown()) {
            // T8-412: the counters its turn-face-up replacement put on go off with the turn-down (one undo unit).
            effectsupport::undoTurnFaceUpCounters(ges, player->getPlayerId(), table, permanent, record.turnUpCounters);
            game->forgetTurnedFaceUp(permanent);
            permanent->setFaceDown(true);
            permanent->setFaceDownBy(record.faceDownByBefore);
            Event_FlipCard event;
            event.set_zone_name(ZoneNames::TABLE);
            event.set_card_id(permanent->getId());
            event.set_face_down(true);
            ges.enqueueGameEvent(event, player->getPlayerId());
        }
    }
    if (record.unlockedRecorded && record.kind == ManaRecord::PayCost && table) {
        // ROOM-UNLOCK: lock only the door this payment opened; doors unlocked later stay open.
        if (Server_Card *room = table->getCard(record.cardId)) {
            QStringList doors = room->getUnlockedDoors();
            doors.removeOne(record.unlockedDoor);
            room->setUnlockedDoors(doors);
            QString face = room->getActiveFace();
            if (face == record.unlockedDoor || !doors.contains(face)) {
                if (doors.isEmpty()) {
                    face = QString();
                } else if (doors.contains(record.doorFaceBefore)) {
                    face = record.doorFaceBefore;
                } else {
                    face = doors.first();
                }
            }
            // Always send the resulting face, an empty one included: setCardAttrHelper drops a null string.
            const QString sent = face.isEmpty() ? QStringLiteral("") : face;
            player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, room->getId(), AttrActiveFace,
                                      sent);
            serverrules::invalidateActiveEvalCache(game);
        }
    }
    // KW-MAYFLASHSAC: the mark is only ever set by a payment, so undoing the payment takes it back.
    if (record.kind == ManaRecord::PayCost && record.manaSpentRecorded) {
        if (Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr)) {
            if (Server_Card *spell = stack->getCard(record.cardId)) {
                spell->setMayFlashSacrificed(false);
            }
        }
    }
    if ((record.xRecorded || record.castRecorded || record.kickRecorded || record.optionalCostRecorded ||
         record.paidRecorded || record.giftRecorded || record.manaSpentRecorded || record.altCostRecorded ||
         record.faceRecorded || record.exileRecorded || record.castOptionRecorded) &&
        record.kind == ManaRecord::PayCost) {
        if (Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr)) {
            if (Server_Card *spell = stack->getCard(record.cardId)) {
                player->getGame()->noteCastKicks(player->getPlayerId(), spell, -1);
                if (record.paidRecorded) {
                    spell->setPaidCards(std::nullopt, std::nullopt);
                    spell->setPaidReturned(std::nullopt);
                    spell->setPaidTapped(std::nullopt);
                }
                if (record.xRecorded) {
                    spell->setXPaid(-1);
                }
                if (record.manaSpentRecorded) {
                    spell->setManaSpent({});
                    spell->setConvoked(-1);
                    spell->setSpentFrom({});
                    spell->setSpendMatchesPrintedCost(false);
                }
                if (record.altCostRecorded) {
                    spell->setAltCostPaid(-1);
                    spell->setCleaveCast(false);
                    if (record.cleaveLine) {
                        rejudgeArrows(game, player, spell);
                    }
                    spell->setAltCostKind({});
                }
                if (record.castRecorded) {
                    spell->setCastAs(record.castBefore);
                    if (record.recorded.mode == CastMode::Bestow) {
                        rejudgeArrows(game, player, spell);
                    }
                }
                if (record.exileRecorded) {
                    spell->setExileInsteadOfGrave(false);
                }
                if (record.castOptionRecorded) {
                    spell->setCastOption(record.castOptionBefore, record.castExilesBefore,
                                         record.castLeaveReasonBefore);
                }
                if (record.faceRecorded) {
                    spell->setActiveFace(record.faceBefore);
                    // An unset face is the null string, which setCardAttrHelper rejects: send "" so clients reset it.
                    player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::STACK, spell->getId(),
                                              AttrActiveFace,
                                              record.faceBefore.isEmpty() ? QStringLiteral("") : record.faceBefore);
                }
                if (record.kickRecorded) {
                    spell->setTimesReplicated(-1);
                    spell->setTimesCostRepeated(-1);
                    spell->setKickerPaid(-1, false);
                }
                if (record.optionalCostRecorded) {
                    spell->setBargained(-1); // the answer stays (extraCostChoice), so paying again asks for the cards
                    spell->setTeamwork(-1);
                }
                if (record.giftRecorded) {
                    spell->setGiftPromisedTo(-2);
                }
            }
        }
    }
    if (record.kind == ManaRecord::Unearth) {
        // UNEARTH-UNDO: the activation goes back as one unit. The flag is cleared first so the move to the graveyard
        // is not replaced by the unearthed "exile it instead" rule; the buff and the duty go before the card moves.
        if (Server_Card *permanent = table ? table->getCard(record.cardId) : nullptr) {
            permanent->setUnearthed(false);
            game->buffs().removeEotBuffs({record.unearthHaste});
            game->removeEndStepDuty(player->getPlayerId(), record.cardId,
                                    QString::fromLatin1(Server_Game::UNEARTH_DUTY));
            if (Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE, nullptr)) {
                CardToMove back;
                back.set_card_id(record.cardId);
                mutators::moveCard(player, ges, table, {&back}, grave, 0, 0);
            }
        }
    }
    return {};
}

// ---- CostPayer ----

namespace
{
/// MANA-ADDKEYWORDS: gives @p spell the keywords of the mana @p record spent on it (`Mana.AddsKeywords$` with
/// `AddsKeywordsValid$` judged against the spell as it is cast). The buff is an until-end-of-turn one that follows the
/// spell onto the battlefield, or a permanent one without `AddsKeywordsUntil$`; @p record keeps it for undo.
void grantSpentManaKeywords(Server_Game *game,
                            Server_Player *player,
                            const rules::CardScriptLibrary *library,
                            const Server_Card *spell,
                            ManaRecord &record)
{
    if (!library || !spell || record.provSpent.isEmpty()) {
        return;
    }
    const rules::CardFacts facts = serverrules::factsOf(*library, spell, true);
    QStringList endOfTurn;
    QStringList permanent;
    for (const rules::ProvenanceLot &lot : record.provSpent) {
        if (lot.keywords.isEmpty()) {
            continue;
        }
        if (!lot.keywordValid.isEmpty() &&
            rules::ValidSelector::parse(lot.keywordValid).matches(facts) != rules::Match::Yes) {
            continue;
        }
        for (const QString &keyword : lot.keywords) {
            QStringList &into = lot.keywordPermanent ? permanent : endOfTurn;
            if (!into.contains(keyword)) {
                into.append(keyword);
            }
        }
    }
    const auto grant = [&](const QStringList &keywords, bool lasts) {
        if (keywords.isEmpty()) {
            return;
        }
        EndOfTurnBuff buff;
        buff.targetPlayerId = player->getPlayerId();
        buff.targetCardId = spell->getId();
        buff.sourceName = spell->getName();
        buff.addKeywords = keywords;
        if (lasts) {
            buff.duration = serverrules::Duration::permanent();
        }
        effecthandlers::addBuffsRecordedByCaller(game, {buff});
        record.keywordBuffs.append(buff);
    };
    grant(endOfTurn, false);
    grant(permanent, true);
}

/// Squad and Offspring are paid like a kicker (`Command_PayCost::kicks`), but a spell cast so isn't kicked.
bool hasSquadOrOffspring(const rules::CardFace &face)
{
    return std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &keyword) {
        const QString word = keyword.trimmed();
        return word.startsWith(QLatin1String("Squad:")) || word.startsWith(QLatin1String("Offspring:"));
    });
}

const QStringList kCostKeywords = {
    // Convoke, Improvise and Delve are priced by CostPayer itself (KW-CONVOKE, KW-IMPROVISE, KW-DELVE): the
    // objects tapped or exiled are chosen with the payment.
    QStringLiteral("Affinity"),
    QStringLiteral("Kicker"),
    QStringLiteral("Multikicker"),
    QStringLiteral("RepeatedCost"),
    QStringLiteral("Squad"),
    QStringLiteral("Offspring"),
    QStringLiteral("Buyback"),
    QStringLiteral("Flashback"),
    QStringLiteral("Escape"),
    QStringLiteral("AlternativeCost"),
    QStringLiteral("OptionalCost"),
    QStringLiteral("AlternateAdditionalCost"),
    // CR 702.132: another player pays part of the generic cost; costChanges settles it from the assist answers.
    QStringLiteral("Assist"),
};

/// What the board does to a spell's cost (docs/forge-rules.md, "Mana and costs").
struct CostChanges
{
    QList<rules::CostModifier> modifiers; ///< applicable and fully understood: planPayment applies them
    QList<CostAdjustment> adjustments;    ///< the cards they came from, in the same order
    QString vetoer;                       ///< first card whose change the server can't compute (auto-pay stays off)
    /// #4101: first uncomputable change from a static that names the face-down cast (`ValidSpell$
    /// Spell.isCastFaceDown`). Only that can put a face-down cast in doubt; other statics would read its hidden face.
    QString faceDownVetoer;
    /// True when @ref faceDownVetoer is the face-down spell's own static, so its name must stay hidden.
    bool faceDownVetoFromSpell = false;
    int assistIndex = -1;    ///< index in modifiers of the answered Assist share (it pays after every other change)
    bool assistOpen = false; ///< the cost stays open only because an Assist helper might still pay part of it

    /// Records a change the server can't compute. @p fromSpell marks the spell's own cost static, whose name must not
    /// leak while the spell is face down; @p namesFaceDownCast marks a static that names the face-down cast.
    void veto(const QString &name, bool fromSpell = false, bool namesFaceDownCast = false)
    {
        if (vetoer.isEmpty()) {
            vetoer = name;
        }
        if (namesFaceDownCast && faceDownVetoer.isEmpty()) {
            faceDownVetoer = name;
            faceDownVetoFromSpell = fromSpell;
        }
    }

    /// True when a change in here, applied or in doubt, comes from a static that names the face-down cast.
    bool namesFaceDownCast() const
    {
        return !faceDownVetoer.isEmpty() ||
               std::any_of(modifiers.cbegin(), modifiers.cend(), [](const rules::CostModifier &mod) {
                   return mod.validSpellSelector.namesCastMode(QStringLiteral("isCastFaceDown"));
               });
    }
};

/// Forge's zone word for one of our zone names (the name itself when Forge has none).
QString forgeZone(const QString &zone)
{
    return rules::forgeWordOrSelf(zone);
}

// The payment marked how the spell is cast: undoing it puts back what it was before.
void recordCastMode(ManaRecord &record, const CastChoice &before, CastMode mode)
{
    record.castRecorded = true;
    record.castBefore = before;
    record.recorded.mode = mode;
}

bool zoneListHas(const QString &list, const QString &zone)
{
    const QString word = forgeZone(zone);
    for (const QString &trimmed : rules::splitTrimmed(list, QLatin1Char(','))) {
        if (trimmed == QLatin1String("All") || trimmed == word) {
            return true;
        }
    }
    return false;
}

/// Whether @p counter is one the game keeps on a player for bookkeeping - the mana pool, speed, the X/storm
/// tallies, commander tax and commander damage - rather than a counter the rules put on a player (CR 122.1).
/// A count of "counters among players" must not see them.
bool isBookkeepingPlayerCounter(const Server_Player *player, const Server_Counter *counter)
{
    const int id = counter->getId();
    if (id == Server_Player::LIFE_COUNTER_ID || player->manaTypeForCounter(id) >= 0) {
        return true;
    }
    // The pool counters ManaPool does not name, the speed marker, and the commander tax/damage tallies
    // (server_player's fixed starting counters and its "Tax:"/"Cmdr dmg:" ones).
    const QString name = counter->getName().toLower();
    return name == QLatin1String("x") || name == QLatin1String("storm") || name == QLatin1String("speed") ||
           name.startsWith(QLatin1String("tax: ")) || name.startsWith(QLatin1String("cmdr dmg: "));
}

/// What a cost's "for each ..." counts see from @p controller's side: the usual board, plus the numbers of the static's
/// own source (`Count$CardPower`, `Count$CardCounters.OIL`) and how many players there are. With @p pricing (a
/// `Relative$ True` read), the spell being priced is taken out of the turn's cast history: the history already holds
/// it, but "for each other spell" means the ones cast before it.
rules::BoardView costBoard(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Player *controller,
                           const Server_Card *source,
                           const Server_Card *pricing = nullptr)
{
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    rules::BoardView board = serverrules::buildBoard(players, library, controller, source,
                                                     serverrules::anyTypeChangingStatic(players, library));
    // A player's counters also hold the game's bookkeeping (see isBookkeepingPlayerCounter): a count of
    // counters among players reads the rules counters only. playerStats has one entry per live player, in order.
    for (int i = 0; i < board.playerStats.size() && i < players.size(); ++i) {
        QMap<QString, int> counters;
        for (const Server_Counter *counter : players.at(i)->getCounters()) {
            if (!isBookkeepingPlayerCounter(players.at(i), counter)) {
                counters[rules::playerCounterKey(counter->getName())] += counter->getCount();
            }
        }
        board.playerStats[i].counters = counters;
    }
    if (source && !source->getFaceDown()) {
        const rules::CardFacts own = serverrules::factsOf(library, source, true, true);
        if (own.powerKnown) {
            board.sourcePower = own.power;
            board.sourceToughness = own.toughness;
        }
        if (own.countersKnown) {
            board.sourceCounters = own.counters;
        }
    }
    board.playerCount = static_cast<int>(players.size());
    board.opponentCount = static_cast<int>(players.size()) - 1;
    // buildBoard may already have listed the opponents (automated games); list each once.
    board.opponentIds.clear();
    for (const Server_Player *other : players) {
        if (other != controller) {
            board.opponentIds.append(other->getPlayerId());
        }
    }
    if (pricing && board.turnHistory && !pricing->getCastFromZone().isEmpty()) {
        // The spell being priced is already a cast in the history; a relative count reads the casts before it.
        auto history = std::make_shared<rules::TurnHistory>(*board.turnHistory);
        for (int i = history->casts.size() - 1; i >= 0; --i) {
            if (history->casts.at(i).casterId == controller->getPlayerId()) {
                history->casts.removeAt(i);
                break;
            }
        }
        board.turnHistory = history;
    }
    // REDUCECOST-X: `Count$YourLifeTotal` / `Count$YourStartingLife` (and the CheckSVar$ that compares them).
    if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount();
    }
    board.startingLife = game->getStartingLifeTotal();
    // The facts only a running game knows, from the controller's side, as the effect board reads them
    // (effect_support.cpp): `Count$StartingPlayer`, `Count$YourTurns`, `Count$InOwnMainPhase` and `Count$Night`
    // (#2296).
    const int starting = game->getStartingPlayer();
    if (starting >= 0) {
        board.startingPlayer = starting == controller->getPlayerId();
    }
    board.yourTurns = game->turn().getTurnsTaken(controller->getPlayerId());
    board.inOwnMainPhase = game->turn().getActivePlayer() == controller->getPlayerId() &&
                           TurnService::isMainPhase(game->turn().getActivePhase());
    board.isNight = game->getDayTime() == Server_Game::DayTime::Night;
    // A hand is hidden from everyone but its owner: the caster's own cards are listed so a typed condition such as
    // `IsPresent$ Land.YouOwn | PresentZone$ Hand` can be matched (the selector itself keeps to your own hand).
    if (const Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND, nullptr)) {
        QList<rules::CardFacts> handFacts;
        for (const Server_Card *card : hand->getCards()) {
            if (card->getFaceDown() || card->getDestroyOnZoneChange()) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(library, card, true, card == source, false, source);
            facts.ownerKnown = true; // a hand belongs to its owner
            facts.youOwn = true;
            handFacts.append(facts);
        }
        board.yourHand = handFacts;
    }
    return board;
}

/// How often @p commander has been cast from the command zone before the cast being priced, read from @p owner's tax
/// counter; unset when that counter is gone.
std::optional<int>
earlierCommanderCasts(const Server_Player *owner, const Server_Card *commander, const Server_Card *spell)
{
    // Moving to the stack already raised the counter; the cast info keeps what was owed before.
    if (commander == spell && spell->getCastFromZone() == QLatin1String(ZoneNames::COMMAND)) {
        return spell->getCastTaxOwed() / Server_Player::COMMANDER_TAX_PER_CAST;
    }
    const Server_Counter *tax = owner->getCounters().value(owner->getCommanderTaxCounterId(commander), nullptr);
    if (!tax) {
        return std::nullopt;
    }
    return tax->getCount() / Server_Player::COMMANDER_TAX_PER_CAST;
}

/// CostModifier::Tally: the counts a BoardView doesn't carry. Unset when one can't be known.
std::optional<int> costTally(const rules::CostModifier &mod,
                             Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const rules::BoardView &board,
                             const Server_Player *controller,
                             const Server_Card *source,
                             const Server_Card *spell)
{
    int total = 0;
    if (mod.tally == rules::CostModifier::Tally::CommanderCasts) {
        for (const Server_Player *player : serverrules::livePlayers(game)) {
            if (player->ownsCommander(spell)) {
                return earlierCommanderCasts(player, spell, spell);
            }
        }
        return 0; // not a commander: it was never cast from a command zone as one
    }
    if (mod.tally == rules::CostModifier::Tally::TotalCommanderCasts) {
        for (const Server_Card *commander : controller->getCommanders()) {
            const std::optional<int> casts = earlierCommanderCasts(controller, commander, spell);
            if (!casts) {
                return std::nullopt;
            }
            total += *casts;
        }
        return total;
    }
    if (mod.tally == rules::CostModifier::Tally::OpponentsAttacked) {
        const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
        if (!history) {
            return std::nullopt;
        }
        int count = 0;
        const auto byDefender = history->attackedOpponentsByPlayer.value(controller->getPlayerId());
        for (auto it = byDefender.cbegin(); it != byDefender.cend(); ++it) {
            if (it.key() != controller->getPlayerId() && !it.value().isEmpty()) {
                ++count;
            }
        }
        return count;
    }
    if (mod.tally == rules::CostModifier::Tally::TargetedObjects ||
        mod.tally == rules::CostModifier::Tally::TargetedObjectsDistinct) {
        // `controller` is the caster here (these tallies need Relative$). With no arrow drawn the count isn't known
        // yet: unset, so the price is left to the payer until targets are chosen.
        QSet<const Server_ArrowTarget *> distinct;
        int arrows = 0;
        for (const Server_Arrow *arrow : controller->getArrows()) {
            const Server_Card *start = arrow->getStartCard();
            if (!start || (start != spell && start->getOfferedTriggerSource() != spell)) {
                continue;
            }
            ++arrows;
            if (mod.tallyFiltered) {
                // Only a permanent or card that matches the selector counts; a player or anything unreadable
                // leaves the price to the payer.
                const Server_Card *target = dynamic_cast<const Server_Card *>(arrow->getTargetItem());
                if (!target) {
                    continue;
                }
                // The battlefield zone's player is the permanent's controller; the owner is the card's own owner id.
                // A card in any other zone is not controlled by anyone and is off the battlefield.
                const Server_CardZone *targetZone = target->getZone();
                const bool onBattlefield = targetZone && targetZone->getName() == QLatin1String(ZoneNames::TABLE);
                const bool youControl = onBattlefield && targetZone->getPlayer() == controller;
                rules::CardFacts facts =
                    serverrules::factsOf(library, target, youControl, target == source, false, source);
                facts.offBattlefield = !onBattlefield;
                const int ownerId = target->getOwnerPlayerId();
                if (ownerId >= 0) {
                    facts.ownerKnown = true;
                    facts.ownerId = ownerId;
                    facts.youOwn = ownerId == controller->getPlayerId();
                }
                const rules::Match match = mod.tallySelector.matches(facts);
                if (match == rules::Match::Unknown) {
                    return std::nullopt;
                }
                if (match != rules::Match::Yes) {
                    continue;
                }
            }
            distinct.insert(arrow->getTargetItem());
        }
        if (arrows == 0) {
            return std::nullopt;
        }
        const int count = mod.tally == rules::CostModifier::Tally::TargetedObjects ? arrows : int(distinct.size());
        return count + mod.tallyOffset;
    }
    if (mod.tally == rules::CostModifier::Tally::SharedTypesExiled) {
        // Cemetery Prowler: the card types the spell shares with the cards exiled with the source. A card with no
        // readable types, or a face-down one, can't be compared, so the price stays manual.
        static const QSet<QString> coreTypes = {"Artifact", "Battle",  "Creature", "Enchantment",
                                                "Instant",  "Kindred", "Land",     "Planeswalker",
                                                "Sorcery",  "Tribal",  "Dungeon"};
        const rules::CardFacts own = serverrules::factsOf(library, spell, true, false, false, source);
        // A type-changing static leaves printed types unreliable, so that too is priced by hand.
        if (!own.typesKnown || spell->getFaceDown() ||
            serverrules::anyTypeChangingStatic(serverrules::livePlayers(game), library)) {
            return std::nullopt;
        }
        QSet<QString> exiledTypes;
        const auto exiled = serverrules::exiledWithHost(game, library, source);
        if (!exiled) {
            return std::nullopt;
        }
        for (const Server_Card *card : *exiled) {
            const rules::CardFacts facts = serverrules::factsOf(library, card, true, false, false, source);
            if (!facts.typesKnown || card->getFaceDown()) {
                return std::nullopt;
            }
            for (const QString &word : facts.types) {
                if (coreTypes.contains(word)) {
                    exiledTypes.insert(word == QLatin1String("Tribal") ? QStringLiteral("Kindred") : word);
                }
            }
        }
        QSet<QString> ownTypes; // each type counts once; Tribal is Kindred's old name
        for (const QString &word : own.types) {
            if (coreTypes.contains(word)) {
                ownTypes.insert(word == QLatin1String("Tribal") ? QStringLiteral("Kindred") : word);
            }
        }
        total += static_cast<int>(ownTypes.intersect(exiledTypes).size());
        return total;
    }
    bool unknown = false;
    auto count = [&](const rules::CardFacts &facts) {
        const rules::Match match = mod.tallySelector.matches(facts);
        total += match == rules::Match::Yes ? 1 : 0;
        unknown = unknown || match == rules::Match::Unknown;
    };
    for (const QString &name : mod.tallyZones) {
        if (name == QLatin1String("Battlefield")) {
            for (const rules::CardFacts &facts : board.battlefield) {
                count(facts);
            }
            continue;
        }
        const QString zoneName = rules::serverZoneOfForgeWordOr(name, ZoneNames::GRAVE);
        for (const Server_Player *player : serverrules::livePlayers(game)) {
            // The selector for a hand names only your own cards; nobody else's hand is looked at.
            const Server_CardZone *zone = player->getZones().value(zoneName);
            if (!zone || ((zoneName == ZoneNames::HAND || zoneName == ZoneNames::DECK) && player != controller)) {
                continue;
            }
            for (const Server_Card *card : zone->getCards()) {
                // A face-down exiled card has no characteristics; the spell being priced is on its way out of the zone.
                if (card == spell || card->getFaceDown() || card->getDestroyOnZoneChange()) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, player == controller, card == source, false, source);
                facts.ownerKnown = true; // these zones belong to the owner
                facts.youOwn = player == controller;
                count(facts);
            }
        }
    }
    if (unknown) {
        return std::nullopt;
    }
    return total;
}

/// How a cost is being paid, for the shared `Spell.<cast mode>` filter: which optional or alternative costs are
/// running. Small on purpose: it is passed down the pricing chain (a full SpellAbilityFacts copy there would grow
/// every frame near the stack limit). A mode not listed is a plain No only when @ref known.
struct CastFacts
{
    bool known = false;
    QSet<QString> modes;
    QSet<QString> unclear;
    QList<const Server_Card *> castSources; ///< the cards whose play permission the cast used (MayPlaySource)
    QString turnUpKeyword;                  ///< turning a permanent face up: "Morph", "Disguise" or "Cloak"
    /// The kicker choice of this payment (`Command_PayCost::kicks`): the card records it only once the cost is
    /// paid, so the price of the cast reads it from the request. kicksKnown is false when the payer did not say.
    bool kicksKnown = false;
    int kicks = 0;
    bool alternativeCost =
        false; ///< the cast pays an alternative cost (a Sneak cast at declare blockers needs no flash)
    /// CAST-OPTION: the payer chose from the card's cast-option list (including the normal cost), so the printed
    /// Flashback/Escape costs it did not pick no longer make the price uncertain.
    bool castOptionSelected = false;
    /// The ability being priced is an Equip keyword ability (read only when @ref known: the ability kind is then
    /// known).
    bool equipAbility = false;
    /// The mana cost whose symbols a `ForEachShard$` line counts: the spell's own, or the ability's activation cost.
    /// Unset when it isn't known.
    std::optional<rules::ManaCost> printedMana;
};

/// What is being priced: a spell, an activated ability, or a special action (turning a face-down permanent face up).
enum class PricedFor
{
    Spell,
    Ability,
    SpecialAction,
};

/// #2533: a spell whose script names no target anywhere (no `ValidTgts$`, no Enchant, Bestow or Mutate) never has one,
/// so `Spell.IsTargeting` is No for it without waiting for an arrow. False when that can't be told.
bool neverTargets(const rules::CardScriptLibrary &library, const QString &cardName)
{
    const auto found = library.find(cardName);
    if (!found) {
        return false;
    }
    const auto names = [](const rules::ScriptAbility &ability) { return rules::ManaLinkSpec(ability).hasValidTgts(); };
    for (const rules::CardFace &face : found.script->faces) {
        if (!face.copyFaceFrom.isEmpty() || std::any_of(face.abilities.cbegin(), face.abilities.cend(), names)) {
            return false;
        }
        for (const QString &keyword : face.keywords) {
            if (keyword.startsWith(QLatin1String("Enchant")) || keyword.startsWith(QLatin1String("Bestow")) ||
                keyword.startsWith(QLatin1String("Mutate"))) {
                return false;
            }
        }
        for (const QString &svar : face.svars) {
            if (svar.contains(QLatin1String("ValidTgts$"))) {
                return false;
            }
        }
    }
    return true;
}

/// One cost static of @p source (on @p sourceZone, controlled by @p controller) looked at for @p spell cast by
/// @p caster. Adds to @p out: applied when it applies and is plain, vetoes when it might apply but can't be
/// computed (condition, amount counted at cast time, selector the server can't answer), nothing otherwise.
void considerCostStatic(CostChanges &out,
                        Server_Game *game,
                        PricedFor pricedFor,
                        const rules::CardScriptLibrary &library,
                        const rules::ScriptAbility &s,
                        const rules::CardFace &sourceFace,
                        const Server_Card *source,
                        const char *sourceZone,
                        const Server_Player *controller,
                        const Server_Card *spell,
                        const Server_Player *caster,
                        bool fromEffect = false,
                        std::optional<int> chosenNumber = std::nullopt,
                        const CastFacts &castFacts = {},
                        const QList<int> *rememberedPlayers = nullptr,
                        const QList<const Server_Card *> *rememberedCards = nullptr)
{
    if (s.kind != QLatin1String("Mode")) {
        return;
    }
    const bool forAbility = pricedFor == PricedFor::Ability;
    const bool forSpecialAction = pricedFor == PricedFor::SpecialAction;
    if (forSpecialAction && !rules::CostModifier::isCostModifier(s)) {
        return; // SetCost and OptionalCost price spells and abilities, never a special action
    }
    bool namesFaceDownCast = false;
    auto veto = [&] { out.veto(source->getName(), source == spell, namesFaceDownCast); };
    if (s.api == QLatin1String("SetCost")) {
        if (forAbility && rules::ManaLinkSpec(s).type().trimmed() == QLatin1String("Spell")) {
            return; // a minimum for spells (Trinisphere) never touches an activated ability
        }
        const rules::CostModifier mod = rules::CostModifier::parseSetCost(s, sourceFace.svars);
        if (!mod.isSupported()) {
            veto();
            return;
        }
        if (forSpecialAction || !rules::LineFilters::staticWorksIn(s, sourceFace.types, forgeZone(sourceZone))) {
            return;
        }
        if (!mod.pricesSpells() || mod.activator == rules::CostModifier::Activator::Other) {
            veto();
            return;
        }
        using Act = rules::CostModifier::Activator;
        if (mod.activator == Act::You && controller != caster) {
            return;
        }
        if (mod.activator == Act::Opponent && controller == caster) {
            return;
        }
        const bool casterIsActive = caster && caster->getPlayerId() == game->turn().getActivePlayer();
        if ((mod.activator == Act::YouActive && (controller != caster || !casterIsActive)) ||
            (mod.activator == Act::Active && !casterIsActive) || (mod.activator == Act::NotActive && casterIsActive)) {
            return;
        }
        // ValidCard$ names the spells floored: matched against the spell being cast, not the static's source.
        const rules::CardFacts spellFacts =
            serverrules::factsOf(library, spell, controller == caster, spell == source, false, source);
        switch (mod.validCard.matches(spellFacts)) {
            case rules::Match::No:
                return;
            case rules::Match::Unknown:
                veto();
                return;
            case rules::Match::Yes:
                break;
        }
        // IsPresent$ / PresentZone$ / PresentCompare$ (Trinisphere: this permanent untapped), measured from the
        // static's own side of the table.
        if (mod.condition.conditional) {
            const rules::BoardView board = costBoard(game, library, controller, source, nullptr);
            const rules::Match holds = mod.condition.evaluate(mod.condition.measure(board, sourceFace.svars));
            if (holds == rules::Match::No) {
                return;
            }
            if (holds == rules::Match::Unknown) {
                veto();
                return;
            }
        }
        out.modifiers.append(mod);
        out.adjustments.append({source->getId(), source->getName(), true});
        return;
    }
    if (s.api == QLatin1String("OptionalCost")) {
        // STATIC-OPTIONAL-COST: "you may pay N life; <colour> costs {C} less if you did" (Defiler cycle). Whether the
        // life is paid is the payer's choice, so a spell the static covers is not priced automatically.
        // Its own EffectZone (default the battlefield); a spell's own "additional cost" static (ValidCard$ Card.Self)
        // works from the stack and the hand, so without an EffectZone it counts as `EffectZone$ All`.
        const QString optionalZone = rules::ManaLinkSpec(s).hasEffectZone()
                                         ? rules::ManaLinkSpec(s).effectZone().trimmed()
                                     : rules::ManaLinkSpec(s).validCard().trimmed() == QLatin1String("Card.Self")
                                         ? QStringLiteral("All")
                                         : QStringLiteral("Battlefield");
        if (forAbility || controller != caster || !zoneListHas(optionalZone, sourceZone)) {
            return;
        }
        const rules::ValidSelector covered = rules::ValidSelector::parse(rules::ManaLinkSpec(s).validCard().trimmed());
        const rules::CardFacts facts = serverrules::factsOf(library, spell, true, spell == source, false, source);
        if (!covered.isSupported() || covered.matches(facts) != rules::Match::No) {
            veto();
        }
        return;
    }
    if (!rules::CostModifier::isCostModifier(s)) {
        return;
    }
    // COST-EFFECT: an effect's static works wherever its host card is; the zone line (if any) is Forge's effect object.
    if (!fromEffect && !rules::LineFilters::staticWorksIn(s, sourceFace.types, forgeZone(sourceZone))) {
        return;
    }
    rules::CostModifier mod = rules::CostModifier::parse(s, sourceFace.svars);
    namesFaceDownCast = castFacts.modes.contains(QStringLiteral("isCastFaceDown")) &&
                        mod.validSpellSelector.namesCastMode(QStringLiteral("isCastFaceDown"));
    // A special action (turning a morph face up) is neither a spell nor an ability: only a static that names it prices
    // it, and that static never touches a spell's or an ability's cost.
    if (forSpecialAction != (mod.applies == rules::CostModifier::Applies::SpecialAction)) {
        return;
    }
    if (forSpecialAction && mod.applies == rules::CostModifier::Applies::SpecialAction) {
        const bool foretellStatic = mod.specialActionKind == rules::CostModifier::SpecialActionKind::Foretell;
        const bool morphUpStatic = mod.specialActionKind == rules::CostModifier::SpecialActionKind::MorphUp;
        if (mod.specialActionKind == rules::CostModifier::SpecialActionKind::Plot) {
            return; // plotting is priced where the card is plotted (server_player.cpp)
        }
        if (foretellStatic && !castFacts.turnUpKeyword.isEmpty()) {
            return;
        }
        if (morphUpStatic && castFacts.turnUpKeyword != QLatin1String("Morph")) {
            return;
        }
    }
    // COST-S1: a static prices spells or activated abilities; the one being priced decides which it is.
    if (mod.applies == (forAbility ? rules::CostModifier::Applies::Spell : rules::CostModifier::Applies::Ability)) {
        return;
    }
    // Drought: a cost without a symbol of that colour isn't touched.
    if (!mod.forEachShard.isEmpty() && castFacts.printedMana &&
        std::none_of(castFacts.printedMana->shards.cbegin(), castFacts.printedMana->shards.cend(),
                     [&](const rules::ManaShard &shard) { return shard.colors.contains(mod.forEachShard); })) {
        return;
    }
    // Activator$: a line about another player's spells touches nothing here, whether or not the rest can be read.
    using Activator = rules::CostModifier::Activator;
    const bool casterIsActive = caster && caster->getPlayerId() == game->turn().getActivePlayer();
    if ((mod.activator == Activator::You && controller != caster) ||
        (mod.activator == Activator::Opponent && controller == caster) ||
        // You.Active / Player.Active / Player.!Active: the caster's turn decides.
        (mod.activator == Activator::YouActive && (controller != caster || !casterIsActive)) ||
        (mod.activator == Activator::Active && !casterIsActive) ||
        (mod.activator == Activator::NotActive && casterIsActive)) {
        return;
    }
    if (forAbility && !mod.validSpell.isEmpty()) {
        // `ValidSpell$ Activated.Equip`: a static whose `ValidCard$` rules this ability's card out (`Card.Self` on
        // another permanent) prices nothing. Otherwise the filter is judged when the priced ability's kind is known
        // and the filter names only the kind read here (Equip); any other form vetoes automatic pricing.
        const rules::CardFacts abilityCard =
            serverrules::factsOf(library, spell, controller == caster, spell == source, false, source);
        if (!mod.validCard.isSupported() || mod.validCard.matches(abilityCard) == rules::Match::No) {
            if (!mod.validCard.isSupported()) {
                veto();
            }
            return;
        }
        const QSet<QString> kinds = mod.validSpellSelector.namedActivatedKinds();
        const bool readable = castFacts.known && mod.validSpellSelector.isSupported() &&
                              mod.validSpellSelector.namesActivated() && !mod.validSpellSelector.namesSpell() &&
                              !mod.validSpellSelector.namesSpecialAction() &&
                              std::all_of(kinds.cbegin(), kinds.cend(),
                                          [](const QString &kind) { return kind == QLatin1String("Equip"); });
        if (!readable) {
            veto();
            return;
        }
        rules::SpellAbilityFacts saFacts;
        saFacts.isActivatedAbility = true;
        saFacts.isEquipAbility = castFacts.equipAbility;
        const rules::Match held = mod.validSpellSelector.matches(saFacts);
        if (held == rules::Match::No) {
            return;
        }
        if (held == rules::Match::Unknown) {
            veto();
            return;
        }
    }
    if (!mod.affectedZone.isEmpty()) {
        // Compare with the zone the priced spell or ability's card is actually in: an ability can be activated
        // from a graveyard or another zone, not only from the battlefield.
        const Server_CardZone *pricedZone = spell ? spell->getZone() : nullptr;
        const QString pricedZoneName =
            pricedZone ? pricedZone->getName()
                       : QString::fromLatin1(forAbility || forSpecialAction ? ZoneNames::TABLE : ZoneNames::STACK);
        // `Spell.MayPlaySource`: `AffectedZone$` names where the spell was cast from, not the stack it is paid on.
        const bool fromPermittedZone = !forAbility && spell && mod.validSpell == QLatin1String("Spell.MayPlaySource") &&
                                       !spell->getCastFromZone().isEmpty() &&
                                       zoneListHas(mod.affectedZone, spell->getCastFromZone());
        if (!zoneListHas(mod.affectedZone, pricedZoneName) && !fromPermittedZone) {
            return;
        }
    }
    if (mod.activator == rules::CostModifier::Activator::Remembered) {
        // `Activator$ Player.IsRemembered`: the caster must be a player the hosting effect remembers. A static with
        // no effect behind it has no remembered players to read, so it can't be judged.
        if (!rememberedPlayers) {
            veto();
            return;
        }
        if (!caster || !rememberedPlayers->contains(caster->getPlayerId())) {
            return;
        }
    }
    if (mod.activator == rules::CostModifier::Activator::EnchantedBy) {
        // `Activator$ Player.EnchantedBy`: the caster is the player the source Aura is attached to.
        if (!caster || source->getEnchantedPlayerId() != caster->getPlayerId()) {
            return;
        }
    }
    rules::CardFacts facts = serverrules::factsOf(library, spell, controller == caster, spell == source, false, source);
    // CR 109.2: a card whose own ability is priced from hand or graveyard (Cycling, Unearth) is not on the battlefield,
    // so "creatures" or "Equipment" does not include it (Heartstone). A static that names the zone (`AffectedZone$`,
    // judged above, or `Creature.YouOwn+inZoneGraveyard`, Embalmer's Tools) or says "cards" (`Card...`) does.
    if (forAbility && !spell->isOfferedAbility() && spell->getZone() &&
        spell->getZone()->getName() != QLatin1String(ZoneNames::TABLE) &&
        spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
        facts.offBattlefield = true;
        facts.ownerKnown = true; // it is in its owner's zone
        facts.youOwn = spell->getZone()->getPlayer() == controller;
        const QStringList alternatives = mod.validCardText.split(QLatin1Char(','), Qt::SkipEmptyParts);
        const bool permanentsOnly =
            !alternatives.isEmpty() &&
            std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &alternative) {
                return alternative.section(QLatin1Char('.'), 0, 0).trimmed() != QLatin1String("Card") &&
                       !alternative.contains(QLatin1String("inZone"));
            });
        if (permanentsOnly && mod.affectedZone.isEmpty()) {
            return;
        }
    }
    if (rememberedCards) {
        // `Card.IsRemembered` (an Effect's static): the spell is one of the cards the effect remembers.
        facts.rememberedKnown = true;
        facts.isRemembered = rememberedCards->contains(spell);
    }
    // A commander's owner is tracked, so `Card.IsCommander+YouOwn` can be answered.
    for (const Server_Player *owner : serverrules::livePlayers(game)) {
        if (owner->ownsCommander(spell)) {
            facts.ownerKnown = true;
            facts.youOwn = owner == controller;
        }
    }
    switch (mod.validCard.matches(facts)) {
        case rules::Match::No:
            return;
        case rules::Match::Unknown:
            veto();
            return;
        case rules::Match::Yes:
            break;
    }
    std::optional<rules::BoardView> board;
    const Server_Player *boardOwner = mod.relative ? caster : controller;
    auto boardNow = [&]() -> const rules::BoardView & {
        if (!board) {
            board = costBoard(game, library, boardOwner, source, mod.relative ? spell : nullptr);
            board->chosenNumber = chosenNumber; // an effect's `SetChosenNumber$`, read as `Count$ChosenNumber`
        }
        return *board;
    };
    // COST-COND: IsPresent$ / CheckSVar$ / Condition$ are measured now, from the static's own side of the table.
    if (mod.condition.conditional) {
        const rules::Match holds = mod.condition.evaluate(mod.condition.measure(boardNow(), sourceFace.svars));
        if (holds == rules::Match::No) {
            return;
        }
        if (holds == rules::Match::Unknown) {
            veto();
            return;
        }
    }
    // The line may be about this cost, and some of it can't be read. An ability never gets here with a `ValidSpell$`
    // union (vetoed above), so only a spell reads its spell half.
    if (!mod.pricesSpells() || mod.activator == Activator::Other) {
        veto();
        return;
    }
    if (!forAbility && !mod.validSpell.isEmpty() && mod.validSpell != QLatin1String("Spell")) {
        // The shared spell/ability filter on the spell being priced. Its chosen targets come from the arrows drawn
        // for it, the same source the ValidTarget$ block below reads; with none drawn they are not chosen yet, so
        // `Spell.IsTargeting` answers Unknown and vetoes automatic pricing rather than guessing. X is not read here.
        rules::SpellAbilityFacts saFacts;
        saFacts.isSpell = !forSpecialAction;
        saFacts.isSpecialAction = forSpecialAction;
        saFacts.isTurnFaceUp = forSpecialAction; // the only special action priced here
        saFacts.turnUpKeyword = castFacts.turnUpKeyword;
        saFacts.spell = facts;
        if (castFacts.kicksKnown) {
            // `Spell.Kicked` (Vine Gecko): the kicker choice of this payment, which the card has not recorded yet.
            saFacts.spell.kickedKnown = true;
            saFacts.spell.kicked = castFacts.kicks > 0;
            saFacts.spell.timesKicked = castFacts.kicks;
        }
        saFacts.castModesKnown = castFacts.known;
        saFacts.castModes = castFacts.modes;
        saFacts.castModesUnclear = castFacts.unclear;
        if (castFacts.castSources.contains(source)) {
            // `Spell.MayPlaySource`: cast through this source's own permission. One of several is not certain.
            (castFacts.castSources.size() == 1 ? saFacts.castModes : saFacts.castModesUnclear)
                .insert(QStringLiteral("MayPlaySource"));
        }
        for (const Server_Arrow *arrow : caster->getArrows()) {
            const Server_Card *start = arrow->getStartCard();
            if (!start || (start != spell && start->getOfferedTriggerSource() != spell)) {
                continue;
            }
            saFacts.targetsKnown = true;
            const auto *target = dynamic_cast<const Server_Card *>(arrow->getTargetItem());
            if (!target) {
                continue; // a player target: a card selector never matches it
            }
            const Server_AbstractPlayer *owner = target->getZone() ? target->getZone()->getPlayer() : nullptr;
            saFacts.targets.append(
                serverrules::factsOf(library, target, owner == controller, target == source, false, source));
        }
        saFacts.targetsKnown =
            saFacts.targetsKnown || (!spell->getFaceDown() && neverTargets(library, spell->getName()));
        const rules::Match held = mod.validSpellSelector.matches(saFacts);
        if (held == rules::Match::No) {
            return;
        }
        if (held == rules::Match::Unknown) {
            veto();
            return;
        }
    }
    // CS5: `OnlyFirstSpell$ True` applies only while the caster has cast no earlier matching spell this turn, counted
    // from the turn's cast history as server_cast_restrictions' numLimit does. A truncated history, a spell the
    // history doesn't hold (face down, put on the stack without being cast) or an earlier cast the selector can't judge
    // vetoes automatic pricing.
    if (mod.onlyFirstSpell) {
        const auto history = game->getTurnHistory();
        if (!history || history->castsTruncated || spell->getFaceDown() || spell->getCastFromZone().isEmpty()) {
            veto();
            return;
        }
        // The spell being priced is its card's latest cast; it passed both filters above, with its targets.
        qsizetype own = -1;
        for (qsizetype i = 0; i < history->casts.size(); ++i) {
            if (history->casts.at(i).card == spell->getSerial()) {
                own = i;
            }
        }
        int earlier = 0;
        bool unknown = false;
        for (qsizetype i = 0; i < history->casts.size(); ++i) {
            const rules::TurnCast &cast = history->casts.at(i);
            if (cast.casterId != caster->getPlayerId()) {
                continue;
            }
            if (i == own) {
                ++earlier;
                break; // a spell cast after this one, in response, is not earlier
            }
            rules::Match m = mod.validCard.matches(cast.spell.card);
            // #2533: `ValidSpell$` filters the earlier casts too (Melek: "your first instant or sorcery spell").
            if (m != rules::Match::No && !mod.validSpell.isEmpty() && mod.validSpell != QLatin1String("Spell")) {
                rules::SpellAbilityFacts earlierFacts;
                earlierFacts.isSpell = true;
                earlierFacts.spell = cast.spell.card;
                // The history keeps no targets: only a spell that can't have any is told apart, another vetoes.
                earlierFacts.targetsKnown = neverTargets(library, cast.spell.card.name);
                const rules::Match held = mod.validSpellSelector.matches(earlierFacts);
                m = held == rules::Match::Yes ? m : held;
            }
            earlier += m == rules::Match::Yes ? 1 : 0;
            unknown = unknown || m == rules::Match::Unknown;
        }
        if (unknown) {
            veto();
            return;
        }
        // The spell being priced is already in the history (it was recorded when it reached the stack): without it
        // the count can't be trusted, and with it any other match means it is not the first.
        if (earlier == 0) {
            veto();
            return;
        }
        if (earlier > 1) {
            return;
        }
    }
    // COST-COND: ValidTarget$ depends on what the spell or ability targets: read from the arrows drawn so far. With
    // none drawn the cost isn't known yet (the payer sees it change once the targets are chosen).
    if (mod.hasValidTarget) {
        bool any = false;
        bool unknown = false;
        bool seen = false;
        for (const Server_Arrow *arrow : caster->getArrows()) {
            const Server_Card *start = arrow->getStartCard();
            if (!start || (start != spell && start->getOfferedTriggerSource() != spell)) {
                continue;
            }
            seen = true;
            const Server_ArrowTarget *item = arrow->getTargetItem();
            rules::Match m = rules::Match::Unknown;
            if (const auto *card = dynamic_cast<const Server_Card *>(item)) {
                const Server_AbstractPlayer *owner = card->getZone() ? card->getZone()->getPlayer() : nullptr;
                const rules::CardFacts targetFacts =
                    serverrules::factsOf(library, card, owner == controller, card == source, false, source);
                m = mod.validTarget.matches(targetFacts);
                // `ValidTarget$Spell...`: only a spell on the stack, never a permanent with the same types.
                if (mod.validTargetSpellOnly &&
                    (!card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::STACK))) {
                    m = rules::Match::No;
                }
            } else if (const auto *targetPlayer = dynamic_cast<const Server_Player *>(item)) {
                if (mod.validTargetEnchantedPlayer && source->getEnchantedPlayerId() == targetPlayer->getPlayerId()) {
                    // `ValidTarget$ Player.EnchantedBy`: the player the source Aura is attached to.
                    m = rules::Match::Yes;
                } else if (mod.validTargetController && targetPlayer == controller) {
                    // `ValidTarget$ You`: the static's controller.
                    m = rules::Match::Yes;
                } else if (!mod.validTargetEnchantedPlayer && !mod.validTargetText.contains(QLatin1String("Player")) &&
                           !mod.validTargetText.contains(QLatin1String("Any"))) {
                    m = rules::Match::No; // a card selector never matches a player
                }
            }
            any = any || m == rules::Match::Yes;
            unknown = unknown || m == rules::Match::Unknown;
        }
        if (mod.unlessValidTarget && !seen && !spell->getFaceDown() && neverTargets(library, spell->getName())) {
            seen = true; // it will never have a target, so none that matches either
        }
        if (!any && (!seen || unknown)) {
            veto();
            return;
        }
        if (any == mod.unlessValidTarget) {
            return;
        }
    }
    if (mod.counted) {
        // A reduction or raise "for each ...": counted now, from the static's own side of the table.
        const std::optional<int> value = mod.count.evaluate(boardNow());
        if (!value) {
            veto();
            return;
        }
        mod.amount = qMax(0, *value);
        mod.counted = false;
    }
    if (mod.tally != rules::CostModifier::Tally::None) {
        const std::optional<int> value =
            costTally(mod, game, library, boardNow(), mod.relative ? caster : controller, source, spell);
        if (!value) {
            veto();
            return;
        }
        mod.amount = qMax(0, *value) * mod.tallyTimes;
    }
    out.modifiers.append(mod);
    out.adjustments.append({source->getId(), source->getName(), mod.kind == rules::CostModifier::Kind::Raise});
}

/// The cost changes from @p spell's own statics and from every face-up card on a battlefield or in a command
/// zone, plus the first card with a cost keyword or a change the server can't compute (decision 7: detect what
/// we can't compute, compute what is plain). For a special action only the statics that name it count: the card's
/// own keywords and statics are its hidden face's, so they are not read and @p spellFace is unused.
CostChanges costChanges(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *spell,
                        const Server_Player *caster,
                        const rules::CardFace &spellFace,
                        bool optionalCostsChosen = false,
                        PricedFor pricedFor = PricedFor::Spell,
                        const CastFacts &howCast = {},
                        int assistAmount = -1)
{
    CostChanges out;
    const bool forAbility = pricedFor == PricedFor::Ability;
    const bool forSpell = pricedFor == PricedFor::Spell;
    CastFacts castFacts = howCast;
    if (forSpell) {
        castFacts.printedMana = rules::ManaCost::parse(spellFace.manaCost);
    }
    QStringList keywords = forSpell ? spellFace.keywords : QStringList();
    // CAST-AFFINITY: plus what this spell has for having been cast through a play permission (CR 702.41b: cumulative).
    if (forSpell) {
        for (const serverrules::CastKeyword &cast : game->getPlayBook().allCastKeywords()) {
            if (cast.card == spell && cast.playerId == caster->getPlayerId() &&
                cast.epoch == game->getTurnHistoryEpoch() && cast.zone == spell->getCastFromZone() &&
                spell->getZoneChanges() == cast.zoneChanges + 1) {
                keywords.append(cast.keyword);
            }
        }
    }
    // STACK-AFFINITY: plus the Affinity a battlefield static gives this spell while it is on the stack. Affinity or
    // Undaunted from two grantors adds up (CR 702.41b) but the granted list names each keyword once, so a repeat is
    // left to the payer.
    if (forSpell && !spell->getFaceDown()) {
        const GrantedKeywords granted = grantedStackKeywordsOf(game, library, spell);
        if (granted.unknown || granted.repeated) {
            out.veto(spell->getName(), true);
        }
        for (const QString &keyword : granted.keywords) {
            if (keyword.startsWith(QLatin1String("Affinity")) || keyword.trimmed() == QLatin1String("Undaunted")) {
                keywords.append(keyword);
            }
        }
    }
    // FLASH-FOR-A-PRICE: MayFlashCost:<n> is charged only when the cast needs flash and the keyword is what allows
    // it (another flash permission, such as an Orrery static, makes it free).
    const bool mayFlash =
        forSpell && caster &&
        serverrules::mayFlashKeywordIsUsed(game, library, caster->getPlayerId(), spell, -1, castFacts.alternativeCost);
    for (const QString &keyword : keywords) {
        bool isMayFlash = false;
        rules::CostModifier mayFlashCost = rules::CostModifier::fromMayFlashKeyword(keyword, mayFlash, &isMayFlash);
        if (isMayFlash) {
            if (!mayFlashCost.isSupported()) {
                if (mayFlash) { // a cast that doesn't use the flash permission owes nothing for it
                    out.veto(spell->getName(), true);
                }
            } else if (mayFlashCost.amount > 0) {
                out.modifiers.append(mayFlashCost);
                out.adjustments.append({spell->getId(), spell->getName(), true});
            }
            continue;
        }
        // KW-UNDAUNTED (CR 702.125): the bare keyword makes the spell cost {1} less for each opponent.
        if (keyword.trimmed() == QLatin1String("Undaunted")) {
            // CR 800.4a: a player who left the game is no longer an opponent.
            const int opponents = int(serverrules::liveOpponents(game, caster).size());
            if (opponents > 0) {
                rules::CostModifier undaunted;
                undaunted.kind = rules::CostModifier::Kind::Reduce;
                undaunted.applies = rules::CostModifier::Applies::Spell;
                undaunted.validCardText = QStringLiteral("Card.Self");
                undaunted.validCard = rules::ValidSelector::parse(undaunted.validCardText);
                undaunted.amount = opponents;
                out.modifiers.append(undaunted);
                out.adjustments.append({spell->getId(), spell->getName(), false});
            }
            continue;
        }
        // KW-AFFINITY: `Affinity:<Valid>` is a counted generic reduction of the spell's own cost, from the caster's
        // side.
        bool isAffinity = false;
        rules::CostModifier affinity = rules::CostModifier::fromAffinityKeyword(keyword, &isAffinity);
        if (isAffinity && affinity.isSupported()) {
            const QList<Server_Player *> players = serverrules::livePlayers(game);
            const std::shared_ptr<const rules::BoardView> board = serverrules::buildBoardShared(
                players, library, caster, spell, serverrules::anyTypeChangingStatic(players, library));
            const std::optional<int> value = affinity.count.evaluate(*board);
            if (value) {
                affinity.amount = qMax(0, *value);
                affinity.counted = false;
                if (affinity.amount > 0) {
                    out.modifiers.append(affinity);
                    out.adjustments.append({spell->getId(), spell->getName(), false});
                }
                continue;
            }
        }
        if (forSpell && keyword.trimmed() == QLatin1String("Assist")) {
            // KW-ASSIST: once the caster and the helper have answered, the helper's share is a generic reduction.
            // Before that the cost is open, unless nobody else has mana to give.
            if (assistAmount > 0) {
                rules::CostModifier assist;
                assist.kind = rules::CostModifier::Kind::Reduce;
                assist.applies = rules::CostModifier::Applies::Spell;
                assist.validCardText = QStringLiteral("Card.Self");
                assist.validCard = rules::ValidSelector::parse(assist.validCardText);
                assist.amount = assistAmount;
                // CR 702.132a / 601.2f: the helper pays toward the total cost, after reductions and minimums.
                assist.paysGeneric = true;
                out.assistIndex = int(out.modifiers.size());
                out.modifiers.append(assist);
                out.adjustments.append({spell->getId(), spell->getName(), false});
                continue;
            }
            bool someoneCanHelp = false;
            for (Server_Player *other : serverrules::livePlayers(game)) {
                someoneCanHelp = someoneCanHelp || (other != caster && CostPayer::poolOf(other).total() > 0);
            }
            if (assistAmount >= 0 || !someoneCanHelp) {
                continue;
            }
            out.assistOpen = true;
        }
        for (const QString &costKeyword : kCostKeywords) {
            // ALT-S3: when the payer said how many times they kick (and whether to buy back), those optional costs are
            // in the plan and no longer make the cost uncertain.
            const bool optional =
                costKeyword == QLatin1String("Kicker") || costKeyword == QLatin1String("Multikicker") ||
                costKeyword == QLatin1String("RepeatedCost") || costKeyword == QLatin1String("Squad") ||
                costKeyword == QLatin1String("Offspring") || costKeyword == QLatin1String("Buyback");
            // 17b: an AlternateAdditionalCost the server reads is asked at cast and charged, so it no longer makes the
            // cost uncertain. One it can't read stays a stop (the card is manual).
            const bool readableExtraCost = costKeyword == QLatin1String("AlternateAdditionalCost") &&
                                           rules::ExtraCostChoice::forFace(spellFace).isSupported();
            const bool costFromCastOption =
                castFacts.castOptionSelected &&
                (costKeyword == QLatin1String("Flashback") || costKeyword == QLatin1String("Escape"));
            if (keyword.startsWith(costKeyword) && !(optional && optionalCostsChosen) && !readableExtraCost &&
                !costFromCastOption) {
                out.veto(spell->getName(), true);
            }
        }
    }
    // An ability's token stands for its source card: that card is what ValidCard$ is matched against.
    const Server_Card *subject =
        forAbility && spell->getOfferedTriggerSource() ? spell->getOfferedTriggerSource() : spell;
    if (forSpell) {
        for (const rules::ScriptAbility &s : spellFace.statics) {
            considerCostStatic(out, game, pricedFor, library, s, spellFace, spell, ZoneNames::STACK, caster, spell,
                               caster, false, std::nullopt, castFacts);
        }
        // ANIMATE-HAND-PERPETUAL: the self cost statics an `AnimateAll | Zone$ Hand | Duration$ Perpetual` gave this
        // card; the buff follows the card object, the line and its SVars are the animating card's.
        for (const LiveGrantedLine &granted : liveGrantedLines(game, spell, GrantedLineKind::Statics)) {
            const EndOfTurnBuff &buff = *granted.buff;
            if (buff.sourceName.isEmpty() || buff.duration.kind != serverrules::Duration::Kind::Perpetual ||
                buff.duration.card.data() != spell) {
                continue;
            }
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                if (!granted.certain) {
                    out.veto(spell->getName(), true);
                }
                continue;
            }
            const int index = lookup.script->faceIndex(buff.sourceName);
            const rules::CardFace &grantor = lookup.script->faces[index >= 0 ? index : lookup.face];
            // Lines that may be lost only leave a doubt: what they would change goes to a probe.
            CostChanges probe;
            CostChanges &target = granted.certain ? out : probe;
            for (const QString &name : granted.lines) {
                if (grantor.svars.contains(name)) {
                    considerCostStatic(target, game, pricedFor, library, rules::grantedAbilityLine(grantor, name),
                                       grantor, spell, ZoneNames::STACK, caster, spell, caster, false, std::nullopt,
                                       castFacts);
                }
            }
            if (!granted.certain) {
                out.veto(spell->getName(), true, probe.namesFaceDownCast());
            }
        }
    }
    // The loops below read the board's statics repeatedly (ability loss, cost statics and the grants they carry), so
    // share one evaluation scope across them.
    serverrules::BoardEvalScope scope(game, library);
    for (Server_Player *other : serverrules::livePlayers(game)) {
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND, ZoneNames::STACK}) {
            Server_CardZone *zone = other->getZones().value(zoneName, nullptr);
            if (!zone) {
                continue;
            }
            // STACK-COST-STATICS: a spell on the stack carries its statics too (Kaervek's Torch's `EffectZone$ Stack`
            // raise); LineFilters::staticWorksIn keeps a permanent's lines about other spells quiet there.
            for (const Server_Card *card : zone->getCards()) {
                if (card->getFaceDown() || card == spell || !serverrules::exists(card)) {
                    continue;
                }
                // A permanent that lost its abilities has no cost statics of its own any more (CR 613.1f).
                const AbilityLoss cardLoss = QLatin1String(zoneName) == QLatin1String(ZoneNames::TABLE)
                                                 ? abilityLossOf(game, library, card)
                                                 : AbilityLoss{};
                if (cardLoss.kind == AbilityLossKind::Lost) {
                    continue;
                }
                const rules::CardFace *face = serverrules::faceOf(library, card);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &s : face->statics) {
                    if (cardLoss.kind == AbilityLossKind::Unknown) {
                        // Only a line that could change this cost (a cost modifier, SetCost or OptionalCost that would
                        // apply or be in doubt) raises the doubt; a plain Continuous line (Humility, March of the
                        // Machines) changes no cost by itself.
                        CostChanges probe;
                        considerCostStatic(probe, game, pricedFor, library, s, *face, card, zoneName, other, subject,
                                           caster, false, std::nullopt, castFacts);
                        if (!probe.vetoer.isEmpty() || !probe.modifiers.isEmpty()) {
                            // No break: a later line may be the one that names the face-down cast.
                            out.veto(card->getName(), false, probe.namesFaceDownCast());
                        }
                        continue;
                    }
                    considerCostStatic(out, game, pricedFor, library, s, *face, card, zoneName, other, subject, caster,
                                       false, std::nullopt, castFacts);
                }
            }
        }
    }
    // GRANT-COST: the cost statics other permanents grant (`AddStaticAbility$ ReduceCost`/`RaiseCost`). Each is the
    // receiver's own: "Self" and "You" in the line mean the receiver and its controller, the names and SVars the
    // grantor's.
    {
        const StaticGrants grants(game, library, true);
        if (!grants.empty()) {
            for (const auto &[other, card] : serverrules::permanentsInPlay(game)) {
                if (card->getFaceDown() || card == spell) {
                    continue;
                }
                for (const GrantedStatic &entry : grants.of(card)) {
                    considerCostStatic(out, game, pricedFor, library, entry.ability, *entry.face, card,
                                       ZoneNames::TABLE, other, subject, caster, false, std::nullopt, castFacts);
                    // A special action is only put in doubt by a grant that prices special actions.
                    const rules::CostModifier parsed = rules::CostModifier::parse(entry.ability, entry.face->svars);
                    const bool relevant = pricedFor != PricedFor::SpecialAction ||
                                          parsed.applies == rules::CostModifier::Applies::SpecialAction;
                    if (entry.uncertain && relevant) {
                        out.veto(card->getName(), false,
                                 parsed.validSpellSelector.namesCastMode(QStringLiteral("isCastFaceDown")));
                    }
                }
            }
        }
    }
    // COST-EFFECT: the cost statics a running `DB$ Effect` hosts (its card is not on the battlefield). Each is read
    // from its controller's side, as a printed one is; the effect's own undo and expiry remove it.
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        if (!rules::CostModifier::isCostModifier(effect.ability) || !effect.card || !effect.face ||
            !effect.controller) {
            continue;
        }
        // A remembered card being cast is on the stack by now: it is in the second list.
        const QList<const Server_Card *> known = effect.remembered + effect.rememberedCast;
        // An Effect's own static sees its own grant as `Spell.MayPlaySource`: that grant has no source permanent.
        CastFacts effectFacts = castFacts;
        if (subject && game->getPlayBook().castThroughEffectOf(subject, effect.card)) {
            effectFacts.modes.insert(QStringLiteral("MayPlaySource"));
        }
        considerCostStatic(out, game, pricedFor, library, effect.ability, *effect.face, effect.card, ZoneNames::COMMAND,
                           effect.controller, subject, caster, true, effect.chosenNumber, effectFacts,
                           &effect.rememberedPlayers, effect.remembers ? &known : nullptr);
    }
    // CS6: the cost statics of an effect bound to a spell (`ForgetOnCast$`) price that spell only.
    if (forSpell) {
        for (const serverrules::EffectStaticSource &effect : serverrules::scopedEffectStaticSources(game, library)) {
            if (effect.scopedTo != spell || !rules::CostModifier::isCostModifier(effect.ability) || !effect.card ||
                !effect.face || !effect.controller) {
                continue;
            }
            // A remembered card being cast is on the stack by now: it is in the second list.
            const QList<const Server_Card *> known = effect.remembered + effect.rememberedCast;
            considerCostStatic(out, game, pricedFor, library, effect.ability, *effect.face, effect.card,
                               ZoneNames::COMMAND, effect.controller, subject, caster, true, effect.chosenNumber,
                               castFacts, &effect.rememberedPlayers, effect.remembers ? &known : nullptr);
        }
    }
    return out;
}

/// COST-DISCARD-EXILE: where a card discarded as a cost goes. Only "exile it instead" is applied (CR 118.11: the cost
/// is still paid); any other replacement leaves the payment by hand. A card redirecting itself to exile (madness, CR
/// 702.35a) is exiled too; with @p madness set it reports that and is not blocked.
bool discardCostBlocked(Server_Game *game,
                        Server_Player *player,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *card,
                        bool &toExile,
                        bool *madness = nullptr)
{
    toExile = false;
    if (madness) {
        *madness = false;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    Server_Card *mutableCard = const_cast<Server_Card *>(card);
    effectsupport::AutomatedMoveOptions moveOptions;
    moveOptions.forCost = true; // the discard is a cost
    const effectsupport::MoveVerdict verdict =
        effectsupport::automatedMove(library, players, mutableCard, player, player, QStringLiteral("Hand"),
                                     QStringLiteral("Graveyard"), moveOptions)
            .verdict;
    if (verdict.blocker) {
        return true;
    }
    if (verdict.redirector) {
        if (verdict.zone != QLatin1String(ZoneNames::EXILE)) {
            return true;
        }
        if (verdict.redirector == card) {
            if (!madness || !verdict.madness) {
                return true;
            }
            *madness = true; // B6: the discarded card has madness; it waits in exile for its owner's answer
        }
        toExile = true;
    }
    return false;
}

/// ALT-COST-PICK: the cards an alternative cost's card part may take: matching cards in the payer's hand, or matching
/// permanents the payer controls that can leave the battlefield the way the cost says. A Tap pick takes untapped
/// permanents; one that came under the payer's control this turn may pay (CR 302.6 is only about {T} costs).
/// @p spell is the card being cast: the source a filter's `Self` names (a bare `SharesColorWith`, #2289).
QList<Server_Card *> altPickCards(Server_Game *game,
                                  Server_Player *player,
                                  const rules::CardScriptLibrary &library,
                                  const rules::AltCostPick &pick,
                                  const Server_Card *spell)
{
    QList<Server_Card *> result;
    const bool fromHand = pick.kind == rules::AltCostPick::ExileFromHand || pick.kind == rules::AltCostPick::Discard ||
                          pick.kind == rules::AltCostPick::Reveal;
    const bool fromGrave = pick.kind == rules::AltCostPick::ExileFromGrave;
    const bool fromTable = !fromHand && !fromGrave;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const auto gather = [&](const char *zoneName, bool tableZone) {
        Server_CardZone *zone = player->getZones().value(zoneName, nullptr);
        if (!zone) {
            return;
        }
        for (Server_Card *card : zone->getCards()) {
            if (tableZone && !serverrules::exists(card)) {
                continue; // PHASING: a phased-out permanent can't be sacrificed
            }
            if (pick.kind == rules::AltCostPick::Tap && card->getTapped()) {
                continue;
            }
            // CR 602.2 / `Other`: an ability's own permanent is the source, so "other creature" never names it.
            const Server_Card *abilityHost = spell ? spell->getOfferedTriggerSource() : nullptr;
            rules::CardFacts facts =
                serverrules::factsOf(library, card, true, abilityHost && card == abilityHost, false, spell);
            facts.ownerKnown = !tableZone;
            facts.youOwn = true;
            if (!pick.accepts(facts)) {
                continue;
            }
            if (!pick.colors.isEmpty()) {
                bool all = facts.colorsKnown;
                for (const QString &color : pick.colors) {
                    all = all && facts.colors.contains(color);
                }
                if (!all) {
                    continue;
                }
            }
            if (pick.kind == rules::AltCostPick::Discard) {
                bool toExile = false;
                bool madness = false;
                if (discardCostBlocked(game, player, library, card, toExile, &madness)) {
                    continue;
                }
            }
            // A pick that leaves the battlefield checks the move; a tap, a reveal or a behold changes nothing, so
            // the permanent is taken as it is.
            if (pick.kind == rules::AltCostPick::Unattach) {
                // UNATTACH-PICK: only what is attached to the ability's own permanent can come off it.
                const Server_Card *host = spell ? spell->getOfferedTriggerSource() : nullptr;
                if (!host || card->getParentCard() != host) {
                    continue;
                }
            }
            if (tableZone && pick.kind == rules::AltCostPick::Sacrifice &&
                !serverrules::canSacrifice(card, true, player)) {
                continue; // "can't be sacrificed" (Angel of Jubilation, Assault Suit)
            }
            if (tableZone && pick.kind != rules::AltCostPick::Tap && pick.kind != rules::AltCostPick::Behold &&
                pick.kind != rules::AltCostPick::Unattach) {
                const QString to = pick.kind == rules::AltCostPick::Sacrifice ? QStringLiteral("Graveyard")
                                   : pick.exileDestination                    ? QStringLiteral("Exile")
                                                                              : QStringLiteral("Hand");
                // COST-LEAVE-EXILE: only "exile it instead" is applied to a cost; any other outcome stays by hand.
                const effectsupport::CostMoveJudgement judged = effectsupport::costMoveRefusal(
                    game, library, card, player, QStringLiteral("Battlefield"), to, true);
                if (!judged.ownerProblem.isEmpty() || judged.culprit ||
                    effectsupport::blockingReplacer(library, players, rules::ReplacementSpec::MoveEvent, card,
                                                    QStringLiteral("Battlefield"), to)) {
                    continue;
                }
            }
            result.append(card);
        }
    };
    if (pick.kind == rules::AltCostPick::Behold) {
        gather(ZoneNames::HAND, false); // a matching card in hand is one of the two kinds of thing to behold
    }
    gather(fromHand ? ZoneNames::HAND : (fromGrave ? ZoneNames::GRAVE : ZoneNames::TABLE), fromTable);
    return result;
}

/// KW-IMPROVISE (CR 702.126): @p card is an untapped artifact @p player controls, so it may be tapped to pay {1}
/// generic of a spell's cost. It adds no mana: it can never pay a coloured or {C} pip.
bool canImprovise(Server_Player *player, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card || card->getZone() != player->getZones().value(ZoneNames::TABLE, nullptr) ||
        !serverrules::onBattlefield(card) || card->getTapped() || card->getFaceDown()) {
        return false;
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    return facts.typesKnown && facts.types.contains(QStringLiteral("Artifact"));
}

/// KW-CONVOKE (CR 702.51) / KW-IMPROVISE (CR 702.126) / KW-DELVE (CR 702.66) / HAND-EXILE-DISCOUNT: which
/// object-picking payment keywords a spell has. Built once per payment by altPayKeywordsOf; the pick prompt and the
/// answer check both read it, so they can't disagree about what the spell offers.
struct AltPayKeywords
{
    bool convoke = false;
    bool improvise = false;
    bool delve = false;
    bool delvePrinted = false; ///< the Delve is the spell's own line, not one a static grants (CR 607.2a)
    bool handExile = false;
    bool any() const
    {
        return convoke || improvise || delve || handExile;
    }
};

/// The keywords of @p spell (printed, plus any a battlefield static grants it on the stack: STACK-CONVOKE, Hogaak).
/// @p handExilePick receives the hand-exile discount's card filter when that keyword is present.
AltPayKeywords altPayKeywordsOf(Server_Game *game,
                                const rules::CardScriptLibrary *library,
                                Server_Card *spell,
                                const rules::CardFace &face,
                                rules::AltCostPick &handExilePick)
{
    AltPayKeywords result;
    for (const QString &line : face.keywords) {
        static const QString handExileKeyword = QStringLiteral("HandExileDiscount:");
        if (!line.startsWith(handExileKeyword)) {
            continue;
        }
        const rules::Cost handCost =
            rules::Cost::parse(QStringLiteral("ExileFromHand<1/%1>").arg(line.mid(handExileKeyword.size())));
        QStringList why;
        result.handExile = handCost.parts.size() == 1 &&
                           rules::AltCostPick::fromAbilityCostPart(handCost.parts.first(), handExilePick, why);
    }
    const auto noteKeyword = [&](const QString &line, bool printed) {
        const QString word = line.trimmed().section(QLatin1Char(':'), 0, 0);
        result.delvePrinted = result.delvePrinted || (printed && word == QLatin1String("Delve"));
        result.convoke = result.convoke || word == QLatin1String("Convoke");
        result.improvise = result.improvise || word == QLatin1String("Improvise");
        result.delve = result.delve || word == QLatin1String("Delve");
    };
    for (const QString &line : face.keywords) {
        noteKeyword(line, true);
    }
    if (library && !spell->getFaceDown()) {
        for (const QString &granted : grantedStackKeywordsOf(game, *library, spell).keywords) {
            noteKeyword(granted, false);
        }
    }
    return result;
}

/// KW-SNEAK: the unblocked attackers @p player controls, the cards a Sneak cost may return to hand. Empty outside a
/// combat whose blocks are confirmed (before that, `unblocked` isn't settled).
QList<Server_Card *> sneakAttackers(Server_Game *game, Server_Player *player)
{
    QList<Server_Card *> result;
    const CombatState &combatState = game->getCombat();
    if (!combatState.getBlockersConfirmed()) {
        return result;
    }
    for (const CombatAttack &attack : combatState.getAttacks()) {
        if (attack.attackerPlayerId != player->getPlayerId() || attack.blocked || !attack.blockers.isEmpty()) {
            continue;
        }
        if (Server_Card *card = serverrules::tableCard(game, player->getPlayerId(), attack.attackerCardId)) {
            result.append(card);
        }
    }
    return result;
}

/// BEHOLD-EXILE: what can be beheld and exiled: matching cards in the payer's hand (never the spell itself) and
/// matching permanents the payer controls that can be exiled. `inHand` gets the ids of the hand ones.
QList<Server_Card *> beholdCards(Server_Game *game,
                                 Server_Player *player,
                                 const rules::CardScriptLibrary &library,
                                 const rules::BeholdExileCost &behold,
                                 const Server_Card *spell,
                                 QSet<int> &inHand)
{
    rules::AltCostPick fromHand;
    fromHand.kind = rules::AltCostPick::ExileFromHand;
    fromHand.selector = behold.selector;
    QList<Server_Card *> result = altPickCards(game, player, library, fromHand, spell);
    result.removeAll(const_cast<Server_Card *>(spell));
    for (const Server_Card *card : result) {
        inHand.insert(card->getId());
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    for (Server_Card *card : serverrules::permanentsOf(player)) {
        Server_Player *owner = nullptr;
        if (card == spell || behold.selector.matches(serverrules::factsOf(library, card, true)) != rules::Match::Yes ||
            !effectsupport::findOwner(game, card, player, owner).isEmpty() ||
            effectsupport::blockingReplacer(library, players, rules::ReplacementSpec::MoveEvent, card,
                                            QStringLiteral("Battlefield"), QStringLiteral("Exile"))) {
            continue;
        }
        result.append(card);
    }
    return result;
}

/// COST-PAID-LKI: everything a payment took with its cards, kept per kind so the one commit at the end of the payment
/// puts the facts and objects of every card moved, tapped or exiled to pay a cost on the stack item.
struct CostPaidCards
{
    QList<rules::CardFacts> sacrificed;
    QList<rules::CardFacts> discarded;
    QList<rules::CardFacts> exiled;
    QList<rules::CardFacts> returned;
    QList<rules::CardFacts> tapped;
    QList<rules::CardFacts> revealed;
    QList<RememberedObject> sacrificedObjects;
    QList<RememberedObject> discardedObjects;
    QList<RememberedObject> exiledObjects;
    QList<RememberedObject> tappedObjects;

    [[nodiscard]] int count() const
    {
        return int(sacrificed.size() + discarded.size() + exiled.size() + returned.size() + tapped.size());
    }
    [[nodiscard]] bool empty() const
    {
        return count() == 0;
    }
};

/// ALT-COST-PICK: pays the card or life part of an alternative cost with what the payer picked, and records how to undo
/// it. Every card moved or tapped is also recorded in @p paid (facts and objects per kind), whichever route paid it.
void applyAltPicks(Server_Game *game,
                   Server_Player *player,
                   const rules::CardScriptLibrary &library,
                   const rules::AltCostPick &pick,
                   const QList<int> &chosen,
                   GameEventStorage &ges,
                   ManaRecord &record,
                   QList<ServerProse> &issues,
                   CostPaidCards *paid = nullptr,
                   int abilityTokenId = -1,
                   bool exileFromTable = false)
{
    if (pick.kind == rules::AltCostPick::Unattach) {
        // UNATTACH-COST: the granting card comes off its host. Nothing moves between zones, so the attachment is
        // recorded here and put back by the undo of this payment.
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const int id : chosen) {
            Server_Card *card = table ? table->getCard(id) : nullptr;
            Server_Card *host = card ? card->getParentCard() : nullptr;
            if (!host || !host->getZone() || !host->getZone()->getPlayer() || !card->getZone() ||
                !card->getZone()->getPlayer()) {
                issues << serverProse(QStringLiteral("cost.unattach_card_gone"),
                                      QStringLiteral("the card to unattach is no longer attached"));
                gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), card ? card->getName() : QString(),
                                       QStringLiteral("Unattach"), QStringLiteral("the card is no longer attached"),
                                       QStringLiteral("pay"));
                continue;
            }
            ManaRecord::UnattachedForCost recordPart;
            recordPart.attachedPlayerId = card->getZone()->getPlayer()->getPlayerId();
            recordPart.attachedCardId = card->getId();
            recordPart.hostPlayerId = host->getZone()->getPlayer()->getPlayerId();
            recordPart.hostCardId = host->getId();
            recordPart.timestamp = card->getTimestamp();
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(card->getId());
            ResponseContainer attachRc(0);
            if (player->cmdAttachCard(cmd, attachRc, ges) != Response::RespOk) {
                issues << serverProse(QStringLiteral("cost.unattach_failed"),
                                      QStringLiteral("%1 could not be unattached"), {card->getName()});
                gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), card->getName(),
                                       QStringLiteral("Unattach"), QStringLiteral("the card could not be unattached"),
                                       QStringLiteral("pay"));
                continue;
            }
            record.unattachedForCost.append(recordPart);
            issues << serverProse(QStringLiteral("cost.unattached"), QStringLiteral("paid: %1 came off"),
                                  {card->getName()});
        }
        return;
    }
    if (pick.kind == rules::AltCostPick::Reveal || pick.kind == rules::AltCostPick::Behold) {
        // REVEAL/BEHOLD: nothing moves. A card shown from hand is revealed to everyone; a permanent is already
        // public, so choosing it shows nothing new. Nothing is recorded: there is nothing to undo.
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr);
        if (hand) {
            QList<Server_Card *> cards;
            QList<int> ids;
            for (const int id : chosen) {
                if (Server_Card *card = hand->getCard(id)) {
                    cards.append(card);
                    ids.append(id);
                }
            }
            if (!cards.isEmpty()) {
                player->revealCards(hand, cards, ids, false, -1, false, ges);
                for (const Server_Card *card : cards) {
                    issues << serverProse(QStringLiteral("cost.revealed"), QStringLiteral("revealed %1"),
                                          {card->getName()});
                    if (paid) {
                        // PAID-REVEALED: `Revealed$CardPower` reads the card shown for the cost as it was then.
                        paid->revealed.append(serverrules::factsOf(library, card, true, false));
                    }
                }
            }
        }
        return;
    }
    if (pick.kind == rules::AltCostPick::OpponentGainsLife) {
        for (const int id : chosen) {
            auto *opponent = qobject_cast<Server_Player *>(game->getPlayers().value(id, nullptr));
            if (!opponent) {
                continue;
            }
            // LIFE-GAIN-REPLACE: the opponent's gain may be replaced (+1, twice); undo takes back what really came.
            const int lifeBefore = opponent->getLifeTotal();
            mutators::changeLife(opponent, ges, pick.count);
            const int gained = opponent->getLifeTotal() - lifeBefore;
            ManaRecord::AltLifeGain gain;
            gain.playerId = opponent->getPlayerId();
            gain.amount = gained; // payable only if they can gain (checked when offered)
            record.altLifeGains.append(gain);
            issues << serverProse(QStringLiteral("cost.opponent_gained_life"), QStringLiteral("%1 gained %2 life"),
                                  {opponent->getPlayerName(), QString::number(gained)});
        }
        return;
    }
    if (pick.kind == rules::AltCostPick::Tap) {
        // ALT-COST-TAP: listed with the sources tapped for mana, so undo untaps exactly these too.
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const int id : chosen) {
            Server_Card *card = table ? table->getCard(id) : nullptr;
            if (card && mutators::setCardTapped(player, ges, card, true, true)) {
                if (paid) {
                    // The creature's facts as it was tapped, so `Tapped$CardPower` reads the power at payment.
                    paid->tapped.append(serverrules::factsOf(library, card, true, false));
                    paid->tappedObjects.append(recordObject(card)); // still on the battlefield: read live at resolve
                }
                record.tappedIds << id;
                record.tappedNames << card->getName();
                issues << serverProse(QStringLiteral("cost.tapped"), QStringLiteral("tapped %1"),
                                      {effecthandlers::nameOf(card)});
            }
        }
        return;
    }
    if (pick.kind == rules::AltCostPick::ExileFromHand || pick.kind == rules::AltCostPick::Discard ||
        pick.kind == rules::AltCostPick::ExileFromGrave) {
        const bool discard = pick.kind == rules::AltCostPick::Discard;
        const bool fromGrave = pick.kind == rules::AltCostPick::ExileFromGrave;
        Server_CardZone *hand = player->getZones().value(fromGrave ? ZoneNames::GRAVE : ZoneNames::HAND, nullptr);
        Server_CardZone *exileZone = player->getZones().value(ZoneNames::EXILE, nullptr);
        Server_CardZone *graveZone = player->getZones().value(ZoneNames::GRAVE, nullptr);
        for (const int id : chosen) {
            Server_Card *card = hand ? hand->getCard(id) : nullptr;
            bool toExile = false;
            bool madness = false;
            if (card && discard) {
                discardCostBlocked(game, player, library, card, toExile, &madness);
            }
            Server_CardZone *exile = discard && !toExile ? graveZone : exileZone;
            if (!card || !exile) {
                continue;
            }
            ManaRecord::AltExiled moved;
            moved.cardId = id;
            moved.slot = int(hand->getCards().indexOf(card));
            moved.name = serverrules::publicIdentityOf(card).name;
            moved.discarded = discard;
            moved.redirected = toExile;
            moved.fromGrave = fromGrave;
            if (paid) {
                // COST-PAID-LKI: the card as it was in the hand or graveyard, for `Discarded$CardManaCost`,
                // `Exiled$CardManaCost` and the other paid-card readers.
                rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
                (discard ? paid->discarded : paid->exiled).append(facts);
            }
            if (discard && !record.turnHistoryBefore) {
                // Undo takes the discard out of the turn's counts as well.
                record.turnHistoryBefore = game->getTurnHistory();
                record.turnHistoryEpoch = game->getTurnHistoryEpoch();
            }
            effectsupport::moveCards(ges, player, hand, {card}, exile, 0);
            if (!discard && paid) {
                // The card a cost exiled, as an object: Forge's `Defined$ Exiled` names it (the facts above are
                // for `Exiled$Card*` counts).
                if (Server_Card *gone = exile->getCard(id)) {
                    paid->exiledObjects.append(recordObject(gone));
                }
            }
            if (discard) { // exiled instead, it was still discarded
                if (Server_Card *gone = exile->getCard(id)) {
                    if (madness) { // B6: asked once the payment is recorded (Server_Player::recordPayment)
                        gone->setMadness(Server_Card::MadnessPending);
                        player->queueMadness(id);
                    }
                    game->noteDiscard(gone, player->getPlayerId());
                    if (paid) { // DR2j: the card as it is now, for RememberObjects$ Discarded
                        paid->discardedObjects.append(recordObject(gone));
                    }
                }
            }
            record.altExiled.append(moved);
            issues << serverProse(QStringLiteral("cost.card_moved"), QStringLiteral("%1 %2 from %3"),
                                  {discard ? QStringLiteral("discarded") : QStringLiteral("exiled"), moved.name,
                                   fromGrave ? QStringLiteral("graveyard") : QStringLiteral("hand")});
        }
        return;
    }
    const bool sacrifice = pick.kind == rules::AltCostPick::Sacrifice;
    const bool toExile = exileFromTable || pick.exileDestination;
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    for (const int id : chosen) {
        Server_Card *card = table ? table->getCard(id) : nullptr;
        Server_Player *owner = nullptr;
        if (!card || !effectsupport::findOwner(game, card, player, owner).isEmpty()) {
            continue;
        }
        // COST-LEAVE-EXILE (CR 118.11): a replaced move still pays the cost, so a permanent that is exiled instead of
        // leaving some other way was still sacrificed or returned.
        const bool exiledInstead =
            !toExile &&
            effectsupport::costMoveRefusal(game, library, card, player, QStringLiteral("Battlefield"),
                                           sacrifice ? QStringLiteral("Graveyard") : QStringLiteral("Hand"), true)
                    .verdict.zone == QLatin1String(ZoneNames::EXILE);
        const QString destination = toExile || exiledInstead ? QString(ZoneNames::EXILE)
                                    : sacrifice              ? QString(ZoneNames::GRAVE)
                                                             : QString(ZoneNames::HAND);
        // KW-NINJUTSU: an attacker returned as a cost leaves combat; remember whom it attacked for the card that
        // replaces it.
        if (!sacrifice && abilityTokenId >= 0 && !record.ninjaRecorded) {
            if (const CombatAttack *attack = game->getCombat().findAttack(player->getPlayerId(), card->getId())) {
                record.ninjaRecorded = true;
                record.ninjaCardId = card->getId();
                record.ninjaDefenderPlayer = attack->defenderPlayerId;
                record.ninjaDefenderCard = attack->defenderCardId;
                record.ninjaEnteredAttacking = attack->enteredAttacking;
                game->getCombat().setNinjutsuDefender(player->getPlayerId(), abilityTokenId, attack->defenderPlayerId,
                                                      attack->defenderCardId);
            }
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::LeaveBattlefield;
        step.leftBattlefield.append(
            effectsupport::snapshotCard(card, player->getPlayerId(), owner->getPlayerId(), destination, 0));
        step.leftBattlefield.last().damage = card->getDamage();
        for (Server_Card *attached : card->getAttachedCards()) {
            if (attached->getZone() && attached->getZone()->getPlayer()) {
                step.detachedAttachments.append({attached->getZone()->getPlayer()->getPlayerId(), attached->getId(),
                                                 player->getPlayerId(), card->getId(),
                                                 attached->castAs().mode == CastMode::Bestow});
            }
        }
        const rules::CardFacts sacFacts = serverrules::sacrificedFactsOf(library, card);
        const bool returned = !sacrifice && !toExile;
        if (paid) {
            (sacrifice ? paid->sacrificed : returned ? paid->returned : paid->exiled).append(sacFacts);
        }
        const QString name = card->getName();
        if (sacrifice) {
            if (!record.turnHistoryBefore) {
                record.turnHistoryBefore = game->getTurnHistory();
                record.turnHistoryEpoch = game->getTurnHistoryEpoch();
            }
            serverrules::noteSacrificeEvent(game, player, card);
            serverrules::noteSacrificeHistory(game, library, player, owner, card, &sacFacts);
        }
        effectsupport::leaveBattlefield(ges, player, owner, {card}, destination, 0);
        if (paid && sacrifice) {
            // The card as it is now: RememberObjects$ Sacrificed (DR2j).
            paid->sacrificedObjects.append(recordObject(card));
        } else if (paid && toExile) {
            // Forge's `Defined$ Exiled` for a card exiled from the battlefield to pay a cost.
            paid->exiledObjects.append(recordObject(card));
        }
        if (!step.leftBattlefield.last().wasToken) {
            step.leftBattlefield.last().movedCardId = card->getId();
        }
        record.altLeft.append(step);
        issues << serverProse(QStringLiteral("cost.permanent_paid"), QStringLiteral("%1 %2"),
                              {sacrifice                  ? QStringLiteral("sacrificed")
                               : toExile || exiledInstead ? QStringLiteral("exiled")
                                                          : QStringLiteral("returned to hand"),
                               name});
    }
}

/// KW-TEAMWORK: the power @p card has right now (pumps and counters count); false when it can't be read.
bool currentPowerOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &power)
{
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    if (!facts.powerKnown) {
        return false;
    }
    power = facts.power;
    return true;
}

/// KW-TEAMWORK: the total power of the cards of @p ids among @p cards; false when one of them has an unreadable power.
bool totalPowerOf(const rules::CardScriptLibrary &library,
                  const QList<Server_Card *> &cards,
                  const QList<int> &ids,
                  int &total)
{
    total = 0;
    for (const int id : ids) {
        int power = 0;
        bool found = false;
        for (const Server_Card *card : cards) {
            if (card->getId() == id) {
                found = true;
                if (!currentPowerOf(library, card, power)) {
                    return false;
                }
            }
        }
        if (!found) {
            return false;
        }
        total += qMax(0, power);
    }
    return true;
}

/// A card pick of a cost: the cards the payer sent (checked against @p candidates, `chosen`), or the prompt to ask
/// for them (`needed`). Returns why the picks are refused, empty when fine.
QString resolveCardPick(Server_Player *player,
                        const rules::AltCostPick &pick,
                        const QList<Server_Card *> &candidates,
                        const CostPayRequest &request,
                        const QString &cardName,
                        QList<int> &chosen,
                        CostPayResult::AltPickNeeded &needed)
{
    if (request.hasAltPicks) {
        QSet<int> seen;
        bool ok = request.altPicks.size() == pick.count;
        for (const int id : request.altPicks) {
            bool known = false;
            for (const Server_Card *candidate : candidates) {
                known = known || candidate->getId() == id;
            }
            ok = ok && known && !seen.contains(id);
            seen.insert(id);
        }
        if (!ok) {
            return QStringLiteral("alt-cost: the chosen cards can't pay %1").arg(pick.raw);
        }
        chosen = request.altPicks;
        return {};
    }
    needed.needed = true;
    needed.count = pick.count;
    const bool exile =
        pick.kind == rules::AltCostPick::ExileFromHand || pick.kind == rules::AltCostPick::ExileFromGrave;
    const bool discard = pick.kind == rules::AltCostPick::Discard;
    const bool tap = pick.kind == rules::AltCostPick::Tap;
    const QString verb = exile                                        ? QStringLiteral("exile")
                         : discard                                    ? QStringLiteral("discard")
                         : pick.kind == rules::AltCostPick::Reveal    ? QStringLiteral("reveal")
                         : pick.kind == rules::AltCostPick::Behold    ? QStringLiteral("behold")
                         : pick.exileDestination                      ? QStringLiteral("exile")
                         : tap                                        ? QStringLiteral("tap")
                         : pick.kind == rules::AltCostPick::Sacrifice ? QStringLiteral("sacrifice")
                                                                      : QStringLiteral("return to your hand");
    needed.text = (tap ? QStringLiteral("Choose %1 untapped permanent(s) to %2 for %3")
                       : QStringLiteral("Choose %1 card(s) to %2 for %3"))
                      .arg(pick.count)
                      .arg(verb, cardName);
    const QString zoneName = pick.kind == rules::AltCostPick::ExileFromHand    ? QString(ZoneNames::HAND)
                             : discard                                         ? QString(ZoneNames::HAND)
                             : pick.kind == rules::AltCostPick::ExileFromGrave ? QString(ZoneNames::GRAVE)
                                                                               : QString(ZoneNames::TABLE);
    for (const Server_Card *candidate : candidates) {
        // Behold takes a hand card or a permanent: each option says where its card is.
        const QString eachZone = pick.kind == rules::AltCostPick::Reveal ? QString(ZoneNames::HAND)
                                 : pick.kind == rules::AltCostPick::Behold && candidate->getZone()
                                     ? candidate->getZone()->getName()
                                     : zoneName;
        needed.options.append({candidate->getId(), candidate->getName(), player->getPlayerId(), eachZone});
    }
    return {};
}

/// F4-S4: "2 G from Ancient Ziggurat pay only for creature spells". Names the mana's source, never the spell.
ServerProse restrictedLotLine(const rules::ManaLot &lot)
{
    return serverProse(QStringLiteral("restriction.lot"), QStringLiteral("%1 %2 from %3 %4 only for %5"),
                       {QString::number(lot.count), rules::ManaPool::letter(lot.type), lot.sourceName,
                        lot.count == 1 ? QStringLiteral("pays") : QStringLiteral("pay"), lot.restriction.describe()});
}

CostPayResult refusedPayment(CostPayResult result, const QString &reason)
{
    result.outcome = CostPayResult::Refused;
    result.reason = reason;
    return result;
}

/// CAST-OPTION: a supported alternative cost's condition and zone filter, for deciding whether it is possible now.
bool altOptionHolds(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const Server_Player *player,
                    const Server_Card *spell,
                    const rules::CardFace &spellFace,
                    const rules::AlternativeCostStatic &alt,
                    const QString &from)
{
    if (!alt.isSupported()) {
        return false;
    }
    if (!zoneListHas(alt.effectZone, from)) {
        return false;
    }
    const rules::CardFacts spellFacts = serverrules::factsOf(library, spell, true);
    rules::Match holds = rules::Match::Yes;
    if (!alt.validCardSelector.source.isEmpty() || !alt.saSelector.source.isEmpty()) {
        holds = alt.validCardSelector.source.isEmpty() ? rules::Match::Yes : alt.validCardSelector.matches(spellFacts);
        if (holds == rules::Match::Yes && !alt.saSelector.source.isEmpty()) {
            rules::SpellAbilityFacts saFacts;
            saFacts.isSpell = true;
            saFacts.spell = spellFacts;
            holds = alt.saSelector.matches(saFacts);
        }
    } else if (alt.prowl) {
        holds = rules::prowlHolds(*game->getTurnHistory(), spellFacts, player->getPlayerId());
    } else if (alt.freerunning) {
        holds = rules::freerunningHolds(*game->getTurnHistory(), player->getPlayerId());
    } else if (alt.surge) {
        holds = rules::surgeHolds(*game->getTurnHistory(), player->getPlayerId(), spell->getSerial(),
                                  spell->getZoneChanges());
    } else if (alt.mayhem) {
        holds = game->getTurnHistory()->wasDiscarded(spell->getSerial()) ? rules::Match::Yes : rules::Match::No;
    } else if (alt.sneak) {
        if (game->turn().getActivePhase() != combat::DECLARE_BLOCKERS_PHASE ||
            sneakAttackers(game, const_cast<Server_Player *>(player)).isEmpty()) {
            holds = rules::Match::No;
        }
    } else if (alt.condition.conditional) {
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        rules::BoardView board = serverrules::buildBoard(players, library, const_cast<Server_Player *>(player), spell,
                                                         serverrules::anyTypeChangingStatic(players, library));
        if (spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
            board.spellsCastThisGame && *board.spellsCastThisGame > 0) {
            --*board.spellsCastThisGame;
        }
        holds = alt.condition.evaluate(alt.condition.measure(board, spellFace.svars));
    }
    return holds == rules::Match::Yes;
}

QString altCostWritten(const rules::AlternativeCostStatic &alt)
{
    QStringList written;
    for (const rules::ManaShard &shard : alt.cost.mana.shards) {
        written << shard.text;
    }
    for (const rules::CostPart &part : alt.cost.parts) {
        written << part.raw;
    }
    for (const rules::AltCostPick &pick : alt.picks) {
        written << pick.raw;
    }
    return written.isEmpty() ? QStringLiteral("0") : written.join(QLatin1Char(' '));
}

QString altKeywordName(rules::AltCastSpec::Kind kind)
{
    switch (kind) {
        case rules::AltCastSpec::Flashback:
            return QStringLiteral("Flashback");
        case rules::AltCastSpec::Escape:
            return QStringLiteral("Escape");
        case rules::AltCastSpec::JumpStart:
            return QStringLiteral("JumpStart");
        case rules::AltCastSpec::Retrace:
            return QStringLiteral("Retrace");
        case rules::AltCastSpec::BeamMeUp:
            return QStringLiteral("BeamMeUp");
        default:
            return QString();
    }
}
} // namespace

namespace serverrules
{

QString castOptionKindName(CastOptionKind kind)
{
    switch (kind) {
        case CastOptionKind::Normal:
            return QStringLiteral("normal");
        case CastOptionKind::Alternative:
            return QStringLiteral("alternative");
        case CastOptionKind::GrantedAlternative:
            return QStringLiteral("granted-alternative");
        case CastOptionKind::GraveyardKeyword:
            return QStringLiteral("graveyard-keyword");
        case CastOptionKind::Permission:
            return QStringLiteral("permission");
    }
    return QString();
}

QList<CastOption> castOptionsFor(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Player *caster,
                                 const Server_Card *card,
                                 const QString &zoneIn)
{
    QList<CastOption> options;
    if (!game || !game->getAutomateCardEffects() || !caster || !card || card->getFaceDown() ||
        card->isOfferedAbility() || card->isOfferedTrigger()) {
        return options;
    }
    QString from = zoneIn;
    if (from.isEmpty() && card->getZone()) {
        from = card->getZone()->getName();
    }
    if (from == QLatin1String(ZoneNames::STACK) && !card->getCastFromZone().isEmpty()) {
        from = card->getCastFromZone();
    }
    if (from == QLatin1String(ZoneNames::STACK)) {
        from = QLatin1String(ZoneNames::HAND);
    }
    const serverrules::FaceChoice chosenFace = serverrules::chooseFace(library, card);
    if (!chosenFace || !chosenFace.script) {
        return options;
    }
    const rules::CardFace &face = chosenFace.script->faces[chosenFace.face];
    const bool onBackFace = chosenFace.face > 0 && chosenFace.script->faces.size() > 1 &&
                            chosenFace.script->alternateMode == QLatin1String("DoubleFaced");
    const rules::CardFace &frontFace = chosenFace.script->faces[0];

    // Permission statics and stored grants (including hand permissions: Omniscience).
    QList<CastOption> perms = castPermissionOptions(game, library, caster, card, from);
    // A plain MayPlay permission only allows the normal cost: the normal option below already names that price.
    bool plainPermission = false;
    bool plainPermissionExiles = false;
    bool richPermission = false;
    for (const CastOption &p : perms) {
        if (p.plainPermission && p.automated && p.available) {
            plainPermission = true;
            plainPermissionExiles = plainPermissionExiles || p.exileAfter || p.exilesOnLeave;
            continue;
        }
        if (!p.priceOnly && p.automated && p.available && (p.free || !p.altMana.isEmpty() || !p.castMode.isEmpty())) {
            richPermission = true;
        }
        // Non-automated options are kept so a client sees them; choosing one is refused with its reason.
        options.append(p);
    }
    const bool fromGrave = from == QLatin1String(ZoneNames::GRAVE);

    // Printed alternative costs. On the stack a transforming card already flipped to its back face is cast only for a
    // CastFace$ Back cost (Disturb, More Than Meets the Eye), which belongs to its front face.
    const QList<rules::AlternativeCostStatic> printed =
        rules::AlternativeCostStatic::forSpell(onBackFace ? frontFace : face);
    for (int i = 0; i < printed.size(); ++i) {
        const rules::AlternativeCostStatic &alt = printed.at(i);
        if (onBackFace && !alt.castBack) {
            continue;
        }
        CastOption opt;
        opt.kind = CastOptionKind::Alternative;
        opt.key = QStringLiteral("alt:%1").arg(i);
        opt.index = i;
        opt.zone = from;
        opt.alt = alt;
        opt.costText = altCostWritten(alt);
        opt.text = QStringLiteral("Alternative cost: %1").arg(opt.costText);
        opt.automated = alt.isSupported();
        if (!alt.isSupported()) {
            opt.reason = QStringLiteral("an alternative cost the server cannot read (%1)")
                             .arg(alt.reasons.join(QStringLiteral(", ")));
        }
        opt.available = altOptionHolds(game, library, caster, card, face, alt, from);
        if (alt.harmonize) {
            opt.exilesOnLeave = true;
            opt.leaveReason = QStringLiteral("harmonize");
        }
        options.append(opt);
    }
    // Cleave (CR 702.148): a second spell line, listed after the printed alternative costs; its index keeps the
    // `alt:<n>` key listAltCosts advertises.
    if (const int cleaveIndex = onBackFace ? -1 : rules::spellAbilityIndexForCast(face, true); cleaveIndex >= 0) {
        const rules::ScriptAbility &cleaveLine = face.abilities[cleaveIndex];
        CastOption opt;
        opt.kind = CastOptionKind::Alternative;
        opt.key = QStringLiteral("cleave");
        opt.index = printed.size();
        opt.zone = from;
        opt.cleave = true;
        opt.alt.valid = true;
        opt.alt.cost = rules::Cost::forSpell(face, cleaveLine);
        const QString cost = rules::ManaLinkSpec(cleaveLine).cost().trimmed();
        const QString shown = rules::ManaLinkSpec(cleaveLine).costDesc().trimmed();
        opt.costText = cost;
        opt.text = QStringLiteral("Cleave %1").arg(shown.isEmpty() ? cost : shown);
        opt.automated = true;
        opt.available = from != QLatin1String(ZoneNames::GRAVE);
        if (!opt.available) {
            opt.reason = QStringLiteral("cleave is not cast from the graveyard");
        }
        options.append(opt);
    }

    // Alternative costs other permanents / effects grant to other spells (Fist of Suns, Rooftop Storm), plus a
    // Harmonize a Pump granted the card in the graveyard (priced like a printed one).
    QList<rules::AlternativeCostStatic> granted = grantedAltCostsFor(game, library, caster, card);
    if (fromGrave) {
        const rules::AltCastSpec grantedHarmonize =
            grantedGraveyardAltOf(game, library, card, rules::AltCastSpec::Harmonize);
        if (grantedHarmonize.kind == rules::AltCastSpec::Harmonize &&
            std::none_of(granted.cbegin(), granted.cend(),
                         [](const rules::AlternativeCostStatic &alt) { return alt.harmonize; })) {
            rules::AlternativeCostStatic alt;
            alt.valid = true;
            alt.harmonize = true;
            alt.effectZone = QStringLiteral("Graveyard");
            alt.cost = grantedHarmonize.cost;
            alt.reasons = grantedHarmonize.reasons;
            granted.append(alt);
        }
    }
    for (int i = 0; i < granted.size(); ++i) {
        const rules::AlternativeCostStatic &alt = granted.at(i);
        CastOption opt;
        opt.kind = CastOptionKind::GrantedAlternative;
        opt.key = QStringLiteral("granted-alt:%1").arg(i);
        opt.index = i;
        opt.forOtherSpells = true;
        opt.zone = from;
        opt.alt = alt;
        opt.costText = altCostWritten(alt);
        opt.text = QStringLiteral("Granted alternative cost: %1").arg(opt.costText);
        opt.automated = alt.isSupported();
        if (!alt.isSupported()) {
            opt.reason = QStringLiteral("a granted alternative cost the server cannot read (%1)")
                             .arg(alt.reasons.join(QStringLiteral(", ")));
        }
        opt.available = altOptionHolds(game, library, caster, card, face, alt, from);
        if (alt.harmonize) {
            opt.exilesOnLeave = true;
            opt.leaveReason = QStringLiteral("harmonize");
        }
        options.append(opt);
    }

    // Graveyard keyword costs: printed, then granted (Underworld Breach, a Pump giving Jump-start, ...).
    bool printedAftermath = false;
    if (fromGrave) {
        const bool printedLost = game->getAutomateCardEffects() &&
                                 abilityLossInGraveyardOf(game, library, card).kind == AbilityLossKind::Lost;
        const auto addKeywordOption = [&](const rules::AltCastSpec &spec, const QString &key, bool grantedKeyword) {
            CastOption opt;
            opt.kind = CastOptionKind::GraveyardKeyword;
            opt.key = key;
            opt.zone = from;
            opt.spec = spec;
            opt.grantedKeyword = grantedKeyword;
            opt.automated = spec.isSupported();
            if (!spec.isSupported()) {
                opt.reason = QStringLiteral("a graveyard cost the server cannot read (%1)")
                                 .arg(spec.reasons.join(QStringLiteral(", ")));
            }
            const bool keepsNormalCost =
                spec.kind == rules::AltCastSpec::JumpStart || spec.kind == rules::AltCastSpec::Retrace;
            const QString keywordName = altKeywordName(spec.kind);
            opt.text =
                QStringLiteral("%1%2 cost").arg(grantedKeyword ? QStringLiteral("Granted ") : QString(), keywordName);
            if (keepsNormalCost) {
                rules::Cost normal = rules::Cost::parse(face.manaCost);
                QStringList written;
                for (const rules::ManaShard &shard : normal.mana.shards) {
                    written << shard.text;
                }
                for (const rules::CostPart &part : normal.parts) {
                    written << part.raw;
                }
                opt.costText = (written.isEmpty() ? QStringLiteral("0") : written.join(QLatin1Char(' ')));
            } else {
                QStringList written;
                for (const rules::ManaShard &shard : spec.cost.mana.shards) {
                    written << shard.text;
                }
                for (const rules::CostPart &part : spec.cost.parts) {
                    written << part.raw;
                }
                opt.costText = written.isEmpty() ? QStringLiteral("0") : written.join(QLatin1Char(' '));
            }
            switch (spec.kind) {
                case rules::AltCastSpec::Flashback:
                    opt.exilesOnLeave = true;
                    opt.leaveReason = QStringLiteral("flashback");
                    break;
                case rules::AltCastSpec::Harmonize:
                    opt.exilesOnLeave = true;
                    opt.leaveReason = QStringLiteral("harmonize");
                    break;
                case rules::AltCastSpec::JumpStart:
                    opt.exilesOnLeave = true;
                    opt.leaveReason = QStringLiteral("jump-start");
                    break;
                case rules::AltCastSpec::Aftermath:
                    opt.exilesOnLeave = true;
                    opt.leaveReason = QStringLiteral("aftermath");
                    break;
                case rules::AltCastSpec::BeamMeUp:
                    opt.exilesOnLeave = true;
                    opt.leaveReason = QStringLiteral("beam-me-up");
                    break;
                default:
                    break;
            }
            opt.available = spec.isSupported();
            options.append(opt);
        };
        const QList<rules::AltCastSpec::Kind> graveKinds = {rules::AltCastSpec::Flashback, rules::AltCastSpec::Escape,
                                                            rules::AltCastSpec::JumpStart, rules::AltCastSpec::Retrace,
                                                            rules::AltCastSpec::BeamMeUp};
        for (const rules::AltCastSpec::Kind kind : graveKinds) {
            const rules::AltCastSpec spec =
                printedLost ? rules::AltCastSpec{} : rules::AltCastSpec::firstSupported(face, kind);
            if (spec.kind != rules::AltCastSpec::None) {
                addKeywordOption(spec, QStringLiteral("kw:%1:0").arg(altKeywordName(kind)), false);
            }
        }
        if (!printedLost) {
            printedAftermath = rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Aftermath).kind !=
                               rules::AltCastSpec::None;
        }
        int grantedIndex = 0;
        for (const QString &keyword : grantedGraveyardKeywordsOf(game, library, card).keywords) {
            const rules::AltCastSpec spec = rules::AltCastSpec::parse(keyword);
            if (altKeywordName(spec.kind).isEmpty()) {
                continue;
            }
            addKeywordOption(spec, QStringLiteral("kw:%1:g%2").arg(altKeywordName(spec.kind)).arg(grantedIndex++),
                             true);
        }
    }

    // The normal cost: always possible from hand/command; from a graveyard/exile it is possible when a permission
    // lets the card be cast from there, or as the fallback when this list would otherwise be empty.
    const bool nonKeywordOption = std::any_of(options.cbegin(), options.cend(), [](const CastOption &o) {
        return o.kind != CastOptionKind::Normal && !o.priceOnly;
    });
    const bool anyAvailableNonNormal = std::any_of(options.cbegin(), options.cend(), [](const CastOption &o) {
        return o.kind != CastOptionKind::Normal && !o.priceOnly && o.automated && o.available;
    });
    const bool normalZone = !onBackFace && (from == QLatin1String(ZoneNames::HAND) ||
                                            from == QLatin1String(ZoneNames::COMMAND) || from.isEmpty());
    CastOption normal;
    normal.kind = CastOptionKind::Normal;
    normal.key = QStringLiteral("normal");
    normal.zone = from;
    normal.costText = face.manaCost.isEmpty() ? QStringLiteral("0") : face.manaCost;
    normal.text = QStringLiteral("Normal cost");
    if (fromGrave && printedAftermath) {
        normal.exilesOnLeave = true;
        normal.leaveReason = QStringLiteral("aftermath");
    } else if (plainPermission && plainPermissionExiles) {
        normal.exilesOnLeave = true;
        normal.leaveReason = QStringLiteral("permission");
    }
    // Outside hand/command, the normal cost is possible with a plain permission (or as the fallback when no other
    // option is possible). A free or cheaper permission takes precedence there, as on develop. A card put on the
    // stack from the library by hand without a richer permission keeps pricing its normal cost as before.
    const bool deckWithoutRichPermission = from == QLatin1String(ZoneNames::DECK) && !richPermission;
    const bool includeNormal =
        !onBackFace && (normalZone || plainPermission || deckWithoutRichPermission || !nonKeywordOption ||
                        !anyAvailableNonNormal || (fromGrave && printedAftermath));
    if (includeNormal) {
        options.prepend(normal);
    }
    return options;
}

QString storeDefaultCastOption(Server_Game *game,
                               const rules::CardScriptLibrary *library,
                               const Server_Player *caster,
                               Server_Card *card,
                               const QString &origin)
{
    if (!game || !library || !caster || !card) {
        return {};
    }
    const QList<CastOption> options = castOptionsFor(game, *library, caster, card, origin);
    QString key = QStringLiteral("normal");
    bool exiles = false;
    QString leaveReason;
    const auto possible = [](const CastOption &o) { return o.automated && o.available && !o.priceOnly; };
    QList<CastOption> available;
    for (const CastOption &o : options) {
        if (possible(o)) {
            available.append(o);
        }
    }
    if (available.size() == 1) {
        key = available.first().key;
        exiles = available.first().exilesOnLeave;
        leaveReason = available.first().leaveReason;
    } else if (!available.isEmpty()) {
        // Prefer the normal option when several are possible; CostPayer replaces it with the chosen one when paid.
        bool foundNormal = false;
        for (const CastOption &o : available) {
            if (o.kind == CastOptionKind::Normal) {
                key = o.key;
                exiles = o.exilesOnLeave;
                leaveReason = o.leaveReason;
                foundNormal = true;
                break;
            }
        }
        if (!foundNormal) {
            key = available.first().key;
            exiles = available.first().exilesOnLeave;
            leaveReason = available.first().leaveReason;
        }
    } else if (!options.isEmpty()) {
        key = options.first().key;
        exiles = options.first().exilesOnLeave;
        leaveReason = options.first().leaveReason;
    }
    card->setCastOption(key, exiles, leaveReason);
    return key;
}

} // namespace serverrules

CostPayer::CostPayer(Server_Game *_game, Server_Player *_player, const rules::CardScriptLibrary *_library)
    : game(_game), player(_player), library(_library)
{
}

void CostPayer::noticeFreeCast(const Server_Card *spell, GameEventStorage &ges) const
{
    if (!game || !player || !library || !spell || spell->getFaceDown()) {
        return;
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(*library, spell);
    if (!choice) {
        return;
    }
    const CostChanges changes = costChanges(game, *library, spell, player, choice.script->faces[choice.face]);
    const int owed = rules::mostGenericOwed(
        rules::planPayment(rules::Cost::parse(QStringLiteral("0")), rules::ManaPool(), 0, changes.modifiers)
            .effectiveCost);
    if (owed <= 0) {
        return;
    }
    Event_GameLogNotice notice = effecthandlers::makeNotice(
        Event_GameLogNotice::COST_PAID, effecthandlers::nameOf(spell),
        QStringLiteral("no mana; another card still makes this free spell cost {%1}: pay it by hand").arg(owed), 0,
        spell->getId());
    ges.enqueueGameEvent(notice, player->getPlayerId());
}

rules::ManaPool CostPayer::countersOf(Server_Player *player)
{
    rules::ManaPool pool;
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const int id = ManaTapper::counterIdFor(player, rules::ManaPool::letter(i));
        if (const Server_Counter *counter = player->getCounters().value(id, nullptr)) {
            pool.at(i) = counter->getCount();
        }
    }
    return pool;
}

rules::ManaConversion
CostPayer::unlessConversion(Server_Game *game, const rules::CardScriptLibrary *library, Server_Player *payer)
{
    // Paying an UnlessCost$ or ward is spending mana, but it is no spell and no ability: only a line that covers every
    // cost its player pays applies (covers() answers No to the ones that name spells or a source). A permission on a
    // spell (MayPlayIgnoreColor$) is for casting that spell and is not read here.
    if (!game || !library || !payer || !game->getAutomateCardEffects()) {
        return {};
    }
    return boardSpendConversion(game, *library, payer, rules::SpendPurpose(), nullptr);
}

rules::ManaPool CostPayer::poolOf(Server_Player *player)
{
    player->syncRestrictedMana();
    rules::ManaPool pool = countersOf(player);
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        pool.at(i) = qMax(0, pool.at(i) - player->restrictedMana().total(i));
    }
    return pool;
}

QString grantedSelfCostRefusal(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Player *player,
                               const Server_Card *source,
                               const rules::Cost &cost)
{
    const rules::Cost rest = cost.withoutGrantPaid();
    if (rest.untap == cost.untap && rest.parts.size() == cost.parts.size()) {
        return {};
    }
    // The sacrifice of the source can't be ordered against paying {Q} or removing its counters, nor undone with them
    // (CR 602.2b, 118.12): that combination is not supported, and nothing is paid.
    for (const rules::CostPart &part : cost.parts) {
        if (rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice && part.targetsSelf()) {
            return QStringLiteral("a granted cost that sacrifices %1 and also pays {Q} or removes its counters is not "
                                  "supported")
                .arg(source ? source->getName() : QStringLiteral("the permanent"));
        }
    }
    const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    if (!source || !table || source->getZone() != table) {
        return QStringLiteral("the ability's permanent is not on your battlefield");
    }
    if (cost.untap) {
        if (!source->getTapped()) {
            return QStringLiteral("%1 is not tapped, so it can't pay {Q}").arg(source->getName());
        }
        if (tapBlockedBySickness(game, library, source)) {
            return QStringLiteral("%1 has summoning sickness, so it can't pay {Q}").arg(source->getName());
        }
    }
    for (const rules::CostPart &part : cost.parts) {
        if (part.isOwnCounters() && rest.parts.size() < cost.parts.size() &&
            source->getCounters().value(source->counterIdForType(part.selector), 0) < part.amount) {
            return QStringLiteral("%1 needs %2 %3 counters to remove")
                .arg(source->getName())
                .arg(part.amount)
                .arg(part.selector.toLower());
        }
    }
    return {};
}

/** What the stages of one CostPayer::pay() hand on to each other. */
struct CostPayer::PayWork
{
    PayWork(Server_Game *game,
            Server_Card *card,
            const CostPayRequest &request,
            const QList<ManaRecord> &history,
            GameEventStorage *ges)
        : spell(card), request(request), history(history), ges(ges), overlay(game, card)
    {
    }

    Server_Card *spell;
    const CostPayRequest &request;
    const QList<ManaRecord> &history;
    GameEventStorage *ges;
    std::shared_ptr<const rules::CardScript> script;
    CostPayResult result{};
    bool escapeApplied{};
    CastPreviewOverlay overlay;
    CastChoice castBefore{};
    rules::LifePayment lifeCause{};
    std::optional<serverrules::BoardEvalScope> evalScope{};
    std::optional<serverrules::CastOption> selectedOption{};
    std::optional<rules::AlternativeCostStatic> forcedAlt{};
    bool altSelected{};
    rules::Cost cost{};
    QStringList costProblems{};
    std::optional<rules::SpendSourceRule> altSourceRule{};
    bool altPickIsOwn{};
    int harmonizeTapId{};
    bool emergeAsked{};
    bool harmonizeAsked{};
    bool sneakChosen{};
    const rules::CardFace *spellFace{};
    rules::ScriptAbility spellAbility{};
    CostChanges changes{};
    std::optional<rules::AltCostPick> altPickSpec{};
    QList<int> altChosen{};
    CostPayResult::AltPickNeeded altNeeded{};
    QSet<int> tappedForCost{};
    int teamworkMin{};
    bool printedCostHasX{};
    bool printedCostHasColorless{};
    bool printedCostColorlessSure{};
    bool abilityPicked{};
    QList<int> exileCostIds{};
    rules::ManaPool pool{};
    QList<ManaTapResult> taps{};
    QSet<int> tapIds{};
    Server_CardZone *table{};
    AltPayKeywords alt{};
    rules::AltCostPick handExilePick{};
    bool hasConvoke{};
    bool hasImprovise{};
    bool hasDelve{};
    bool hasHandExile{};
    rules::SpendPurpose purpose{};
    rules::ManaConversion conversion{};
    QStringList unreadConversions{};
    rules::RestrictedMana ledger{};
    rules::ManaPool sure{};
    rules::ManaPool sourceAllowed{};
    bool hasSourceRules{};
    std::function<bool(const rules::ProvenanceLot &)> lotAllowed{};
    std::function<void()> fillRestricted{};
    std::function<CostPayResult(const QList<ServerProse> &)> refuseRestricted{};
    int convokeCount{};
    QList<RememberedObject> convokedObjects{};
    QList<int> improvisePickIds{};
    QList<int> delvePickIds{};
    QList<int> handExileIds{};
    int countPicks{};
    std::optional<rules::BeholdExileCost> behold{};
    QList<int> beholdChosen{};
    QSet<int> beholdInHand{};
    Server_Card *selfCostSource{};
    bool selfUntap{};
    QString selfCounterType{};
    int selfCounterAmount{};
    ServerProse selfCostProblem{};
    int millAmount{};
    ServerProse millProblem{};
    int assistGeneric{};
    bool allowRoll{};
    Server_Card *ownTapSource{};
    int ownTapSourceId{};
    Server_Card *loyaltySource{};
    int loyaltyDelta{};
    Server_Card *counterAllSource{};
    QString counterAllType{};
    int counterAllHeld{};
    const rules::CostPart *rollPart{};
    int rollExtraDice{};
};

std::optional<CostPayResult> CostPayer::resolveMode(PayWork &work) const
{
    auto &spell = work.spell;
    const CostPayRequest &request = work.request;
    auto &result = work.result;
    result.cardName = effecthandlers::sourceLabelOf(spell);
    auto &escapeApplied = work.escapeApplied;
    escapeApplied = false; // priced with its Escape cost
    // KW-PROTOTYPE / KW-BESTOW (CR 601.2b, 702.103b, 718.3a): the prototyped and bestowed marks, and the back face,
    // are set as soon as that cost is chosen, so the cost changes and spend restrictions that follow read them. Any way
    // out of the payment before it is committed puts them back.
    auto &overlay = work.overlay;
    overlay.watchMarks();
    auto &castBefore = work.castBefore;
    castBefore = spell ? spell->castAs() : CastChoice{};
    // What a life cost paid here is for: an offered ability (or a keyword ability such as cycling) is an activated
    // ability, a special action (foretell, turning face up) is no spell or ability cost, and anything else is a spell.
    auto &lifeCause = work.lifeCause;
    lifeCause = rules::LifePayment::Spell;
    if (spell->isOfferedAbility() || request.purposeKind == rules::SpendPurpose::Ability) {
        lifeCause = rules::LifePayment::Activated;
    } else if (spell->isOfferedTrigger()) {
        lifeCause = rules::LifePayment::Any; // a trigger's cost: the cause is not one this reader judges
    } else if (request.purposeKind != rules::SpendPurpose::Other) {
        lifeCause = rules::LifePayment::NotACost; // foretell / turn face up are special actions (CR 116.2)
    }

    auto &evalScope = work.evalScope;
    if (library) {
        evalScope.emplace(game, *library);
    }

    // CAST-OPTION: the one record of how the spell is being cast. The request names its option (or the legacy
    // alt_cost flag stands for the sole alternative cost). With nothing named, the normal cost is used when it is
    // possible (in hand/command, or through a plain permission); outside hand/command a free or alternative-mana
    // permission wins over that plain permission, and otherwise a sole possible option is used. Only an unresolved
    // choice between several options is refused.
    auto &selectedOption = work.selectedOption;
    auto &forcedAlt = work.forcedAlt;
    auto &altSelected = work.altSelected;
    altSelected = request.wantsAlternative();
    const bool castOptionsApply = library && !request.hasCost && !spell->isOfferedAbility() &&
                                  !spell->isOfferedTrigger() && !spell->getFaceDown();
    if (castOptionsApply) {
        const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, *library, player, spell);
        if (request.hasCastOption) {
            auto it = std::find_if(options.cbegin(), options.cend(),
                                   [&](const serverrules::CastOption &o) { return o.key == request.castOption; });
            if (it == options.cend()) {
                return refusedPayment(result,
                                      QStringLiteral("choose how to cast it, or pay it by hand: %1 is not an option "
                                                     "here")
                                          .arg(request.castOption));
            }
            selectedOption = *it;
            if (!selectedOption->automated) {
                return refusedPayment(result, selectedOption->reason.isEmpty()
                                                  ? QStringLiteral("that cast option is not automated: pay by hand")
                                                  : selectedOption->reason);
            }
            if (!selectedOption->available) {
                return refusedPayment(result, selectedOption->reason.isEmpty()
                                                  ? QStringLiteral("that cast option is not possible now: pay by hand")
                                                  : selectedOption->reason);
            }
        } else if (!options.isEmpty()) {
            if (request.wantsAlternative()) {
                QList<serverrules::CastOption> altCandidates;
                for (const serverrules::CastOption &o : options) {
                    if ((o.kind == serverrules::CastOptionKind::Alternative ||
                         o.kind == serverrules::CastOptionKind::GrantedAlternative) &&
                        !(o.cleave && !o.available)) {
                        altCandidates.append(o);
                    }
                }
                if (altCandidates.isEmpty()) {
                    if (hasGrantedBlitz(game, *library, spell)) {
                        return refusedPayment(result, QStringLiteral("blitz given by another card isn't automated: pay "
                                                                     "the blitz cost by hand"));
                    }
                    return refusedPayment(result, QStringLiteral("this spell has no alternative cost"));
                }
                if (altCandidates.size() > 1) {
                    return refusedPayment(result, QStringLiteral("choose how to cast it, or pay it by hand"));
                }
                selectedOption = altCandidates.first();
                forcedAlt = selectedOption->alt;
                altSelected = true;
            } else {
                const auto possibleOption = [](const serverrules::CastOption &o) { return o.automated && o.available; };
                QList<serverrules::CastOption> possible;
                for (const serverrules::CastOption &o : options) {
                    // Printed and granted alternative costs, a permission for one cast mode, and a price-only line
                    // are never guessed: the player must name them (or use `alt_cost`), otherwise the normal cost is
                    // priced when it is possible.
                    if (possibleOption(o) && !o.priceOnly && o.kind != serverrules::CastOptionKind::Alternative &&
                        o.kind != serverrules::CastOptionKind::GrantedAlternative &&
                        !(o.kind == serverrules::CastOptionKind::Permission && !o.castMode.isEmpty())) {
                        possible.append(o);
                    }
                }
                const auto pickOption =
                    [&](bool (*wanted)(const serverrules::CastOption &)) -> std::optional<serverrules::CastOption> {
                    for (const serverrules::CastOption &o : possible) {
                        if (wanted(o)) {
                            return o;
                        }
                    }
                    return std::nullopt;
                };
                const auto isNormal = [](const serverrules::CastOption &o) {
                    return o.kind == serverrules::CastOptionKind::Normal;
                };
                const auto isFreePermission = [](const serverrules::CastOption &o) {
                    return o.kind == serverrules::CastOptionKind::Permission && o.free;
                };
                const auto isAltPermission = [](const serverrules::CastOption &o) {
                    return o.kind == serverrules::CastOptionKind::Permission && !o.free && !o.altMana.isEmpty();
                };
                const auto keywordRank = [](const serverrules::CastOption &o) {
                    int kind = 5;
                    switch (o.spec.kind) {
                        case rules::AltCastSpec::Flashback:
                            kind = 0;
                            break;
                        case rules::AltCastSpec::Escape:
                            kind = 1;
                            break;
                        case rules::AltCastSpec::JumpStart:
                            kind = 2;
                            break;
                        case rules::AltCastSpec::Retrace:
                            kind = 3;
                            break;
                        case rules::AltCastSpec::BeamMeUp:
                            kind = 4;
                            break;
                        default:
                            break;
                    }
                    return kind * 2 + (o.grantedKeyword ? 1 : 0);
                };
                const auto pickGraveyardKeyword = [&]() -> std::optional<serverrules::CastOption> {
                    std::optional<serverrules::CastOption> best;
                    int bestRank = 0;
                    for (const serverrules::CastOption &o : possible) {
                        if (o.kind != serverrules::CastOptionKind::GraveyardKeyword) {
                            continue;
                        }
                        const int rank = keywordRank(o);
                        if (!best || rank < bestRank) {
                            best = o;
                            bestRank = rank;
                        }
                    }
                    return best;
                };
                QString from = spell->getCastFromZone();
                if (from.isEmpty() && spell->getZone()) {
                    from = spell->getZone()->getName();
                }
                if (from == QLatin1String(ZoneNames::STACK)) {
                    from = QLatin1String(ZoneNames::HAND);
                }
                const bool normalZone = from == QLatin1String(ZoneNames::HAND) ||
                                        from == QLatin1String(ZoneNames::COMMAND) || from.isEmpty();
                if (normalZone) {
                    // A hard cast keeps the normal cost when nothing is named (Evoke, Overload, Cleave, ...).
                    selectedOption = pickOption(isNormal);
                    if (!selectedOption && possible.size() == 1) {
                        selectedOption = possible.first();
                    } else if (!selectedOption && possible.size() > 1) {
                        return refusedPayment(result, QStringLiteral("choose how to cast it, or pay it by hand"));
                    }
                } else {
                    // Outside hand/command a free or alternative-mana permission wins over the plain permission's
                    // normal cost, as on develop. A graveyard keyword cost takes precedence over a permission's
                    // alternative mana cost; with several keywords develop's order (Flashback, Escape, Jump-start,
                    // Retrace, Beam me up; printed before granted) picks the first.
                    selectedOption = pickOption(isFreePermission);
                    if (!selectedOption) {
                        const bool altPermission = pickOption(isAltPermission).has_value();
                        if (!altPermission) {
                            selectedOption = pickOption(isNormal);
                        }
                        if (!selectedOption && altPermission) {
                            selectedOption = pickGraveyardKeyword();
                            if (!selectedOption) {
                                selectedOption = pickOption(isAltPermission);
                            }
                        }
                        if (!selectedOption) {
                            selectedOption = pickGraveyardKeyword();
                        }
                        if (!selectedOption) {
                            if (possible.size() == 1) {
                                selectedOption = possible.first();
                            } else if (possible.size() > 1) {
                                return refusedPayment(result,
                                                      QStringLiteral("choose how to cast it, or pay it by hand"));
                            }
                        }
                    }
                }
                if (!selectedOption) {
                    // Nothing was named and only alternative costs exist: price the normal cost instead of guessing
                    // an alternative cost the player did not choose (the normal path refuses a back face). Keep the
                    // leave decision stored when the card was cast (Harmonize, Aftermath, ...).
                    serverrules::CastOption fallbackNormal;
                    fallbackNormal.kind = serverrules::CastOptionKind::Normal;
                    fallbackNormal.key = QStringLiteral("normal");
                    if (!spell->getCastOption().isEmpty()) {
                        fallbackNormal.exilesOnLeave = spell->getCastOptionExilesOnLeave();
                        fallbackNormal.leaveReason = spell->getCastOptionLeaveReason();
                    }
                    selectedOption = fallbackNormal;
                }
            }
        }
        if (selectedOption) {
            altSelected = selectedOption->kind == serverrules::CastOptionKind::Alternative ||
                          selectedOption->kind == serverrules::CastOptionKind::GrantedAlternative;
            if (altSelected) {
                forcedAlt = selectedOption->alt;
            } else if (selectedOption->kind == serverrules::CastOptionKind::Permission &&
                       !selectedOption->castMode.isEmpty() && !selectedOption->free &&
                       selectedOption->altMana.isEmpty()) {
                // A permission for one cast mode (ValidSA$ Spell.Blitz, ...) prices that mode's alternative cost.
                for (const serverrules::CastOption &other : options) {
                    if (other.kind == serverrules::CastOptionKind::Alternative &&
                        other.alt.isCastMode(selectedOption->castMode)) {
                        forcedAlt = other.alt;
                        altSelected = true;
                        break;
                    }
                }
            }
        }
    } else if (request.hasCastOption) {
        // A named option cannot apply when the card has no option list (automation off, face down, an ability).
        return refusedPayment(result,
                              QStringLiteral("choose how to cast it, or pay it by hand: %1 is not an option here")
                                  .arg(request.castOption));
    }
    if (selectedOption) {
        result.castOption = selectedOption->key;
    }
    return std::nullopt;
}

namespace
{

constexpr int kMaxX = 1000000;

struct TotalCostContext
{
    Server_Game *game = nullptr;
    Server_Player *player = nullptr;
    const rules::CardScriptLibrary *library = nullptr;
    Server_Card *&spell;
    const CostPayRequest &request;
    CostPayResult &result;
    bool &escapeApplied;
    CastPreviewOverlay &overlay;
    const rules::LifePayment &lifeCause;
    std::optional<serverrules::CastOption> &selectedOption;
    std::optional<rules::AlternativeCostStatic> &forcedAlt;
    bool &altSelected;
    rules::Cost &cost;
    QStringList &costProblems;
    std::optional<rules::SpendSourceRule> &altSourceRule;
    bool &altPickIsOwn;
    int &harmonizeTapId;
    bool &emergeAsked;
    bool &harmonizeAsked;
    bool &sneakChosen;
    const rules::CardFace *&spellFace;
    rules::ScriptAbility &spellAbility;
    CostChanges &changes;
    std::optional<rules::AltCostPick> &altPickSpec;
    QList<int> &altChosen;
    CostPayResult::AltPickNeeded &altNeeded;
    QSet<int> &tappedForCost;
    int &teamworkMin;
    bool &printedCostHasX;
    bool &printedCostHasColorless;
    bool &printedCostColorlessSure;
    bool &abilityPicked;
    QList<int> &exileCostIds;
    std::optional<rules::AltCostPick> graveyardPick{};
    const rules::CardFace *frontFace = nullptr;
    bool onBackFace = false;
    const rules::CardFace *backFace = nullptr;
    QString backFaceName{};
    bool cleaveAlt = false;
    CastFacts castFacts{};
    bool awakenChosen = false;
    bool paidX = false;
    bool sacSelfToo = false;
    QString permissionMode{};
};

/// Prices a request carrying an explicit cost (TurnFaceUp or keyword Ability).
void priceExplicitRequestCost(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &changes = ctx.changes;
    auto &castFacts = ctx.castFacts;
    cost = request.cost;
    if (library && request.purposeKind == rules::SpendPurpose::TurnFaceUp) {
        // Turning a card face up is a special action with its own cost changes ("All morph costs cost {2} more").
        // The card is judged as the face-down permanent it is.
        static const rules::CardFace noFace;
        castFacts.turnUpKeyword = request.turnUpKeyword;
        changes = costChanges(game, *library, spell, player, noFace, false, PricedFor::SpecialAction, castFacts);
    } else if (library && request.purposeKind == rules::SpendPurpose::Ability) {
        // Cycling and unearth are activated abilities, so the statics that price abilities change them too.
        static const rules::CardFace noFace;
        const rules::CardFace *printed = serverrules::faceOf(*library, spell);
        castFacts.printedMana = cost.mana;
        changes = costChanges(game, *library, spell, player, printed ? *printed : noFace, false, PricedFor::Ability,
                              castFacts);
    }
    if (!changes.vetoer.isEmpty()) {
        result.costMayChange = true;
        result.issues << serverProse(QStringLiteral("cost.may_be_changed"),
                                     QStringLiteral("cost may be changed by %1; check the payment"), {changes.vetoer});
    }
}

/// Prices a face-down Morph/Disguise spell cast for {3}, applying only isCastFaceDown cost changes.
void priceFaceDownSpell(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &changes = ctx.changes;
    auto &castFacts = ctx.castFacts;
    // KW-MORPH (CR 702.37c, 702.168a): a face-down spell of a card with Morph or Disguise was cast for {3},
    // whatever its turn-face-up cost is. Cost changes are not worked out for it (they would read its hidden face);
    // the issue says so.
    const rules::CardFace *hidden =
        library && !spell->isOfferedAbility() ? serverrules::faceOf(*library, spell) : nullptr;
    if (hidden && std::any_of(hidden->keywords.cbegin(), hidden->keywords.cend(), [](const QString &k) {
            const rules::AltCastSpec::Kind kind = rules::AltCastSpec::parse(k).kind;
            return kind == rules::AltCastSpec::Morph || kind == rules::AltCastSpec::Disguise;
        })) {
        cost = rules::Cost::parse(QStringLiteral("3"));
        result.charged.mode = CastMode::FaceDown;
        // Only a static that names the face-down cast (`ValidSpell$ Spell.isCastFaceDown`, Dream Chisel) is applied
        // to the flat {3}; every other change would read the hidden face, so it is still left unapplied.
        static const rules::CardFace noFace;
        castFacts.modes.insert(QStringLiteral("isCastFaceDown"));
        CostChanges all = costChanges(game, *library, spell, player, noFace, false, PricedFor::Spell, castFacts);
        if (all.modifiers.size() == all.adjustments.size()) {
            for (int i = 0; i < all.modifiers.size(); ++i) {
                if (all.modifiers[i].validSpellSelector.namesCastMode(QStringLiteral("isCastFaceDown"))) {
                    changes.modifiers.append(all.modifiers[i]);
                    changes.adjustments.append(all.adjustments[i]);
                }
            }
        }
        // #4101: only a doubt from a static that names the face-down cast is taken over; a static that does not
        // name it (Boreal Elemental's target raise) would read the hidden face, so it is left out. Never put the
        // spell's own name in the note while it is face down.
        if (!all.faceDownVetoer.isEmpty()) {
            changes.vetoer = all.faceDownVetoFromSpell ? QStringLiteral("a face-down spell") : all.faceDownVetoer;
        }
        result.issues << (changes.modifiers.isEmpty()
                              ? serverProse(
                                    QStringLiteral("cost.face_down_changes_not_applied"),
                                    QStringLiteral("priced as a face-down spell ({3}); cost changes are not applied"))
                              : serverProse(QStringLiteral("cost.face_down_changes_partly_applied"),
                                            QStringLiteral("priced as a face-down spell ({3}); only cost changes "
                                                           "naming a face-down cast are applied")));
        if (!changes.vetoer.isEmpty()) {
            result.costMayChange = true;
            result.issues << serverProse(QStringLiteral("cost.may_be_changed"),
                                         QStringLiteral("cost may be changed by %1; check the payment"),
                                         {changes.vetoer});
        }
    } else {
        costProblems << QStringLiteral("cost:face-down");
    }
}

/// Prices an offered activated ability token, including granted lines, ReduceCost$, PowerUp$ and first-equip.
void priceOfferedAbility(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    auto &spellAbility = ctx.spellAbility;
    auto &changes = ctx.changes;
    auto &castFacts = ctx.castFacts;
    // An ability token owes the ability's own Cost$; spell cost changes don't apply to it.
    const int index = spell->getOfferedAbility();
    rules::ScriptAbility offered;
    bool haveOffered = false;
    if (index == rules::kGrantedAbilityOffer) {
        // CONT-ADDABILITY: the cost is the granted line's, on the grantor's face.
        const GrantedAbilityLine granted = grantedAbilityLineOf(*library, spell);
        if (granted.face) {
            offered = granted.line;
            spellFace = granted.face;
            haveOffered = true;
        }
    } else {
        haveOffered = rules::AttachSpec::activatedAbility(*spellFace, index, offered);
    }
    if (haveOffered) {
        spellAbility = offered;
        // The payer enforces `XMin<N>` (X must reach it, below), so that token is read.
        cost = rules::Cost::parse(rules::ManaLinkSpec(offered).cost()).withXMinRead();
        // COST-S1: ReduceCost / RaiseCost statics that name abilities price it too.
        // An Equip keyword ability (not Fortify) is told apart for `ValidSpell$ Activated.Equip`.
        rules::ScriptAbility keywordAbility;
        rules::AttachSpec::Equip equipKeyword;
        castFacts.equipAbility =
            index != rules::kGrantedAbilityOffer && index >= spellFace->abilities.size() &&
            rules::AttachSpec::activatedAbility(*spellFace, index, keywordAbility, &equipKeyword) &&
            !equipKeyword.costText.isEmpty() && !equipKeyword.fortify;
        castFacts.printedMana = cost.mana;
        changes = costChanges(game, *library, spell, player, *spellFace, false, PricedFor::Ability, castFacts);
        // REDUCE-COST: the ability's own ReduceCost$ (a count taken from the payer's side of the table
        // now).
        if (rules::ManaLinkSpec(offered).hasReduceCost()) {
            rules::CostModifier own = rules::CostModifier::fromAbilityParam(offered, spellFace->svars);
            const Server_Card *ownSource = spell->getOfferedTriggerSource() ? spell->getOfferedTriggerSource() : spell;
            bool readable = own.isSupported();
            if (readable && own.counted) {
                const std::optional<int> value = own.count.evaluate(costBoard(game, *library, player, ownSource));
                readable = value.has_value();
                own.amount = qMax(0, value.value_or(0));
                own.counted = false;
            }
            if (!readable) {
                if (changes.vetoer.isEmpty()) {
                    changes.vetoer = ownSource->getName();
                }
            } else if (own.amount > 0) {
                changes.modifiers.append(own);
                changes.adjustments.append({ownSource->getId(), ownSource->getName(), false});
            }
        }
        // POWER-UP: PowerUp$ True reduces the ability's cost by the card's own mana cost while it is
        // summoning sick (CR 302.6 clears that only at the start of its controller's turn, so it is a
        // reliable stand-in for "entered the battlefield this turn").
        if (rules::ManaLinkSpec(offered).powerUp().trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            const Server_Card *ownSource = spell->getOfferedTriggerSource() ? spell->getOfferedTriggerSource() : spell;
            const rules::ManaCost ownManaCost = rules::ManaCost::parse(spellFace->manaCost);
            if (ownSource->getSummoningSick() && !ownManaCost.isEmpty() && !ownManaCost.noCost && ownManaCost.valid) {
                rules::CostModifier reduction;
                reduction.kind = rules::CostModifier::Kind::Reduce;
                reduction.amount = 1;
                reduction.colors = ownManaCost;
                changes.modifiers.append(reduction);
                changes.adjustments.append({ownSource->getId(), ownSource->getName(), false});
            }
        }
        // FIRST-EQUIP-FREE: {0} is paid rather than the equip cost of the first equip ability this turn.
        if (castFacts.equipAbility && equipFirstFree(game, *library, player, spell)) {
            cost = rules::Cost::parse(QStringLiteral("0"));
            result.issues << serverProse(QStringLiteral("cost.equip_cost_replaced"),
                                         QStringLiteral("paying {0} rather than the equip cost"));
        }
        if (!changes.vetoer.isEmpty()) {
            result.costMayChange = true;
            result.issues << serverProse(QStringLiteral("cost.may_be_changed"),
                                         QStringLiteral("cost may be changed by %1; check the payment"),
                                         {changes.vetoer});
        }
    } else {
        costProblems << QStringLiteral("cost:no-ability");
    }
}

/// Prices a selected graveyard keyword cast option (Jump-start, Retrace, Beam me up, Escape, Flashback).
std::optional<CostPayResult> applyGraveyardKeywordCost(TotalCostContext &ctx, bool &keywordAltApplied)
{
    Server_Game *const game = ctx.game;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &escapeApplied = ctx.escapeApplied;
    auto &selectedOption = ctx.selectedOption;
    auto &cost = ctx.cost;
    auto &graveyardPick = ctx.graveyardPick;
    auto &castFacts = ctx.castFacts;
    if (selectedOption && selectedOption->kind == serverrules::CastOptionKind::GraveyardKeyword) {
        const rules::AltCastSpec alt = selectedOption->spec;
        if (alt.kind != rules::AltCastSpec::None) {
            keywordAltApplied = true;
            if (alt.kind == rules::AltCastSpec::JumpStart || alt.kind == rules::AltCastSpec::Retrace) {
                // Its own cost stays (kicker and X are added later); the discard is the one extra pick.
                const auto needsPick = [](const rules::CostPart &part) {
                    using K = rules::CostPartKind;
                    switch (rules::classifyCostPart(part).kind) {
                        case K::Sacrifice:
                        case K::Discard:
                        case K::ReturnToHand:
                        case K::Exile:
                        case K::ExileFromGrave:
                        case K::ExileFromHand:
                        case K::TapType:
                        case K::Unattach:
                            return true;
                        default:
                            return false;
                    }
                };
                bool otherPick = false;
                for (const rules::CostPart &part : cost.parts) {
                    otherPick = otherPick || needsPick(part);
                }
                rules::AltCostPick discard;
                if (otherPick || !rules::graveyardKeywordPick(alt, discard)) {
                    // Two pick parts (a Sac in the card's own cost plus the discard) can't be paid as
                    // one unit: the cast stays with the player.
                    gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                           QStringLiteral("another part of the cost needs a pick as well"),
                                           QStringLiteral("mana"));
                    return refusedPayment(
                        result, QStringLiteral("%1 has another cost to pick as well as the discard: pay by hand")
                                    .arg(result.cardName));
                }
                graveyardPick = discard;
                result.issues << (alt.kind == rules::AltCastSpec::JumpStart
                                      ? serverProse(QStringLiteral("cast.priced_jump_start"),
                                                    QStringLiteral("priced with its Jump-start cost"))
                                      : serverProse(QStringLiteral("cast.priced_retrace"),
                                                    QStringLiteral("priced with its Retrace cost")));
            } else if (alt.kind == rules::AltCastSpec::BeamMeUp) {
                cost = alt.cost;
                rules::AltCostPick ret;
                if (!rules::graveyardKeywordPick(alt, ret)) {
                    return refusedPayment(
                        result,
                        QStringLiteral("%1: its Beam me up return can't be read: pay by hand").arg(result.cardName));
                }
                graveyardPick = ret;
                result.issues << serverProse(QStringLiteral("cast.priced_beam_me_up"),
                                             QStringLiteral("priced with its Beam me up cost"));
            } else {
                cost = alt.cost;
                escapeApplied = alt.kind == rules::AltCastSpec::Escape;
                if (alt.kind == rules::AltCastSpec::Flashback) {
                    castFacts.modes.insert(QStringLiteral("Flashback"));
                }
                rules::AltCostPick exile;
                if (alt.kind == rules::AltCastSpec::Escape && rules::escapeExilePick(alt, exile)) {
                    graveyardPick = exile;
                    result.issues << serverProse(QStringLiteral("cast.priced_escape"),
                                                 QStringLiteral("priced with its Escape cost"));
                } else {
                    result.issues << (alt.kind == rules::AltCastSpec::Escape
                                          ? serverProse(
                                                QStringLiteral("cast.priced_escape_exile_by_hand"),
                                                QStringLiteral(
                                                    "priced with its Escape cost; exile the other cards by hand"))
                                          : serverProse(QStringLiteral("cast.priced_flashback"),
                                                        QStringLiteral("priced with its Flashback cost")));
                }
            }
        }
    }
    return std::nullopt;
}

/// Prices Madness, Miracle, Foretell and Plot casts from their special zones.
std::optional<CostPayResult> applySpecialZoneCastModes(TotalCostContext &ctx, bool &keywordAltApplied)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &spellFace = ctx.spellFace;
    // KW-MADNESS: a card cast from exile after being discarded is cast for its madness cost (CR 702.35).
    if (spell->getMadness() == Server_Card::MadnessCast &&
        spell->getCastFromZone() == QLatin1String(ZoneNames::EXILE)) {
        const rules::AltCastSpec madness = rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Madness);
        if (madness.kind != rules::AltCastSpec::None) {
            keywordAltApplied = true;
            cost = madness.cost;
            result.issues << serverProse(QStringLiteral("cast.priced_madness"),
                                         QStringLiteral("priced with its madness cost"));
        }
    }
    // KW-MIRACLE (CR 702.94): a card cast from hand through its miracle question is cast for its miracle
    // cost; the keyword was read in hand, where a granted miracle exists.
    if (spell->getCastFromZone() == QLatin1String(ZoneNames::HAND)) {
        const rules::AltCastSpec miracle = rules::AltCastSpec::parse(player->miracleKeywordOf(spell));
        if (miracle.kind == rules::AltCastSpec::Miracle && miracle.isSupported()) {
            keywordAltApplied = true;
            cost = miracle.cost;
            result.issues << serverProse(QStringLiteral("cast.priced_miracle"),
                                         QStringLiteral("priced with its miracle cost"));
        }
    }
    // KW-FORETELL: a foretold card cast from exile is priced with its foretell cost, but not in the turn it
    // was foretold (CR 702.143a). A payment sent explicitly is only checked against it. A card foretold
    // through a hand grant (Dream Devourer) keeps the cost the grant gave it on the card.
    if (spell->getCastFromZone() == QLatin1String(ZoneNames::EXILE) && spell->getForetoldEpoch() >= 0) {
        const rules::AltCastSpec foretell =
            rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Foretell);
        rules::Cost foretellCost;
        bool foretellKnown = false;
        if (!spell->getForetoldGrantedCost().isEmpty() && foretell.kind != rules::AltCastSpec::None) {
            // `ForetoldCost$ True` on the effect that foretold it: that cost, not the printed one.
            foretellCost = rules::Cost::parse(spell->getForetoldGrantedCost());
            foretellKnown = true;
        } else if (foretell.kind != rules::AltCastSpec::None) {
            foretellCost = foretell.cost;
            foretellKnown = true;
        } else if (!spell->getForetoldGrantedCost().isEmpty()) {
            // `0` is a real foretell cost (a {1} or {2} card under Dream Devourer): only an empty
            // string means no cost.
            foretellCost = rules::Cost::parse(spell->getForetoldGrantedCost());
            foretellKnown = true;
        }
        if (foretellKnown) {
            if (spell->getForetoldEpoch() >= game->getTurnEpoch()) {
                return refusedPayment(result, QStringLiteral("foretold this turn: it can be cast on a later turn"));
            }
            keywordAltApplied = true;
            cost = foretellCost;
            result.issues << serverProse(QStringLiteral("cast.priced_foretell"),
                                         QStringLiteral("priced with its Foretell cost"));
        }
    }
    // KW-PLOT (CR 702.170d): a plotted card cast from exile is cast without paying its mana cost, but
    // not in the turn it was plotted, and only as a sorcery (own main phase, empty stack). Plotted by the
    // keyword's special action or by an `AlterAttribute Plotted` effect: both record the epoch.
    if (spell->getCastFromZone() == QLatin1String(ZoneNames::EXILE) && spell->getPlottedEpoch() >= 0) {
        if (spell->getPlottedEpoch() >= game->getTurnEpoch()) {
            return refusedPayment(result, QStringLiteral("plotted this turn: it can be cast on a later turn"));
        }
        bool otherOnStack = false;
        for (const StackRef &ref : game->stack().getStackOrder()) {
            if (!(ref.playerId == player->getPlayerId() && ref.cardId == spell->getId())) {
                otherOnStack = true;
                break;
            }
        }
        if (game->turn().getActivePlayer() != player->getPlayerId() ||
            !TurnService::isMainPhase(game->turn().getActivePhase()) || otherOnStack) {
            return refusedPayment(result,
                                  QStringLiteral("a plotted card is cast only in your main phase with an empty stack"));
        }
        keywordAltApplied = true;
        cost.mana = rules::ManaCost{};
        cost.empty = cost.parts.isEmpty() && !cost.tap && !cost.untap;
        result.issues << serverProse(QStringLiteral("cast.without_paying_mana_cost_plot"),
                                     QStringLiteral("cast without paying its mana cost (Plot)"));
    }
    return std::nullopt;
}

/// Refuses casting the non-Aftermath half from the graveyard unless another effect permits it.
std::optional<CostPayResult> checkAftermathOtherHalf(TotalCostContext &ctx,
                                                     bool aftermathOtherHalf,
                                                     bool castFromGrave,
                                                     bool keywordAltApplied,
                                                     bool freeThroughStatic,
                                                     const QString &permissionAltMana)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &spellFace = ctx.spellFace;
    // KW-AFTERMATH (CR 702.127a): the non-Aftermath half can't be cast from the graveyard unless another
    // effect or keyword allows casting the card from there (Flashback, Escape, Jump-start, Retrace,
    // Harmonize, Mayhem, or a MayPlay / granted-Flashback permission).
    if (aftermathOtherHalf && castFromGrave) {
        bool permitted = keywordAltApplied || freeThroughStatic || !permissionAltMana.isEmpty() ||
                         game->getPlayBook().castPermittedOf(player->getPlayerId(), spell) ||
                         !game->getPlayBook().castModeOf(player->getPlayerId(), spell).isEmpty() ||
                         rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Harmonize).kind !=
                             rules::AltCastSpec::None ||
                         rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Mayhem).kind !=
                             rules::AltCastSpec::None ||
                         grantedGraveyardAltOf(game, *library, spell, rules::AltCastSpec::Harmonize).kind !=
                             rules::AltCastSpec::None;
        if (!permitted && spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::GRAVE)) {
            const int ownerId = spell->getZone()->getPlayer() ? spell->getZone()->getPlayer()->getPlayerId() : -1;
            for (const serverrules::PlayPermission &p :
                 serverrules::playPermissionsOf(game, *library, player->getPlayerId())) {
                if (p.cardPlayerId == ownerId && p.zone == QLatin1String(ZoneNames::GRAVE) &&
                    p.cardId == spell->getId()) {
                    permitted = true;
                    break;
                }
            }
        }
        if (!permitted) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                   QStringLiteral("aftermath half cast from the wrong zone"), QStringLiteral("mana"));
            return refusedPayment(result, QStringLiteral("%1 can't be cast from the graveyard: only the Aftermath "
                                                         "half of the card can")
                                              .arg(spellFace->name));
        }
    }
    return std::nullopt;
}

/// Prices a spell from its chosen face, cast option, special zones, cast facts and board cost modifiers.
std::optional<CostPayResult> priceSpellFromFace(TotalCostContext &ctx, const rules::CardScript &script)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &overlay = ctx.overlay;
    auto &selectedOption = ctx.selectedOption;
    auto &forcedAlt = ctx.forcedAlt;
    auto &altSelected = ctx.altSelected;
    auto &cost = ctx.cost;
    auto &spellFace = ctx.spellFace;
    auto &spellAbility = ctx.spellAbility;
    auto &changes = ctx.changes;
    auto &frontFace = ctx.frontFace;
    auto &onBackFace = ctx.onBackFace;
    auto &backFace = ctx.backFace;
    auto &cleaveAlt = ctx.cleaveAlt;
    auto &castFacts = ctx.castFacts;
    if (!selectedOption && request.wantsAlternative() && spell->getCastFromZone() != ZoneNames::GRAVE &&
        rules::spellAbilityIndexForCast(*spellFace, true) >= 0) {
        // Automation off: the legacy alt_cost flag still names the Cleave line.
        cleaveAlt = true;
    }
    const int spellIndex = rules::spellAbilityIndexForCast(*spellFace, cleaveAlt);
    rules::ScriptAbility spellLine;
    if (spellIndex >= 0) {
        spellLine = spellFace->abilities[spellIndex];
    }
    spellAbility = spellLine;
    cost = rules::Cost::forSpell(*spellFace, spellLine);
    if (onBackFace && !altSelected) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                               QStringLiteral("back face cast without a CastFace$ Back alternative cost"),
                               QStringLiteral("mana"));
        return refusedPayment(result,
                              QStringLiteral("%1 is the back face of %2: it is cast only for its Disturb or More "
                                             "Than Meets the Eye cost")
                                  .arg(spellFace->name, frontFace->name));
    }
    // KW-AFTERMATH (CR 702.127a): the Aftermath half is cast only from the graveyard. The other half is
    // checked below once alternative costs and graveyard permissions have been evaluated.
    const auto hasAftermath = [](const rules::CardFace &f) {
        return rules::AltCastSpec::firstSupported(f, rules::AltCastSpec::Aftermath).kind != rules::AltCastSpec::None;
    };
    const bool aftermathThisHalf = hasAftermath(*spellFace);
    const bool aftermathOtherHalf =
        !aftermathThisHalf && std::any_of(script.faces.cbegin(), script.faces.cend(), hasAftermath);
    const bool castFromGrave = spell->getCastFromZone() == QLatin1String(ZoneNames::GRAVE);
    if (aftermathThisHalf && !castFromGrave) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                               QStringLiteral("aftermath half cast from the wrong zone"), QStringLiteral("mana"));
        return refusedPayment(
            result, QStringLiteral("%1 has Aftermath: it is cast only from the graveyard").arg(spellFace->name));
    }
    // CAST-OPTION: only the chosen option is priced. A permission's "without paying" waives the mana cost;
    // an alternative mana cost swaps the mana part; a graveyard keyword cost replaces or extends the cost.
    const bool freeThroughStatic =
        selectedOption && selectedOption->kind == serverrules::CastOptionKind::Permission && selectedOption->free;
    const QString permissionAltMana = selectedOption && selectedOption->kind == serverrules::CastOptionKind::Permission
                                          ? selectedOption->altMana
                                          : QString();
    bool keywordAltApplied = false;
    if (freeThroughStatic) {
        cost.mana = rules::ManaCost{};
        cost.empty = cost.parts.isEmpty() && !cost.tap && !cost.untap;
        result.issues << serverProse(QStringLiteral("cast.without_paying_mana_cost"),
                                     QStringLiteral("cast without paying its mana cost"));
    }
    if (!freeThroughStatic) {
        if (std::optional<CostPayResult> stop = applyGraveyardKeywordCost(ctx, keywordAltApplied)) {
            return stop;
        }
        if (std::optional<CostPayResult> stop = applySpecialZoneCastModes(ctx, keywordAltApplied)) {
            return stop;
        }
    }
    if (std::optional<CostPayResult> stop = checkAftermathOtherHalf(
            ctx, aftermathOtherHalf, castFromGrave, keywordAltApplied, freeThroughStatic, permissionAltMana)) {
        return stop;
    }
    // MAYPLAY-ALT: a `MayPlayAltManaCost$` static swaps the mana part; other costs and increases still
    // apply.
    if (!freeThroughStatic && !keywordAltApplied && !permissionAltMana.isEmpty()) {
        cost.mana = rules::ManaCost::parse(permissionAltMana);
        cost.empty = cost.mana.isEmpty() && cost.parts.isEmpty() && !cost.tap && !cost.untap;
        result.issues << serverProse(QStringLiteral("cast.alternative_mana_cost"),
                                     QStringLiteral("cast for the alternative mana cost %1"), {permissionAltMana});
    }
    if (request.wantsBuyback()) {
        castFacts.modes.insert(QStringLiteral("Buyback"));
    }
    // The price follows what the caster answered, before the sacrifice itself is made. Without an answer
    // it is not guessed.
    for (const QString &keyword : spellFace->keywords) {
        if (keyword.trimmed() == QLatin1String("Bargain")) {
            if (spell->getBargained() > 0 || spell->getExtraCostChoice() == 0) {
                castFacts.modes.insert(QStringLiteral("Bargain"));
            } else if (spell->getBargained() < 0) {
                castFacts.unclear.insert(QStringLiteral("Bargain"));
            }
        }
    }
    if (altSelected) {
        // The chosen alternative cost tells how the spell is cast, so a price that names `Spell.Dash`,
        // `Spell.Blitz` or `Spell.Surge` reads it.
        const QList<rules::AlternativeCostStatic> dashAlts = forcedAlt
                                                                 ? QList<rules::AlternativeCostStatic>{*forcedAlt}
                                                                 : rules::AlternativeCostStatic::forSpell(*spellFace);
        if (dashAlts.size() == 1) {
            if (dashAlts.first().dash) {
                castFacts.modes.insert(QStringLiteral("Dash"));
            }
            if (dashAlts.first().blitz) {
                castFacts.modes.insert(QStringLiteral("Blitz"));
            }
            if (dashAlts.first().surge) {
                castFacts.modes.insert(QStringLiteral("Surge"));
            }
        }
        if (dashAlts.size() == 1 && dashAlts.first().warp) {
            castFacts.modes.insert(QStringLiteral("Warp"));
        }
    }
    // CR 712.11a: a Disturb / More Than Meets the Eye cast is the back face, so the cost modifiers judge it
    // (its types, colors and mana value), not the front face the card sits as in the hand or graveyard.
    const rules::CardFace *pricedFace = spellFace;
    if (altSelected && !onBackFace && backFace) {
        const QList<rules::AlternativeCostStatic> backAlts = forcedAlt
                                                                 ? QList<rules::AlternativeCostStatic>{*forcedAlt}
                                                                 : rules::AlternativeCostStatic::forSpell(*spellFace);
        if (backAlts.size() == 1 && backAlts.first().castBack) {
            pricedFace = backFace;
            overlay.previewFace(backFace->name); // CR 712.11a: every later check reads the back face
        }
    }
    if (hasSquadOrOffspring(*spellFace)) {
        castFacts.kicks = 0; // the count pays Squad or Offspring: not a kicked spell (CR 702.33d)
    }
    changes = costChanges(game, *library, spell, player, *pricedFace, request.hasKicks || request.wantsBuyback(),
                          PricedFor::Spell, castFacts, request.assistAnswered ? request.assistAmount : -1);
    if (!changes.vetoer.isEmpty()) {
        result.costMayChange = true;
        result.issues << serverProse(QStringLiteral("cost.may_be_changed"),
                                     QStringLiteral("cost may be changed by %1; check the payment"), {changes.vetoer});
    }
    return std::nullopt;
}

/// Collects the candidate alternative costs (forced, printed, cleave, granted) and rejects ambiguous sets.
std::optional<CostPayResult>
gatherAlternativeCosts(TotalCostContext &ctx, bool fromGraveyard, QList<rules::AlternativeCostStatic> &alts)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &forcedAlt = ctx.forcedAlt;
    auto &spellFace = ctx.spellFace;
    auto &frontFace = ctx.frontFace;
    auto &onBackFace = ctx.onBackFace;
    auto &cleaveAlt = ctx.cleaveAlt;
    const auto &permissionMode = ctx.permissionMode;
    // ALT-COST: the payer chose one alternative cost; it is charged instead of the mana cost. The condition is
    // checked here and the payment refused when it doesn't hold; commander tax, cost modifiers, kicker and Buyback
    // still apply to what is left.
    if (!spellFace || spell->isOfferedAbility()) {
        return refusedPayment(result, QStringLiteral("an alternative cost is for spells: pay by hand"));
    }
    // The alternative costs are the front face's, also when the client already set the back face.
    if (forcedAlt) {
        alts = {*forcedAlt};
    } else {
        alts = rules::AlternativeCostStatic::forSpell(onBackFace ? *frontFace : *spellFace);
        if (cleaveAlt) {
            if (!alts.isEmpty()) {
                gaplog::noteResolveGap(
                    game, QStringLiteral("refused:alt-cost-choice"), spell->getName(), {}, {},
                    QStringLiteral("cleave beside another alternative cost: the payer can't pick which"),
                    QStringLiteral("mana"));
                return refusedPayment(result, QStringLiteral("alt-cost: cleave and another alternative cost can't "
                                                             "be told apart: pay by hand"));
            }
            const int cleaveIndex = rules::spellAbilityIndexForCast(*spellFace, true);
            rules::AlternativeCostStatic cleaveCost;
            cleaveCost.valid = true;
            cleaveCost.cost = rules::Cost::forSpell(*spellFace, spellFace->abilities[cleaveIndex]);
            alts.append(cleaveCost);
        }
        // GRAVEYARD-KEYWORDS: a Harmonize a Pump granted the card in the graveyard is offered like a printed one,
        // so the tap-a-creature reduction below reads it.
        if (const rules::AltCastSpec granted =
                grantedGraveyardAltOf(game, *library, spell, rules::AltCastSpec::Harmonize);
            granted.kind == rules::AltCastSpec::Harmonize) {
            rules::AlternativeCostStatic alt;
            alt.valid = true;
            alt.harmonize = true;
            alt.effectZone = QStringLiteral("Graveyard");
            alt.cost = granted.cost;
            alts.append(alt);
        }
        // ALT-COST-OTHERS: a permanent that lets its controller pay another cost for spells (Fist of Suns).
        if (const QList<rules::AlternativeCostStatic> granted = grantedAltCostsFor(game, *library, player, spell);
            !granted.isEmpty()) {
            if (!alts.isEmpty()) {
                gaplog::noteResolveGap(
                    game, QStringLiteral("refused:alt-cost-choice"), spell->getName(), {}, {},
                    QStringLiteral("a granted alternative cost beside the spell's own: the payer can't "
                                   "pick which"),
                    QStringLiteral("mana"));
                return refusedPayment(result, QStringLiteral("alt-cost: a granted alternative cost and the "
                                                             "spell's own are both possible: pay by hand"));
            }
            // Several sources (Fist of Suns + Rooftop Storm), or one whose cost can't be read (Dream Halls):
            // which one the payer means is not known, and an unreadable one can't be paid.
            if (granted.size() > 1 || !granted.first().isSupported()) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:alt-cost-choice"), spell->getName(), {}, {},
                                       QStringLiteral("several granted alternative costs, or one that can't be read"),
                                       QStringLiteral("mana"));
                return refusedPayment(result, QStringLiteral("alt-cost: several granted alternative costs or one "
                                                             "that isn't automated: pay by hand"));
            }
            alts = granted;
        }
    }
    // KW-MAYHEM / KW-HARMONIZE / KW-BLITZ: a card in a graveyard may be cast for one of those costs. The other
    // alternative costs were priced before this (Flashback, Escape), so they are not combined with a graveyard
    // cast.
    const bool graveyardAltOffered =
        std::any_of(alts.cbegin(), alts.cend(), [&](const rules::AlternativeCostStatic &alt) {
            return alt.mayhem || alt.harmonize || alt.castBack || alt.isCastMode(permissionMode);
        });
    if (fromGraveyard && !graveyardAltOffered) {
        return refusedPayment(result, QStringLiteral("alt-cost: not combined with a graveyard cast: pay by hand"));
    }
    if (alts.isEmpty()) {
        if (hasGrantedBlitz(game, *library, spell)) {
            return refusedPayment(result, QStringLiteral("blitz given by another card isn't automated: pay the "
                                                         "blitz cost by hand"));
        }
        return refusedPayment(result, QStringLiteral("this spell has no alternative cost"));
    }
    if (alts.size() > 1 && std::any_of(alts.cbegin(), alts.cend(), [](const rules::AlternativeCostStatic &alt) {
            return alt.dash || alt.impending || alt.prototype || alt.warp;
        })) {
        // The request only says "an alternative cost": with dash beside another, which one is meant is not known.
        gaplog::noteResolveGap(game, QStringLiteral("refused:alt-cost-choice"), spell->getName(), {}, {},
                               QStringLiteral("dash, impending, prototype or warp beside another alternative "
                                              "cost: the payer can't pick which"),
                               QStringLiteral("mana"));
        return refusedPayment(result,
                              QStringLiteral("alt-cost: dash, impending, prototype or warp beside another alternative "
                                             "cost: pay by hand"));
    }
    return std::nullopt;
}

/// Checks zone, cast-mode, selector and condition rules on candidate alternative costs and selects the first match.
std::optional<CostPayResult> selectAlternativeCost(TotalCostContext &ctx,
                                                   const QList<rules::AlternativeCostStatic> &alts,
                                                   const QString &castFrom,
                                                   bool fromGraveyard,
                                                   const rules::AlternativeCostStatic *&chosen)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &spellFace = ctx.spellFace;
    auto &onBackFace = ctx.onBackFace;
    const auto &permissionMode = ctx.permissionMode;
    QStringList unavailable;
    for (const rules::AlternativeCostStatic &alt : alts) {
        if (fromGraveyard && !alt.mayhem && !alt.harmonize && !alt.castBack && !alt.isCastMode(permissionMode)) {
            continue; // only Mayhem, Harmonize and a permitted cast mode work from a graveyard here
        }
        if (onBackFace && !alt.castBack) {
            unavailable << QStringLiteral("alt-cost: the back face is cast only for a Disturb or More Than Meets "
                                          "the Eye cost");
            continue;
        }
        if (!permissionMode.isEmpty() && !alt.isCastMode(permissionMode)) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cast-mode"), spell->getName(), {}, {},
                                   QStringLiteral("the permission is for the %1 cast only").arg(permissionMode),
                                   QStringLiteral("mana"));
            unavailable << QStringLiteral("alt-cost: the permission is for the %1 cast only").arg(permissionMode);
            continue;
        }
        if (alt.mutate && !serverrules::mutateLeavingSupported()) {
            // KW-MUTATE (CR 702.140): the merged card can't leave with its host yet (the zone-change split is a
            // later slice), so a mutate cast would lose it for the game: pay by hand until then.
            gaplog::noteResolveGap(game, QStringLiteral("refused:mutate"), spell->getName(), {}, {},
                                   QStringLiteral("mutate: a merged card can't yet leave with its host"),
                                   QStringLiteral("mana"));
            unavailable << QStringLiteral("mutate: merging isn't automated yet; pay by hand");
            continue;
        }
        if (!alt.isSupported()) {
            unavailable
                << QStringLiteral("alt-cost:unreadable: %1; pay by hand").arg(alt.reasons.join(QStringLiteral(", ")));
            continue;
        }
        const QString from = castFrom.isEmpty() ? QStringLiteral("hand") : castFrom;
        const QByteArray fromLatin = from.toLatin1();
        if (!zoneListHas(alt.effectZone, fromLatin.constData())) {
            unavailable << QStringLiteral("alt-cost: not from this zone");
            continue;
        }
        rules::Match holds = rules::Match::Yes;
        QString whyNot;
        if (!alt.validCardSelector.source.isEmpty() || !alt.saSelector.source.isEmpty()) {
            // The spell this alternative cost is for (`ValidCard$ Creature.Zombie`, `ValidSA$ Spell.Samurai`):
            // judged on the spell being cast, so another spell is not offered it.
            const rules::CardFacts spellFacts = serverrules::factsOf(*library, spell, true);
            holds =
                alt.validCardSelector.source.isEmpty() ? rules::Match::Yes : alt.validCardSelector.matches(spellFacts);
            if (holds == rules::Match::Yes && !alt.saSelector.source.isEmpty()) {
                rules::SpellAbilityFacts saFacts;
                saFacts.isSpell = true;
                saFacts.spell = spellFacts;
                holds = alt.saSelector.matches(saFacts);
            }
            if (holds != rules::Match::Yes) {
                whyNot = holds == rules::Match::No
                             ? QStringLiteral("alt-cost: this spell is not one it can be paid for")
                             : QStringLiteral("alt-cost: can't tell whether it applies to this spell; pay by "
                                              "hand");
            }
        } else if (alt.prowl) {
            // KW-PROWL (CR 702.76): needs a player dealt combat damage this turn by a creature sharing a type.
            holds = rules::prowlHolds(*game->getTurnHistory(), serverrules::factsOf(*library, spell, true),
                                      player->getPlayerId());
        } else if (alt.freerunning) {
            // KW-FREERUNNING (CR 702.173a): you dealt combat damage to a player this turn with an Assassin or
            // your commander.
            holds = rules::freerunningHolds(*game->getTurnHistory(), player->getPlayerId());
        } else if (alt.surge) {
            // KW-SURGE: an earlier spell was cast this turn by the caster (or a teammate; the server keeps no
            // teams). The spell being cast is skipped by its identity.
            holds = rules::surgeHolds(*game->getTurnHistory(), player->getPlayerId(), spell->getSerial(),
                                      spell->getZoneChanges());
        } else if (alt.mayhem) {
            // KW-MAYHEM: cast from a graveyard only if the card was discarded this turn.
            holds = game->getTurnHistory()->wasDiscarded(spell->getSerial()) ? rules::Match::Yes : rules::Match::No;
        } else if (alt.sneak) {
            // KW-SNEAK: only during the declare blockers step, and only by returning an unblocked attacker.
            if (game->turn().getActivePhase() != combat::DECLARE_BLOCKERS_PHASE) {
                holds = rules::Match::No;
                whyNot = QStringLiteral("sneak: cast it only during the declare blockers step");
            } else if (sneakAttackers(game, player).isEmpty()) {
                holds = rules::Match::No;
                whyNot = QStringLiteral("sneak: return an unblocked attacker you control");
            }
        } else if (alt.condition.conditional) {
            const QList<Server_Player *> players = serverrules::livePlayers(game);
            rules::BoardView board = serverrules::buildBoard(players, *library, player, spell,
                                                             serverrules::anyTypeChangingStatic(players, *library));
            // `Count$YouCastThisGame` asks about the spells cast before this one; its cast was recorded when it
            // went to the stack. A preview from another zone has not been recorded yet: nothing to take off.
            if (spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
                board.spellsCastThisGame && *board.spellsCastThisGame > 0) {
                --*board.spellsCastThisGame;
            }
            holds = alt.condition.evaluate(alt.condition.measure(board, spellFace->svars));
        }
        if (holds == rules::Match::Yes) {
            chosen = &alt;
            break;
        }
        if (!whyNot.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:sneak"), spell->getName(), {}, {}, whyNot,
                                   QStringLiteral("mana"));
            unavailable << whyNot;
        } else {
            unavailable << (holds == rules::Match::No
                                ? (alt.prowl ? QStringLiteral("prowl: no creature sharing a type dealt combat damage "
                                                              "to a player this turn")
                                   : alt.freerunning
                                       ? QStringLiteral("freerunning: you dealt no combat damage to a player this "
                                                        "turn with an Assassin or a commander")
                                   : alt.mayhem ? QStringLiteral("mayhem: this card wasn't discarded this turn")
                                                : QStringLiteral("alt-cost: its condition isn't met"))
                                : QStringLiteral("alt-cost: its condition can't be checked; pay by hand"));
        }
    }
    if (!chosen) {
        return refusedPayment(result, unavailable.join(QStringLiteral("; ")));
    }
    return std::nullopt;
}

/// Applies the chosen alternative cost, records its mode and reprices Bestow/Prototype/back-face casts.
std::optional<CostPayResult> applyAltCostModeAndReprice(TotalCostContext &ctx,
                                                        const rules::AlternativeCostStatic *chosen)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &altSourceRule = ctx.altSourceRule;
    auto &emergeAsked = ctx.emergeAsked;
    auto &sneakChosen = ctx.sneakChosen;
    auto &spellFace = ctx.spellFace;
    auto &changes = ctx.changes;
    auto &backFaceName = ctx.backFaceName;
    auto &cleaveAlt = ctx.cleaveAlt;
    auto &castFacts = ctx.castFacts;
    auto &awakenChosen = ctx.awakenChosen;
    cost = chosen->cost;
    if (chosen->lifeEqualsManaValue) {
        // The mana cost is not paid, so an X in it is 0 (CR 107.3b), also in the mana value paid as life.
        const bool manaCostHasX = rules::ManaCost::parse(spellFace->manaCost).xCount() > 0;
        const rules::CardFacts spellFacts = serverrules::factsOf(*library, spell, true);
        if (manaCostHasX && request.hasX && request.x != 0) {
            return refusedPayment(result, QStringLiteral("X must be 0 when the mana cost isn't paid"));
        }
        if (!spellFacts.cmcKnown) {
            return refusedPayment(result, QStringLiteral("alt-cost: the spell's mana value isn't known: pay by "
                                                         "hand"));
        }
        if (spellFacts.cmc > 0) {
            rules::CostPart life;
            life.kind = QStringLiteral("PayLife");
            life.amount = spellFacts.cmc;
            life.amountText = QString::number(life.amount);
            life.raw = QStringLiteral("PayLife<%1>").arg(life.amount);
            cost.parts.append(life);
            cost.empty = false;
        }
        if (manaCostHasX) {
            result.xValue = 0;
            result.xCharged = true;
        }
    }
    if (cost.mana.xCount() > 0 && !request.hasX) {
        // X-PAID: an X in the alternative cost needs the payer's X (the announced one when the printed cost has X).
        return refusedPayment(result,
                              QStringLiteral("the alternative cost has X: send x to choose it, or pay by hand"));
    }
    result.altCharged = true;
    result.altCostKind = chosen->prowl                 ? QStringLiteral("Prowl")
                         : chosen->sneak               ? QStringLiteral("Sneak")
                         : chosen->mayhem              ? QStringLiteral("Mayhem")
                         : chosen->warp                ? QStringLiteral("Warp")
                         : chosen->freerunning         ? QStringLiteral("Freerunning")
                         : !chosen->castMode.isEmpty() ? chosen->castMode
                                                       : QString();
    if (chosen->manaRestriction.present) {
        altSourceRule = chosen->manaRestriction;
    }
    emergeAsked = chosen->emerge;
    sneakChosen = chosen->sneak;
    // One alternative cost, one mode (CR 118.9a).
    result.charged.mode = cleaveAlt                                           ? CastMode::Cleave
                          : chosen->evoke                                     ? CastMode::Evoke
                          : chosen->surge                                     ? CastMode::Surge
                          : chosen->blitz                                     ? CastMode::Blitz
                          : chosen->dash                                      ? CastMode::Dash
                          : chosen->impending                                 ? CastMode::Impend
                          : chosen->bestow                                    ? CastMode::Bestow
                          : chosen->warp                                      ? CastMode::Warp
                          : chosen->castMode == QLatin1String("Web-slinging") ? CastMode::WebSling
                          : chosen->prototype                                 ? CastMode::Prototype
                          : chosen->overload                                  ? CastMode::Overload
                          : chosen->mutate                                    ? CastMode::Mutate
                          : chosen->castBack                                  ? CastMode::BackFace
                                                                              : CastMode::Alternative;
    if (chosen->bestow) {
        spell->setCastMode(CastMode::Bestow);
        serverrules::invalidateActiveEvalCache(game); // the printed face is cached per card
        if (spellFace && library) {
            // The price was first read off the creature face: read it again off the Aura spell.
            if (const rules::CardFace *aura = serverrules::faceOf(*library, spell)) {
                spellFace = aura;
            }
            const QString earlierVeto = changes.vetoer;
            changes = costChanges(game, *library, spell, player, *spellFace, request.hasKicks || request.wantsBuyback(),
                                  PricedFor::Spell, castFacts, request.assistAnswered ? request.assistAmount : -1);
            if (changes.vetoer != earlierVeto) {
                const auto warning = [](const QString &vetoer) {
                    return serverProse(QStringLiteral("cost.may_be_changed"),
                                       QStringLiteral("cost may be changed by %1; check the payment"), {vetoer});
                };
                result.issues.removeAll(warning(earlierVeto));
                result.costMayChange = !changes.vetoer.isEmpty();
                if (result.costMayChange) {
                    result.issues << warning(changes.vetoer);
                }
            }
        }
    }
    if (chosen->prototype) {
        spell->setCastMode(CastMode::Prototype);
        // Faces and facts read so far were cached for the full-size card; read them again.
        serverrules::invalidateActiveEvalCache(game);
        if (spellFace && library) {
            // The price was first read off the full-size face: read it again off the prototype.
            changes = costChanges(game, *library, spell, player, *spellFace, request.hasKicks || request.wantsBuyback(),
                                  PricedFor::Spell, castFacts);
            if (!changes.vetoer.isEmpty() && !result.costMayChange) {
                result.costMayChange = true;
                result.issues << serverProse(QStringLiteral("cost.may_be_changed"),
                                             QStringLiteral("cost may be changed by %1; check the payment"),
                                             {changes.vetoer});
            }
        }
    }
    if (chosen->castBack) {
        if (backFaceName.isEmpty() || spell->getFaceDown()) {
            return refusedPayment(result, QStringLiteral("alt-cost: this card has no back face to cast: pay by "
                                                         "hand"));
        }
        result.charged.backFace = backFaceName;
    }
    awakenChosen = chosen->awaken;

    if (chosen->surge) {
        castFacts.modes.insert(QStringLiteral("Surge"));
    }
    if (!chosen->castMode.isEmpty()) {
        castFacts.modes.insert(chosen->castMode);
    }
    if (chosen->blitz) {
        castFacts.modes.insert(QStringLiteral("Blitz"));
    }
    {
        QStringList written;
        for (const rules::ManaShard &shard : chosen->cost.mana.shards) {
            written << shard.text;
        }
        for (const rules::CostPart &part : chosen->cost.parts) {
            written << part.raw;
        }
        for (const rules::AltCostPick &pick : chosen->picks) {
            written << pick.raw;
        }
        result.altCostText = written.isEmpty() ? QStringLiteral("0") : written.join(QLatin1Char(' '));
    }
    return std::nullopt;
}

/// Resolves an alternative cost's opponent-life or card pick (including Sneak defender and tap overlap checks).
std::optional<CostPayResult> resolveAltCostPick(TotalCostContext &ctx, const rules::AlternativeCostStatic *chosen)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &selectedOption = ctx.selectedOption;
    auto &altPickIsOwn = ctx.altPickIsOwn;
    auto &spellFace = ctx.spellFace;
    auto &altPickSpec = ctx.altPickSpec;
    auto &altChosen = ctx.altChosen;
    auto &altNeeded = ctx.altNeeded;
    auto &tappedForCost = ctx.tappedForCost;
    if (!chosen->picks.isEmpty()) {
        // ALT-COST-PICK: a card or opponent part of the cost. Asked with a prompt when the request has no picks
        // yet.
        const rules::AltCostPick &pick = chosen->picks.first();
        altPickSpec = pick;
        altPickIsOwn = !selectedOption || selectedOption->kind != serverrules::CastOptionKind::GrantedAlternative;
        if (pick.kind == rules::AltCostPick::OpponentGainsLife) {
            QList<Server_Player *> opponents;
            for (Server_Player *other : serverrules::liveOpponents(game, player)) {
                // `Player.Other`: every other player gains the life, so none of them is skipped.
                if (pick.eachOther || serverrules::canGainLife(other)) {
                    opponents.append(other);
                }
            }
            if (opponents.isEmpty()) {
                return refusedPayment(result,
                                      QStringLiteral("alt-cost: there is no opponent to gain life: pay by hand"));
            }
            if (pick.eachOther) {
                // No choice to make: each of them gains it (undo takes back each one's gain).
                for (Server_Player *other : opponents) {
                    altChosen << other->getPlayerId();
                }
            } else if (request.hasAltPicks) {
                bool found = false;
                for (Server_Player *other : opponents) {
                    found = found || (request.altPicks.size() == 1 && other->getPlayerId() == request.altPicks.first());
                }
                if (!found) {
                    return refusedPayment(result, QStringLiteral("alt-cost: that player can't gain the life"));
                }
                altChosen = request.altPicks;
            } else if (opponents.size() == 1) {
                altChosen << opponents.first()->getPlayerId();
            } else {
                altNeeded.needed = true;
                altNeeded.players = true;
                altNeeded.count = 1;
                altNeeded.text =
                    QStringLiteral("Choose an opponent to gain %1 life for %2").arg(pick.count).arg(result.cardName);
                for (Server_Player *other : opponents) {
                    altNeeded.options.append(
                        {other->getPlayerId(), other->getPlayerName(), other->getPlayerId(), QString()});
                }
            }
        } else {
            QList<Server_Card *> candidates = altPickCards(game, player, *library, pick, spell);
            candidates.removeAll(spell); // a spell can't pay for itself
            if (pick.kind == rules::AltCostPick::Tap) {
                // A permanent this payment taps for mana (or convoke) can't be tapped for the cost as well.
                QSet<int> tappedForMana(request.convokePicks.cbegin(), request.convokePicks.cend());
                for (const CostPayRequest::Tap &tap : request.taps) {
                    tappedForMana.insert(tap.cardId);
                }
                candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                                [&tappedForMana](const Server_Card *card) {
                                                    return tappedForMana.contains(card->getId());
                                                }),
                                 candidates.end());
            }
            if (candidates.size() < pick.count) {
                return refusedPayment(
                    result, QStringLiteral("alt-cost: %1 isn't there to pay with: pay by hand").arg(pick.raw));
            }
            const QString pickProblem =
                resolveCardPick(player, pick, candidates, request, result.cardName, altChosen, altNeeded);
            if (!pickProblem.isEmpty()) {
                return refusedPayment(result, pickProblem);
            }
            if (chosen->sneak && !altNeeded.needed && !altChosen.isEmpty() && spellFace &&
                serverrules::isPermanentFace(*spellFace)) {
                // KW-SNEAK: the permanent enters tapped and attacking, so the defender of the returned attacker
                // must still be there for that enter state.
                const CombatAttack *attack = game->getCombat().findAttack(player->getPlayerId(), altChosen.first());
                bool defenderLive = false;
                for (Server_Player *other : serverrules::livePlayers(game)) {
                    defenderLive = defenderLive || (attack && other->getPlayerId() == attack->defenderPlayerId);
                }
                if (!attack || !defenderLive) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:sneak"), spell->getName(), {}, {},
                                           QStringLiteral("the returned attacker's defender is gone"),
                                           QStringLiteral("mana"));
                    return refusedPayment(result, QStringLiteral("sneak: the attacker's defender is gone, so the "
                                                                 "permanent can't enter attacking: pay by hand"));
                }
            }
            if (pick.kind == rules::AltCostPick::Tap) {
                tappedForCost = QSet<int>(altChosen.cbegin(), altChosen.cend());
                if (candidates.size() == pick.count) {
                    for (const Server_Card *card : candidates) {
                        tappedForCost.insert(card->getId()); // all of them are needed
                    }
                }
            }
        }
    }
    return std::nullopt;
}

/// Applies Emerge sacrifice mana-value reductions and Shoal Announce$ X cmcEQX values.
std::optional<CostPayResult> applyEmergeAndShoalX(TotalCostContext &ctx, const rules::AlternativeCostStatic *chosen)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &changes = ctx.changes;
    auto &altPickSpec = ctx.altPickSpec;
    auto &altChosen = ctx.altChosen;
    auto &altNeeded = ctx.altNeeded;
    // KW-EMERGE: the sacrificed permanent's mana value comes off the generic mana of the cost (CR 702.119). The
    // pick is made before any mana is paid, so the price is known when the pool is charged; a mana value that
    // can't be read refuses the payment rather than charging the full price.
    if (chosen->emerge && altPickSpec && !altNeeded.needed && !altChosen.isEmpty() && library) {
        Server_CardZone *emergeTable = player->getZones().value(ZoneNames::TABLE, nullptr);
        const Server_Card *sacrificed = emergeTable ? emergeTable->getCard(altChosen.first()) : nullptr;
        const rules::CardFacts facts =
            sacrificed ? serverrules::factsOf(*library, sacrificed, true) : rules::CardFacts();
        if (!sacrificed || !facts.cmcKnown || sacrificed->getFaceDown()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:emerge"), spell->getName(), {}, {},
                                   QStringLiteral("the sacrificed permanent's mana value is not known"),
                                   QStringLiteral("mana"));
            return refusedPayment(result, QStringLiteral("emerge: the sacrificed permanent's mana value can't be "
                                                         "read: pay by hand"));
        }
        changes.modifiers.append(rules::CostModifier::fromEmergeSacrifice(facts.cmc));
        changes.adjustments.append({sacrificed->getId(), sacrificed->getName(), false});
        result.issues << serverProse(QStringLiteral("cost.emerge_reduced"),
                                     QStringLiteral("emerge: %1 is sacrificed, the cost is %2 less"),
                                     {sacrificed->getName(), QString::number(qMax(0, facts.cmc))});
    }
    // SHOAL-X: `Announce$ X` with a `cmcEQX` pick: the X is the mana value of the card the payer exiled, and the
    // spell's effect reads it back as `Count$xPaid`.
    if (chosen->announcesX && altPickSpec && altPickSpec->cmcEqualsX && !altChosen.isEmpty() && !altNeeded.needed &&
        library) {
        const int pickedId = altChosen.first();
        Server_CardZone *from = player->getZones().value(
            altPickSpec->kind == rules::AltCostPick::ExileFromGrave ? ZoneNames::GRAVE
            : altPickSpec->kind == rules::AltCostPick::ExileFromHand || altPickSpec->kind == rules::AltCostPick::Discard
                ? ZoneNames::HAND
                : ZoneNames::TABLE,
            nullptr);
        const Server_Card *picked = from ? from->getCard(pickedId) : nullptr;
        if (picked) {
            const rules::CardFacts facts = serverrules::factsOf(*library, picked, true);
            if (facts.cmcKnown) {
                result.xValue = facts.cmc;
                result.xCharged = true;
            }
        }
    }
    return std::nullopt;
}

/// Handles the optional Harmonize creature-tap prompt and power cost reduction.
std::optional<CostPayResult> applyHarmonizeTap(TotalCostContext &ctx, const rules::AlternativeCostStatic *chosen)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &harmonizeTapId = ctx.harmonizeTapId;
    auto &harmonizeAsked = ctx.harmonizeAsked;
    auto &changes = ctx.changes;
    auto &altNeeded = ctx.altNeeded;
    auto &tappedForCost = ctx.tappedForCost;
    // KW-HARMONIZE: while casting it you may tap a creature you control to reduce that cost by its power. The
    // pick goes through the cost prompt (an optional one: none is a valid answer), the reduction is a generic
    // CostModifier, and the tap is recorded with the payment so undo untaps it. It is asked first, by itself: a
    // spell that also has Convoke, Improvise or Delve asks for those next, for what is left of the cost, and the
    // creature tapped here is not offered again (CR 702.51b: convoke applies once the total cost is known).
    if (chosen->harmonize && library) {
        QList<Server_Card *> candidates;
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            if (card == spell || card->getTapped()) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*library, card, true);
            if (facts.typesKnown && facts.types.contains(QStringLiteral("Creature")) && facts.powerKnown) {
                candidates.append(card);
            }
        }
        if (request.harmonizeAnswered) {
            if (request.harmonizePick >= 0) {
                harmonizeTapId = request.harmonizePick;
                bool known = false;
                for (const Server_Card *card : candidates) {
                    known = known || card->getId() == harmonizeTapId;
                }
                if (!known) {
                    return refusedPayment(
                        result, QStringLiteral("harmonize: that creature can't be tapped for it: pay by hand"));
                }
                for (const CostPayRequest::Tap &tap : request.taps) {
                    if (tap.cardId == harmonizeTapId) {
                        return refusedPayment(result,
                                              QStringLiteral("harmonize: that creature is also tapped for mana: "
                                                             "pay by hand"));
                    }
                }
                tappedForCost.insert(harmonizeTapId); // not offered again as a mana source
            }
        } else if (!request.preview && !request.hasPayment && !candidates.isEmpty()) {
            CostPayResult::AltPickNeeded tapNeeded;
            tapNeeded.harmonize = true; // optional: none may be picked
            tapNeeded.count = 1;
            tapNeeded.text =
                QStringLiteral("Tap a creature to reduce the harmonize cost of %1 by its power?").arg(result.cardName);
            for (const Server_Card *card : candidates) {
                const bool tapsForMana =
                    std::any_of(request.taps.cbegin(), request.taps.cend(),
                                [card](const CostPayRequest::Tap &tap) { return tap.cardId == card->getId(); });
                if (tapsForMana) {
                    continue; // this payment already taps it for mana or to convoke
                }
                const int power = serverrules::factsOf(*library, card, true).power;
                tapNeeded.options.append({card->getId(),
                                          QStringLiteral("%1 (power %2)").arg(card->getName()).arg(power),
                                          player->getPlayerId(), QString(ZoneNames::TABLE)});
            }
            if (!tapNeeded.options.isEmpty()) {
                // Only a question that is asked is kept: a later one (Gift) fills altNeeded for itself.
                tapNeeded.needed = true;
                altNeeded = tapNeeded;
                harmonizeAsked = true;
            }
        }
        if (harmonizeTapId >= 0) {
            const Server_Card *tapped = serverrules::tableCard(game, player->getPlayerId(), harmonizeTapId);
            if (!tapped) {
                return refusedPayment(result,
                                      QStringLiteral("harmonize: the creature is no longer there: pay by hand"));
            }
            const int power = serverrules::factsOf(*library, tapped, true).power;
            changes.modifiers.append(rules::CostModifier::fromHarmonizeTap(power));
            changes.adjustments.append({harmonizeTapId, tapped->getName(), false});
            result.issues << serverProse(QStringLiteral("cost.harmonize_reduced"),
                                         QStringLiteral("harmonize: %1 taps, the cost is %2 less"),
                                         {tapped->getName(), QString::number(qMax(0, power))});
        }
    }
    return std::nullopt;
}

/// Validates, selects and applies the spell's chosen alternative cost and its associated picks/reductions.
std::optional<CostPayResult> resolveAndApplyAlternativeCost(TotalCostContext &ctx)
{
    const QString castFrom = ctx.spell->getCastFromZone();
    const bool fromGraveyard = castFrom == QLatin1String(ZoneNames::GRAVE);
    QList<rules::AlternativeCostStatic> alts;
    if (std::optional<CostPayResult> stop = gatherAlternativeCosts(ctx, fromGraveyard, alts)) {
        return stop;
    }
    const rules::AlternativeCostStatic *chosen = nullptr;
    if (std::optional<CostPayResult> stop = selectAlternativeCost(ctx, alts, castFrom, fromGraveyard, chosen)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = applyAltCostModeAndReprice(ctx, chosen)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = resolveAltCostPick(ctx, chosen)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = applyEmergeAndShoalX(ctx, chosen)) {
        return stop;
    }
    return applyHarmonizeTap(ctx, chosen);
}

/// Resolves Escape, Retrace and Jump-start graveyard exile/discard/return picks.
std::optional<CostPayResult> resolveGraveyardCostPick(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &selectedOption = ctx.selectedOption;
    auto &altPickIsOwn = ctx.altPickIsOwn;
    auto &altPickSpec = ctx.altPickSpec;
    auto &altChosen = ctx.altChosen;
    auto &altNeeded = ctx.altNeeded;
    auto &graveyardPick = ctx.graveyardPick;
    // Escape / Retrace / Jump-start: the extra cards are exiled or discarded as part of the cost. Too few of
    // them, and the cast stays as it was for Escape (priced, the exile left to the player); a discard the cast
    // can't make is refused, since paying only the mana would be the wrong cost.
    const QList<Server_Card *> candidates = altPickCards(game, player, *library, *graveyardPick, spell);
    if (candidates.size() < graveyardPick->count) {
        if (graveyardPick->kind == rules::AltCostPick::Discard ||
            graveyardPick->kind == rules::AltCostPick::ReturnToHand) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                   QStringLiteral("no card to discard or return for it"), QStringLiteral("mana"));
            return refusedPayment(
                result, QStringLiteral("%1: nothing to discard or return for it: pay by hand").arg(result.cardName));
        }
        result.issues << serverProse(QStringLiteral("cost.escape_exile_missing"),
                                     QStringLiteral("Escape: not enough matching cards in your graveyard (%1); "
                                                    "exile the cards by hand"),
                                     {rules::costInWords(graveyardPick->raw, result.cardName)});
    } else {
        altPickSpec = graveyardPick;
        altPickIsOwn = !selectedOption || !selectedOption->grantedKeyword;
        const QString pickProblem =
            resolveCardPick(player, *graveyardPick, candidates, request, result.cardName, altChosen, altNeeded);
        if (!pickProblem.isEmpty()) {
            return refusedPayment(result, pickProblem);
        }
    }
    return std::nullopt;
}

/// Adds a required or optional AlternateAdditionalCost choice (e.g. Bargain, Teamwork) to the total cost.
void applyExtraCostChoice(TotalCostContext &ctx)
{
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    auto &teamworkMin = ctx.teamworkMin;
    // 17b: `K:AlternateAdditionalCost` is a required additional cost with a choice, answered as the spell was cast
    // (openCastChoice). The chosen option is added to the cost before the pick part below is taken out of it. A free
    // cast for an alternative cost still pays it; a pick on top of an alternative cost is left in the cost and refused
    // by the plan.
    teamworkMin = 0; // KW-TEAMWORK: the tap pick takes any number of creatures with at least this total power
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost && costProblems.isEmpty()) {
        const rules::ExtraCostChoice extra = rules::ExtraCostChoice::forFace(*spellFace);
        if (extra.isSupported()) {
            const int chosen = spell->getExtraCostChoice();
            // Bargain is an optional additional cost: when unanswered (-1), treat it as "don't pay" for pricing.
            // This allows paying mana to succeed without sacrificing, and leaves extraCostChoice unset (-1) so resolve
            // can ask again.
            const bool isOptional = extra.optional;
            teamworkMin = (chosen == 0 && extra.teamworkPower > 0) ? extra.teamworkPower : 0;
            result.optionalCostCharged = isOptional && chosen == 0;
            if (chosen < 0 || chosen >= extra.options.size()) {
                if (isOptional && chosen < 0) {
                    // Optional cost unanswered: treat as "don't pay" and leave choice unset for resolve to ask again.
                } else {
                    costProblems << QStringLiteral("cost:extra-choice");
                    result.issues << serverProse(QStringLiteral("cast.choose_additional_cost"),
                                                 QStringLiteral("choose the additional cost first"));
                }
            } else {
                cost = cost.plus(extra.options.at(chosen));
                // The cost text stays readable: one generic shard ("2 G", not "1 G 1").
                cost.mana.foldGeneric();
            }
        }
    }
}

/// Adds Escalate, Entwine and Strive extra costs per chosen mode or target.
void applyModeOrTargetCosts(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    // 20: the extra cost per mode or target (W22-15's neighbour). Entwine charges once when the caster chose all modes
    // through the entwine option, Escalate once per mode beyond the first, Strive once per target beyond the first
    // (CR 702.41, 702.119, 702.38). Added before the pick part below, so a non-mana extra cost (Escalate's discard) is
    // asked as one pick of the whole count.
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost && costProblems.isEmpty()) {
        for (const rules::ModeOrTargetCost::Kind kind :
             {rules::ModeOrTargetCost::Escalate, rules::ModeOrTargetCost::Entwine, rules::ModeOrTargetCost::Strive}) {
            const rules::ModeOrTargetCost spec = rules::ModeOrTargetCost::firstSupported(*spellFace, kind);
            if (spec.kind == rules::ModeOrTargetCost::None) {
                continue;
            }
            int times = 0;
            if (kind == rules::ModeOrTargetCost::Strive) {
                int targets = 0;
                for (const Server_Arrow *arrow : player->getArrows()) {
                    if (arrow->getStartCard() == spell) {
                        ++targets;
                    }
                }
                if (targets == 0) {
                    // The target count is not known yet: never charge the printed cost for it.
                    gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                           QStringLiteral("the targets are not drawn yet"), QStringLiteral("mana"));
                    costProblems << QStringLiteral("cost:targets");
                    result.issues << serverProse(QStringLiteral("cast.draw_targets"),
                                                 QStringLiteral("draw the targets first"));
                    break;
                }
                times = targets - 1;
            } else {
                if (!spell->getCastModesChosen()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                           QStringLiteral("the modes are not chosen yet"), QStringLiteral("mana"));
                    costProblems << QStringLiteral("cost:modes");
                    result.issues << serverProse(QStringLiteral("cast.choose_modes"),
                                                 QStringLiteral("choose the spell's modes first"));
                    break;
                }
                if (kind == rules::ModeOrTargetCost::Entwine) {
                    times = spell->getCastModes().contains(rules::kEntwineModeKey) ? 1 : 0;
                } else {
                    int modes = 0;
                    for (const QString &mode : spell->getCastModes()) {
                        modes += mode == rules::kEntwineModeKey ? 0 : 1;
                    }
                    times = qMax(0, modes - 1);
                }
            }
            if (times > 0) {
                cost = rules::addExtraUseCost(cost, spec.cost, times);
            }
        }
    }
}

/// Adds the cost of each card spliced onto the spell.
void applySpliceCosts(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    // SPLICE (CR 702.46): each card spliced onto this spell adds its splice cost to the total, wherever the card
    // is by now. The offer matched them when the spell was cast; their lines are read again here for the costs.
    if (spellFace && library && !spell->isOfferedAbility() && !request.hasCost && costProblems.isEmpty() &&
        !spell->getSplicedCardIds().isEmpty()) {
        const rules::CardFacts spliceFacts = serverrules::factsOf(*library, spell, true);
        for (int index = 0; index < spell->getSplicedCardIds().size(); ++index) {
            const serverrules::FaceChoice splicedChoice = serverrules::splicedFaceOf(*library, spell, index);
            const rules::AltCastSpec spec =
                splicedChoice && spliceFacts.typesKnown
                    ? rules::AltCastSpec::firstSpliceFor(splicedChoice.script->faces[splicedChoice.face],
                                                         spliceFacts.types)
                    : rules::AltCastSpec();
            if (spec.kind != rules::AltCastSpec::Splice) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                       QStringLiteral("a card spliced onto it can't be read"), QStringLiteral("mana"));
                costProblems << QStringLiteral("cost:splice");
                result.issues << serverProse(QStringLiteral("cast.splice_unreadable"),
                                             QStringLiteral("a card spliced onto %1 can't be read: pay by hand"),
                                             {result.cardName});
                break;
            }
            cost = cost.plus(spec.cost);
        }
    }
}

/// Captures printed mana-cost facts and validates/substitutes an announced X in cost parts and modifiers.
std::optional<CostPayResult> resolveAnnouncedX(TotalCostContext &ctx)
{
    Server_Player *const player = ctx.player;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    const auto &lifeCause = ctx.lifeCause;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    auto &changes = ctx.changes;
    auto &printedCostHasX = ctx.printedCostHasX;
    auto &printedCostHasColorless = ctx.printedCostHasColorless;
    auto &printedCostColorlessSure = ctx.printedCostColorlessSure;
    auto &paidX = ctx.paidX;
    // MANA-FACTS: the cost as it stands before X is chosen, for restrictions about what the cost contains.

    printedCostHasX = cost.mana.xCount() > 0;
    const int lifeXParts = cost.lifeXCount();

    printedCostHasColorless = false;

    printedCostColorlessSure = true;
    for (const rules::ManaShard &shard : cost.mana.shards) {
        if (shard.kind == rules::ManaShard::Colorless) {
            printedCostHasColorless = true;
        } else if (shard.colors.contains(QLatin1Char('C'))) {
            printedCostColorlessSure = false; // a hybrid with {C}: not worded as {C} alone
        }
    }
    // X-PAID: any X in a cost part (counters, cards, permanents or life) is announced by the payer the same way as
    // mana X (CR 601.2b), and the payment records it with setXPaid. A `Sac<X/...>` "any number" cost still takes its
    // X from the cards picked when the payer sent no x (Plumb the Forbidden, Sword of the Ages); every other X part
    // needs the announced X.
    // An X the card defines itself (`SVar:X` other than `Count$xPaid`, e.g. Firestorm's `TargetedObjects$Amount` or
    // Araumi's `PlayerCountOpponents$Amount`) is not announced by the payer: it is worked out from that SVar, or the
    // part stays for the player to pay by hand.
    const QString xSvar = spellFace ? spellFace->svars.value(QStringLiteral("X")).trimmed() : QString();
    paidX = xSvar.isEmpty() || xSvar == QLatin1String("Count$xPaid");
    QList<int> xPartIndices;
    bool hasXPart = false;
    bool onlySacX = true;
    for (int i = 0; i < cost.parts.size(); ++i) {
        const rules::CostPart &part = cost.parts.at(i);
        if (!part.amountIsX || part.isLoyaltyX() || !paidX) {
            continue; // LOYALTY-X is paid and recorded by the loyalty path below
        }
        hasXPart = true;
        xPartIndices.append(i);
        if (rules::classifyCostPart(part).kind != rules::CostPartKind::Sacrifice) {
            onlySacX = false;
        }
    }
    // A raise static can add an X-sized cost part or mana shard (Waterbend<X>, Crashing Wave): the announced
    // X pays those too and is what `Count$xPaid` reads at resolve. Only when the modifier's own X is the announced
    // X: Liesa's `PayLife<X>` with `Count$CommanderCastFromCommandZone` defines its X itself and stays manual.
    bool extraHasXPart = false;
    for (const rules::CostModifier &mod : changes.modifiers) {
        if (!mod.xPartsAreAnnounced) {
            continue;
        }
        extraHasXPart = extraHasXPart || mod.colors.xCount() > 0 || mod.addMana.xCount() > 0 ||
                        std::any_of(mod.extraParts.cbegin(), mod.extraParts.cend(),
                                    [](const rules::CostPart &part) { return part.amountIsX; });
    }
    const bool hasAnyX = printedCostHasX || lifeXParts > 0 || hasXPart || extraHasXPart;
    const bool legacySacX = hasAnyX && !printedCostHasX && lifeXParts == 0 && hasXPart && onlySacX && !request.hasX;
    if (request.hasX && costProblems.isEmpty() && hasAnyX) {
        int maxX = kMaxX;
        if (cost.mana.xCount() > 0) {
            maxX = qMin(maxX, kMaxX / cost.mana.xCount());
        }
        if (lifeXParts > 0) {
            // `PayLife<X>`: X is paid as life, so it is 0 up to the life the player can pay (CR 119.4).
            maxX = qMin(maxX, serverrules::payableLife(player, lifeCause) / lifeXParts);
        }
        const Server_Card *xSource = spell->isOfferedAbility() ? spell->getOfferedTriggerSource() : nullptr;
        const Server_CardZone *xTable = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const int index : xPartIndices) {
            const rules::CostPart &part = cost.parts.at(index);
            if (part.kind != QLatin1String("SubCounter") || part.selector == QLatin1String("LOYALTY")) {
                continue;
            }
            const bool own = part.description.isEmpty() || part.description == QLatin1String("CARDNAME") ||
                             part.description == QLatin1String("NICKNAME");
            if (own && xSource && xTable && xSource->getZone() == xTable) {
                maxX = qMin(maxX, xSource->getCounters().value(xSource->counterIdForType(part.selector), 0));
            }
        }
        if (request.x < 0 || request.x > maxX) {
            return refusedPayment(result, QStringLiteral("X must be between 0 and %1").arg(maxX));
        }
        // `XMin<N>` ("X can't be 0"): the announced X must reach the cost's minimum.
        if (request.x < cost.xMin) {
            return refusedPayment(result, QStringLiteral("X must be at least %1").arg(cost.xMin));
        }
        // X-PAID: the payer chose X, so every X in the cost is that amount.
        cost = cost.withX(request.x);
        for (rules::CostModifier &mod : changes.modifiers) {
            if (!mod.xPartsAreAnnounced) {
                continue;
            }
            if (!mod.extraParts.isEmpty()) {
                rules::Cost parts;
                parts.parts = mod.extraParts;
                mod.extraParts = parts.withX(request.x).parts;
            }
            if (!mod.addMana.isEmpty()) {
                rules::Cost mana;
                mana.mana = mod.addMana;
                mod.addMana = mana.withX(request.x).mana;
            }
            if (!mod.colors.isEmpty()) {
                rules::Cost colors;
                colors.mana = mod.colors;
                mod.colors = colors.withX(request.x).mana;
            }
        }
        if (request.x == 0) {
            // An X of zero asks for no cards, counters or life: drop those parts so the plan pays the rest.
            for (int i = xPartIndices.size() - 1; i >= 0; --i) {
                if (xPartIndices.at(i) < cost.parts.size()) {
                    cost.parts.removeAt(xPartIndices.at(i));
                }
            }
            cost.empty = cost.mana.isEmpty() && cost.parts.isEmpty() && !cost.tap && !cost.untap;
        }
        result.xCharged = true;
        result.xValue = request.x;
    } else if (costProblems.isEmpty() && hasAnyX && !request.hasPayment && !legacySacX) {
        result.issues << serverProse(QStringLiteral("cost.x_not_sent"),
                                     QStringLiteral("the cost has X: send x to choose it, or pay by hand"));
    }
    return std::nullopt;
}

/// Filters candidates, validates sent picks or builds the prompt, and records tappedForCost for a single cost pick.
std::optional<CostPayResult> resolveSinglePickCandidates(TotalCostContext &ctx, const rules::AltCostPick &pick)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &altChosen = ctx.altChosen;
    auto &altNeeded = ctx.altNeeded;
    auto &tappedForCost = ctx.tappedForCost;
    QList<Server_Card *> candidates = altPickCards(game, player, *library, pick, spell);
    const qsizetype available = candidates.size();
    bool neededForMana = false;
    if (pick.kind == rules::AltCostPick::Tap) {
        // A permanent this payment taps for mana (or convoke) can't be tapped for the cost as well.
        QSet<int> tappedForMana(request.convokePicks.cbegin(), request.convokePicks.cend());
        tappedForMana.unite(tappedForCost); // a creature tapped for harmonize
        for (const CostPayRequest::Tap &tap : request.taps) {
            tappedForMana.insert(tap.cardId);
        }
        candidates.erase(
            std::remove_if(candidates.begin(), candidates.end(),
                           [&tappedForMana](const Server_Card *card) { return tappedForMana.contains(card->getId()); }),
            candidates.end());
        neededForMana = candidates.size() < available;
    }
    if (pick.anyCount) {
        // KW-TEAMWORK: a creature whose power can't be read is not offered.
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                        [&](const Server_Card *card) {
                                            int power = 0;
                                            return !currentPowerOf(*library, card, power);
                                        }),
                         candidates.end());
    }
    QList<int> candidateIds;
    for (const Server_Card *candidate : candidates) {
        candidateIds.append(candidate->getId());
    }
    int offeredPower = 0;
    if (pick.anyCount
            ? (!totalPowerOf(*library, candidates, candidateIds, offeredPower) || offeredPower < pick.minTotalPower)
        : pick.countsX ? false
                       : candidates.size() < pick.count) {
        result.optionalCostGone = result.optionalCostCharged && !neededForMana;
        return refusedPayment(result, QStringLiteral("%1 isn't there to pay with: pay by hand").arg(pick.raw));
    }
    if (request.hasAltPicks) {
        QSet<int> seen;
        bool ok = pick.countsX || request.altPicks.size() == pick.count;
        if (pick.anyCount) {
            int chosenPower = 0;
            ok = !request.altPicks.isEmpty() && totalPowerOf(*library, candidates, request.altPicks, chosenPower) &&
                 chosenPower >= pick.minTotalPower;
        }
        for (const int id : request.altPicks) {
            bool known = false;
            for (const Server_Card *candidate : candidates) {
                known = known || candidate->getId() == id;
            }
            ok = ok && known && !seen.contains(id);
            seen.insert(id);
        }
        if (!ok) {
            return refusedPayment(result, QStringLiteral("the chosen cards can't pay %1").arg(pick.raw));
        }
        altChosen = request.altPicks;
    } else if (!pick.countsX || !candidates.isEmpty()) {
        altNeeded.needed = true;
        altNeeded.count = pick.anyCount || pick.countsX ? int(candidates.size()) : pick.count;
        altNeeded.anyCount = pick.anyCount;
        altNeeded.anyNumber = pick.countsX;
        altNeeded.text =
            QStringLiteral("Choose %1 card(s) to %2 for %3")
                .arg(pick.anyCount  ? QStringLiteral("creatures with total power %1 or more").arg(pick.minTotalPower)
                     : pick.countsX ? QStringLiteral("any number of")
                                    : QString::number(pick.count))
                .arg(pick.kind == rules::AltCostPick::Discard  ? QStringLiteral("discard")
                     : pick.kind == rules::AltCostPick::Reveal ? QStringLiteral("reveal")
                     : pick.kind == rules::AltCostPick::Behold ? QStringLiteral("behold")
                     : pick.kind == rules::AltCostPick::Tap    ? QStringLiteral("tap")
                     : pick.kind == rules::AltCostPick::ReturnToHand
                         ? (pick.exileDestination ? QStringLiteral("exile") : QStringLiteral("return to your hand"))
                     : pick.kind == rules::AltCostPick::ExileFromGrave ? QStringLiteral("exile from your graveyard")
                     : pick.kind == rules::AltCostPick::ExileFromHand  ? QStringLiteral("exile from your hand")
                     : pick.kind == rules::AltCostPick::Unattach       ? QStringLiteral("unattach")
                                                                       : QStringLiteral("sacrifice"),
                     result.cardName);
        const QString zoneName =
            pick.kind == rules::AltCostPick::Discard ? QString(ZoneNames::HAND)
            : pick.kind == rules::AltCostPick::ExileFromHand || pick.kind == rules::AltCostPick::Reveal
                ? QString(ZoneNames::HAND)
            : pick.kind == rules::AltCostPick::ExileFromGrave ? QString(ZoneNames::GRAVE)
                                                              : QString(ZoneNames::TABLE);
        for (const Server_Card *candidate : candidates) {
            // Behold takes a hand card or a permanent: each option says where its card is.
            const QString eachZone = pick.kind == rules::AltCostPick::Behold && candidate->getZone()
                                         ? candidate->getZone()->getName()
                                         : zoneName;
            altNeeded.options.append({candidate->getId(), candidate->getName(), player->getPlayerId(), eachZone});
        }
    }
    if (pick.kind == rules::AltCostPick::Tap) {
        tappedForCost.unite(QSet<int>(altChosen.cbegin(), altChosen.cend()));
        if (!pick.anyCount && candidates.size() == pick.count) {
            for (const Server_Card *card : candidates) {
                tappedForCost.insert(card->getId()); // all of them are needed
            }
        }
    }
    return std::nullopt;
}

/// Extracts and resolves a single sacrifice/discard/exile/tap/unattach pick part (including SAC-X-SELF).
std::optional<CostPayResult> resolveSingleCostPick(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &altSelected = ctx.altSelected;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &altPickSpec = ctx.altPickSpec;
    auto &altChosen = ctx.altChosen;
    auto &teamworkMin = ctx.teamworkMin;
    auto &abilityPicked = ctx.abilityPicked;
    auto &paidX = ctx.paidX;
    auto &sacSelfToo = ctx.sacSelfToo;
    // COST-PAID-LKI: an activated ability whose cost sacrifices or discards cards, or a spell whose own cost has
    // exactly one sacrifice. The part is taken out of the cost the pool pays, the payer picks the cards (or it is the
    // source itself), and the cards' last-known facts go on the token.
    const auto pickPartsOf = [](const rules::Cost &paid) { return effecthandlers::costPickParts(paid); };
    bool spellSacPicked = false;
    if (!spell->isOfferedAbility() && !request.hasCost && !altSelected && costProblems.isEmpty() && library) {
        spellSacPicked = pickPartsOf(cost) == 1;
    }

    abilityPicked = false;
    sacSelfToo = false;
    if ((spell->isOfferedAbility() || spellSacPicked) && !request.hasCost && !altSelected && costProblems.isEmpty() &&
        library) {
        int pickParts = pickPartsOf(cost);
        // SAC-X-SELF: an activated ability's `Sac<1/CARDNAME> Sac<N/Valid>` (Sword of the Ages, Emrakul's Evangel):
        // the source is sacrificed with the permanents the pick takes. The self part is taken out here and its card
        // added to the sacrificed set after the pick; X (when the other part is `Sac<X/...>`) is its picked count.
        if (pickParts == 2 && spell->isOfferedAbility()) {
            int selfIndex = -1;
            int otherIndex = -1;
            for (int i = 0; i < cost.parts.size(); ++i) {
                const rules::CostPart &part = cost.parts.at(i);
                if (rules::classifyCostPart(part).kind != rules::CostPartKind::Sacrifice) {
                    continue;
                }
                if (part.amountText.trimmed() == QLatin1String("1") && rules::classifyCostPart(part).refersToSource) {
                    if (selfIndex < 0) {
                        selfIndex = i;
                    }
                } else if (otherIndex < 0) {
                    otherIndex = i;
                }
            }
            if (selfIndex >= 0 && otherIndex >= 0) {
                sacSelfToo = true;
                cost.parts.removeAt(selfIndex);
                pickParts = 1;
            }
        }
        if (pickParts == 1) {
            rules::AltCostPick pick;
            QStringList why;
            for (const rules::CostPart &part : cost.parts) {
                if (part.kind == QLatin1String("Unattach") &&
                    part.amountText.trimmed().startsWith(QLatin1String("OriginalHost"))) {
                    // UNATTACH-COST: paid by taking the granting card off; no pick is asked.
                    pick.kind = rules::AltCostPick::Unattach;
                    pick.originalHost = true;
                    pick.count = 1;
                    pick.raw = part.raw;
                    abilityPicked = true;
                    continue;
                }
                // A `;` in a pick selector is Forge's "or": the first kind is the pick, the rest are alternatives
                // the candidates are matched against too.
                const QStringList kinds = rules::splitTrimmed(part.selector, QLatin1Char(';'));
                if (kinds.size() > 1) {
                    rules::CostPart first = part;
                    first.selector = kinds.first();
                    rules::AltCostPick unionPick;
                    QStringList firstWhy;
                    bool everyKind = rules::AltCostPick::fromAbilityCostPart(first, unionPick, firstWhy);
                    for (qsizetype i = 1; everyKind && i < kinds.size(); ++i) {
                        rules::CostPart next = part;
                        next.selector = kinds[i];
                        rules::AltCostPick parsed;
                        QStringList nextWhy;
                        everyKind =
                            rules::AltCostPick::fromAbilityCostPart(next, parsed, nextWhy) && parsed.colors.isEmpty();
                        if (everyKind) {
                            unionPick.alternates.append(parsed.selector);
                        }
                    }
                    if (everyKind) {
                        pick = unionPick;
                        abilityPicked = true;
                    }
                    continue;
                }
                // A `Sac<X/...>` "any number" cost with no x sent: the payer picks any number and that count is X
                // (Plumb the Forbidden, Devouring Greed, Sword of the Ages). With an announced x the part was already
                // fixed by `withX`, so it is picked as exactly that many cards.
                rules::CostPart numbered = part;
                const bool countsX = paidX && part.amountIsX &&
                                     rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice &&
                                     !request.hasX;
                if (countsX) {
                    numbered.amountText = QStringLiteral("1");
                }
                if (rules::AltCostPick::fromAbilityCostPart(numbered, pick, why)) {
                    abilityPicked = true;
                    pick.countsX = countsX && !pick.self && !pick.originalHost;
                    if (teamworkMin > 0 && pick.kind == rules::AltCostPick::Tap && !spell->isOfferedAbility()) {
                        pick.anyCount = true; // KW-TEAMWORK: any number of creatures, total power at least N
                        pick.minTotalPower = teamworkMin;
                    }
                }
            }
            if (abilityPicked) {
                QList<rules::CostPart> rest;
                for (const rules::CostPart &part : cost.parts) {
                    if (part.raw != pick.raw) {
                        rest.append(part);
                    }
                }
                cost.parts = rest;
                altPickSpec = pick;
                if (pick.kind == rules::AltCostPick::Unattach && pick.originalHost) {
                    // UNATTACH-COST: the granting card comes off the permanent that has the ability. No pick is asked:
                    // the card is known, and the activation path detaches it (applyAltPicks).
                    Server_Card *source = spell->getOriginalHost();
                    Server_CardZone *home = player->getZones().value(ZoneNames::TABLE, nullptr);
                    if (!source || !home || home->getCard(source->getId()) != source || !source->getParentCard()) {
                        return refusedPayment(
                            result, QStringLiteral("%1 isn't attached to the permanent to unattach: pay by hand")
                                        .arg(source ? source->getName() : result.cardName));
                    }
                    altChosen << source->getId();
                } else if (pick.self || pick.originalHost) {
                    // Sacrificed from the battlefield, or discarded from the hand it was activated from. R6a: an
                    // `OriginalHost` part is paid with the card that granted the ability, not the receiver.
                    const bool discard = pick.kind == rules::AltCostPick::Discard;
                    Server_Card *source =
                        pick.originalHost ? spell->getOriginalHost() : spell->getOfferedTriggerSource();
                    const bool exileSelf = pick.kind == rules::AltCostPick::ExileFromGrave;
                    Server_CardZone *home = player->getZones().value(exileSelf ? ZoneNames::GRAVE
                                                                     : discard ? ZoneNames::HAND
                                                                               : ZoneNames::TABLE,
                                                                     nullptr);
                    if (!source || !home || home->getCard(source->getId()) != source) {
                        const QString where =
                            exileSelf ? QStringLiteral("%1 isn't in your graveyard to exile: pay by hand")
                            : discard ? QStringLiteral("%1 isn't in your hand to discard: pay by hand")
                                      : QStringLiteral("%1 isn't on your battlefield to sacrifice: pay by hand");
                        return refusedPayment(result, where.arg(source ? source->getName() : result.cardName));
                    }
                    if (pick.kind == rules::AltCostPick::Sacrifice &&
                        !serverrules::canSacrifice(source, true, player)) {
                        return refusedPayment(
                            result, QStringLiteral("%1 can't be sacrificed to pay a cost").arg(source->getName()));
                    }
                    bool toExile = false;
                    if (discard && discardCostBlocked(game, player, *library, source, toExile)) {
                        return refusedPayment(
                            result, QStringLiteral("%1 can't simply be discarded: pay by hand").arg(result.cardName));
                    }
                    altChosen << source->getId();
                } else {
                    if (std::optional<CostPayResult> stop = resolveSinglePickCandidates(ctx, pick)) {
                        return stop;
                    }
                }
            }
        }
    }
    return std::nullopt;
}

/// Resolves Exile<1/...> battlefield parts for abilities whose AddTriggersFrom reads the exiled cards.
std::optional<CostPayResult> resolveAddTriggersFromExileCost(TotalCostContext &ctx)
{
    Server_Game *const game = ctx.game;
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &altSelected = ctx.altSelected;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellAbility = ctx.spellAbility;
    auto &altPickSpec = ctx.altPickSpec;
    auto &exileCostIds = ctx.exileCostIds;
    // EXILE-COST (AddTriggersFrom): `Exile<1/CARDNAME>` / `Exile<1/Valid>` battlefield parts of an ability that reads
    // the exiled cards' triggers. Paid only when every part has exactly one card to pay with; a token is not one of
    // them (it ceases to exist, leaving no card to read).

    if (spell->isOfferedAbility() && !request.hasCost && !altSelected && costProblems.isEmpty() && library &&
        !altPickSpec && rules::ManaLinkSpec(spellAbility).hasAddTriggersFrom() &&
        rules::TokenEffect::parse(spellAbility).addTriggersFromExiled) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        QList<rules::CostPart> rest;
        for (const rules::CostPart &part : cost.parts) {
            rules::AltCostPick pick;
            if (!rules::readCostExilePart(part, pick)) {
                rest.append(part);
                continue;
            }
            QList<Server_Card *> candidates;
            if (pick.self) {
                Server_Card *source = spell->getOfferedTriggerSource();
                if (source && table && table->getCard(source->getId()) == source && serverrules::exists(source)) {
                    candidates.append(source);
                }
            } else {
                candidates = altPickCards(game, player, *library, pick, spell);
                candidates.removeAll(spell->getOfferedTriggerSource());
            }
            const QList<Server_Player *> live = serverrules::livePlayers(game);
            candidates.removeIf([&](Server_Card *card) {
                return exileCostIds.contains(card->getId()) || card->getDestroyOnZoneChange() ||
                       effectsupport::blockingReplacer(*library, live, rules::ReplacementSpec::MoveEvent, card,
                                                       QStringLiteral("Battlefield"), QStringLiteral("Exile"));
            });
            if (candidates.size() != 1) {
                const QString why = candidates.isEmpty() ? QStringLiteral("there is nothing to exile for %1")
                                                         : QStringLiteral("choose what to exile for %1");
                gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), QStringLiteral("Exile"),
                                       why.arg(part.raw), QStringLiteral("pay"));
                return refusedPayment(result, why.arg(result.cardName) + QStringLiteral(": pay by hand"));
            }
            exileCostIds << candidates.first()->getId();
        }
        cost.parts = rest;
    }
    return std::nullopt;
}

/// Derives Announce$ X from the picked card's mana value or Sac<X> count, then appends the deferred self-sacrifice.
std::optional<CostPayResult> finalizePickedXAndSacSelf(TotalCostContext &ctx)
{
    Server_Player *const player = ctx.player;
    const rules::CardScriptLibrary *const library = ctx.library;
    auto &spell = ctx.spell;
    auto &result = ctx.result;
    auto &spellAbility = ctx.spellAbility;
    auto &altPickSpec = ctx.altPickSpec;
    auto &altChosen = ctx.altChosen;
    auto &altNeeded = ctx.altNeeded;
    auto &abilityPicked = ctx.abilityPicked;
    auto &sacSelfToo = ctx.sacSelfToo;
    // ANNOUNCE-PICK-X: `Announce$ X` with a `Sac<1/..cmcEQX>` / `ExileFromHand<..cmcEQX>` part in the spell's or
    // ability's own cost: X is the mana value of the card the payer picked, and the effect reads it as `Count$xPaid`.
    if (!result.xCharged && abilityPicked && altPickSpec && altPickSpec->cmcEqualsX && !altChosen.isEmpty() &&
        !altNeeded.needed && library && rules::ManaLinkSpec(spellAbility).announce().trimmed() == QLatin1String("X") &&
        (altPickSpec->kind == rules::AltCostPick::Sacrifice || altPickSpec->kind == rules::AltCostPick::Discard ||
         altPickSpec->kind == rules::AltCostPick::ExileFromGrave ||
         altPickSpec->kind == rules::AltCostPick::ExileFromHand ||
         (altPickSpec->kind == rules::AltCostPick::Unattach && altPickSpec->cmcEqualsX))) {
        Server_CardZone *from = player->getZones().value(
            altPickSpec->kind == rules::AltCostPick::ExileFromGrave ? ZoneNames::GRAVE
            : altPickSpec->kind == rules::AltCostPick::ExileFromHand || altPickSpec->kind == rules::AltCostPick::Discard
                ? ZoneNames::HAND
                : ZoneNames::TABLE,
            nullptr);
        const Server_Card *picked = from ? from->getCard(altChosen.first()) : nullptr;
        if (picked) {
            const rules::CardFacts facts = serverrules::factsOf(*library, picked, true);
            if (facts.cmcKnown) {
                result.xValue = facts.cmc;
                result.xCharged = true;
            }
        }
    }
    if (!result.xCharged && abilityPicked && altPickSpec && altPickSpec->countsX && !altNeeded.needed) {
        result.xValue = altChosen.size();
        result.xCharged = true;
    }
    if (sacSelfToo && abilityPicked && !altNeeded.needed) {
        // The source is sacrificed with the picked permanents (after X was read, so it isn't counted).
        Server_Card *source = spell->getOfferedTriggerSource();
        Server_CardZone *home = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (!source || !home || home->getCard(source->getId()) != source) {
            return refusedPayment(
                result, QStringLiteral("%1 isn't on your battlefield to sacrifice: pay by hand").arg(result.cardName));
        }
        if (!serverrules::canSacrifice(source, true, player)) {
            return refusedPayment(result,
                                  QStringLiteral("%1 can't be sacrificed to pay a cost").arg(source->getName()));
        }
        altChosen << source->getId();
    }
    return std::nullopt;
}

/// Adds Spree/Tiered ModeCost$ additional costs for chosen Charm modes.
void applyCharmModeCosts(TotalCostContext &ctx)
{
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    auto &spellAbility = ctx.spellAbility;
    // W22-15: Spree / Tiered `ModeCost$` additional costs for the modes chosen at cast time (CR 601.2b, 601.2f).
    // Added after any alternative cost so "without paying its mana cost" / AlternativeCost still charges ModeCost$.
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost && costProblems.isEmpty() &&
        spellAbility.api == QLatin1String("Charm") && rules::charmHasModeCosts(*spellFace, spellAbility)) {
        if (!spell->getCastModesChosen()) {
            costProblems << QStringLiteral("cost:modes");
            result.issues << serverProse(QStringLiteral("cast.choose_modes"),
                                         QStringLiteral("choose the spell's modes first"));
        } else {
            QStringList modeProblems;
            cost = rules::addModeCosts(cost, *spellFace, spellAbility, spell->getCastModes(), &modeProblems);
            if (!modeProblems.isEmpty()) {
                costProblems << modeProblems;
            }
        }
    }
}

/// Adds Kicker, Multikicker, Buyback, Replicate, RepeatedCost, Squad/Offspring and kicker-added X costs.
std::optional<CostPayResult> applyKickerAndBuyback(TotalCostContext &ctx)
{
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    if ((request.hasKicks || request.wantsBuyback()) && costProblems.isEmpty() && !request.hasCost) {
        // ALT-S3: the optional additional costs the payer chose, added to the cost before it is planned.
        if (!spellFace || spell->isOfferedAbility()) {
            result.issues << serverProse(QStringLiteral("cast.kicker_not_a_spell"),
                                         QStringLiteral("kicker and Buyback are for spells: pay by hand"));
        } else {
            const rules::AltCastSpec kicker =
                rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Kicker);
            const rules::AltCastSpec multi =
                rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Multikicker);
            const rules::AltCastSpec buyback =
                rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Buyback);
            const rules::AltCastSpec replicate =
                rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::Replicate);
            const rules::AltCastSpec repeated =
                rules::AltCastSpec::firstSupported(*spellFace, rules::AltCastSpec::RepeatedCost);
            bool unreadableKicker = false;
            for (const QString &line : spellFace->keywords) {
                const rules::AltCastSpec any = rules::AltCastSpec::parse(line);
                if ((any.kind == rules::AltCastSpec::Kicker || any.kind == rules::AltCastSpec::Multikicker ||
                     any.kind == rules::AltCastSpec::Buyback || any.kind == rules::AltCastSpec::Replicate ||
                     any.kind == rules::AltCastSpec::RepeatedCost) &&
                    !any.isSupported()) {
                    unreadableKicker = true;
                }
            }
            rules::Cost extra = cost;
            bool ok = !unreadableKicker;
            if (unreadableKicker) {
                result.issues << serverProse(
                    QStringLiteral("cast.kicker_unreadable"),
                    QStringLiteral("a kicker or Buyback line the server can't read: pay by hand"));
            }
            constexpr int kMaxKicks = 1000;
            int kicks = 0;
            int replicates = -1; // REPLICATE: the count of a spell whose optional cost is Replicate, never a kick
            int repeats = -1;    // PSEUDO-KICKER: the count of a repeated additional cost, never a kick
            // Squad and Offspring share the kicker payment, but their count is recorded as `repeats`.
            const bool squadOrOffspring = hasSquadOrOffspring(*spellFace);
            if (ok && request.hasKicks) {
                if (request.kicks >= 0 && request.kicks <= kMaxKicks &&
                    replicate.kind == rules::AltCastSpec::Replicate && multi.kind != rules::AltCastSpec::Multikicker &&
                    kicker.kind != rules::AltCastSpec::Kicker) {
                    // Replicate (CR 702.56): the same announced count as Multikicker, recorded as its own number.
                    replicates = request.kicks;
                    if (replicates > 0) {
                        extra = extra.plus(replicate.cost, replicates);
                    }
                } else if (request.kicks < 0) {
                    ok = false;
                    result.issues << serverProse(QStringLiteral("cast.negative_kicks"),
                                                 QStringLiteral("negative kicks"));
                } else if (request.kicks > kMaxKicks) {
                    ok = false;
                    result.issues << serverProse(QStringLiteral("cast.too_many_kicks"),
                                                 QStringLiteral("kicks must be at most %1"),
                                                 {QString::number(kMaxKicks)});
                } else if (repeated.kind == rules::AltCastSpec::RepeatedCost) {
                    // The same announced count, recorded as its own number; `kicks` stays 0 (not a kicked spell).
                    repeats = request.kicks;
                    if (repeats > 0) {
                        extra = extra.plus(repeated.cost, repeats);
                    }
                } else if (request.kicks == 0) {
                    kicks = 0;
                    repeats = squadOrOffspring ? 0 : -1;
                } else if (multi.kind == rules::AltCastSpec::Multikicker) {
                    extra = extra.plus(multi.cost, request.kicks);
                    (squadOrOffspring ? repeats : kicks) = request.kicks;
                } else if (kicker.kind == rules::AltCastSpec::Kicker && !kicker.hasSecondCost) {
                    if (request.kicks > 1) {
                        ok = false;
                        result.issues << serverProse(QStringLiteral("cast.kicked_once"),
                                                     QStringLiteral("this spell can be kicked once"));
                    } else {
                        extra = extra.plus(kicker.cost);
                        (squadOrOffspring ? repeats : kicks) = 1;
                    }
                } else if (kicker.kind == rules::AltCastSpec::Kicker) {
                    ok = false;
                    result.issues << serverProse(
                        QStringLiteral("cast.two_kicker_costs"),
                        QStringLiteral("kicker:two-costs: this spell has two kicker costs, pay by hand"));
                } else {
                    ok = false;
                    result.issues << serverProse(QStringLiteral("cast.no_kicker"),
                                                 QStringLiteral("this spell has no kicker"));
                }
            }
            if (ok && request.wantsBuyback()) {
                if (buyback.kind == rules::AltCastSpec::Buyback) {
                    extra = extra.plus(buyback.cost);
                } else {
                    ok = false;
                    result.issues << serverProse(QStringLiteral("cast.no_buyback"),
                                                 QStringLiteral("this spell has no Buyback"));
                }
            }
            if (ok) {
                cost = extra;
                const bool addedX = cost.mana.xCount() > 0 || cost.lifeXCount() > 0 ||
                                    std::any_of(cost.parts.cbegin(), cost.parts.cend(),
                                                [](const rules::CostPart &part) { return part.amountIsX; });
                if (addedX && request.hasX) {
                    // Kicker {X}: the X added by the kicker is the one the payer announced.
                    const int maxX = kMaxX / qMax(1, cost.mana.xCount());
                    if (request.x < 0 || request.x > maxX) {
                        return refusedPayment(result, QStringLiteral("X must be at least 0 and at most %1").arg(maxX));
                    }
                    cost = cost.withX(request.x);
                    if (!result.xCharged) {
                        result.xCharged = true;
                        result.xValue = request.x;
                    }
                } else if (addedX && !request.hasPayment && costProblems.isEmpty()) {
                    result.issues << serverProse(QStringLiteral("cost.x_not_sent"),
                                                 QStringLiteral("the cost has X: send x to choose it, or pay by hand"));
                }
                result.charged.options.setFlag(CastOption::Kicked, request.hasKicks && replicates < 0);
                result.kicksValue = kicks;
                result.replicateCharged = replicates >= 0;
                result.replicatesValue = qMax(0, replicates);
                result.repeatedCostCharged = repeats >= 0;
                result.repeatedCostValue = qMax(0, repeats);
                result.charged.options.setFlag(CastOption::Buyback, request.wantsBuyback());
            } else {
                costProblems << QStringLiteral("cost:kicker");
            }
        }
    }
    return std::nullopt;
}

/// Adds each AnnouncedCost (including Chorus) multiplied by the caster's announced count.
void applyAnnouncedCosts(TotalCostContext &ctx)
{
    Server_Player *const player = ctx.player;
    auto &spell = ctx.spell;
    const CostPayRequest &request = ctx.request;
    auto &result = ctx.result;
    auto &cost = ctx.cost;
    auto &costProblems = ctx.costProblems;
    auto &spellFace = ctx.spellFace;
    if (spellFace && !spell->isOfferedAbility() && !spell->isOfferedTrigger() && costProblems.isEmpty() &&
        !request.hasCost) {
        // ANNOUNCED-COST: each additional cost as often as the caster announced while casting.
        const QList<rules::AnnouncedCost> announced =
            rules::announcedCostsWith(*spellFace, player->chorusApplies(spell)); // KW-CHORUS adds the {1} count
        const QList<int> counts = spell->getAnnouncedCounts();
        if (counts.size() == announced.size()) {
            for (int i = 0; i < announced.size(); ++i) {
                if (counts.at(i) > 0) {
                    cost = cost.plus(announced.at(i).cost, counts.at(i));
                }
            }
        } else if (!request.preview) {
            result.issues << serverProse(QStringLiteral("cast.announce_cost_count"),
                                         QStringLiteral("announce how often each additional cost is paid first"));
            costProblems << QStringLiteral("cost:announce");
        }
    }
}

} // namespace

std::optional<CostPayResult> CostPayer::totalCost(PayWork &work) const
{
    TotalCostContext ctx{
        .game = game,
        .player = player,
        .library = library,
        .spell = work.spell,
        .request = work.request,
        .result = work.result,
        .escapeApplied = work.escapeApplied,
        .overlay = work.overlay,
        .lifeCause = work.lifeCause,
        .selectedOption = work.selectedOption,
        .forcedAlt = work.forcedAlt,
        .altSelected = work.altSelected,
        .cost = work.cost,
        .costProblems = work.costProblems,
        .altSourceRule = work.altSourceRule,
        .altPickIsOwn = work.altPickIsOwn,
        .harmonizeTapId = work.harmonizeTapId,
        .emergeAsked = work.emergeAsked,
        .harmonizeAsked = work.harmonizeAsked,
        .sneakChosen = work.sneakChosen,
        .spellFace = work.spellFace,
        .spellAbility = work.spellAbility,
        .changes = work.changes,
        .altPickSpec = work.altPickSpec,
        .altChosen = work.altChosen,
        .altNeeded = work.altNeeded,
        .tappedForCost = work.tappedForCost,
        .teamworkMin = work.teamworkMin,
        .printedCostHasX = work.printedCostHasX,
        .printedCostHasColorless = work.printedCostHasColorless,
        .printedCostColorlessSure = work.printedCostColorlessSure,
        .abilityPicked = work.abilityPicked,
        .exileCostIds = work.exileCostIds,
    };
    auto &spell = work.spell;
    const CostPayRequest &request = work.request;
    auto &result = work.result;
    auto &costProblems = work.costProblems;
    auto &spellFace = work.spellFace;
    auto &altSelected = work.altSelected;
    // The cost, recomputed from the card on every call.
    work.altPickIsOwn = true; ///< EXILED-WITH: the pick belongs to the host's own cost, not one another source grants
    work.harmonizeTapId = -1; ///< KW-HARMONIZE: the creature tapped to reduce the cost (its power is in the plan)
    work.emergeAsked = false; ///< KW-EMERGE: the cast is paid with an emerge cost, whose sacrifice sets the price
    work.harmonizeAsked = false; ///< KW-HARMONIZE: the tap-a-creature question was set up for the cost prompt
    work.sneakChosen = false;    ///< KW-SNEAK: the alternative cost paid is Sneak's (its pick returns an attacker)
    spellFace = nullptr;
    ctx.cleaveAlt = work.selectedOption && work.selectedOption->cleave;
    ctx.castFacts.known = true;
    // The kicker choice and the play permission of this cast: the card records the kick only once the cost is paid,
    // and the permission ends with the cast, so `Spell.Kicked` / `Spell.MayPlaySource` read them from the request and
    // the play book now.
    ctx.castFacts.kicksKnown = request.hasKicks;
    ctx.castFacts.kicks = request.kicks;
    ctx.castFacts.alternativeCost = altSelected;
    ctx.castFacts.castOptionSelected = work.selectedOption.has_value();
    if (library) {
        ctx.castFacts.castSources = game->getPlayBook().castSourcesOf(spell);
    }
    if (request.hasCost) {
        priceExplicitRequestCost(ctx);
    } else if (spell->getFaceDown()) {
        priceFaceDownSpell(ctx);
    } else if (!library) {
        costProblems << QStringLiteral("cost:no-scripts");
    } else {
        const serverrules::FaceChoice chosen = serverrules::chooseFace(*library, spell);
        if (!chosen.script) {
            costProblems << QStringLiteral("cost:no-script");
        } else if (!chosen) {
            costProblems << QStringLiteral("cost:which-face");
        } else {
            work.script = chosen.script; // spellFace points into it until the payment ends
            spellFace = &chosen.script->faces[chosen.face];
            // A transforming card's back face on the stack is priced only through a CastFace$ Back alternative cost
            // (Disturb, More Than Meets the Eye): the back's own "no cost" is never a price (CR 712.11).
            if (!spell->isOfferedAbility() && chosen.face > 0 && chosen.script->faces.size() > 1 &&
                chosen.script->alternateMode == QLatin1String("DoubleFaced")) {
                ctx.onBackFace = true;
                ctx.frontFace = &chosen.script->faces[0];
            }
            if (!spell->isOfferedAbility() && chosen.script->faces.size() > 1 &&
                chosen.script->alternateMode == QLatin1String("DoubleFaced")) {
                ctx.backFaceName = chosen.script->faces[1].name;
                ctx.backFace = &chosen.script->faces[1];
            }
            if (spell->isOfferedAbility()) {
                priceOfferedAbility(ctx);
            } else if (std::optional<CostPayResult> stop = priceSpellFromFace(ctx, *chosen.script)) {
                return stop;
            }
        }
    }
    ctx.permissionMode = game->getPlayBook().castModeOf(player->getPlayerId(), spell);
    if (!ctx.permissionMode.isEmpty() && !altSelected && !request.hasCost) {
        // A permission that names a cast mode only lets the card be played through that mode: the normal cost is not
        // an option (a blitz permission from a graveyard is not a normal cast from there).
        gaplog::noteResolveGap(game, QStringLiteral("refused:cast-mode"), spell->getName(), {}, {},
                               QStringLiteral("the permission is for the %1 cast only").arg(ctx.permissionMode),
                               QStringLiteral("mana"));
        return refusedPayment(result, QStringLiteral("cast it with the %1 mode: the permission does not allow its "
                                                     "normal cost")
                                          .arg(ctx.permissionMode));
    }
    if (altSelected && costProblems.isEmpty() && !request.hasCost) {
        if (std::optional<CostPayResult> stop = resolveAndApplyAlternativeCost(ctx)) {
            return stop;
        }
    }
    if (ctx.graveyardPick && !altSelected && !request.hasCost && costProblems.isEmpty() && library &&
        !work.altPickSpec) {
        if (std::optional<CostPayResult> stop = resolveGraveyardCostPick(ctx)) {
            return stop;
        }
    }
    applyExtraCostChoice(ctx);
    applyModeOrTargetCosts(ctx);
    applySpliceCosts(ctx);
    if (std::optional<CostPayResult> stop = resolveAnnouncedX(ctx)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = resolveSingleCostPick(ctx)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = resolveAddTriggersFromExileCost(ctx)) {
        return stop;
    }
    if (std::optional<CostPayResult> stop = finalizePickedXAndSacSelf(ctx)) {
        return stop;
    }
    applyCharmModeCosts(ctx);
    if (std::optional<CostPayResult> stop = applyKickerAndBuyback(ctx)) {
        return stop;
    }
    applyAnnouncedCosts(ctx);
    if (spellFace && !spell->isOfferedAbility() && costProblems.isEmpty() && !request.hasCost &&
        !result.charged.options.testFlag(CastOption::Kicked)) {
        // KW-AWAKEN: the Awaken cost is an alternative cost; the spell's awakened rider reads it as `Condition$
        // Kicked`, so a cast of such a spell records 1 when it was paid and 0 when it was not.
        const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(*spellFace);
        if (std::any_of(alts.cbegin(), alts.cend(),
                        [](const rules::AlternativeCostStatic &alt) { return alt.awaken; })) {
            result.charged.options.setFlag(CastOption::Kicked);
            result.kicksValue = ctx.awakenChosen ? 1 : 0;
        }
    }
    if (spell->getCastFromZone() == QLatin1String(ZoneNames::COMMAND)) {
        result.commanderTax = spell->getCastTaxOwed();
    }
    return std::nullopt;
}

std::optional<CostPayResult> CostPayer::applyReductions(PayWork &work) const
{
    auto &spell = work.spell;
    const CostPayRequest &request = work.request;
    auto &result = work.result;
    auto &lifeCause = work.lifeCause;
    auto &cost = work.cost;
    auto &costProblems = work.costProblems;
    auto &altSourceRule = work.altSourceRule;
    auto &spellFace = work.spellFace;
    auto &spellAbility = work.spellAbility;
    auto &changes = work.changes;
    auto &altPickSpec = work.altPickSpec;
    auto &altNeeded = work.altNeeded;
    auto &tappedForCost = work.tappedForCost;
    auto &printedCostHasX = work.printedCostHasX;
    auto &printedCostHasColorless = work.printedCostHasColorless;
    auto &printedCostColorlessSure = work.printedCostColorlessSure;
    // The requested taps, checked together before anything changes.
    // F4-S3: `pool` is every counter (what an explicit payment may spend). Auto-pay plans from `sure` (free mana plus
    // restricted mana that answers Yes); `possible` adds mana whose restriction the server can't judge, and is what
    // the player is shown. Mana the caster taps on purpose joins all three: that tap is their choice.
    player->syncRestrictedMana(); // lots no counter holds any more (a change that bypassed the hook) are dropped
    auto &pool = work.pool;
    pool = countersOf(player);
    auto &taps = work.taps;
    auto &tapIds = work.tapIds;
    auto &table = work.table;
    table = player->getZones().value(ZoneNames::TABLE, nullptr);
    // KW-CONVOKE (CR 702.51) / KW-IMPROVISE (CR 702.126) / KW-DELVE (CR 702.66): each object picked pays part of the
    // cost. Convoke taps a creature and adds {1} or one mana of its colour to the pool; Improvise taps an artifact and
    // Delve exiles a graveyard card, each paying exactly {1} generic (never a coloured or {C} pip). All three arrive
    // as picks in convokePicks, through the convoke-shaped optional prompt.
    // HAND-EXILE-DISCOUNT (the March cycle): `K:HandExileDiscount:<valid>`, any number of matching cards exiled from
    // the hand, each covering {2} of the generic cost.
    auto &alt = work.alt;
    auto &handExilePick = work.handExilePick;
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost) {
        alt = altPayKeywordsOf(game, library, spell, *spellFace, handExilePick);
    }
    auto &hasConvoke = work.hasConvoke;
    hasConvoke = alt.convoke;
    auto &hasImprovise = work.hasImprovise;
    hasImprovise = alt.improvise;
    auto &hasDelve = work.hasDelve;
    hasDelve = alt.delve;
    auto &hasHandExile = work.hasHandExile;
    hasHandExile = alt.handExile;
    // F4-S2: what the payment is for, so restricted sources are judged against it. A keyword cost (`hasCost`) says
    // what it is through `purposeKind` (F4-S7); one that does not stays Other and every restriction answers Unknown.
    auto &purpose = work.purpose;
    if (request.hasCost && library && request.purposeKind != rules::SpendPurpose::Other) {
        purpose.kind = request.purposeKind;
        purpose.facts.youControl = true;
        switch (request.purposeKind) {
            case rules::SpendPurpose::Ability:
                // Cycling and unearth are activated abilities of the card (CR 702.29a, 702.84a), from hand or
                // graveyard. A face-down card says nothing of itself.
                if (!spell->getFaceDown()) {
                    purpose.facts = serverrules::factsOf(*library, spell, true);
                }
                purpose.onBattlefield = false;
                break;
            case rules::SpendPurpose::TurnFaceUp:
                // A face-down permanent is a creature whatever it is (CR 708.2); nothing else of it is said.
                purpose.facts.typesKnown = true;
                purpose.facts.types = {QStringLiteral("Creature")};
                purpose.turnUpKeyword = request.turnUpKeyword;
                break;
            case rules::SpendPurpose::Foretell:
            case rules::SpendPurpose::Plot:
            default:
                break; // the card in hand is hidden from the others: no facts of it are given
        }
        purpose.costKnown = true;
        purpose.costHasX = printedCostHasX;
        purpose.costColorlessKnown = printedCostColorlessSure;
        purpose.costHasColorless = printedCostHasColorless;
    }
    if (!request.hasCost && library) {
        if (spell->isOfferedAbility()) {
            const Server_Card *abilitySource = spell->getOfferedTriggerSource();
            if (abilitySource) {
                purpose.kind = rules::SpendPurpose::Ability;
                purpose.facts = serverrules::factsOf(*library, abilitySource, true);
                purpose.onBattlefield =
                    abilitySource->getZone() && abilitySource->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
                // DRAW-MANA-RESTRICTION: `ManaRestriction$ ChosenColor` limits the payment to the source's chosen
                // colour.
                if (rules::ManaLinkSpec(spellAbility).manaRestriction().trimmed() == QLatin1String("ChosenColor")) {
                    purpose.limitMana = true;
                    purpose.onlyMana = chosenColorLetters(abilitySource->getChosenColor());
                }
            }
        } else {
            purpose.kind = rules::SpendPurpose::Spell;
            if (spell->getFaceDown()) {
                // A face-down spell is a colourless creature spell with mana value 0; its face stays hidden. It has
                // no mana cost, no X, no kicker and no abilities, whatever the card is.
                purpose.facts.youControl = true;
                purpose.facts.typesKnown = true;
                purpose.facts.types = {QStringLiteral("Creature")};
                purpose.facts.cmcKnown = true;
                purpose.facts.cmc = 0;
                purpose.facts.manaCostKnown = true;
                purpose.facts.colorsKnown = true;
                purpose.facts.keywordsKnown = true;
                purpose.facts.kickedKnown = true;
                purpose.facts.kicked = false;
                purpose.facts.castFromKnown = !spell->getCastFromZone().isEmpty();
                purpose.facts.castFromZone = spell->getCastFromZone();
                purpose.costKnown = true;
                purpose.costHasX = false;
            } else {
                const rules::SpellFacts spellFacts = serverrules::spellFactsOf(*library, spell, true);
                purpose.facts = spellFacts.card;
                if (spellFacts.colorsKnown) {
                    purpose.facts.colorsKnown = true; // the spell's own colours, characteristic-defining ones included
                    purpose.facts.colors = spellFacts.colors;
                }
                // MANA-FACTS: the kick comes from this request (the card records it only once paid). Not said on a
                // spell that has a kicker is unknown: the payer may still kick.
                purpose.facts.kickedKnown = false;
                purpose.facts.kicked = false;
                if (altSourceRule) {
                    purpose.sourceRules.append(*altSourceRule);
                }
                if (spellFace) {
                    // ManaRestriction: the spell's own rule on what produced the mana that pays for it.
                    for (const rules::ScriptAbility &line : spellFace->statics) {
                        if (line.kind == QLatin1String("Mode") && line.api == QLatin1String("ManaRestriction")) {
                            rules::SpendSourceRule rule = rules::SpendSourceRule::parse(
                                rules::ManaLinkSpec(line).validSource(),
                                rules::ManaLinkSpec(line).invertValidSource().trimmed() == QLatin1String("True"),
                                rules::ManaLinkSpec(line).effectZone());
                            if (rule.reasons.isEmpty()) {
                                purpose.sourceRules.append(rule);
                            }
                        }
                    }
                    if (request.hasKicks && costProblems.isEmpty() &&
                        result.charged.options.testFlag(CastOption::Kicked)) {
                        purpose.facts.kickedKnown = true;
                        purpose.facts.kicked = result.kicksValue > 0;
                    } else if (!request.hasKicks) {
                        bool kickerLine = false;
                        for (const QString &line : spellFace->keywords) {
                            const QString word = line.trimmed();
                            kickerLine = kickerLine || word.startsWith(QLatin1String("Kicker")) ||
                                         word.startsWith(QLatin1String("Multikicker"));
                        }
                        purpose.facts.kickedKnown = !kickerLine;
                    }
                }
            }
        }
        purpose.costKnown = purpose.costKnown || costProblems.isEmpty();
        if (!spell->getFaceDown()) {
            purpose.costHasX = printedCostHasX;
        }
        purpose.costColorlessKnown = purpose.costKnown && printedCostColorlessSure && !spell->getFaceDown();
        purpose.costHasColorless = printedCostHasColorless;
    }
    // MANA-CONVERT (CR 609.4b): mana spent as though it were another kind. The pool, the restrictions on it and the
    // colours noted as spent stay those of the mana itself.
    auto &conversion = work.conversion;
    auto &unreadConversions = work.unreadConversions;
    if (library) {
        const Server_Card *subject = spell->isOfferedAbility() ? spell->getOfferedTriggerSource() : spell;
        conversion =
            boardSpendConversion(game, *library, player, purpose, subject, &unreadConversions, &result.costMayChange);
        if (purpose.kind == rules::SpendPurpose::Spell) {
            conversion.merge(serverrules::castSpendConversion(game, player->getPlayerId(), spell));
        }
        // `ManaConversion$` on a GainsAbilitiesOf static (Drana and Linvala): the ability it gave is paid with it.
        if (spell->isOfferedAbility() && spell->getOfferedAbility() == rules::kGrantedAbilityOffer) {
            conversion.merge(grantedAbilityConversion(game, *library, spell->getOfferedTriggerSource(), QString(),
                                                      spell->getOriginalHost(), spell->getOfferedTriggerSvar()));
        }
    }
    auto &ledger = work.ledger;
    ledger = player->restrictedMana(); // a copy: a preview changes nothing
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        ledger.clamp(i, pool.at(i)); // the guard for helpers that move counters without the hook
    }
    auto &sure = work.sure;
    sure = ledger.usable(pool, purpose, false);
    rules::ManaPool possible = ledger.usable(pool, purpose, true);
    // ManaRestriction on the spell being paid: only floating mana whose recorded source every rule allows may pay.
    // Mana with no recorded source (or an unreadable one) never counts.
    auto &sourceAllowed = work.sourceAllowed;
    sourceAllowed = pool;
    auto &hasSourceRules = work.hasSourceRules;
    hasSourceRules = !purpose.sourceRules.isEmpty();
    // Whether every ManaRestriction of the spell allows a lot's recorded origin (also picks the lots the spend
    // consumes).
    auto &lotAllowed = work.lotAllowed;
    lotAllowed = [&purpose](const rules::ProvenanceLot &lot) {
        static const QStringList originWords = {"Treasure", "Artifact", "Creature", "Snow", "Cave", "Desert"};
        rules::CardFacts lotFacts;
        lotFacts.typesKnown = true;
        for (int f = 0; f < originWords.size(); ++f) {
            if (lot.facts & rules::ManaOrigin::bitOf(f)) {
                lotFacts.types << originWords.at(f);
            }
        }
        for (const rules::SpendSourceRule &rule : purpose.sourceRules) {
            if (rule.allows(lotFacts) != rules::Match::Yes) {
                return false;
            }
        }
        return true;
    };
    if (hasSourceRules) {
        sourceAllowed = rules::ManaPool();
        for (const rules::ProvenanceLot &lot : ledger.provenance()) {
            if (lotAllowed(lot) && lot.type >= 0 && lot.type < rules::ManaPool::TypeCount) {
                sourceAllowed.at(lot.type) += lot.count;
            }
        }
        bool refusedSome = false;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            sourceAllowed.at(i) = std::min(sourceAllowed.at(i), pool.at(i));
            sure.at(i) = std::min(sure.at(i), sourceAllowed.at(i));
            possible.at(i) = std::min(possible.at(i), sourceAllowed.at(i));
            refusedSome = refusedSome || pool.at(i) > sourceAllowed.at(i);
        }
        if (refusedSome) {
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:mana"), spell->getName(), QStringLiteral("ManaRestriction"), {},
                QStringLiteral("floating mana from a source the rule doesn't allow"), QStringLiteral("mana"));
            result.issues << serverProse(
                QStringLiteral("mana.floating_source_restricted"),
                QStringLiteral(
                    "some floating mana is not spent here: the spell may use only mana from certain sources"));
        }
    }
    // DRAW-MANA-RESTRICTION: only mana of the chosen colour may pay this activation.
    if (purpose.limitMana) {
        hasSourceRules = true;
        bool refusedSome = false;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            if (purpose.onlyMana.contains(rules::ManaPool::letter(i))) {
                continue;
            }
            refusedSome = refusedSome || pool.at(i) > 0;
            sourceAllowed.at(i) = 0;
            sure.at(i) = 0;
            possible.at(i) = 0;
        }
        if (refusedSome) {
            result.issues << serverProse(QStringLiteral("mana.floating_colour_restricted"),
                                         QStringLiteral("some floating mana is not spent here: the ability may be paid "
                                                        "only with mana of its chosen colour"));
        }
    }
    // F4-S4: the floating restricted mana this payment may not use, for a client that can show it.
    auto &fillRestricted = work.fillRestricted;
    fillRestricted = [&]() {
        if (!request.understandsRefusal) {
            return;
        }
        for (const rules::ManaLot &lot : ledger.lots()) {
            if (rules::RestrictedMana::lotAllows(lot, purpose) == rules::Match::No) {
                result.restrictedPool.at(lot.type) += lot.count;
                result.restrictionRefusals << restrictedLotLine(lot);
            }
        }
    };
    // Nothing has changed: the answer is a normal reply (not a context error) that says why. The lines are also issues,
    // so the notice a re-run after a prompt prints carries them.
    auto &refuseRestricted = work.refuseRestricted;
    refuseRestricted = [&](const QList<ServerProse> &lines) {
        result.outcome = CostPayResult::NotPaid;
        result.restrictionRefusals = lines;
        result.issues << lines;
        for (const rules::ManaLot &lot : ledger.lots()) {
            if (rules::RestrictedMana::lotAllows(lot, purpose) == rules::Match::No) {
                result.restrictedPool.at(lot.type) += lot.count;
            }
        }
        return result;
    };
    QList<CostPayRequest::Tap> requestedTaps = request.taps;
    if (alt.any()) {
        // KW-CONVOKE / KW-IMPROVISE / KW-DELVE: the objects chosen in the pick prompt.
        for (const int id : request.convokePicks) {
            CostPayRequest::Tap pick;
            pick.cardId = id;
            pick.abilityIndex = CostPayRequest::kConvokeAbilityIndex;
            requestedTaps.append(pick);
        }
    }
    auto &convokeCount = work.convokeCount;
    convokeCount = 0;
    auto &convokedObjects = work.convokedObjects; // the creatures tapped to convoke, for `Defined$ Convoked`
    QString convokeNeeds; // coloured pips the cost still needs after the pool (one letter each), for the server's pick
    if (hasConvoke && costProblems.isEmpty()) {
        const rules::ManaPool &have = sure;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const QChar letter = rules::ManaPool::letter(i);
            if (letter != QLatin1Char('C')) {
                convokeNeeds.append(QString(qMax(0, cost.mana.coloredCount(letter) - have.at(i)), letter));
            }
        }
    }
    auto &improvisePickIds = work.improvisePickIds; // KW-IMPROVISE: the artifacts to tap with the payment
    auto &delvePickIds = work.delvePickIds;         // KW-DELVE: the graveyard cards to exile with it
    auto &handExileIds = work.handExileIds; // HAND-EXILE-DISCOUNT: the hand cards to exile with it, {2} generic each
    for (const CostPayRequest::Tap &tap : requestedTaps) {
        if (!library) {
            return refusedPayment(result, QStringLiteral("no card scripts: tap sources by hand"));
        }
        Server_CardZone *graveZone = player->getZones().value(ZoneNames::GRAVE, nullptr);
        Server_Card *source = table ? table->getCard(tap.cardId) : nullptr;
        Server_Card *graveSource = !source && graveZone ? graveZone->getCard(tap.cardId) : nullptr;
        Server_CardZone *handZone = player->getZones().value(ZoneNames::HAND, nullptr);
        Server_Card *handSource =
            !source && !graveSource && handZone && tap.abilityIndex == CostPayRequest::kConvokeAbilityIndex
                ? handZone->getCard(tap.cardId)
                : nullptr;
        if (handSource) {
            // HAND-EXILE-DISCOUNT: a matching card in the payer's hand, exiled with the payment.
            if (!hasHandExile) {
                return refusedPayment(result,
                                      QStringLiteral("%1 is in your hand: this spell has no card to exile from it")
                                          .arg(handSource->getName()));
            }
            if (tapIds.contains(tap.cardId)) {
                return refusedPayment(result, QStringLiteral("%1 is listed twice").arg(handSource->getName()));
            }
            if (!altPickCards(game, player, *library, handExilePick, spell).contains(handSource)) {
                return refusedPayment(result,
                                      QStringLiteral("%1 can't be exiled for this spell").arg(handSource->getName()));
            }
            tapIds.insert(tap.cardId);
            handExileIds.append(tap.cardId);
            continue;
        }
        if (!source && !graveSource) {
            return refusedPayment(result, QStringLiteral("no permanent %1 on your battlefield").arg(tap.cardId));
        }
        const QString pickedName = source ? source->getName() : graveSource->getName();
        if (tapIds.contains(tap.cardId)) {
            return refusedPayment(result, QStringLiteral("%1 is listed twice").arg(pickedName));
        }
        tapIds.insert(tap.cardId);
        const bool pickTap = tap.abilityIndex == CostPayRequest::kConvokeAbilityIndex;
        if (pickTap && !alt.any()) {
            return refusedPayment(result, QStringLiteral("this spell has no convoke, improvise or delve"));
        }
        if (pickTap && graveSource) {
            // KW-DELVE: a card in the payer's graveyard pays {1} generic as it is exiled with the payment.
            if (!hasDelve) {
                return refusedPayment(
                    result, QStringLiteral("%1 is in your graveyard: this spell has no delve").arg(pickedName));
            }
            delvePickIds.append(tap.cardId);
            continue;
        }
        if (graveSource) {
            // Only a delve pick may name a graveyard card; a mana ability's source must be a permanent on the
            // battlefield (CR 110.1, 605.1a).
            return refusedPayment(
                result, QStringLiteral("%1 is in your graveyard: it can't be tapped for mana").arg(pickedName));
        }
        ManaTapResult checked;
        if (pickTap) {
            const QChar chosen =
                tap.choice.isEmpty() || tap.choice.first().size() != 1 ? QChar() : tap.choice.first().at(0);
            if (!tap.choice.isEmpty() && chosen.isNull()) {
                return refusedPayment(result, QStringLiteral("%1: send one colour letter").arg(pickedName));
            }
            const bool artifact = hasImprovise && canImprovise(player, *library, source);
            if (hasConvoke) {
                checked = ManaTapper(game, player, *library).checkConvoke(source, chosen, convokeNeeds);
                if (checked.status == ManaTapResult::Done) {
                    ++convokeCount;
                    convokedObjects.append(recordObject(source));
                    conversion.literal.at(rules::ManaPool::indexOf(checked.produced.at(0))) +=
                        1; // a creature, not mana
                    const qsizetype covered = convokeNeeds.indexOf(checked.produced.at(0));
                    if (covered >= 0) {
                        convokeNeeds.remove(covered, 1); // one coloured pip is now covered
                    }
                } else if (artifact) {
                    improvisePickIds.append(tap.cardId);
                    continue;
                }
            } else if (artifact) {
                improvisePickIds.append(tap.cardId);
                continue;
            } else {
                return refusedPayment(
                    result, QStringLiteral("%1 can't pay for this spell: improvise taps untapped artifacts only")
                                .arg(pickedName));
            }
        } else {
            checked = ManaTapper(game, player, *library).check(source, tap.abilityIndex, tap.choice, tap.abilityKey);
        }
        if (checked.status == ManaTapResult::Done && checked.extraCost) {
            return refusedPayment(result, QStringLiteral("%1: its ability costs more than {T}; use it first, by itself")
                                              .arg(publicCardName(source)));
        }
        if (checked.status == ManaTapResult::NeedsChoice) {
            return refusedPayment(result, QStringLiteral("choose the mana %1 adds (%2)")
                                              .arg(publicCardName(source), checked.options.join(QString())));
        }
        if (checked.status == ManaTapResult::Refused) {
            return refusedPayment(result, QStringLiteral("%1: %2").arg(publicCardName(source), checked.reason));
        }
        if (!pickTap && checked.status == ManaTapResult::Done && purpose.limitMana) {
            for (const QChar letter : checked.produced) {
                if (!purpose.onlyMana.contains(letter)) {
                    return refusedPayment(result, QStringLiteral("%1: this ability can be paid only with mana of its "
                                                                 "chosen colour")
                                                      .arg(publicCardName(source)));
                }
            }
        }
        if (!pickTap && checked.status == ManaTapResult::Done && !purpose.sourceRules.isEmpty()) {
            // ManaRestriction on the spell being paid: mana from a source a rule doesn't allow can't pay for it.
            const rules::CardFacts sourceFacts = serverrules::factsOf(*library, source, true, false, false, nullptr);
            for (const rules::SpendSourceRule &rule : purpose.sourceRules) {
                if (rule.allows(sourceFacts) != rules::Match::Yes) {
                    return refusedPayment(result,
                                          QStringLiteral("%1: this spell can't be paid with mana from that source")
                                              .arg(publicCardName(source)));
                }
            }
        }
        if (!pickTap && checked.status == ManaTapResult::Done && checked.restricted) {
            // F4-S2: a tap the caster asked for still works; mana that may not pay for this is an issue.
            const rules::Match answer = checked.restrictionMixed
                                            ? rules::Match::Unknown
                                            : restrictionAnswer(checked.restriction, purpose, source);
            if (answer == rules::Match::No) {
                if (request.understandsRefusal && !(request.force && request.hasPayment)) {
                    // F4-S4: nothing has been tapped yet; the caster sees why and may resend with force.
                    result.pool = possible;
                    return refuseRestricted({serverProse(QStringLiteral("restriction.source_only"),
                                                         QStringLiteral("%1's mana pays only for %2"),
                                                         {publicCardName(source), checked.restriction.describe()})});
                }
                result.issues << serverProse(QStringLiteral("restriction.source_only"),
                                             QStringLiteral("%1's mana pays only for %2"),
                                             {publicCardName(source), checked.restriction.describe()});
            } else if (answer == rules::Match::Unknown) {
                result.issues << serverProse(
                    QStringLiteral("restriction.source_unknown"),
                    QStringLiteral("%1's mana pays only for %2; the server can't tell whether it may pay for this"),
                    {publicCardName(source), checked.restrictionMixed ? QStringLiteral("what its restriction allows")
                                                                      : checked.restriction.describe()});
            }
        }
        for (const QChar letter : checked.produced) {
            pool.at(rules::ManaPool::indexOf(letter)) += 1;
            sourceAllowed.at(rules::ManaPool::indexOf(letter)) += 1; // a tap passed the source rules above
            sure.at(rules::ManaPool::indexOf(letter)) += 1;
            possible.at(rules::ManaPool::indexOf(letter)) += 1;
        }
        for (const rules::ManaLot &lot : checked.record.lotsAdded) {
            ledger.add(lot);
        }
        taps.append(checked);
    }
    // KW-DELVE / KW-IMPROVISE: each picked card or artifact pays {1} generic of the total cost, so after commander tax,
    // cost changes and any minimum (Trinisphere). It is added before the plan so the pool pays only what is left. It
    // never touches a coloured or {C} shard, and picking more than the generic left is refused rather than silently
    // ignored.
    auto &countPicks = work.countPicks;
    countPicks = int(delvePickIds.size() + improvisePickIds.size());
    if (countPicks > 0 && costProblems.isEmpty()) {
        const int genericLeft = rules::mostGenericOwed(
            rules::planPayment(cost, sure, result.commanderTax, changes.modifiers).effectiveCost);
        if (countPicks > genericLeft) {
            return refusedPayment(result, QStringLiteral("%1 pays {1} only: %2 object(s) picked, %3 generic left")
                                              .arg(result.cardName)
                                              .arg(countPicks)
                                              .arg(genericLeft));
        }
        rules::CostModifier picked;
        picked.kind = rules::CostModifier::Kind::Reduce;
        picked.applies = rules::CostModifier::Applies::Spell;
        picked.amount = countPicks;
        picked.paysGeneric = true;
        changes.modifiers.append(picked);
        changes.adjustments.append({spell->getId(), spell->getName(), false});
        result.issues << serverProse(QStringLiteral("cost.objects_pay_generic"),
                                     QStringLiteral("%1 object(s) pay {1} each"), {QString::number(countPicks)});
    }
    if (!handExileIds.isEmpty() && costProblems.isEmpty()) {
        // HAND-EXILE-DISCOUNT (CR 601.2f): the cost is lowered by {2} per card, generic mana only: never below the
        // coloured part. It is an ordinary reduction, so it comes before any minimum (Trinisphere).
        rules::CostModifier discount;
        discount.kind = rules::CostModifier::Kind::Reduce;
        discount.applies = rules::CostModifier::Applies::Spell;
        discount.amount = 2 * int(handExileIds.size());
        changes.modifiers.append(discount);
        changes.adjustments.append({spell->getId(), spell->getName(), false});
        result.issues << serverProse(QStringLiteral("cost.hand_exile_reduced"),
                                     QStringLiteral("%1 card(s) exiled from your hand: {2} less each"),
                                     {QString::number(handExileIds.size())});
    }
    result.pool = possible;
    if (library) {
        for (const ManaSource &source : ManaTapper(game, player, *library).sources(&purpose)) {
            if (!tapIds.contains(source.cardId) && !tappedForCost.contains(source.cardId)) {
                result.sources.append(source);
            }
        }
    }

    // BEHOLD-EXILE: `BeholdExile<N/valid>` as an additional cost of a spell. The part leaves the priced cost and the
    // payer picks what to exile. With another pick in the same payment it stays, so the cost is paid by hand.
    auto &behold = work.behold;
    auto &beholdChosen = work.beholdChosen;
    auto &beholdInHand = work.beholdInHand;
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost && !altPickSpec && !altNeeded.needed && library &&
        costProblems.isEmpty()) {
        behold = rules::takeBeholdExile(changes.modifiers);
    }
    if (behold) {
        const QList<Server_Card *> candidates = beholdCards(game, player, *library, *behold, spell, beholdInHand);
        if (candidates.size() < behold->count) {
            return refusedPayment(result, QStringLiteral("nothing to behold for %1: pay by hand").arg(behold->raw));
        }
        if (request.hasAltPicks) {
            QSet<int> seen;
            bool ok = request.altPicks.size() == behold->count;
            for (const int id : request.altPicks) {
                bool known = false;
                for (const Server_Card *candidate : candidates) {
                    known = known || candidate->getId() == id;
                }
                ok = ok && known && !seen.contains(id);
                seen.insert(id);
            }
            if (!ok) {
                return refusedPayment(result, QStringLiteral("the chosen cards can't pay %1").arg(behold->raw));
            }
            beholdChosen = request.altPicks;
        } else {
            altNeeded.needed = true;
            altNeeded.count = behold->count;
            altNeeded.text =
                QStringLiteral("Choose %1 card(s) to behold and exile for %2").arg(behold->count).arg(result.cardName);
            for (const Server_Card *candidate : candidates) {
                const QString zoneName =
                    beholdInHand.contains(candidate->getId()) ? QString(ZoneNames::HAND) : QString(ZoneNames::TABLE);
                altNeeded.options.append({candidate->getId(), candidate->getName(), player->getPlayerId(), zoneName});
            }
        }
    }

    // GRANTED-COST / COST-COUNTERS: a granted ability's `Q` and every ability's own `SubCounter<N/TYPE>` are paid on
    // its source here, not by the planner (Waxmane Baku, Arcbound Javelineer, granted costs).
    auto &selfCostSource = work.selfCostSource;
    selfCostSource = nullptr;
    auto &selfUntap = work.selfUntap;
    selfUntap = false;
    auto &selfCounterType = work.selfCounterType;
    auto &selfCounterAmount = work.selfCounterAmount;
    selfCounterAmount = 0;
    auto &selfCostProblem = work.selfCostProblem;
    if (spell->isOfferedAbility() && !request.hasCost && library) {
        if (spell->getOfferedAbility() == rules::kGrantedAbilityOffer) {
            const rules::Cost rest = cost.withoutGrantPaid();
            if (rest.untap != cost.untap || rest.parts.size() != cost.parts.size()) {
                Server_Card *source = spell->getOfferedTriggerSource();
                const QString granted = grantedSelfCostRefusal(game, *library, player, source, cost);
                selfCostProblem = granted.isEmpty() ? ServerProse{}
                                                    : serverProse(QStringLiteral("cost.self_unpayable"),
                                                                  QStringLiteral("%1"), {granted});
                if (selfCostProblem.isEmpty()) {
                    selfCostSource = source;
                    selfUntap = cost.untap;
                    for (const rules::CostPart &part : cost.parts) {
                        if (part.isOwnCounters() && rest.parts.size() < cost.parts.size()) {
                            selfCounterType = part.selector;
                            selfCounterAmount = part.amount;
                        }
                    }
                }
                cost = rest;
            }
        } else {
            int ownParts = 0;
            const rules::CostPart *ownPart = nullptr;
            for (const rules::CostPart &part : cost.parts) {
                if (part.isOwnCounters()) {
                    ++ownParts;
                    ownPart = &part;
                }
            }
            if (ownParts == 1 && ownPart) {
                Server_Card *source = spell->getOfferedTriggerSource();
                Server_CardZone *sourceTable = player->getZones().value(ZoneNames::TABLE, nullptr);
                if (!source || !sourceTable || sourceTable->getCard(source->getId()) != source) {
                    selfCostProblem = serverProse(QStringLiteral("cost.source_not_on_battlefield"),
                                                  QStringLiteral("the ability's permanent is not on your battlefield"));
                } else if (source->getCounters().value(source->counterIdForType(ownPart->selector), 0) <
                           ownPart->amount) {
                    selfCostProblem = serverProse(
                        QStringLiteral("cost.not_enough_counters"), QStringLiteral("%1 needs %2 %3 counters to remove"),
                        {source->getName(), QString::number(ownPart->amount), ownPart->selector.toLower()});
                } else {
                    selfCostSource = source;
                    selfCounterType = ownPart->selector;
                    selfCounterAmount = ownPart->amount;
                }
                cost.parts.removeIf([](const rules::CostPart &part) { return part.isOwnCounters(); });
                cost.empty = cost.mana.isEmpty() && cost.parts.isEmpty() && !cost.tap && !cost.untap;
            }
        }
    }

    // t8-1042: `Mill<N>` on an activated ability's cost is paid here, not by the planner: the top N cards of the
    // library go to the graveyard, undone with the payment.
    auto &millAmount = work.millAmount;
    millAmount = 0;
    auto &millProblem = work.millProblem;
    if (spell->isOfferedAbility() && !request.hasCost) {
        millAmount = serverrules::millCostOf(cost);
        if (millAmount > 0) {
            cost.parts.removeIf(serverrules::isMillCostPart);
            cost.empty = cost.mana.isEmpty() && cost.parts.isEmpty() && !cost.tap && !cost.untap;
            if (serverrules::millableCards(player) < millAmount) {
                millProblem = serverProse(
                    QStringLiteral("cost.library_too_small"),
                    QStringLiteral("your library has fewer than %1 cards to mill; pay the mill cost by hand"),
                    {QString::number(millAmount)});
            } else if (library) {
                if (const Server_Card *changer = serverrules::millCostChanger(game, *library, player, millAmount)) {
                    millProblem = serverProse(QStringLiteral("cost.mill_redirected"),
                                              QStringLiteral("%1 changes where cards go; pay the mill cost by hand"),
                                              {changer->getName()});
                }
            }
        }
    }

    auto &assistGeneric = work.assistGeneric;
    assistGeneric = 0; ///< generic mana of the cost after the other changes, before an Assist helper pays
    // COST-ROLL-X: only an activated ability's own cost rolls a die (a spell, an unless cost or two dice stay manual).
    auto &allowRoll = work.allowRoll;
    allowRoll = spell->isOfferedAbility() && !request.hasCost;
    // The plan, from the pool after those taps.
    if (costProblems.isEmpty()) {
        result.plan = rules::planPayment(cost, sure, result.commanderTax, changes.modifiers, conversion, allowRoll);
        if (!changes.modifiers.isEmpty()) {
            result.adjustments = changes.adjustments;
            result.baseCost = rules::planPayment(cost, sure, result.commanderTax).effectiveCost;
        }
        // KW-ASSIST: the generic mana the spell costs once every other change is applied, before the helper pays.
        QList<rules::CostModifier> withoutAssist = changes.modifiers;
        if (changes.assistIndex >= 0 && changes.assistIndex < withoutAssist.size()) {
            withoutAssist.removeAt(changes.assistIndex);
        }
        assistGeneric = rules::planPayment(cost, sure, result.commanderTax, withoutAssist, conversion, allowRoll)
                            .effectiveCost.mana.genericAmount();
        if (changes.assistOpen && assistGeneric == 0 && changes.vetoer == spell->getName()) {
            // Nothing generic is left for a helper to pay, so no prompt will open: the cost is not open after all.
            const ServerProse warning =
                serverProse(QStringLiteral("cost.may_be_changed"),
                            QStringLiteral("cost may be changed by %1; check the payment"), {changes.vetoer});
            if (result.issues.removeAll(warning) > 0) {
                result.costMayChange = false;
            }
        }
    } else {
        result.plan.status = rules::PaymentPlan::Unsupported;
        result.plan.reasons = costProblems;
    }
    if (!request.hasPayment && costProblems.isEmpty() && result.plan.status == rules::PaymentPlan::Insufficient &&
        possible.total() > sure.total()) {
        // F4-S3: only mana the server can't judge makes up the difference: the player confirms it, never auto-paid.
        rules::PaymentPlan withUnknown =
            rules::planPayment(cost, possible, result.commanderTax, changes.modifiers, conversion, allowRoll);
        if (withUnknown.status != rules::PaymentPlan::Insufficient &&
            withUnknown.status != rules::PaymentPlan::Unsupported) {
            result.plan = withUnknown;
            result.plan.status = rules::PaymentPlan::NeedsChoice;
            result.issues << serverProse(
                QStringLiteral("mana.restriction_unjudged"),
                QStringLiteral("some of the mana has a restriction the server can't judge: confirm it"));
        }
    }
    if (!request.hasPayment && costProblems.isEmpty() && library &&
        result.plan.status == rules::PaymentPlan::Insufficient) {
        rules::AutoTapFloating floating;
        rules::ManaPool remaining = sure;
        for (const rules::ManaLot &lot : ledger.lots()) {
            if (rules::RestrictedMana::lotAllows(lot, purpose) == rules::Match::Yes && lot.type >= 0 &&
                lot.type < rules::ManaPool::TypeCount) {
                const int take = qMin(lot.count, remaining.at(lot.type));
                floating.restricted.at(lot.type) += take;
                remaining.at(lot.type) -= take;
            }
        }
        const rules::ManaPool &persistent = player->getPersistentMana();
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const int take = qMin(qMax(0, persistent.at(i)), remaining.at(i));
            floating.persistent.at(i) = take;
            remaining.at(i) -= take;
        }
        floating.temporary = remaining;

        QSet<int> excluded = request.excludedSourceIds;
        excluded.unite(tapIds);
        excluded.unite(tappedForCost);
        if (result.plan.needsTap && spell->isOfferedAbility() && spell->getOfferedTriggerSource()) {
            excluded.insert(spell->getOfferedTriggerSource()->getId());
        }
        const int maxPayLife = serverrules::canLoseLife(player) ? serverrules::payableLife(player, lifeCause) : 0;
        result.autoTap = ManaTapper(game, player, *library)
                             .autoTap(result.plan.effectiveCost, floating, &purpose, excluded, conversion, maxPayLife,
                                      &result.autoTapHasManualOnly);
        result.hasAutoTap = true;
        if (result.costMayChange && result.autoTap.feasible) {
            result.autoTap.warnings.append(QStringLiteral("Cost may be modified; verify before confirming"));
        }
    }
    return std::nullopt;
}

std::optional<CostPayResult> CostPayer::choosePayment(PayWork &work) const
{
    auto &spell = work.spell;
    const CostPayRequest &request = work.request;
    const QList<ManaRecord> &history = work.history;
    GameEventStorage *const &ges = work.ges;
    auto &result = work.result;
    auto &cost = work.cost;
    auto &costProblems = work.costProblems;
    auto &harmonizeTapId = work.harmonizeTapId;
    auto &emergeAsked = work.emergeAsked;
    auto &harmonizeAsked = work.harmonizeAsked;
    auto &spellFace = work.spellFace;
    auto &changes = work.changes;
    auto &altPickSpec = work.altPickSpec;
    auto &altNeeded = work.altNeeded;
    auto &tappedForCost = work.tappedForCost;
    auto &pool = work.pool;
    auto &taps = work.taps;
    auto &tapIds = work.tapIds;
    auto &table = work.table;
    auto &alt = work.alt;
    auto &handExilePick = work.handExilePick;
    auto &hasConvoke = work.hasConvoke;
    auto &hasImprovise = work.hasImprovise;
    auto &hasDelve = work.hasDelve;
    auto &hasHandExile = work.hasHandExile;
    auto &purpose = work.purpose;
    auto &conversion = work.conversion;
    auto &unreadConversions = work.unreadConversions;
    auto &ledger = work.ledger;
    auto &sure = work.sure;
    auto &sourceAllowed = work.sourceAllowed;
    auto &hasSourceRules = work.hasSourceRules;
    auto &fillRestricted = work.fillRestricted;
    auto &refuseRestricted = work.refuseRestricted;
    auto &convokeCount = work.convokeCount;
    auto &handExileIds = work.handExileIds;
    auto &countPicks = work.countPicks;
    auto &behold = work.behold;
    auto &selfCostProblem = work.selfCostProblem;
    auto &millProblem = work.millProblem;
    auto &assistGeneric = work.assistGeneric;
    auto &allowRoll = work.allowRoll;
    const rules::PaymentPlan &plan = result.plan;
    const bool planned = plan.status != rules::PaymentPlan::Unsupported;
    for (const QString &name : std::as_const(unreadConversions)) {
        result.issues << serverProse(
            QStringLiteral("mana.spending_may_change"),
            QStringLiteral("%1 may change how mana can be spent on this; the server can't tell"), {name});
    }
    for (const QString &note : plan.notes) {
        result.issues << serverProse(QStringLiteral("mana.note"), QStringLiteral("%1"), {note});
    }
    // An activated ability's own {T}, printed or granted, is paid here with the rest of its cost (CR 602.2b). A source
    // that can't be tapped for it, or that this payment taps for mana, leaves it to the player.
    auto &ownTapSource = work.ownTapSource;
    ownTapSource = nullptr;
    auto &ownTapSourceId = work.ownTapSourceId;
    ownTapSourceId = -1;
    if (plan.needsTap && spell->isOfferedAbility() && !request.hasCost) {
        Server_Card *source = spell->getOfferedTriggerSource();
        if (serverrules::canPayOwnTap(player, *library, source) && !tapIds.contains(source->getId()) &&
            !tappedForCost.contains(source->getId())) {
            ownTapSource = source;
            ownTapSourceId = source->getId();
        }
    }
    if (plan.needsTap && !ownTapSource) {
        result.issues << serverProse(QStringLiteral("cost.tap_by_hand"),
                                     QStringLiteral("the cost includes {T}; tap it by hand"));
    }
    for (const ManaRecord &earlier : history) {
        if (earlier.kind == ManaRecord::PayCost && earlier.cardId == spell->getId() &&
            earlier.cardName == result.cardName &&
            (earlier.cardZoneChanges < 0 || earlier.cardZoneChanges == spell->getZoneChanges())) {
            result.issues << serverProse(QStringLiteral("cast.already_paid"),
                                         QStringLiteral("this spell was already paid for"));
            break;
        }
    }

    // PW-LOYALTY: a loyalty cost moves the source's loyalty counters; one loyalty ability per permanent per turn.
    auto &loyaltySource = work.loyaltySource;
    loyaltySource = nullptr;
    auto &loyaltyDelta = work.loyaltyDelta;
    loyaltyDelta = 0;
    ServerProse loyaltyProblem;
    if (spell->isOfferedAbility() && !request.hasCost) {
        // LOYALTY-X: `SubCounter<X/LOYALTY>`; the announced X is the number of counters paid and the effect's X.
        const bool loyaltyX = !cost.loyaltyDelta().has_value() && cost.hasLoyaltyX() && cost.mana.xCount() == 0;
        if (const std::optional<int> delta = loyaltyX ? std::optional<int>(0) : cost.loyaltyDelta()) {
            loyaltyDelta = *delta;
            Server_Card *source = spell->getOfferedTriggerSource();
            Server_CardZone *sourceTable = player->getZones().value(ZoneNames::TABLE, nullptr);
            if (!source || !sourceTable || sourceTable->getCard(source->getId()) != source) {
                loyaltyProblem = serverProse(
                    QStringLiteral("cost.loyalty_source_gone"),
                    QStringLiteral(
                        "the loyalty ability's permanent is not on your battlefield; adjust the counters by hand"));
            } else if (source->getLoyaltyActCount(game->getTurnEpoch()) >=
                       serverrules::loyaltyActivationLimit(game, *library, source)) {
                loyaltyProblem = serverProse(
                    QStringLiteral("cost.loyalty_already_used"),
                    QStringLiteral("%1 already used a loyalty ability this turn; adjust the counters by hand"),
                    {source->getName()});
            } else if (source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0) +
                           loyaltyDelta <
                       0) {
                loyaltyProblem =
                    serverProse(QStringLiteral("cost.loyalty_too_few"),
                                QStringLiteral("%1 does not have enough loyalty counters; adjust the counters by hand"),
                                {source->getName()});
            } else if (loyaltyX && !request.hasX) {
                loyaltyProblem =
                    serverProse(QStringLiteral("cost.loyalty_x_not_sent"),
                                QStringLiteral("the loyalty cost has X: send x; adjust the counters by hand"));
            } else if (loyaltyX) {
                const int counters =
                    source->getCounters().value(source->counterIdForType(QStringLiteral("loyalty")), 0);
                if (request.x < 0 || request.x > counters) {
                    // CR 606.6: X can't be more than the loyalty counters the permanent has. Nothing has changed yet.
                    const ServerProse why =
                        serverProse(QStringLiteral("cost.loyalty_x_out_of_range"),
                                    QStringLiteral("X must be between 0 and %1 (the loyalty counters on %2)"),
                                    {QString::number(counters), source->getName()});
                    result.issues << why; // Server_Player shows issues, not the refusal reason, for an activation
                    return refusedPayment(result, why.text);
                }
                loyaltyDelta = -request.x;
                result.xCharged = true;
                result.xValue = request.x;
                loyaltySource = source;
            } else {
                loyaltySource = source;
            }
        }
    }
    // COST-COUNTERS-REMOVED: `SubCounter<All/TYPE>` takes every counter of the type off the ability's source; how many
    // is what `SVar$CostCountersRemoved` reads. A source that has left the battlefield is paid by hand (count unknown).
    auto &counterAllSource = work.counterAllSource;
    counterAllSource = nullptr;
    auto &counterAllType = work.counterAllType;
    auto &counterAllHeld = work.counterAllHeld;
    counterAllHeld = 0;
    if (spell->isOfferedAbility() && !request.hasCost) {
        for (const rules::CostPart &part : cost.parts) {
            if (!part.isCountersAll()) {
                continue;
            }
            Server_Card *source = spell->getOfferedTriggerSource();
            Server_CardZone *sourceTable = player->getZones().value(ZoneNames::TABLE, nullptr);
            if (!source || !sourceTable || sourceTable->getCard(source->getId()) != source) {
                loyaltyProblem = serverProse(
                    QStringLiteral("cost.counter_source_gone"),
                    QStringLiteral("the ability's permanent is not on your battlefield; adjust the counters by hand"));
            } else {
                counterAllSource = source;
                counterAllType = part.selector;
                counterAllHeld = source->getCounters().value(source->counterIdForType(part.selector), 0);
            }
            break;
        }
    }
    // COST-ROLL-X: `RollDice<1/SIDES/NAME>` on an activated ability. Rolled below, once the payment is going through.
    auto &rollPart = work.rollPart;
    rollPart = nullptr;
    for (const rules::CostPart &part : cost.parts) {
        if (part.isRollDice() && spell->isOfferedAbility() && !request.hasCost) {
            rollPart = &part;
            break;
        }
    }
    // COST-ROLL-X (CR 614.1, 706.2): a RollDice replacement on the roller's battlefield changes the roll. An Advantage
    // line adds a die and drops the lowest; any other one the server doesn't automate refuses the payment.
    auto &rollExtraDice = work.rollExtraDice;
    rollExtraDice = 0;
    if (rollPart && library) {
        for (const Server_Card *permanent : serverrules::permanentsOf(player)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *heldFace = serverrules::faceOf(*library, permanent);
            for (const rules::ScriptAbility &line : heldFace ? heldFace->replacements : QList<rules::ScriptAbility>()) {
                if (line.api != QLatin1String("RollDice")) {
                    continue;
                }
                const rules::ReplacementSpec held = rules::cachedReplacementSpec(*heldFace, line);
                if (held.kind == rules::ReplacementSpec::RollDiceAdvantageLine) {
                    ++rollExtraDice;
                } else if (held.kind != rules::ReplacementSpec::Inert) {
                    return refusedPayment(result, QStringLiteral("%1 changes how dice are rolled in a way that isn't "
                                                                 "automated; roll by hand")
                                                      .arg(permanent->getName()));
                }
            }
        }
    }
    bool payNow = false;
    if (request.hasPayment) {
        result.spend.spend = request.payment;
        result.spend.life = request.hasLife ? request.life : (planned ? plan.payment.life : 0);
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            if (request.payment.at(i) < 0) {
                return refusedPayment(result, QStringLiteral("negative %1 mana").arg(rules::ManaPool::letter(i)));
            }
            if (hasSourceRules && request.payment.at(i) > sourceAllowed.at(i)) {
                return refusedPayment(result, QStringLiteral("this spell can be paid with only %1 %2 mana from its "
                                                             "allowed sources, not %3")
                                                  .arg(sourceAllowed.at(i))
                                                  .arg(rules::ManaPool::letter(i))
                                                  .arg(request.payment.at(i)));
            }
            if (request.payment.at(i) > pool.at(i)) {
                return refusedPayment(result, QStringLiteral("the pool has %1 %2, not %3")
                                                  .arg(pool.at(i))
                                                  .arg(rules::ManaPool::letter(i))
                                                  .arg(request.payment.at(i)));
            }
        }
        if (request.understandsRefusal && !request.force) {
            // F4-S4: before any prompt and before anything changes. Spending takes matching and free mana first, so a
            // lot that answers No is touched only when the payment is more than what may pay for this. Unknown
            // lots (an unreadable restriction) are never refused.
            QList<ServerProse> lines;
            rules::RestrictedMana simulated = ledger;
            for (const rules::ManaLot &lot : simulated.take(request.payment, pool, purpose)) {
                if (rules::RestrictedMana::lotAllows(lot, purpose) == rules::Match::No) {
                    lines << restrictedLotLine(lot);
                }
            }
            if (!lines.isEmpty()) {
                return refuseRestricted(lines);
            }
        }
        if (result.spend.life < 0) {
            return refusedPayment(result, QStringLiteral("negative life payment"));
        }
        if (planned) {
            const QString problem = rules::checkPayment(plan.effectiveCost, pool, result.spend, conversion, allowRoll);
            if (!problem.isEmpty()) {
                result.issues << serverProse(QStringLiteral("mana.payment_problem"), QStringLiteral("%1"), {problem});
            }
        } else {
            result.issues << serverProse(QStringLiteral("cost.uncheckable"),
                                         QStringLiteral("the server can't check this cost (%1); paid as chosen"),
                                         {plan.reasons.join(QStringLiteral(", "))});
        }
        payNow = true;
    } else {
        switch (plan.status) {
            case rules::PaymentPlan::Forced:
                result.spend = plan.payment;
                payNow = !result.costMayChange;
                break;
            case rules::PaymentPlan::NeedsChoice:
                result.spend.life = plan.payment.life;
                break;
            case rules::PaymentPlan::Insufficient:
                result.spend.life = plan.payment.life; // life is not a choice: still the price shown
                result.issues << serverProse(QStringLiteral("mana.pool_short"),
                                             QStringLiteral("the pool is %1 mana short"),
                                             {QString::number(plan.shortfall)});
                break;
            case rules::PaymentPlan::Unsupported:
                result.issues << serverProse(QStringLiteral("cost.pay_by_hand"), QStringLiteral("pay by hand (%1)"),
                                             {plan.reasons.join(QStringLiteral(", "))});
                break;
        }
    }
    // "Spend only colored mana on X. No more than one mana of each color may be spent this way." (Emblazoned Golem):
    // X mana is X different colors, so the spend must hold at least X colors (colorless never pays for X).
    if (spellFace && result.xCharged && result.xValue > 0 && (request.hasPayment || payNow) &&
        std::any_of(spellFace->keywords.cbegin(), spellFace->keywords.cend(), [](const QString &line) {
            return line.trimmed().startsWith(QLatin1String("Spend only colored mana on X"));
        })) {
        int colors = 0;
        for (int i = 0; i < 5; ++i) { // W U B R G; index 5 is colorless
            colors += result.spend.spend.at(i) > 0 ? 1 : 0;
        }
        if (colors < result.xValue) {
            return refusedPayment(result, QStringLiteral("X can be paid only with colored mana, no more than one mana "
                                                         "of each color: %1 colors are needed, %2 spent")
                                              .arg(result.xValue)
                                              .arg(colors));
        }
    }
    // F4-S3: the restricted mana this payment would spend that may not pay for it. It is still paid (a warning only).
    // Mana from a tap the caster asked for in this payment was already warned about at the tap.
    int forcedNoSpent = 0; // F4-S4: mana a forced payment takes from lots that may not pay for this
    if (result.spend.spend.total() > 0) {
        rules::RestrictedMana simulated = ledger;
        QList<rules::ManaLot> warnedAtTap;
        for (const ManaTapResult &tap : taps) {
            warnedAtTap += tap.record.lotsAdded;
        }
        for (const rules::ManaLot &lot : simulated.take(result.spend.spend, pool, purpose)) {
            const rules::Match answer = rules::RestrictedMana::lotAllows(lot, purpose);
            const bool fromTap = std::any_of(warnedAtTap.cbegin(), warnedAtTap.cend(),
                                             [&lot](const rules::ManaLot &t) { return t.sameKind(lot); });
            if (answer == rules::Match::Yes || fromTap) {
                continue;
            }
            const QString what =
                QStringLiteral("%1 %2 from %3").arg(lot.count).arg(rules::ManaPool::letter(lot.type), lot.sourceName);
            if (answer == rules::Match::No) {
                forcedNoSpent += lot.count;
            }
            const bool forced = request.force && request.hasPayment;
            result.issues << (answer == rules::Match::No
                                  ? (forced ? serverProse(QStringLiteral("restriction.paid_anyway_ignored"),
                                                          QStringLiteral("%1 pays only for %2; paid anyway (the caster "
                                                                         "chose to ignore the restriction)"),
                                                          {what, lot.restriction.describe()})
                                            : serverProse(QStringLiteral("restriction.paid_anyway"),
                                                          QStringLiteral("%1 pays only for %2; paid anyway"),
                                                          {what, lot.restriction.describe()}))
                                  : serverProse(QStringLiteral("restriction.paid_anyway_unknown"),
                                                QStringLiteral("%1 pays only for %2; the server can't tell whether it "
                                                               "may pay for this, paid anyway"),
                                                {what, lot.restriction.describe()}));
        }
    }
    if (plan.status == rules::PaymentPlan::Insufficient && !request.hasPayment && pool.total() > sure.total()) {
        result.issues << serverProse(
            QStringLiteral("restriction.pool_restricted"),
            QStringLiteral("%1 mana in the pool is restricted and can't pay for this on its own"),
            {QString::number(pool.total() - sure.total())});
    }
    if (!loyaltyProblem.isEmpty()) {
        result.issues << loyaltyProblem;
        payNow = false;
    }
    if (!millProblem.isEmpty()) {
        // a refused Mill<N> cost is a card move, not a counter change: the hint names the cost
        result.issues << millProblem;
        payNow = false;
    }
    if (!selfCostProblem.isEmpty()) {
        result.issues << selfCostProblem;
        payNow = false;
    }
    if (harmonizeAsked) {
        // KW-HARMONIZE: the tap question is asked even when the pool alone can't pay the cost (the tap is what may
        // make it affordable), so it does not wait for a ready plan as the alternative-cost picks do.
        result.altPick = altNeeded;
        result.issues << serverProse(QStringLiteral("cost.choose_harmonize"),
                                     QStringLiteral("choose the creature to tap for harmonize (none is fine)"));
        payNow = false;
    }
    if (emergeAsked && altNeeded.needed && !payNow && !request.preview && ges) {
        // KW-EMERGE: the price depends on the creature sacrificed, so the pick is asked even while the pool alone is
        // short; the payment is priced again with the answer.
        result.altPick = altNeeded;
        result.issues << serverProse(QStringLiteral("cost.choose_emerge"),
                                     QStringLiteral("choose what to sacrifice for emerge"));
    }
    // GIFT (CR 702.174): "as you cast this spell, you may promise an opponent a gift". Asked once, through the same
    // opponent pick an alternative cost uses; option -1 is "no gift". A spell whose alt cost already asks a pick stays
    // manual.
    if (spellFace && !spell->isOfferedAbility() && rules::hasGiftKeyword(*spellFace) &&
        spell->getGiftPromisedTo() == -2 && !request.preview && !altPickSpec && !behold) {
        const QList<Server_Player *> opponents = serverrules::liveOpponents(game, player);
        if (request.hasAltPicks) {
            bool ok = request.altPicks.size() == 1 && request.altPicks.first() == -1;
            for (Server_Player *other : opponents) {
                ok = ok || (request.altPicks.size() == 1 && other->getPlayerId() == request.altPicks.first());
            }
            if (!ok) {
                return refusedPayment(result, QStringLiteral("gift: that player can't be promised the gift"));
            }
            result.giftCharged = true;
            result.giftValue = request.altPicks.first();
        } else if (!opponents.isEmpty()) {
            altNeeded.needed = true;
            altNeeded.players = true;
            altNeeded.count = 1;
            altNeeded.text = QStringLiteral("Promise a gift to an opponent as you cast %1?").arg(result.cardName);
            altNeeded.options.append({-1, QStringLiteral("No gift"), -1, QString()});
            for (Server_Player *other : opponents) {
                altNeeded.options.append(
                    {other->getPlayerId(), other->getPlayerName(), other->getPlayerId(), QString()});
            }
        } else {
            result.giftCharged = true; // no opponent to promise it to
            result.giftValue = -1;
        }
    }
    // KW-ASSIST (CR 702.132): the caster names a player (none is fine), who then says how much of the generic cost they
    // pay from their own pool. Asked once, before the payment is made; a payment sent explicitly is never asked.
    bool hasAssist = false;
    if (spellFace && !spell->isOfferedAbility() && !request.hasCost) {
        for (const QString &line : spellFace->keywords) {
            hasAssist = hasAssist || line.trimmed() == QLatin1String("Assist");
        }
    }
    if (hasAssist && !request.assistAnswered && !request.preview && !request.hasPayment && !altNeeded.needed &&
        !altPickSpec && !behold && costProblems.isEmpty() && library && !result.altPick.needed) {
        const int generic = assistGeneric;
        CostPayResult::AltPickNeeded assistNeeded;
        assistNeeded.players = true;
        assistNeeded.count = 1;
        if (request.assistPayerId < 0) {
            for (Server_Player *other : serverrules::livePlayers(game)) {
                if (other != player && CostPayer::poolOf(other).total() > 0 && generic > 0) {
                    assistNeeded.options.append({other->getPlayerId(), other->getPlayerName(), -1, QString()});
                }
            }
            if (!assistNeeded.options.isEmpty()) {
                assistNeeded.needed = true;
                assistNeeded.anyNumber = true; // none is a valid answer
                assistNeeded.assistStage = 1;
                assistNeeded.text =
                    QStringLiteral("Choose a player to assist with %1 (none is fine)?").arg(result.cardName);
            }
        } else if (auto *helper = qobject_cast<Server_Player *>(game->getPlayer(request.assistPayerId))) {
            const int most = qMin(generic, CostPayer::poolOf(helper).total());
            for (int k = 0; k <= most; ++k) {
                assistNeeded.options.append({k, QStringLiteral("Pay {%1}").arg(k), -1, QString()});
            }
            assistNeeded.needed = true;
            assistNeeded.assistStage = 2;
            assistNeeded.responderId = helper->getPlayerId();
            assistNeeded.text =
                QStringLiteral("Pay how much of the generic cost of %1 from your pool?").arg(result.cardName);
        }
        if (assistNeeded.needed) {
            altNeeded = assistNeeded;
            result.altPick = assistNeeded;
            result.issues << serverProse(QStringLiteral("cost.assist_available"),
                                         QStringLiteral("another player may pay part of the generic cost (assist)"));
            payNow = false;
        }
    }
    if (request.assistAnswered && request.assistAmount > 0) {
        auto *helper = qobject_cast<Server_Player *>(game->getPlayer(request.assistPayerId));
        if (!helper || helper == player || CostPayer::poolOf(helper).total() < request.assistAmount ||
            request.assistAmount > assistGeneric) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cost"), spell->getName(), {}, {},
                                   QStringLiteral("the assisting player can no longer pay that much"),
                                   QStringLiteral("cast"));
            return refusedPayment(result, QStringLiteral("the assisting player can no longer pay that much"));
        }
    }
    // KW-CONVOKE / KW-IMPROVISE / KW-DELVE: asked once (any number, none included) when the payment is ready, or short
    // by no more than the objects that could be picked. A payment sent explicitly, or picks already sent, is never
    // asked.
    if (alt.any() && !request.convokeAnswered && convokeCount == 0 && handExileIds.isEmpty() && !request.preview &&
        !request.hasPayment && !altNeeded.needed && !altPickSpec && !behold && costProblems.isEmpty() && library &&
        table && !result.costMayChange && loyaltyProblem.isEmpty() && millProblem.isEmpty()) {
        CostPayResult::AltPickNeeded convokeNeeded;
        if (hasConvoke) {
            for (Server_Card *candidate : serverrules::permanentsOf(player)) {
                if (!tapIds.contains(candidate->getId()) && candidate->getId() != harmonizeTapId &&
                    ManaTapper(game, player, *library).checkConvoke(candidate, QChar(), QString()).status ==
                        ManaTapResult::Done) {
                    convokeNeeded.options.append(
                        {candidate->getId(), candidate->getName(), player->getPlayerId(), QString(ZoneNames::TABLE)});
                }
            }
        }
        if (hasImprovise) {
            // KW-IMPROVISE: untapped artifacts, each paying {1} generic.
            for (Server_Card *candidate : serverrules::permanentsOf(player)) {
                if (!tapIds.contains(candidate->getId()) && candidate->getId() != harmonizeTapId &&
                    canImprovise(player, *library, candidate)) {
                    convokeNeeded.options.append(
                        {candidate->getId(), candidate->getName(), player->getPlayerId(), QString(ZoneNames::TABLE)});
                }
            }
        }
        if (hasDelve) {
            // KW-DELVE: any card in the payer's graveyard, each paying {1} generic.
            Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE, nullptr);
            for (Server_Card *candidate : grave ? grave->getCards() : QList<Server_Card *>()) {
                if (!tapIds.contains(candidate->getId())) {
                    convokeNeeded.options.append(
                        {candidate->getId(), candidate->getName(), player->getPlayerId(), QString(ZoneNames::GRAVE)});
                }
            }
        }
        int handOptions = 0;
        if (hasHandExile) {
            // HAND-EXILE-DISCOUNT: matching cards in the payer's hand, each covering {2} generic.
            for (Server_Card *candidate : altPickCards(game, player, *library, handExilePick, spell)) {
                if (!tapIds.contains(candidate->getId())) {
                    convokeNeeded.options.append(
                        {candidate->getId(), candidate->getName(), player->getPlayerId(), QString(ZoneNames::HAND)});
                    ++handOptions;
                }
            }
        }
        const bool shortBy = plan.status == rules::PaymentPlan::Insufficient;
        if (!convokeNeeded.options.isEmpty() &&
            (payNow || (shortBy && convokeNeeded.options.size() + handOptions >= plan.shortfall))) {
            convokeNeeded.needed = true;
            convokeNeeded.convoke = true;
            convokeNeeded.count = convokeNeeded.options.size();
            if (hasConvoke) {
                convokeNeeded.text =
                    QStringLiteral("Tap creatures to convoke %1 (each pays {1} or one mana of its colour)?")
                        .arg(result.cardName);
            } else if (hasHandExile) {
                convokeNeeded.text = QStringLiteral("Exile any number of cards from your hand to cast %1 for {2} less "
                                                    "each?")
                                         .arg(result.cardName);
            } else if (hasImprovise && hasDelve) {
                convokeNeeded.text =
                    QStringLiteral("Tap artifacts to improvise or exile cards from your graveyard to delve %1 "
                                   "(each pays {1} generic)?")
                        .arg(result.cardName);
            } else if (hasImprovise) {
                convokeNeeded.text =
                    QStringLiteral("Tap artifacts to improvise %1 (each pays {1} generic)?").arg(result.cardName);
            } else {
                convokeNeeded.text = QStringLiteral("Exile cards from your graveyard to delve %1 (each pays {1} "
                                                    "generic)?")
                                         .arg(result.cardName);
            }
            result.altPick = convokeNeeded;
            result.issues << serverProse(QStringLiteral("cost.choose_generic_payers"),
                                         QStringLiteral("choose what pays {1} of the cost"));
            payNow = false;
        }
    }
    if (convokeCount > 0 && payNow && result.spend.spend.total() - forcedNoSpent < sure.total()) {
        // A tapped creature's mana must be spent here: it can't be left floating in the pool.
        return refusedPayment(
            result, QStringLiteral("the payment leaves mana unspent: don't tap more creatures than the cost needs"));
    }
    // Count$xColorPaid reads the spend as the printed cost only when nothing re-priced or re-typed it: no conversion
    // (CR 609.4b), cost modifier, commander tax, convoke / improvise / delve payment (CR 702.51a), kicker or
    // alternative cost.
    result.spendMatchesPrintedCost = costProblems.isEmpty() && !result.costMayChange && conversion.isIdentity() &&
                                     unreadConversions.isEmpty() && changes.modifiers.isEmpty() &&
                                     result.commanderTax == 0 && convokeCount == 0 && countPicks == 0 &&
                                     !result.altCharged && !result.charged.options.testFlag(CastOption::Kicked);
    if (payNow && altNeeded.needed) {
        // ALT-COST-PICK: everything else is ready; the payer chooses first, and the payment is made with the answer.
        result.altPick = altNeeded;
        result.issues << (behold ? serverProse(QStringLiteral("cost.choose_behold"),
                                               QStringLiteral("choose what to behold and exile"))
                                 : serverProse(QStringLiteral("cost.choose_alternative"),
                                               QStringLiteral("choose what pays the alternative cost")));
        payNow = false;
    }
    if (!payNow || request.preview || !ges) {
        result.outcome = CostPayResult::NotPaid;
        fillRestricted();
        return result;
    }
    return std::nullopt;
}

CostPayResult CostPayer::commit(PayWork &work) const
{
    auto &spell = work.spell;
    const CostPayRequest &request = work.request;
    GameEventStorage *const &ges = work.ges;
    auto &result = work.result;
    auto &escapeApplied = work.escapeApplied;
    auto &overlay = work.overlay;
    auto &castBefore = work.castBefore;
    auto &lifeCause = work.lifeCause;
    auto &evalScope = work.evalScope;
    auto &selectedOption = work.selectedOption;
    auto &altPickIsOwn = work.altPickIsOwn;
    auto &harmonizeTapId = work.harmonizeTapId;
    auto &sneakChosen = work.sneakChosen;
    auto &spellFace = work.spellFace;
    auto &altPickSpec = work.altPickSpec;
    auto &altChosen = work.altChosen;
    auto &teamworkMin = work.teamworkMin;
    auto &abilityPicked = work.abilityPicked;
    auto &exileCostIds = work.exileCostIds;
    auto &taps = work.taps;
    auto &table = work.table;
    auto &alt = work.alt;
    auto &handExilePick = work.handExilePick;
    auto &hasHandExile = work.hasHandExile;
    auto &purpose = work.purpose;
    auto &hasSourceRules = work.hasSourceRules;
    auto &lotAllowed = work.lotAllowed;
    auto &convokeCount = work.convokeCount;
    auto &convokedObjects = work.convokedObjects;
    auto &improvisePickIds = work.improvisePickIds;
    auto &delvePickIds = work.delvePickIds;
    auto &handExileIds = work.handExileIds;
    auto &beholdChosen = work.beholdChosen;
    auto &beholdInHand = work.beholdInHand;
    auto &selfCostSource = work.selfCostSource;
    auto &selfUntap = work.selfUntap;
    auto &selfCounterType = work.selfCounterType;
    auto &selfCounterAmount = work.selfCounterAmount;
    auto &millAmount = work.millAmount;
    auto &ownTapSource = work.ownTapSource;
    auto &ownTapSourceId = work.ownTapSourceId;
    auto &loyaltySource = work.loyaltySource;
    auto &loyaltyDelta = work.loyaltyDelta;
    auto &counterAllSource = work.counterAllSource;
    auto &counterAllType = work.counterAllType;
    auto &counterAllHeld = work.counterAllHeld;
    auto &rollPart = work.rollPart;
    auto &rollExtraDice = work.rollExtraDice;
    if (result.spend.life > 0 && !serverrules::canLoseLife(player)) {
        return refusedPayment(result, QStringLiteral("your life total can't change, so you can't pay life"));
    }
    if (result.spend.life > 0 && serverrules::payableLife(player, lifeCause) < result.spend.life) {
        return refusedPayment(result, QStringLiteral("a static ability stops you from paying life for this"));
    }

    // Everything checked: tap the sources, spend the mana and life, and record it as one undo step.
    evalScope.reset();
    ManaRecord record;
    record.kind = ManaRecord::PayCost;
    record.cardId = spell->getId();
    record.cardZoneChanges = spell->getZoneChanges();
    record.cardName = result.cardName;
    record.lifePaid = result.spend.life;
    {
        ManaRecord::Payer own;
        own.playerId = player->getPlayerId();
        record.payers.append(own);
    }
    Server_Player *assistHelper = nullptr;
    rules::ManaPool assistSpend;
    if (request.assistAnswered && request.assistAmount > 0) {
        assistHelper = qobject_cast<Server_Player *>(game->getPlayer(request.assistPayerId));
        if (assistHelper) {
            ManaRecord::Payer helperPayer;
            helperPayer.playerId = assistHelper->getPlayerId();
            record.payers.append(helperPayer);
        }
    }
    for (ManaTapResult &tap : taps) {
        ManaTapper(game, player, *library).apply(tap, *ges);
        record.tappedIds << tap.record.cardId;
        record.tappedNames << tap.record.cardName;
        record.lifePaid += tap.record.lifePaid;
        record.offeredTokens += tap.record.offeredTokens;
        if (tap.record.riderRecord) {
            // t8-1010: a painland's damage (life, a spent prevention shield) is undone with the payment.
            record.costSteps(player) += tap.record.riderRecord->steps;
        }
        if (!tap.record.payers.isEmpty()) {
            const QMap<int, int> &tapDeltas = tap.record.payers.first().counterDeltas;
            for (auto it = tapDeltas.cbegin(); it != tapDeltas.cend(); ++it) {
                record.payers.first().counterDeltas[it.key()] += it.value();
            }
        }
    }
    player->syncRestrictedMana();
    const rules::ManaPool poolBeforeSpend = countersOf(player);
    record.lotsSpent = player->restrictedMana().take(result.spend.spend, poolBeforeSpend, purpose);
    for (const ManaTapResult &tap : taps) {
        record.lotsAdded += tap.record.lotsAdded;
        record.provAdded += tap.record.provAdded;
    }
    // CS8: which mana the payment spent, by origin (tapped for this payment: exact; floating before: a range).
    rules::SpentProvenance spentFrom;
    record.provSpent = player->restrictedMana().takeProvenance(
        result.spend.spend, poolBeforeSpend, record.provAdded, spentFrom,
        hasSourceRules ? std::function<bool(const rules::ProvenanceLot &)>(lotAllowed)
                       : std::function<bool(const rules::ProvenanceLot &)>());
    {
        // Compleated: the life beyond the cost's own PayLife parts paid Phyrexian symbols, 2 life each.
        int costLife = 0;
        for (const rules::CostPart &part : result.plan.effectiveCost.parts) {
            if (part.kind == QLatin1String("PayLife") && !part.amountIsX) {
                costLife += part.amount;
            }
        }
        spentFrom.phyrexianLife = qMax(0, result.spend.life - costLife) / 2;
    }
    grantSpentManaKeywords(game, player, library, spell, record);
    // One per-player payment step: takes the given mana types from that player's pool, counts down their persistent
    // mana and records the counter changes and persistent mana spent for undo.
    const auto spendFromPool = [&](Server_Player *payer, const rules::ManaPool &spend, ManaRecord::Payer &entry) {
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const int amount = spend.at(i);
            if (amount == 0) {
                continue;
            }
            const int id = ManaTapper::counterIdFor(payer, rules::ManaPool::letter(i));
            const Server_Counter *counter = payer->getCounters().value(id, nullptr);
            const int before = counter ? counter->getCount() : 0;
            int combat = 0;
            const int persistent = payer->takePersistentMana(i, amount, before, &combat);
            if (persistent > 0) {
                entry.persistentSpent.at(i) += persistent;
                entry.combatSpent.at(i) += combat;
                entry.persistentEpoch = game->getTurnEpoch();
            }
            addToCounter(payer, id, -amount, *ges);
            entry.counterDeltas[id] -= amount;
        }
    };
    spendFromPool(player, result.spend.spend, record.payers.first());
    if (assistHelper) {
        // KW-ASSIST: the helper pays their share from their own pool, any mana in type order (checked above).
        const rules::ManaPool free = poolOf(assistHelper);
        int left = request.assistAmount;
        for (int i = 0; i < rules::ManaPool::TypeCount && left > 0; ++i) {
            const int take = qMin(left, free.at(i));
            if (take > 0) {
                assistSpend.at(i) = take;
                left -= take;
            }
        }
        spendFromPool(assistHelper, assistSpend, record.payers.last());
        result.issues << serverProse(QStringLiteral("cost.assisted"),
                                     QStringLiteral("%1 paid {%2} of the cost (assist)"),
                                     {assistHelper->getPlayerName(), QString::number(request.assistAmount)});
    }
    if (result.spend.life > 0) {
        {
            const Server_Game::LifeLossCauseScope cause(game, player->getPlayerId());
            mutators::changeLife(player, *ges, -result.spend.life, &record.costSteps(player));
        }
        // Mode$ PayLife: life paid as part of the cost, with the amount TriggerCount$LifeAmount reads.
        game->notePlayerEvent(rules::TriggerSpec::Event::PayLife, player->getPlayerId(), result.spend.life);
    }
    for (ManaRecord::Payer &entry : record.payers) {
        for (auto it = entry.counterDeltas.begin(); it != entry.counterDeltas.end();) {
            it = it.value() == 0 ? entry.counterDeltas.erase(it) : std::next(it);
        }
    }
    if (spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        // K-TAIL: the mana spent to cast it (Converge, Adamant, CastTotalManaSpent).
        QList<int> spent;
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            spent << result.spend.spend.at(i) + assistSpend.at(i);
        }
        spell->setManaSpent(spent);
        // Count: `Convoked$Amount`. HAND-EXILE-DISCOUNT reads the number of cards exiled from the hand the same way.
        spell->setConvoked(hasHandExile ? int(handExileIds.size()) : convokeCount, convokedObjects);
        spell->setSpentFrom(spentFrom);
        record.manaSpentRecorded = true;
        spell->setAltCostPaid(result.altCharged ? 1 : 0); // CS3: Count$AltCost.A.B
        spell->setCleaveCast(result.charged.mode == CastMode::Cleave);
        spell->setAltCostKind(result.altCostKind);
        spell->setSpendMatchesPrintedCost(result.spendMatchesPrintedCost);
        record.altCostRecorded = true;
        record.cleaveLine = spellFace && rules::spellAbilityIndexForCast(*spellFace, true) >= 0;
        if (record.cleaveLine) {
            rejudgeArrows(game, player, spell);
        }
        // KW-MAYFLASHSAC: the cast needed flash and the keyword gave it, so a sacrifice is owed once it enters.
        if (library &&
            serverrules::mayFlashSacIsUsed(game, *library, player->getPlayerId(), spell, -1, result.altCharged)) {
            spell->setMayFlashSacrificed(true);
        }
        const int manaSpent = result.spend.spend.total() - convokeCount;
        const int assistManaSpent = assistSpend.total();
        if (!spell->isOfferedAbility() && !spell->isOfferedTrigger() && !request.hasCost &&
            (manaSpent > 0 || (assistHelper && assistManaSpent > 0))) {
            if (!record.turnHistoryBefore) {
                record.turnHistoryBefore = game->getTurnHistory();
                record.turnHistoryEpoch = game->getTurnHistoryEpoch();
            }
            if (manaSpent > 0) {
                game->noteManaSpentToCastSpell(player->getPlayerId(), manaSpent);
            }
            if (assistHelper && assistManaSpent > 0) {
                game->noteManaSpentToCastSpell(assistHelper->getPlayerId(), assistManaSpent);
            }
        }
    }
    if (result.giftCharged) {
        spell->setGiftPromisedTo(result.giftValue);
        record.giftRecorded = true;
        record.recorded.options.setFlag(CastOption::Gift);
    }
    switch (result.charged.mode) {
        case CastMode::Bestow: // marked while pricing: keep it
            overlay.keepBestowed();
            rejudgeArrows(game, player, spell);
            recordCastMode(record, castBefore, result.charged.mode);
            break;
        case CastMode::Prototype:
            spell->setCastMode(CastMode::Prototype);
            overlay.keepPrototyped();
            recordCastMode(record, castBefore, result.charged.mode);
            break;
        case CastMode::Evoke:
        case CastMode::Surge:
        case CastMode::Blitz:
        case CastMode::Dash:
        case CastMode::Impend:
        case CastMode::Mutate:
        case CastMode::Warp:
        case CastMode::WebSling:
        case CastMode::Overload:
            spell->setCastMode(result.charged.mode);
            recordCastMode(record, castBefore, result.charged.mode);
            break;
        default: // the others leave no mode on the card
            break;
    }
    if (!result.charged.backFace.isEmpty()) {
        // Disturb / More Than Meets the Eye: the spell is the back face from now on (CR 712.11); undo puts the face
        // it was cast as back.
        record.faceRecorded = true;
        record.faceBefore = overlay.faceBeforePreview();
        overlay.keepFace(); // committed: the face stays
        spell->setActiveFace(result.charged.backFace);
        player->setCardAttrHelper(*ges, player->getPlayerId(), ZoneNames::STACK, spell->getId(), AttrActiveFace,
                                  result.charged.backFace);
    }
    if (result.charged.options.testFlag(CastOption::Kicked) || result.charged.options.testFlag(CastOption::Buyback)) {
        spell->setKickerPaid(result.charged.options.testFlag(CastOption::Kicked) ? result.kicksValue
                                                                                 : spell->getTimesKicked(),
                             result.charged.options.testFlag(CastOption::Buyback));
        record.kickRecorded = true;
    }
    if (result.replicateCharged) {
        spell->setTimesReplicated(result.replicatesValue);
        record.kickRecorded = true; // undone with the kick count
    }
    if (result.repeatedCostCharged) {
        spell->setTimesCostRepeated(result.repeatedCostValue);
        record.kickRecorded = true; // undone with the kick count
    }
    if (millAmount > 0) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Mill;
        step.playerId = player->getPlayerId();
        step.milledCardIds = serverrules::millForCost(player, *ges, millAmount);
        if (!step.milledCardIds.isEmpty()) {
            record.costSteps(player).append(step);
        }
    }
    if (loyaltySource) {
        const int loyaltyId = loyaltySource->counterIdForType(QStringLiteral("loyalty"));
        const int before = loyaltySource->getCounters().value(loyaltyId, 0);
        if (loyaltyDelta < 0) {
            effecthandlers::removeCounters(*ges, player, loyaltySource->getZone(), loyaltySource,
                                           QStringLiteral("loyalty"), -loyaltyDelta);
        } else {
            mutators::setCardCounterByType(*ges, player->getPlayerId(), loyaltySource->getZone(), loyaltySource,
                                           QStringLiteral("loyalty"), before + loyaltyDelta);
        }
        record.loyaltyRecorded = true;
        record.loyaltySourceId = loyaltySource->getId();
        record.loyaltySourceName = loyaltySource->getName();
        record.loyaltyDelta = loyaltyDelta;
        record.loyaltyBefore = before;
        record.loyaltyPrevEpoch = loyaltySource->getLoyaltyPaidEpoch();
        loyaltySource->recordLoyaltyAct(game->getTurnEpoch());
        if (before + loyaltyDelta <= 0) {
            result.issues << serverProse(
                QStringLiteral("cost.no_loyalty_left"),
                QStringLiteral("%1 has no loyalty left; put it into the graveyard (state-based action)"),
                {loyaltySource->getName()});
        }
    }
    if (counterAllSource) {
        effecthandlers::removeCounters(*ges, player, counterAllSource->getZone(), counterAllSource, counterAllType,
                                       counterAllHeld);
        spell->setCostCountersRemoved(counterAllHeld);
        record.counterAllRecorded = true;
        record.counterAllSourceId = counterAllSource->getId();
        record.counterAllType = counterAllType;
        record.counterAllRemoved = counterAllHeld;
    }
    if (rollPart) {
        // COST-ROLL-X (CR 601.2h): the die is rolled as the cost is paid; its result is the ability's X from here on.
        const int sides = rollPart->rollSides();
        QList<int> dieValues;
        for (int die = 0; die <= rollExtraDice; ++die) {
            dieValues.append(int(rng->rand(1, sides)));
        }
        int value = 0; // the extra dice are ignored from the lowest up: the highest die is the one that counts
        for (const int one : std::as_const(dieValues)) {
            value = qMax(value, one);
        }
        Event_RollDie rolled;
        rolled.set_sides(static_cast<uint32_t>(sides));
        rolled.set_value(static_cast<uint32_t>(value));
        for (const int one : std::as_const(dieValues)) {
            rolled.add_values(static_cast<uint32_t>(one));
        }
        ges->enqueueGameEvent(rolled, player->getPlayerId());
        spell->setCostRollResult(rollPart->description.trimmed(), value);
        record.rollRecorded = true;
        if (game->getAutomateCardEffects()) {
            for (const rules::TriggerSpec::Event kind :
                 {rules::TriggerSpec::Event::RolledDie, rules::TriggerSpec::Event::RolledDieOnce}) {
                TriggerEvent event;
                event.kind = kind;
                event.controllerId = player->getPlayerId();
                event.eventAmount = value;
                event.rollSides = sides;
                event.rollHighest = kind == rules::TriggerSpec::Event::RolledDieOnce ? value : -1;
                event.turnPlayerId = game->turn().getActivePlayer();
                game->noteTriggerEvent(event);
            }
        }
    }
    // COST-COUNTERS: pay the source's own counters before the picks, because a pick may sacrifice the source itself
    // (Quest for the Holy Relic and the other Quests). Recording selfCounterBefore while it is still on the
    // battlefield also lets undo put the counters back after the leave step returns it.
    if (selfCostSource) {
        record.selfCostSourceId = selfCostSource->getId();
        record.selfUntapped = selfUntap && mutators::setCardTapped(player, *ges, selfCostSource, false, true);
        if (selfCounterAmount > 0) {
            record.selfCounterType = selfCounterType;
            record.selfCounterRemoved = selfCounterAmount;
            record.selfCounterBefore =
                selfCostSource->getCounters().value(selfCostSource->counterIdForType(selfCounterType), 0);
            effecthandlers::removeCounters(*ges, player, selfCostSource->getZone(), selfCostSource, selfCounterType,
                                           selfCounterAmount);
        }
    }
    // COST-PAID-LKI: every card moved, tapped or exiled to pay this cost, whichever route paid it, is recorded in one
    // place and put on the stack item once, with the paid X, below.
    CostPaidCards paidCards;
    // EXILED-WITH (CR 607.2a): the one place that decides which exiles link to the host's exiled-with reader: a cost
    // the host's own script wrote (its printed cost, an alternative cost or Escape / Delve it prints) links; a cost
    // another source grants (Underworld Breach's escape, a granted alternative cost or Delve) does not.
    QList<RememberedObject> ownCostExiled;
    const auto noteOwnCostExiles = [&](size_t from, bool own) {
        if (own) {
            ownCostExiled.append(paidCards.exiledObjects.mid(from));
        }
    };
    if (altPickSpec && !altChosen.isEmpty()) {
        const size_t exiledBeforeAltPick = paidCards.exiledObjects.size();
        // WEB-SLINGING: the creature returned as the alternative cost is recorded as it was (`Returned$CardManaCost`).
        applyAltPicks(game, player, *library, *altPickSpec, altChosen, *ges, record, result.issues, &paidCards,
                      (abilityPicked || sneakChosen) ? spell->getId() : -1, false);
        if (result.optionalCostCharged && !paidCards.empty()) {
            // The sacrifice or the tap is made, so the spell counts as cast that way.
            if (teamworkMin > 0) {
                spell->setTeamwork(1);
            } else {
                spell->setBargained(1);
            }
            record.optionalCostRecorded = true;
        }
        noteOwnCostExiles(exiledBeforeAltPick, altPickIsOwn);
        if (abilityPicked && altPickSpec->kind == rules::AltCostPick::Tap) {
            // The cards the cost tapped are chosen now: a static AbilityCast line that remembers them runs on this
            // second note of the activation (its first was made before they were known).
            if (Server_Card *activated = spell->getOfferedTriggerSource()) {
                record.tappedNoted = true;
                record.tappedNoteResolveId = game->hasResolveHistory() ? game->lastResolveRecord().id : -1;
                noteAbilityActivated(player, *library, activated, spell, spell->getOfferedActivationKinds(), true);
            }
        }
    }
    const size_t exiledBeforeOwnCost = paidCards.exiledObjects.size();
    if (!exileCostIds.isEmpty()) {
        rules::AltCostPick fromTable;
        fromTable.kind = rules::AltCostPick::ReturnToHand; // the permanent path, sent to exile instead
        applyAltPicks(game, player, *library, fromTable, exileCostIds, *ges, record, result.issues, &paidCards, -1,
                      true);
    }
    if (!beholdChosen.isEmpty()) {
        rules::AltCostPick fromHand;
        fromHand.kind = rules::AltCostPick::ExileFromHand;
        rules::AltCostPick fromTable;
        fromTable.kind = rules::AltCostPick::ReturnToHand; // the permanent path, sent to exile instead
        QList<int> handIds;
        QList<int> tableIds;
        for (const int id : beholdChosen) {
            (beholdInHand.contains(id) ? handIds : tableIds).append(id);
        }
        applyAltPicks(game, player, *library, fromHand, handIds, *ges, record, result.issues, &paidCards);
        applyAltPicks(game, player, *library, fromTable, tableIds, *ges, record, result.issues, &paidCards, -1, true);
    }
    noteOwnCostExiles(exiledBeforeOwnCost, true);
    if (harmonizeTapId >= 0 && table) {
        // KW-HARMONIZE: the creature tapped for the reduction is part of this payment; undo untaps it with the rest.
        if (Server_Card *creature = table->getCard(harmonizeTapId)) {
            if (mutators::setCardTapped(player, *ges, creature, true, true)) {
                record.tappedIds << harmonizeTapId;
                record.tappedNames << creature->getName();
            }
        }
    }
    if (!improvisePickIds.isEmpty() && table) {
        // KW-IMPROVISE: the artifacts picked are tapped with the payment; undo untaps them with the rest.
        for (const int id : improvisePickIds) {
            Server_Card *artifact = table->getCard(id);
            if (artifact && mutators::setCardTapped(player, *ges, artifact, true, true)) {
                record.tappedIds << id;
                record.tappedNames << artifact->getName();
            }
        }
    }
    if (!delvePickIds.isEmpty()) {
        // KW-DELVE: the picked graveyard cards are exiled with the payment; its record returns them on undo.
        rules::AltCostPick fromGrave;
        fromGrave.kind = rules::AltCostPick::ExileFromGrave;
        fromGrave.count = delvePickIds.size();
        const size_t exiledBeforeDelve = paidCards.exiledObjects.size();
        applyAltPicks(game, player, *library, fromGrave, delvePickIds, *ges, record, result.issues, &paidCards);
        noteOwnCostExiles(exiledBeforeDelve, alt.delvePrinted);
    }
    if (!handExileIds.isEmpty()) {
        // HAND-EXILE-DISCOUNT: the picked hand cards are exiled with the payment; its record returns them on undo.
        rules::AltCostPick fromHand = handExilePick;
        fromHand.count = handExileIds.size();
        const size_t exiledBeforeHandExile = paidCards.exiledObjects.size();
        applyAltPicks(game, player, *library, fromHand, handExileIds, *ges, record, result.issues, &paidCards);
        noteOwnCostExiles(exiledBeforeHandExile, true);
    }
    // A source the same cost sacrificed, exiled or returned has left the battlefield (and may be deleted): no tap.
    if (ownTapSource && table && table->getCard(ownTapSourceId) == ownTapSource &&
        mutators::setCardTapped(player, *ges, ownTapSource, true, true)) {
        record.ownTapId = ownTapSourceId;
        record.ownTapName = ownTapSource->getName();
    }
    // COST-PAID-LKI: the one commit of what the payment took: the announced X and every card's facts. Undo clears
    // both from the same record flags.
    if (result.xCharged) {
        spell->setXPaid(result.xValue);
        record.xRecorded = true;
    }
    if (!paidCards.empty()) {
        spell->setPaidCards(
            paidCards.sacrificed.isEmpty() ? std::nullopt
                                           : std::optional<QList<rules::CardFacts>>(paidCards.sacrificed),
            paidCards.discarded.isEmpty() ? std::nullopt : std::optional<QList<rules::CardFacts>>(paidCards.discarded),
            paidCards.sacrificedObjects, paidCards.discardedObjects,
            paidCards.exiled.isEmpty() ? std::nullopt : std::optional<QList<rules::CardFacts>>(paidCards.exiled),
            paidCards.exiledObjects);
        if (!paidCards.tapped.isEmpty()) {
            spell->setPaidTapped(std::optional<QList<rules::CardFacts>>(paidCards.tapped), paidCards.tappedObjects);
        }
        if (!paidCards.returned.isEmpty()) {
            spell->setPaidReturned(std::optional<QList<rules::CardFacts>>(paidCards.returned));
        }
        record.paidRecorded = true;
    }
    if (!ownCostExiled.isEmpty()) {
        // EXILED-WITH (CR 607.2a): a card exiled to pay the host's own cost is exiled with the spell (or the source of
        // the ability), so `Defined$ ExiledWith` finds it. The record follows the spell onto the battlefield.
        const bool offered = spell->isOfferedTrigger() || spell->isOfferedAbility();
        Server_Card *host = offered ? spell->getOfferedTriggerSource() : spell;
        if (host && effecthandlers::hostReadsExiledWith(*library, spell, host)) {
            const QString exiledByCard = serverrules::linkedCardOfAbility(*library, spell, host).value_or(QString());
            for (const RememberedObject &object : ownCostExiled) {
                if (Server_Card *exiled = serverrules::sameObject(game, object)) {
                    record.exiledWithIds.append(
                        effecthandlers::addExiledWithRecord(game, host, effectsupport::zoneChangesAsSource(spell, host),
                                                            exiledByCard, player, exiled, true));
                }
            }
        }
    }
    if (!paidCards.revealed.isEmpty()) {
        // PAID-REVEALED: a reveal moves nothing, so there is nothing to undo, but what was shown is remembered for
        // `Revealed$CardPower` (Titan's Presence).
        spell->setPaidRevealed(std::optional<QList<rules::CardFacts>>(paidCards.revealed));
    }
    if (!request.hasCost) {
        game->noteCastKicks(player->getPlayerId(), spell, std::max(0, spell->getTimesKicked()));
        game->noteSpellCostPaid(spell); // Spell.ManaSpent / Spell.Kicked cast triggers are judged now
    }
    if (escapeApplied && spell->castAs().mode != CastMode::Escape) {
        spell->setCastMode(CastMode::Escape);
        recordCastMode(record, castBefore, CastMode::Escape);
    }
    if (!request.hasCost && !spell->isOfferedAbility() && !spell->isOfferedTrigger()) {
        // CAST-OPTION: the spell keeps the option CostPayer priced (stack-leave rules read this record, not the card's
        // keywords). A route that already stored the same option needs no undo entry.
        QString optionKey;
        bool exiles = false;
        QString leaveReason;
        if (selectedOption) {
            optionKey = selectedOption->key;
            exiles = selectedOption->exilesOnLeave;
            leaveReason = selectedOption->leaveReason;
        } else if (!spell->getCastOption().isEmpty()) {
            optionKey = spell->getCastOption();
            exiles = spell->getCastOptionExilesOnLeave();
            leaveReason = spell->getCastOptionLeaveReason();
        } else {
            optionKey = QStringLiteral("normal");
        }
        result.castOption = optionKey;
        if (optionKey != spell->getCastOption() || exiles != spell->getCastOptionExilesOnLeave() ||
            leaveReason != spell->getCastOptionLeaveReason()) {
            record.castOptionRecorded = true;
            record.castOptionBefore = spell->getCastOption();
            record.castExilesBefore = spell->getCastOptionExilesOnLeave();
            record.castLeaveReasonBefore = spell->getCastOptionLeaveReason();
            spell->setCastOption(optionKey, exiles, leaveReason);
        }
    }
    result.record = record;
    result.outcome = CostPayResult::Paid;
    return result;
}

CostPayResult CostPayer::pay(Server_Card *spell,
                             const CostPayRequest &request,
                             const QList<ManaRecord> &history,
                             GameEventStorage *ges) const
{
    PayWork work(game, spell, request, history, ges);
    if (const std::optional<CostPayResult> done = resolveMode(work)) {
        return *done;
    }
    if (const std::optional<CostPayResult> done = totalCost(work)) {
        return *done;
    }
    if (const std::optional<CostPayResult> done = applyReductions(work)) {
        return *done;
    }
    if (const std::optional<CostPayResult> done = choosePayment(work)) {
        return *done;
    }
    return commit(work);
}

QString landTapManaSignature(Server_Game *game,
                             Server_Player *player,
                             const rules::CardScriptLibrary &library,
                             const Server_Card *card)
{
    if (!game || !player || !card || card->getFaceDown()) {
        return {};
    }
    const rules::CardFace *facePtr = serverrules::printedFaceOf(library, card);
    if (!facePtr) {
        return {};
    }
    const rules::CardFace &face = *facePtr;

    // Group lands by their own printed/copied mana production (ignoring removable board-wide statics such as Blood Moon
    // or other permanents' Urborg/Yavimaya effects) so board organization stays stable when those leave.
    QList<rules::ManaAbility> abilities = rules::manaAbilities(face);
    applyUpgrades(game, library, card, face, abilities);

    // Apply the card's own self-matching Continuous AddType$ statics (e.g. Urborg/Yavimaya shapes) using its own
    // printed/copied types only, so Urborg enters as "B" regardless of whether Blood Moon is on the board.
    if (!face.statics.isEmpty()) {
        QStringList ownTypes = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (!card->getCopyOf().isEmpty()) {
            card->getCopyMods().applyToTypes(ownTypes);
        }
        rules::CardFacts selfFacts;
        selfFacts.typesKnown = true;
        selfFacts.types = ownTypes;
        selfFacts.isSource = true;
        selfFacts.youControl = true;
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        for (const rules::ScriptAbility &st : face.statics) {
            if (st.api != QLatin1String("Continuous") || !rules::TypeGrant::isOn(st)) {
                continue;
            }
            const rules::TypeGrant grant = rules::TypeGrant::parse(st, face.svars);
            if (!grant.supported() || grant.types.isEmpty()) {
                continue;
            }
            if (grant.condition.conditional) {
                const bool includeKw = serverrules::conditionReadsKeywords(grant.condition, face.svars);
                const auto board = serverrules::buildBoardShared(
                    players, library, player,
                    serverrules::conditionNeedsSource(grant.condition, face.svars) ? card : nullptr,
                    serverrules::anyTypeChangingStatic(players, library), includeKw);
                if (grant.condition.evaluate(grant.condition.measure(*board, face.svars)) != rules::Match::Yes) {
                    continue;
                }
            }
            if (grant.affected.matches(selfFacts) != rules::Match::Yes) {
                continue;
            }
            QStringList withLand = grant.types;
            if (!withLand.contains(QLatin1String("Land"))) {
                withLand.prepend(QStringLiteral("Land"));
            }
            for (const rules::ManaAbility &basic : rules::manaAbilities(rules::CardFace{}, withLand)) {
                if (!basic.source.startsWith(QLatin1String("basic:"))) {
                    continue;
                }
                const bool alreadyPresent =
                    std::any_of(abilities.cbegin(), abilities.cend(),
                                [&](const rules::ManaAbility &existing) { return existing.source == basic.source; });
                if (!alreadyPresent) {
                    abilities.append(basic);
                }
            }
        }
    }

    auto isCostUnsupported = [](const rules::ManaAbility &a) {
        return std::any_of(a.unsupported.cbegin(), a.unsupported.cend(), [](const QString &reason) {
            return reason.startsWith(QLatin1String("mana-cost:")) || reason == QLatin1String("grant:Mana.cost");
        });
    };
    auto hasDisqualifyingUnsupported = [](const rules::ManaAbility &a) {
        if (a.condition.conditional && !a.condition.reasons.isEmpty()) {
            return true;
        }
        static const QSet<QString> kHarmlessReasons = {
            QStringLiteral("param:Mana.SubAbility"),        QStringLiteral("param:Mana.AddsKeywords"),
            QStringLiteral("param:Mana.AddsKeywordsUntil"), QStringLiteral("param:Mana.AddsTriggers"),
            QStringLiteral("param:Mana.RestrictValid"),     QStringLiteral("param:Mana.ActivationLimit"),
            QStringLiteral("param:Mana.Exhaust"),           QStringLiteral("param:Mana.SorcerySpeed"),
            QStringLiteral("param:Mana.ActivationPhases"),  QStringLiteral("param:SubAbility"),
            QStringLiteral("param:ActivationLimit"),        QStringLiteral("param:Exhaust"),
        };
        return std::any_of(a.unsupported.cbegin(), a.unsupported.cend(),
                           [](const QString &reason) { return !kHarmlessReasons.contains(reason); });
    };

    QList<rules::ManaAbility> freeTier;
    QList<rules::ManaAbility> paidTier;
    for (const rules::ManaAbility &a : abilities) {
        if (!a.taps || a.untaps || a.sacrificesSelf || !a.sacValid.isEmpty() || !a.tapValid.isEmpty() ||
            !a.cardPick.kind.isEmpty() || a.doublePool || a.notedType || isCostUnsupported(a)) {
            continue;
        }
        if (!a.hasManaCost && a.counterCostType.isEmpty() && a.xCounter.isEmpty()) {
            freeTier.append(a);
        } else {
            paidTier.append(a);
        }
    }

    auto collectTier = [&](const QList<rules::ManaAbility> &tier, bool &unusable) {
        unusable = false;
        QString raw;
        for (const rules::ManaAbility &a : tier) {
            if (a.chosenColor && card->getChosenColor().isEmpty()) {
                unusable = true;
                return QString();
            }
            if (!a.isSupported() && hasDisqualifyingUnsupported(a)) {
                unusable = true;
                return QString();
            }
            if (a.condition.conditional) {
                const rules::Match cond = conditionHolds(a, face, card, player, game, library);
                if (cond == rules::Match::No) {
                    continue;
                }
                if (cond == rules::Match::Unknown) {
                    unusable = true;
                    return QString();
                }
            }
            if (a.reflected) {
                bool known = true;
                const QString got = reflectedOptions(a, card, player, game, library, known);
                if (!known) {
                    unusable = true;
                    return QString();
                }
                raw += got;
            } else if (a.eachColor) {
                bool known = true;
                const QString got = eachColorLetters(a, player, game, library, known);
                if (!known) {
                    unusable = true;
                    return QString();
                }
                raw += got;
            } else {
                raw += lettersOf(a, card, player, library);
            }
        }
        return raw;
    };

    bool unusable = false;
    QString raw = collectTier(freeTier, unusable);
    if (unusable) {
        return {};
    }
    if (raw.isEmpty()) {
        raw = collectTier(paidTier, unusable);
        if (unusable) {
            return {};
        }
    }

    QString colored;
    for (const QChar c : rules::wubrgLetters()) {
        if (raw.contains(c)) {
            colored.append(c);
        }
    }
    if (colored == rules::wubrgLetters()) {
        QString idRaw;
        for (const Server_Card *commander : player->getCommanders()) {
            if (const auto found = library.find(commander->getName())) {
                idRaw += rules::colorIdentity(*found.script);
            }
        }
        QString identity;
        for (const QChar c : rules::wubrgLetters()) {
            if (idRaw.contains(c)) {
                identity.append(c);
            }
        }
        if (!identity.isEmpty()) {
            return identity;
        }
    }
    if (!colored.isEmpty()) {
        return colored;
    }
    if (raw.contains(QLatin1Char('C'))) {
        return QStringLiteral("C");
    }
    return {};
}
