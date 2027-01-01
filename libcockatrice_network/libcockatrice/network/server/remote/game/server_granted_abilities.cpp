#include "server_granted_abilities.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_top_card_statics.h"

#include <QMap>
#include <QSet>
#include <algorithm>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/granted_abilities_link_spec.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>
#include <map>
#include <memory>
#include <mutex>

namespace
{
/// One static @p receiver has from another permanent (BoardEvalCache::grantedStatics keeps the board's list of them).
struct GrantedOnBoard
{
    const Server_Player *player;
    const Server_Card *receiver;
    GrantedStatic line;
};

/// J2d: the grant sits on a `RemoveAllAbilities$` line, which removes first and grants after ("loses all abilities and
/// has ..."), so the grant outlives that line's own removal.
bool lineRemovesAbilities(const ContinuousStatic &line)
{
    return !line.effect && line.ability && rules::GrantedAbilitiesLinkSpec(*line.ability).hasRemoveAllAbilities();
}

/// `G:<controllerId>:<grantorCardId>:<SVar>`. Card ids are per player, so the grantor's controller is part of the key:
/// two players' grantors can share an id and an SVar name.
QString grantKey(const ContinuousStatic &line, const QString &svar)
{
    // EFFECT-GRANTS: two Effects of one card (two resolves) must not share a key: the effect's stamp tells them apart.
    return QStringLiteral("G:%1:%2:%3%4")
        .arg(line.player ? line.player->getPlayerId() : -1)
        .arg(line.source->getId())
        .arg(svar, line.effect ? QStringLiteral("@%1").arg(line.effect->timestamp) : QString());
}

/// Whether @p selector tests nothing that depends on the card's keywords: only its type and the plain relations below.
/// Any other property counts as one that may (`withFlying`, `CanEnchantSource`, "has no abilities").
bool ignoresKeywords(const rules::ValidSelector &selector)
{
    static const QSet<QString> plain = {"YouCtrl", "OppCtrl", "YouDontCtrl", "YouOwn",  "OppOwn", "YouDontOwn", "Self",
                                        "Other",   "token",   "nonToken",    "nonLand", "tapped", "untapped"};
    const QStringList alternatives = selector.source.split(QLatin1Char(','));
    return std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &alternative) {
        const qsizetype dot = alternative.indexOf(QLatin1Char('.'));
        const QStringList props = dot < 0 ? QStringList() : alternative.mid(dot + 1).split(QLatin1Char('+'));
        return !alternative.trimmed().isEmpty() && std::all_of(props.cbegin(), props.cend(), [](const QString &prop) {
            return plain.contains(prop.trimmed());
        });
    });
}

/// Whether the activation gate of @p line (`IsPresent$`, `CheckSVar$`, `PlayerTurn$` ...) holds for the permanent that
/// has it: "you" is its controller and "this" the permanent, while the SVars are those of the face holding the line.
bool activationGateHolds(ContinuousWalk &walk,
                         const Server_Card *card,
                         const rules::CardFace &face,
                         const rules::ScriptAbility &line)
{
    const rules::StaticCondition gate = rules::StaticCondition::parseParams(line);
    if (!gate.conditional) {
        return true;
    }
    const Server_Player *controller =
        card->getZone() ? qobject_cast<const Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    return controller && walk.gate({controller, card, &face, &line}, gate) == rules::Match::Yes;
}
} // namespace

int grantedActivationKey(const QString &grantorName, const QString &svar)
{
    // Above every ability index and every TriggerSpec::activationKey / resolvedKey.
    constexpr int kBase = 1 << 24;
    return kBase + static_cast<int>(qHash(grantorName + QChar(0x1f) + svar) % kBase);
}

QList<rules::ScriptAbility> liveStaticsOf(const Server_Card *source, const rules::CardFace &face)
{
    QList<rules::ScriptAbility> result = face.statics;
    for (const rules::ScriptAbility &line : face.statics) {
        if (!rules::GrantedAbilitiesLinkSpec(line).hasAddStaticAbility() ||
            !rules::GrantedAbilitiesLinkSpec(line).hasStation()) {
            continue; // cheap test first
        }
        const rules::AbilityGrant grant = rules::AbilityGrant::parse(line, face);
        if (!grant.stationStatics || source->getCounter(source->counterIdForType(QStringLiteral("CHARGE"))) <
                                         rules::GrantedAbilitiesLinkSpec(line).station().trimmed().toInt()) {
            continue;
        }
        for (const QString &name : grant.statics) {
            result.append(rules::grantedAbilityLine(face, name));
        }
    }
    return result;
}

ContinuousWalk::ContinuousWalk(Server_Game *_game, const rules::CardScriptLibrary &_library, const Server_Card *_card)
    : game(_game), library(_library), card(_card), players(serverrules::livePlayers(_game))
{
}

rules::Match ContinuousWalk::gate(const ContinuousStatic &line, const rules::StaticCondition &condition)
{
    if (!typesMutable) {
        typesMutable = serverrules::anyTypeChangingStatic(players, library);
    }
    const Server_Card *boardSource =
        serverrules::conditionNeedsSource(condition, line.face->svars) ? line.source : nullptr;
    const bool boardKeywords = serverrules::conditionReadsKeywords(condition, line.face->svars);
    const std::shared_ptr<const rules::BoardView> board =
        serverrules::buildBoardShared(players, library, line.player, boardSource, *typesMutable, boardKeywords);
    return condition.evaluate(condition.measure(*board, line.face->svars));
}

rules::Match ContinuousWalk::affects(const ContinuousStatic &line,
                                     const rules::ValidSelector &affected,
                                     const QStringList *keywords,
                                     bool keywordsIncomplete) const
{
    // The source and its chosen mode are known without the card's facts, which are slow to build (#4595).
    if ((line.source != card && affected.namesOnlySource()) ||
        affected.ruledOutByChosenMode(line.source->getChosenMode())) {
        return rules::Match::No;
    }
    const bool youControl = card->getZone() && card->getZone()->getPlayer() == line.player;
    // The current keywords come from walks like this one, so they are only worked out for a selector that may read
    // them: otherwise the goad, keyword and removal reads start each other again at every step (#4319).
    rules::CardFacts facts =
        serverrules::factsOf(library, card, youControl, line.source == card, line.source->getParentCard() == card,
                             line.source, keywords || !ignoresKeywords(affected));
    // COMBAT-SELECTOR-PROPS: a keyword grant's Affected$ may name the source's combat relations
    // (blockingSource / blockedBySource); the walk's own board is the one they are read from.
    if (game) {
        serverrules::fillCombatRelations(facts, card, line.source, nullptr, game->getCombat(), line.player);
    }
    if (line.effect) {
        serverrules::markRemembered(facts, *line.effect, card);
    }
    if (keywords) {
        facts.keywordsKnown = true;
        facts.keywordsIncomplete = keywordsIncomplete;
        QStringList list = *keywords;
        for (const QString &k : facts.keywords) {
            if (k.startsWith(QLatin1Char('#'))) {
                list.append(k); // the saddled / cast markers (rules::TriggerSelfState) are not keywords
            }
        }
        facts.keywords = list;
    }
    rules::Match match = rules::Match::No;
    rules::ValidSelector selector = affected;
    if (line.effect && line.effect->chosenNumber && selector.readsChosenNumber(line.face->svars)) {
        // `Creature.cmcEQChosen`, `Card.cmcLTX` with `X:Count$ChosenNumber`: the Effect stamped the number, so the
        // selector's X is that number (a card's own xValue still wins in ValidSelector::matches).
        selector.bindX(*line.effect->chosenNumber);
    }
    match = selector.matches(facts);
    // GRANT-STATIC: the grantor's own gate or selector was undecidable, so a Yes here is only a maybe.
    return line.uncertain && match == rules::Match::Yes ? rules::Match::Unknown : match;
}

