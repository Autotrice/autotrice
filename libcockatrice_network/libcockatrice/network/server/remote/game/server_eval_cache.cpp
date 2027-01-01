#include "server_eval_cache.h"

#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <algorithm>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/eval_cache_link_spec.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

namespace
{
thread_local BoardEvalCache *t_evalCache = nullptr;
thread_local std::optional<bool> t_evalCacheOverride;
thread_local int t_explicitEvalScopes = 0;
thread_local BoardEvalScope *t_openScope = nullptr;
thread_local quint64 t_boardIndexBuilds = 0;
thread_local quint64 t_unscopedBoardIndexBuilds = 0;

bool defaultEvalCacheEnabled()
{
    static const bool enabled = []() {
        const QString raw = qEnvironmentVariable("SERVATRICE_DISABLE_EVAL_CACHE").trimmed().toLower();
        return raw.isEmpty() || raw == QLatin1String("0") || raw == QLatin1String("false") ||
               raw == QLatin1String("no") || raw == QLatin1String("off");
    }();
    return enabled;
}
} // namespace

void setEvalCacheEnabledForTest(bool enabled)
{
    t_evalCacheOverride = enabled;
}

bool isEvalCacheEnabled()
{
    return t_evalCacheOverride.value_or(defaultEvalCacheEnabled());
}

BoardEvalScope::BoardEvalScope(Server_Game *game, const rules::CardScriptLibrary &library, Origin origin)
{
    if (!game) {
        return;
    }
    scopeGame = game;
    scopeLibrary = &library;
    prevOpen = t_openScope;
    t_openScope = this;
    boardsOwner =
        prevOpen && prevOpen->scopeGame == game && prevOpen->scopeLibrary == &library ? prevOpen->boardsOwner : this;
    if (!isEvalCacheEnabled()) {
        return;
    }
    if (origin == Origin::Explicit) {
        explicitScope = true;
        ++t_explicitEvalScopes;
    }
    if (t_evalCache && t_evalCache->game == game && t_evalCache->library == &library) {
        return; // nested read-only scope reuses the active outer cache
    }
    storage.emplace();
    storage->game = game;
    storage->library = &library;
    prev = t_evalCache;
    t_evalCache = &(*storage);
}

BoardEvalScope::~BoardEvalScope()
{
    if (scopeGame) {
        t_openScope = prevOpen;
    }
    if (storage) {
        t_evalCache = prev;
    }
    if (explicitScope) {
        --t_explicitEvalScopes;
    }
}

quint64 boardIndexBuiltCount()
{
    return t_boardIndexBuilds;
}

quint64 unscopedBoardIndexBuiltCount()
{
    return t_unscopedBoardIndexBuilds;
}

bool evalScopeOpen(Server_Game *game, const rules::CardScriptLibrary &library)
{
    // The innermost scope decides, as for activeEvalCache: a scope for another game hides the outer one.
    return t_openScope && t_openScope->scopeGame == game && t_openScope->scopeLibrary == &library;
}

std::shared_ptr<const rules::BoardView> *
uncachedExtremesBoard(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags)
{
    if (isEvalCacheEnabled() || !evalScopeOpen(game, library)) {
        return nullptr;
    }
    return &t_openScope->boardsOwner->extremesBoards[walkFlags];
}

RefScopedExtremes *refScopedExtremes(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags)
{
    if (!evalScopeOpen(game, library)) {
        return nullptr;
    }
    return &t_openScope->boardsOwner->refExtremes[walkFlags];
}

BoardEvalCache *scopeStaticIndex(Server_Game *game, const rules::CardScriptLibrary &library)
{
    if (BoardEvalCache *cache = activeEvalCache(game, library)) {
        ensureStaticIndex(*cache);
        return cache;
    }
    if (!evalScopeOpen(game, library)) {
        return nullptr;
    }
    std::optional<BoardEvalCache> &index = t_openScope->boardsOwner->uncachedIndex;
    if (!index) {
        index.emplace();
        index->game = game;
        index->library = &library;
    }
    ensureStaticIndex(*index);
    return &*index;
}

BoardEvalCache *activeEvalCache(Server_Game *game)
{
    if (t_evalCache && t_evalCache->game == game) {
        return t_evalCache;
    }
    return nullptr;
}

BoardEvalCache *activeEvalCache(Server_Game *game, const rules::CardScriptLibrary &library)
{
    if (t_evalCache && t_evalCache->game == game && t_evalCache->library == &library) {
        return t_evalCache;
    }
    return nullptr;
}

