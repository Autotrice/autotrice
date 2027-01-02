#include "server_lost_abilities.h"

#include "../server.h"
#include "../server_room.h"
#include "server_buff_store.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cast_preview.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QSet>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/lost_abilities_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <utility>

namespace
{

thread_local int abilityLossWalkDepth = 0;

struct AbilityLossWalkGuard
{
    AbilityLossWalkGuard()
    {
        ++abilityLossWalkDepth;
    }
    ~AbilityLossWalkGuard()
    {
        --abilityLossWalkDepth;
    }
    AbilityLossWalkGuard(const AbilityLossWalkGuard &) = delete;
    AbilityLossWalkGuard &operator=(const AbilityLossWalkGuard &) = delete;
};

struct Remover
{
    const Server_Player *player = nullptr;
    const Server_Card *source = nullptr;
    const rules::CardFace *face = nullptr;
    const rules::ScriptAbility *ability = nullptr;
    const serverrules::EffectStaticSource *effect = nullptr;
    quint64 timestamp = 0;
    std::shared_ptr<const rules::LoseAbilitiesStatic> spec;
    bool removerUncertain = false;
};

struct CachedRemovers
{
    QList<serverrules::EffectStaticSource> effectSources;
    QList<Remover> removers;
    bool typesMutable = false;
    bool keywordModifiersPresent = false;
};

bool conditionReadsKeywords(const rules::StaticCondition &condition)
{
    if (condition.conditional && condition.hasPresence && !condition.presentSelector.keywordsRead().isEmpty()) {
        return true;
    }
    return condition.secondPresence && conditionReadsKeywords(*condition.secondPresence);
}

bool isKeywordCounterName(const QString &name)
{
    static const QSet<QString> names = {
        QStringLiteral("flying"),     QStringLiteral("first strike"), QStringLiteral("double strike"),
        QStringLiteral("deathtouch"), QStringLiteral("decayed"),      QStringLiteral("exalted"),
        QStringLiteral("haste"),      QStringLiteral("hexproof"),     QStringLiteral("indestructible"),
        QStringLiteral("lifelink"),   QStringLiteral("menace"),       QStringLiteral("reach"),
        QStringLiteral("shadow"),     QStringLiteral("trample"),      QStringLiteral("vigilance"),
    };
    return names.contains(name);
}

bool anyKeywordModifiersOnBoard(Server_Game *game,
                                const QList<Server_Player *> &players,
                                const rules::CardScriptLibrary &library)
{
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (!buff.addKeywords.isEmpty() || !buff.controllerTurnKeywords.isEmpty() || !buff.removeKeywords.isEmpty()) {
            return true;
        }
    }
    if (!serverrules::effectStaticSources(game, library).isEmpty()) {
        return true;
    }
    for (const Server_Player *player : players) {
        for (const Server_Card *perm : serverrules::permanentsOf(player)) {
            if (!perm->getCopyMods().addKeywords.isEmpty() || perm->isSuspected() || perm->getSuspendCastBy() >= 0 ||
                perm->hasEnterHaste()) {
                return true;
            }
            for (const QString &type : perm->getCounterTypes()) {
                if (isKeywordCounterName(type)) {
                    return true;
                }
            }
            if (!perm->getFaceDown()) {
                if (const rules::CardFace *face = serverrules::printedFaceOf(library, perm)) {
                    for (const rules::ScriptAbility &line : face->statics) {
                        if (rules::LostAbilitiesSpec::cached(line)->grantsKeywordOrStatic()) {
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

rules::Match evalRemoverOn(const Remover &r,
                           const QList<Server_Player *> &players,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *target,
                           bool typesMutable,
                           bool keywordModifiersPresent,
                           bool asInGraveyard = false)
{
    const Server_CardZone *targetZone = target ? target->getZone() : nullptr;
    const Server_AbstractPlayer *targetController = targetZone ? targetZone->getPlayer() : nullptr;
    if (!targetController) {
        return rules::Match::No;
    }
    // AffectedZone$: a line that works in a graveyard (Yixlid Jailer) does nothing to a permanent, and the reverse.
    if (!r.spec->zones.names(serverrules::affectedZoneWordOf(asInGraveyard ? QString::fromLatin1(ZoneNames::GRAVE)
                                                                           : targetZone->getName()))) {
        return rules::Match::No;
    }
    if (r.spec->supported() && !r.effect && r.source) {
        // An Aura's or Equipment's line, or one about its own permanent, is about that one permanent.
        const QString defined = rules::LostAbilitiesSpec::cached(*r.ability)->affectedDefined;
        if ((defined == QLatin1String("Self") && r.source != target) ||
            ((defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped")) &&
             r.source->getParentCard() != target)) {
            return rules::Match::No;
        }
    }
    auto targetFacts = [&] {
        rules::CardFacts facts = serverrules::factsOf(library, target, targetController == r.player, target == r.source,
                                                      r.source && r.source->getParentCard() == target, r.source);
        if (r.effect) {
            serverrules::markRemembered(facts, *r.effect, target);
        }
        facts.typesMutable = typesMutable;
        return facts;
    };

    if (!r.spec->supported()) {
        QStringList why;
        const QString selector = rules::continuousAffectedSelector(*r.ability, why);
        if (!why.isEmpty() || selector.isEmpty()) {
            return rules::Match::Unknown;
        }
        const rules::ValidSelector parsed = rules::ValidSelector::parse(selector);
        if (!parsed.isSupported()) {
            return rules::Match::Unknown;
        }
        if (parsed.matches(targetFacts()) == rules::Match::No) {
            return rules::Match::No;
        }
        return rules::Match::Unknown;
    }

    if (keywordModifiersPresent &&
        (!r.spec->affected.keywordsRead().isEmpty() || conditionReadsKeywords(r.spec->condition))) {
        return rules::Match::Unknown;
    }

    rules::Match gate = rules::Match::Yes;
    if (r.spec->condition.conditional) {
        const std::shared_ptr<const rules::BoardView> board =
            serverrules::buildBoardShared(players, library, r.player, r.source, typesMutable);
        gate = r.spec->condition.evaluate(r.spec->condition.measure(*board, r.face->svars));
        if (gate == rules::Match::No) {
            return rules::Match::No;
        }
    }

    const rules::Match match = r.spec->affected.matches(targetFacts());
    if (match == rules::Match::No) {
        return rules::Match::No;
    }
    if (gate == rules::Match::Unknown || match == rules::Match::Unknown) {
        return rules::Match::Unknown;
    }
    return rules::Match::Yes;
}

} // namespace

bool abilityLossWalkActive()
{
    return abilityLossWalkDepth > 0;
}

namespace
{

AbilityLoss staticAbilityLossOf(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Card *card,
                                bool asInGraveyard = false)
{
    AbilityLoss result;
    if (!game || !card || !game->getAutomateCardEffects() || card->isOfferedTrigger() || abilityLossWalkActive()) {
        return result;
    }
    const Server_CardZone *zone = card->getZone();
    // A card in a graveyard can lose its abilities too (AffectedZone$ Graveyard); its answer is not cached by card,
    // since the card changes zone.
    const bool onTable = zone && zone->getName() == ZoneNames::TABLE;
    if (!zone || (!onTable && !asInGraveyard && zone->getName() != ZoneNames::GRAVE) || !serverrules::exists(card)) {
        return result;
    }

    serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
    // While a type grant is being matched the facts carry printed types only, so an answer given then (a God that is no
    // creature now still reads as one) must not be kept for later readers, nor a kept one be used.
    const bool shareAnswers = cache && !serverrules::isGrantingTypes() && !CastPreviewOverlay::isOverlaid(card);
    // Taken before the walk guard below is set, so the answer is kept under the key it is looked up by.
    const serverrules::FactsKey key = serverrules::factsKey(card);
    const serverrules::WalkReads reads;
    if (cache) {
        serverrules::ensureStaticIndex(*cache);
        if (!cache->anyRemoveAllAbilities) {
            return result;
        }
        if (shareAnswers && onTable && !asInGraveyard) {
            if (const AbilityLoss *kept = cache->abilityLosses.find(key)) {
                return *kept;
            }
        }
    }

    const serverrules::KeepableRead keepable;
    const AbilityLossWalkGuard guard;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    std::shared_ptr<const CachedRemovers> cachedRemovers =
        shareAnswers ? std::static_pointer_cast<const CachedRemovers>(cache->parsedRemovers) : nullptr;
    std::shared_ptr<CachedRemovers> builtRemovers;
    if (!cachedRemovers) {
        builtRemovers = std::make_shared<CachedRemovers>();
        QList<Remover> &removers = builtRemovers->removers;

        auto collectRemovers = [&](const Server_Player *player, const Server_Card *source,
                                   const rules::CardFace *face) {
            for (const rules::ScriptAbility &ability : face->statics) {
                const auto abilitySpec = rules::LostAbilitiesSpec::cached(ability);
                if (!abilitySpec->hasRemoveAllAbilities ||
                    !rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                    continue; // hosted elsewhere (EffectZone$ Command): read from that zone, below
                }
                std::shared_ptr<const rules::LoseAbilitiesStatic> spec =
                    abilitySpec->hasAffectedZone ? std::make_shared<const rules::LoseAbilitiesStatic>(
                                                       rules::LoseAbilitiesStatic::parse(ability, face->svars, true))
                                                 : rules::cachedLoseAbilitiesStatic(*face, ability);
                if (spec->present) {
                    removers.append(
                        {player, source, face, &ability, nullptr, source->getTimestamp(), std::move(spec), false});
                }
            }
        };
        // EffectZone$ Graveyard / Exile / Command / Stack: a card hosted there whose line says it works from that
        // zone (an emblem in the command zone removing abilities, a static in a graveyard). It has no reliable
        // timestamp, so grants that could survive it stay Unknown.
        auto collectOffBoardRemovers = [&](const Server_Player *player, const Server_Card *source,
                                           const rules::CardFace *face, const QString &zoneWord) {
            for (const rules::ScriptAbility &ability : face->statics) {
                const auto abilitySpec = rules::LostAbilitiesSpec::cached(ability);
                if (!abilitySpec->hasRemoveAllAbilities || !abilitySpec->hasEffectZone ||
                    !rules::effectZoneNames(ability, zoneWord)) {
                    continue;
                }
                auto spec = std::make_shared<const rules::LoseAbilitiesStatic>(
                    rules::LoseAbilitiesStatic::parse(ability, face->svars));
                if (spec->present) {
                    removers.append({player, source, face, &ability, nullptr, 0, std::move(spec), false});
                }
            }
        };
        if (cache) {
            for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                if (ref.hasRemoveAllAbilities) {
                    collectRemovers(ref.player, ref.card, ref.printedFace);
                }
            }
            for (const serverrules::BoardEvalCache::OffBoardStaticRef &ref : cache->offBoardStaticCards) {
                collectOffBoardRemovers(ref.player, ref.card, ref.printedFace, ref.zoneWord);
            }
        } else {
            for (const Server_Player *player : players) {
                for (const Server_Card *source : serverrules::permanentsOf(player)) {
                    if (source->getFaceDown()) {
                        continue;
                    }
                    const rules::CardFace *face = serverrules::textBoxFaceOf(library, source);
                    if (face) {
                        collectRemovers(player, source, face);
                    }
                }
                const char *const offBoard[] = {ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::COMMAND,
                                                ZoneNames::STACK};
                for (const char *zoneName : offBoard) {
                    const QString zoneWord = rules::forgeWordOf(QString::fromLatin1(zoneName));
                    const Server_CardZone *zone = player->getZones().value(zoneName, nullptr);
                    if (!zone) {
                        continue;
                    }
                    for (const Server_Card *source : zone->getCards()) {
                        if (source->getFaceDown()) {
                            continue;
                        }
                        const rules::CardFace *face = serverrules::textBoxFaceOf(library, source);
                        if (face) {
                            collectOffBoardRemovers(player, source, face, zoneWord);
                        }
                    }
                }
            }
        }
        builtRemovers->effectSources = serverrules::effectStaticSources(game, library);
        for (const serverrules::EffectStaticSource &effect : builtRemovers->effectSources) {
            if (!rules::LostAbilitiesSpec::cached(effect.ability)->hasRemoveAllAbilities) {
                continue;
            }
            auto spec = std::make_shared<const rules::LoseAbilitiesStatic>(
                rules::LoseAbilitiesStatic::parse(effect.ability, effect.face->svars));
            if (spec->present) {
                removers.append({effect.controller, effect.card, effect.face, &effect.ability, &effect,
                                 effect.timestamp, std::move(spec), false});
            }
        }

        if (removers.isEmpty()) {
            if (shareAnswers) {
                cache->parsedRemovers = builtRemovers;
            }
            return result;
        }

        builtRemovers->typesMutable = serverrules::anyTypeChangingStatic(players, library);
        bool anyKeywordReader = false;
        for (const Remover &r : removers) {
            if (!r.spec->affected.keywordsRead().isEmpty() || conditionReadsKeywords(r.spec->condition)) {
                anyKeywordReader = true;
                break;
            }
        }
        builtRemovers->keywordModifiersPresent = anyKeywordReader && anyKeywordModifiersOnBoard(game, players, library);

        // Check if any permanent remover could itself lose its abilities.
        for (Remover &r : removers) {
            if (r.effect || !r.source) {
                continue;
            }
            for (const Remover &other : removers) {
                if (evalRemoverOn(other, players, library, r.source, builtRemovers->typesMutable,
                                  builtRemovers->keywordModifiersPresent) != rules::Match::No) {
                    r.removerUncertain = true;
                    break;
                }
            }
        }

        if (shareAnswers) {
            cache->parsedRemovers = builtRemovers;
        }
        cachedRemovers = builtRemovers;
    }

    if (cachedRemovers->removers.isEmpty()) {
        return result;
    }

    bool anyDefinite = false;
    bool anyUnknown = false;
    for (const Remover &r : cachedRemovers->removers) {
        const rules::Match m = evalRemoverOn(r, players, library, card, cachedRemovers->typesMutable,
                                             cachedRemovers->keywordModifiersPresent, asInGraveyard);
        if (m == rules::Match::No) {
            continue;
        }
        if (m == rules::Match::Yes && r.spec->supported() && !r.removerUncertain) {
            anyDefinite = true;
            if (r.timestamp == 0) {
                result.missingStamp = true;
            } else if (r.timestamp > result.maxRemovalStamp) {
                result.maxRemovalStamp = r.timestamp;
                result.removalsAtMaxStamp = 1;
            } else if (r.timestamp == result.maxRemovalStamp) {
                ++result.removalsAtMaxStamp;
            }
        } else {
            anyUnknown = true;
            if (r.timestamp == 0) {
                result.missingStamp = true;
            } else if (r.timestamp > result.maxUnknownStamp) {
                result.maxUnknownStamp = r.timestamp;
            }
        }
    }

    if (anyDefinite) {
        result.kind = AbilityLossKind::Lost;
    } else if (anyUnknown) {
        result.kind = AbilityLossKind::Unknown;
    }
    // Not a loss judged halfway, or from greatestPower's board with a board comparison left out.
    if (shareAnswers && onTable && !asInGraveyard && keepable.keep()) {
        cache->abilityLosses.insert(key, result, reads.bits());
    }
    return result;
}

} // namespace

AbilityLoss abilityLossOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    AbilityLoss result = staticAbilityLossOf(game, library, card);
    if (!game || !card || !game->getAutomateCardEffects() || card->isOfferedTrigger() || abilityLossWalkActive()) {
        return result;
    }
    const Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() != ZoneNames::TABLE || !serverrules::exists(card)) {
        return result; // a graveyard card's loss is the static walk's alone
    }
    // `Animate | RemoveAllAbilities$ True`: a buff on this permanent takes its abilities away, stamped like a static.
    const int playerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (!buff.removeAllAbilities || buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
            continue;
        }
        result.kind = AbilityLossKind::Lost;
        if (buff.timestamp == 0) {
            result.missingStamp = true;
        } else if (buff.timestamp > result.maxRemovalStamp) {
            result.maxRemovalStamp = buff.timestamp;
            result.removalsAtMaxStamp = 1;
        } else if (buff.timestamp == result.maxRemovalStamp) {
            ++result.removalsAtMaxStamp;
        }
    }
    return result;
}

AbilityLoss
abilityLossInGraveyardOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    const bool inGrave = zone && zone->getName() == ZoneNames::GRAVE;
    const bool castFromGrave = zone && zone->getName() == ZoneNames::STACK &&
                               CastPreviewOverlay::castFromZoneOf(card) == QLatin1String(ZoneNames::GRAVE) &&
                               !card->isOfferedAbility() && !card->isOfferedTrigger();
    if (!inGrave && !castFromGrave) {
        return {};
    }
    return staticAbilityLossOf(game, library, card, true);
}

GrantedSurvival grantedSurvives(const AbilityLoss &loss, quint64 grantStamp, bool sameLineAsRemoval)
{
    if (loss.kind == AbilityLossKind::None) {
        return GrantedSurvival::Survives;
    }
    if (grantStamp == 0 || loss.missingStamp) {
        return GrantedSurvival::Unknown;
    }
    if (loss.kind == AbilityLossKind::Lost) {
        if (grantStamp < loss.maxRemovalStamp) {
            return GrantedSurvival::Lost;
        }
        if (loss.maxUnknownStamp >= grantStamp) {
            return GrantedSurvival::Unknown;
        }
        if (grantStamp == loss.maxRemovalStamp) {
            // The only removal at this stamp is the grant's own line: it removes first, then grants.
            return sameLineAsRemoval && loss.removalsAtMaxStamp == 1 ? GrantedSurvival::Survives
                                                                     : GrantedSurvival::Unknown;
        }
        return GrantedSurvival::Survives;
    }
    // loss.kind == AbilityLossKind::Unknown
    return grantStamp > loss.maxUnknownStamp ? GrantedSurvival::Survives : GrantedSurvival::Unknown;
}

namespace
{

QStringList buffGrantedLines(const EndOfTurnBuff &buff, GrantedLineKind kind)
{
    switch (kind) {
        case GrantedLineKind::Triggers:
            return buff.addTriggers;
        case GrantedLineKind::Abilities:
            return buff.addAbilities;
        case GrantedLineKind::Statics:
            return buff.addStatics;
        case GrantedLineKind::DamageLines:
            return buff.addDamageLines;
    }
    return {};
}

bool buffSitsOnCard(const EndOfTurnBuff &buff, const Server_Card *card)
{
    if (!card) {
        return false;
    }
    if (buff.duration.card.data() == card) {
        return true;
    }
    if (buff.keptOnZoneChanges >= 0 && buff.targetCard.data() == card &&
        buff.keptOnZoneChanges == card->getZoneChanges()) {
        return true;
    }
    const Server_CardZone *zone = card->getZone();
    return zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() &&
           buff.targetPlayerId == zone->getPlayer()->getPlayerId() && buff.targetCardId == card->getId();
}

AbilityLoss grantedLineLoss(const Server_Game *game, const Server_Card *card)
{
    if (!game || !card || !game->getAutomateCardEffects()) {
        return {};
    }
    Server_Game *mutableGame = const_cast<Server_Game *>(game);
    Server_Room *room = mutableGame->getRoom();
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    return library ? abilityLossOf(mutableGame, *library, card) : AbilityLoss{};
}

LiveGrantedLine makeLiveLine(const EndOfTurnBuff &buff, QStringList lines, GrantedSurvival survival)
{
    LiveGrantedLine entry;
    entry.buff = &buff;
    entry.lines = std::move(lines);
    entry.certain = survival == GrantedSurvival::Survives;
    return entry;
}

} // namespace

QList<LiveGrantedLine> liveGrantedLines(Server_Game *game, const Server_Card *card, GrantedLineKind kind)
{
    QList<LiveGrantedLine> result;
    if (!game || !card) {
        return result;
    }
    const AbilityLoss loss = grantedLineLoss(game, card);
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (!buffSitsOnCard(buff, card)) {
            continue;
        }
        QStringList lines = buffGrantedLines(buff, kind);
        if (lines.isEmpty()) {
            continue;
        }
        const GrantedSurvival survival = grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities);
        if (survival == GrantedSurvival::Lost) {
            continue;
        }
        result.append(makeLiveLine(buff, std::move(lines), survival));
    }
    return result;
}

QList<LiveGrantedLine>
liveGrantedLines(Server_Game *game, const EndOfTurnBuff &buff, const Server_Card *card, GrantedLineKind kind)
{
    if (!game || !buffSitsOnCard(buff, card)) {
        return {};
    }
    QStringList lines = buffGrantedLines(buff, kind);
    if (lines.isEmpty()) {
        return {};
    }
    const AbilityLoss loss = grantedLineLoss(game, card);
    const GrantedSurvival survival = grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities);
    if (survival == GrantedSurvival::Lost) {
        return {};
    }
    return {makeLiveLine(buff, std::move(lines), survival)};
}

QStringList grantedLinesOf(const EndOfTurnBuff &buff, GrantedLineKind kind)
{
    return buffGrantedLines(buff, kind);
}

bool hasAnyGrantedLines(const Server_Game *game, GrantedLineKind kind)
{
    if (!game) {
        return false;
    }
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (!buffGrantedLines(buff, kind).isEmpty()) {
            return true;
        }
    }
    return false;
}