StaticGrants::StaticGrants(Server_Game *_game,
                           const rules::CardScriptLibrary &_library,
                           bool costLines,
                           bool _combatLines,
                           bool _playLines,
                           bool _panharmoniconLines,
                           bool _replacementLines,
                           const QString &onlyKey)
    : game(_game), library(_library), combatLines(_combatLines), playLines(_playLines),
      panharmoniconLines(_panharmoniconLines), replacementLines(_replacementLines)
{
    if (combatLines || costLines || playLines) {
        // AG2/AG4: an Animate buff's statics are read by the combat, cost and play-permission readers
        // (grantedAbilityLine returns them for the receiver).
        anyAnimated = hasAnyGrantedLines(game, GrantedLineKind::Statics);
    }
    auto scanSource = [&](const Server_Player *player, const Server_Card *source) {
        const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
        if (!face) {
            return;
        }
        for (const rules::ScriptAbility &line : face->statics) {
            const bool grants = rules::GrantedAbilitiesLinkSpec(line).hasAddStaticAbility() ||
                                rules::GrantedAbilitiesLinkSpec(line).hasAddReplacementEffect() ||
                                rules::GrantedAbilitiesLinkSpec(line).hasAddReplacementEffects();
            if (!grants || rules::GrantedAbilitiesLinkSpec(line).hasStation()) {
                continue; // cheap test first; a Station line is the source's own (liveStaticsOf)
            }
            if (!onlyKey.isEmpty() && !rules::staticMayCarry(*face, line, onlyKey)) {
                continue;
            }
            rules::AbilityGrant grant = rules::AbilityGrant::parse(line, *face);
            const bool keep = replacementLines     ? grant.replacementStatics
                              : playLines          ? grant.playStatics
                              : panharmoniconLines ? grant.panharmoniconStatics
                              : combatLines        ? grant.combatStatics
                              : costLines          ? grant.costStatics
                                                   : grant.otherStatics;
            const bool onlyItself = grant.affected.namesOnlySource();
            if (onlyItself && grant.affected.ruledOutByChosenMode(source->getChosenMode())) {
                continue; // a Siege whose mode isn't the one asked for grants nothing to anyone (#4595)
            }
            if (keep) {
                const bool uncertain = abilityLossOf(game, library, source).kind == AbilityLossKind::Unknown;
                grantors.append({player, source, face, &line, std::move(grant), uncertain, onlyItself});
            }
        }
    };
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureStaticIndex(*cache);
        if (!cache->anyStaticGrantor && !(replacementLines && cache->anyReplacementGrantor)) {
            return;
        }
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            if (ref.hasStaticGrantor || replacementLines) {
                scanSource(ref.player, ref.card);
            }
        }
        return;
    }
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        for (const Server_Card *source : serverrules::permanentsOf(player)) {
            scanSource(player, source);
        }
    }
}

QList<GrantedStatic> StaticGrants::of(const Server_Card *receiver) const
{
    QList<GrantedStatic> result;
    const Server_CardZone *zone = receiver->getZone();
    // A card kept in exile holds an Animate's grants too (KEPT-IN-EXILE, t8-507), but only the play-permission reader
    // asks for them (Monk Class: "it has `You may cast this card from exile ...`").
    const bool inExile = playLines && zone && zone->getName() == ZoneNames::EXILE;
    if (empty() || !zone || (zone->getName() != ZoneNames::TABLE && !inExile) || !serverrules::exists(receiver)) {
        return result;
    }
    if (anyAnimated && zone->getPlayer()) {
        // AG2: an Animate's `staticAbilities$`. The buff is the grant (it ends with its duration, the permanent leaving
        // or the resolve being undone); the line and its SVars come from the animating card's face. "Self" is the
        // receiver, so the line is held by the receiver. A later lose-all-abilities drops the line.
        for (const LiveGrantedLine &entry : liveGrantedLines(game, receiver, GrantedLineKind::Statics)) {
            const EndOfTurnBuff &buff = *entry.buff;
            if (buff.sourceName.isEmpty()) {
                continue;
            }
            // CR 400.7: in exile the buff belongs to this object only until it next changes zones.
            if (inExile && (buff.keptOnZoneChanges < 0 || buff.targetCard.data() != receiver ||
                            buff.keptOnZoneChanges != receiver->getZoneChanges())) {
                continue;
            }
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                continue;
            }
            const int index = lookup.script->faceIndex(buff.sourceName);
            const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
            for (const QString &name : entry.lines) {
                if (face.svars.contains(name)) {
                    result.append({rules::grantedAbilityLine(face, name), &face, name, !entry.certain, buff.timestamp});
                }
            }
        }
    }
    // A face-down permanent keeps what an animation gave it (above); other grants don't reach it here.
    if (inExile || receiver->getFaceDown() ||
        std::none_of(grantors.cbegin(), grantors.cend(),
                     [receiver](const Grantor &grantor) { return grantor.mayReach(receiver); })) {
        return result;
    }
    ContinuousWalk walk(game, library, receiver);
    // CR 613.1f: a receiver that lost all its abilities keeps only the grants made after the removal (Turn to Frog).
    const AbilityLoss receiverLoss = abilityLossOf(game, library, receiver);
    for (const Grantor &grantor : grantors) {
        if (!grantor.mayReach(receiver)) {
            continue;
        }
        // The outer line is the grantor's: its "You" is the grantor's controller, its "Self" the grantor.
        const ContinuousStatic outer{grantor.player, grantor.source, grantor.face, grantor.line, nullptr};
        bool uncertain = grantor.uncertain;
        if (grantor.grant.condition.conditional) {
            const rules::Match gate = walk.gate(outer, grantor.grant.condition);
            if (gate == rules::Match::No) {
                continue;
            }
            uncertain = uncertain || gate == rules::Match::Unknown;
        }
        const rules::Match match = walk.affects(outer, grantor.grant.affected);
        if (match == rules::Match::No) {
            continue;
        }
        uncertain = uncertain || match == rules::Match::Unknown;
        const quint64 stamp = (receiver->getTimestamp() && grantor.source->getTimestamp())
                                  ? qMax(receiver->getTimestamp(), grantor.source->getTimestamp())
                                  : 0;
        const GrantedSurvival survival = grantedSurvives(receiverLoss, stamp, lineRemovesAbilities(outer));
        if (survival == GrantedSurvival::Lost) {
            continue;
        }
        uncertain = uncertain || survival == GrantedSurvival::Unknown;
        for (const QString &name : grantor.grant.statics) {
            result.append({rules::grantedAbilityLine(*grantor.face, name), grantor.face, name, uncertain, stamp});
        }
        for (const QString &name : grantor.grant.replacements) {
            result.append({rules::ScriptAbility::parse(grantor.face->svars.value(name)), grantor.face, name, uncertain,
                           stamp, grantor.source});
        }
    }
    return result;
}