BoardEvalCache *activeEvalCache(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!t_evalCache || t_evalCache->library != &library || !card) {
        return nullptr;
    }
    const Server_CardZone *zone = card->getZone();
    Server_AbstractPlayer *player = zone ? zone->getPlayer() : nullptr;
    Server_Game *game = player ? player->getGame() : nullptr;
    return game == t_evalCache->game ? t_evalCache : nullptr;
}

void invalidateActiveEvalCache(Server_Game *game)
{
    if (t_openScope && t_openScope->scopeGame == game) {
        t_openScope->boardsOwner->extremesBoards.clear();
        t_openScope->boardsOwner->refExtremes.clear();
        t_openScope->boardsOwner->uncachedIndex.reset();
    }
    if (t_evalCache && t_evalCache->game == game) {
        const rules::CardScriptLibrary *lib = t_evalCache->library;
        *t_evalCache = BoardEvalCache{};
        t_evalCache->game = game;
        t_evalCache->library = lib;
    }
}

namespace
{
thread_local quint64 keywordWalkReads = 0;
thread_local quint64 judgingReads = 0;

quint64 &readsOf(int bit)
{
    return bit == kKeywordWalkBit ? keywordWalkReads : judgingReads;
}
} // namespace

void noteWalkRead(int bits)
{
    keywordWalkReads += (bits & kKeywordWalkBit) ? 1 : 0;
    judgingReads += (bits & kJudgingAbilityChangesBit) ? 1 : 0;
}

WalkReads::WalkReads() : keyword(keywordWalkReads), judging(judgingReads)
{
}

int WalkReads::bits() const
{
    return (keywordWalkReads != keyword ? kKeywordWalkBit : 0) |
           (judgingReads != judging ? kJudgingAbilityChangesBit : 0);
}

SettledWalkBit::SettledWalkBit(int bit) : bit(bit), before(readsOf(bit))
{
}

SettledWalkBit::~SettledWalkBit()
{
    readsOf(bit) = before;
}

