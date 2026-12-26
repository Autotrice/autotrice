#include "server_lost_abilities.h"

#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QSet>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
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
    rules::LoseAbilitiesStatic spec;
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
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (!buff.addKeywords.isEmpty() || !buff.removeKeywords.isEmpty()) {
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
                        if (line.has(QStringLiteral("AddKeyword")) || line.has(QStringLiteral("AddStaticAbility"))) {
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

thread_local const Server_Card *graveyardLkiCard = nullptr;

rules::Match evalRemoverOn(const Remover &r,
                           const QList<Server_Player *> &players,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *target,
                           bool typesMutable,
                           bool keywordModifiersPresent)
{
    const Server_CardZone *targetZone = target ? target->getZone() : nullptr;
    const Server_AbstractPlayer *targetController = targetZone ? targetZone->getPlayer() : nullptr;
    // LKI of a graveyard card that is now a spell cast from there: read as the graveyard card it was.
    const bool graveyardLki = target && target == graveyardLkiCard;
    if (graveyardLki) {
        targetController = nullptr;
        for (const Server_Player *p : players) {
            if (p->getPlayerId() == target->getOwnerPlayerId()) {
                targetController = p;
            }
        }
    }
    if (!targetController) {
        return rules::Match::No;
    }
    // `AffectedZone$ Graveyard` lines reach cards in graveyards only; every other line reaches the battlefield only.
    if (r.spec.graveyard != (graveyardLki || targetZone->getName() == QLatin1String(ZoneNames::GRAVE))) {
        return rules::Match::No;
    }
    if (r.spec.supported() && !r.effect && r.source) {
        // An Aura's or Equipment's line, or one about its own permanent, is about that one permanent.
        const QString defined = r.ability->param(QStringLiteral("AffectedDefined")).trimmed();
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
        facts.offBattlefield = graveyardLki || targetZone->getName() != QLatin1String(ZoneNames::TABLE);
        return facts;
    };

    if (!r.spec.supported()) {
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
        (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywords(r.spec.condition))) {
        return rules::Match::Unknown;
    }

    rules::Match gate = rules::Match::Yes;
    if (r.spec.condition.conditional) {
        const rules::BoardView board = serverrules::buildBoard(players, library, r.player, r.source, typesMutable);
        gate = r.spec.condition.evaluate(r.spec.condition.measure(board, r.face->svars));
        if (gate == rules::Match::No) {
            return rules::Match::No;
        }
    }

    const rules::Match match = r.spec.affected.matches(targetFacts());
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

AbilityLoss staticAbilityLossOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    AbilityLoss result;
    if (!game || !card || !game->getAutomateCardEffects() || card->isOfferedTrigger() || abilityLossWalkActive()) {
        return result;
    }
    const Server_CardZone *zone = card->getZone();
    // A removal reaches the battlefield, and (`AffectedZone$ Graveyard`) cards in graveyards.
    const bool lki = card == graveyardLkiCard;
    if (!zone || (!lki && zone->getName() != ZoneNames::TABLE && zone->getName() != ZoneNames::GRAVE) ||
        !serverrules::exists(card)) {
        return result;
    }

    serverrules::BoardEvalCache *cache = lki ? nullptr : serverrules::activeEvalCache(game, library);
    if (cache) {
        serverrules::ensureStaticIndex(*cache);
        if (!cache->anyRemoveAllAbilities) {
            return result;
        }
        if (const auto it = cache->abilityLosses.constFind(card); it != cache->abilityLosses.cend()) {
            return *it;
        }
    }

    const AbilityLossWalkGuard guard;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    std::shared_ptr<const CachedRemovers> cachedRemovers =
        cache ? std::static_pointer_cast<const CachedRemovers>(cache->parsedRemovers) : nullptr;
    std::shared_ptr<CachedRemovers> builtRemovers;
    if (!cachedRemovers) {
        builtRemovers = std::make_shared<CachedRemovers>();
        QList<Remover> &removers = builtRemovers->removers;

        auto collectRemovers = [&](const Server_Player *player, const Server_Card *source,
                                   const rules::CardFace *face) {
            for (const rules::ScriptAbility &ability : face->statics) {
                if (!ability.has(QStringLiteral("RemoveAllAbilities")) ||
                    !rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                    continue; // hosted elsewhere (EffectZone$ Command): read from that zone, below
                }
                rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*face, ability);
                if (!spec.present) {
                    spec = rules::LoseAbilitiesStatic::parseGraveyard(ability, face->svars);
                }
                if (spec.present) {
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
                if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !ability.has(QStringLiteral("EffectZone")) ||
                    !rules::effectZoneNames(ability, zoneWord)) {
                    continue;
                }
                rules::LoseAbilitiesStatic spec = rules::LoseAbilitiesStatic::parse(ability, face->svars);
                if (!spec.present) {
                    spec = rules::LoseAbilitiesStatic::parseGraveyard(ability, face->svars);
                }
                if (spec.present) {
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
                const std::pair<const char *, QString> offBoard[] = {{ZoneNames::GRAVE, QStringLiteral("Graveyard")},
                                                                     {ZoneNames::EXILE, QStringLiteral("Exile")},
                                                                     {ZoneNames::COMMAND, QStringLiteral("Command")},
                                                                     {ZoneNames::STACK, QStringLiteral("Stack")}};
                for (const auto &[zoneName, zoneWord] : offBoard) {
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
            if (!effect.ability.has(QStringLiteral("RemoveAllAbilities"))) {
                continue;
            }
            rules::LoseAbilitiesStatic spec = rules::LoseAbilitiesStatic::parse(effect.ability, effect.face->svars);
            if (!spec.present) {
                spec = rules::LoseAbilitiesStatic::parseGraveyard(effect.ability, effect.face->svars);
            }
            if (spec.present) {
                removers.append({effect.controller, effect.card, effect.face, &effect.ability, &effect,
                                 effect.timestamp, std::move(spec), false});
            }
        }

        if (removers.isEmpty()) {
            if (cache) {
                cache->parsedRemovers = builtRemovers;
            }
            return result;
        }

        builtRemovers->typesMutable = serverrules::anyTypeChangingStatic(players, library);
        bool anyKeywordReader = false;
        for (const Remover &r : removers) {
            if (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywords(r.spec.condition)) {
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

        if (cache) {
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
                                             cachedRemovers->keywordModifiersPresent);
        if (m == rules::Match::No) {
            continue;
        }
        if (m == rules::Match::Yes && r.spec.supported() && !r.removerUncertain) {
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
    if (cache) {
        cache->abilityLosses.insert(card, result);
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
        return result;
    }
    // `Animate | RemoveAllAbilities$ True`: a buff on this permanent takes its abilities away, stamped like a static.
    const int playerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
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

AbilityLoss graveyardCastLossOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != ZoneNames::STACK || card->getCastFromZone() != QLatin1String(ZoneNames::GRAVE) ||
        card->isOfferedAbility() || card->isOfferedTrigger()) {
        return {};
    }
    const Server_Card *const saved = graveyardLkiCard;
    graveyardLkiCard = card;
    const AbilityLoss result = staticAbilityLossOf(game, library, card);
    graveyardLkiCard = saved;
    return result;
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