QList<GrantedStatic> StaticGrants::ofEntering(const Server_Card *entering,
                                              const rules::CardFacts &facts,
                                              const Server_Player *controller,
                                              int ownerId,
                                              const QSet<const Server_Card *> &enteringSet) const
{
    QList<GrantedStatic> result;
    if (grantors.isEmpty() || !replacementLines || entering->getFaceDown()) {
        return result;
    }
    ContinuousWalk walk(game, library, entering);
    for (const Grantor &grantor : grantors) {
        if (grantor.onlyItself || grantor.source == entering || enteringSet.contains(grantor.source)) {
            continue; // a permanent grants nothing before it is on the battlefield (CR 614.12), nor does a batchmate
        }
        const ContinuousStatic outer{grantor.player, grantor.source, grantor.face, grantor.line, nullptr};
        bool uncertain = grantor.uncertain;
        if (grantor.grant.condition.conditional) {
            const rules::Match gate = walk.gate(outer, grantor.grant.condition);
            if (gate == rules::Match::No) {
                continue;
            }
            uncertain = uncertain || gate == rules::Match::Unknown;
        }
        rules::CardFacts judged = facts;
        judged.youControl = controller == grantor.player;
        judged.isSource = false;
        judged.ownerKnown = ownerId >= 0;
        judged.ownerId = ownerId;
        judged.youOwn = ownerId >= 0 && grantor.player && ownerId == grantor.player->getPlayerId();
        const rules::Match match = grantor.grant.affected.matches(judged);
        if (match == rules::Match::No) {
            continue;
        }
        uncertain = uncertain || match == rules::Match::Unknown;
        for (const QString &name : grantor.grant.replacements) {
            result.append({rules::ScriptAbility::parse(grantor.face->svars.value(name)), grantor.face, name, uncertain,
                           0, grantor.source});
        }
    }
    return result;
}