void ensureStaticIndex(BoardEvalCache &cache)
{
    if (cache.staticIndexBuilt) {
        return;
    }
    cache.staticIndexBuilt = true;
    ++t_boardIndexBuilds;
    if (t_explicitEvalScopes == 0) {
        ++t_unscopedBoardIndexBuilds;
    }

    const QList<Server_Player *> players = livePlayers(cache.game);
    const QList<EffectStaticSource> effects = effectStaticSources(cache.game, *cache.library);
    for (const EffectStaticSource &effect : effects) {
        if (rules::EvalCacheLinkSpec(effect.ability).hasRemoveAllAbilities()) {
            cache.anyRemoveAllAbilities = true;
        }
        if (rules::EvalCacheLinkSpec(effect.ability).hasRemoveKeyword() ||
            (effect.face && rules::staticMayCarry(*effect.face, effect.ability, QStringLiteral("RemoveKeyword")))) {
            cache.anyRemoveKeyword = true;
        }
        if (rules::EvalCacheLinkSpec(effect.ability).hasAddTrigger()) {
            cache.anyTriggerGrant = true;
        }
        if (rules::EvalCacheLinkSpec(effect.ability).hasGainsAbilitiesOf() ||
            rules::EvalCacheLinkSpec(effect.ability).hasGainsAbilitiesOfDefined() ||
            rules::EvalCacheLinkSpec(effect.ability).hasGainsTriggerAbsOf()) {
            cache.anyGainedAbilities = true;
        }
        if (effect.ability.api == QLatin1String("Continuous") &&
            (rules::EvalCacheLinkSpec(effect.ability).hasSetColor() ||
             rules::EvalCacheLinkSpec(effect.ability).hasAddColor())) {
            cache.anyColorEffectOrBuff = true;
        }
        if (effect.face && rules::changesAbilityFacts(*effect.face, effect.ability)) {
            cache.anyAbilityChange = true;
        }
    }
    // CS6: the effects bound to one spell on the stack are not in effectStaticSources, but a walk of that spell has
    // them.
    for (const EffectStaticSource &effect : scopedEffectStaticSources(cache.game, *cache.library)) {
        if (effect.face && rules::staticMayCarry(*effect.face, effect.ability, QStringLiteral("RemoveKeyword"))) {
            cache.anyRemoveKeyword = true;
        }
    }
    const bool anyGrantedAbilityLines = hasAnyGrantedLines(cache.game, GrantedLineKind::Abilities) ||
                                        hasAnyGrantedLines(cache.game, GrantedLineKind::Statics);
    for (const EndOfTurnBuff &buff : cache.game->buffs().getEotBuffs()) {
        if (buff.changesColors) {
            cache.anyColorEffectOrBuff = true;
        }
        if (buff.removeAllAbilities) {
            cache.anyRemoveAllAbilities = true;
        }
        const auto isAbility = [](const QString &keyword) {
            return rules::keywordAbility(keyword) != rules::KeywordAbility::None;
        };
        if (anyGrantedAbilityLines || buff.removedAbilityIndex >= 0 || buff.removeLandTypes ||
            std::any_of(buff.addKeywords.cbegin(), buff.addKeywords.cend(), isAbility) ||
            !buff.controllerTurnKeywords.isEmpty() ||
            std::any_of(buff.removeKeywords.cbegin(), buff.removeKeywords.cend(), isAbility)) {
            cache.anyAbilityChange = true;
        }
    }

    for (Server_Player *player : players) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            if (card->getFaceDown() || !exists(card)) {
                continue;
            }
            const rules::CardFace *printed = textBoxFaceOf(*cache.library, card);
            if (!printed) {
                continue;
            }
            for (const QString &kw : printed->keywords) {
                if (kw.trimmed().startsWith(QLatin1String("ETBReplacement"))) {
                    cache.etbOtherCounterCards.append({player, card, printed});
                    break;
                }
            }
            if (printed->statics.isEmpty()) {
                continue;
            }
            const QList<rules::ScriptAbility> statics = liveStaticsOf(card, *printed);
            if (statics.isEmpty()) {
                continue;
            }
            BoardEvalCache::StaticCardRef ref{player, card, printed};
            bool hasNameStatic = false;
            for (const rules::ScriptAbility &ability : statics) {
                hasNameStatic = hasNameStatic || rules::EvalCacheLinkSpec(ability).hasSetName();
                if (rules::EvalCacheLinkSpec(ability).hasRemoveAllAbilities()) {
                    ref.hasRemoveAllAbilities = true;
                    cache.anyRemoveAllAbilities = true;
                }
                if (!cache.anyRemoveKeyword &&
                    rules::staticMayCarry(*printed, ability, QStringLiteral("RemoveKeyword"))) {
                    cache.anyRemoveKeyword = true;
                }
                if (ability.api == QLatin1String("Continuous") && rules::TypeGrant::isOn(ability)) {
                    ref.hasTypeGrant = true;
                }
                if (ability.api == QLatin1String("Continuous") && (rules::EvalCacheLinkSpec(ability).hasSetColor() ||
                                                                   rules::EvalCacheLinkSpec(ability).hasAddColor())) {
                    ref.hasColorStatic = true;
                }
                if (rules::EvalCacheLinkSpec(ability).hasAddStaticAbility() &&
                    !rules::EvalCacheLinkSpec(ability).hasStation()) {
                    ref.hasStaticGrantor = true;
                    cache.anyStaticGrantor = true;
                }
                if (rules::EvalCacheLinkSpec(ability).hasAddReplacementEffect() ||
                    rules::EvalCacheLinkSpec(ability).hasAddReplacementEffects()) {
                    cache.anyReplacementGrantor = true;
                }
                if (!cache.anyAbilityChange && rules::cachedAbilityChange(*printed, ability)) {
                    cache.anyAbilityChange = true;
                }
                if (ability.api == QLatin1String("CantTarget")) {
                    ref.hasCantTarget = true;
                }
                if (rules::EvalCacheLinkSpec(ability).hasAddTrigger()) {
                    cache.anyTriggerGrant = true;
                }
                if (rules::EvalCacheLinkSpec(ability).hasGainsAbilitiesOf() ||
                    rules::EvalCacheLinkSpec(ability).hasGainsAbilitiesOfDefined() ||
                    rules::EvalCacheLinkSpec(ability).hasGainsTriggerAbsOf()) {
                    cache.anyGainedAbilities = true;
                }
            }
            cache.cardsWithStatics.append(ref);
            if (hasNameStatic) {
                cache.nameStaticCards.append(ref);
            }
            if (ref.hasTypeGrant) {
                cache.typeGrantCards.append(ref);
            }
            if (ref.hasColorStatic) {
                cache.colorStaticCards.append(ref);
            }
            if (ref.hasCantTarget) {
                cache.cantTargetCards.append(ref);
            }
        }
    }

    const std::pair<const char *, QString> offBoard[] = {{ZoneNames::GRAVE, QStringLiteral("Graveyard")},
                                                         {ZoneNames::EXILE, QStringLiteral("Exile")},
                                                         {ZoneNames::COMMAND, QStringLiteral("Command")},
                                                         {ZoneNames::STACK, QStringLiteral("Stack")}};
    for (Server_Player *player : players) {
        for (const auto &[zoneName, zoneWord] : offBoard) {
            const Server_CardZone *zone = player->getZones().value(zoneName, nullptr);
            if (!zone) {
                continue;
            }
            for (const Server_Card *card : zone->getCards()) {
                if (card->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(*cache.library, card);
                if (!printed || printed->statics.isEmpty()) {
                    continue;
                }
                bool added = false;
                for (const rules::ScriptAbility &ability : printed->statics) {
                    if (rules::EvalCacheLinkSpec(ability).hasEffectZone() &&
                        rules::effectZoneNames(ability, zoneWord)) {
                        if (!added) {
                            cache.offBoardStaticCards.append({player, card, printed, zoneWord});
                            added = true;
                        }
                        if (rules::EvalCacheLinkSpec(ability).hasRemoveAllAbilities()) {
                            cache.anyRemoveAllAbilities = true;
                        }
                        if (!cache.anyAbilityChange && rules::cachedAbilityChange(*printed, ability)) {
                            cache.anyAbilityChange = true;
                        }
                        if (!cache.anyRemoveKeyword &&
                            rules::staticMayCarry(*printed, ability, QStringLiteral("RemoveKeyword"))) {
                            cache.anyRemoveKeyword = true;
                        }
                        if (rules::EvalCacheLinkSpec(ability).hasAddStaticAbility() &&
                            !rules::EvalCacheLinkSpec(ability).hasStation()) {
                            cache.anyStaticGrantor = true;
                        }
                        if (rules::EvalCacheLinkSpec(ability).hasAddReplacementEffect() ||
                            rules::EvalCacheLinkSpec(ability).hasAddReplacementEffects()) {
                            cache.anyReplacementGrantor = true;
                        }
                        if (rules::EvalCacheLinkSpec(ability).hasAddTrigger()) {
                            cache.anyTriggerGrant = true;
                        }
                        if (rules::EvalCacheLinkSpec(ability).hasGainsAbilitiesOf() ||
                            rules::EvalCacheLinkSpec(ability).hasGainsAbilitiesOfDefined() ||
                            rules::EvalCacheLinkSpec(ability).hasGainsTriggerAbsOf()) {
                            cache.anyGainedAbilities = true;
                        }
                    }
                }
            }
        }
    }
}