void ContinuousWalk::forEach(const std::function<void(const ContinuousStatic &)> &visitLine, const QString &onlyKey)
{
    // TOP-CARD-GATE: an AddAbility$ / AddTrigger$ line with `TopCardOfLibraryIs$` applies only while the top card of
    // its controller's library matches (Mul Daya Channelers). Every grant reader walks through here, so one gate
    // serves them all; an undecidable (face-down) top card makes the line uncertain.
    const auto visit = [&](ContinuousStatic line) {
        if (rules::GrantedAbilitiesLinkSpec(*line.ability).hasTopCardOfLibraryIs() &&
            (rules::GrantedAbilitiesLinkSpec(*line.ability).hasAddAbility() ||
             rules::GrantedAbilitiesLinkSpec(*line.ability).hasAddTrigger())) {
            const rules::AbilityGrant grant = rules::AbilityGrant::parse(*line.ability, *line.face);
            if (grant.hasTopCard) {
                const rules::Match top = serverrules::topCardOfLibraryMatches(library, line.player, grant.topCard);
                if (top == rules::Match::No) {
                    return;
                }
                if (top == rules::Match::Unknown) {
                    line.uncertain = true;
                }
            }
        }
        visitLine(line);
    };
    serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
    // The statics of every face-up permanent, then those of each Effect that lasts until end of turn (FX-S1).
    if (cache) {
        serverrules::ensureStaticIndex(*cache);
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            const AbilityLoss loss = abilityLossOf(game, library, ref.card);
            const rules::CardFace *face =
                loss.kind == AbilityLossKind::Lost ? serverrules::faceOf(library, ref.card) : ref.printedFace;
            if (!face) {
                continue;
            }
            const bool lossUncertain = loss.kind == AbilityLossKind::Unknown;
            for (const rules::ScriptAbility &ability : liveStaticsOf(ref.card, *face)) {
                if (rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                    visit({ref.player, ref.card, face, &ability, nullptr, lossUncertain, ref.card->getTimestamp()});
                }
            }
        }
    } else {
        for (const Server_Player *player : players) {
            for (const Server_Card *source : serverrules::permanentsOf(player)) {
                const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
                if (!face) {
                    continue;
                }
                const bool lossUncertain = abilityLossOf(game, library, source).kind == AbilityLossKind::Unknown;
                for (const rules::ScriptAbility &ability : liveStaticsOf(source, *face)) {
                    if (rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                        visit({player, source, face, &ability, nullptr, lossUncertain, source->getTimestamp()});
                    }
                }
            }
        }
    }
    // 687b: an Animate's `staticAbilities$` line that takes a keyword from the permanent its holder is attached to
    // (Earthbind). The buff is the grant, so the line is the holder's own static: source = the holder. Read from the
    // buff list each call (nothing stored, so nothing to undo).
    if (game && card) {
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.sourceName.isEmpty()) {
                continue;
            }
            const QStringList statics = grantedLinesOf(buff, GrantedLineKind::Statics);
            if (statics.isEmpty()) {
                continue;
            }
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                continue;
            }
            const int index = lookup.script->faceIndex(buff.sourceName);
            const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
            for (const QString &name : statics) {
                const rules::ScriptAbility ability = rules::grantedAbilityLine(face, name);
                if (!rules::GrantedAbilitiesLinkSpec(ability).hasRemoveKeyword() ||
                    !rules::GrantedAbilitiesLinkSpec(ability).hasAffectedDefined()) {
                    continue;
                }
                for (const Server_Player *player : players) {
                    if (player->getPlayerId() != buff.targetPlayerId) {
                        continue;
                    }
                    const Server_Card *holder = nullptr;
                    for (const Server_Card *candidate : serverrules::permanentsOf(player)) {
                        if (candidate->getId() == buff.targetCardId) {
                            holder = candidate;
                            break;
                        }
                    }
                    if (!holder || holder->getFaceDown()) {
                        continue;
                    }
                    const QList<LiveGrantedLine> live = liveGrantedLines(game, buff, holder, GrantedLineKind::Statics);
                    if (live.isEmpty()) {
                        continue;
                    }
                    visit({player, holder, &face, &ability, nullptr, !live.first().certain, buff.timestamp});
                }
            }
        }
    }
    // GRANT-STATIC: the statics other permanents grant. A granted line is its receiver's own: its source is the
    // receiver and its controller the receiver's, while its names and SVars come from the grantor's face. It may
    // change the walked card, whoever the receiver is. Only worked out while the walked card is on the battlefield.
    if (const Server_CardZone *own = card->getZone();
        own && own->getName() == ZoneNames::TABLE && (!cache || cache->anyStaticGrantor) &&
        (onlyKey.isEmpty() || !StaticGrants(game, library, false, false, false, false, false, onlyKey).empty())) {
        // The list is the same whichever card is walked, and working it out reads the facts of every receiver, so a
        // BoardEvalScope keeps one per walk state (the state decides what those facts answer).
        const int walkFlags = cache ? serverrules::factsWalkFlags() : -1;
        auto granted =
            walkFlags >= 0
                ? std::static_pointer_cast<const QList<GrantedOnBoard>>(cache->grantedStatics.value(walkFlags))
                : std::shared_ptr<const QList<GrantedOnBoard>>();
        if (granted) {
            serverrules::noteWalkRead(serverrules::kKeywordWalkBit | serverrules::kJudgingAbilityChangesBit);
        } else {
            auto built = std::make_shared<QList<GrantedOnBoard>>();
            const StaticGrants grants(game, library);
            if (!grants.empty()) {
                for (const Server_Player *player : players) {
                    for (const Server_Card *receiver : serverrules::permanentsOf(player)) {
                        for (const GrantedStatic &entry : grants.of(receiver)) {
                            built->append({player, receiver, entry});
                        }
                    }
                }
            }
            granted = built;
            if (walkFlags >= 0) {
                cache->grantedStatics.insert(walkFlags, granted);
            }
        }
        for (const GrantedOnBoard &entry : *granted) {
            visit({entry.player, entry.receiver, entry.line.face, &entry.line.ability, nullptr, entry.line.uncertain,
                   entry.line.timestamp});
        }
    }
    // EffectZone$ Graveyard / Exile / Command / Stack: a card hosted there whose static says it works from that
    // zone. The affected cards may be anywhere (an emblem in the command zone grants cycling to cards in hand, a
    // spell's own static works from the stack), so this is read wherever the walked card is.
    if (cache) {
        for (const serverrules::BoardEvalCache::OffBoardStaticRef &ref : cache->offBoardStaticCards) {
            for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                if (rules::GrantedAbilitiesLinkSpec(ability).hasEffectZone() &&
                    rules::effectZoneNames(ability, ref.zoneWord)) {
                    visit({ref.player, ref.card, ref.printedFace, &ability, nullptr});
                }
            }
        }
    } else {
        const std::pair<const char *, QString> offBoard[] = {{ZoneNames::GRAVE, QStringLiteral("Graveyard")},
                                                             {ZoneNames::EXILE, QStringLiteral("Exile")},
                                                             {ZoneNames::COMMAND, QStringLiteral("Command")},
                                                             {ZoneNames::STACK, QStringLiteral("Stack")}};
        for (const Server_Player *player : players) {
            for (const auto &[zoneName, zoneWord] : offBoard) {
                const Server_CardZone *zone = player->getZones().value(zoneName);
                if (!zone) {
                    continue;
                }
                for (const Server_Card *source : zone->getCards()) {
                    const rules::CardFace *face =
                        source->getFaceDown() ? nullptr : serverrules::textBoxFaceOf(library, source);
                    if (!face) {
                        continue;
                    }
                    for (const rules::ScriptAbility &ability : face->statics) {
                        if (rules::GrantedAbilitiesLinkSpec(ability).hasEffectZone() &&
                            rules::effectZoneNames(ability, zoneWord)) {
                            visit({player, source, face, &ability, nullptr});
                        }
                    }
                }
            }
        }
    }
    const QList<serverrules::EffectStaticSource> effectSources = serverrules::effectStaticSources(game, library);
    for (const serverrules::EffectStaticSource &effect : effectSources) {
        visit({effect.controller, effect.card, effect.face, &effect.ability, &effect, false, effect.timestamp});
    }
    // CS6: an effect bound to a spell (`ForgetOnCast$`) applies to that spell only.
    if (card) {
        const QList<serverrules::EffectStaticSource> scoped = serverrules::scopedEffectStaticSources(game, library);
        for (const serverrules::EffectStaticSource &effect : scoped) {
            if (effect.scopedTo == card) {
                visit({effect.controller, effect.card, effect.face, &effect.ability, &effect, false, effect.timestamp});
            }
        }
    }
    // RING-TEMPTS: the Ring's level statics apply to its current Ring-bearer. The Ring emblem sits in the command zone,
    // which the walks above don't read as a static source, so they are added here, derived from the Ring's level
    // counter on every call (nothing stored, so nothing to undo).
    if (card && card->isRingBearer()) {
        const Server_CardZone *own = card->getZone();
        const Server_Player *owner = own ? qobject_cast<const Server_Player *>(own->getPlayer()) : nullptr;
        Server_Card *ring = owner ? serverrules::ringEmblemOf(owner) : nullptr;
        if (ring) {
            const rules::CardFace &face = serverrules::ringEmblemFace();
            for (const rules::ScriptAbility *line : serverrules::ringGrantLines(serverrules::ringLevelOf(owner))) {
                visit({owner, ring, &face, line, nullptr, false, card->getTimestamp()});
            }
        }
    }
}

namespace
{
GrantedManaSet readGrantedMana(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedManaSet result;
    const AbilityLoss loss = abilityLossOf(game, library, card);
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::AbilityGrant grant = rules::cachedAbilityGrant(*line.face, *line.ability);
        if (!grant.present || grant.hintOnly) {
            return; // CONT-GRANTS-2: AI-hint SVars add no mana ability
        }
        if (!grant.supported() || !(grant.manaOnly || grant.runs)) {
            result.unknown = true;
            return;
        }
        const GrantedSurvival survival = grantedSurvives(loss, line.timestamp, lineRemovesAbilities(line));
        if (survival == GrantedSurvival::Lost) {
            return;
        }
        const rules::Match match = walk.affects(line, grant.affected);
        if (match == rules::Match::No) {
            return;
        }
        if (grant.condition.conditional) {
            const rules::Match gate = walk.gate(line, grant.condition);
            if (gate == rules::Match::Unknown) {
                result.unknown = true;
            }
            if (gate != rules::Match::Yes) {
                return;
            }
        }
        if (match == rules::Match::Unknown) {
            result.unknown = true;
            return;
        }
        if (survival == GrantedSurvival::Unknown || line.uncertain) {
            result.unknown = true;
            return;
        }
        for (const QString &name : grant.manaAbilities) {
            rules::GrantedManaLine granted;
            granted.key = grantKey(line, name);
            granted.line = rules::grantedAbilityLine(*line.face, name);
            granted.grantor = line.face;
            result.lines.append(granted);
        }
    });
    // CONT-GRANTS-5: an Animate's `Abilities$` mana lines. The buff is the grant (it ends with its duration, the
    // permanent leaving or the resolve being undone); the line and its SVars come from the animating card's face.
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.sourceName.isEmpty()) {
            continue;
        }
        const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, card, GrantedLineKind::Abilities);
        if (grantedLines.isEmpty()) {
            continue;
        }
        const LiveGrantedLine &granted = grantedLines.first();
        const auto lookup = library.find(buff.sourceName);
        if (!lookup) {
            result.unknown = true;
            continue;
        }
        const int index = lookup.script->faceIndex(buff.sourceName);
        const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
        for (const QString &name : granted.lines) {
            if (!face.svars.contains(name)) {
                continue;
            }
            const rules::ScriptAbility line = rules::ScriptAbility::parse(face.svars.value(name));
            if (!rules::isManaAbility(face, line)) {
                continue; // the activate path offers the others
            }
            if (!granted.certain) {
                result.unknown = true;
                continue;
            }
            const QString key =
                QStringLiteral("A:%1:%2:%3:%4").arg(buff.targetPlayerId).arg(buff.targetCardId).arg(face.name, name);
            if (rules::parseGrantedMana(face, line, key).unsupported.isEmpty()) {
                result.lines.append({key, line, &face});
            } else {
                result.unknown = true;
            }
        }
    }
    for (const GainedAbility &gained : gainedAbilitiesOf(game, library, card)) {
        if (!rules::isManaAbility(*gained.face, gained.line)) {
            continue;
        }
        if (loss.kind != AbilityLossKind::None) {
            result.unknown = true;
            continue;
        }
        // A per-turn limit is counted on the activate path (server_abilities.cpp); a mana ability is not offered
        // there (server_mana.cpp activationIndexOf answers -1 for a granted line), so a limited one is not automated.
        if (gained.limitPerTurn > 0) {
            result.unknown = true;
            continue;
        }
        if (rules::parseGrantedMana(*gained.face, gained.line, gained.key).unsupported.isEmpty()) {
            result.lines.append({gained.key, gained.line, gained.face});
        } else {
            result.unknown = true;
        }
    }
    return result;
}
} // namespace

GrantedManaSet grantedManaOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!game || !card || card->getFaceDown()) {
        return {};
    }
    serverrules::BoardEvalScope evalScope(game, library);
    // A read inside a walk or a resolving ability's objects can judge the grants differently, so it is never kept.
    serverrules::BoardEvalCache *cache =
        serverrules::factsWalkFlags() == 0 ? serverrules::activeEvalCache(game, library) : nullptr;
    if (!cache) {
        return readGrantedMana(game, library, card);
    }
    const serverrules::FactsKey key = serverrules::factsKey(card);
    if (const GrantedManaSet *kept = cache->grantedMana.find(key)) {
        return *kept;
    }
    const serverrules::WalkReads reads;
    const GrantedManaSet result = readGrantedMana(game, library, card);
    cache->grantedMana.insert(key, result, reads.bits());
    return result;
}

GrantedTriggerSet grantedTriggersOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedTriggerSet result;
    if (!game || !card || card->getFaceDown()) {
        return result;
    }
    // The triggers a copy has beside the copied card's own: the one that made it a copy (GainThisAbility$, "except it
    // has this ability") and the ones the effect added (AddTriggers$, AtEOTTrig$).
    QList<rules::ScriptAbility> keptTriggers;
    QString keptFrom; ///< the card they come from
    if (!card->getCopyOf().isEmpty()) {
        for (const QString &item : card->getCopyMods().grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (item.startsWith(QLatin1String("T:"))) {
                keptTriggers.append(rules::ScriptAbility::parse(item.mid(2)));
            } else if (item.startsWith(QLatin1String("From:"))) {
                keptFrom = item.mid(5);
            }
        }
    }
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureStaticIndex(*cache);
        // RING-TEMPTS: the Ring's level statics are not on the board, so the index doesn't know them.
        const Server_CardZone *own = card->getZone();
        const Server_Player *owner = own ? qobject_cast<const Server_Player *>(own->getPlayer()) : nullptr;
        const bool ringGrant = card->isRingBearer() && owner && serverrules::ringLevelOf(owner) >= 2;
        if (!cache->anyTriggerGrant && !cache->anyStaticGrantor && !cache->anyGainedAbilities && !ringGrant &&
            card->getGainedTriggers().isEmpty() && keptTriggers.isEmpty()) {
            return result;
        }
    }
    const AbilityLoss loss = abilityLossOf(game, library, card);
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        if (line.uncertain || !rules::GrantedAbilitiesLinkSpec(*line.ability).hasAddTrigger() ||
            grantedSurvives(loss, line.timestamp, lineRemovesAbilities(line)) != GrantedSurvival::Survives) {
            return; // cheap test first: most statics grant nothing
        }
        const rules::AbilityGrant grant = rules::AbilityGrant::parse(*line.ability, *line.face);
        if (!grant.present || !grant.supported() || !(grant.triggerOnly || grant.runs) || grant.triggers.isEmpty()) {
            return;
        }
        if (grant.condition.conditional && walk.gate(line, grant.condition) != rules::Match::Yes) {
            return;
        }
        if (walk.affects(line, grant.affected) != rules::Match::Yes) {
            return;
        }
        GrantedTriggerSet::Line granted{line.source, line.face, grant.triggers};
        if (line.effect) {
            granted.hostPlayers = line.effect->rememberedPlayers;
            granted.hostPlayersKnown = line.effect->remembersPlayer;
        } else if (line.source && line.source->isRememberedKnown()) {
            granted.hostPlayers = line.source->getRememberedPlayers();
            granted.hostPlayersKnown = true;
        }
        result.lines.append(granted);
    });
    // GRANTED-ABILITIES-REST: GainsTriggerAbsOf$ gives the printed triggered abilities of the cards it names, offered
    // like a granted trigger but named after the card the ability is printed on (its SVars hold the chain).
    for (const GainedAbility &gained : gainedAbilitiesOf(game, library, card, true)) {
        if (!gained.svar.startsWith(QLatin1String("#T"))) {
            continue;
        }
        result.lines.append({gained.grantor, gained.face, {gained.svar}, true, gained.printedOn});
    }
    // AddTriggersFrom: printed triggers of another card the token was made with; lost with its abilities.
    if (loss.kind == AbilityLossKind::None) {
        for (const auto &[name, svar] : card->getGainedTriggers()) {
            const auto lookup = library.find(name); // the library keeps the script alive
            if (lookup.script && lookup.face >= 0 && lookup.face < lookup.script->faces.size()) {
                result.lines.append({card, &lookup.script->faces.at(lookup.face), {svar}, true, nullptr});
            }
        }
        // The copied card's script has neither the trigger nor its chain, so the offer is named after the card that has
        // both: the one the effect came from, else the permanent's own. The trigger is printed there, or an SVar.
        const auto addKept = [&](const rules::ScriptAbility &kept, const QString &name, const QString &shownFace) {
            const rules::CardScriptLibrary::Lookup lookup = library.find(name);
            if (!lookup) {
                return false;
            }
            const int shown = shownFace.isEmpty() ? -1 : lookup.script->faceIndex(shownFace);
            const rules::CardFace &face = lookup.script->faces.at(shown >= 0 ? shown : qMax(0, lookup.face));
            const auto same = [&kept](const rules::ScriptAbility &line) {
                return kept.kind == line.kind && kept.api == line.api && kept.params == line.params;
            };
            for (int i = 0; i < face.triggers.size(); ++i) {
                if (same(face.triggers.at(i))) {
                    result.lines.append({card, &face, {QStringLiteral("#T%1").arg(i)}, true, nullptr});
                    return true;
                }
            }
            for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
                if (it.value().contains(QLatin1String("Mode$")) && same(rules::ScriptAbility::parse(it.value()))) {
                    result.lines.append({card, &face, {it.key()}, true, nullptr});
                    return true;
                }
            }
            return false;
        };
        for (const rules::ScriptAbility &kept : std::as_const(keptTriggers)) {
            if (keptFrom.isEmpty() || !addKept(kept, keptFrom, QString())) {
                addKept(kept, card->getName(), card->getActiveFace());
            }
        }
    }
    return result;
}