void ensureReplacementIndex(BoardEvalCache &cache)
{
    if (cache.replacementIndexBuilt) {
        return;
    }
    cache.replacementIndexBuilt = true;

    // Union of the events of the non-Inert lines of @p face. The two "can't be countered" kinds are read by kind
    // (their spec may not carry the event), so they set CounterEvent here.
    const auto eventsOf = [](const rules::CardFace &face, const QList<rules::ScriptAbility> &lines) {
        int events = 0;
        for (const rules::ScriptAbility &line : lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
            if (spec.kind == rules::ReplacementSpec::Inert) {
                continue;
            }
            events |= spec.events;
            if (spec.kind == rules::ReplacementSpec::SelfCantBeCountered ||
                spec.kind == rules::ReplacementSpec::GrantedCantBeCountered) {
                events |= rules::ReplacementSpec::CounterEvent;
            }
        }
        return events;
    };
    const auto add = [&cache](Server_Player *controller, const Server_Card *card, const QString &zone, int events) {
        if (events == 0) {
            return;
        }
        cache.cardsWithReplacements.append({controller, card, zone, events});
        cache.replacementEventsMask |= events;
    };

    for (Server_Player *player : livePlayers(cache.game)) {
        // Same pre-filter and face the readers use, so a card they would read is always indexed.
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            const Server_CardZone *zone = player->getZones().value(zoneName, nullptr);
            for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *printed = textBoxFaceOf(*cache.library, card);
                if (!printed || printed->replacements.isEmpty()) {
                    continue;
                }
                // A face-down card has no readable face; its printed lines stand in (too broad, never too narrow).
                const rules::CardFace *face = card->getFaceDown() ? printed : faceOf(*cache.library, card);
                add(player, card, QString::fromLatin1(zoneName),
                    eventsOf(*printed, printed->replacements) | (face ? eventsOf(*face, face->replacements) : 0));
            }
        }
    }
    for (const EffectReplacementSource &source : effectReplacementSources(cache.game, *cache.library)) {
        add(source.controller, source.card, QString(), source.face ? eventsOf(*source.face, source.lines) : 0);
    }
}

} // namespace serverrules