rules::ScriptAbility grantedTriggerLineOf(const rules::CardFace &face, const QString &svar)
{
    if (svar.startsWith(QLatin1String("#T"))) {
        bool ok = false;
        const int index = svar.mid(2).toInt(&ok);
        return ok && index >= 0 && index < face.triggers.size() ? face.triggers[index] : rules::ScriptAbility();
    }
    return rules::effectTriggerLine(face.svars.value(svar));
}

QList<GainedAbility> gainedAbilitiesOf(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const Server_Card *card,
                                       bool includeTriggers)
{
    QList<GainedAbility> result;
    const Server_CardZone *own = card ? card->getZone() : nullptr;
    if (!game || !own || own->getName() != ZoneNames::TABLE || card->getFaceDown() || !serverrules::exists(card)) {
        return result;
    }
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureStaticIndex(*cache);
        if (!cache->anyGainedAbilities && !cache->anyStaticGrantor) {
            return result;
        }
    }
    static const QList<QPair<QString, QString>> basics = {{QStringLiteral("Plains"), QStringLiteral("W")},
                                                          {QStringLiteral("Island"), QStringLiteral("U")},
                                                          {QStringLiteral("Swamp"), QStringLiteral("B")},
                                                          {QStringLiteral("Mountain"), QStringLiteral("R")},
                                                          {QStringLiteral("Forest"), QStringLiteral("G")}};
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        if (line.effect || line.uncertain ||
            (!rules::GrantedAbilitiesLinkSpec(*line.ability).hasGainsAbilitiesOf() &&
             !rules::GrantedAbilitiesLinkSpec(*line.ability).hasGainsAbilitiesOfDefined() &&
             !rules::GrantedAbilitiesLinkSpec(*line.ability).hasGainsTriggerAbsOf())) {
            return; // cheap test first: most statics grant nothing
        }
        const rules::GainedAbilities gains = rules::GainedAbilities::parse(*line.ability, *line.face);
        if (!gains.supported() || walk.affects(line, gains.affected) != rules::Match::Yes ||
            (gains.condition.conditional && walk.gate(line, gains.condition) != rules::Match::Yes)) {
            return;
        }
        // TOP-CARD-GATE: "as long as the top card of your library is ..." is read from the live top card.
        if (gains.hasTopCard &&
            serverrules::topCardOfLibraryMatches(library, line.player, gains.topCard) != rules::Match::Yes) {
            return;
        }
        QSet<QString> seen;
        // EXILED-WITH: the cards exiled with the static's source, from the records its own exile abilities made.
        // Read once for the whole static; a card in exile then answers `ExiledWithSource` exactly.
        const auto exiledWithCards = serverrules::exiledWithHost(game, library, line.source, line.face);
        const auto add = [&](const rules::CardFace *face, const QString &svar, const rules::ScriptAbility &ability,
                             const Server_Card *printedOn) {
            const QString name = face->name + svar;
            if (!seen.contains(name)) {
                seen.insert(name);
                result.append({line.source, face, svar, grantKey(line, name), ability, printedOn, gains.limitPerTurn,
                               gains.manaConversion});
            }
        };
        // One card the abilities may come from: @p player's, on the battlefield when @p table (else in a graveyard or
        // exile, which is its owner's zone).
        const auto readFrom = [&](const Server_Player *player, bool table, const Server_Card *from) {
            const rules::CardFace *face = (from == card || from->getFaceDown() || !serverrules::exists(from))
                                              ? nullptr
                                              : serverrules::faceOf(library, from);
            if (!face) {
                return;
            }
            rules::CardFacts facts = serverrules::factsOf(library, from, player == line.player, from == line.source,
                                                          line.source->getParentCard() == from, line.source);
            if (!table) {
                facts.ownerKnown = true; // a card off the battlefield is in its owner's zone
                facts.youOwn = player == line.player;
                // EXILED-WITH: a card in exile is one the source exiled when the record says so. A host that
                // exiled nothing has an empty record, so the answer is a real No there.
                if (from->getZone() && from->getZone()->getName() == QLatin1String(ZoneNames::EXILE)) {
                    facts.exiledWithSourceKnown = exiledWithCards.has_value();
                    facts.exiledWithSource = exiledWithCards && exiledWithCards->contains(from);
                }
            }
            bool gainsActivated = gains.hasFrom;
            if (gainsActivated) {
                if (gains.fromDefined == rules::GainedAbilities::FromDefined::ChosenCard) {
                    // factsOf is asked with the static's source, so the chosen cards are known here.
                    gainsActivated = facts.chosenCardKnown && facts.isChosenCard;
                } else if (gains.fromDefined == rules::GainedAbilities::FromDefined::None) {
                    gainsActivated = gains.from.matches(facts) == rules::Match::Yes;
                }
            }
            const bool gainsTriggered =
                includeTriggers && gains.hasTriggersFrom && gains.triggersFrom.matches(facts) == rules::Match::Yes;
            if (!gainsActivated && !gainsTriggered) {
                return;
            }
            if (!table || !serverrules::losesIntrinsicAbilities(library, from)) {
                if (gainsActivated) {
                    for (int i = 0; i < face->abilities.size(); ++i) {
                        const QString svar = QStringLiteral("#%1").arg(i);
                        const rules::ScriptAbility ability = rules::grantedAbilityLine(*face, svar);
                        if (ability.kind == QLatin1String("AB") && gains.filter.accepts(ability, *face)) {
                            add(face, svar, ability, from);
                        }
                    }
                }
                // GRANTED-ABILITIES-REST: GainsTriggerAbsOf$ copies the printed triggered abilities too (Koh, the Face
                // Stealer). `#T<n>` is the marker the offer path resolves back to face->triggers[n].
                if (gainsTriggered) {
                    for (int i = 0; i < face->triggers.size(); ++i) {
                        add(face, QStringLiteral("#T%1").arg(i), face->triggers[i], from);
                    }
                }
            }
            if (gainsActivated && facts.types.contains(QLatin1String("Land"))) {
                for (const auto &[type, letter] : basics) {
                    if (facts.types.contains(type)) {
                        const rules::ScriptAbility mana =
                            rules::LinkBuilder("AB", "Mana").param("Cost", "T").param("Produced", letter).build();
                        if (gains.filter.accepts(mana)) {
                            add(face, QLatin1Char('#') + letter, mana, from);
                        }
                    }
                }
            }
        };
        if (gains.fromDefined == rules::GainedAbilities::FromDefined::Self) {
            // #2057: Self is the static's own source, read wherever the walk found it hosted (an EffectZone$ Graveyard
            // static's source is in a graveyard), not only in GainsAbilitiesOfZones$. An explicit
            // GainsAbilitiesOfZones$ is ignored here: no Forge card pairs it with GainsAbilitiesOfDefined$ Self.
            const Server_CardZone *zone = line.source->getZone();
            const Server_Player *player = zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr;
            if (player) {
                readFrom(player, zone->getName() == ZoneNames::TABLE, line.source);
            }
            return;
        }
        for (const Server_Player *player : serverrules::livePlayers(game)) {
            for (const QString &zoneWord : gains.zones) {
                const bool table = zoneWord == QLatin1String("Battlefield");
                const bool libraryZone = zoneWord == QLatin1String("Library");
                const Server_CardZone *zone =
                    player->getZones().value(rules::serverZoneOfForgeWordOr(zoneWord, ZoneNames::EXILE));
                if (!zone) {
                    continue;
                }
                if (libraryZone) {
                    // Only the top card of a library is read, and only when its owner can see it (a MayLookAt$
                    // static reveals it): a hidden top card grants nothing.
                    if (zone->getCards().isEmpty() ||
                        (!zone->getAlwaysRevealTopCard() && !zone->getAlwaysLookAtTopCard())) {
                        continue;
                    }
                    readFrom(player, false, zone->getCards().first());
                    continue;
                }
                for (const Server_Card *from : zone->getCards()) {
                    readFrom(player, table, from);
                }
            }
        }
    });
    return result;
}

namespace
{
const QString kGrantedKeywordFacePrefix = QStringLiteral("grantedKw:");
const QString kGrantedKeywordSvar = QStringLiteral("Ability");

/// The face a granted graveyard keyword (`Embalm:<cost>`, `Encore:<cost>`) stands for: its ability line, and for
/// Encore the SVar its sub-ability names, written by the same helper the printed keyword uses. Named
/// `grantedKw:<keyword>` so the token can find it again; kept for the life of the process, so the pointer is stable.
const rules::CardFace *grantedKeywordFace(const QString &keyword)
{
    static std::mutex lock;
    static std::map<QString, std::unique_ptr<rules::CardFace>> faces;
    const std::lock_guard<std::mutex> guard(lock);
    if (auto it = faces.find(keyword); it != faces.end()) {
        return it->second.get();
    }
    const int colon = keyword.indexOf(QLatin1Char(':'));
    QMap<QString, QString> svars;
    QString line = colon > 0
                       ? rules::graveyardKeywordAbility(keyword.left(colon), keyword.mid(colon + 1).trimmed(), &svars)
                       : QString();
    // A granted Equip: the same `AB$ Attach` line a printed Equip is activated as, when it is one the server plays.
    rules::AttachSpec::Equip equip;
    if (line.isEmpty() && rules::AttachSpec::parseEquip(keyword, equip) && equip.isSupported()) {
        line = rules::AttachSpec::equipAbilityLine(equip);
    }
    if (line.isEmpty()) {
        return nullptr;
    }
    auto face = std::make_unique<rules::CardFace>();
    face->name = kGrantedKeywordFacePrefix + keyword;
    face->svars = svars;
    face->svars.insert(kGrantedKeywordSvar, line);
    return faces.emplace(keyword, std::move(face)).first->second.get();
}
} // namespace

QList<GrantedActivatedAbility>
grantedAbilitiesOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QList<GrantedActivatedAbility> result;
    if (!game || !card || card->getFaceDown() || !serverrules::exists(card)) {
        return result;
    }
    const AbilityLoss loss = abilityLossOf(game, library, card);
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        if (line.uncertain || !rules::GrantedAbilitiesLinkSpec(*line.ability).hasAddAbility() ||
            grantedSurvives(loss, line.timestamp, lineRemovesAbilities(line)) != GrantedSurvival::Survives) {
            return; // cheap test first: most statics grant nothing
        }
        const rules::AbilityGrant grant = rules::AbilityGrant::parse(*line.ability, *line.face);
        if (!grant.present || !grant.supported() || !(grant.activatedOnly || grant.runs)) {
            return;
        }
        if (grant.condition.conditional && walk.gate(line, grant.condition) != rules::Match::Yes) {
            return;
        }
        if (walk.affects(line, grant.affected) != rules::Match::Yes) {
            return;
        }
        for (const QString &name : grant.activatedAbilities) {
            const rules::ScriptAbility ability = rules::grantedAbilityLine(*line.face, name);
            if (activationGateHolds(walk, card, *line.face, ability)) {
                result.append({line.source, line.face, name, grantKey(line, name), ability});
            }
        }
    });
    if (loss.kind == AbilityLossKind::None) {
        for (const GainedAbility &gained : gainedAbilitiesOf(game, library, card)) {
            // The token finds the line again by the face's name: a face no card name leads to (a token's) is not
            // offered.
            const auto lookup = library.find(gained.face->name);
            const int index = lookup ? lookup.script->faceIndex(gained.face->name) : -1;
            if (index < 0 || &lookup.script->faces[index] != gained.face ||
                !rules::grantedActivationRuns(*gained.face, gained.line, true) ||
                !rules::checkGrantedChain(*gained.face, gained.line).isEmpty() ||
                !activationGateHolds(walk, card, *gained.face, gained.line)) {
                continue;
            }
            result.append({gained.grantor, gained.face, gained.svar, gained.key, gained.line, gained.limitPerTurn});
        }
    }
    // CONT-GRANTS-5: an Animate's `Abilities$`. The buff is the grant: it ends with the turn (or its duration), when
    // the permanent leaves, or when the resolve is undone, and it is game state, so a reconnecting client sees it too.
    // The grantor face is the animating card's, found by the name the buff keeps.
    const Server_CardZone *zone = card->getZone();
    if (zone && zone->getPlayer()) {
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.sourceName.isEmpty()) {
                continue;
            }
            const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, card, GrantedLineKind::Abilities);
            if (grantedLines.isEmpty() || !grantedLines.first().certain) {
                continue; // lost, or only maybe kept: never offer an ability on a guess
            }
            const LiveGrantedLine &granted = grantedLines.first();
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                continue;
            }
            const int index = lookup.script->faceIndex(buff.sourceName);
            const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
            for (const QString &name : granted.lines) {
                if (!face.svars.contains(name)) {
                    continue;
                }
                const QString key = QStringLiteral("A:%1:%2:%3:%4")
                                        .arg(buff.targetPlayerId)
                                        .arg(buff.targetCardId)
                                        .arg(face.name, name);
                bool seen = false;
                for (const GrantedActivatedAbility &have : result) {
                    seen |= have.key == key;
                }
                const rules::ScriptAbility ability = rules::ScriptAbility::parse(face.svars.value(name));
                if (rules::isManaAbility(face, ability)) {
                    continue; // a mana ability is offered by the mana path (grantedManaOf), not as an activated ability
                }
                if (!seen && activationGateHolds(walk, card, face, ability)) {
                    result.append({card, &face, name, key, ability});
                }
            }
        }
    }
    // GRAVEYARD-KEYWORDS: a Pump that gave this graveyard card Embalm or Encore. The ability it stands for has no face
    // of its own, so a synthesized one carries it; each keyword (so each cost) is its own offer.
    if (loss.kind == AbilityLossKind::None) {
        for (const QString &keyword : grantedGraveyardKeywordsOf(game, library, card).keywords) {
            const rules::CardFace *face = grantedKeywordFace(keyword);
            if (!face) {
                continue;
            }
            result.append({card, face, kGrantedKeywordSvar, QStringLiteral("K:%1").arg(keyword),
                           rules::grantedAbilityLine(*face, kGrantedKeywordSvar)});
        }
    }
    // GRANTED-EQUIP: a permanent buff that gave this permanent `Equip:<cost>` (The Irencrag's Everflame). The keyword
    // has no printed face to read it from, so a synthesized face holds the same `AB$ Attach` line a printed Equip is
    // activated as. The buff is the grant: it is game state, ends with its duration, and is undone with the resolve. A
    // removal of abilities that is newer than the grant takes the Equip with it (CR 613.1f).
    if (zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE) {
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.addKeywords.isEmpty() || buff.targetCardId != card->getId() ||
                buff.targetPlayerId != zone->getPlayer()->getPlayerId() ||
                grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities) != GrantedSurvival::Survives) {
                continue;
            }
            for (const QString &keyword : buff.addKeywords) {
                if (!keyword.startsWith(QLatin1String("Equip:"))) {
                    continue;
                }
                const rules::CardFace *face = grantedKeywordFace(keyword);
                if (!face) {
                    continue;
                }
                const QString key =
                    QStringLiteral("KB:%1:%2:%3").arg(buff.targetPlayerId).arg(buff.targetCardId).arg(keyword);
                bool seen = false;
                for (const GrantedActivatedAbility &have : result) {
                    seen = seen || have.key == key;
                }
                const rules::ScriptAbility ability = rules::grantedAbilityLine(*face, kGrantedKeywordSvar);
                if (!seen && activationGateHolds(walk, card, *face, ability)) {
                    result.append({card, face, kGrantedKeywordSvar, key, ability});
                }
            }
        }
    }
    // EFFECT-ABILITIES: an Effect's `Abilities$`, carried by the emblem card it made. The key names the effect, so
    // two Effects of one card do not share a count, and it is gone with the entry.
    for (const serverrules::EffectAbilitySource &carried : serverrules::effectAbilitiesOf(game, library, card)) {
        if (!activationGateHolds(walk, card, *carried.face, carried.line)) {
            continue;
        }
        const QString key = QStringLiteral("E:%1:%2").arg(carried.effectId).arg(carried.svar);
        bool seen = false;
        for (const GrantedActivatedAbility &have : result) {
            seen = seen || have.key == key;
        }
        if (!seen) {
            result.append({card, carried.face, carried.svar, key, carried.line});
        }
    }
    return result;
}

QString grantedAbilityToken(const rules::CardFace &face, const QString &svar)
{
    return face.name + QChar(0x1f) + svar;
}

int grantedAbilityLimitKey(const QString &grantToken)
{
    return grantedActivationKey(QStringLiteral("granted-ability"), grantToken);
}

GrantedAbilityLine grantedAbilityLineOf(const rules::CardScriptLibrary &library, const Server_Card *token)
{
    GrantedAbilityLine result;
    const QStringList parts = token->getOfferedTriggerSvar().split(QChar(0x1f));
    if (parts.size() != 2) {
        return result;
    }
    if (parts[0].startsWith(kGrantedKeywordFacePrefix)) {
        const rules::CardFace *keywordFace = grantedKeywordFace(parts[0].mid(kGrantedKeywordFacePrefix.size()));
        const rules::ScriptAbility keywordLine =
            keywordFace ? rules::grantedAbilityLine(*keywordFace, parts[1]) : rules::ScriptAbility();
        if (keywordLine.isValid()) {
            result.face = keywordFace;
            result.svar = parts[1];
            result.line = keywordLine;
        }
        return result;
    }
    const auto lookup = library.find(parts[0]);
    if (!lookup) {
        return result;
    }
    const rules::CardFace &face =
        lookup.script
            ->faces[lookup.script->faceIndex(parts[0]) >= 0 ? lookup.script->faceIndex(parts[0]) : lookup.face];
    const rules::ScriptAbility line = rules::grantedAbilityLine(face, parts[1]);
    if (!line.isValid()) {
        return result;
    }
    result.face = &face;
    result.svar = parts[1];
    result.line = line;
    return result;
}
